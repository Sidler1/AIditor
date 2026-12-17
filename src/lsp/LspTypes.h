#pragma once

#include <QList>
#include <QString>

#include <cstdint>
#include <expected>
#include <optional>

// Plain values the LSP client hands to the rest of the app. Paths are absolute
// and local.

// Both count from 0. character counts UTF-16 units, like a QString index.
struct LspPosition {
    int line = 0;
    int character = 0;

    bool operator==(const LspPosition &) const = default;
};

struct LspRange {
    LspPosition start;
    LspPosition end; // exclusive

    bool operator==(const LspRange &) const = default;
};

struct LspLocation {
    QString path;
    LspRange range;

    bool operator==(const LspLocation &) const = default;
};

struct LspHover {
    QString text; // empty: nothing to show here
    bool markdown = false;

    bool operator==(const LspHover &) const = default;
};

// Plain text only: snippets, additional edits and commands are not used.
struct LspCompletionItem {
    enum class Kind : std::uint8_t {
        None, // not sent or unknown
        Text,
        Method,
        Function,
        Constructor,
        Field,
        Variable,
        Class,
        Interface,
        Module,
        Property,
        Unit,
        Value,
        Enum,
        Keyword,
        Snippet,
        Color,
        File,
        Reference,
        Folder,
        EnumMember,
        Constant,
        Struct,
        Event,
        Operator,
        TypeParameter,
    };

    QString label;
    QString filterText; // the label if the server sent none
    QString sortText;   // the label if the server sent none
    QString insertText; // what replaces range
    // The range to replace, on the line of the request. nullopt: the word
    // before the position.
    std::optional<LspRange> range;
    Kind kind = Kind::None;

    bool operator==(const LspCompletionItem &) const = default;
};

struct LspCompletion {
    QList<LspCompletionItem> items; // sorted by sortText
    // Typing on should ask again: the server said so, or items were cut.
    bool incomplete = false;
    // Of the document when the request was sent; compare with
    // LspClient::documentVersion() to drop a late answer.
    int documentVersion = 0;

    bool operator==(const LspCompletion &) const = default;
};

struct LspDiagnostic {
    enum class Severity : std::uint8_t { Error = 1, Warning, Information, Hint };

    LspRange range;
    Severity severity = Severity::Error;
    QString message;
    QString source; // e.g. "clangd"
    QString code;

    bool operator==(const LspDiagnostic &) const = default;
};

struct LspError {
    enum class Kind : std::uint8_t {
        NotReady, // no server is ready, nothing was sent
        Stopped,  // the server ended before it answered
        Timeout,
        Server, // the server answered with an error
    };

    Kind kind;
    QString message;
    int code = 0; // JSON-RPC error code, only for Server
};

template <typename T>
using LspResult = std::expected<T, LspError>;
