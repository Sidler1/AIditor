#include "SyntaxTree.h"

#include "Grammar.h"

#ifdef AIDITOR_HAS_GRAMMAR

#include <QStringView>

#include <algorithm>
#include <cstring>
#include <limits>
#include <tuple>
#include <vector>

namespace {

using ParserPtr = std::unique_ptr<TSParser, decltype(&ts_parser_delete)>;
using TreePtr = std::unique_ptr<TSTree, decltype(&ts_tree_delete)>;
using QueryCursorPtr = std::unique_ptr<TSQueryCursor, decltype(&ts_query_cursor_delete)>;

// tree-sitter counts bytes; the text is UTF-16, so one index is two bytes.
constexpr uint32_t kCharBytes = sizeof(char16_t);

constexpr TSInputEncoding nativeUtf16()
{
#if TREE_SITTER_LANGUAGE_VERSION < 15 // before 0.25
    return TSInputEncodingUTF16;
#else
    return Q_BYTE_ORDER == Q_LITTLE_ENDIAN ? TSInputEncodingUTF16LE : TSInputEncodingUTF16BE;
#endif
}

struct Source {
    const QString &text;
    const std::stop_token &stop;
};

// Hands the text to the parser in pieces. The calls to cancel a parse differ
// between library versions, but ending the text early works in all of them.
const char *readSource(void *payload, uint32_t byteIndex, TSPoint, uint32_t *bytesRead)
{
    constexpr qsizetype kChunk = 4096;
    const Source &source = *static_cast<const Source *>(payload);
    const qsizetype size = source.text.size();
    const qsizetype start = byteIndex / kCharBytes;
    if (start >= size || source.stop.stop_requested()) {
        *bytesRead = 0;
        return "";
    }
    qsizetype end = qMin(start + kChunk, size);
    if (end < size && source.text.at(end).isLowSurrogate())
        ++end;
    *bytesRead = uint32_t(end - start) * kCharBytes;
    return reinterpret_cast<const char *>(source.text.utf16() + start);
}

TSPoint pointAt(QStringView text, qsizetype position)
{
    const QStringView before = text.first(position);
    return {uint32_t(before.count(u'\n')),
            uint32_t(position - before.lastIndexOf(u'\n') - 1) * kCharBytes};
}

// One edit that turns before into after: everything between the first and the
// last difference.
TSInputEdit editBetween(QStringView before, QStringView after)
{
    const auto [firstBefore, firstAfter] =
        std::mismatch(before.begin(), before.end(), after.begin(), after.end());
    const auto [lastBefore, lastAfter] =
        std::mismatch(before.rbegin(), std::make_reverse_iterator(firstBefore), after.rbegin(),
                      std::make_reverse_iterator(firstAfter));
    const qsizetype start = firstBefore - before.begin();
    const qsizetype oldEnd = lastBefore.base() - before.begin();
    const qsizetype newEnd = lastAfter.base() - after.begin();
    return {
        .start_byte = uint32_t(start) * kCharBytes,
        .old_end_byte = uint32_t(oldEnd) * kCharBytes,
        .new_end_byte = uint32_t(newEnd) * kCharBytes,
        .start_point = pointAt(before, start),
        .old_end_point = pointAt(before, oldEnd),
        .new_end_point = pointAt(after, newEnd),
    };
}

int startOf(TSNode node)
{
    return int(ts_node_start_byte(node) / kCharBytes);
}

int endOf(TSNode node)
{
    return int(ts_node_end_byte(node) / kCharBytes);
}

template <typename... Types>
bool isAny(TSNode node, Types... types)
{
    const char *type = ts_node_type(node);
    return ((std::strcmp(type, types) == 0) || ...);
}

TSNode field(TSNode node, const char *name)
{
    return ts_node_child_by_field_name(node, name, uint32_t(std::strlen(name)));
}

bool isWrapper(TSNode node)
{
    return isAny(node, "template_declaration", "decorated_definition");
}

bool isClass(TSNode node)
{
    return isAny(node, "class_definition") ||
           (isAny(node, "class_specifier", "struct_specifier", "union_specifier") &&
            !ts_node_is_null(field(node, "body")));
}

bool isFunctionDeclaration(TSNode node)
{
    return isAny(node, "declaration", "field_declaration");
}

// The name of a C++ function from its declarator, e.g. "Foo::bar" from
// "*Foo::bar(int) const". Empty for variables and pointers to functions.
QString declaredFunctionName(TSNode node, QStringView text)
{
    bool isFunction = false;
    for (node = field(node, "declarator"); !ts_node_is_null(node);) {
        if (isAny(node, "function_declarator", "pointer_declarator")) {
            isFunction = isAny(node, "function_declarator");
            node = field(node, "declarator");
        } else if (isAny(node, "reference_declarator", "parenthesized_declarator")) {
            isFunction = false;
            node = ts_node_named_child(node, 0);
        } else {
            break;
        }
    }
    if (ts_node_is_null(node))
        return {};

    // In "Foo::operator bool() const" the parameters belong to the name.
    TSNode last = node;
    while (!ts_node_is_null(last) && isAny(last, "qualified_identifier"))
        last = field(last, "name");
    int end = endOf(node);
    if (!ts_node_is_null(last) && isAny(last, "operator_cast")) {
        isFunction = true;
        if (const TSNode parameters = field(last, "declarator"); !ts_node_is_null(parameters))
            end = startOf(parameters);
    }
    if (!isFunction)
        return {};
    return text.sliced(startOf(node), end - startOf(node)).toString().simplified();
}

} // namespace

struct SyntaxTree::Data {
    const Grammar *grammar;
    QString text;
    TreePtr tree;

    // Nothing if node is not a function or class, or has no name.
    std::optional<SyntaxSymbol> symbolFor(TSNode node) const;
    std::optional<SyntaxSymbol> enclosingCharacter(int index) const;
    QString signature(TSNode node, int start) const;
};

std::optional<SyntaxSymbol> SyntaxTree::Data::symbolFor(TSNode node) const
{
    SyntaxSymbol symbol{};
    if (isClass(node))
        symbol.kind = SyntaxSymbol::Kind::Class;
    else if (isAny(node, "function_definition") || isFunctionDeclaration(node))
        symbol.kind = SyntaxSymbol::Kind::Function;
    else
        return std::nullopt;

    if (const TSNode name = field(node, "name"); !ts_node_is_null(name))
        symbol.name = text.sliced(startOf(name), endOf(name) - startOf(name));
    else if (symbol.kind == SyntaxSymbol::Kind::Function)
        symbol.name = declaredFunctionName(node, text);
    if (symbol.name.isEmpty())
        return std::nullopt;

    int signatureStart = startOf(node);
    TSNode outer = node;
    for (TSNode parent = ts_node_parent(node); !ts_node_is_null(parent) && isWrapper(parent);
         parent = ts_node_parent(parent)) {
        outer = parent;
        if (isAny(parent, "template_declaration"))
            signatureStart = startOf(parent);
    }
    symbol.start = startOf(outer);
    symbol.length = endOf(outer) - symbol.start;
    symbol.signature = signature(node, signatureStart);
    return symbol;
}

QString SyntaxTree::Data::signature(TSNode node, int start) const
{
    int end = endOf(node);
    for (uint32_t i = 0; i < ts_node_named_child_count(node); ++i) {
        const TSNode child = ts_node_named_child(node, i);
        if (isAny(child, "compound_statement", "field_initializer_list", "field_declaration_list",
                  "try_statement", "block")) {
            end = startOf(child);
            break;
        }
    }

    QString result;
    // A comment may separate two words, so a space takes its place.
    const auto appendWithoutComments = [&](auto &self, TSNode parent) -> void {
        for (uint32_t i = 0; i < ts_node_child_count(parent); ++i) {
            const TSNode child = ts_node_child(parent, i);
            if (startOf(child) >= end)
                return;
            if (endOf(child) <= start)
                continue;
            if (isAny(child, "comment")) {
                result += QStringView(text).sliced(start, startOf(child) - start);
                result += u' ';
                start = endOf(child);
            } else {
                self(self, child);
            }
        }
    };
    TSNode outer = node;
    while (startOf(outer) > start)
        outer = ts_node_parent(outer);
    appendWithoutComments(appendWithoutComments, outer);
    if (start < end)
        result += QStringView(text).sliced(start, end - start);
    result = result.simplified();
    if (result.endsWith(u';') || result.endsWith(u':'))
        result.chop(1);
    return result.trimmed();
}

std::optional<SyntaxSymbol> SyntaxTree::Data::enclosingCharacter(int index) const
{
    if (index < 0 || index >= text.size())
        return std::nullopt;
    const uint32_t byte = uint32_t(index) * kCharBytes;
    for (TSNode node = ts_node_descendant_for_byte_range(ts_tree_root_node(tree.get()), byte,
                                                         byte + kCharBytes);
         !ts_node_is_null(node); node = ts_node_parent(node)) {
        TSNode definition = node;
        while (isWrapper(definition) && ts_node_named_child_count(definition) > 0) {
            definition = ts_node_named_child(definition, ts_node_named_child_count(definition) - 1);
        }
        if (isFunctionDeclaration(definition))
            continue;
        if (auto symbol = symbolFor(definition))
            return symbol;
    }
    return std::nullopt;
}

bool SyntaxTree::supports(const QString &languageId)
{
    return parserFor(languageId);
}

SyntaxTree SyntaxTree::parse(const QString &languageId, const QString &text,
                             const SyntaxTree &previous, const std::stop_token &stop)
{
    const Grammar *grammar = grammarFor(languageId);
    if (!grammar || text.size() > std::numeric_limits<int>::max() / int(kCharBytes))
        return {};

    const ParserPtr parser(ts_parser_new(), ts_parser_delete);
    ts_parser_set_language(parser.get(), grammar->language);

    TreePtr base(nullptr, ts_tree_delete);
    if (previous.m_data && previous.m_data->grammar == grammar) {
        if (previous.m_data->text == text)
            return previous;
        base.reset(ts_tree_copy(previous.m_data->tree.get()));
        const TSInputEdit edit = editBetween(previous.m_data->text, text);
        ts_tree_edit(base.get(), &edit);
    }

    Source source{text, stop};
    TSInput input{};
    input.payload = &source;
    input.read = readSource;
    input.encoding = nativeUtf16();
    TreePtr tree(ts_parser_parse(parser.get(), base.get(), input), ts_tree_delete);
    if (!tree || stop.stop_requested())
        return {};

    SyntaxTree result;
    result.m_data = std::make_shared<const Data>(grammar, text, std::move(tree));
    return result;
}

QList<HighlightSpan> SyntaxTree::highlights(int start, int length) const
{
    if (!m_data)
        return {};
    const int size = int(m_data->text.size());
    start = std::clamp(start, 0, size);
    length = std::clamp(length, 0, size - start);
    if (length == 0)
        return {};

    struct Match {
        uint32_t pattern;
        int start;
        int end;
        std::optional<TokenKind> kind;
    };
    std::vector<Match> matches;
    const QueryCursorPtr cursor(ts_query_cursor_new(), ts_query_cursor_delete);
    ts_query_cursor_set_byte_range(cursor.get(), uint32_t(start) * kCharBytes,
                                   uint32_t(start + length) * kCharBytes);
    ts_query_cursor_exec(cursor.get(), m_data->grammar->highlights.get(),
                         ts_tree_root_node(m_data->tree.get()));
    for (TSQueryMatch match; ts_query_cursor_next_match(cursor.get(), &match);) {
        for (uint16_t i = 0; i < match.capture_count; ++i) {
            const TSNode node = match.captures[i].node;
            const int from = startOf(node);
            const int to = endOf(node);
            const Grammar::Capture &capture = m_data->grammar->captures.at(match.captures[i].index);
            if (capture.words) {
                const QStringView word = QStringView(m_data->text).sliced(from, to - from);
                if (capture.words->matchView(word).capturedLength() != word.size())
                    continue;
            }
            matches.push_back({match.pattern_index, from, to, capture.kind});
        }
    }
    std::ranges::sort(matches, {}, [](const Match &m) {
        return std::tuple(m.pattern, m.start, -m.end); // outer nodes first
    });

    // Paint the kinds over each other, then collect runs of the same kind.
    std::vector<std::optional<TokenKind>> kinds(size_t(length), std::nullopt);
    for (const Match &match : matches) {
        const int from = std::clamp(match.start - start, 0, length);
        const int to = std::clamp(match.end - start, 0, length);
        std::fill(kinds.begin() + from, kinds.begin() + to, match.kind);
    }
    QList<HighlightSpan> spans;
    for (auto run = kinds.begin(); run != kinds.end();) {
        const auto next = std::find_if(run, kinds.end(), [&](const auto &k) { return k != *run; });
        if (*run)
            spans.append({start + int(run - kinds.begin()), int(next - run), **run});
        run = next;
    }
    return spans;
}

std::optional<SyntaxSymbol> SyntaxTree::enclosingSymbol(int position) const
{
    if (!m_data)
        return std::nullopt;
    const auto behind = m_data->enclosingCharacter(position);
    const auto before = m_data->enclosingCharacter(position - 1);
    // At the end of a symbol only the character before the cursor belongs to it.
    const bool beforeIsInner =
        before && (!behind || (before->start >= behind->start &&
                               before->start + before->length <= behind->start + behind->length));
    return beforeIsInner ? before : behind;
}

QList<SyntaxSymbol> SyntaxTree::symbols() const
{
    QList<SyntaxSymbol> result;
    if (!m_data)
        return result;
    TSTreeCursor cursor = ts_tree_cursor_new(ts_tree_root_node(m_data->tree.get()));
    for (bool more = true; more;) {
        const TSNode node = ts_tree_cursor_current_node(&cursor);
        const std::optional<SyntaxSymbol> symbol = m_data->symbolFor(node);
        if (symbol)
            result.append(*symbol);
        const bool skipChildren = isAny(node, "function_definition") ||
                                  (symbol && symbol->kind == SyntaxSymbol::Kind::Function);
        if (!skipChildren && ts_tree_cursor_goto_first_child(&cursor))
            continue;
        while (more && !ts_tree_cursor_goto_next_sibling(&cursor))
            more = ts_tree_cursor_goto_parent(&cursor);
    }
    ts_tree_cursor_delete(&cursor);
    return result;
}

#else // built without grammars

struct SyntaxTree::Data {};

bool SyntaxTree::supports(const QString &)
{
    return false;
}

SyntaxTree SyntaxTree::parse(const QString &, const QString &, const SyntaxTree &,
                             const std::stop_token &)
{
    return {};
}

QList<HighlightSpan> SyntaxTree::highlights(int, int) const
{
    return {};
}

std::optional<SyntaxSymbol> SyntaxTree::enclosingSymbol(int) const
{
    return std::nullopt;
}

QList<SyntaxSymbol> SyntaxTree::symbols() const
{
    return {};
}

#endif
