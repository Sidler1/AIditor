#pragma once

#include "lsp/LspTypes.h"

class QTextDocument;

// Converts between the offsets of a QTextDocument and the line and column of a
// language server. Both count UTF-16 units, so no text has to be encoded.
namespace TextPositions {

struct Range {
    int start = 0;
    int end = 0; // exclusive

    bool operator==(const Range &) const = default;
};

LspPosition fromOffset(const QTextDocument *document, int offset);
// A position outside of the text becomes the end of its line or of the text, and
// one between the two halves of a character its start.
int toOffset(const QTextDocument *document, LspPosition position);

// A character of an identifier.
bool isWordCharacter(QChar c);
// The identifier that contains the character at offset, else just the character.
Range wordAt(const QTextDocument *document, int offset);
// The offset to ask a server about for a caret: a caret right behind an
// identifier means that one.
int symbolOffset(const QTextDocument *document, int caret);

} // namespace TextPositions
