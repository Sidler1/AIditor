#pragma once

#include "editor/Language.h"

#include <QList>
#include <QString>

#include <memory>
#include <optional>
#include <stop_token>

// All positions are QString indexes, as in QTextCursor::position().

struct HighlightSpan {
    int start;
    int length;
    TokenKind kind;

    bool operator==(const HighlightSpan &) const = default;
};

struct SyntaxSymbol {
    enum class Kind : std::uint8_t { Function, Class }; // Class: also struct and union

    Kind kind;
    QString name;      // as written, e.g. "Foo::bar"
    QString signature; // on one line, without body, comments and Python decorators
    int start;         // includes "template <...>" and Python decorators
    int length;

    bool operator==(const SyntaxSymbol &) const = default;
};

// Immutable result of parsing one version of a text. Cheap to copy, safe to
// read from several threads. A null tree answers every query with nothing.
class SyntaxTree {
public:
    // Whether this build has a grammar for a Language::id that fits the library.
    static bool supports(const QString &languageId);

    // Reuses the unchanged parts of previous, a tree of an older text. Returns a
    // null tree without a grammar, or when stop is requested meanwhile.
    static SyntaxTree parse(const QString &languageId, const QString &text,
                            const SyntaxTree &previous = {}, const std::stop_token &stop = {});

    bool isNull() const
    {
        return !m_data;
    }

    // Sorted, not overlapping, cut to the given range.
    QList<HighlightSpan> highlights(int start, int length) const;

    // The innermost function or class with a body at a cursor position. A cursor
    // right behind its last character still counts as inside.
    std::optional<SyntaxSymbol> enclosingSymbol(int position) const;

    // Functions and classes in document order, including C++ function
    // declarations, but nothing inside function bodies.
    QList<SyntaxSymbol> symbols() const;

private:
    struct Data;
    std::shared_ptr<const Data> m_data;
};
