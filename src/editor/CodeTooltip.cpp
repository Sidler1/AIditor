#include "CodeTooltip.h"

#include "MarkdownHtml.h"

#include <QRegularExpression>

namespace {

constexpr int kMaxCharacters = 4000; // more does not fit on the screen

QString shortened(const QString &text)
{
    return text.size() <= kMaxCharacters ? text : text.left(kMaxCharacters) + QChar(0x2026);
}

QString plainToHtml(const QString &text)
{
    return QStringLiteral("<p style='white-space:pre-wrap'>%1</p>")
        .arg(shortened(text).toHtmlEscaped().replace(QLatin1Char('\n'), QLatin1String("<br>")));
}

} // namespace

QString CodeTooltip::html(const QStringList &problems, const LspHover &hover,
                          const QString &codeFont)
{
    QStringList parts;
    for (const QString &problem : problems)
        parts.append(plainToHtml(problem));
    if (const QString text = hover.text.trimmed(); !text.isEmpty()) {
        if (!parts.isEmpty())
            parts.append(QStringLiteral("<hr>"));
        if (hover.markdown) {
            static const QRegularExpression image(QStringLiteral("<img[^>]*>"));
            QTextDocument::MarkdownFeatures features = QTextDocument::MarkdownDialectGitHub;
            features |= QTextDocument::MarkdownNoHTML;
            parts.append(markdownToHtml(shortened(text), codeFont, 12, features).remove(image));
        } else {
            parts.append(plainToHtml(text));
        }
    }
    return parts.join(QString());
}
