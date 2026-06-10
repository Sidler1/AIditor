#include "PluginProcess.h"

#include <QJsonDocument>

PluginProcess::PluginProcess(const PluginManifest &manifest, QObject *parent)
    : QObject(parent)
    , m_manifest(manifest)
{
    connect(&m_process, &QProcess::readyReadStandardOutput,
            this, &PluginProcess::onReadyRead);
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
    if (m_process.state() != QProcess::NotRunning) {
        m_process.kill();
        m_process.waitForFinished(500);
    }
}

void PluginProcess::start()
{
    if (m_process.state() != QProcess::NotRunning)
        return;
    m_stopNotified = false;
    m_buffer.clear();
    const QStringList argv = m_launchCommand.isEmpty() ? m_manifest.command : m_launchCommand;
    // Don't hand the plugin the host's whole environment — a shell that
    // exported secrets (API keys, tokens) would leak them to any
    // network-enabled plugin. Pass only what a process needs to run; this
    // also covers the bwrap-missing fallback, which has no --clearenv.
    const QProcessEnvironment host = QProcessEnvironment::systemEnvironment();
    QProcessEnvironment env;
    for (const QString &key : {QStringLiteral("PATH"), QStringLiteral("HOME"),
                               QStringLiteral("USER"), QStringLiteral("LANG"),
                               QStringLiteral("TERM"), QStringLiteral("TZ"),
                               QStringLiteral("XDG_RUNTIME_DIR")}) {
        if (host.contains(key))
            env.insert(key, host.value(key));
    }
    for (const QString &key : host.keys()) {
        if (key.startsWith(QStringLiteral("LC_")))
            env.insert(key, host.value(key));
    }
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
    if (m_process.state() == QProcess::NotRunning)
        return;
    m_process.terminate();
    if (!m_process.waitForFinished(1500)) {
        m_process.kill();
        m_process.waitForFinished(500);
    }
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
                  {QStringLiteral("error"),
                   QJsonObject{{QStringLiteral("code"), code},
                               {QStringLiteral("message"), message}}}});
}

void PluginProcess::writeMessage(QJsonObject message)
{
    if (m_process.state() != QProcess::Running)
        return;
    message.insert(QStringLiteral("jsonrpc"), QStringLiteral("2.0"));
    m_process.write(QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n');
}

void PluginProcess::onReadyRead()
{
    m_buffer.append(m_process.readAllStandardOutput());
    qsizetype newline;
    while ((newline = m_buffer.indexOf('\n')) >= 0) {
        const QByteArray line = m_buffer.left(newline).trimmed();
        m_buffer.remove(0, newline + 1);
        if (!line.isEmpty())
            handleLine(line);
    }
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
        handler(msg.value(QStringLiteral("result")),
                msg.value(QStringLiteral("error")).toObject());
    }
}

void PluginProcess::failPendingRequests(const QString &reason)
{
    const QHash<qint64, ResponseHandler> pending = std::move(m_pending);
    m_pending.clear();
    const QJsonObject error{{QStringLiteral("code"), -32099},
                            {QStringLiteral("message"), reason}};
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
    failPendingRequests(tr("plugin stopped"));
    emit stopped();
}
