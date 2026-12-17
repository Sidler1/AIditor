#pragma once

#include <QHash>
#include <QObject>
#include <QTimer>
#include <QVariantMap>

#include <functional>
#include <optional>

#include "lsp/LspClient.h"

class EditorWidget;

// Connects the editors of a window to the language servers of the open project.
// Starts a server with the first file that needs it, reports changes, and
// passes diagnostics, hover texts, completions, definitions and references on.
//
// Every question is asynchronous. An answer that arrives after the text has
// changed is dropped. Without a server an editor stays as it is.
class LanguageFeatures : public QObject {
    Q_OBJECT

public:
    enum class Search : std::uint8_t { Definition, References };
    Q_ENUM(Search)

    using ServerConfig = std::function<std::optional<LspServerConfig>(const QString &languageId,
                                                                      const QString &projectRoot)>;

    explicit LanguageFeatures(QObject *parent = nullptr);

    // Where the servers come from, LspServers::config() by default.
    void setServerConfig(ServerConfig serverConfig);
    // Ends the servers of the previous project. Without a project there are none.
    void setProjectRoot(const QString &root);
    // Starts all servers again if their settings have changed.
    void applySettings();
    // Starts all servers again, also those that failed.
    void restart();

    void addEditor(EditorWidget *editor);
    // Whether a server answers questions about the file of this editor.
    bool isAvailable(const EditorWidget *editor) const;
    // The server for questions about an open file, after it was told about all
    // changes. nullptr if there is none, or if the file no longer has this text.
    LspClient *clientFor(const QString &path, const QString &text);
    // Looks up the symbol at an offset and reports it with found().
    void search(Search what, EditorWidget *editor, int offset);

signals:
    // The places are never empty.
    void found(LanguageFeatures::Search what, EditorWidget *editor, const QString &symbol,
               const QList<LspLocation> &places);
    void availabilityChanged();
    // Something the user should know, in one line.
    void message(const QString &text);

private:
    struct Document {
        QString path;
        QString languageId;
        LspClient *client = nullptr; // nullptr: the file has no server
        bool changed = false;        // the server does not know the current text
        // Tells whether an answer is about the current text. QTextDocument::revision()
        // cannot, since it also counts new colors.
        quint64 lastChange = 0;

        bool isSameFile(const Document &other) const
        {
            return path == other.path && languageId == other.languageId && client == other.client;
        }
    };

    void refresh(EditorWidget *editor);
    LspClient *clientFor(const EditorWidget *editor);
    LspClient *clientForLanguage(const QString &languageId);
    void sendChanges();
    void requestHover(EditorWidget *editor, int offset);
    void requestCompletion(EditorWidget *editor, int offset);
    void updateNavigation(EditorWidget *editor, const LspClient *client);
    void onStateChanged(LspClient *client, const QString &name, LspClient::State state);
    void onDiagnostics(const LspClient *client, const QString &path,
                       const QList<LspDiagnostic> &diagnostics);

    ServerConfig m_serverConfig;
    QString m_root;         // clean path
    QVariantMap m_settings; // LspServers::storedSettings() of the running servers
    QHash<EditorWidget *, Document> m_documents;
    QHash<QString, LspClient *> m_clientOfLanguage; // nullptr: no server
    QHash<QStringList, LspClient *> m_clients;      // by command; C and C++ share one
    QTimer m_changeTimer;
    quint64 m_changes = 0; // in all texts
    quint64 m_lastSearch = 0;
};
