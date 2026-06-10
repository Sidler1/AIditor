#include "SyntaxHighlighter.h"

#include <QGuiApplication>
#include <QPalette>

SyntaxHighlighter::SyntaxHighlighter(QTextDocument *parent)
    : QSyntaxHighlighter(parent)
{
    const bool dark =
        QGuiApplication::palette().color(QPalette::Base).lightness() < 128;

    const auto fmt = [](const QColor &color, bool bold = false) {
        QTextCharFormat f;
        f.setForeground(color);
        if (bold)
            f.setFontWeight(QFont::Bold);
        return f;
    };

    // Two fixed schemes for now (Dracula dark / VSCode light+ inspired);
    // replaced by proper theme loading later.
    if (dark) {
        m_formats[static_cast<size_t>(TokenKind::Keyword)] = fmt(QColor(0xff, 0x79, 0xc6), true);
        m_formats[static_cast<size_t>(TokenKind::Builtin)] = fmt(QColor(0x8b, 0xe9, 0xfd));
        m_formats[static_cast<size_t>(TokenKind::Comment)] = fmt(QColor(0x62, 0x72, 0xa4));
        m_formats[static_cast<size_t>(TokenKind::String)] = fmt(QColor(0xf1, 0xfa, 0x8c));
        m_formats[static_cast<size_t>(TokenKind::Number)] = fmt(QColor(0xbd, 0x93, 0xf9));
        m_formats[static_cast<size_t>(TokenKind::Preprocessor)] = fmt(QColor(0xff, 0x79, 0xc6));
        m_formats[static_cast<size_t>(TokenKind::Function)] = fmt(QColor(0x50, 0xfa, 0x7b));
    } else {
        m_formats[static_cast<size_t>(TokenKind::Keyword)] = fmt(QColor(0x00, 0x00, 0xff), true);
        m_formats[static_cast<size_t>(TokenKind::Builtin)] = fmt(QColor(0x26, 0x7f, 0x99));
        m_formats[static_cast<size_t>(TokenKind::Comment)] = fmt(QColor(0x00, 0x80, 0x00));
        m_formats[static_cast<size_t>(TokenKind::String)] = fmt(QColor(0xa3, 0x15, 0x15));
        m_formats[static_cast<size_t>(TokenKind::Number)] = fmt(QColor(0x09, 0x86, 0x58));
        m_formats[static_cast<size_t>(TokenKind::Preprocessor)] = fmt(QColor(0xaf, 0x00, 0xdb));
        m_formats[static_cast<size_t>(TokenKind::Function)] = fmt(QColor(0x79, 0x5e, 0x26));
    }
}

void SyntaxHighlighter::setLanguage(const Language *language)
{
    if (m_language == language)
        return;
    m_language = language;
    rehighlight();
}

void SyntaxHighlighter::highlightBlock(const QString &text)
{
    setCurrentBlockState(0);
    if (!m_language)
        return;

    for (const HighlightRule &rule : m_language->rules) {
        auto it = rule.pattern.globalMatch(text);
        while (it.hasNext()) {
            const QRegularExpressionMatch match = it.next();
            setFormat(match.capturedStart(), match.capturedLength(), formatFor(rule.kind));
        }
    }

    const QList<BlockRule> &blocks = m_language->blockRules;
    if (blocks.isEmpty())
        return;

    // A block start inside a single-line comment is not a real start; same
    // for a comment start inside a string literal.
    const auto maskedAt = [&](int pos, const BlockRule &rule) {
        const QTextCharFormat f = format(pos);
        if (f == formatFor(TokenKind::Comment))
            return true;
        return rule.kind == TokenKind::Comment && f == formatFor(TokenKind::String);
    };

    int offset = 0;
    // Block state encodes the rule index we are inside, 1-based; 0 = none.
    int active = previousBlockState() - 1;
    if (active >= static_cast<int>(blocks.size()))
        active = -1;

    while (offset <= text.length()) {
        int startPos = offset;
        int startLen = 0;
        if (active < 0) {
            int bestRule = -1;
            int bestPos = -1;
            for (int i = 0; i < blocks.size(); ++i) {
                qsizetype pos = text.indexOf(blocks.at(i).start, offset);
                while (pos >= 0 && maskedAt(static_cast<int>(pos), blocks.at(i)))
                    pos = text.indexOf(blocks.at(i).start, pos + 1);
                if (pos >= 0 && (bestPos < 0 || pos < bestPos)) {
                    bestPos = static_cast<int>(pos);
                    bestRule = i;
                }
            }
            if (bestRule < 0)
                return;
            active = bestRule;
            startPos = bestPos;
            startLen = static_cast<int>(blocks.at(bestRule).start.length());
        }

        const BlockRule &rule = blocks.at(active);
        const qsizetype endPos = text.indexOf(rule.end, startPos + startLen);
        if (endPos < 0) {
            setFormat(startPos, static_cast<int>(text.length()) - startPos, formatFor(rule.kind));
            setCurrentBlockState(active + 1);
            return;
        }

        const int afterEnd = static_cast<int>(endPos + rule.end.length());
        setFormat(startPos, afterEnd - startPos, formatFor(rule.kind));
        offset = afterEnd;
        active = -1;
    }
}
