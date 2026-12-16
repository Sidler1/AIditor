#include "MarkdownHtml.h"

#include "SyntaxHighlighter.h"

#include <QGuiApplication>
#include <QTextBlock>
#include <QTextCursor>

QString markdownToHtml(const QString &markdown, const QString &codeFont, int pixelSize,
                       QTextDocument::MarkdownFeatures features)
{
    QTextDocument doc;
    QFont base = QGuiApplication::font();
    base.setPixelSize(pixelSize);
    doc.setDefaultFont(base);
    doc.setMarkdown(markdown, features);

    struct Patch {
        int start;
        int end;
        QTextCharFormat format;
    };
    QList<Patch> patches;        // collected first: editing invalidates iterators
    QList<int> headingPositions; // blocks to demote from <hN> to <p>
    for (QTextBlock block = doc.begin(); block != doc.end(); block = block.next()) {
        const bool heading = block.blockFormat().headingLevel() > 0;
        if (heading)
            headingPositions.append(block.position());
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const QTextFragment fragment = it.fragment();
            QTextCharFormat format = fragment.charFormat();
            bool changed = false;
            if (format.fontFixedPitch()) { // inline code span
                format.setFontFamilies(QStringList{codeFont});
                format.setBackground(EditorTheme::kRecessedSurface);
                changed = true;
            }
            if (heading) { // cap headings at ~14px / 600
                format.clearProperty(QTextFormat::FontSizeAdjustment);
                format.setFontPointSize(10.5); // 14px at 96dpi
                format.setFontWeight(QFont::DemiBold);
                changed = true;
            }
            if (changed)
                patches.append(
                    {fragment.position(), fragment.position() + fragment.length(), format});
        }
    }
    for (const Patch &patch : patches) {
        QTextCursor cursor(&doc);
        cursor.setPosition(patch.start);
        cursor.setPosition(patch.end, QTextCursor::KeepAnchor);
        cursor.setCharFormat(patch.format);
    }
    // Demote headings to plain paragraphs: toHtml() would export <hN> tags and
    // the rich-text renderer re-inflates those past the capped span size.
    for (const int position : headingPositions) {
        QTextCursor cursor(&doc);
        cursor.setPosition(position);
        QTextBlockFormat blockFormat = cursor.blockFormat();
        blockFormat.setHeadingLevel(0);
        cursor.setBlockFormat(blockFormat);
    }
    return doc.toHtml();
}
