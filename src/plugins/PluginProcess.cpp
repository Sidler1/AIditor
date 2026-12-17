#include "PluginProcess.h"

#include "NetworkProxy.h"
#include "PluginSandbox.h"

#include <QDeadlineTimer>
#include <QJsonDocument>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <utility>

namespace {
constexpr int kMaxOversizedLines = 3; // in a row
constexpr int kSliceMs = 5;           // of handling lines, then the event loop runs
constexpr int kKillAfterMs = 2000;    // if the process ignores stop()
} // namespace

PluginProcess::PluginProcess(const PluginManifest &manifest, QObject *parent)
    : QObject(parent)
    , m_manifest(manifest)
{
    m_killTimer.setSingleShot(true);
    m_killTimer.setInterval(kKillAfterMs);
    connect(&m_killTimer, &QTimer::timeout, &m_process, &QProcess::kill);
    m_nextSlice.setSingleShot(true);
    connect(&m_nextSlice, &QTimer::timeout, this,
            [this] { handleLines(QDeadlineTimer(kSliceMs)); });
    connect(&m_process, &QProcess::readyReadStandardOutput, this, [this] {
        if (!m_nextSlice.isActive())
            handleLines(QDeadlineTimer(kSliceMs));
    });
    connect(&m_process, &QProcess::readyReadStandardError, this, [this] {
        const QList<QByteArray> lines = m_process.readAllStandardError().split('\n');
        for (const QByteArray &line : lines) {
            if (!line.trimmed().isEmpty())
                qWarning("[plugin %s] %s", qPrintable(m_manifest.id), line.constData());
        }
    });
    connect(&m_process, &QProcess::started, this, &PluginProcess::started);
    connect(&m_process, &QProcess::finished, this, [this] { notifyStopped(); });
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError) {
        if (m_process.state() == QProcess::NotRunning)
            notifyStopped();
    });
}

PluginProcess::~PluginProcess()
{
    stop();
    if (m_process.state() == QProcess::NotRunning)
        return;
    // Without an event loop the timer cannot fire. It has no time left if it did before.
    if (!m_process.waitForFinished(qMax(0, m_killTimer.remainingTime()))) {
        m_process.kill();
        m_process.waitForFinished(500);
    }
}

QString PluginProcess::useSandbox(const QStringList &extraPaths)
{
    // Again, since a path can have become a link after the manifest was read.
    for (const QString &path : std::as_const(m_manifest.sandboxPaths)) {
        const QString problem = PluginSandbox::pathProblem(path);
        if (!problem.isEmpty())
            return problem;
    }
    for (const QString &path : extraPaths) {
        const QString problem = PluginSandbox::pathProblem(path);
        if (!problem.isEmpty())
            return tr("%1 (Settings > Plugins > Additional allowed paths)").arg(problem);
    }

    const QString proxyFailed = tr("no network proxy: %1");
    QString socket;
    if (m_manifest.usesNetwork()) {
        // Not in /tmp, which a user may open to other plugins.
        m_proxyFolder = std::make_unique<QTemporaryDir>(
            QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) +
            QStringLiteral("/aiditor-XXXXXX"));
        if (!m_proxyFolder->isValid())
            return proxyFailed.arg(m_proxyFolder->errorString());
        socket = m_proxyFolder->filePath(QStringLiteral("proxy"));
        m_proxy = std::make_unique<NetworkProxy>(m_manifest);
        const QString error = m_proxy->listen(socket);
        if (!error.isEmpty())
            return proxyFailed.arg(error);
    }
    m_launchCommand = PluginSandbox::wrap(m_manifest, m_projectRoot, extraPaths, socket);
    return {};
}

void PluginProcess::start()
{
    if (m_process.state() != QProcess::NotRunning)
        return;
    m_stopNotified = false;
    m_buffer.clear();
    m_discarding = false;
    m_oversizedLines = 0;
    const QStringList argv = m_launchCommand.isEmpty() ? m_manifest.command : m_launchCommand;
    QProcessEnvironment env = PluginSandbox::environment();
    if (!m_projectRoot.isEmpty())
        env.insert(QStringLiteral("AIDITOR_PROJECT_ROOT"), m_projectRoot);
    m_process.setProcessEnvironment(env);
    m_process.setWorkingDirectory(m_manifest.directory);
    m_process.setProgram(argv.first());
    m_process.setArguments(argv.mid(1));
    m_process.start();
}

void PluginProcess::stop()
{
    if (m_process.state() == QProcess::NotRunning || m_stopping)
        return;
    m_stopping = true;
    m_killTimer.start();
    m_process.terminate();
}

qint64 PluginProcess::sendRequest(const QString &method, const QJsonObject &params,
                                  ResponseHandler onResponse)
{
    const qint64 id = m_nextId++;
    m_pending.insert(id, std::move(onResponse));
    writeMessage({{QStringLiteral("id"), id},
                  {QStringLiteral("method"), method},
                  {QStringLiteral("params"), params}});
    return id;
}

void PluginProcess::sendNotification(const QString &method, const QJsonObject &params)
{
    writeMessage({{QStringLiteral("method"), method}, {QStringLiteral("params"), params}});
}

void PluginProcess::respond(const QJsonValue &id, const QJsonValue &result)
{
    writeMessage({{QStringLiteral("id"), id}, {QStringLiteral("result"), result}});
}

void PluginProcess::respondError(const QJsonValue &id, int code, const QString &message)
{
    writeMessage({{QStringLiteral("id"), id},
                  {QStringLiteral("error"), QJsonObject{{QStringLiteral("code"), code},
                                                        {QStringLiteral("message"), message}}}});
}

void PluginProcess::writeMessage(QJsonObject message)
{
    if (m_process.state() != QProcess::Running)
        return;
    message.insert(QStringLiteral("jsonrpc"), QStringLiteral("2.0"));
    m_process.write(QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n');
}

void PluginProcess::handleLines(QDeadlineTimer deadline)
{
    // A handler may wait for the process and end up here again, so the state
    // stays in members. The buffer never gets longer than one allowed line.
    while (m_oversizedLines < kMaxOversizedLines) {
        qsizetype newline;
        while ((newline = m_buffer.indexOf('\n')) >= 0) {
            const QByteArray line = m_buffer.left(newline).trimmed();
            m_buffer.remove(0, newline + 1);
            if (!std::exchange(m_discarding, false) && !line.isEmpty()) {
                m_oversizedLines = 0;
                handleLine(line);
            }
            if (deadline.hasExpired()) {
                m_nextSlice.start(0);
                return;
            }
        }
        if (m_discarding)
            m_buffer.clear();
        else if (m_buffer.size() >= m_maxLineLength)
            dropOversizedLine();
        if (m_process.bytesAvailable() == 0)
            return;
        m_buffer.append(m_process.read(m_maxLineLength - m_buffer.size()));
    }
}

void PluginProcess::dropOversizedLine()
{
    qWarning("[plugin %s] dropped a line of more than %lld bytes", qPrintable(m_manifest.id),
             static_cast<long long>(m_maxLineLength));
    m_buffer.clear();
    m_discarding = true;
    if (++m_oversizedLines < kMaxOversizedLines)
        return;
    qWarning("[plugin %s] stopped after %d oversized lines in a row", qPrintable(m_manifest.id),
             m_oversizedLines);
    // Not stop(): the plugin could go on writing until it ends.
    m_process.closeReadChannel(QProcess::StandardOutput);
    m_process.kill();
}

void PluginProcess::handleLine(const QByteArray &line)
{
    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(line, &parseError);
    if (!doc.isObject()) {
        qWarning("[plugin %s] invalid JSON-RPC line: %s", qPrintable(m_manifest.id),
                 qPrintable(parseError.errorString()));
        return;
    }
    const QJsonObject msg = doc.object();

    if (msg.contains(QStringLiteral("method"))) {
        if (msg.contains(QStringLiteral("id")))
            emit requestReceived(msg);
        else
            emit notificationReceived(msg.value(QStringLiteral("method")).toString(),
                                      msg.value(QStringLiteral("params")).toObject());
        return;
    }

    // Response to one of our requests.
    const qint64 id = msg.value(QStringLiteral("id")).toVariant().toLongLong();
    if (ResponseHandler handler = m_pending.take(id)) {
        handler(msg.value(QStringLiteral("result")), msg.value(QStringLiteral("error")).toObject());
    }
}

void PluginProcess::failPendingRequests(const QString &reason)
{
    const QHash<qint64, ResponseHandler> pending = std::move(m_pending);
    m_pending.clear();
    const QJsonObject error{{QStringLiteral("code"), -32099}, {QStringLiteral("message"), reason}};
    for (const ResponseHandler &handler : pending) {
        if (handler)
            handler(QJsonValue(), error);
    }
}

void PluginProcess::notifyStopped()
{
    if (m_stopNotified)
        return;
    m_stopNotified = true;
    m_stopping = false;
    m_killTimer.stop();
    handleLines(QDeadlineTimer::Forever); // the rest, which may answer a request
    failPendingRequests(tr("plugin stopped"));
    emit stopped();
}
