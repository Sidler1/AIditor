#pragma once

#include <QHash>
#include <QJsonObject>
#include <QJsonValue>
#include <QObject>
#include <QStringList>
#include <QTimer>

#include <chrono>
#include <functional>
#include <optional>

#include "LspFrameParser.h"
#include "LspTypes.h"

class QProcess;

struct LspServerConfig {
    QStringList command; // argv; argv[0] is a path or found in the PATH
    QString projectRoot; // absolute

    // The server runs in the plugin sandbox: no network, the project read-only.
    // readOnlyPaths adds what lies outside the system directories ("~" ok), e.g.
    // a server in the home folder. Only switch the sandbox off if the user agreed.
    QStringList readOnlyPaths;
    bool sandboxed = true;

    std::chrono::milliseconds startTimeout{30000};
    std::chrono::milliseconds requestTimeout{10000};
    std::chrono::milliseconds stopTimeout{2000};
    // A server that leaves more than this unread counts as failed.
    qint64 maxQueuedBytes = 64 * 1024 * 1024;
};

// One language server and its open documents. Nothing here waits for the server,
// and whatever goes wrong with it ends in a state and in failed requests.
//
// Every request calls its handler exactly once, never before the request call
// returns. Only the destructor drops open requests without a call. As in a
// slot, delete the client with deleteLater() inside a handler.
class LspClient : public QObject {
    Q_OBJECT

public:
    enum class State : std::uint8_t {
        Stopped,
        Starting, // until the server has answered "initialize"
        Ready,
        NotResponding, // silent for a whole request timeout; any message ends this
        Stopping,
        Failed, // see errorString()
    };
    Q_ENUM(State)

    template <typename T>
    using Handler = std::function<void(const LspResult<T> &result)>;

    explicit LspClient(const LspServerConfig &config, QObject *parent = nullptr);
    ~LspClient() override;

    State state() const
    {
        return m_state;
    }
    // Why the state is Failed, for the user.
    QString errorString() const
    {
        return m_error;
    }

    // Only has an effect in the states Stopped and Failed.
    void start();
    // Ends the server with the LSP handshake, or by force after stopTimeout.
    void stop();

    // Allowed in every state: the client keeps the documents and opens them when
    // the server is ready, also after a restart.
    void openDocument(const QString &path, const QString &languageId, const QString &text);
    void changeDocument(const QString &path, const QString &text);
    void closeDocument(const QString &path);
    // The latest diagnostics for the current text of an open document. nullopt
    // until the server has reported on that text, and after the server has ended.
    std::optional<QList<LspDiagnostic>> diagnostics(const QString &path) const;
    // Counts the texts of an open document from 1; 0 if it is not open.
    int documentVersion(const QString &path) const;

    // Whether the ready server completes, and the characters after which it
    // offers to. Both empty until it is ready.
    bool supportsCompletion() const
    {
        return m_completes;
    }
    QStringList completionTriggerCharacters() const
    {
        return m_triggerCharacters;
    }

    void hover(const QString &path, LspPosition position, Handler<LspHover> handler);
    // At most kMaxCompletionItems items. An empty list if the server does not
    // complete.
    void completion(const QString &path, LspPosition position, Handler<LspCompletion> handler);
    static constexpr int kMaxCompletionItems = 200;
    void definition(const QString &path, LspPosition position, Handler<QList<LspLocation>> handler);
    // Includes the declaration.
    void references(const QString &path, LspPosition position, Handler<QList<LspLocation>> handler);

signals:
    void stateChanged(LspClient::State state);
    // Replaces all earlier diagnostics of this file.
    void diagnosticsPublished(const QString &path, const QList<LspDiagnostic> &diagnostics);

private:
    struct Document {
        QString languageId;
        QString text;
        int version = 1;
        std::optional<QList<LspDiagnostic>> diagnostics = {};
    };
    struct PendingRequest {
        Handler<QJsonValue> handler;
        quint64 receivedBefore; // m_received when it was sent
    };

    bool isServing() const
    {
        return m_state == State::Ready || m_state == State::NotResponding;
    }
    void setState(State state);
    QStringList launchCommand(const QString &executable) const;
    void initialize();
    void onInitialized(const QJsonObject &capabilities);
    void fail(const QString &reason);
    void finish(State state);
    void failRequests(const QHash<qint64, PendingRequest> &requests);
    void releaseProcess();

    void onReadyRead();
    void onServerExit();
    void onTimeout(qint64 id);
    void handleMessage(const QByteArray &content);
    void handleDiagnostics(const QJsonObject &params);

    void request(const QString &method, const QJsonObject &params, Handler<QJsonValue> handler);
    void sendRequest(const QString &method, const QJsonValue &params, Handler<QJsonValue> handler,
                     std::chrono::milliseconds timeout);
    void sendNotification(const QString &method, const QJsonValue &params);
    void sendOpen(const QString &path, const Document &document);
    void write(QJsonObject message);

    LspServerConfig m_config;
    State m_state = State::Stopped;
    QString m_error;
    QProcess *m_process = nullptr;
    LspFrameParser m_frames;
    QByteArray m_stderrTail;
    QTimer m_stopTimer;
    qint64 m_nextId = 1; // never reset, so an old timeout cannot hit a new request
    quint64 m_received = 0;
    QHash<qint64, PendingRequest> m_pending;
    QHash<QString, Document> m_documents; // by clean path
    bool m_sendsOpenClose = false;
    bool m_sendsChanges = false;
    bool m_completes = false;
    QStringList m_triggerCharacters;
};
