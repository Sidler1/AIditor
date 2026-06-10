#include "AssistantDock.h"

#include "plugins/PluginHost.h"
#include "plugins/PluginProcess.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QJsonObject>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

AssistantDock::AssistantDock(PluginHost *host, QWidget *parent)
    : QDockWidget(tr("Assistant"), parent)
    , m_host(host)
    , m_pluginBox(new QComboBox(this))
    , m_transcript(new QPlainTextEdit(this))
    , m_input(new QLineEdit(this))
    , m_sendButton(new QPushButton(tr("Send"), this))
{
    setObjectName(QStringLiteral("AssistantDock"));

    // Styled as the accent (primary) button by the central stylesheet.
    m_sendButton->setObjectName(QStringLiteral("accentButton"));
    m_transcript->setReadOnly(true);
    m_transcript->setFrameShape(QFrame::NoFrame);
    // Bound memory over a long session; keeps the most recent exchanges.
    m_transcript->setMaximumBlockCount(20000);
    m_pluginBox->setPlaceholderText(tr("No assistant plugin running"));

    auto *body = new QWidget(this);
    auto *layout = new QVBoxLayout(body);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(8);
    auto *inputRow = new QHBoxLayout;
    inputRow->setSpacing(8);
    inputRow->addWidget(m_input, 1);
    inputRow->addWidget(m_sendButton);
    layout->addWidget(m_pluginBox);
    layout->addWidget(m_transcript, 1);
    layout->addLayout(inputRow);
    setWidget(body);

    connect(m_input, &QLineEdit::returnPressed, this, &AssistantDock::sendPrompt);
    connect(m_sendButton, &QPushButton::clicked, this, &AssistantDock::sendPrompt);
    connect(m_host, &PluginHost::pluginStarted, this, &AssistantDock::onPluginStarted);
    connect(m_host, &PluginHost::pluginStopped, this,
            [this](PluginProcess *) { refreshPlugins(); });

    refreshPlugins();
}

void AssistantDock::onPluginStarted(PluginProcess *plugin)
{
    if (!plugin->manifest().capabilities.contains(QLatin1String("assistant")))
        return;
    connect(plugin, &PluginProcess::notificationReceived, this,
            [this, plugin](const QString &method, const QJsonObject &params) {
                if (plugin != m_activePlugin || method != QLatin1String("assistant.delta"))
                    return;
                if (params.value(QStringLiteral("for")).toVariant().toLongLong() !=
                    m_activeRequestId)
                    return;
                m_streamed = true;
                appendInline(params.value(QStringLiteral("text")).toString());
            });
    refreshPlugins();
    show();
}

void AssistantDock::refreshPlugins()
{
    const QString selected = m_pluginBox->currentData().toString();
    m_pluginBox->clear();
    const QList<PluginProcess *> plugins = m_host->runningPlugins();
    for (PluginProcess *plugin : plugins) {
        if (plugin->manifest().capabilities.contains(QLatin1String("assistant")))
            m_pluginBox->addItem(plugin->manifest().name, plugin->manifest().id);
    }
    const int index = m_pluginBox->findData(selected);
    if (index >= 0)
        m_pluginBox->setCurrentIndex(index);
    else if (m_pluginBox->count() > 0)
        m_pluginBox->setCurrentIndex(0); // placeholder keeps index at -1 otherwise

    const bool any = m_pluginBox->count() > 0;
    const bool ready = any && !m_busy;
    m_input->setEnabled(ready);
    m_sendButton->setEnabled(ready);
    m_input->setPlaceholderText(any ? tr("Ask the assistant…")
                                    : tr("Enable an assistant plugin in the Plugins menu"));
}

void AssistantDock::sendPrompt()
{
    if (m_busy)
        return;
    const QString text = m_input->text().trimmed();
    if (text.isEmpty())
        return;
    PluginProcess *plugin = m_host->runningPlugin(m_pluginBox->currentData().toString());
    if (!plugin || !plugin->isRunning())
        return;

    m_input->clear();
    appendInline(QStringLiteral("\n── %1 ──\n%2\n").arg(tr("You"), text));
    appendInline(QStringLiteral("── %1 ──\n").arg(plugin->manifest().name));

    m_busy = true;
    m_streamed = false;
    m_activePlugin = plugin;
    m_input->setEnabled(false);
    m_sendButton->setEnabled(false);

    m_activeRequestId = plugin->sendRequest(
        QStringLiteral("assistant.prompt"), QJsonObject{{QStringLiteral("text"), text}},
        [this](const QJsonValue &result, const QJsonObject &error) {
            if (!error.isEmpty()) {
                appendInline(
                    tr("[error] %1").arg(error.value(QStringLiteral("message")).toString()));
            } else if (!m_streamed) {
                appendInline(result.toObject().value(QStringLiteral("text")).toString());
            }
            appendInline(QStringLiteral("\n"));
            finishTurn();
        });
}

void AssistantDock::finishTurn()
{
    m_busy = false;
    m_activePlugin = nullptr;
    m_activeRequestId = -1;
    refreshPlugins();
    m_input->setFocus();
}

void AssistantDock::appendInline(const QString &text)
{
    m_transcript->moveCursor(QTextCursor::End);
    m_transcript->insertPlainText(text);
    m_transcript->moveCursor(QTextCursor::End);
}
