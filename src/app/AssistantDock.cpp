#include "AssistantDock.h"

#include "DockTitleBar.h"
#include "SettingsDialog.h"
#include "ai/MemoryService.h"
#include "editor/Language.h"
#include "editor/MarkdownHtml.h"
#include "editor/SyntaxHighlighter.h"
#include "plugins/AssistantTools.h"
#include "plugins/LineDiff.h"
#include "plugins/PluginHost.h"
#include "plugins/PluginProcess.h"

#include <QClipboard>
#include <QComboBox>
#include <QEvent>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QIcon>
#include <QJsonArray>
#include <QJsonObject>
#include <QKeyEvent>
#include <QStyle>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QStackedWidget>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <utility>

namespace {

// One fenced-code-aware slice of a message: fences become CodeBlock widgets,
// everything between them renders as markdown.
struct MessageSegment {
    bool code = false;
    QString lang; // info string after the opening fence ("cpp", "python", …)
    QString text;
};

// Finds "```" at the start of a line, from `from`.
qsizetype findFence(const QString &text, qsizetype from)
{
    for (qsizetype pos = from;;) {
        pos = text.indexOf(QLatin1String("```"), pos);
        if (pos <= 0 || text.at(pos - 1) == QLatin1Char('\n'))
            return pos;
        pos += 3;
    }
}

QList<MessageSegment> splitFenced(const QString &text)
{
    QList<MessageSegment> out;
    const auto addText = [&out](const QString &part) {
        if (!part.trimmed().isEmpty()) // pure-whitespace gaps render as nothing
            out.append({false, {}, part});
    };
    qsizetype pos = 0;
    while (pos < text.size()) {
        const qsizetype fence = findFence(text, pos);
        if (fence < 0) {
            addText(text.mid(pos));
            return out;
        }
        addText(text.mid(pos, fence - pos));
        const qsizetype infoEnd = text.indexOf(QLatin1Char('\n'), fence);
        if (infoEnd < 0) { // streaming: fence just opened, no content yet
            out.append({true, text.mid(fence + 3).trimmed(), QString()});
            return out;
        }
        const QString lang = text.mid(fence + 3, infoEnd - fence - 3).trimmed();
        const qsizetype close = findFence(text, infoEnd + 1);
        if (close < 0) { // streaming: code still arriving
            out.append({true, lang, text.mid(infoEnd + 1)});
            return out;
        }
        QString code = text.mid(infoEnd + 1, close - infoEnd - 1);
        if (code.endsWith(QLatin1Char('\n')))
            code.chop(1);
        out.append({true, lang, code});
        const qsizetype lineEnd = text.indexOf(QLatin1Char('\n'), close + 3);
        pos = lineEnd < 0 ? text.size() : lineEnd + 1;
    }
    return out;
}

// "45213 → 45.2k", "1000000 → 1M": compact token counts for the status strip
// (k below 1M, M above; one decimal while the scaled value is under 100).
QString formatTokens(qint64 tokens)
{
    const auto unit = [](double value, QLatin1Char suffix) {
        QString text = value < 100.0 ? QString::number(value, 'f', 1)
                                     : QString::number(qRound64(value));
        if (text.endsWith(QLatin1String(".0")))
            text.chop(2);
        return text + suffix;
    };
    if (tokens >= 1000000)
        return unit(tokens / 1000000.0, QLatin1Char('M'));
    if (tokens >= 1000)
        return unit(tokens / 1000.0, QLatin1Char('k'));
    return QString::number(tokens);
}

// Maps a fence info string to a registered language ("cpp" by id, "py" via
// the extension table). Unknown/empty tags fall back to plain text.
const Language *languageForTag(const QString &tag)
{
    const QString id = tag.toLower();
    if (id.isEmpty())
        return LanguageRegistry::instance().plainText();
    if (const Language *language = LanguageRegistry::instance().byId(id))
        return language;
    return LanguageRegistry::instance().forFile(QStringLiteral("snippet.") + id);
}

QString proseToHtml(const QString &markdown)
{
    return markdownToHtml(markdown, SettingsDialog::editorFont().family(), 13,
                          QTextDocument::MarkdownDialectGitHub);
}

// The code view inside a CodeBlock: never taller than its content, so a
// vertical wheel belongs to the transcript; horizontal input pans the code.
class CodeBlockEdit : public QPlainTextEdit {
public:
    using QPlainTextEdit::QPlainTextEdit;

protected:
    void wheelEvent(QWheelEvent *event) override
    {
        if (qAbs(event->angleDelta().x()) > qAbs(event->angleDelta().y()) ||
            (event->modifiers() & Qt::ShiftModifier))
            QPlainTextEdit::wheelEvent(event);
        else
            event->ignore(); // bubbles up to the transcript scroll area
    }
};

// A fenced code block: recessed rounded surface (styled by dark.qss), the
// editor's mono font, syntax highlighting from the shared SyntaxHighlighter,
// horizontal scrolling instead of wrapping, and a hover-revealed copy button.
class CodeBlock : public QFrame {
public:
    explicit CodeBlock(QWidget *parent)
        : QFrame(parent)
        , m_edit(new CodeBlockEdit(this))
        , m_copy(new QToolButton(this))
        , m_highlighter(new SyntaxHighlighter(m_edit->document()))
    {
        setObjectName(QStringLiteral("assistantCodeBlock"));
        setAttribute(Qt::WA_StyledBackground, true);

        m_edit->setReadOnly(true);
        m_edit->setFrameShape(QFrame::NoFrame);
        m_edit->setLineWrapMode(QPlainTextEdit::NoWrap);
        m_edit->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_edit->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        m_edit->setFont(SettingsDialog::editorFont());
        m_edit->document()->setDocumentMargin(0);
        m_edit->setFocusPolicy(Qt::ClickFocus); // selectable, but no tab stop

        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(8, 8, 8, 8);
        layout->addWidget(m_edit);

        // Same quiet hover treatment as the find-bar toggles.
        m_copy->setObjectName(QStringLiteral("findToggle"));
        m_copy->setIcon(QIcon(QStringLiteral(":/theme/icons/copy.svg")));
        m_copy->setIconSize(QSize(16, 16));
        m_copy->setFixedSize(20, 20);
        m_copy->setCursor(Qt::PointingHandCursor);
        m_copy->setFocusPolicy(Qt::NoFocus);
        m_copy->setToolTip(QObject::tr("Copy code"));
        m_copy->hide();
        QObject::connect(m_copy, &QToolButton::clicked, m_copy, [this] {
            QGuiApplication::clipboard()->setText(m_edit->toPlainText());
            m_copy->setIcon(QIcon(QStringLiteral(":/theme/icons/copy-done.svg")));
            QTimer::singleShot(1200, m_copy, [this] {
                m_copy->setIcon(QIcon(QStringLiteral(":/theme/icons/copy.svg")));
            });
        });

        // The horizontal bar appears only when a line overflows; its height
        // must join the fixed height or it eats the last code line.
        QObject::connect(m_edit->horizontalScrollBar(), &QScrollBar::rangeChanged,
                         m_edit, [this] { updateHeight(); });
    }

    void setCode(const QString &code, const QString &lang)
    {
        if (lang != m_lang) {
            m_lang = lang;
            m_highlighter->setLanguage(languageForTag(lang));
        }
        if (code == m_code)
            return;
        if (code.startsWith(m_code) && !m_code.isEmpty()) {
            // Streaming: append only the new tail instead of re-setting (and
            // re-highlighting) the whole block on every delta.
            QTextCursor cursor(m_edit->document());
            cursor.movePosition(QTextCursor::End);
            cursor.insertText(code.mid(m_code.size()));
        } else {
            m_edit->setPlainText(code);
        }
        m_code = code;
        updateHeight();
    }

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QFrame::resizeEvent(event);
        m_copy->move(width() - m_copy->width() - 6, 6);
        m_copy->raise();
    }

    void enterEvent(QEnterEvent *event) override
    {
        QFrame::enterEvent(event);
        m_copy->show();
    }

    void leaveEvent(QEvent *event) override
    {
        QFrame::leaveEvent(event);
        m_copy->hide();
    }

private:
    void updateHeight()
    {
        const QFontMetrics metrics(m_edit->font());
        int height = m_edit->document()->blockCount() * metrics.lineSpacing() + 2;
        if (m_edit->horizontalScrollBar()->maximum() > 0)
            height += m_edit->horizontalScrollBar()->sizeHint().height();
        m_edit->setFixedHeight(height);
    }

    CodeBlockEdit *m_edit;
    QToolButton *m_copy;
    SyntaxHighlighter *m_highlighter;
    QString m_code;
    QString m_lang;
};

} // namespace

// One transcript turn: a small role caption, then the message body as a stack
// of markdown labels and code blocks. Streaming appends re-render only the
// segments that actually changed (normally just the growing last one).
class AssistantMessageWidget : public QWidget {
public:
    AssistantMessageWidget(const QString &role, bool accent, QWidget *parent)
        : QWidget(parent)
        , m_role(new QLabel(role, this))
        , m_busyLabel(new QLabel(QStringLiteral("·"), this))
        , m_body(new QVBoxLayout)
    {
        m_role->setObjectName(QStringLiteral("assistantMessageRole"));
        // The assistant's caption carries the accent; "You" stays muted.
        m_role->setProperty("accent", accent);
        m_busyLabel->setObjectName(QStringLiteral("assistantBusyLabel"));
        m_busyLabel->hide();
        m_body->setContentsMargins(0, 0, 0, 0);
        m_body->setSpacing(8);
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(4); // caption sits 4px above the body
        layout->addWidget(m_role);
        layout->addLayout(m_body);
        layout->addWidget(m_busyLabel);
    }

    QString text() const
    {
        return m_text;
    }

    void setText(const QString &text)
    {
        if (text == m_text)
            return;
        m_text = text;
        rebuildSegments();
    }

    void appendText(const QString &delta)
    {
        if (!delta.isEmpty())
            setText(m_text + delta);
    }

    void setBusyDots(int count) // -1 hides the placeholder
    {
        m_busyLabel->setVisible(count > 0);
        if (count > 0)
            m_busyLabel->setText(QString(count, QChar(0x00B7)));
    }

private:
    void rebuildSegments()
    {
        const QList<MessageSegment> segments = splitFenced(m_text);
        for (qsizetype i = 0; i < segments.size(); ++i) {
            const MessageSegment &segment = segments.at(i);
            // A slot whose kind flipped (text became an opened fence, …):
            // everything from here on is stale.
            if (i < m_shown.size() && m_shown.at(i).code != segment.code)
                dropSegmentsFrom(i);
            if (i < m_shown.size()) {
                Shown &shown = m_shown[i];
                if (shown.text == segment.text && shown.lang == segment.lang)
                    continue; // untouched earlier segment: no re-render
                if (segment.code) {
                    static_cast<CodeBlock *>(shown.widget)->setCode(segment.text,
                                                                    segment.lang);
                } else {
                    static_cast<QLabel *>(shown.widget)->setText(proseToHtml(segment.text));
                }
                shown.text = segment.text;
                shown.lang = segment.lang;
            } else {
                QWidget *widget = nullptr;
                if (segment.code) {
                    auto *block = new CodeBlock(this);
                    block->setCode(segment.text, segment.lang);
                    widget = block;
                } else {
                    auto *label = new QLabel(this);
                    label->setObjectName(QStringLiteral("assistantMessageBody"));
                    label->setTextFormat(Qt::RichText);
                    label->setWordWrap(true);
                    label->setTextInteractionFlags(Qt::TextSelectableByMouse |
                                                   Qt::LinksAccessibleByMouse);
                    label->setText(proseToHtml(segment.text));
                    widget = label;
                }
                m_body->addWidget(widget);
                m_shown.append({segment.code, segment.text, segment.lang, widget});
            }
        }
        if (m_shown.size() > segments.size())
            dropSegmentsFrom(segments.size());
    }

    void dropSegmentsFrom(qsizetype index)
    {
        while (m_shown.size() > index) {
            QWidget *widget = m_shown.takeLast().widget;
            m_body->removeWidget(widget);
            delete widget;
        }
    }

    struct Shown {
        bool code;
        QString text;
        QString lang;
        QWidget *widget;
    };

    QLabel *m_role;
    QLabel *m_busyLabel;
    QVBoxLayout *m_body;
    QString m_text;
    QList<Shown> m_shown;
};

AssistantDock::AssistantDock(PluginHost *host, QWidget *parent)
    : QDockWidget(tr("Assistant"), parent)
    , m_host(host)
    , m_pluginBox(new QComboBox(this))
    , m_newButton(new QToolButton(this))
    , m_transcriptStack(new QStackedWidget(this))
    , m_emptyState(new QWidget(this))
    , m_emptyTitle(new QLabel(this))
    , m_emptyBody(new QLabel(this))
    , m_scroll(new QScrollArea(this))
    , m_input(new QPlainTextEdit(this))
    , m_sendButton(new QPushButton(this))
    , m_stopButton(new QPushButton(this))
    , m_notice(new QLabel(this))
    , m_memoryLink(new QPushButton(this))
    , m_statusBar(new QWidget(this))
    , m_modelBox(new QComboBox(this))
    , m_contextLabel(new QLabel(this))
    , m_costLabel(new QLabel(this))
    , m_busyTimer(new QTimer(this))
{
    setupBusyTimer();
    // 1 = canned conversation; 2 = pretend a plugin is running but keep the
    // transcript empty (reviews the empty state + prompt chip).
    const int fakeMode = qEnvironmentVariableIntValue("AIDITOR_FAKE_TRANSCRIPT");
    m_fakeTranscript = fakeMode > 0;

    setObjectName(QStringLiteral("AssistantDock"));
    setFeatures(features() & ~QDockWidget::DockWidgetFloatable);
    DockTitleBar *titleBar = createTitleBar();
    setupButtons();
    setupTranscript();
    fillTitleBar(titleBar);
    setupEmptyState();
    setupInput();
    setupStatusStrip();
    setupNotices();
    createLayout();
    connectSignals();

    refreshPlugins();
    if (fakeMode == 1)
        populateFakeTranscript();
}

void AssistantDock::setupBusyTimer()
{
    m_busyTimer->setInterval(350);
    connect(m_busyTimer, &QTimer::timeout, this, &AssistantDock::advanceBusyIndicator);
}

DockTitleBar *AssistantDock::createTitleBar()
{
    // One header row: "Assistant" left, plugin selector + hide chevron right.
    auto *titleBar = new DockTitleBar(this, tr("Assistant"),
                                      QStringLiteral("chevron-right"));
    setTitleBarWidget(titleBar);
    return titleBar;
}

void AssistantDock::setupButtons()
{
    // Accent-colored icon-only send button (styled by the central stylesheet).
    m_sendButton->setObjectName(QStringLiteral("accentButton"));
    m_sendButton->setIcon(QIcon(QStringLiteral(":/theme/icons/send.svg")));
    m_sendButton->setIconSize(QSize(16, 16));
    m_sendButton->setFixedSize(28, 28);
    m_sendButton->setToolTip(tr("Send (Enter)"));

    // Same chrome as send; only enabled while a prompt is running.
    m_stopButton->setObjectName(QStringLiteral("accentButton"));
    m_stopButton->setIcon(QIcon(QStringLiteral(":/theme/icons/stop.svg")));
    m_stopButton->setIconSize(QSize(16, 16));
    m_stopButton->setFixedSize(28, 28);
    m_stopButton->setToolTip(tr("Stop"));
    m_stopButton->setFocusPolicy(Qt::NoFocus);
    m_stopButton->setEnabled(false);
}

void AssistantDock::setupTranscript()
{
    // Per-message transcript inside a scroll area; the trailing stretch keeps
    // a short conversation top-aligned.
    m_scroll->setObjectName(QStringLiteral("assistantScroll"));
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setWidgetResizable(true);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scrollBody = new QWidget(m_scroll);
    m_scrollBody->setObjectName(QStringLiteral("assistantScrollBody"));
    m_messages = new QVBoxLayout(m_scrollBody);
    // 4px + the island's 8px margin = 12px side padding for the messages.
    m_messages->setContentsMargins(4, 4, 4, 4);
    m_messages->setSpacing(16);
    m_messages->addStretch(1);
    m_scroll->setWidget(m_scrollBody);
    // Autoscroll only while the user is already at the bottom: scrolling up
    // unpins; new content then grows below without yanking the view.
    QScrollBar *vbar = m_scroll->verticalScrollBar();
    connect(vbar, &QScrollBar::valueChanged, this,
            [this, vbar](int value) { m_pinnedToBottom = value >= vbar->maximum() - 4; });
    connect(vbar, &QScrollBar::rangeChanged, this, [this, vbar](int, int max) {
        if (m_pinnedToBottom)
            vbar->setValue(max);
    });

    m_transcriptStack->addWidget(m_emptyState);
    m_transcriptStack->addWidget(m_scroll);
}

void AssistantDock::fillTitleBar(DockTitleBar *titleBar)
{
    // Quiet "New conversation" action in the title bar, left of the plugin
    // combo (the #dockHideButton hover treatment, shared in the stylesheet).
    m_newButton->setObjectName(QStringLiteral("assistantNewButton"));
    m_newButton->setAutoRaise(true);
    m_newButton->setFocusPolicy(Qt::NoFocus);
    m_newButton->setIcon(QIcon(QStringLiteral(":/theme/icons/plus.svg")));
    m_newButton->setIconSize(QSize(16, 16));
    m_newButton->setToolTip(tr("New conversation"));
    connect(m_newButton, &QToolButton::clicked, this,
            &AssistantDock::startNewConversation);
    titleBar->addWidget(m_newButton);

    // Compact borderless selector living in the title bar, not a form
    // control; the central stylesheet styles it by object name.
    m_pluginBox->setObjectName(QStringLiteral("assistantPluginBox"));
    m_pluginBox->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    // Short placeholder: the combo reserves its width (title-bar space), and
    // the empty state below already explains how to enable a plugin.
    m_pluginBox->setPlaceholderText(tr("No assistant"));
    titleBar->addWidget(m_pluginBox);
    // Switching assistants: whatever status the strip showed belonged to the
    // previous plugin — drop it and wait for the new one to report.
    // (`activated` = user-initiated only; refreshPlugins() covers the
    // programmatic rebuilds, whose transient clear() must not wipe status.)
    connect(m_pluginBox, &QComboBox::activated, this, [this] {
        if (m_pluginBox->currentData().toString() != m_statusPluginId)
            resetStatus();
        updateMemoryLink();
    });
}

void AssistantDock::setupEmptyState()
{
    // Until the first message, the transcript area shows a centered hint —
    // muted icon above a title and a one-line body. With a plugin running a
    // sample-prompt chip pre-fills the input; without one a link-styled
    // "Enable an assistant plugin" action opens the Plugins menu.
    auto *emptyIcon = new QLabel(m_emptyState);
    emptyIcon->setPixmap(
        QIcon(QStringLiteral(":/theme/icons/chat-empty.svg")).pixmap(32, 32));
    emptyIcon->setAlignment(Qt::AlignCenter);
    m_emptyTitle->setObjectName(QStringLiteral("assistantEmptyTitle"));
    m_emptyTitle->setAlignment(Qt::AlignCenter);
    m_emptyBody->setObjectName(QStringLiteral("assistantEmptyBody"));
    m_emptyBody->setAlignment(Qt::AlignCenter);
    m_emptyBody->setWordWrap(true);
    m_emptyAction = new QPushButton(tr("Enable an assistant plugin"), m_emptyState);
    m_emptyAction->setObjectName(QStringLiteral("assistantEmptyAction"));
    m_emptyAction->setCursor(Qt::PointingHandCursor);
    m_emptyAction->setFocusPolicy(Qt::NoFocus);
    connect(m_emptyAction, &QPushButton::clicked, this,
            [this] { emit pluginsMenuRequested(); });
    m_promptChip = new QPushButton(tr("Explain the open file"), m_emptyState);
    m_promptChip->setObjectName(QStringLiteral("assistantPromptChip"));
    m_promptChip->setCursor(Qt::PointingHandCursor);
    m_promptChip->setFocusPolicy(Qt::NoFocus);
    connect(m_promptChip, &QPushButton::clicked, this, [this] {
        m_input->setPlainText(m_promptChip->text());
        QTextCursor cursor = m_input->textCursor();
        cursor.movePosition(QTextCursor::End);
        m_input->setTextCursor(cursor);
        m_input->setFocus();
    });
    auto *emptyLayout = new QVBoxLayout(m_emptyState);
    emptyLayout->setContentsMargins(16, 0, 16, 0);
    emptyLayout->addStretch(1);
    emptyLayout->addWidget(emptyIcon);
    emptyLayout->addSpacing(12);
    emptyLayout->addWidget(m_emptyTitle);
    emptyLayout->addSpacing(4);
    emptyLayout->addWidget(m_emptyBody);
    emptyLayout->addSpacing(10);
    emptyLayout->addWidget(m_promptChip, 0, Qt::AlignHCenter);
    emptyLayout->addWidget(m_emptyAction, 0, Qt::AlignHCenter);
    emptyLayout->addStretch(1);
}

void AssistantDock::setupInput()
{
    // Auto-growing input: one line at rest, up to six before it scrolls.
    m_input->setObjectName(QStringLiteral("assistantInput"));
    m_input->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_input->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_input->setTabChangesFocus(true);
    m_input->document()->setDocumentMargin(2);
    m_input->setPlaceholderText(tr("Ask the assistant…"));
    m_input->installEventFilter(this); // Enter sends, Shift+Enter newline
    connect(m_input->document(), &QTextDocument::contentsChanged, this,
            &AssistantDock::updateInputHeight);
    updateInputHeight();
    connect(m_input, &QPlainTextEdit::textChanged, this, [this] {
        showNotice({});
        // Emptied, or undone back to the draft from before.
        if (m_input->document()->isEmpty() ||
            m_input->document()->availableUndoSteps() < m_preparedUndoSteps)
            m_prepared.reset();
    });
}

void AssistantDock::setupStatusStrip()
{
    // Status strip between transcript and input: model picker left, context /
    // cost readouts right. Transparent on the island; hidden until the first
    // valid assistant.status arrives (no dead chrome).
    m_statusBar->setObjectName(QStringLiteral("assistantStatusBar"));
    m_statusBar->setFixedHeight(22);
    m_modelBox->setObjectName(QStringLiteral("assistantModelBox"));
    m_modelBox->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    connect(m_modelBox, &QComboBox::activated, this, [this](int index) {
        const QString id = m_modelBox->itemData(index).toString();
        if (id.isEmpty() || id == m_statusModel)
            return;
        m_statusModel = id; // applies from the next prompt
        m_pickedModel = id;
        if (PluginProcess *plugin = selectedPlugin()) {
            plugin->sendNotification(QStringLiteral("assistant.setModel"),
                                     QJsonObject{{QStringLiteral("model"), id}});
        }
    });
    m_contextLabel->setObjectName(QStringLiteral("assistantContextLabel"));
    m_costLabel->setObjectName(QStringLiteral("assistantCostLabel"));
    auto *statusLayout = new QHBoxLayout(m_statusBar);
    statusLayout->setContentsMargins(0, 0, 0, 0);
    statusLayout->setSpacing(2);
    statusLayout->addWidget(m_modelBox);
    statusLayout->addStretch(1);
    statusLayout->addWidget(m_contextLabel);
    statusLayout->addWidget(m_costLabel);
    m_statusBar->hide();
}

void AssistantDock::setupNotices()
{
    m_notice->setObjectName(QStringLiteral("assistantNotice"));
    m_notice->setTextFormat(Qt::PlainText);
    m_notice->setWordWrap(true);
    m_notice->hide();

    m_memoryLink->setObjectName(QStringLiteral("assistantMemoryLink"));
    m_memoryLink->setCursor(Qt::PointingHandCursor);
    m_memoryLink->setFocusPolicy(Qt::TabFocus);
    m_memoryLink->hide();
    connect(m_memoryLink, &QPushButton::clicked, this, &AssistantDock::memoryRequested);
}

void AssistantDock::createLayout()
{
    // The island wrapper paints the rounded panel surface.
    auto *body = new QWidget(this);
    body->setObjectName(QStringLiteral("dockIsland"));
    body->setAttribute(Qt::WA_StyledBackground, true);
    auto *layout = new QVBoxLayout(body);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(8);
    auto *inputRow = new QHBoxLayout;
    inputRow->setSpacing(8);
    inputRow->addWidget(m_input, 1);
    // Bottom-aligned: the button stays beside the last line as the field grows.
    inputRow->addWidget(m_sendButton, 0, Qt::AlignBottom);
    inputRow->addWidget(m_stopButton, 0, Qt::AlignBottom);
    layout->addWidget(m_transcriptStack, 1);
    // Strip and input form one cluster: 4px between them, the standard 8px
    // above (the same horizontal edges — both live in the island's margins).
    auto *bottom = new QVBoxLayout;
    bottom->setSpacing(4);
    bottom->addWidget(m_memoryLink, 0, Qt::AlignLeft);
    bottom->addWidget(m_statusBar);
    bottom->addWidget(m_notice);
    bottom->addLayout(inputRow);
    layout->addLayout(bottom);
    setWidget(body);
}

void AssistantDock::connectSignals()
{
    connect(m_sendButton, &QPushButton::clicked, this, &AssistantDock::sendPrompt);
    connect(m_stopButton, &QPushButton::clicked, this, &AssistantDock::cancelPrompt);
    connect(m_host, &PluginHost::pluginStarted, this, &AssistantDock::onPluginStarted);
    connect(m_host, &PluginHost::pluginStopped, this,
            [this](PluginProcess *) { refreshPlugins(); });
}

bool AssistantDock::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_input && event->type() == QEvent::KeyPress) {
        const auto *key = static_cast<QKeyEvent *>(event);
        if ((key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) &&
            !(key->modifiers() & Qt::ShiftModifier)) {
            sendPrompt();
            return true;
        }
    }
    return QDockWidget::eventFilter(watched, event);
}

void AssistantDock::updateInputHeight()
{
    // 1 line = 28px (matches the send button); the chrome constant keeps that
    // anchor while extra lines add exactly one line-spacing each, capped at 6.
    const QFontMetrics metrics(m_input->font());
    const int lines =
        qBound(1, static_cast<int>(m_input->document()->size().height()), 6);
    const int chrome = qMax(0, 28 - metrics.lineSpacing());
    m_input->setFixedHeight(qMax(28, lines * metrics.lineSpacing() + chrome));
}

void AssistantDock::onPluginStarted(PluginProcess *plugin)
{
    if (!plugin->manifest().capabilities.contains(QLatin1String("assistant")))
        return;
    connect(plugin, &PluginProcess::notificationReceived, this,
            [this, plugin](const QString &method, const QJsonObject &params) {
                if (method == QLatin1String("assistant.status")) {
                    // Only the assistant selected in the title bar drives the
                    // status strip; others may run but report into the void.
                    if (plugin == selectedPlugin())
                        handleStatus(params);
                    return;
                }
                if (plugin != m_activePlugin || method != QLatin1String("assistant.delta"))
                    return;
                if (params.value(QStringLiteral("for")).toVariant().toLongLong() !=
                    m_activeRequestId)
                    return;
                m_streamed = true;
                stopBusyIndicator(); // first delta replaces the placeholder
                if (m_lastMessage)
                    m_lastMessage->appendText(
                        params.value(QStringLiteral("text")).toString());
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

    // The fake-transcript hook reviews the input styling too, so it pretends
    // an assistant is present.
    const bool any = m_pluginBox->count() > 0 || m_fakeTranscript;
    const bool ready = any && !m_busy;
    m_input->setEnabled(ready);
    m_sendButton->setEnabled(ready);
    m_stopButton->setEnabled(any && m_busy && !m_cancelling);
    // No plugin: hide the whole input row and the title-bar selector — the
    // empty state ("No assistant running" + enable link) carries it alone.
    m_input->setVisible(any);
    m_sendButton->setVisible(any);
    m_stopButton->setVisible(any);
    m_pluginBox->setVisible(m_pluginBox->count() > 0);
    // New conversation needs an assistant to talk to; quiet while one is busy.
    m_newButton->setVisible(any);
    m_newButton->setEnabled(ready);
    // The strip belongs to the selected plugin: a stop/switch resets it, a
    // plain rebuild (same selection) keeps it and just re-renders. The fake
    // transcript owns the strip unconditionally (screenshot determinism).
    if (!m_fakeTranscript && m_pluginBox->currentData().toString() != m_statusPluginId)
        resetStatus();
    else
        updateStatusStrip();
    // The running plugin's name already lives in the title-bar selector; the
    // empty state stays a calm, generic hint. Without a plugin the body's
    // instruction becomes the action link itself.
    m_emptyTitle->setText(any ? tr("No conversation yet") : tr("No assistant running"));
    m_emptyBody->setText(tr("Ask about the open file or selection."));
    m_emptyBody->setVisible(any);
    m_promptChip->setVisible(ready);
    m_emptyAction->setVisible(!any);
    updateMemoryLink();
}

void AssistantDock::setMemory(MemoryService *memory)
{
    m_memory = memory;
    connect(memory, &MemoryService::changed, this, &AssistantDock::updateMemoryLink);
    updateMemoryLink();
}

void AssistantDock::updateMemoryLink()
{
    QStringList parts;
    if (m_memory) {
        if (const int count = int(m_memory->suggestionCount()); count > 0)
            parts << (count == 1 ? tr("1 memory suggestion")
                                 : tr("%1 memory suggestions").arg(count));
        if (m_memory->savesWithoutAsking(m_pluginBox->currentData().toString()))
            parts << tr("Memory: Auto");
    }
    m_memoryLink->setText(parts.join(QStringLiteral("  ·  ")));
    m_memoryLink->setVisible(!parts.isEmpty());
}

void AssistantDock::setPrompt(const PackageInput &prepared)
{
    QTextCursor cursor(m_input->document());
    cursor.select(QTextCursor::Document);
    // One undo step, so that a draft is not lost.
    cursor.insertText(TemplateRenderer::render(prepared.action, prepared.context).text);
    m_input->setTextCursor(cursor);
    m_prepared = prepared;
    m_preparedUndoSteps = m_input->document()->availableUndoSteps();
    show();
    raise();
    m_input->setFocus();
}

void AssistantDock::sendPrompt()
{
    if (m_busy)
        return;
    const QString text = m_input->toPlainText().trimmed();
    if (text.isEmpty())
        return;
    PluginProcess *plugin = selectedPlugin();
    if (!plugin || !plugin->isRunning())
        return;
    showNotice({});

    if (!plugin->manifest().assistant) {
        m_run.clear();
        m_activeRequestId = plugin->sendRequest(
            QStringLiteral("assistant.prompt"), QJsonObject{{QStringLiteral("text"), text}},
            [this](const QJsonValue &result, const QJsonObject &error) {
                handleAnswer(result, error);
            });
        beginTurn(plugin, text);
        return;
    }

    std::optional<PackageInput> input = m_prepared;
    if (input)
        input->instruction = text;
    else if (m_chatSource)
        input = m_chatSource(text);
    if (!input) {
        showNotice(tr("The action \"Chat\" cannot be used. Check Settings > AI actions."));
        return;
    }
    if (!m_contextSource || !ContextBuilder::isUsedBy(input->action)) {
        startRun(plugin, *input, text);
        return;
    }

    setBusy(true);
    m_contextSource(*input, [this, request = ++m_contextRequest, plugin = QPointer(plugin),
                             input = *input, text](const ContextBuilder::Result &context) {
        if (request != m_contextRequest)
            return; // stopped
        setBusy(false);
        if (!context) {
            showNotice(context.error());
        } else if (!plugin || !plugin->isRunning()) {
            showNotice(tr("The assistant has stopped."));
        } else {
            PackageInput complete = input;
            complete.builtContext = context->items;
            startRun(plugin, complete, text);
        }
    });
}

void AssistantDock::startRun(PluginProcess *plugin, PackageInput input, const QString &text)
{
    const QString pluginId = plugin->manifest().id;
    if (input.context.projectRoot != plugin->projectRoot()) {
        showNotice(tr("Another folder has been opened. Start the action again."));
        return;
    }
    if (m_conversation.isEmpty())
        m_conversation = PackageBuilder::newId(QLatin1Char('c'));
    input.run = PackageBuilder::newId(QLatin1Char('r'));
    input.conversation = m_conversation;
    input.turn = m_turn + 1;
    input.model = m_pickedModel;
    input.rights = m_host->runRights(pluginId);
    if (m_memory)
        m_memory->fillPackage(pluginId, input);
    const std::expected<RunPackage, QString> package = PackageBuilder::build(input);
    if (!package) {
        showNotice(package.error());
        return;
    }

    const QString path = input.context.filePath;
    if (!package->params.value(QStringLiteral("context")).toArray().isEmpty() &&
        AssistantTools::mayContainSecrets(path)) {
        QMessageBox box(
            QMessageBox::Question, tr("Send file?"),
            tr("\"%1\" may contain secrets. Send it to %2?")
                .arg(TemplateRenderer::shownPath(input.context), plugin->manifest().name),
            QMessageBox::Cancel, this);
        const QPushButton *send = box.addButton(tr("Send"), QMessageBox::AcceptRole);
        box.setDefaultButton(QMessageBox::Cancel);
        box.exec();
        // The plugin may have stopped while the question was open.
        if (box.clickedButton() != send || m_host->runningPlugin(pluginId) != plugin)
            return;
    }

    const std::optional<qint64> request = m_host->startRun(
        pluginId, *package, [this](const QJsonValue &result, const QJsonObject &error) {
            handleAnswer(result, error);
        });
    if (!request) {
        showNotice(tr("This plugin may not receive your prompt. Its plugin.json does not ask for "
                      "the right \"assistant.context\"."));
        return;
    }
    if (m_memory)
        m_memory->beginRun(pluginId, input);
    m_activeRequestId = *request;
    m_run = package->run;
    ++m_turn;
    beginTurn(plugin, text);
}

void AssistantDock::beginTurn(PluginProcess *plugin, const QString &text)
{
    // Another action may have filled the input since this was sent.
    if (m_input->toPlainText().trimmed() == text)
        m_input->clear();
    addMessage(tr("You"), false)->setText(text);
    addMessage(plugin->manifest().name, true);
    m_streamed = false;
    m_activePlugin = plugin;
    setBusy(true);
    startBusyIndicator();
}

void AssistantDock::setBusy(bool busy)
{
    m_busy = busy;
    m_cancelling = false;
    refreshPlugins(); // also enables and disables the controls
    if (!busy)
        m_input->setFocus();
}

void AssistantDock::showNotice(const QString &text)
{
    m_notice->setText(LineDiff::markHidden(text)); // may name an imported action
    m_notice->setVisible(!text.isEmpty());
}

void AssistantDock::handleAnswer(const QJsonValue &result, const QJsonObject &error)
{
    stopBusyIndicator(); // also covers error / empty replies
    if (!error.isEmpty() && !m_run.isEmpty())
        emit runDiscarded(m_run);
    if (!m_lastMessage) {
        finishTurn();
        return;
    }
    if (!error.isEmpty() &&
        error.value(QStringLiteral("message")).toString() == QLatin1String("cancelled")) {
        // User-requested stop: keep what streamed so far and mark the
        // end quietly instead of showing an error.
        m_lastMessage->appendText(m_lastMessage->text().isEmpty() ? tr("*Stopped.*")
                                                                  : tr("\n\n*Stopped.*"));
    } else if (!error.isEmpty()) {
        m_lastMessage->appendText(
            tr("[error] %1").arg(error.value(QStringLiteral("message")).toString()));
    } else if (!m_streamed) {
        m_lastMessage->setText(result.toObject().value(QStringLiteral("text")).toString());
    }
    finishTurn();
}

AssistantMessageWidget *AssistantDock::addMessage(const QString &role, bool accent)
{
    m_transcriptStack->setCurrentWidget(m_scroll); // first message: hide the hint
    auto *message = new AssistantMessageWidget(role, accent, m_scrollBody);
    m_messages->insertWidget(m_messages->count() - 1, message); // before the stretch
    // Bound memory over a long session (the QPlainTextEdit transcript capped
    // blocks; per-message rendering caps turns): drop the oldest exchanges.
    constexpr int kMaxMessages = 200;
    while (m_messages->count() - 1 > kMaxMessages) {
        QLayoutItem *item = m_messages->takeAt(0);
        delete item->widget();
        delete item;
    }
    m_lastMessage = message;
    return message;
}

void AssistantDock::cancelPrompt()
{
    if (!m_busy || m_cancelling)
        return;
    if (!m_activePlugin) {
        ++m_contextRequest;
        setBusy(false);
        return;
    }
    m_cancelling = true;
    m_stopButton->setEnabled(false); // one cancel per turn
    if (m_run.isEmpty()) {
        m_activePlugin->sendNotification(QStringLiteral("assistant.cancel"), QJsonObject());
    } else {
        m_host->cancelRun(m_activePlugin->manifest().id, m_run);
        emit runDiscarded(m_run); // now, since the plugin may take long to answer
    }
}

void AssistantDock::finishTurn()
{
    m_activePlugin = nullptr;
    m_activeRequestId = -1;
    setBusy(false);
}

void AssistantDock::startBusyIndicator()
{
    m_busyPhase = 0;
    if (m_lastMessage)
        m_lastMessage->setBusyDots(1);
    m_busyTimer->start();
}

void AssistantDock::advanceBusyIndicator()
{
    m_busyPhase = (m_busyPhase + 1) % 3;
    if (m_lastMessage)
        m_lastMessage->setBusyDots(m_busyPhase + 1); // '·' → '··' → '···'
}

void AssistantDock::stopBusyIndicator()
{
    m_busyTimer->stop();
    if (m_lastMessage)
        m_lastMessage->setBusyDots(-1);
}

PluginProcess *AssistantDock::selectedPlugin() const
{
    return m_host->runningPlugin(m_pluginBox->currentData().toString());
}

void AssistantDock::handleStatus(const QJsonObject &params)
{
    // Untrusted plugin input: accept only well-typed fields, elide oversized
    // strings, cap list sizes, require finite non-negative numbers. Absent
    // fields keep their previous values; junk-only payloads change nothing.
    constexpr int kMaxStringLength = 64;
    constexpr int kMaxModels = 16;
    const auto elided = [](QString text) {
        if (text.size() > kMaxStringLength)
            text.truncate(kMaxStringLength);
        return text;
    };
    const auto finiteNonNegative = [](const QJsonValue &value, double *out) {
        if (!value.isDouble())
            return false;
        const double number = value.toDouble();
        if (!qIsFinite(number) || number < 0.0)
            return false;
        *out = number;
        return true;
    };

    bool accepted = false;
    if (const QJsonValue models = params.value(QStringLiteral("models")); models.isArray()) {
        QList<ModelEntry> parsed;
        const QJsonArray array = models.toArray();
        for (const QJsonValue &value : array) {
            if (parsed.size() >= kMaxModels)
                break;
            if (!value.isObject())
                continue;
            const QJsonObject object = value.toObject();
            ModelEntry model;
            if (!object.value(QStringLiteral("id")).isString())
                continue;
            model.id = elided(object.value(QStringLiteral("id")).toString());
            if (model.id.isEmpty())
                continue;
            model.name = elided(object.value(QStringLiteral("name")).toString());
            if (model.name.isEmpty())
                model.name = model.id;
            double context = 0.0;
            if (finiteNonNegative(object.value(QStringLiteral("context")), &context))
                model.context = static_cast<qint64>(context);
            parsed.append(model);
        }
        if (!parsed.isEmpty()) {
            m_models = parsed;
            accepted = true;
        }
    }
    if (const QJsonValue model = params.value(QStringLiteral("model")); model.isString()) {
        m_statusModel = elided(model.toString());
        accepted = true;
    }
    double number = 0.0;
    if (finiteNonNegative(params.value(QStringLiteral("costUsd")), &number)) {
        m_costUsd = number;
        accepted = true;
    }
    if (finiteNonNegative(params.value(QStringLiteral("turnCostUsd")), &number)) {
        m_turnCostUsd = number;
        accepted = true;
    }
    if (finiteNonNegative(params.value(QStringLiteral("contextUsed")), &number)) {
        m_contextUsed = static_cast<qint64>(number);
        accepted = true;
    }
    if (finiteNonNegative(params.value(QStringLiteral("contextWindow")), &number)) {
        m_contextWindow = static_cast<qint64>(number);
        accepted = true;
    }
    if (const QJsonValue session = params.value(QStringLiteral("sessionId"));
        session.isString()) {
        // Untrusted string that ends up in a rich-text-capable tooltip: keep
        // only the UUID alphabet so a hostile plugin can't inject markup.
        QString id = elided(session.toString());
        id.removeIf([](QChar c) {
            return c.unicode() >= 128 || (!c.isLetterOrNumber() && c != QLatin1Char('-'));
        });
        m_sessionId = id;
        accepted = true;
    }
    const QString state = params.value(QStringLiteral("state")).toString();
    if (state == QLatin1String("idle") || state == QLatin1String("running"))
        accepted = true; // recognized; busy gating stays host-driven (m_busy)

    if (!accepted)
        return;
    m_statusReceived = true;
    m_statusPluginId = m_pluginBox->currentData().toString();
    updateStatusStrip();
}

void AssistantDock::resetStatus()
{
    m_statusPluginId = m_pluginBox->currentData().toString();
    m_models.clear();
    m_statusModel.clear();
    m_pickedModel.clear();
    m_conversation.clear(); // it belonged to the other plugin
    m_turn = 0;
    m_sessionId.clear();
    m_costUsd = -1.0;
    m_turnCostUsd = -1.0;
    m_contextUsed = -1;
    m_contextWindow = 0;
    m_statusReceived = false;
    updateStatusStrip();
}

void AssistantDock::updateStatusStrip()
{
    // Model picker: rebuild only when the catalog actually changed (the strip
    // re-renders after every status/turn — keep that idempotent and cheap).
    bool sameList = m_modelBox->count() == m_models.size();
    for (int i = 0; sameList && i < m_models.size(); ++i) {
        sameList = m_modelBox->itemData(i).toString() == m_models.at(i).id &&
                   m_modelBox->itemText(i) == m_models.at(i).name;
    }
    const QSignalBlocker blocker(m_modelBox); // programmatic, not a user pick
    if (!sameList) {
        m_modelBox->clear();
        for (const ModelEntry &model : std::as_const(m_models))
            m_modelBox->addItem(model.name, model.id);
    }
    if (const int index = m_modelBox->findData(m_statusModel); index >= 0)
        m_modelBox->setCurrentIndex(index);
    m_modelBox->setVisible(!m_models.isEmpty());
    m_modelBox->setEnabled(!m_busy);

    const bool haveContext = m_contextUsed >= 0;
    m_contextLabel->setVisible(haveContext);
    if (haveContext) {
        m_contextLabel->setText(
            m_contextWindow > 0
                ? QStringLiteral("%1 / %2").arg(formatTokens(m_contextUsed),
                                                formatTokens(m_contextWindow))
                : formatTokens(m_contextUsed));
        const bool warning =
            m_contextWindow > 0 &&
            static_cast<double>(m_contextUsed) >= 0.8 * static_cast<double>(m_contextWindow);
        if (warning != m_contextWarning) { // repolish only on flip (§13)
            m_contextWarning = warning;
            m_contextLabel->setProperty("warning", warning);
            m_contextLabel->style()->unpolish(m_contextLabel);
            m_contextLabel->style()->polish(m_contextLabel);
        }
    }

    const bool haveCost = m_costUsd >= 0;
    m_costLabel->setVisible(haveCost);
    if (haveCost)
        m_costLabel->setText(QStringLiteral("$%1").arg(QString::number(m_costUsd, 'f', 2)));

    // The compact strip elides; the tooltips carry the exact numbers.
    QStringList details;
    if (haveContext) {
        details << (m_contextWindow > 0
                        ? tr("Context: %L1 of %L2 tokens").arg(m_contextUsed).arg(m_contextWindow)
                        : tr("Context: %L1 tokens").arg(m_contextUsed));
    }
    if (m_turnCostUsd >= 0)
        details << tr("Last turn: $%1").arg(QString::number(m_turnCostUsd, 'f', 4));
    if (haveCost)
        details << tr("Conversation: $%1").arg(QString::number(m_costUsd, 'f', 4));
    // Plugin-supplied string in a rich-text-capable tooltip: escape it so a
    // hostile plugin can't inject markup into the host UI.
    if (!m_sessionId.isEmpty())
        details << tr("Session: %1").arg(m_sessionId.toHtmlEscaped());
    const QString tooltip = details.join(QLatin1Char('\n'));
    m_contextLabel->setToolTip(tooltip);
    m_costLabel->setToolTip(tooltip);

    // No dead chrome: nothing shows until a plugin actually reported status.
    const bool anyPlugin = m_pluginBox->count() > 0 || m_fakeTranscript;
    m_statusBar->setVisible(m_statusReceived && anyPlugin);
}

void AssistantDock::startNewConversation()
{
    if (m_busy)
        return;
    // Back to the empty state: drop every message, keep the trailing stretch.
    while (m_messages->count() > 1) {
        QLayoutItem *item = m_messages->takeAt(0);
        delete item->widget();
        delete item;
    }
    m_lastMessage = nullptr;
    m_transcriptStack->setCurrentWidget(m_emptyState);
    // Per-conversation numbers start over; the model catalog and the picked
    // model survive (the plugin keeps honoring them next prompt).
    m_sessionId.clear();
    m_conversation.clear();
    m_turn = 0;
    m_costUsd = -1.0;
    m_turnCostUsd = -1.0;
    m_contextUsed = -1;
    if (PluginProcess *plugin = selectedPlugin())
        plugin->sendNotification(QStringLiteral("assistant.newSession"), QJsonObject());
    updateStatusStrip();
    m_input->setFocus();
}

void AssistantDock::populateFakeTranscript()
{
    addMessage(tr("You"), false)
        ->setText(QStringLiteral(
            "How does the **gutter** paint the current line number in `EditorWidget`?"));
    addMessage(QStringLiteral("CodeClaude"), true)
        ->setText(QStringLiteral(
            "The gutter is a custom-painted strip owned by the editor. Key points:\n\n"
            "- `lineNumberAreaPaintEvent` walks only the *visible* blocks\n"
            "- the current line uses the `WindowText` palette role\n"
            "- every other number stays muted (`PlaceholderText`)\n\n"
            "### Relevant code\n\n"
            "```cpp\n"
            "const int currentBlock = textCursor().blockNumber();\n"
            "while (block.isValid() && top <= event->rect().bottom()) {\n"
            "    if (blockNumber == currentBlock)\n"
            "        painter.setPen(palette().color(QPalette::WindowText));\n"
            "    painter.drawText(0, top, m_lineNumberArea->width() - 6,\n"
            "                     fontMetrics().height(), Qt::AlignRight,\n"
            "                     QString::number(blockNumber + 1));\n"
            "}\n"
            "```\n\n"
            "Repaints fire only when the cursor changes lines, so the "
            "per-keystroke path stays cheap."));

    // Exercise the real status path so the strip (model picker + context +
    // cost) can be screenshot-verified headless.
    handleStatus(QJsonObject{
        {QStringLiteral("models"),
         QJsonArray{
             QJsonObject{{QStringLiteral("id"), QStringLiteral("default")},
                         {QStringLiteral("name"), QStringLiteral("Default")}},
             QJsonObject{{QStringLiteral("id"), QStringLiteral("opus")},
                         {QStringLiteral("name"), QStringLiteral("Opus")},
                         {QStringLiteral("context"), 1000000}},
             QJsonObject{{QStringLiteral("id"), QStringLiteral("sonnet")},
                         {QStringLiteral("name"), QStringLiteral("Sonnet")},
                         {QStringLiteral("context"), 1000000}},
             QJsonObject{{QStringLiteral("id"), QStringLiteral("haiku")},
                         {QStringLiteral("name"), QStringLiteral("Haiku")},
                         {QStringLiteral("context"), 200000}}}},
        {QStringLiteral("model"), QStringLiteral("sonnet")},
        {QStringLiteral("costUsd"), 0.13},
        {QStringLiteral("turnCostUsd"), 0.021},
        {QStringLiteral("contextUsed"), 45213},
        {QStringLiteral("contextWindow"), 1000000},
        {QStringLiteral("sessionId"), QStringLiteral("9b2f4c1e-fake-4a6d-8c3b-d7e5f0a91234")},
        {QStringLiteral("state"), QStringLiteral("idle")}});
}
