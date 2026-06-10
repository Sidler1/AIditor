#include "EditorWidget.h"

#include "Language.h"
#include "SyntaxHighlighter.h"

#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QPainter>
#include <QSettings>
#include <QSaveFile>
#include <QTextBlock>

namespace {

class LineNumberArea : public QWidget {
public:
    explicit LineNumberArea(EditorWidget *editor)
        : QWidget(editor), m_editor(editor) {}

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

} // namespace

EditorWidget::EditorWidget(QWidget *parent)
    : QPlainTextEdit(parent)
    , m_lineNumberArea(new LineNumberArea(this))
    , m_highlighter(new SyntaxHighlighter(document()))
    , m_language(LanguageRegistry::instance().plainText())
{
    m_highlighter->setLanguage(m_language);
    const QSettings settings;
    QString fontFamily =
        settings.value(QStringLiteral("editor/fontFamily")).toString();
    if (fontFamily.isEmpty()) {
        fontFamily = QFontDatabase::hasFamily(QStringLiteral("JetBrains Mono"))
                         ? QStringLiteral("JetBrains Mono")
                         : QFontDatabase::systemFont(QFontDatabase::FixedFont).family();
    }
    QFont editorFont(fontFamily);
    editorFont.setPointSize(settings.value(QStringLiteral("editor/fontSize"), 11).toInt());
    setFont(editorFont);
    setTabStopDistance(settings.value(QStringLiteral("editor/tabWidth"), 4).toInt()
                       * fontMetrics().horizontalAdvance(QLatin1Char(' ')));
    setLineWrapMode(QPlainTextEdit::NoWrap);

    connect(this, &QPlainTextEdit::blockCountChanged,
            this, &EditorWidget::updateLineNumberAreaWidth);
    connect(this, &QPlainTextEdit::updateRequest,
            this, &EditorWidget::updateLineNumberArea);
    connect(this, &QPlainTextEdit::cursorPositionChanged,
            this, &EditorWidget::highlightCurrentLine);
    connect(document(), &QTextDocument::contentsChanged, this, [this] {
        if (!m_searchTerm.isEmpty())
            updateSearchHighlights();
    });

    updateLineNumberAreaWidth();
    highlightCurrentLine();
}

void EditorWidget::setSearchTerm(const QString &term, bool caseSensitive)
{
    m_searchTerm = term;
    m_searchCaseSensitive = caseSensitive;
    updateSearchHighlights();
}

QTextDocument::FindFlags EditorWidget::searchFlags(bool backward) const
{
    QTextDocument::FindFlags flags;
    if (m_searchCaseSensitive)
        flags |= QTextDocument::FindCaseSensitively;
    if (backward)
        flags |= QTextDocument::FindBackward;
    return flags;
}

void EditorWidget::updateSearchHighlights()
{
    m_searchSelections.clear();
    if (!m_searchTerm.isEmpty()) {
        QTextCharFormat format;
        // Translucent accent so matches stay distinct from the selection.
        QColor matchColor = palette().color(QPalette::Highlight);
        matchColor.setAlpha(110);
        format.setBackground(matchColor);

        QTextCursor cursor(document());
        // Capped so a one-letter term in a huge file stays responsive.
        while (m_searchSelections.size() < 5000) {
            cursor = document()->find(m_searchTerm, cursor, searchFlags());
            if (cursor.isNull())
                break;
            QTextEdit::ExtraSelection selection;
            selection.cursor = cursor;
            selection.format = format;
            m_searchSelections.append(selection);
        }
    }
    applyExtraSelections();
    emit searchMatchesChanged(static_cast<int>(m_searchSelections.size()));
}

bool EditorWidget::findNextMatch(bool backward)
{
    if (m_searchTerm.isEmpty())
        return false;
    QTextCursor found = document()->find(m_searchTerm, textCursor(), searchFlags(backward));
    if (found.isNull()) { // wrap around
        QTextCursor start(document());
        if (backward)
            start.movePosition(QTextCursor::End);
        found = document()->find(m_searchTerm, start, searchFlags(backward));
    }
    if (found.isNull())
        return false;
    setTextCursor(found);
    centerCursor();
    return true;
}

bool EditorWidget::replaceCurrent(const QString &replacement)
{
    if (m_searchTerm.isEmpty() || isReadOnly())
        return false;
    QTextCursor cursor = textCursor();
    const Qt::CaseSensitivity cs =
        m_searchCaseSensitive ? Qt::CaseSensitive : Qt::CaseInsensitive;
    if (cursor.hasSelection() && cursor.selectedText().compare(m_searchTerm, cs) == 0)
        cursor.insertText(replacement);
    return findNextMatch();
}

int EditorWidget::replaceAll(const QString &replacement)
{
    if (m_searchTerm.isEmpty() || isReadOnly())
        return 0;
    int count = 0;
    QTextCursor editBlock(document());
    editBlock.beginEditBlock(); // one undo step for the whole pass
    QTextCursor found = document()->find(m_searchTerm, 0, searchFlags());
    while (!found.isNull()) {
        found.insertText(replacement);
        ++count;
        found = document()->find(m_searchTerm, found, searchFlags());
    }
    editBlock.endEditBlock();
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

QString EditorWidget::displayName() const
{
    return m_filePath.isEmpty() ? tr("Untitled") : QFileInfo(m_filePath).fileName();
}

void EditorWidget::setFilePath(const QString &path)
{
    if (m_filePath == path)
        return;
    m_filePath = path;
    // Re-detect on every path change (open, save-as); a manual language
    // choice sticks only as long as the file path does.
    setLanguage(LanguageRegistry::instance().forFile(m_filePath));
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
    emit languageChanged(language);
}

bool EditorWidget::loadFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return false;
    setPlainText(QString::fromUtf8(file.readAll()));
    document()->setModified(false);
    setFilePath(QFileInfo(path).absoluteFilePath());
    return true;
}

bool EditorWidget::saveFile(const QString &path)
{
    const QString target = path.isEmpty() ? m_filePath : path;
    if (target.isEmpty())
        return false;

    QSaveFile file(target);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
        return false;
    file.write(toPlainText().toUtf8());
    if (!file.commit())
        return false;

    document()->setModified(false);
    setFilePath(QFileInfo(target).absoluteFilePath());
    return true;
}

int EditorWidget::lineNumberAreaWidth() const
{
    int digits = 1;
    for (int max = qMax(1, blockCount()); max >= 10; max /= 10)
        ++digits;
    return 12 + fontMetrics().horizontalAdvance(QLatin1Char('9')) * digits;
}

void EditorWidget::updateLineNumberAreaWidth()
{
    setViewportMargins(lineNumberAreaWidth(), 0, 0, 0);
}

void EditorWidget::updateLineNumberArea(const QRect &rect, int dy)
{
    if (dy != 0)
        m_lineNumberArea->scroll(0, dy);
    else
        m_lineNumberArea->update(0, rect.y(), m_lineNumberArea->width(), rect.height());

    if (rect.contains(viewport()->rect()))
        updateLineNumberAreaWidth();
}

void EditorWidget::resizeEvent(QResizeEvent *event)
{
    QPlainTextEdit::resizeEvent(event);
    const QRect cr = contentsRect();
    m_lineNumberArea->setGeometry(QRect(cr.left(), cr.top(), lineNumberAreaWidth(), cr.height()));
}

void EditorWidget::highlightCurrentLine()
{
    applyExtraSelections();
}

void EditorWidget::applyExtraSelections()
{
    QTextEdit::ExtraSelection line;
    line.format.setBackground(palette().color(QPalette::AlternateBase));
    line.format.setProperty(QTextFormat::FullWidthSelection, true);
    line.cursor = textCursor();
    line.cursor.clearSelection();

    QList<QTextEdit::ExtraSelection> selections{line};
    selections += m_searchSelections;
    setExtraSelections(selections);
}

void EditorWidget::lineNumberAreaPaintEvent(QPaintEvent *event)
{
    QPainter painter(m_lineNumberArea);
    painter.fillRect(event->rect(), palette().color(QPalette::Window));
    painter.setPen(palette().color(QPalette::PlaceholderText));

    QTextBlock block = firstVisibleBlock();
    int blockNumber = block.blockNumber();
    int top = qRound(blockBoundingGeometry(block).translated(contentOffset()).top());
    int bottom = top + qRound(blockBoundingRect(block).height());

    while (block.isValid() && top <= event->rect().bottom()) {
        if (block.isVisible() && bottom >= event->rect().top()) {
            painter.drawText(0, top, m_lineNumberArea->width() - 6, fontMetrics().height(),
                             Qt::AlignRight, QString::number(blockNumber + 1));
        }
        block = block.next();
        top = bottom;
        bottom = top + qRound(blockBoundingRect(block).height());
        ++blockNumber;
    }
}
