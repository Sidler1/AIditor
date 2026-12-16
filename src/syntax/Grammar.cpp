#include "Grammar.h"

#ifdef AIDITOR_HAS_GRAMMAR

#include <QDebug>

extern "C" {
const TSLanguage *tree_sitter_cpp();
const TSLanguage *tree_sitter_python();
}

namespace {

// Highlight queries. Later patterns overwrite earlier ones; within one pattern,
// inner nodes overwrite outer ones. Captures are named after TokenKind. "none"
// removes the color, and ".word" limits a capture to the words of that kind in
// Language.cpp.

#ifdef AIDITOR_TREE_SITTER_CPP
constexpr char kCppQuery[] = R"(
[(type_identifier) (namespace_identifier) (true) (false)] @builtin

(call_expression function: (identifier) @function)
(call_expression function: (field_expression field: (field_identifier) @function))
(call_expression function: (qualified_identifier name: (identifier) @function))
(call_expression function: (qualified_identifier
  name: (qualified_identifier name: (identifier) @function)))
(template_function name: (identifier) @function)
(template_method name: (field_identifier) @function)
(function_declarator declarator: [(identifier) (field_identifier)] @function)
(function_declarator declarator: (qualified_identifier name: (identifier) @function))
(function_declarator declarator: (qualified_identifier
  name: (qualified_identifier name: (identifier) @function)))
(destructor_name (identifier) @function)
(preproc_function_def name: (identifier) @function)

; static_cast and typeid look like calls to the grammar
(call_expression function: (identifier) @keyword.word)
(template_function name: (identifier) @keyword.word)
(primitive_type) @keyword
(primitive_type) @builtin.word
[(this) (null) (auto)] @keyword
[
  "alignas" "alignof" "and" "asm" "break" "case" "catch" "class" "co_await" "co_return"
  "co_yield" "concept" "const" "consteval" "constexpr" "constinit" "continue" "decltype"
  "default" "delete" "do" "else" "enum" "explicit" "extern" "final" "for" "friend" "goto" "if"
  "inline" "long" "mutable" "namespace" "new" "noexcept" "not" "operator" "or" "override"
  "private" "protected" "public" "register" "requires" "return" "short" "signed" "sizeof"
  "static" "static_assert" "struct" "switch" "template" "thread_local" "throw" "try" "typedef"
  "typename" "union" "unsigned" "using" "virtual" "volatile" "while" "xor"
] @keyword

(number_literal) @number
[(string_literal) (raw_string_literal) (char_literal) (system_lib_string)] @string
[
  "#define" "#elif" "#elifdef" "#elifndef" "#else" "#endif" "#if" "#ifdef" "#ifndef" "#include"
  "defined" (preproc_directive)
] @preprocessor
(comment) @comment
)";
#endif

#ifdef AIDITOR_TREE_SITTER_PYTHON
constexpr char kPythonQuery[] = R"(
[(string) @string (interpolation) @none]

(call function: (identifier) @function)
[(class_definition name: (identifier) @builtin) (type (identifier) @builtin)]
(identifier) @builtin.word
(keyword_argument name: (identifier) @none)
(attribute attribute: (identifier) @none)
(call function: (attribute attribute: (identifier) @function))
(function_definition name: (identifier) @function)

[(true) (false) (none)] @keyword
[
  "and" "as" "assert" "async" "await" "break" "case" "class" "continue" "def" "del" "elif"
  "else" "except" "finally" "for" "from" "global" "if" "import" "in" "is" "is not" "lambda"
  "match" "nonlocal" "not" "not in" "or" "pass" "raise" "return" "try" "type" "while" "with"
  "yield"
] @keyword

[(integer) (float)] @number
(decorator "@" @preprocessor)
(decorator [(identifier) (attribute)] @preprocessor)
(decorator (call function: (_) @preprocessor))
(comment) @comment
)";
#endif

std::optional<TokenKind> kindForName(QByteArrayView name)
{
    constexpr std::pair<const char *, TokenKind> kNames[] = {
        {"keyword", TokenKind::Keyword},   {"builtin", TokenKind::Builtin},
        {"comment", TokenKind::Comment},   {"string", TokenKind::String},
        {"number", TokenKind::Number},     {"preprocessor", TokenKind::Preprocessor},
        {"function", TokenKind::Function},
    };
    for (const auto &[known, kind] : kNames) {
        if (name == known)
            return kind;
    }
    return std::nullopt;
}

const QRegularExpression *wordsOf(const QString &languageId, TokenKind kind)
{
    for (const HighlightRule &rule : LanguageRegistry::instance().byId(languageId)->rules) {
        if (rule.kind == kind)
            return &rule.pattern;
    }
    return nullptr;
}

Grammar load(const QString &languageId, const TSLanguage *language, QByteArrayView query)
{
    Grammar grammar;
    if (!language)
        return grammar;
    uint32_t errorOffset = 0;
    TSQueryError error = TSQueryErrorNone;
    grammar.highlights.reset(
        ts_query_new(language, query.data(), uint32_t(query.size()), &errorOffset, &error));
    if (!grammar.highlights) {
        qWarning() << "tree-sitter: the highlight query does not fit the grammar for" << languageId
                   << "near"
                   << query.sliced(errorOffset).first(qMin(30, query.size() - errorOffset));
        return grammar;
    }
    for (uint32_t id = 0; id < ts_query_capture_count(grammar.highlights.get()); ++id) {
        uint32_t length = 0;
        const char *chars = ts_query_capture_name_for_id(grammar.highlights.get(), id, &length);
        QByteArrayView name(chars, length);
        const bool onlyWords = name.endsWith(".word");
        if (onlyWords)
            name.chop(5);
        Grammar::Capture capture{.kind = kindForName(name)};
        if (onlyWords)
            capture.words = wordsOf(languageId, *capture.kind);
        grammar.captures.append(capture);
    }
    grammar.language = language;
    return grammar;
}

} // namespace

const TSLanguage *parserFor(const QString &languageId)
{
    const TSLanguage *language = nullptr;
#ifdef AIDITOR_TREE_SITTER_CPP
    if (languageId == QLatin1String("cpp"))
        language = tree_sitter_cpp();
#endif
#ifdef AIDITOR_TREE_SITTER_PYTHON
    if (languageId == QLatin1String("python"))
        language = tree_sitter_python();
#endif
    if (!language)
        return nullptr;
    const std::unique_ptr<TSParser, decltype(&ts_parser_delete)> parser(ts_parser_new(),
                                                                        ts_parser_delete);
    return ts_parser_set_language(parser.get(), language) ? language : nullptr;
}

const Grammar *grammarFor(const QString &languageId)
{
#ifdef AIDITOR_TREE_SITTER_CPP
    if (languageId == QLatin1String("cpp")) {
        static const Grammar cpp = load(languageId, parserFor(languageId), kCppQuery);
        return cpp.language ? &cpp : nullptr;
    }
#endif
#ifdef AIDITOR_TREE_SITTER_PYTHON
    if (languageId == QLatin1String("python")) {
        static const Grammar python = load(languageId, parserFor(languageId), kPythonQuery);
        return python.language ? &python : nullptr;
    }
#endif
    return nullptr;
}

#endif
