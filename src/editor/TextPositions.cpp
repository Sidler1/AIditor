#include "TextPositions.h"

#include <QTextBlock>
#include <QTextDocument>

#include <algorithm>

namespace {

bool isWordCharacter(QChar c)
{
    // Surrogates: letters outside of the basic plane are rare but valid.
    return c.isLetterOrNumber() || c == QLatin1Char('_') || c.isSurrogate();
}

} // namespace

LspPosition TextPositions::fromOffset(const QTextDocument *document, int offset)
{
    const QTextBlock block =
        document->findBlock(std::clamp(offset, 0, document->characterCount() - 1));
    return {block.blockNumber(), std::max(0, offset - block.position())};
}

int TextPositions::toOffset(const QTextDocument *document, LspPosition position)
{
    const QTextBlock block = document->findBlockByNumber(position.line);
    if (!block.isValid())
        return document->characterCount() - 1;
    int column = std::min(position.character, block.length() - 1);
    const QString text = block.text();
    if (column > 0 && column < text.size() && text.at(column).isLowSurrogate() &&
        text.at(column - 1).isHighSurrogate())
        --column;
    return block.position() + column;
}

TextPositions::Range TextPositions::wordAt(const QTextDocument *document, int offset)
{
    const QTextBlock block = document->findBlock(offset);
    const QString text = block.text();
    int start = offset - block.position();
    int end = start + 1;
    if (start < 0 || start >= text.size())
        return {offset, offset};
    if (isWordCharacter(text.at(start))) {
        while (start > 0 && isWordCharacter(text.at(start - 1)))
            --start;
        while (end < text.size() && isWordCharacter(text.at(end)))
            ++end;
    }
    return {block.position() + start, block.position() + end};
}

int TextPositions::symbolOffset(const QTextDocument *document, int caret)
{
    const QTextBlock block = document->findBlock(caret);
    const QString text = block.text();
    const int column = caret - block.position();
    const bool onWord = column < text.size() && isWordCharacter(text.at(column));
    if (!onWord && column > 0 && isWordCharacter(text.at(column - 1)))
        return caret - 1;
    return caret;
}
