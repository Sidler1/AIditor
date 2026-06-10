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

    updateLineNumberAreaWidth();
    highlightCurrentLine();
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
    QTextEdit::ExtraSelection selection;
    selection.format.setBackground(palette().color(QPalette::AlternateBase));
    selection.format.setProperty(QTextFormat::FullWidthSelection, true);
    selection.cursor = textCursor();
    selection.cursor.clearSelection();
    setExtraSelections({selection});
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
