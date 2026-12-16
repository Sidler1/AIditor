#pragma once

// Internal to src/syntax: the only header that exposes tree-sitter types.
// Include it only if AIDITOR_HAS_GRAMMAR is set.
#if defined(AIDITOR_TREE_SITTER_CPP) || defined(AIDITOR_TREE_SITTER_PYTHON)
#define AIDITOR_HAS_GRAMMAR

#include "editor/Language.h"

#include <tree_sitter/api.h>

#include <memory>
#include <optional>

struct Grammar {
    // What a capture name of the highlight query means.
    struct Capture {
        std::optional<TokenKind> kind;             // none: remove the color
        const QRegularExpression *words = nullptr; // if set, only these words count
    };

    const TSLanguage *language = nullptr;
    std::unique_ptr<TSQuery, decltype(&ts_query_delete)> highlights{nullptr, ts_query_delete};
    QList<Capture> captures; // by capture id
};

// Null if there is no grammar for the language, or it does not fit the library.
const TSLanguage *parserFor(const QString &languageId);

// Also null if our query does not fit the grammar. Safe to call from any
// thread, but the first call compiles the query, which takes a while.
const Grammar *grammarFor(const QString &languageId);

#endif
