#include "LspClient.h"

#include "plugins/PluginManifest.h"
#include "plugins/PluginSandbox.h"

#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLoggingCategory>
#include <QPointer>
#include <QProcess>
#include <QStandardPaths>
#include <QUrl>

#include <algorithm>
#include <utility>

namespace {

Q_LOGGING_CATEGORY(lcLsp, "aiditor.lsp", QtInfoMsg)

constexpr int kMethodNotFound = -32601;
constexpr qsizetype kStderrTailBytes = 1000;

QString toUri(const QString &path)
{
    return QUrl::fromLocalFile(QDir::cleanPath(path)).toString(QUrl::FullyEncoded);
}

// Empty for anything but a local file.
QString fromUri(const QJsonValue &uri)
{
    const QString path = QUrl(uri.toString()).toLocalFile();
    return path.isEmpty() ? QString() : QDir::cleanPath(path);
}

QJsonObject documentId(const QString &path)
{
    return {{QStringLiteral("uri"), toUri(path)}};
}

QJsonObject positionParams(const QString &path, LspPosition position)
{
    return {{QStringLiteral("textDocument"), documentId(path)},
            {QStringLiteral("position"),
             QJsonObject{{QStringLiteral("line"), position.line},
                         {QStringLiteral("character"), position.character}}}};
}

LspPosition parsePosition(const QJsonValue &value)
{
    return {std::max(0, value[QStringLiteral("line")].toInt()),
            std::max(0, value[QStringLiteral("character")].toInt())};
}

LspRange parseRange(const QJsonValue &value)
{
    return {parsePosition(value[QStringLiteral("start")]),
            parsePosition(value[QStringLiteral("end")])};
}

// Location, Location[] or null. Locations that are no local files are left out.
QList<LspLocation> parseLocations(const QJsonValue &result)
{
    QList<LspLocation> locations;
    const QJsonArray entries = result.isObject() ? QJsonArray{result} : result.toArray();
    for (const QJsonValue &entry : entries) {
        const QString path = fromUri(entry[QStringLiteral("uri")]);
        if (!path.isEmpty())
            locations.append({path, parseRange(entry[QStringLiteral("range")])});
    }
    return locations;
}

// The deprecated MarkedString: Markdown, or code with its language.
QString parseMarkedString(const QJsonValue &value)
{
    if (value.isString())
        return value.toString();
    return QStringLiteral("```%1\n%2\n```")
        .arg(value[QStringLiteral("language")].toString(),
             value[QStringLiteral("value")].toString());
}

LspHover parseHover(const QJsonValue &result)
{
    const QJsonValue contents = result[QStringLiteral("contents")];
    if (contents.isArray()) {
        QStringList parts;
        for (const QJsonValue &part : contents.toArray())
            parts.append(parseMarkedString(part));
        return {parts.join(QStringLiteral("\n\n")), true};
    }
    const QJsonValue kind = contents[QStringLiteral("kind")];
    if (kind.isString())
        return {contents[QStringLiteral("value")].toString(), kind == QLatin1String("markdown")};
    if (contents.isString() || contents.isObject())
        return {parseMarkedString(contents), true};
    return {};
}

constexpr int kSnippetFormat = 2; // InsertTextFormat

// nullopt for an item without a label or with a snippet, which a server should
// not send to a client without snippetSupport.
std::optional<LspCompletionItem> parseCompletionItem(const QJsonValue &value)
{
    LspCompletionItem item;
    item.label = value[QStringLiteral("label")].toString();
    if (item.label.isEmpty() || value[QStringLiteral("insertTextFormat")].toInt() == kSnippetFormat)
        return std::nullopt;
    const QJsonValue filterText = value[QStringLiteral("filterText")];
    item.filterText = filterText.isString() ? filterText.toString() : item.label;
    const QJsonValue sortText = value[QStringLiteral("sortText")];
    item.sortText = sortText.isString() ? sortText.toString() : item.label;

    const QJsonValue edit = value[QStringLiteral("textEdit")];
    const QJsonValue insertText = value[QStringLiteral("insertText")];
    if (edit.isObject()) {
        item.insertText = edit[QStringLiteral("newText")].toString();
        // An InsertReplaceEdit has two ranges; inserting is the safer one.
        const QJsonValue range = edit[QStringLiteral("range")];
        item.range = parseRange(range.isObject() ? range : edit[QStringLiteral("insert")]);
    } else {
        item.insertText = insertText.isString() ? insertText.toString() : item.label;
    }

    const int kind = value[QStringLiteral("kind")].toInt();
    if (kind >= 1 && kind <= static_cast<int>(LspCompletionItem::Kind::TypeParameter))
        item.kind = static_cast<LspCompletionItem::Kind>(kind);
    return item;
}

// CompletionItem[], CompletionList or null. The items with the lowest sortText
// are kept.
LspCompletion parseCompletion(const QJsonValue &result)
{
    LspCompletion completion;
    const QJsonArray entries = result.isObject() ? result[QStringLiteral("items")].toArray()
                                                 : result.toArray();
    completion.incomplete = result[QStringLiteral("isIncomplete")].toBool();
    for (const QJsonValue &entry : entries) {
        if (std::optional<LspCompletionItem> item = parseCompletionItem(entry))
            completion.items.append(std::move(*item));
    }
    std::ranges::stable_sort(completion.items, {}, &LspCompletionItem::sortText);
    if (completion.items.size() > LspClient::kMaxCompletionItems) {
        completion.items.resize(LspClient::kMaxCompletionItems);
        completion.incomplete = true;
    }
    return completion;
}

LspDiagnostic parseDiagnostic(const QJsonValue &value)
{
    LspDiagnostic diagnostic;
    diagnostic.range = parseRange(value[QStringLiteral("range")]);
    const int severity = value[QStringLiteral("severity")].toInt();
    if (severity >= 1 && severity <= 4)
        diagnostic.severity = static_cast<LspDiagnostic::Severity>(severity);
    diagnostic.message = value[QStringLiteral("message")].toString();
    diagnostic.source = value[QStringLiteral("source")].toString();
    diagnostic.code = value[QStringLiteral("code")].toVariant().toString(); // number or string
    return diagnostic;
}

// Passes errors on and turns a result into the type the caller wants.
template <typename T>
LspClient::Handler<QJsonValue> parsed(T (*parse)(const QJsonValue &), LspClient::Handler<T> handler)
{
    return [parse, handler = std::move(handler)](const LspResult<QJsonValue> &result) {
        handler(result.transform(parse));
    };
}

} // namespace

LspClient::LspClient(const LspServerConfig &config, QObject *parent)
    : QObject(parent)
    , m_config(config)
{
    m_stopTimer.setSingleShot(true);
    connect(&m_stopTimer, &QTimer::timeout, this, [this] { finish(State::Stopped); });
}

LspClient::~LspClient()
{
    releaseProcess();
}

void LspClient::setState(State state)
{
    if (m_state == state)
        return;
    m_state = state;
    emit stateChanged(state);
}

// --- Server process ----------------------------------------------------------

void LspClient::start()
{
    if (m_state != State::Stopped && m_state != State::Failed)
        return;
    m_error.clear();
    if (!QDir::isAbsolutePath(m_config.projectRoot)) {
        fail(tr("The language server needs a project folder."));
        return;
    }
    const QString program = m_config.command.value(0);
    // Looked up here because inside the sandbox a missing program is just an exit.
    const QString executable = QStandardPaths::findExecutable(program);
    if (executable.isEmpty()) {
        fail(tr("Language server not found: %1").arg(program));
        return;
    }
    if (m_config.sandboxed && !PluginSandbox::available()) {
        fail(tr("Bubblewrap (bwrap) is not installed, so the language server cannot run "
                "in a sandbox."));
        return;
    }

    m_frames = {};
    m_stderrTail.clear();
    m_process = new QProcess(this);
    connect(m_process, &QProcess::started, this, &LspClient::initialize);
    connect(m_process, &QProcess::readyReadStandardOutput, this, &LspClient::onReadyRead);
    connect(m_process, &QProcess::readyReadStandardError, this, [this] {
        const QByteArray output = m_process->readAllStandardError();
        qCDebug(lcLsp, "%s", output.constData());
        m_stderrTail = (m_stderrTail + output).right(kStderrTailBytes);
    });
    connect(m_process, &QProcess::finished, this, &LspClient::onServerExit);
    connect(m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            fail(tr("The language server did not start: %1").arg(m_process->errorString()));
    });

    const QStringList argv = launchCommand(executable);
    m_process->setProcessEnvironment(PluginSandbox::environment());
    m_process->setWorkingDirectory(m_config.projectRoot);
    QProcess *process = m_process;
    setState(State::Starting);
    if (m_process == process) // else a slot called stop()
        process->start(argv.first(), argv.mid(1));
}

QStringList LspClient::launchCommand(const QString &executable) const
{
    QStringList command = m_config.command;
    command.first() = executable;
    if (!m_config.sandboxed)
        return command;
    // The sandbox shows a plugin its own directory read-only, which is just what
    // a server should get of the project. Without a network right it has none.
    PluginManifest server;
    server.directory = m_config.projectRoot;
    server.command = command;
    for (const QString &path : m_config.readOnlyPaths)
        server.sandboxPaths.append(path + QStringLiteral(":ro"));
    return PluginSandbox::wrap(server, QString(), {});
}

void LspClient::stop()
{
    if (m_state == State::Starting) {
        finish(State::Stopped);
        return;
    }
    if (!isServing())
        return;
    m_stopTimer.start(m_config.stopTimeout);
    setState(State::Stopping);
    failRequests(std::exchange(m_pending, {}));
    sendRequest(
        QStringLiteral("shutdown"), QJsonValue::Undefined,
        [this](const LspResult<QJsonValue> &) {
            if (m_state != State::Stopping || !m_process)
                return;
            sendNotification(QStringLiteral("exit"), QJsonValue::Undefined);
            m_process->closeWriteChannel();
        },
        m_config.stopTimeout);
}

void LspClient::onServerExit()
{
    QString reason =
        m_process->exitStatus() == QProcess::CrashExit
            ? tr("The language server crashed.")
            : tr("The language server ended with exit code %1.").arg(m_process->exitCode());
    const QByteArray lastLine = m_stderrTail.trimmed().split('\n').last().trimmed();
    if (!lastLine.isEmpty())
        reason += QLatin1Char('\n') + QString::fromLocal8Bit(lastLine);
    fail(reason);
}

void LspClient::fail(const QString &reason)
{
    if (m_state == State::Stopping) { // it was to end anyway
        finish(State::Stopped);
        return;
    }
    qCWarning(lcLsp, "%s", qPrintable(reason));
    m_error = reason;
    finish(State::Failed);
}

void LspClient::finish(State state)
{
    m_stopTimer.stop();
    releaseProcess();
    for (Document &document : m_documents)
        document.diagnostics.reset();
    m_completes = false;
    m_triggerCharacters.clear();
    const QHash<qint64, PendingRequest> requests = std::exchange(m_pending, {});
    setState(state);
    failRequests(requests);
}

void LspClient::failRequests(const QHash<qint64, PendingRequest> &requests)
{
    for (const PendingRequest &pending : requests)
        pending.handler(std::unexpected(
            LspError{LspError::Kind::Stopped, tr("The language server was stopped.")}));
}

// ~QProcess waits for the process to end, so a running one is killed and left to
// delete itself.
void LspClient::releaseProcess()
{
    QProcess *process = std::exchange(m_process, nullptr);
    if (!process)
        return;
    process->disconnect(this);
    process->setParent(nullptr);
    if (process->state() == QProcess::NotRunning) {
        process->deleteLater();
        return;
    }
    connect(process, &QProcess::stateChanged, process, [process](QProcess::ProcessState state) {
        if (state == QProcess::NotRunning)
            process->deleteLater();
    });
    process->kill();
}

// --- Handshake ---------------------------------------------------------------

void LspClient::initialize()
{
    const QJsonObject textDocument{
        {QStringLiteral("hover"),
         QJsonObject{{QStringLiteral("contentFormat"),
                      QJsonArray{QStringLiteral("markdown"), QStringLiteral("plaintext")}}}},
        // Plain text only, and nothing besides the text: no snippets, no other
        // edits, no commands, no later resolve.
        {QStringLiteral("completion"),
         QJsonObject{{QStringLiteral("completionItem"),
                      QJsonObject{{QStringLiteral("snippetSupport"), false},
                                  {QStringLiteral("insertReplaceSupport"), false}}}}},
        {QStringLiteral("definition"), QJsonObject{}},
        {QStringLiteral("references"), QJsonObject{}},
        {QStringLiteral("publishDiagnostics"),
         QJsonObject{{QStringLiteral("versionSupport"), true}}}};
    const QJsonObject capabilities{
        {QStringLiteral("general"),
         QJsonObject{{QStringLiteral("positionEncodings"), QJsonArray{QStringLiteral("utf-16")}}}},
        {QStringLiteral("textDocument"), textDocument}};
    const QString rootUri = toUri(m_config.projectRoot);
    const QJsonObject params{
        // Not our process id: a server that watches it cannot see it in the
        // sandbox and would end itself.
        {QStringLiteral("processId"), QJsonValue::Null},
        {QStringLiteral("clientInfo"),
         QJsonObject{{QStringLiteral("name"), QStringLiteral("AIditor")},
                     {QStringLiteral("version"), QStringLiteral(AIDITOR_VERSION)}}},
        {QStringLiteral("rootUri"), rootUri},
        {QStringLiteral("workspaceFolders"),
         QJsonArray{QJsonObject{{QStringLiteral("uri"), rootUri},
                                {QStringLiteral("name"), QDir(m_config.projectRoot).dirName()}}}},
        {QStringLiteral("capabilities"), capabilities}};
    sendRequest(
        QStringLiteral("initialize"), params,
        [this, process = m_process](const LspResult<QJsonValue> &result) {
            if (m_process != process) // ended, and a slot may have started the next one
                return;
            if (result)
                onInitialized((*result)[QStringLiteral("capabilities")].toObject());
            else
                fail(tr("The language server did not start: %1").arg(result.error().message));
        },
        m_config.startTimeout);
}

void LspClient::onInitialized(const QJsonObject &capabilities)
{
    // Either an object or just the kind of changes: 0 none, 1 full text,
    // 2 incremental, which allows the full text too.
    const QJsonValue sync = capabilities.value(QStringLiteral("textDocumentSync"));
    const int changeKind = sync.isObject() ? sync[QStringLiteral("change")].toInt() : sync.toInt();
    m_sendsChanges = changeKind != 0;
    m_sendsOpenClose =
        sync.isObject() ? sync[QStringLiteral("openClose")].toBool() : m_sendsChanges;

    const QJsonValue completion = capabilities.value(QStringLiteral("completionProvider"));
    m_completes = completion.isObject();
    m_triggerCharacters.clear();
    for (const QJsonValue &trigger : completion[QStringLiteral("triggerCharacters")].toArray()) {
        if (!trigger.toString().isEmpty())
            m_triggerCharacters.append(trigger.toString());
    }

    sendNotification(QStringLiteral("initialized"), QJsonObject{});
    for (auto it = m_documents.cbegin(); it != m_documents.cend(); ++it)
        sendOpen(it.key(), it.value());
    setState(State::Ready);
}

// --- Documents ---------------------------------------------------------------

void LspClient::openDocument(const QString &path, const QString &languageId, const QString &text)
{
    const QString key = QDir::cleanPath(path);
    if (m_documents.contains(key)) {
        changeDocument(path, text);
        return;
    }
    const Document document{languageId, text};
    m_documents.insert(key, document);
    if (isServing())
        sendOpen(key, document);
}

void LspClient::changeDocument(const QString &path, const QString &text)
{
    const QString key = QDir::cleanPath(path);
    const auto it = m_documents.find(key);
    if (it == m_documents.end())
        return;
    it->text = text;
    ++it->version;
    it->diagnostics.reset();
    if (!isServing() || !m_sendsChanges)
        return;
    QJsonObject id = documentId(key);
    id.insert(QStringLiteral("version"), it->version);
    sendNotification(QStringLiteral("textDocument/didChange"),
                     QJsonObject{{QStringLiteral("textDocument"), id},
                                 {QStringLiteral("contentChanges"),
                                  QJsonArray{QJsonObject{{QStringLiteral("text"), text}}}}});
}

void LspClient::closeDocument(const QString &path)
{
    const QString key = QDir::cleanPath(path);
    if (m_documents.remove(key) && isServing() && m_sendsOpenClose)
        sendNotification(QStringLiteral("textDocument/didClose"),
                         QJsonObject{{QStringLiteral("textDocument"), documentId(key)}});
}

std::optional<QList<LspDiagnostic>> LspClient::diagnostics(const QString &path) const
{
    return m_documents.value(QDir::cleanPath(path)).diagnostics;
}

int LspClient::documentVersion(const QString &path) const
{
    const auto it = m_documents.constFind(QDir::cleanPath(path));
    return it == m_documents.cend() ? 0 : it->version;
}

void LspClient::sendOpen(const QString &path, const Document &document)
{
    if (!m_sendsOpenClose)
        return;
    QJsonObject item = documentId(path);
    item.insert(QStringLiteral("languageId"), document.languageId);
    item.insert(QStringLiteral("version"), document.version);
    item.insert(QStringLiteral("text"), document.text);
    sendNotification(QStringLiteral("textDocument/didOpen"),
                     QJsonObject{{QStringLiteral("textDocument"), item}});
}

// --- Requests ----------------------------------------------------------------

void LspClient::hover(const QString &path, LspPosition position, Handler<LspHover> handler)
{
    request(QStringLiteral("textDocument/hover"), positionParams(path, position),
            parsed(&parseHover, std::move(handler)));
}

void LspClient::completion(const QString &path, LspPosition position,
                           Handler<LspCompletion> handler)
{
    const int version = documentVersion(path);
    if (isServing() && !m_completes) {
        QMetaObject::invokeMethod(
            this, [handler = std::move(handler), version] { handler(LspCompletion{{}, false, version}); },
            Qt::QueuedConnection);
        return;
    }
    request(QStringLiteral("textDocument/completion"), positionParams(path, position),
            [handler = std::move(handler), version](const LspResult<QJsonValue> &result) {
                handler(result.transform([version](const QJsonValue &value) {
                    LspCompletion completion = parseCompletion(value);
                    completion.documentVersion = version;
                    return completion;
                }));
            });
}

void LspClient::definition(const QString &path, LspPosition position,
                           Handler<QList<LspLocation>> handler)
{
    request(QStringLiteral("textDocument/definition"), positionParams(path, position),
            parsed(&parseLocations, std::move(handler)));
}

void LspClient::references(const QString &path, LspPosition position,
                           Handler<QList<LspLocation>> handler)
{
    QJsonObject params = positionParams(path, position);
    params.insert(QStringLiteral("context"),
                  QJsonObject{{QStringLiteral("includeDeclaration"), true}});
    request(QStringLiteral("textDocument/references"), params,
            parsed(&parseLocations, std::move(handler)));
}

void LspClient::request(const QString &method, const QJsonObject &params,
                        Handler<QJsonValue> handler)
{
    if (isServing()) {
        sendRequest(method, params, std::move(handler), m_config.requestTimeout);
        return;
    }
    QMetaObject::invokeMethod(
        this,
        [handler = std::move(handler)] {
            handler(std::unexpected(
                LspError{LspError::Kind::NotReady, tr("The language server is not ready.")}));
        },
        Qt::QueuedConnection);
}

void LspClient::sendRequest(const QString &method, const QJsonValue &params,
                            Handler<QJsonValue> handler, std::chrono::milliseconds timeout)
{
    const qint64 id = m_nextId++;
    m_pending.insert(id, {std::move(handler), m_received});
    QTimer::singleShot(timeout, this, [this, id] { onTimeout(id); });
    write({{QStringLiteral("id"), id},
           {QStringLiteral("method"), method},
           {QStringLiteral("params"), params}});
}

void LspClient::onTimeout(qint64 id)
{
    const auto it = m_pending.constFind(id);
    if (it == m_pending.cend())
        return;
    const PendingRequest pending = *it;
    m_pending.erase(it);
    if (isServing()) {
        sendNotification(QStringLiteral("$/cancelRequest"),
                         QJsonObject{{QStringLiteral("id"), id}});
        if (pending.receivedBefore == m_received)
            setState(State::NotResponding);
    }
    pending.handler(std::unexpected(
        LspError{LspError::Kind::Timeout, tr("The language server did not answer in time.")}));
}

// --- Messages ----------------------------------------------------------------

void LspClient::sendNotification(const QString &method, const QJsonValue &params)
{
    write({{QStringLiteral("method"), method}, {QStringLiteral("params"), params}});
}

void LspClient::write(QJsonObject message)
{
    if (!m_process)
        return;
    if (m_process->bytesToWrite() > m_config.maxQueuedBytes) {
        // Later, because this may run inside a request call.
        QMetaObject::invokeMethod(
            this,
            [this, process = QPointer<QProcess>(m_process)] {
                if (process && process == m_process)
                    fail(tr("The language server does not read its input."));
            },
            Qt::QueuedConnection);
        return;
    }
    message.insert(QStringLiteral("jsonrpc"), QStringLiteral("2.0"));
    m_process->write(LspFrameParser::encode(QJsonDocument(message).toJson(QJsonDocument::Compact)));
}

void LspClient::onReadyRead()
{
    const QProcess *process = m_process;
    m_frames.append(m_process->readAllStandardOutput());
    while (const std::optional<QByteArray> content = m_frames.next()) {
        ++m_received;
        if (m_state == State::NotResponding)
            setState(State::Ready);
        handleMessage(*content);
        if (m_process != process) // a handler or slot ended the server
            return;
    }
    if (!m_frames.error().isEmpty())
        fail(tr("The language server sent invalid data: %1").arg(m_frames.error()));
}

void LspClient::handleMessage(const QByteArray &content)
{
    QJsonParseError parseError{};
    const QJsonDocument document = QJsonDocument::fromJson(content, &parseError);
    if (!document.isObject()) {
        qCWarning(lcLsp, "ignored a message that is no JSON object: %s",
                  qPrintable(parseError.errorString()));
        return;
    }
    const QJsonObject message = document.object();
    const QJsonValue id = message.value(QStringLiteral("id"));
    const QString method = message.value(QStringLiteral("method")).toString();

    if (!method.isEmpty()) {
        if (!id.isUndefined()) {
            // A server may wait for an answer, so it gets one for everything.
            write({{QStringLiteral("id"), id},
                   {QStringLiteral("error"),
                    QJsonObject{{QStringLiteral("code"), kMethodNotFound},
                                {QStringLiteral("message"),
                                 QStringLiteral("not supported: %1").arg(method)}}}});
        } else if (method == QLatin1String("textDocument/publishDiagnostics")) {
            handleDiagnostics(message.value(QStringLiteral("params")).toObject());
        }
        return;
    }

    const auto it = m_pending.constFind(id.toInteger(-1));
    if (it == m_pending.cend())
        return; // too late, or never asked
    const Handler<QJsonValue> handler = it->handler;
    m_pending.erase(it);
    const QJsonValue error = message.value(QStringLiteral("error"));
    if (error.isObject())
        handler(std::unexpected(LspError{LspError::Kind::Server,
                                         error[QStringLiteral("message")].toString(),
                                         error[QStringLiteral("code")].toInt()}));
    else
        handler(message.value(QStringLiteral("result")));
}

void LspClient::handleDiagnostics(const QJsonObject &params)
{
    const QString path = fromUri(params.value(QStringLiteral("uri")));
    if (path.isEmpty())
        return;
    // Positions in an older text would be wrong; the server sends new ones.
    const QJsonValue version = params.value(QStringLiteral("version"));
    const auto document = m_documents.find(path);
    if (document != m_documents.end() && version.isDouble() && version.toInt() < document->version)
        return;

    QList<LspDiagnostic> diagnostics;
    for (const QJsonValue &entry : params.value(QStringLiteral("diagnostics")).toArray())
        diagnostics.append(parseDiagnostic(entry));
    if (document != m_documents.end())
        document->diagnostics = diagnostics;
    emit diagnosticsPublished(path, diagnostics);
}
