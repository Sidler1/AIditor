#include "LanguageFeatures.h"

#include "EditorWidget.h"
#include "Language.h"
#include "TextPositions.h"
#include "lsp/LspServers.h"

#include <QDir>
#include <QFileInfo>
#include <QPointer>
#include <QTextBlock>
#include <QTextDocument>

#include <utility>

namespace {

// After the last key, since each change sends the whole text.
constexpr std::chrono::milliseconds kChangeDelay{300};
// Characters. Sending a larger text would be noticeable while typing.
constexpr int kMaxTextSize = 1'000'000;

bool isInside(const QString &path, const QString &folder)
{
    return path.startsWith(folder.endsWith(QLatin1Char('/')) ? folder : folder + QLatin1Char('/'));
}

bool isServing(const LspClient *client)
{
    return client && (client->state() == LspClient::State::Ready ||
                      client->state() == LspClient::State::NotResponding);
}

} // namespace

LanguageFeatures::LanguageFeatures(QObject *parent)
    : QObject(parent)
    , m_serverConfig(&LspServers::config)
    , m_settings(LspServers::storedSettings())
{
    m_changeTimer.setSingleShot(true);
    m_changeTimer.setInterval(kChangeDelay);
    connect(&m_changeTimer, &QTimer::timeout, this, &LanguageFeatures::sendChanges);
}

void LanguageFeatures::setServerConfig(ServerConfig serverConfig)
{
    m_serverConfig = std::move(serverConfig);
    restart();
}

void LanguageFeatures::setProjectRoot(const QString &root)
{
    const QString path = root.isEmpty() ? QString() : QDir::cleanPath(QDir(root).absolutePath());
    if (path == m_root)
        return;
    m_root = path;
    restart();
}

void LanguageFeatures::applySettings()
{
    if (m_settings != LspServers::storedSettings())
        restart();
}

void LanguageFeatures::restart()
{
    m_settings = LspServers::storedSettings();
    ++m_lastSearch; // no answer is wanted any more
    for (LspClient *client : std::as_const(m_clients)) {
        client->disconnect(this);
        client->deleteLater(); // ends the process
    }
    m_clients.clear();
    m_clientOfLanguage.clear();
    const QList<EditorWidget *> editors = m_documents.keys();
    for (EditorWidget *editor : editors) {
        m_documents.insert(editor, {}); // the old client is gone
        editor->setDiagnostics({});
        refresh(editor);
    }
    emit availabilityChanged();
}

// --- Documents ---------------------------------------------------------------

void LanguageFeatures::addEditor(EditorWidget *editor)
{
    m_documents.insert(editor, {});
    connect(editor, &EditorWidget::filePathChanged, this, [this, editor] { refresh(editor); });
    connect(editor, &EditorWidget::languageChanged, this, [this, editor] { refresh(editor); });
    connect(editor->document(), &QTextDocument::contentsChange, this, [this, editor] {
        const auto document = m_documents.find(editor);
        if (document == m_documents.end() || !document->client)
            return;
        ++m_changes;
        document->changed = true;
        document->lastChange = m_changes;
        m_changeTimer.start();
    });
    connect(editor, &EditorWidget::hoverRequested, this,
            [this, editor](int offset) { requestHover(editor, offset); });
    connect(editor, &EditorWidget::definitionRequested, this,
            [this, editor](int offset) { search(Search::Definition, editor, offset); });
    connect(editor, &EditorWidget::completionRequested, this,
            [this, editor](int offset) { requestCompletion(editor, offset); });
    connect(editor, &QObject::destroyed, this, [this, editor] {
        const Document document = m_documents.take(editor);
        if (document.client)
            document.client->closeDocument(document.path);
    });
    refresh(editor);
}

// Opens the file of the editor at the server it belongs to now.
void LanguageFeatures::refresh(EditorWidget *editor)
{
    const Document document{QDir::cleanPath(editor->filePath()), editor->language()->id,
                            clientFor(editor)};
    const Document old = m_documents.value(editor);
    if (document.isSameFile(old))
        return;
    if (old.client)
        old.client->closeDocument(old.path);
    m_documents.insert(editor, document);
    editor->setDiagnostics({});
    if (document.client)
        document.client->openDocument(document.path, document.languageId, editor->exactText());
    updateNavigation(editor, document.client);
    emit availabilityChanged();
}

LspClient *LanguageFeatures::clientFor(const EditorWidget *editor)
{
    if (m_root.isEmpty() || editor->filePath().isEmpty() || editor->isLargeFileMode() ||
        editor->document()->characterCount() > kMaxTextSize)
        return nullptr;
    // Only files the server can read: the project, and the system headers a
    // definition leads to.
    const QString path = QDir::cleanPath(editor->filePath());
    if (!isInside(path, m_root) && !isInside(path, QStringLiteral("/usr")))
        return nullptr;
    return clientForLanguage(editor->language()->id);
}

LspClient *LanguageFeatures::clientForLanguage(const QString &languageId)
{
    if (const auto it = m_clientOfLanguage.constFind(languageId); it != m_clientOfLanguage.cend())
        return *it;
    const std::optional<LspServerConfig> config = m_serverConfig(languageId, m_root);
    LspClient *client = config ? m_clients.value(config->command) : nullptr;
    const bool isNew = config && !client;
    if (isNew) {
        client = new LspClient(*config, this);
        m_clients.insert(config->command, client);
    }
    m_clientOfLanguage.insert(languageId, client);
    if (isNew) {
        const QString name = QFileInfo(config->command.first()).fileName();
        connect(
            client, &LspClient::stateChanged, this,
            [this, client, name](LspClient::State state) { onStateChanged(client, name, state); });
        connect(client, &LspClient::diagnosticsPublished, this,
                [this, client](const QString &path, const QList<LspDiagnostic> &diagnostics) {
                    onDiagnostics(client, path, diagnostics);
                });
        client->start();
    }
    return client;
}

void LanguageFeatures::sendChanges()
{
    m_changeTimer.stop();
    const QList<EditorWidget *> editors = m_documents.keys();
    for (EditorWidget *editor : editors) {
        // A failed server gets the text when it is started again.
        if (!m_documents[editor].changed ||
            m_documents[editor].client->state() == LspClient::State::Failed)
            continue;
        m_documents[editor].changed = false;
        refresh(editor); // the text may have become too large
        if (const Document document = m_documents.value(editor); document.client)
            document.client->changeDocument(document.path, editor->exactText());
    }
}

// --- Answers -----------------------------------------------------------------

void LanguageFeatures::onStateChanged(LspClient *client, const QString &name,
                                      LspClient::State state)
{
    const QList<EditorWidget *> editors = m_documents.keys();
    for (EditorWidget *editor : editors) {
        if (m_documents[editor].client != client)
            continue;
        updateNavigation(editor, client);
        if (state == LspClient::State::Failed)
            editor->setDiagnostics({}); // nobody keeps them up to date
    }
    emit availabilityChanged();
    if (state == LspClient::State::Failed)
        emit message(tr("%1: %2").arg(name, client->errorString().simplified()));
}

void LanguageFeatures::onDiagnostics(const LspClient *client, const QString &path,
                                     const QList<LspDiagnostic> &diagnostics)
{
    for (auto it = m_documents.cbegin(); it != m_documents.cend(); ++it) {
        // After a change the positions belong to the old text. The server sends
        // new ones when it gets the change.
        if (it->client == client && it->path == path && !it->changed)
            it.key()->setDiagnostics(diagnostics);
    }
}

void LanguageFeatures::requestHover(EditorWidget *editor, int offset)
{
    if (!isAvailable(editor))
        return;
    sendChanges();
    const Document document = m_documents.value(editor);
    if (!document.client)
        return;
    document.client->hover(document.path, TextPositions::fromOffset(editor->document(), offset),
                           [this, target = QPointer(editor), offset,
                            change = document.lastChange](const LspResult<LspHover> &result) {
                               if (result && target &&
                                   m_documents.value(target).lastChange == change)
                                   target->showHover(offset, *result);
                           });
}

void LanguageFeatures::requestCompletion(EditorWidget *editor, int offset)
{
    if (!isAvailable(editor))
        return;
    sendChanges();
    const Document document = m_documents.value(editor);
    if (!document.client)
        return;
    document.client->completion(
        document.path, TextPositions::fromOffset(editor->document(), offset),
        [this, target = QPointer(editor), offset,
         change = document.lastChange](const LspResult<LspCompletion> &result) {
            if (!target)
                return;
            if (m_documents.value(target).lastChange != change)
                target->retryCompletion(offset); // the positions are those of an older text
            else
                target->showCompletion(offset, result.value_or(LspCompletion{}));
        });
}

void LanguageFeatures::updateNavigation(EditorWidget *editor, const LspClient *client)
{
    const bool serving = isServing(client);
    editor->setCodeNavigation(serving);
    editor->setCompletionTriggers(serving ? client->completionTriggerCharacters() : QStringList());
}

bool LanguageFeatures::isAvailable(const EditorWidget *editor) const
{
    return isServing(m_documents.value(const_cast<EditorWidget *>(editor)).client);
}

LspClient *LanguageFeatures::clientFor(const QString &path, const QString &text)
{
    sendChanges();
    const QString cleanPath = QDir::cleanPath(path);
    for (auto it = m_documents.cbegin(); it != m_documents.cend(); ++it) {
        if (it->path == cleanPath && isServing(it->client) && it.key()->exactText() == text)
            return it->client;
    }
    return nullptr;
}

void LanguageFeatures::search(Search what, EditorWidget *editor, int offset)
{
    if (!isAvailable(editor))
        return;
    sendChanges();
    const Document document = m_documents.value(editor);
    const TextPositions::Range word = TextPositions::wordAt(editor->document(), offset);
    if (!document.client || word.start == word.end)
        return;
    const LspPosition start = TextPositions::fromOffset(editor->document(), word.start);
    const QString symbol = editor->document()
                               ->findBlock(word.start)
                               .text()
                               .mid(start.character, word.end - word.start);

    const auto handler = [this, what, symbol, id = ++m_lastSearch, target = QPointer(editor),
                          change =
                              document.lastChange](const LspResult<QList<LspLocation>> &result) {
        if (id != m_lastSearch || !target || m_documents.value(target).lastChange != change)
            return;
        if (!result)
            emit message(result.error().message.simplified());
        else if (result->isEmpty())
            emit message((what == Search::Definition ? tr("No definition of “%1” found")
                                                     : tr("No references to “%1” found"))
                             .arg(symbol));
        else
            emit found(what, target, symbol, *result);
    };
    const LspPosition position = TextPositions::fromOffset(editor->document(), offset);
    if (what == Search::Definition)
        document.client->definition(document.path, position, handler);
    else
        document.client->references(document.path, position, handler);
}
