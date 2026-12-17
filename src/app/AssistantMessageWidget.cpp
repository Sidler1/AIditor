#include "AssistantMessageWidget.h"

#include "SettingsDialog.h"
#include "editor/Language.h"
#include "editor/MarkdownHtml.h"
#include "editor/SyntaxHighlighter.h"

#include <QClipboard>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QHash>
#include <QIcon>
#include <QLabel>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QScrollBar>
#include <QTextCursor>
#include <QTextDocument>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>

namespace {

constexpr int kRenderIntervalMs = 50;
constexpr qint64 kSlowRenderMs = 20;

// A slice of a message: fences become CodeBlock widgets, each block of the text
// between them renders as markdown in a label of its own.
struct MessageSegment {
    bool code = false;
    QString lang; // info string after the opening fence ("cpp", "python", …)
    QString text;
    qsizetype start = 0; // in the message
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

// Splits the prose in [from, to) after blank lines, where a new block of markdown
// starts for certain. What may belong together stays together: the items of a list,
// indented text, fences that are no CodeBlock, and everything after a line of HTML.
// The last line may still be growing, so it must never undo a split.
void splitProse(const QString &text, qsizetype from, qsizetype to, QList<MessageSegment> &out)
{
    static const QRegularExpression listItem(
        QStringLiteral(R"(^(?:[-+*]|\d{1,9}[.)])(?:\s|$)|^\d{1,9}$)"));
    static const QRegularExpression openFence(
        QStringLiteral(R"(^(?:[-+*]\s+|\d{1,9}[.)]\s+)*(`{3,}(?=[^`]*$)|~{3,}))"));
    static const QRegularExpression html(
        QStringLiteral(R"(^<(?:[!?/]|[A-Za-z][A-Za-z0-9-]*(?:[\s/>]|$)))"));

    const auto add = [&](qsizetype start, qsizetype end) {
        while (end > start && text.at(end - 1).isSpace())
            --end;
        if (end > start) // pure-whitespace gaps render as nothing
            out.append({false, {}, text.sliced(start, end - start), start});
    };
    qsizetype start = from;
    bool afterBlank = false;
    bool hasList = false;
    bool hasHtml = false;
    QString fence;
    for (qsizetype pos = from; pos < to;) {
        const qsizetype newline = text.indexOf(QLatin1Char('\n'), pos);
        const qsizetype end = newline < 0 ? to : std::min(newline, to);
        const QString line = text.sliced(pos, end - pos);
        const QString content = line.trimmed();
        if (content.isEmpty()) {
            afterBlank = true;
            pos = end + 1;
            continue;
        }
        if (afterBlank && fence.isEmpty() && !hasHtml && !line.front().isSpace() &&
            !(hasList && listItem.match(line).hasMatch())) {
            add(start, pos);
            start = pos;
            hasList = false;
        }
        afterBlank = false;
        if (!fence.isEmpty()) {
            if (content.startsWith(fence) && content.count(fence.front()) == content.size())
                fence.clear();
        } else {
            fence = openFence.match(content).captured(1);
            hasList = hasList || listItem.match(content).hasMatch();
            hasHtml = hasHtml || html.match(content).hasMatch();
        }
        pos = end + 1;
    }
    add(start, to);
}

// Splits the message from `from` on, where one of its segments starts.
QList<MessageSegment> splitMessage(const QString &text, qsizetype from)
{
    QList<MessageSegment> out;
    qsizetype pos = from;
    while (pos < text.size()) {
        const qsizetype fence = findFence(text, pos);
        if (fence < 0) {
            splitProse(text, pos, text.size(), out);
            return out;
        }
        splitProse(text, pos, fence, out);
        const qsizetype infoEnd = text.indexOf(QLatin1Char('\n'), fence);
        if (infoEnd < 0) { // streaming: fence just opened, no content yet
            out.append({true, text.mid(fence + 3).trimmed(), QString(), fence});
            return out;
        }
        const QString lang = text.mid(fence + 3, infoEnd - fence - 3).trimmed();
        const qsizetype close = findFence(text, infoEnd + 1); // -1: code still arriving
        QString code = text.sliced(infoEnd + 1, (close < 0 ? text.size() : close) - infoEnd - 1);
        if (code.endsWith(QLatin1Char('\n')))
            code.chop(1);
        out.append({true, lang, code, fence});
        const qsizetype lineEnd = close < 0 ? -1 : text.indexOf(QLatin1Char('\n'), close + 3);
        pos = lineEnd < 0 ? text.size() : lineEnd + 1;
    }
    return out;
}

// A line like "[label]: https://…". A link in any block of the message may use it.
const QRegularExpression &linkTarget()
{
    static const QRegularExpression expression(
        QStringLiteral(R"x(^ {0,3}(\[[^\[\]\n]+\]):[ \t]*(?:<[^<>\n]*>|[^\s<]\S*))x"
                       R"x((?:[ \t]+(?:"[^"\n]*"|'[^'\n]*'|\([^()\n]*\)))?[ \t]*$)x"),
        QRegularExpression::MultilineOption);
    return expression;
}

void addLinkTargets(const MessageSegment &segment, QStringList &targets)
{
    if (segment.code)
        return;
    for (const QRegularExpressionMatch &match : linkTarget().globalMatch(segment.text))
        targets.append(match.captured());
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

// One block of prose. The layout asks every label for its height whenever one is added
// or grows, and QLabel lays its text out again each time, so this remembers the answer.
class ProseLabel : public QLabel {
public:
    explicit ProseLabel(QWidget *parent)
        : QLabel(parent)
    {
        setObjectName(QStringLiteral("assistantMessageBody"));
        setTextFormat(Qt::RichText);
        setWordWrap(true);
        setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::LinksAccessibleByMouse);
    }

    void setHtml(const QString &html)
    {
        m_heights.clear();
        setText(html);
    }

    int heightForWidth(int width) const override
    {
        const auto known = m_heights.constFind(width);
        if (known != m_heights.cend())
            return *known;
        return *m_heights.insert(width, QLabel::heightForWidth(width));
    }

protected:
    void changeEvent(QEvent *event) override // font or style
    {
        m_heights.clear();
        QLabel::changeEvent(event);
    }

    void resizeEvent(QResizeEvent *event) override
    {
        if (event->oldSize().width() != width())
            m_heights.clear(); // or it grows with every width the dock had
        QLabel::resizeEvent(event);
    }

private:
    mutable QHash<int, int> m_heights; // by width
};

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
        QObject::connect(m_edit->horizontalScrollBar(), &QScrollBar::rangeChanged, m_edit,
                         [this] { updateHeight(); });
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

AssistantMessageWidget::AssistantMessageWidget(const QString &role, bool accent, QWidget *parent)
    : QWidget(parent)
    , m_role(new QLabel(role, this))
    , m_busyLabel(new QLabel(QStringLiteral("·"), this))
    , m_body(new QVBoxLayout)
    , m_renderTimer(new QTimer(this))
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

    m_renderTimer->setSingleShot(true);
    m_renderTimer->setTimerType(Qt::PreciseTimer);
    connect(m_renderTimer, &QTimer::timeout, this, &AssistantMessageWidget::showPending);
}

void AssistantMessageWidget::appendText(const QString &text)
{
    m_text += text;
    if (!m_renderTimer->isActive())
        m_renderTimer->start(0);
}

void AssistantMessageWidget::showPending()
{
    if (m_shownSize == m_text.size())
        return;
    QElapsedTimer duration;
    duration.start();
    render();
    m_shownSize = m_text.size();
    m_renderTimer->start(kRenderIntervalMs);
    // Layout and painting follow as events and are done before this is called. Slow
    // rendering may take at most about a fifth of the time.
    QTimer::singleShot(0, this, [this, duration] {
        if (const qint64 took = duration.elapsed(); took > kSlowRenderMs)
            m_renderTimer->start(int(5 * took));
    });
}

void AssistantMessageWidget::setBusyDots(int count)
{
    m_busyLabel->setVisible(count > 0);
    if (count > 0)
        m_busyLabel->setText(QString(count, QChar(0x00B7)));
}

void AssistantMessageWidget::render()
{
    const QList<MessageSegment> tail = splitMessage(m_text, m_tailStart);
    if (tail.isEmpty())
        return;

    QStringList linkTargets = m_finishedTargets;
    for (const MessageSegment &segment : tail)
        addLinkTargets(segment, linkTargets);
    if (linkTargets != m_linkTargets) {
        m_linkTargets = linkTargets;
        for (qsizetype i = 0; i < m_finished; ++i) {
            if (!m_shown.at(i).code)
                renderProse(m_shown[i], linkTargets);
        }
    }

    for (qsizetype i = 0; i < tail.size(); ++i) {
        const MessageSegment &segment = tail.at(i);
        const qsizetype index = m_finished + i;
        // A slot whose kind flipped (text became an opened fence, …):
        // everything from here on is stale.
        if (index < m_shown.size() && m_shown.at(index).code != segment.code)
            dropSegmentsFrom(index);
        if (index == m_shown.size()) {
            QWidget *widget = nullptr;
            if (segment.code)
                widget = new CodeBlock(this);
            else
                widget = new ProseLabel(this);
            m_body->addWidget(widget);
            m_shown.append({segment.code, {}, {}, widget});
        }
        Shown &shown = m_shown[index];
        shown.text = segment.text;
        if (segment.code)
            static_cast<CodeBlock *>(shown.widget)->setCode(segment.text, segment.lang);
        else
            renderProse(shown, linkTargets);
    }
    dropSegmentsFrom(m_finished + tail.size());

    for (const MessageSegment &segment : tail.first(tail.size() - 1))
        addLinkTargets(segment, m_finishedTargets);
    m_finished += tail.size() - 1;
    m_tailStart = tail.last().start;
}

void AssistantMessageWidget::renderProse(Shown &shown, const QStringList &linkTargets)
{
    QString markdown;
    for (const QString &target : linkTargets) {
        const QString label = linkTarget().match(target).captured(1);
        if (shown.text.contains(label, Qt::CaseInsensitive))
            markdown += target + QLatin1Char('\n');
    }
    if (!markdown.isEmpty())
        markdown += QLatin1Char('\n');
    markdown += shown.text;
    if (markdown == shown.markdown)
        return;
    shown.markdown = markdown;
    auto *label = static_cast<ProseLabel *>(shown.widget);
    label->setHtml(proseToHtml(markdown));
    // Nothing but link targets: no empty line for them.
    label->setHidden(QString(shown.text).remove(linkTarget()).trimmed().isEmpty());
}

void AssistantMessageWidget::dropSegmentsFrom(qsizetype index)
{
    while (m_shown.size() > index) {
        QWidget *widget = m_shown.takeLast().widget;
        m_body->removeWidget(widget);
        delete widget;
    }
}
