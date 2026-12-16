#pragma once

#include <QString>
#include <QTextDocument>

// Markdown as rich text for a label or tooltip. Restyles what a stylesheet
// cannot reach: code in codeFont on the recessed surface, and headings close to
// the size of the text.
QString markdownToHtml(const QString &markdown, const QString &codeFont, int pixelSize,
                       QTextDocument::MarkdownFeatures features);
