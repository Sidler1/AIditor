#pragma once

#include <QList>
#include <QString>

#include <cstdint>
#include <expected>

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
