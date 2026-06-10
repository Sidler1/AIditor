#pragma once

#include <QDockWidget>

class QComboBox;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class PluginHost;
class PluginProcess;

// Chat panel served by any running plugin with the "assistant" capability.
// Prompts go out as "assistant.prompt" requests; streamed answer chunks come
// back as "assistant.delta" notifications referencing the request id.
class AssistantDock : public QDockWidget {
    Q_OBJECT

public:
    explicit AssistantDock(PluginHost *host, QWidget *parent = nullptr);

private:
    void onPluginStarted(PluginProcess *plugin);
    void refreshPlugins();
    void sendPrompt();
    void finishTurn();
    void appendInline(const QString &text);

    PluginHost *m_host;
    QComboBox *m_pluginBox;
    QPlainTextEdit *m_transcript;
    QLineEdit *m_input;
    QPushButton *m_sendButton;

    bool m_busy = false;
    bool m_streamed = false;
    PluginProcess *m_activePlugin = nullptr;
    qint64 m_activeRequestId = -1;
};
