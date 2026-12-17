#pragma once

#include <QDockWidget>
#include <QList>
#include <QSet>

#include <functional>
#include <optional>
#include <utility>

#include "ai/ContextBuilder.h"
#include "ai/PackageBuilder.h"

class QComboBox;
class QJsonObject;
class QJsonValue;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QScrollArea;
class QStackedWidget;
class QTimer;
class QToolButton;
class QVBoxLayout;
class AssistantMessageWidget;
class DockTitleBar;
class MemoryService;
class PluginHost;
class PluginProcess;

// Chat panel served by any running plugin with the "assistant" capability.
// Prompts go out as finished packages ("assistant.run"), or as plain text
// ("assistant.prompt") to a plugin without the assistant protocol. Streamed
// answer chunks come back as "assistant.delta" notifications referencing the
// request id.
//
// The transcript renders one widget per message (role caption + markdown body
// + syntax-highlighted code blocks) inside a scroll area; streamed deltas only
// update the last message, see AssistantMessageWidget.
class AssistantDock : public QDockWidget {
    Q_OBJECT

public:
    explicit AssistantDock(PluginHost *host, QWidget *parent = nullptr);

    // What a free prompt is sent with; nullopt if that is not possible now.
    using ChatSource = std::function<std::optional<PackageInput>(const QString &text)>;
    void setChatSource(ChatSource source)
    {
        m_chatSource = std::move(source);
    }

    // Chooses the context of a run and calls the handler later, see
    // ContextBuilder::request(). Asked only for actions that want it.
    using ContextSource =
        std::function<void(const PackageInput &input, const ContextBuilder::Handler &handler)>;
    void setContextSource(ContextSource source)
    {
        m_contextSource = std::move(source);
    }

    // Where the notes of a run come from. Without it an assistant gets none.
    void setMemory(MemoryService *memory);

    // Shows the dock with the instruction of this action in the input, ready to be
    // changed and sent. Sending uses the context and rights given here, unless the
    // user empties the input first.
    void setPrompt(const PackageInput &prepared);

signals:
    // Empty-state "Enable an assistant plugin" link: the window owns the
    // Plugins menu, so it pops it up.
    void pluginsMenuRequested();
    // The link about waiting suggestions: the window owns the settings.
    void memoryRequested();
    // The run was stopped or has failed, so what it suggested is incomplete.
    void runDiscarded(const QString &runId);

protected:
    // Enter in the input sends; Shift+Enter inserts a newline.
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    // Steps of the constructor, in this order.
    void setupBusyTimer();
    DockTitleBar *createTitleBar();
    void setupButtons(); // Send and Stop
    void setupTranscript();
    void fillTitleBar(DockTitleBar *titleBar); // "New conversation" and the plugin selector
    void setupEmptyState();
    void setupInput();
    void setupStatusStrip();
    void setupNotices(); // the notice and the memory link above the input
    void createLayout();
    void connectSignals();

    void onPluginStarted(PluginProcess *plugin);
    void onPluginStopped(PluginProcess *plugin);
    void refreshPlugins();
    void sendPrompt();
    // Sends this as a run. If that is not possible, the user is told why and the
    // text stays in the input.
    void startRun(PluginProcess *plugin, PackageInput input, const QString &text);
    // Moves the sent text from the input to the transcript and waits for the answer.
    void beginTurn(PluginProcess *plugin, const QString &text);
    void setBusy(bool busy);
    // Says above the input why nothing was sent; an empty text hides it.
    void showNotice(const QString &text);
    // Takes the plugin's answer to a prompt or run.
    void handleAnswer(const QJsonValue &result, const QJsonObject &error);
    void finishTurn();
    // Stop button: while the context is chosen, nothing has been sent and the text
    // just stays in the input. Later it asks the plugin to abort the running prompt; the prompt's
    // reply (error "cancelled") then ends the turn through the normal path.
    void cancelPrompt();
    // The assistant currently selected in the title-bar combo (the one that
    // owns the status strip and receives setModel/newSession).
    PluginProcess *selectedPlugin() const;
    // Defensive parse of an "assistant.status" notification (untrusted plugin
    // input): validates types/ranges, elides long strings, ignores junk.
    void handleStatus(const QJsonObject &params);
    void resetStatus();        // forget everything (plugin changed/stopped)
    void updateStatusStrip();  // re-render combo + labels from the cached state
    void startNewConversation();
    void updateMemoryLink();
    // Appends a message widget (before the trailing stretch) and makes it the
    // streaming target; caps the transcript length.
    AssistantMessageWidget *addMessage(const QString &role, bool accent);
    void updateInputHeight(); // grows the input with its content, 1–6 lines
    // Animated "·/··/···" placeholder in the reply message while waiting for
    // the first delta (or the full reply).
    void startBusyIndicator();
    void advanceBusyIndicator();
    void stopBusyIndicator();
    // AIDITOR_FAKE_TRANSCRIPT=1: renders a canned conversation (and shows the
    // input without a plugin) so transcript styling can be reviewed headless.
    void populateFakeTranscript();

    PluginHost *m_host;
    QComboBox *m_pluginBox;
    QToolButton *m_newButton; // title-bar "New conversation" action
    QStackedWidget *m_transcriptStack; // empty-state hint vs transcript
    QWidget *m_emptyState;             // icon + title + body + action, centered
    QLabel *m_emptyTitle;
    QLabel *m_emptyBody;
    QPushButton *m_emptyAction = nullptr; // "Enable an assistant plugin" link
    QPushButton *m_promptChip = nullptr;  // sample prompt pre-filling the input
    QScrollArea *m_scroll;
    QWidget *m_scrollBody;
    QVBoxLayout *m_messages; // message widgets + one trailing stretch item
    AssistantMessageWidget *m_lastMessage = nullptr;
    // Assistants that were stopped only to start again, and the one of them that was
    // selected. A restart neither opens the dock nor selects another assistant.
    QSet<QString> m_restarting;
    QString m_selectedBefore;
    QPlainTextEdit *m_input;
    QPushButton *m_sendButton;
    QPushButton *m_stopButton; // enabled only while a prompt is running
    QLabel *m_notice;          // why the text was not sent; hidden otherwise
    QPushButton *m_memoryLink; // hidden while the memory has nothing to say

    // Status strip between transcript and input, fed by "assistant.status".
    QWidget *m_statusBar;
    QComboBox *m_modelBox;
    QLabel *m_contextLabel;
    QLabel *m_costLabel;

    // Last accepted status values (-1 / empty = never reported, keep hidden).
    struct ModelEntry {
        QString id;
        QString name;
        qint64 context = 0;
        bool operator==(const ModelEntry &) const = default;
    };
    QList<ModelEntry> m_models;
    QString m_statusModel;
    QString m_sessionId;
    QString m_statusPluginId;  // whose status the strip is showing
    double m_costUsd = -1.0;
    double m_turnCostUsd = -1.0;
    qint64 m_contextUsed = -1;
    qint64 m_contextWindow = 0;
    bool m_statusReceived = false;
    bool m_contextWarning = false; // repolish only when this flips

    bool m_busy = false;
    bool m_cancelling = false; // assistant.cancel sent, reply still pending
    bool m_streamed = false;
    bool m_pinnedToBottom = true; // autoscroll only while already at the bottom
    bool m_fakeTranscript = false;
    PluginProcess *m_activePlugin = nullptr; // also null while the context is chosen
    quint64 m_contextRequest = 0;            // the last one; an older one is not wanted any more
    qint64 m_activeRequestId = -1;

    ChatSource m_chatSource;
    ContextSource m_contextSource;
    MemoryService *m_memory = nullptr;
    std::optional<PackageInput> m_prepared; // the action the input came from
    int m_preparedUndoSteps = 0;            // of the input, right after it came
    QString m_run;                          // empty for a plain prompt
    QString m_conversation;                 // empty until the first run
    int m_turn = 0;
    QString m_pickedModel; // empty: the plugin decides

    QTimer *m_busyTimer; // drives the placeholder animation
    int m_busyPhase = 0;
};
