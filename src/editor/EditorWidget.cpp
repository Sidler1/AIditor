#include "EditorWidget.h"

#include "CodeTooltip.h"
#include "CompletionPopup.h"
#include "Language.h"
#include "OverlayScrollBar.h"
#include "SyntaxHighlighter.h"
#include "TextPositions.h"
#include "syntax/SyntaxService.h"

#include <QContextMenuEvent>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QWheelEvent>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSettings>
#include <QStyle>
#include <QSaveFile>
#include <QStringConverter>
#include <QTextBlock>
#include <QTextLayout>
#include <QTimer>
#include <QToolTip>
#include <QtMath>

#include <algorithm>
#include <limits>

namespace {

// Spaces and tabs at the start of text.
int leadingWhitespace(const QString &text)
{
    int length = 0;
    while (length < text.size() &&
           (text.at(length) == QLatin1Char(' ') || text.at(length) == QLatin1Char('\t')))
        ++length;
    return length;
}

class LineNumberArea : public QWidget {
public:
    explicit LineNumberArea(EditorWidget *editor)
        : QWidget(editor)
        , m_editor(editor)
    {}

    QSize sizeHint() const override
    {
        return {m_editor->lineNumberAreaWidth(), 0};
    }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        m_editor->lineNumberAreaPaintEvent(event);
    }

private:
    EditorWidget *m_editor;
};

// At the same time; each one costs time in every paint.
constexpr qsizetype kMaxUnderlines = 200;

QColor diagnosticColor(LspDiagnostic::Severity severity)
{
    switch (severity) {
    case LspDiagnostic::Severity::Error:
        return EditorTheme::kError;
    case LspDiagnostic::Severity::Warning:
        return EditorTheme::kWarning;
    case LspDiagnostic::Severity::Information:
        return QGuiApplication::palette().color(QPalette::Link);
    case LspDiagnostic::Severity::Hint:
        break;
    }
    return QGuiApplication::palette().color(QPalette::PlaceholderText);
}

// make needs a tab before each command, so these never indent with spaces.
bool isMakefile(const QString &path)
{
    const QString name = QFileInfo(path).fileName().toLower();
    return name == QLatin1String("makefile") || name == QLatin1String("gnumakefile") ||
           name.startsWith(QLatin1String("makefile.")) || name.endsWith(QLatin1String(".mk")) ||
           name.endsWith(QLatin1String(".mak"));
}

} // namespace

EditorWidget::EditorWidget(QWidget *parent)
    : QPlainTextEdit(parent)
    , m_lineNumberArea(new LineNumberArea(this))
    , m_highlighter(new SyntaxHighlighter(document()))
    , m_language(LanguageRegistry::instance().plainText())
    , m_watcher(new QFileSystemWatcher(this))
    , m_externalChangeTimer(new QTimer(this))
    , m_diagnosticTimer(new QTimer(this))
{
    // Auto-hiding overlay-style scrollbars (idle = invisible handle). Must be
    // installed before anything below connects to verticalScrollBar() — the
    // swap deletes the old bar.
    setVerticalScrollBar(new OverlayScrollBar(Qt::Vertical, this));
    setHorizontalScrollBar(new OverlayScrollBar(Qt::Horizontal, this));

    // Editors and external tools (AI plugins!) modify files in bursts;
    // debounce and handle once things settle.
    m_externalChangeTimer->setSingleShot(true);
    m_externalChangeTimer->setInterval(150);
    connect(m_watcher, &QFileSystemWatcher::fileChanged, this,
            [this] { m_externalChangeTimer->start(); });
    // A folder is watched only while the file is missing.
    connect(m_watcher, &QFileSystemWatcher::directoryChanged, this,
            [this] { m_externalChangeTimer->start(); });
    connect(m_externalChangeTimer, &QTimer::timeout, this, &EditorWidget::handleExternalChange);

    m_highlighter->setLanguage(m_language);
    const QSettings settings;
    QString fontFamily = settings.value(QStringLiteral("editor/fontFamily")).toString();
    if (fontFamily.isEmpty()) {
        fontFamily = QFontDatabase::hasFamily(QStringLiteral("JetBrains Mono"))
                         ? QStringLiteral("JetBrains Mono")
                         : QFontDatabase::systemFont(QFontDatabase::FixedFont).family();
    }
    QFont editorFont(fontFamily);
    editorFont.setPointSize(settings.value(QStringLiteral("editor/fontSize"), 11).toInt());
    m_baseFont = editorFont;
    setFont(editorFont);
    setTabWidth(settings.value(QStringLiteral("editor/tabWidth"), 4).toInt());
    setIndentWithSpaces(settings.value(QStringLiteral("editor/indentWithSpaces"), true).toBool());
    setWordWrap(settings.value(QStringLiteral("editor/wordWrap"), false).toBool());

    connect(this, &QPlainTextEdit::blockCountChanged, this,
            &EditorWidget::updateLineNumberAreaWidth);
    connect(this, &QPlainTextEdit::updateRequest, this, &EditorWidget::updateLineNumberArea);
    connect(this, &QPlainTextEdit::cursorPositionChanged, this, [this] {
        // The gutter emphasizes the current line's number — repaint it only
        // when the cursor actually changes lines, not on every keystroke.
        if (const int block = textCursor().blockNumber(); block != m_lastCursorBlock) {
            m_lastCursorBlock = block;
            m_lineNumberArea->update();
        }
        updateCompletion();
        updateBracketMatch();
        // With a search open, moving the cursor moves the *current* match —
        // re-mark it (visible region only; calls applyExtraSelections itself).
        if (searchActive()) {
            // This synchronous rescan covers any pass the contentsChanged
            // handler queued for the same edit — don't run it twice.
            if (m_searchHighlightTimer)
                m_searchHighlightTimer->stop();
            updateSearchHighlights();
        } else {
            applyExtraSelections();
        }
    });
    m_searchCountTimer = new QTimer(this);
    m_searchCountTimer->setSingleShot(true);
    m_searchCountTimer->setInterval(200);
    connect(m_searchCountTimer, &QTimer::timeout, this, &EditorWidget::recountSearchMatches);
    m_searchHighlightTimer = new QTimer(this);
    m_searchHighlightTimer->setSingleShot(true);
    m_searchHighlightTimer->setInterval(0);
    connect(m_searchHighlightTimer, &QTimer::timeout, this,
            &EditorWidget::updateSearchHighlights);
    connect(document(), &QTextDocument::contentsChanged, this, [this] {
        m_plainTextCacheValid = false;
        if (!m_searchTerm.isEmpty()) {
            // Visible-region highlight pass (cheap), via a 0ms single-shot:
            // a typing edit also fires cursorPositionChanged, whose handler
            // rescans synchronously and cancels this — one pass per edit. The
            // timer covers edits that leave the cursor in place (e.g. the
            // trailing-whitespace trim on save).
            m_searchHighlightTimer->start();
            m_searchCountTimer->start(); // full count, debounced
        }
    });
    connect(document(), &QTextDocument::contentsChange, this, &EditorWidget::updateSyntaxText);
    m_diagnosticTimer->setSingleShot(true);
    m_diagnosticTimer->setInterval(0);
    connect(m_diagnosticTimer, &QTimer::timeout, this, [this] {
        updateDiagnosticSelections();
        applyExtraSelections();
    });
    connect(document(), &QTextDocument::contentsChange, this,
            [this](int position, int removed, int added) {
                m_hoverOffset = -1;
                if (m_diagnostics.isEmpty())
                    return;
                m_diagnostics.move(position, removed, added);
                m_diagnosticTimer->start();
            });
    connect(verticalScrollBar(), &QScrollBar::valueChanged, this,
            &EditorWidget::updateVisibleMarks);

    updateLineNumberAreaWidth();
    applyExtraSelections();
}

void EditorWidget::setSearchTerm(const QString &term, bool caseSensitive, bool wholeWord,
                                 bool regex)
{
    m_searchTerm = term;
    m_searchCaseSensitive = caseSensitive;
    m_searchWholeWord = wholeWord;
    m_searchRegex = regex;
    rebuildSearchPattern();
    // The current match is the editor's own selection, whose opaque Highlight
    // paints over any ExtraSelection — so the stylesheet tints the selection
    // itself orange while a search is active (conditional repolish: this only
    // fires when search opens/closes, not per keystroke).
    if (const bool active = searchActive(); property("searchActive").toBool() != active) {
        setProperty("searchActive", active);
        style()->unpolish(this);
        style()->polish(this);
    }
    updateSearchHighlights(); // visible region only — cheap
    // Debounce the full-document count: a rare/no-match term scans the whole
    // document, and setSearchTerm fires on every find-field keystroke. An
    // empty term (clearing search) is free, so update it immediately.
    if (m_searchTerm.isEmpty() || !m_searchCountTimer)
        recountSearchMatches();
    else
        m_searchCountTimer->start();
}

namespace {

// The matches in one line as a match in the whole text sees them: the line
// breaks around the line are part of the subject, so ^ matches on an empty
// line but not after a final line break, as in the whole text. A match starts
// at lineSubjectStart(block) + capturedStart(); one that starts after the line
// break belongs to the next line.
QRegularExpressionMatchIterator lineMatches(const QRegularExpression &re, const QTextBlock &block)
{
    QString subject;
    subject.reserve(block.length() + 1);
    if (block.position() > 0)
        subject += QLatin1Char('\n');
    subject += block.text();
    if (block.next().isValid())
        subject += QLatin1Char('\n');
    return re.globalMatch(subject, block.position() > 0 ? 1 : 0);
}

int lineSubjectStart(const QTextBlock &block)
{
    return block.position() == 0 ? 0 : block.position() - 1;
}

// A final line break ends the last line; the empty block after it is no line
// to search, so "$" and "^$" do not match there (PCRE's "^" already does not).
bool afterFinalLineBreak(const QTextBlock &block)
{
    return block.position() > 0 && block.length() == 1 && !block.next().isValid();
}

bool afterFinalLineBreak(const QString &text, const QRegularExpressionMatch &match)
{
    return match.capturedStart() == text.size() && text.endsWith(QLatin1Char('\n'));
}

} // namespace

void EditorWidget::rebuildSearchPattern()
{
    if (m_searchTerm.isEmpty()) {
        m_searchRe = QRegularExpression();
        return;
    }
    QString pattern = m_searchRegex ? m_searchTerm : QRegularExpression::escape(m_searchTerm);
    if (m_searchWholeWord)
        pattern = QStringLiteral("\\b(?:") + pattern + QStringLiteral(")\\b");
    // ^ and $ match at every line, as in the per-line highlight pass.
    QRegularExpression::PatternOptions options = QRegularExpression::UseUnicodePropertiesOption |
                                                 QRegularExpression::MultilineOption;
    if (!m_searchCaseSensitive)
        options |= QRegularExpression::CaseInsensitiveOption;
    m_searchRe = QRegularExpression(pattern, options);
    m_searchRe.optimize();
}

bool EditorWidget::searchActive() const
{
    return !m_searchTerm.isEmpty() && m_searchRe.isValid();
}

QTextBlock EditorWidget::lastVisibleBlock() const
{
    return cursorForPosition(QPoint(viewport()->width() - 1, viewport()->height() - 1)).block();
}

void EditorWidget::updateSyntaxText(int position, int removed, int added)
{
    if (m_syntaxLength < 0)
        return;
    const int length = document()->characterCount() - 1;
    // Qt sometimes counts the end of the document as a changed character.
    removed = qMin(removed, m_syntaxLength - position);
    added = qMin(added, length - position);
    if (added == length || m_syntaxLength - removed + added != length) {
        m_syntax->setDocument(m_language->id, exactText());
    } else {
        QTextCursor cursor(document());
        cursor.setPosition(position);
        cursor.setPosition(position + added, QTextCursor::KeepAnchor);
        m_syntax->edit(
            position, removed,
            cursor.selectedText().replace(QChar(QChar::ParagraphSeparator), QLatin1Char('\n')));
    }
    m_syntaxLength = length;
}

void EditorWidget::updateSyntaxColors()
{
    // While a parse is pending, the tree does not match the text.
    if (m_syntaxLength >= 0 && !m_syntax->isPending())
        m_highlighter->applyTree(m_syntax->tree(), firstVisibleBlock(), lastVisibleBlock());
}

// Colors and marks exist only in the visible lines; call it when others are visible.
void EditorWidget::updateVisibleMarks()
{
    updateSyntaxColors();
    updateDiagnosticSelections();
    if (!m_searchTerm.isEmpty())
        updateSearchHighlights(); // applies all selections
    else if (!m_diagnostics.isEmpty())
        applyExtraSelections();
}

void EditorWidget::updateSearchHighlights()
{
    // Highlight only the visible region: retained ExtraSelection cursors are
    // live QTextCursors the document must adjust on every edit, so keeping
    // one per match made typing O(matches) in large files.
    m_searchSelections.clear();
    if (searchActive()) {
        // Other matches: the selection color at ~half strength; the current
        // match gets a warm orange fill (a different hue, not just a brighter
        // gray) so it reads instantly even while focus sits in the find bar.
        QTextCharFormat format;
        // App palette, not widget palette: the stylesheet retargets this
        // widget's Highlight to the current-match orange while searching.
        QColor matchColor = QGuiApplication::palette().color(QPalette::Highlight);
        matchColor.setAlphaF(0.55f);
        format.setBackground(matchColor);
        QTextCharFormat currentFormat;
        QColor currentColor = EditorTheme::kCurrentMatch;
        currentColor.setAlphaF(0.35f); // translucent: syntax colors stay readable
        currentFormat.setBackground(currentColor);
        const QTextCursor cur = textCursor();
        const int currentStart = cur.selectionStart();
        const int currentEnd = cur.selectionEnd();

        // Match only the visible blocks' text. Scanning to the next match
        // anywhere past the viewport (up to the whole remainder for a no-match
        // term) on every keystroke/scroll was the old O(document) cost.
        const int lastBlockNo = lastVisibleBlock().blockNumber();
        for (QTextBlock block = cursorForPosition(QPoint(0, 0)).block();
             block.isValid() && block.blockNumber() <= lastBlockNo; block = block.next()) {
            if (afterFinalLineBreak(block))
                continue;
            // A zero-width match ("^", "$", "\b") is an empty selection: on
            // an empty line the line is marked, elsewhere viewportEvent()
            // draws a bar.
            const bool emptyLine = block.length() == 1;
            auto it = lineMatches(m_searchRe, block);
            while (it.hasNext()) {
                const QRegularExpressionMatch match = it.next();
                const int start = lineSubjectStart(block) + match.capturedStart();
                if (start >= block.position() + block.length())
                    break; // starts in the next line
                const int end = start + match.capturedLength();
                QTextEdit::ExtraSelection selection;
                selection.cursor = QTextCursor(block);
                selection.cursor.setPosition(start);
                selection.cursor.setPosition(end, QTextCursor::KeepAnchor);
                selection.format =
                    (start == currentStart && end == currentEnd) ? currentFormat : format;
                if (emptyLine)
                    selection.format.setProperty(QTextFormat::FullWidthSelection, true);
                m_searchSelections.append(selection);
            }
        }
    }
    applyExtraSelections();
}

QString EditorWidget::plainTextSnapshot()
{
    if (!m_plainTextCacheValid) {
        m_plainTextCache = exactText();
        m_plainTextCacheValid = true;
    }
    return m_plainTextCache; // implicitly shared — no copy
}

void EditorWidget::recountSearchMatches()
{
    int count = 0;
    int current = 0; // 1-based index of the match the cursor sits on, else 0
    if (searchActive()) {
        const int caret = textCursor().selectionStart();
        // One cached plain-text copy + a globalMatch sweep (~5-30ms on a
        // 200k-line file). Snapshot positions line up with document positions,
        // so the caret comparison still holds.
        const QString text = plainTextSnapshot();
        auto it = m_searchRe.globalMatch(text);
        while (it.hasNext() && count < 5000) {
            // Zero-width matches count too ("^", "$", "^$"): the highlights
            // mark them, find and replace visit them.
            const QRegularExpressionMatch match = it.next();
            if (afterFinalLineBreak(text, match))
                break;
            ++count;
            if (current == 0 && match.capturedStart() == caret)
                current = count;
        }
    }
    emit searchMatchesChanged(current, count);
}

bool EditorWidget::findNextMatch(bool backward)
{
    if (!searchActive())
        return false;
    const QTextCursor cur = textCursor();
    int start = -1;
    int len = 0;
    if (!backward) {
        // Match over the plain text, not document()->find(): a no-match wrap
        // used to walk the fragment tree twice (~170ms on a 200k-line file).
        // Snapshot positions line up with document positions.
        const QString hay = plainTextSnapshot();
        QRegularExpressionMatch m = m_searchRe.match(hay, cur.selectionEnd());
        // A zero-width match (e.g. regex "a*", "\b") at the cursor would never
        // advance — step past it so repeated Find Next still progresses; at
        // the very end of the document there is nothing to step past, so wrap.
        if (m.hasMatch() && m.capturedLength() == 0 && m.capturedStart() == cur.selectionEnd())
            m = m_searchRe.match(hay, m.capturedStart() < hay.size() ? m.capturedStart() + 1 : 0);
        if (!m.hasMatch() || afterFinalLineBreak(hay, m))
            m = m_searchRe.match(hay, 0); // wrap to start
        if (m.hasMatch() && !afterFinalLineBreak(hay, m)) {
            start = m.capturedStart();
            len = m.capturedLength();
        }
    } else {
        // Last match starting before the cursor; else the last match overall.
        // Scan block-by-block backwards from the cursor (like
        // updateBracketMatch) — iterating every match in the document made
        // Shift+F3 O(total matches) per press.
        const int limit = cur.selectionStart();
        const auto lastMatchBefore = [this, &start, &len](const QTextBlock &block, int maxStart) {
            if (afterFinalLineBreak(block))
                return;
            auto it = lineMatches(m_searchRe, block);
            while (it.hasNext()) {
                const QRegularExpressionMatch m = it.next();
                const int matchStart = lineSubjectStart(block) + m.capturedStart();
                if (matchStart >= maxStart || matchStart >= block.position() + block.length())
                    return; // past the limit, or in the next line
                start = matchStart;
                len = m.capturedLength();
            }
        };
        for (QTextBlock block = document()->findBlock(limit); block.isValid() && start < 0;
             block = block.previous())
            lastMatchBefore(block, limit);
        // Wrap: the last match in the document (every start beats the limit).
        for (QTextBlock block = document()->lastBlock(); block.isValid() && start < 0;
             block = block.previous())
            lastMatchBefore(block, document()->characterCount());
    }
    if (start < 0)
        return false;
    QTextCursor c(document());
    c.setPosition(start);
    c.setPosition(start + len, QTextCursor::KeepAnchor);
    setTextCursor(c);
    centerCursor();
    // Refresh "x of N" for the new position — debounced, like setSearchTerm:
    // find-as-you-type calls this on every find-field keystroke, and the
    // current-match highlight already updated via cursorPositionChanged.
    if (m_searchCountTimer)
        m_searchCountTimer->start();
    else
        recountSearchMatches();
    return true;
}

QString EditorWidget::expandReplacement(const QRegularExpressionMatch &match,
                                        const QString &replacement) const
{
    // Plain/whole-word modes insert the replacement verbatim. Regex mode
    // honors back references \1..\99 taken from this match, with the rules of
    // QString::replace(QRegularExpression): a number above the capture count
    // stays literal text, and \0 is not a reference.
    if (!m_searchRegex)
        return replacement;
    const int captures = m_searchRe.captureCount();
    QString out;
    out.reserve(replacement.size());
    const qsizetype size = replacement.size();
    for (qsizetype i = 0; i < size; ++i) {
        const QChar ch = replacement.at(i);
        if (ch == QLatin1Char('\\') && i + 1 < size) {
            int no = replacement.at(i + 1).digitValue();
            if (no > 0 && no <= captures) {
                qsizetype len = 2;
                if (i + 2 < size) {
                    const int second = replacement.at(i + 2).digitValue();
                    if (second != -1 && no * 10 + second <= captures) {
                        no = no * 10 + second;
                        len = 3;
                    }
                }
                out += match.capturedView(no);
                i += len - 1;
                continue;
            }
        }
        out += ch;
    }
    return out;
}

bool EditorWidget::replaceCurrent(const QString &replacement)
{
    if (!searchActive() || isReadOnly())
        return false;
    QTextCursor cursor = textCursor();
    // Match in the document text at the selection, not in the selection
    // alone, so lookbehind, lookahead, ^, $ and \b see the text around it. An
    // empty selection is the current match of a zero-width match ("^$").
    const QString text = plainTextSnapshot();
    const QRegularExpressionMatch m =
        m_searchRe.match(text, cursor.selectionStart(), QRegularExpression::NormalMatch,
                         QRegularExpression::AnchorAtOffsetMatchOption);
    if (m.hasMatch() && m.capturedEnd() == cursor.selectionEnd() &&
        !afterFinalLineBreak(text, m)) {
        cursor.insertText(expandReplacement(m, replacement));
        setTextCursor(cursor); // find on after the inserted text
    }
    return findNextMatch();
}

int EditorWidget::replaceAll(const QString &replacement)
{
    if (!searchActive() || isReadOnly())
        return 0;
    // The exact text (U+00A0 kept), as find and count see it.
    const QString text = plainTextSnapshot();
    QString replaced;
    replaced.reserve(text.size());
    int count = 0;
    qsizetype last = 0;
    auto it = m_searchRe.globalMatch(text);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        if (afterFinalLineBreak(text, m))
            break;
        replaced += QStringView(text).mid(last, m.capturedStart() - last);
        replaced += expandReplacement(m, replacement);
        last = m.capturedEnd();
        ++count;
    }
    if (count == 0)
        return 0;
    replaced += QStringView(text).mid(last);

    // Changes only the differing part, in one edit block: one undo step.
    replaceText(replaced);
    return count;
}

void EditorWidget::gotoLine(int line)
{
    const QTextBlock block = document()->findBlockByNumber(line - 1);
    if (!block.isValid())
        return;
    setTextCursor(QTextCursor(block));
    centerCursor();
    setFocus();
}

void EditorWidget::gotoPosition(LspPosition position)
{
    QTextCursor cursor(document());
    cursor.setPosition(TextPositions::toOffset(document(), position));
    setTextCursor(cursor);
    centerCursor();
    setFocus();
}

EditorPlace EditorWidget::place() const
{
    const QTextCursor cursor = textCursor();
    EditorPlace place;
    place.line = cursor.blockNumber();
    place.column = cursor.positionInBlock();
    place.firstVisibleLine = firstVisibleBlock().blockNumber();
    return place;
}

void EditorWidget::applyPlace(const EditorPlace &place)
{
    QTextDocument *doc = document();
    const int lastLine = doc->blockCount() - 1;
    const QTextBlock block = doc->findBlockByNumber(qBound(0, place.line, lastLine));
    QTextCursor cursor(block);
    cursor.setPosition(block.position() + qBound(0, place.column, block.length() - 1));
    setTextCursor(cursor);
    const QTextBlock top = doc->findBlockByNumber(qBound(0, place.firstVisibleLine, lastLine));
    verticalScrollBar()->setValue(top.firstLineNumber());
}

QString EditorWidget::displayName() const
{
    if (!m_filePath.isEmpty())
        return QFileInfo(m_filePath).fileName();
    return m_untitledNumber > 0 ? tr("Untitled-%1").arg(m_untitledNumber) : tr("Untitled");
}

void EditorWidget::watchCurrentFile()
{
    const QStringList watched = m_watcher->files() + m_watcher->directories();
    if (!watched.isEmpty())
        m_watcher->removePaths(watched);
    if (m_filePath.isEmpty())
        return;
    if (QFile::exists(m_filePath)) {
        m_watcher->addPath(m_filePath);
        return;
    }
    if (!m_missingOnDisk)
        return;
    // Watch the nearest folder that exists, to notice the file coming back;
    // each change there moves the watch down as folders come back.
    QString folder = QFileInfo(m_filePath).absolutePath();
    while (!QFileInfo(folder).isDir()) {
        const QString parent = QFileInfo(folder).absolutePath();
        if (parent == folder)
            return;
        folder = parent;
    }
    m_watcher->addPath(folder);
}

void EditorWidget::clearMissingOnDisk()
{
    m_missingOnDisk = false;
    m_editedBeforeMissing = false;
    m_textWhenMissing.clear();
}

void EditorWidget::noteDiskState(const QString &path)
{
    const QFileInfo file(path);
    m_diskModified = file.exists() ? file.lastModified() : QDateTime();
    m_diskSize = file.exists() ? file.size() : -1;
}

void EditorWidget::handleExternalChange()
{
    if (!QFile::exists(m_filePath)) {
        if (!m_missingOnDisk) {
            m_missingOnDisk = true;
            m_editedBeforeMissing = document()->isModified();
            if (!m_editedBeforeMissing)
                m_textWhenMissing = exactText();
            // Keep the buffer; mark it modified so closing prompts to save —
            // but not for a read-only buffer (e.g. a decode-error file), where
            // every save path is blocked and the prompt could never succeed.
            if (!isReadOnly())
                document()->setModified(true);
            emit fileRemovedFromDisk();
        }
        watchCurrentFile(); // the nearest folder that exists
        return;
    }
    // The flag set on deletion says nothing about edits: compare the text.
    const bool edited = m_missingOnDisk
                            ? m_editedBeforeMissing || exactText() != m_textWhenMissing
                            : document()->isModified();
    const bool wasMissing = m_missingOnDisk;
    clearMissingOnDisk();
    watchCurrentFile(); // atomic replace = new inode, re-arm the watch

    QFile file(m_filePath);
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QByteArray onDisk = file.readAll();
    if (onDisk == m_diskContent) {
        // Our own save, a spurious event, or the file back as it was.
        if (wasMissing && !edited)
            document()->setModified(false);
        return;
    }

    if (edited) {
        if (onDisk != m_askedDiskContent) // else the Save question asked already
            emit externalChangeConflict();
    } else {
        reloadFromDisk();
        emit reloadedFromDisk();
    }
}

void EditorWidget::reloadFromDisk()
{
    QFile file(m_filePath);
    if (!file.open(QIODevice::ReadOnly))
        return;
    const int cursorPosition = textCursor().position();
    const int cursorLine = textCursor().blockNumber();
    const int scrollValue = verticalScrollBar()->value();
    const bool wasPlain = m_degraded || m_decodeError;
    m_diskContent = file.readAll();
    noteDiskState(m_filePath);
    m_askedDiskContent.reset();
    clearMissingOnDisk();
    m_degraded = exceedsDegradedThreshold(m_diskContent);
    applyDegradedMode(); // a file that grew past the threshold drops highlighting
    const QString text = decodeDiskContent();
    if (wasPlain || m_degraded || m_decodeError) {
        // Load anew: no undo step keeps a copy of a large text or one with
        // replacement characters that a save would write back.
        setPlainText(text);
        QTextCursor cursor = textCursor();
        cursor.setPosition(qMin(cursorPosition, qMax(0, document()->characterCount() - 1)));
        setTextCursor(cursor);
        verticalScrollBar()->setValue(scrollValue);
    } else {
        // One undo step back to the text before; the cursor moves with its line.
        replaceText(text);
        verticalScrollBar()->setValue(scrollValue + textCursor().blockNumber() - cursorLine);
    }
    detectIndentStyle();
    updateIndentStyle();
    document()->setModified(false);
    watchCurrentFile();
}

void EditorWidget::setFilePath(const QString &path)
{
    if (m_filePath == path)
        return;
    m_filePath = path;
    watchCurrentFile();
    // Re-detect on every path change (open, save-as); a manual language
    // choice sticks only as long as the file path does. Large-file mode keeps
    // highlighting off regardless of the detected language.
    if (!m_degraded)
        setLanguage(LanguageRegistry::instance().forFile(m_filePath));
    updateIndentStyle(); // a Makefile indents with tabs
    emit filePathChanged(m_filePath);
}

void EditorWidget::setLanguage(const Language *language)
{
    if (!language)
        language = LanguageRegistry::instance().plainText();
    if (m_language == language)
        return;
    m_language = language;
    m_highlighter->setLanguage(language);
    const bool hasGrammar = SyntaxTree::supports(language->id);
    if (hasGrammar && !m_syntax) {
        m_syntax = new SyntaxService(this);
        connect(m_syntax, &SyntaxService::parsed, this, &EditorWidget::updateSyntaxColors);
    }
    m_syntaxLength = hasGrammar ? document()->characterCount() - 1 : -1;
    if (m_syntax)
        m_syntax->setDocument(language->id, hasGrammar ? exactText() : QString());
    emit languageChanged(language);
}

bool EditorWidget::exceedsDegradedThreshold(const QByteArray &bytes)
{
    constexpr qsizetype kLargeBytes = 5 * 1024 * 1024; // 5 MB
    constexpr int kLongLine = 100000;                  // minified-file heuristic
    if (bytes.size() > kLargeBytes)
        return true;
    int run = 0;
    for (const char c : bytes) {
        if (c == '\n')
            run = 0;
        else if (++run > kLongLine)
            return true;
    }
    return false;
}

void EditorWidget::applyDegradedMode()
{
    // Very large / minified files: skip syntax highlighting (plain text has no
    // rules) and word wrap (wrapping a megabyte-long line is pathological).
    // The file stays editable.
    if (m_degraded) {
        setWordWrap(false);
        setLanguage(LanguageRegistry::instance().plainText());
    }
}

bool EditorWidget::loadFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    loadContent(path, file.readAll());
    return true;
}

void EditorWidget::loadContent(const QString &path, const QByteArray &content)
{
    clearMissingOnDisk();
    m_diskContent = content;
    noteDiskState(path);
    m_askedDiskContent.reset();
    m_degraded = exceedsDegradedThreshold(m_diskContent);
    // Pick the language before inserting text: setPlainText runs a full
    // highlight pass, and detection in setFilePath() would run a second one.
    if (m_degraded)
        applyDegradedMode();
    else
        setLanguage(LanguageRegistry::instance().forFile(path));
    setPlainText(decodeDiskContent());
    document()->setModified(false);
    detectIndentStyle();
    setFilePath(QFileInfo(path).absoluteFilePath());
    updateIndentStyle(); // also when the path stays the same
}

void EditorWidget::setPathAfterRename(const QString &path)
{
    // The bytes on disk are the same as before the rename, so m_diskContent
    // still tells our own file from an external change.
    clearMissingOnDisk();
    setFilePath(QFileInfo(path).absoluteFilePath());
}

QString EditorWidget::exactText() const
{
    QString text = document()->toRawText();
    text.replace(QChar(QChar::ParagraphSeparator), QLatin1Char('\n'));
    return text;
}

void EditorWidget::replaceText(const QString &newText)
{
    const QString oldText = exactText();
    const qsizetype shorter = qMin(oldText.size(), newText.size());
    qsizetype head = 0;
    while (head < shorter && oldText.at(head) == newText.at(head))
        ++head;
    if (head > 0 && oldText.at(head - 1).isHighSurrogate())
        --head; // do not cut a character in two
    qsizetype tail = 0;
    while (tail < shorter - head &&
           oldText.at(oldText.size() - 1 - tail) == newText.at(newText.size() - 1 - tail))
        ++tail;
    if (tail > 0 && oldText.at(oldText.size() - tail).isLowSurrogate())
        --tail;

    QTextCursor cursor(document());
    cursor.beginEditBlock();
    cursor.setPosition(int(head));
    cursor.setPosition(int(oldText.size() - tail), QTextCursor::KeepAnchor);
    cursor.insertText(newText.sliced(head, newText.size() - head - tail));
    cursor.endEditBlock();
}

namespace {

// Line ending codes: 'n' LF, 'c' CRLF, 'r' lone CR.
QLatin1StringView endingText(char code)
{
    return code == 'c' ? QLatin1StringView("\r\n")
                       : code == 'r' ? QLatin1StringView("\r") : QLatin1StringView("\n");
}

// The lines of raw text and the ending after each but the last.
void splitLines(QStringView text, QList<QStringView> *lines, QByteArray *endings)
{
    qsizetype start = 0;
    for (qsizetype i = 0; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (c != QLatin1Char('\n') && c != QLatin1Char('\r'))
            continue;
        lines->append(text.sliced(start, i - start));
        if (c == QLatin1Char('\r') && i + 1 < text.size() && text.at(i + 1) == QLatin1Char('\n')) {
            endings->append('c');
            ++i;
        } else {
            endings->append(c == QLatin1Char('\r') ? 'r' : 'n');
        }
        start = i + 1;
    }
    lines->append(text.sliced(start));
}

// For each line of b, the index of the equal line of a it stems from, or -1.
// After the common head and tail, a line diff (Myers) runs on the rest, so
// lines between separate edits are found too, also after undo. It runs only
// when a mixed file is saved, so typing costs nothing. Past kMaxEdits
// differences the lines in between count as new.
QList<qsizetype> matchLines(const QList<QStringView> &a, const QList<QStringView> &b)
{
    QList<qsizetype> origin(b.size(), -1);
    qsizetype head = 0;
    while (head < a.size() && head < b.size() && a[head] == b[head]) {
        origin[head] = head;
        ++head;
    }
    qsizetype tail = 0;
    while (tail < a.size() - head && tail < b.size() - head &&
           a[a.size() - 1 - tail] == b[b.size() - 1 - tail]) {
        origin[b.size() - 1 - tail] = a.size() - 1 - tail;
        ++tail;
    }
    const int n = int(a.size() - head - tail);
    const int m = int(b.size() - head - tail);
    if (n == 0 || m == 0)
        return origin;

    constexpr int kMaxEdits = 1000;
    const int maxD = qMin(n + m, kMaxEdits);
    const int offset = maxD + 1;
    QList<int> v(2 * offset + 1, 0); // furthest x per diagonal k, at offset + k
    QList<QList<int>> trace;         // v before step d, for k in [-d, d]
    int found = -1;
    for (int d = 0; d <= maxD && found < 0; ++d) {
        trace.append(v.mid(offset - d, 2 * d + 1));
        for (int k = -d; k <= d; k += 2) {
            int x = (k == -d || (k != d && v[offset + k - 1] < v[offset + k + 1]))
                        ? v[offset + k + 1]
                        : v[offset + k - 1] + 1;
            int y = x - k;
            while (x < n && y < m && a[head + x] == b[head + y]) {
                ++x;
                ++y;
            }
            v[offset + k] = x;
            if (x >= n && y >= m) {
                found = d;
                break;
            }
        }
    }
    if (found < 0)
        return origin;

    int x = n;
    int y = m;
    for (int d = found; d > 0; --d) {
        const QList<int> &before = trace[d];
        const auto at = [&](int k) { return before[k + d]; };
        const int k = x - y;
        const int prevK = (k == -d || (k != d && at(k - 1) < at(k + 1))) ? k + 1 : k - 1;
        const int prevX = at(prevK);
        const int prevY = prevX - prevK;
        while (x > prevX && y > prevY) {
            --x;
            --y;
            origin[head + y] = head + x;
        }
        x = prevX;
        y = prevY;
    }
    while (x > 0 && y > 0) {
        --x;
        --y;
        origin[head + y] = head + x;
    }
    return origin;
}

} // namespace

void EditorWidget::noteLineEndings(QStringView text)
{
    // A file with one kind of ending needs no more than m_crlf.
    if (!text.contains(QLatin1Char('\r'))) {
        setLineEndingState(false, false, 'n');
        return;
    }
    qsizetype lf = 0, crlf = 0, cr = 0;
    for (qsizetype i = 0; i < text.size(); ++i) {
        if (text.at(i) == QLatin1Char('\n')) {
            ++lf;
        } else if (text.at(i) == QLatin1Char('\r')) {
            if (i + 1 < text.size() && text.at(i + 1) == QLatin1Char('\n')) {
                ++crlf;
                ++i;
            } else {
                ++cr;
            }
        }
    }
    const bool mixed = (lf > 0) + (crlf > 0) + (cr > 0) > 1;
    // The most frequent kind; a tie goes to LF, then CRLF.
    const char most = lf >= crlf && lf >= cr ? 'n' : crlf >= cr ? 'c' : 'r';
    // A file of lone CRs is saved with LF, as before.
    setLineEndingState(mixed ? most == 'c' : crlf > 0, mixed, mixed ? most : 'n');
}

void EditorWidget::setLineEndingState(bool crlf, bool mixed, char newEnding)
{
    const bool changed = crlf != m_crlf || mixed != m_mixedEndings;
    m_crlf = crlf;
    m_mixedEndings = mixed;
    m_newLineEnding = newEnding;
    if (changed)
        emit lineEndingChanged(m_crlf);
}

QString EditorWidget::withKeptLineEndings(const QString &text) const
{
    // The text as last read from or written to disk, with its endings.
    QByteArrayView bytes = m_diskContent;
    if (bytes.startsWith(QByteArrayView("\xEF\xBB\xBF", 3)))
        bytes = bytes.sliced(3);
    QStringDecoder decoder(QStringConverter::Utf8, QStringConverter::Flag::Stateless);
    const QString disk = decoder.decode(bytes);
    QList<QStringView> diskLines;
    QByteArray diskEndings;
    splitLines(disk, &diskLines, &diskEndings);

    const QList<QStringView> lines = QStringView(text).split(QLatin1Char('\n'));
    const QList<qsizetype> origin = matchLines(diskLines, lines);
    QString out;
    out.reserve(text.size() + lines.size());
    for (qsizetype i = 0; i < lines.size(); ++i) {
        out += lines[i];
        if (i + 1 == lines.size())
            break;
        // A line that did not change keeps its ending; others get the most
        // frequent one, also the old last line, which had none.
        const qsizetype from = origin[i];
        out += endingText(from >= 0 && from < diskEndings.size() ? diskEndings[from]
                                                                 : m_newLineEnding);
    }
    return out;
}

QString EditorWidget::decodeDiskContent()
{
    QByteArrayView bytes = m_diskContent;
    const bool bom = bytes.startsWith(QByteArrayView("\xEF\xBB\xBF", 3));
    if (bom)
        bytes = bytes.sliced(3);
    QStringDecoder decoder(QStringConverter::Utf8, QStringConverter::Flag::Stateless);
    QString text = decoder.decode(bytes);
    const bool error = decoder.hasError();
    noteLineEndings(text);
    text.replace(QLatin1String("\r\n"), QLatin1String("\n"));
    // Lone \r (classic-Mac / mixed endings) would otherwise survive as
    // literal CR characters in the buffer. A mixed file finds its endings
    // again in m_diskContent on save.
    text.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    setReadOnly(error);
    if (bom != m_utf8Bom || error != m_decodeError) {
        m_utf8Bom = bom;
        m_decodeError = error;
        emit encodingChanged();
    }
    return text;
}

bool EditorWidget::isFileWritable() const
{
    if (m_filePath.isEmpty())
        return true;
    const QFileInfo info(m_filePath);
    return !info.exists() || info.isWritable();
}

void EditorWidget::setCrlfLineEndings(bool crlf)
{
    setLineEndingState(crlf, false, crlf ? 'c' : 'n');
}

void EditorWidget::setWordWrap(bool enabled)
{
    // Never wrap in degraded mode: laying out a megabyte-long line with wrapping
    // is the exact pathological case degraded mode exists to prevent, and would
    // hang the UI. Degraded buffers stay NoWrap regardless of the menu toggle.
    if (m_degraded)
        enabled = false;
    setLineWrapMode(enabled ? QPlainTextEdit::WidgetWidth : QPlainTextEdit::NoWrap);
    updateVisibleMarks(); // rewrapping changes which blocks are visible
}

void EditorWidget::trimTrailingWhitespace()
{
    QTextCursor edit(document());
    edit.beginEditBlock(); // one undo step for the whole pass
    for (QTextBlock block = document()->begin(); block.isValid(); block = block.next()) {
        const QString text = block.text();
        int end = text.size();
        while (end > 0 && (text.at(end - 1) == QLatin1Char(' ')
                           || text.at(end - 1) == QLatin1Char('\t')))
            --end;
        if (end < text.size()) {
            QTextCursor c(document());
            c.setPosition(block.position() + end);
            c.setPosition(block.position() + text.size(), QTextCursor::KeepAnchor);
            c.removeSelectedText();
        }
    }
    edit.endEditBlock();
}

bool EditorWidget::diskChangedSinceSync() const
{
    if (m_filePath.isEmpty())
        return false;
    QFile file(m_filePath);
    if (!file.exists())
        return false;
    if (m_missingOnDisk)
        return true;
    // An unreadable file is left to the save itself.
    return file.open(QIODevice::ReadOnly) && file.readAll() != m_diskContent;
}

void EditorWidget::noteDiskChangeAsked()
{
    QFile file(m_filePath);
    if (file.open(QIODevice::ReadOnly))
        m_askedDiskContent = file.readAll();
}

bool EditorWidget::saveFile(const QString &path, DiskChange diskChange)
{
    const QString target = path.isEmpty() ? m_filePath : path;
    if (target.isEmpty())
        return false;
    // The buffer holds U+FFFD where the original had undecodable bytes;
    // writing it back would permanently corrupt the file.
    if (m_decodeError)
        return false;
    // Never write over a change on disk that the tab has not taken in.
    if (diskChange == DiskChange::Refuse && QFileInfo(target).absoluteFilePath() == m_filePath &&
        diskChangedSinceSync())
        return false;
    if (m_saveCheck && !m_saveCheck(target))
        return false;

    if (QSettings().value(QStringLiteral("editor/trimTrailingWhitespace"), false).toBool())
        trimTrailingWhitespace();

    QSaveFile file(target);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    QByteArray content;
    QString mixedText;
    if (m_mixedEndings) {
        mixedText = withKeptLineEndings(exactText());
        content = mixedText.toUtf8();
    } else {
        content = exactText().toUtf8();
        if (m_crlf)
            content.replace('\n', "\r\n");
    }
    if (m_utf8Bom)
        content.prepend("\xEF\xBB\xBF");
    file.write(content);
    if (!file.commit())
        return false;

    m_diskContent = content;
    if (m_mixedEndings)
        noteLineEndings(mixedText); // the saved file may have one kind left
    noteDiskState(target);
    m_askedDiskContent.reset();
    clearMissingOnDisk();
    document()->setModified(false);
    setFilePath(QFileInfo(target).absoluteFilePath());
    watchCurrentFile(); // commit replaced the inode
    return true;
}

int EditorWidget::lineNumberAreaWidth() const
{
    int digits = 1;
    for (int max = qMax(1, blockCount()); max >= 10; max /= 10)
        ++digits;
    const qreal digit = QFontMetricsF(m_lineNumberArea->font()).horizontalAdvance(QLatin1Char('9'));
    return 12 + qCeil(digit * digits);
}

void EditorWidget::updateLineNumberAreaWidth()
{
    // 8px right margin so unwrapped text never touches the island edge.
    setViewportMargins(lineNumberAreaWidth(), m_topMargin, 8, 0);
}

void EditorWidget::updateLineNumberAreaGeometry()
{
    // Beside the viewport: it starts below the top margin too, so the numbers
    // stay on the lines of their code.
    const QRect cr = contentsRect();
    m_lineNumberArea->setGeometry(QRect(cr.left(), cr.top() + m_topMargin, lineNumberAreaWidth(),
                                        qMax(0, cr.height() - m_topMargin)));
}

void EditorWidget::setTopMargin(int pixels)
{
    pixels = qMax(0, pixels);
    if (pixels == m_topMargin)
        return;
    QScrollBar *bar = verticalScrollBar();
    const int value = bar->value();
    const bool cursorShown = viewport()->rect().contains(cursorRect());
    const int delta = pixels - m_topMargin;
    m_topMargin = pixels;
    updateLineNumberAreaWidth();
    updateLineNumberAreaGeometry();
    // The viewport moved by delta. Scrolled text keeps its place on screen:
    // scroll by as many lines (the scroll bar of a plain text edit counts
    // lines, so a rest of less than half a line remains). At the top of the
    // file the text moves down instead, so the first line is not hidden.
    if (value > 0) {
        const QTextBlock first = firstVisibleBlock();
        const qreal lineHeight = blockBoundingRect(first).height() / qMax(1, first.lineCount());
        const int lines = qRound(delta / qMax(qreal(1), lineHeight));
        bar->setValue(qMax(0, value + lines));
    }
    // A cursor that was on screen stays on screen.
    if (cursorShown && !viewport()->rect().contains(cursorRect()))
        ensureCursorVisible();
}

void EditorWidget::updateLineNumberArea(const QRect &rect, int dy)
{
    if (dy != 0) {
        m_lineNumberArea->scroll(0, dy);
        if (m_completion && m_completion->isVisible())
            placeCompletion(); // stays at its word
    } else
        m_lineNumberArea->update(0, rect.y(), m_lineNumberArea->width(), rect.height());

    if (rect.contains(viewport()->rect()))
        updateLineNumberAreaWidth();
}

void EditorWidget::resizeEvent(QResizeEvent *event)
{
    QPlainTextEdit::resizeEvent(event);
    updateLineNumberAreaGeometry();
    updateVisibleMarks();
}

// --- Language features --------------------------------------------------------

void EditorWidget::setDiagnostics(const QList<LspDiagnostic> &diagnostics)
{
    if (m_diagnostics.isEmpty() && diagnostics.isEmpty())
        return;
    m_diagnostics.set(document(), diagnostics);
    updateDiagnosticSelections();
    applyExtraSelections();
    m_lineNumberArea->update();
}

void EditorWidget::updateDiagnosticSelections()
{
    m_diagnosticSelections.clear();
    if (m_diagnostics.isEmpty())
        return;
    const int first = firstVisibleBlock().position();
    const QTextBlock lastBlock = lastVisibleBlock();
    const int last = lastBlock.position() + lastBlock.length() - 1;
    for (const DiagnosticMarks::Mark &mark : m_diagnostics.all()) {
        if (mark.start > last)
            break;
        const int start = qMax(mark.start, first);
        const int end = qMin(mark.end, last);
        if (start >= end)
            continue;
        QTextEdit::ExtraSelection selection;
        selection.cursor = QTextCursor(document());
        selection.cursor.setPosition(start);
        selection.cursor.setPosition(end, QTextCursor::KeepAnchor);
        selection.format.setUnderlineStyle(QTextCharFormat::WaveUnderline);
        selection.format.setUnderlineColor(diagnosticColor(mark.severity));
        m_diagnosticSelections.append(selection);
        if (m_diagnosticSelections.size() == kMaxUnderlines)
            break;
    }
}

QString EditorWidget::gotoNextDiagnostic()
{
    const DiagnosticMarks::Mark *mark = m_diagnostics.next(textCursor().position());
    if (!mark)
        return {};
    QTextCursor cursor(document());
    cursor.setPosition(qMin(mark->start, document()->characterCount() - 1));
    setTextCursor(cursor);
    centerCursor();
    setFocus();
    return mark->text;
}

void EditorWidget::setCodeNavigation(bool available)
{
    if (m_codeNavigation == available)
        return;
    m_codeNavigation = available;
    viewport()->setMouseTracking(available);
    if (!available) {
        viewport()->setCursor(Qt::IBeamCursor);
        cancelCompletion();
    }
}

// The character that is drawn at a point of the viewport, or -1.
int EditorWidget::offsetUnder(QPoint point) const
{
    QTextCursor cursor = cursorForPosition(point); // the closest gap between two
    const QRect gap = cursorRect(cursor);
    if (point.y() < gap.top() || point.y() > gap.bottom())
        return -1;
    if (point.x() < gap.left())
        return cursor.atBlockStart() ? -1 : cursor.position() - 1;
    return cursor.atBlockEnd() ? -1 : cursor.position();
}

bool EditorWidget::viewportEvent(QEvent *event)
{
    switch (event->type()) {
    case QEvent::ToolTip: {
        if (!m_codeNavigation && m_diagnostics.isEmpty())
            break;
        m_hoverPoint = static_cast<QHelpEvent *>(event)->pos();
        m_hoverOffset = offsetUnder(m_hoverPoint);
        showCodeTooltip({}); // the problems need no server
        if (m_codeNavigation && m_hoverOffset >= 0 &&
            !document()->characterAt(m_hoverOffset).isSpace())
            emit hoverRequested(m_hoverOffset);
        return true;
    }
    case QEvent::Leave:
    case QEvent::MouseButtonPress:
    case QEvent::Wheel:
        m_hoverOffset = -1;
        break;
    case QEvent::Paint: {
        const bool handled = QPlainTextEdit::viewportEvent(event);
        // A zero-width search match in a line with text ("^", "$") selects
        // no character: draw it as a bar in the match color.
        QPainter painter(viewport());
        for (const QTextEdit::ExtraSelection &selection : std::as_const(m_searchSelections)) {
            if (selection.cursor.hasSelection() ||
                selection.format.hasProperty(QTextFormat::FullWidthSelection))
                continue;
            QColor color = selection.format.background().color();
            color.setAlphaF(1.0f);
            QRect bar = cursorRect(selection.cursor);
            bar.setWidth(2);
            painter.fillRect(bar, color);
        }
        return handled;
    }
    default:
        break;
    }
    return QPlainTextEdit::viewportEvent(event);
}

void EditorWidget::contextMenuEvent(QContextMenuEvent *event)
{
    QMenu *menu = createStandardContextMenu(event->pos());
    if (!menu)
        return;
    menu->setAttribute(Qt::WA_DeleteOnClose);
    emit contextMenuRequested(menu);
    menu->popup(event->globalPos());
}

void EditorWidget::showHover(int offset, const LspHover &hover)
{
    if (offset == m_hoverOffset && !hover.text.isEmpty())
        showCodeTooltip(hover);
}

void EditorWidget::showCodeTooltip(const LspHover &hover)
{
    const QString html = m_hoverOffset < 0 ? QString()
                                           : CodeTooltip::html(m_diagnostics.textsAt(m_hoverOffset),
                                                               hover, font().family());
    if (html.isEmpty()) {
        QToolTip::hideText();
        return;
    }
    // It stays while the mouse is on the same word.
    const TextPositions::Range word = TextPositions::wordAt(document(), m_hoverOffset);
    QTextCursor cursor(document());
    cursor.setPosition(word.start);
    QRect area = cursorRect(cursor);
    cursor.setPosition(word.end);
    area |= cursorRect(cursor);
    QToolTip::showText(viewport()->mapToGlobal(m_hoverPoint), html, viewport(), area);
}

// With Ctrl held, a hand shows that a click leads to the definition.
void EditorWidget::updateLinkCursor(QPoint point, Qt::KeyboardModifiers modifiers)
{
    if (!m_codeNavigation)
        return;
    const bool link = modifiers == Qt::ControlModifier && viewport()->rect().contains(point) &&
                      offsetUnder(point) >= 0;
    viewport()->setCursor(link ? Qt::PointingHandCursor : Qt::IBeamCursor);
}

void EditorWidget::mouseMoveEvent(QMouseEvent *event)
{
    QPlainTextEdit::mouseMoveEvent(event);
    const QPoint point = event->position().toPoint();
    if (event->buttons() == Qt::NoButton)
        updateLinkCursor(point, event->modifiers());
    if (m_hoverOffset >= 0) {
        const TextPositions::Range word = TextPositions::wordAt(document(), m_hoverOffset);
        const int offset = offsetUnder(point);
        if (offset < word.start || offset >= word.end)
            m_hoverOffset = -1; // an answer on its way is too late
    }
}

void EditorWidget::mouseReleaseEvent(QMouseEvent *event)
{
    QPlainTextEdit::mouseReleaseEvent(event);
    if (!m_codeNavigation || event->button() != Qt::LeftButton ||
        event->modifiers() != Qt::ControlModifier || textCursor().hasSelection())
        return;
    if (const int offset = offsetUnder(event->position().toPoint()); offset >= 0)
        emit definitionRequested(offset);
}

void EditorWidget::keyReleaseEvent(QKeyEvent *event)
{
    QPlainTextEdit::keyReleaseEvent(event);
    if (event->key() == Qt::Key_Control)
        updateLinkCursor(viewport()->mapFromGlobal(QCursor::pos()), Qt::NoModifier);
}

void EditorWidget::keyPressEvent(QKeyEvent *event)
{
    if (handleCompletionKey(event))
        return;
    if (event->key() == Qt::Key_Control)
        updateLinkCursor(viewport()->mapFromGlobal(QCursor::pos()), Qt::ControlModifier);
    // Escape from the editor closes the find bar (the window decides whether
    // one is open); fall through otherwise.
    if (event->key() == Qt::Key_Escape) {
        emit escapePressed();
        return;
    }
    if (!handleIndent(event) && !handleAutoPair(event) && !handleAutoIndent(event))
        QPlainTextEdit::keyPressEvent(event);
    requestCompletionAfter(event->text());
}

void EditorWidget::focusOutEvent(QFocusEvent *event)
{
    QPlainTextEdit::focusOutEvent(event);
    if (event->reason() != Qt::PopupFocusReason)
        cancelCompletion();
}

// --- Completion --------------------------------------------------------------

void EditorWidget::setCompletionTriggers(const QStringList &triggers)
{
    m_completionTriggers = triggers;
    m_completionTriggers.removeAll(QString());
}

void EditorWidget::requestCompletion()
{
    if (!m_codeNavigation || isReadOnly())
        return;
    const QTextCursor cursor = textCursor();
    if (cursor.hasSelection())
        return;
    const QString line = cursor.block().text();
    int column = cursor.positionInBlock();
    while (column > 0 && TextPositions::isWordCharacter(line.at(column - 1)))
        --column;
    m_completionStart = cursor.block().position() + column;
    m_completionAsked = cursor.position();
    if (m_completion)
        m_completion->hide(); // until the answer is there
    emit completionRequested(m_completionAsked);
}

// After a key that typed text: a trigger character asks for completions.
void EditorWidget::requestCompletionAfter(const QString &typed)
{
    if (typed.isEmpty() || m_completionTriggers.isEmpty() || !m_codeNavigation)
        return;
    const QTextCursor cursor = textCursor();
    QString before; // the line up to the caret, only read for a possible trigger
    for (const QString &trigger : std::as_const(m_completionTriggers)) {
        if (trigger.back() != typed.back())
            continue;
        if (before.isNull())
            before = cursor.block().text().left(cursor.positionInBlock());
        if (before.endsWith(trigger)) {
            requestCompletion();
            return;
        }
    }
}

void EditorWidget::showCompletion(int offset, const LspCompletion &completion)
{
    if (m_completionStart < 0 || offset != m_completionAsked)
        return;
    m_completionAsked = -1;
    if (completion.items.isEmpty()) {
        cancelCompletion();
        return;
    }
    if (!m_completion) {
        m_completion = new CompletionPopup(viewport());
        connect(m_completion, &CompletionPopup::chosen, this, &EditorWidget::acceptCompletion);
    }
    const QTextCursor cursor = textCursor();
    m_completionLine = cursor.block().length();
    m_completionCaret = cursor.position();
    m_completion->setItems(completion.items);
    updateCompletion();
}

void EditorWidget::retryCompletion(int offset)
{
    if (m_completionStart >= 0 && offset == m_completionAsked)
        requestCompletion();
}

// Ends completion once the caret leaves the word, and filters the list.
void EditorWidget::updateCompletion()
{
    if (m_completionStart < 0)
        return;
    const QTextCursor cursor = textCursor();
    const QTextBlock block = cursor.block();
    const int caret = cursor.position();
    if (cursor.hasSelection() || caret < m_completionStart ||
        m_completionStart < block.position()) {
        cancelCompletion();
        return;
    }
    const QString typed =
        block.text().mid(m_completionStart - block.position(), caret - m_completionStart);
    if (!std::ranges::all_of(typed, TextPositions::isWordCharacter)) {
        cancelCompletion();
        return;
    }
    if (!m_completion || m_completionAsked >= 0)
        return; // no answer yet
    if (m_completion->filter(typed) == 0) {
        m_completion->hide(); // typing back can show it again
        return;
    }
    placeCompletion();
    m_completion->show();
}

void EditorWidget::placeCompletion()
{
    QTextCursor start(document());
    start.setPosition(m_completionStart);
    m_completion->place(cursorRect(start));
}

bool EditorWidget::handleCompletionKey(QKeyEvent *event)
{
    if (m_completionStart < 0)
        return false;
    const bool shown = m_completion && m_completion->isVisible();
    if (event->key() == Qt::Key_Escape) {
        cancelCompletion();
        return shown; // else Escape does what it does without completion
    }
    if (!shown || (event->modifiers() & ~Qt::KeypadModifier) != Qt::NoModifier)
        return false;
    switch (event->key()) {
    case Qt::Key_Up:
        m_completion->moveCurrent(-1);
        return true;
    case Qt::Key_Down:
        m_completion->moveCurrent(1);
        return true;
    case Qt::Key_PageUp:
        m_completion->moveCurrent(1 - CompletionPopup::kVisibleRows);
        return true;
    case Qt::Key_PageDown:
        m_completion->moveCurrent(CompletionPopup::kVisibleRows - 1);
        return true;
    case Qt::Key_Return:
    case Qt::Key_Enter:
    case Qt::Key_Tab:
        acceptCompletion();
        return true;
    default:
        return false;
    }
}

// Replaces the range the server named, or else the typed word, in one undo step.
void EditorWidget::acceptCompletion()
{
    const LspCompletionItem *item = m_completion ? m_completion->currentCompletion() : nullptr;
    if (m_completionStart < 0 || !item)
        return;
    const QString text = item->insertText;
    const std::optional<LspRange> range = item->range;
    const QTextCursor caret = textCursor();
    const QTextBlock block = caret.block();
    int start = m_completionStart;
    int end = caret.position();
    if (range && range->start.line == block.blockNumber() && range->end.line == range->start.line) {
        // The server counted on the line as it was; typing since moved its end.
        const int shift = block.length() - m_completionLine;
        const int from = block.position() + range->start.character;
        int to = block.position() + range->end.character;
        if (to >= m_completionCaret)
            to += shift;
        if (from <= caret.position() && from <= to && to < block.position() + block.length()) {
            start = from;
            end = to;
        }
    }
    cancelCompletion();
    QTextCursor cursor(document());
    cursor.setPosition(start);
    cursor.setPosition(end, QTextCursor::KeepAnchor);
    cursor.beginEditBlock();
    cursor.insertText(text);
    cursor.endEditBlock();
    setTextCursor(cursor);
}

void EditorWidget::cancelCompletion()
{
    m_completionStart = -1;
    m_completionAsked = -1;
    if (m_completion)
        m_completion->hide();
}

void EditorWidget::wheelEvent(QWheelEvent *event)
{
    if (event->modifiers() & Qt::ControlModifier) {
        const int steps = event->angleDelta().y() / 120;
        if (steps != 0)
            emit zoomRequested(steps); // the window broadcasts to all editors
        event->accept();
        return;
    }
    QPlainTextEdit::wheelEvent(event);
}

void EditorWidget::setBaseFont(const QFont &font)
{
    m_baseFont = font;
    setZoom(m_zoom); // re-derive the displayed size from the new base
}

void EditorWidget::setZoom(int steps)
{
    m_zoom = steps;
    QFont scaled = m_baseFont;
    scaled.setPointSize(qMax(1, m_baseFont.pointSize() + steps));
    setFont(scaled); // FontChange refreshes tab stops and search highlights
}

bool EditorWidget::handleIndent(QKeyEvent *event)
{
    if (isReadOnly())
        return false;
    const bool tab = event->key() == Qt::Key_Tab;
    const bool backtab = event->key() == Qt::Key_Backtab ||
                         (event->key() == Qt::Key_Tab && (event->modifiers() & Qt::ShiftModifier));
    if (!tab && !backtab)
        return false;

    QTextCursor cursor = textCursor();
    const bool multiLine =
        cursor.hasSelection() && cursor.selectedText().contains(QChar(QChar::ParagraphSeparator));
    // Tab without a multi-line selection replaces the selection by one indent.
    if (tab && !backtab && !multiLine) {
        if (tabChangesFocus() ||
            (event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)))
            return false;
        cursor.beginEditBlock();
        cursor.removeSelectedText();
        cursor.insertText(indentText(columnAfter(cursor.block().text().left(cursor.positionInBlock()))));
        cursor.endEditBlock();
        setTextCursor(cursor);
        return true;
    }

    indentSelection(backtab);
    return true;
}

QString EditorWidget::indentText(int column) const
{
    if (!m_indentSpaces)
        return QStringLiteral("\t");
    return QString(m_indentWidth - column % m_indentWidth, QLatin1Char(' '));
}

// The column after text at the start of a line, with tabs as wide as on screen.
int EditorWidget::columnAfter(const QString &text) const
{
    int column = 0;
    for (const QChar c : text)
        column = c == QLatin1Char('\t') ? (column / m_tabWidth + 1) * m_tabWidth : column + 1;
    return column;
}

void EditorWidget::setIndentWithSpaces(bool spaces)
{
    m_spacesSetting = spaces;
    updateIndentStyle();
}

void EditorWidget::setIndentSpaces(int width)
{
    m_indentOverride = IndentChoice::Spaces;
    m_overrideWidth = qMax(1, width);
    updateIndentStyle();
}

void EditorWidget::setIndentTabs()
{
    m_indentOverride = IndentChoice::Tabs;
    updateIndentStyle();
}

void EditorWidget::clearIndentOverride()
{
    m_indentOverride = IndentChoice::None;
    updateIndentStyle();
}

void EditorWidget::detectIndentStyle()
{
    // Lines indented by one space are left out: " * " in a block comment
    // aligns, it does not indent.
    constexpr int kSample = 20;      // indented lines
    constexpr int kMaxLines = 2000; // to look at for them
    // The width of one level of spaces: each step in from one non-empty line
    // to the next votes for its size. Steps of one (comment stars) or over 8
    // (continuations aligned under a bracket) get no vote.
    constexpr int kMinWidth = 2;
    constexpr int kMaxWidth = 8;
    int votes[kMaxWidth + 1] = {};
    int previous = -1; // indent of the last line that counts; -1: none
    bool inComment = false;
    int tabs = 0;
    int spaces = 0;
    int lines = 0;
    for (QTextBlock block = document()->begin();
         block.isValid() && tabs + spaces < kSample && lines < kMaxLines;
         block = block.next(), ++lines) {
        const QString text = block.text();
        if (text.trimmed().isEmpty())
            continue;
        if (text.startsWith(QLatin1Char('\t')))
            ++tabs;
        else if (text.startsWith(QLatin1String("  ")))
            ++spaces;

        // The lines of a block comment after its "/*" line do not count.
        if (inComment) {
            inComment = !text.contains(QLatin1String("*/"));
            continue;
        }
        // Lines of only whitespace were skipped above; the bounds stay checked.
        int indent = 0;
        while (indent < text.size() && text.at(indent) == QLatin1Char(' '))
            ++indent;
        const QStringView rest = QStringView(text).mid(indent);
        if (rest.isEmpty())
            continue;
        if (rest.front() == QLatin1Char('\t')) {
            previous = -1; // indented with tabs
            continue;
        }
        if (rest.startsWith(QLatin1String("/*")) && !rest.mid(2).contains(QLatin1String("*/")))
            inComment = true;
        const int step = indent - previous;
        if (previous >= 0 && step >= kMinWidth && step <= kMaxWidth)
            ++votes[step];
        previous = indent;
    }
    // Clear: at least twice as many lines of one kind as of the other.
    if (tabs > 2 * spaces)
        m_detectedIndent = IndentChoice::Tabs;
    else if (spaces > 2 * tabs)
        m_detectedIndent = IndentChoice::Spaces;
    else
        m_detectedIndent = IndentChoice::None;

    // Clear: one step more frequent than any other.
    m_detectedWidth = 0;
    int best = 0;
    for (int width = kMinWidth; width <= kMaxWidth; ++width) {
        if (votes[width] > best) {
            best = votes[width];
            m_detectedWidth = width;
        } else if (votes[width] == best && best > 0) {
            m_detectedWidth = 0; // a tie so far
        }
    }
}

void EditorWidget::updateIndentStyle()
{
    IndentChoice choice = m_indentOverride;
    if (choice == IndentChoice::None && isMakefile(m_filePath))
        choice = IndentChoice::Tabs;
    if (choice == IndentChoice::None)
        choice = m_detectedIndent;
    const bool spaces = choice == IndentChoice::None ? m_spacesSetting
                                                     : choice == IndentChoice::Spaces;
    int width = m_tabWidth;
    if (m_indentOverride == IndentChoice::Spaces)
        width = m_overrideWidth;
    else if (choice == IndentChoice::Spaces && m_detectedWidth > 0)
        width = m_detectedWidth; // the file indents with spaces of this width
    if (spaces == m_indentSpaces && width == m_indentWidth)
        return;
    m_indentSpaces = spaces;
    m_indentWidth = width;
    emit indentStyleChanged();
}

void EditorWidget::indentSelection(bool outdent)
{
    QTextCursor cursor = textCursor();
    const QString pad = indentText();

    cursor.beginEditBlock();
    const int startBlock = document()->findBlock(cursor.selectionStart()).blockNumber();
    const QTextBlock last = document()->findBlock(cursor.selectionEnd());
    // A selection that ends at the start of a line does not take that line.
    const int endBlock = last.blockNumber() > startBlock && cursor.selectionEnd() == last.position()
                             ? last.blockNumber() - 1
                             : last.blockNumber();

    QTextCursor edit(document());
    for (int blockNo = startBlock; blockNo <= endBlock; ++blockNo) {
        const QTextBlock block = document()->findBlockByNumber(blockNo);
        edit.setPosition(block.position());
        if (outdent) {
            const QString text = block.text();
            int remove = 0;
            while (remove < indentWidth() && remove < text.size() &&
                   (text.at(remove) == QLatin1Char(' ') ||
                    (remove == 0 && text.at(remove) == QLatin1Char('\t')))) {
                if (text.at(remove) == QLatin1Char('\t')) {
                    ++remove;
                    break; // a leading tab counts as one indent level
                }
                ++remove;
            }
            for (int i = 0; i < remove; ++i)
                edit.deleteChar();
        } else if (!block.text().isEmpty() || startBlock == endBlock) {
            edit.insertText(pad);
        }
    }
    cursor.endEditBlock();
}

void EditorWidget::toggleLineComment()
{
    if (isReadOnly() || !m_language || m_language->lineComment.isEmpty())
        return;
    const QString marker = m_language->lineComment;

    QTextCursor selection = textCursor(); // the document moves it along with the edits
    const QTextBlock first = document()->findBlock(selection.selectionStart());
    QTextBlock last = document()->findBlock(selection.selectionEnd());
    // A selection that ends at the start of a line does not take that line.
    if (last != first && selection.selectionEnd() == last.position())
        last = last.previous();

    QList<QTextBlock> lines; // the non-empty ones
    bool allCommented = true;
    int column = std::numeric_limits<int>::max(); // the smallest indent
    for (QTextBlock block = first; block.isValid(); block = block.next()) {
        const QString text = block.text();
        const int indent = leadingWhitespace(text);
        if (indent < text.size()) {
            lines.append(block);
            allCommented = allCommented && text.mid(indent).startsWith(marker);
            column = qMin(column, columnAfter(text.left(indent)));
        }
        if (block == last)
            break;
    }
    if (lines.isEmpty())
        return;

    // Ends of the selection at the start of a line stay there.
    const bool anchorAtStart =
        selection.anchor() == document()->findBlock(selection.anchor()).position();
    const bool positionAtStart = selection.positionInBlock() == 0;

    QTextCursor edit(document());
    edit.beginEditBlock();
    for (const QTextBlock &block : std::as_const(lines)) {
        const QString text = block.text();
        const int indent = leadingWhitespace(text);
        if (allCommented) {
            int length = marker.size();
            if (text.mid(indent + length, 1) == QLatin1String(" "))
                ++length;
            edit.setPosition(block.position() + indent);
            edit.setPosition(block.position() + indent + length, QTextCursor::KeepAnchor);
            edit.removeSelectedText();
        } else {
            // The longest part of the indent that does not reach past the
            // column, so a tab wider than the smallest indent stays behind.
            int at = 0;
            while (at < indent && columnAfter(text.left(at + 1)) <= column)
                ++at;
            edit.setPosition(block.position() + at);
            edit.insertText(marker + QLatin1Char(' '));
        }
    }
    edit.endEditBlock();

    const auto lineStart = [this](int position) {
        return document()->findBlock(position).position();
    };
    const int anchor = anchorAtStart ? lineStart(selection.anchor()) : selection.anchor();
    const int position = positionAtStart ? lineStart(selection.position()) : selection.position();
    selection.setPosition(anchor);
    selection.setPosition(position, QTextCursor::KeepAnchor);
    setTextCursor(selection);
}

namespace {

// The empty line after a final line break, or of an empty document: no line
// of its own for the line commands.
bool isEndAfterLineBreak(const QTextBlock &block)
{
    return !block.next().isValid() && block.text().isEmpty();
}

// Where the text of block ends, before its line break.
int textEnd(const QTextBlock &block)
{
    return block.position() + block.length() - 1;
}

// The text of the lines first to last, joined with "\n", without a line break
// at the end.
QString linesText(const QTextBlock &first, const QTextBlock &last)
{
    QStringList lines;
    for (QTextBlock block = first; block.isValid(); block = block.next()) {
        lines.append(block.text());
        if (block == last)
            break;
    }
    return lines.join(QLatin1Char('\n'));
}

} // namespace

bool EditorWidget::selectedLines(QTextBlock *first, QTextBlock *last) const
{
    if (isReadOnly())
        return false;
    const QTextCursor selection = textCursor();
    *first = document()->findBlock(selection.selectionStart());
    *last = document()->findBlock(selection.selectionEnd());
    // A selection that ends at the start of a line does not take that line.
    if (*last != *first && selection.selectionEnd() == last->position())
        *last = last->previous();
    return !(*first == *last && isEndAfterLineBreak(*last));
}

void EditorWidget::replaceLines(int from, int to, const QString &text, int shift)
{
    QTextCursor selection = textCursor();
    const int anchor = selection.anchor() + shift;
    const int position = selection.position() + shift;

    QTextCursor edit(document());
    edit.beginEditBlock();
    edit.setPosition(from);
    edit.setPosition(to, QTextCursor::KeepAnchor);
    edit.insertText(text);
    edit.endEditBlock();

    selection.setPosition(anchor);
    selection.setPosition(position, QTextCursor::KeepAnchor);
    setTextCursor(selection);
}

void EditorWidget::moveLinesUp()
{
    QTextBlock first, last;
    if (!selectedLines(&first, &last))
        return;
    const QTextBlock above = first.previous();
    if (!above.isValid())
        return;
    replaceLines(above.position(), textEnd(last),
                 linesText(first, last) + QLatin1Char('\n') + above.text(), -above.length());
}

void EditorWidget::moveLinesDown()
{
    QTextBlock first, last;
    if (!selectedLines(&first, &last))
        return;
    const QTextBlock below = last.next();
    // The empty end after a final line break stays the end.
    if (!below.isValid() || isEndAfterLineBreak(below))
        return;
    replaceLines(first.position(), textEnd(below),
                 below.text() + QLatin1Char('\n') + linesText(first, last), below.length());
}

void EditorWidget::duplicateLines()
{
    QTextBlock first, last;
    if (!selectedLines(&first, &last))
        return;
    const QString lines = linesText(first, last);
    replaceLines(textEnd(last), textEnd(last), QLatin1Char('\n') + lines,
                 int(lines.size()) + 1);
}

void EditorWidget::deleteLines()
{
    QTextBlock first, last;
    if (!selectedLines(&first, &last))
        return;
    const int column = textCursor().positionInBlock();
    const bool hasBelow = last.next().isValid();

    // Takes one line break with the lines: the one after them, or, for the
    // last line of the file, the one before them.
    int from = first.position();
    int to = textEnd(last);
    if (hasBelow)
        to = last.next().position();
    else if (first.previous().isValid())
        from = textEnd(first.previous());

    QTextCursor edit(document());
    edit.beginEditBlock();
    edit.setPosition(from);
    edit.setPosition(to, QTextCursor::KeepAnchor);
    edit.removeSelectedText();
    edit.endEditBlock();

    // The cursor goes to the line below the deleted ones, or above if the
    // deleted ones were the last.
    QTextBlock target = document()->findBlock(from);
    if (hasBelow && isEndAfterLineBreak(target) && target.previous().isValid())
        target = target.previous();
    QTextCursor cursor(target);
    cursor.setPosition(target.position() + qMin(column, target.length() - 1));
    setTextCursor(cursor);
}

bool EditorWidget::canInsertFromMimeData(const QMimeData *source) const
{
    return source->hasUrls() || QPlainTextEdit::canInsertFromMimeData(source);
}

void EditorWidget::insertFromMimeData(const QMimeData *source)
{
    if (source->hasUrls()) {
        emit urlsDropped(source->urls());
        return;
    }
    QPlainTextEdit::insertFromMimeData(source);
}

void EditorWidget::setTabWidth(int columns)
{
    m_tabWidth = qMax(1, columns);
    applyTabStopDistance();
    updateIndentStyle();
}

void EditorWidget::applyTabStopDistance()
{
    setTabStopDistance(m_tabWidth * QFontMetricsF(font()).horizontalAdvance(QLatin1Char(' ')));
}

void EditorWidget::changeEvent(QEvent *event)
{
    QPlainTextEdit::changeEvent(event);
    // Zoom and settings changes alter the font; keep tab stops in step and
    // re-cover the (possibly larger) visible region with match highlights.
    if (event->type() == QEvent::FontChange) {
        applyTabStopDistance();
        updateVisibleMarks();
        // Set, not inherited: under the app stylesheet the gutter keeps the app font.
        m_lineNumberArea->setFont(font());
        m_gutterAscent = QFontMetricsF(font()).ascent();
        updateLineNumberAreaWidth();
    }
}

namespace {

QChar closingFor(QChar open)
{
    switch (open.unicode()) {
    case '(':
        return QLatin1Char(')');
    case '[':
        return QLatin1Char(']');
    case '{':
        return QLatin1Char('}');
    case '"':
        return QLatin1Char('"');
    case '\'':
        return QLatin1Char('\'');
    default:
        return {};
    }
}

bool isCloser(QChar c)
{
    return c == QLatin1Char(')') || c == QLatin1Char(']') || c == QLatin1Char('}') ||
           c == QLatin1Char('"') || c == QLatin1Char('\'');
}

} // namespace

bool EditorWidget::handleAutoPair(QKeyEvent *event)
{
    if (isReadOnly())
        return false;

    QTextCursor cursor = textCursor();

    if (event->key() == Qt::Key_Backspace && !cursor.hasSelection()) {
        const QString line = cursor.block().text();
        const int pos = cursor.positionInBlock();
        if (pos > 0 && pos < line.size() && closingFor(line.at(pos - 1)) == line.at(pos)) {
            cursor.beginEditBlock();
            cursor.deleteChar();
            cursor.deletePreviousChar();
            cursor.endEditBlock();
            return true;
        }
        return false;
    }

    const QString typed = event->text();
    if (typed.size() != 1)
        return false;
    const QChar ch = typed.at(0);
    const QChar closing = closingFor(ch);

    // Wrap a selection instead of replacing it.
    if (!closing.isNull() && cursor.hasSelection()) {
        const QString selected = cursor.selectedText();
        cursor.insertText(ch + selected + closing);
        setTextCursor(cursor);
        return true;
    }

    const QString line = cursor.block().text();
    const int pos = cursor.positionInBlock();
    const QChar next = pos < line.size() ? line.at(pos) : QChar();

    // Typing a closer right before the identical auto-inserted one: step over.
    if (isCloser(ch) && next == ch) {
        cursor.movePosition(QTextCursor::Right);
        setTextCursor(cursor);
        return true;
    }

    if (!closing.isNull()) {
        const bool quote = (ch == QLatin1Char('"') || ch == QLatin1Char('\''));
        const QChar previous = pos > 0 ? line.at(pos - 1) : QChar();
        // No quote pairing inside words (apostrophes, suffixes).
        if (quote && (previous.isLetterOrNumber() || previous == ch))
            return false;
        if (next.isNull() || next.isSpace() || QStringLiteral(")]};,").contains(next)) {
            cursor.beginEditBlock();
            cursor.insertText(QString(ch) + closing);
            cursor.movePosition(QTextCursor::Left);
            cursor.endEditBlock();
            setTextCursor(cursor);
            return true;
        }
    }
    return false;
}

bool EditorWidget::handleAutoIndent(QKeyEvent *event)
{
    if (isReadOnly() || (event->key() != Qt::Key_Return && event->key() != Qt::Key_Enter))
        return false;

    QTextCursor cursor = textCursor();
    cursor.beginEditBlock();
    // Drop the selection first; line, position and indent must come from the
    // post-deletion content or a multi-line selection mis-indents.
    if (cursor.hasSelection())
        cursor.removeSelectedText();
    const QString line = cursor.block().text();
    const int pos = cursor.positionInBlock();

    // Only the indent before the cursor: the rest moves down with the text,
    // so Enter inside or before the indent keeps the line's own indent.
    QString indent;
    for (const QChar c : line.left(pos)) {
        if (c != QLatin1Char(' ') && c != QLatin1Char('\t'))
            break;
        indent += c;
    }

    const QString beforeCursor = line.left(pos).trimmed();
    const QChar last = beforeCursor.isEmpty() ? QChar() : beforeCursor.back();
    const bool blockOpener =
        last == QLatin1Char('{') || last == QLatin1Char('(') || last == QLatin1Char('[') ||
        (last == QLatin1Char(':') && m_language && m_language->id == QLatin1String("python"));

    cursor.insertText(QStringLiteral("\n") + indent);
    if (blockOpener) {
        cursor.insertText(indentText(columnAfter(indent)));
        // "{|}" + Enter: move the closer to its own line below the cursor.
        const QChar next = pos < line.size() ? line.at(pos) : QChar();
        if (!last.isNull() && closingFor(last) == next && last != QLatin1Char(':')) {
            const int restorePos = cursor.position();
            cursor.insertText(QStringLiteral("\n") + indent);
            cursor.setPosition(restorePos);
        }
    }
    cursor.endEditBlock();
    setTextCursor(cursor);
    return true;
}

void EditorWidget::updateBracketMatch()
{
    m_bracketSelections.clear();

    const auto isOpenBracket = [](QChar c) {
        return c == QLatin1Char('(') || c == QLatin1Char('[') || c == QLatin1Char('{');
    };
    const auto isCloseBracket = [](QChar c) {
        return c == QLatin1Char(')') || c == QLatin1Char(']') || c == QLatin1Char('}');
    };
    const auto partnerOf = [](QChar c) -> QChar {
        switch (c.unicode()) {
        case '(':
            return QLatin1Char(')');
        case ')':
            return QLatin1Char('(');
        case '[':
            return QLatin1Char(']');
        case ']':
            return QLatin1Char('[');
        case '{':
            return QLatin1Char('}');
        case '}':
            return QLatin1Char('{');
        default:
            return {};
        }
    };

    const int cursorPos = textCursor().position();
    int bracketPos = -1;
    QChar bracket = document()->characterAt(cursorPos - 1);
    if (isOpenBracket(bracket) || isCloseBracket(bracket)) {
        bracketPos = cursorPos - 1;
    } else {
        bracket = document()->characterAt(cursorPos);
        if (isOpenBracket(bracket) || isCloseBracket(bracket))
            bracketPos = cursorPos;
    }
    if (bracketPos < 0)
        return;

    const bool forward = isOpenBracket(bracket);
    const QChar partner = partnerOf(bracket);
    int depth = 0;
    int matchPos = -1;
    int steps = 0;
    constexpr int kMaxSteps = 200000; // keeps cursor movement cheap in huge docs
    // Walk block by block over the text strings rather than characterAt(),
    // which is a fragment-tree lookup per char (~50x slower at the cap).
    const int startBlockPos = document()->findBlock(bracketPos).position();
    for (QTextBlock block = document()->findBlock(bracketPos);
         block.isValid() && matchPos < 0 && steps < kMaxSteps;
         block = forward ? block.next() : block.previous()) {
        const QString text = block.text();
        const int base = block.position();
        int i = (base == startBlockPos) ? bracketPos - base : (forward ? 0 : text.size() - 1);
        for (; i >= 0 && i < text.size() && steps < kMaxSteps; i += forward ? 1 : -1, ++steps) {
            const QChar c = text.at(i);
            if (c == bracket) {
                ++depth;
            } else if (c == partner && --depth == 0) {
                matchPos = base + i;
                break;
            }
        }
    }
    if (matchPos < 0)
        return;

    QTextCharFormat format;
    // App palette: the widget's Highlight is search-tinted (see setSearchTerm).
    QColor color = QGuiApplication::palette().color(QPalette::Highlight);
    color.setAlpha(160);
    format.setBackground(color);
    format.setFontWeight(QFont::Bold);
    for (const int position : {bracketPos, matchPos}) {
        QTextEdit::ExtraSelection selection;
        selection.cursor = textCursor();
        selection.cursor.setPosition(position);
        selection.cursor.setPosition(position + 1, QTextCursor::KeepAnchor);
        selection.format = format;
        m_bracketSelections.append(selection);
    }
}

void EditorWidget::applyExtraSelections()
{
    QTextEdit::ExtraSelection line;
    line.format.setBackground(palette().color(QPalette::AlternateBase));
    line.format.setProperty(QTextFormat::FullWidthSelection, true);
    line.cursor = textCursor();
    line.cursor.clearSelection();

    QList<QTextEdit::ExtraSelection> selections{line};
    selections += m_diagnosticSelections;
    selections += m_searchSelections;
    selections += m_bracketSelections; // last: painted on top
    setExtraSelections(selections);
}

void EditorWidget::lineNumberAreaPaintEvent(QPaintEvent *event)
{
    QPainter painter(m_lineNumberArea);
    // Base, not Window: the gutter sits on the editor island's surface (the
    // Window role is the lighter canvas plane behind the islands).
    painter.fillRect(event->rect(), palette().color(QPalette::Base));
    painter.setPen(palette().color(QPalette::PlaceholderText));

    // Not rounded per block: the error would add up down the page.
    QTextBlock block = firstVisibleBlock();
    int blockNumber = block.blockNumber();
    qreal top = blockBoundingGeometry(block).translated(contentOffset()).top();
    qreal bottom = top + blockBoundingRect(block).height();
    const qreal right = m_lineNumberArea->width() - 6;

    const int currentBlock = textCursor().blockNumber();
    const QList<DiagnosticMarks::Mark> &marks = m_diagnostics.all();
    auto mark =
        std::ranges::lower_bound(marks, block.position(), {}, &DiagnosticMarks::Mark::start);
    while (block.isValid() && top <= event->rect().bottom()) {
        // A bar left of the number of a line where diagnostics start, in the
        // color of the worst one.
        const int blockEnd = block.position() + block.length();
        auto worst = mark;
        for (; mark != marks.cend() && mark->start < blockEnd; ++mark) {
            if (mark->severity < worst->severity)
                worst = mark;
        }
        if (block.isVisible() && bottom >= event->rect().top()) {
            // The number sits on the baseline of the block's first line, as the code does.
            // The gutter has the code font, so its top is that baseline minus the ascent.
            const QTextLine line = block.layout()->lineAt(0);
            const qreal lineTop = line.isValid() ? top + line.y() : top;
            const qreal lineHeight = line.isValid() ? line.height() : bottom - top;
            const qreal baseline = line.isValid() ? lineTop + line.ascent() : top + m_gutterAscent;
            const QRectF numberRect(0, baseline - m_gutterAscent, right, lineHeight);
            if (worst != mark)
                painter.fillRect(QRectF(1, lineTop, 3, lineHeight),
                                 diagnosticColor(worst->severity));
            // The active line's number steps up to the chrome text color
            // (WindowText) so the gutter tracks the caret at a glance.
            if (blockNumber == currentBlock) {
                painter.setPen(palette().color(QPalette::WindowText));
                painter.drawText(numberRect, Qt::AlignRight | Qt::AlignTop,
                                 QString::number(blockNumber + 1));
                painter.setPen(palette().color(QPalette::PlaceholderText));
            } else {
                painter.drawText(numberRect, Qt::AlignRight | Qt::AlignTop,
                                 QString::number(blockNumber + 1));
            }
        }
        block = block.next();
        top = bottom;
        bottom = top + blockBoundingRect(block).height();
        ++blockNumber;
    }
}
