#include "Language.h"

#include <QFileInfo>

namespace {

HighlightRule rule(const QString &pattern, TokenKind kind)
{
    return {QRegularExpression(pattern), kind};
}

HighlightRule words(const QStringList &list, TokenKind kind)
{
    return {QRegularExpression(QStringLiteral("\\b(?:%1)\\b").arg(list.join(QLatin1Char('|')))),
            kind};
}

// Rule order matters: later rules overwrite earlier ones, so comments go last.
const QString kCall = QStringLiteral(R"(\b[A-Za-z_]\w*(?=\s*\())");
const QString kNumber =
    QStringLiteral(R"(\b(?:0[xXbB][0-9a-fA-F']+|\d[\d']*(?:\.\d*)?(?:[eE][+-]?\d+)?[uUlLfF]*)\b)");
const QString kDoubleQuoted = QStringLiteral(R"("(?:[^"\\]|\\.)*")");
const QString kSingleQuoted = QStringLiteral(R"('(?:[^'\\]|\\.)*')");

Language cFamily(const QString &id, const QString &name, const QStringList &extensions,
                 const QStringList &keywords, const QStringList &builtins)
{
    Language lang;
    lang.id = id;
    lang.name = name;
    lang.extensions = extensions;
    lang.rules = {
        rule(kCall, TokenKind::Function),
        words(keywords, TokenKind::Keyword),
        words(builtins, TokenKind::Builtin),
        rule(kNumber, TokenKind::Number),
        rule(kDoubleQuoted, TokenKind::String),
        rule(kSingleQuoted, TokenKind::String),
        rule(QStringLiteral(R"(^\s*#\s*[a-zA-Z_]+)"), TokenKind::Preprocessor),
        rule(QStringLiteral("//[^\n]*"), TokenKind::Comment),
    };
    lang.blockRules = {
        {QStringLiteral("/*"), QStringLiteral("*/"), TokenKind::Comment},
    };
    lang.lineComment = QStringLiteral("//");
    return lang;
}

Language ecmaScript(const QString &id, const QString &name, const QStringList &extensions,
                    const QStringList &extraKeywords)
{
    const QStringList keywords =
        QStringList{
            QStringLiteral("async"),   QStringLiteral("await"),      QStringLiteral("break"),
            QStringLiteral("case"),    QStringLiteral("catch"),      QStringLiteral("class"),
            QStringLiteral("const"),   QStringLiteral("continue"),   QStringLiteral("debugger"),
            QStringLiteral("default"), QStringLiteral("delete"),     QStringLiteral("do"),
            QStringLiteral("else"),    QStringLiteral("export"),     QStringLiteral("extends"),
            QStringLiteral("finally"), QStringLiteral("for"),        QStringLiteral("function"),
            QStringLiteral("get"),     QStringLiteral("if"),         QStringLiteral("import"),
            QStringLiteral("in"),      QStringLiteral("instanceof"), QStringLiteral("let"),
            QStringLiteral("new"),     QStringLiteral("of"),         QStringLiteral("return"),
            QStringLiteral("set"),     QStringLiteral("static"),     QStringLiteral("super"),
            QStringLiteral("switch"),  QStringLiteral("this"),       QStringLiteral("throw"),
            QStringLiteral("try"),     QStringLiteral("typeof"),     QStringLiteral("var"),
            QStringLiteral("void"),    QStringLiteral("while"),      QStringLiteral("with"),
            QStringLiteral("yield"),
        } +
        extraKeywords;

    Language lang;
    lang.id = id;
    lang.name = name;
    lang.extensions = extensions;
    lang.rules = {
        rule(kCall, TokenKind::Function),
        words(keywords, TokenKind::Keyword),
        words(
            {QStringLiteral("true"),      QStringLiteral("false"),      QStringLiteral("null"),
             QStringLiteral("undefined"), QStringLiteral("NaN"),        QStringLiteral("Infinity"),
             QStringLiteral("arguments"), QStringLiteral("globalThis"), QStringLiteral("console"),
             QStringLiteral("Math"),      QStringLiteral("JSON"),       QStringLiteral("Object"),
             QStringLiteral("Array"),     QStringLiteral("String"),     QStringLiteral("Number"),
             QStringLiteral("Boolean"),   QStringLiteral("Symbol"),     QStringLiteral("BigInt"),
             QStringLiteral("Promise"),   QStringLiteral("Map"),        QStringLiteral("Set"),
             QStringLiteral("RegExp"),    QStringLiteral("Error"),      QStringLiteral("Date"),
             QStringLiteral("document"),  QStringLiteral("window"),     QStringLiteral("fetch")},
            TokenKind::Builtin),
        rule(kNumber, TokenKind::Number),
        rule(kDoubleQuoted, TokenKind::String),
        rule(kSingleQuoted, TokenKind::String),
        rule(QStringLiteral("//[^\n]*"), TokenKind::Comment),
    };
    lang.blockRules = {
        {QStringLiteral("/*"), QStringLiteral("*/"), TokenKind::Comment},
        {QStringLiteral("`"), QStringLiteral("`"), TokenKind::String},
    };
    lang.lineComment = QStringLiteral("//");
    return lang;
}

} // namespace

const LanguageRegistry &LanguageRegistry::instance()
{
    static const LanguageRegistry registry;
    return registry;
}

LanguageRegistry::LanguageRegistry()
{
    Language plain;
    plain.id = QStringLiteral("text");
    plain.name = QStringLiteral("Plain Text");
    plain.extensions = {QStringLiteral("txt"), QStringLiteral("log")};
    m_languages.append(plain);

    m_languages.append(cFamily(
        QStringLiteral("c"), QStringLiteral("C"), {QStringLiteral("c")},
        {QStringLiteral("auto"),           QStringLiteral("break"),
         QStringLiteral("case"),           QStringLiteral("char"),
         QStringLiteral("const"),          QStringLiteral("continue"),
         QStringLiteral("default"),        QStringLiteral("do"),
         QStringLiteral("double"),         QStringLiteral("else"),
         QStringLiteral("enum"),           QStringLiteral("extern"),
         QStringLiteral("float"),          QStringLiteral("for"),
         QStringLiteral("goto"),           QStringLiteral("if"),
         QStringLiteral("inline"),         QStringLiteral("int"),
         QStringLiteral("long"),           QStringLiteral("register"),
         QStringLiteral("restrict"),       QStringLiteral("return"),
         QStringLiteral("short"),          QStringLiteral("signed"),
         QStringLiteral("sizeof"),         QStringLiteral("static"),
         QStringLiteral("struct"),         QStringLiteral("switch"),
         QStringLiteral("typedef"),        QStringLiteral("union"),
         QStringLiteral("unsigned"),       QStringLiteral("void"),
         QStringLiteral("volatile"),       QStringLiteral("while"),
         QStringLiteral("_Atomic"),        QStringLiteral("_Bool"),
         QStringLiteral("_Generic"),       QStringLiteral("_Noreturn"),
         QStringLiteral("_Static_assert"), QStringLiteral("_Thread_local")},
        {QStringLiteral("NULL"), QStringLiteral("true"), QStringLiteral("false"),
         QStringLiteral("bool"), QStringLiteral("size_t"), QStringLiteral("ptrdiff_t"),
         QStringLiteral("FILE"), QStringLiteral("int8_t"), QStringLiteral("int16_t"),
         QStringLiteral("int32_t"), QStringLiteral("int64_t"), QStringLiteral("uint8_t"),
         QStringLiteral("uint16_t"), QStringLiteral("uint32_t"), QStringLiteral("uint64_t")}));

    m_languages.append(cFamily(QStringLiteral("cpp"), QStringLiteral("C++"),
                               {QStringLiteral("cpp"), QStringLiteral("cxx"), QStringLiteral("cc"),
                                QStringLiteral("hpp"), QStringLiteral("hxx"), QStringLiteral("hh"),
                                QStringLiteral("h"), QStringLiteral("ipp"), QStringLiteral("tpp")},
                               {QStringLiteral("alignas"),
                                QStringLiteral("alignof"),
                                QStringLiteral("auto"),
                                QStringLiteral("bool"),
                                QStringLiteral("break"),
                                QStringLiteral("case"),
                                QStringLiteral("catch"),
                                QStringLiteral("char"),
                                QStringLiteral("char8_t"),
                                QStringLiteral("char16_t"),
                                QStringLiteral("char32_t"),
                                QStringLiteral("class"),
                                QStringLiteral("concept"),
                                QStringLiteral("const"),
                                QStringLiteral("consteval"),
                                QStringLiteral("constexpr"),
                                QStringLiteral("constinit"),
                                QStringLiteral("const_cast"),
                                QStringLiteral("continue"),
                                QStringLiteral("co_await"),
                                QStringLiteral("co_return"),
                                QStringLiteral("co_yield"),
                                QStringLiteral("decltype"),
                                QStringLiteral("default"),
                                QStringLiteral("delete"),
                                QStringLiteral("do"),
                                QStringLiteral("double"),
                                QStringLiteral("dynamic_cast"),
                                QStringLiteral("else"),
                                QStringLiteral("enum"),
                                QStringLiteral("explicit"),
                                QStringLiteral("export"),
                                QStringLiteral("extern"),
                                QStringLiteral("final"),
                                QStringLiteral("float"),
                                QStringLiteral("for"),
                                QStringLiteral("friend"),
                                QStringLiteral("goto"),
                                QStringLiteral("if"),
                                QStringLiteral("inline"),
                                QStringLiteral("int"),
                                QStringLiteral("long"),
                                QStringLiteral("mutable"),
                                QStringLiteral("namespace"),
                                QStringLiteral("new"),
                                QStringLiteral("noexcept"),
                                QStringLiteral("nullptr"),
                                QStringLiteral("operator"),
                                QStringLiteral("override"),
                                QStringLiteral("private"),
                                QStringLiteral("protected"),
                                QStringLiteral("public"),
                                QStringLiteral("register"),
                                QStringLiteral("reinterpret_cast"),
                                QStringLiteral("requires"),
                                QStringLiteral("return"),
                                QStringLiteral("short"),
                                QStringLiteral("signed"),
                                QStringLiteral("sizeof"),
                                QStringLiteral("static"),
                                QStringLiteral("static_assert"),
                                QStringLiteral("static_cast"),
                                QStringLiteral("struct"),
                                QStringLiteral("switch"),
                                QStringLiteral("template"),
                                QStringLiteral("this"),
                                QStringLiteral("thread_local"),
                                QStringLiteral("throw"),
                                QStringLiteral("try"),
                                QStringLiteral("typedef"),
                                QStringLiteral("typeid"),
                                QStringLiteral("typename"),
                                QStringLiteral("union"),
                                QStringLiteral("unsigned"),
                                QStringLiteral("using"),
                                QStringLiteral("virtual"),
                                QStringLiteral("void"),
                                QStringLiteral("volatile"),
                                QStringLiteral("wchar_t"),
                                QStringLiteral("while")},
                               {QStringLiteral("true"),       QStringLiteral("false"),
                                QStringLiteral("std"),        QStringLiteral("size_t"),
                                QStringLiteral("string"),     QStringLiteral("wstring"),
                                QStringLiteral("vector"),     QStringLiteral("map"),
                                QStringLiteral("set"),        QStringLiteral("unordered_map"),
                                QStringLiteral("unique_ptr"), QStringLiteral("shared_ptr"),
                                QStringLiteral("weak_ptr"),   QStringLiteral("optional"),
                                QStringLiteral("variant"),    QStringLiteral("int8_t"),
                                QStringLiteral("int16_t"),    QStringLiteral("int32_t"),
                                QStringLiteral("int64_t"),    QStringLiteral("uint8_t"),
                                QStringLiteral("uint16_t"),   QStringLiteral("uint32_t"),
                                QStringLiteral("uint64_t")}));

    {
        Language python;
        python.id = QStringLiteral("python");
        python.name = QStringLiteral("Python");
        python.extensions = {QStringLiteral("py"), QStringLiteral("pyw"), QStringLiteral("pyi")};
        python.rules = {
            rule(kCall, TokenKind::Function),
            words({QStringLiteral("False"),    QStringLiteral("None"),   QStringLiteral("True"),
                   QStringLiteral("and"),      QStringLiteral("as"),     QStringLiteral("assert"),
                   QStringLiteral("async"),    QStringLiteral("await"),  QStringLiteral("break"),
                   QStringLiteral("case"),     QStringLiteral("class"),  QStringLiteral("continue"),
                   QStringLiteral("def"),      QStringLiteral("del"),    QStringLiteral("elif"),
                   QStringLiteral("else"),     QStringLiteral("except"), QStringLiteral("finally"),
                   QStringLiteral("for"),      QStringLiteral("from"),   QStringLiteral("global"),
                   QStringLiteral("if"),       QStringLiteral("import"), QStringLiteral("in"),
                   QStringLiteral("is"),       QStringLiteral("lambda"), QStringLiteral("match"),
                   QStringLiteral("nonlocal"), QStringLiteral("not"),    QStringLiteral("or"),
                   QStringLiteral("pass"),     QStringLiteral("raise"),  QStringLiteral("return"),
                   QStringLiteral("try"),      QStringLiteral("while"),  QStringLiteral("with"),
                   QStringLiteral("yield")},
                  TokenKind::Keyword),
            words({QStringLiteral("abs"),          QStringLiteral("all"),
                   QStringLiteral("any"),          QStringLiteral("bool"),
                   QStringLiteral("bytes"),        QStringLiteral("callable"),
                   QStringLiteral("chr"),          QStringLiteral("cls"),
                   QStringLiteral("dict"),         QStringLiteral("dir"),
                   QStringLiteral("enumerate"),    QStringLiteral("filter"),
                   QStringLiteral("float"),        QStringLiteral("format"),
                   QStringLiteral("frozenset"),    QStringLiteral("getattr"),
                   QStringLiteral("hasattr"),      QStringLiteral("hash"),
                   QStringLiteral("id"),           QStringLiteral("input"),
                   QStringLiteral("int"),          QStringLiteral("isinstance"),
                   QStringLiteral("issubclass"),   QStringLiteral("iter"),
                   QStringLiteral("len"),          QStringLiteral("list"),
                   QStringLiteral("map"),          QStringLiteral("max"),
                   QStringLiteral("min"),          QStringLiteral("next"),
                   QStringLiteral("object"),       QStringLiteral("open"),
                   QStringLiteral("ord"),          QStringLiteral("print"),
                   QStringLiteral("property"),     QStringLiteral("range"),
                   QStringLiteral("repr"),         QStringLiteral("reversed"),
                   QStringLiteral("round"),        QStringLiteral("self"),
                   QStringLiteral("set"),          QStringLiteral("setattr"),
                   QStringLiteral("slice"),        QStringLiteral("sorted"),
                   QStringLiteral("staticmethod"), QStringLiteral("str"),
                   QStringLiteral("sum"),          QStringLiteral("super"),
                   QStringLiteral("tuple"),        QStringLiteral("type"),
                   QStringLiteral("vars"),         QStringLiteral("zip")},
                  TokenKind::Builtin),
            rule(QStringLiteral(R"(@\w[\w.]*)"), TokenKind::Preprocessor),
            rule(kNumber, TokenKind::Number),
            rule(kDoubleQuoted, TokenKind::String),
            rule(kSingleQuoted, TokenKind::String),
            rule(QStringLiteral("#[^\n]*"), TokenKind::Comment),
        };
        python.blockRules = {
            {QStringLiteral("\"\"\""), QStringLiteral("\"\"\""), TokenKind::String},
            {QStringLiteral("'''"), QStringLiteral("'''"), TokenKind::String},
        };
        python.lineComment = QStringLiteral("#");
        m_languages.append(python);
    }

    m_languages.append(ecmaScript(
        QStringLiteral("javascript"), QStringLiteral("JavaScript"),
        {QStringLiteral("js"), QStringLiteral("mjs"), QStringLiteral("cjs"), QStringLiteral("jsx")},
        {}));

    m_languages.append(ecmaScript(
        QStringLiteral("typescript"), QStringLiteral("TypeScript"),
        {QStringLiteral("ts"), QStringLiteral("tsx"), QStringLiteral("mts"), QStringLiteral("cts")},
        {QStringLiteral("abstract"),  QStringLiteral("any"),        QStringLiteral("asserts"),
         QStringLiteral("bigint"),    QStringLiteral("boolean"),    QStringLiteral("declare"),
         QStringLiteral("enum"),      QStringLiteral("implements"), QStringLiteral("infer"),
         QStringLiteral("interface"), QStringLiteral("is"),         QStringLiteral("keyof"),
         QStringLiteral("module"),    QStringLiteral("namespace"),  QStringLiteral("never"),
         QStringLiteral("number"),    QStringLiteral("object"),     QStringLiteral("out"),
         QStringLiteral("override"),  QStringLiteral("private"),    QStringLiteral("protected"),
         QStringLiteral("public"),    QStringLiteral("readonly"),   QStringLiteral("satisfies"),
         QStringLiteral("string"),    QStringLiteral("symbol"),     QStringLiteral("type"),
         QStringLiteral("unknown")}));

    {
        Language json;
        json.id = QStringLiteral("json");
        json.name = QStringLiteral("JSON");
        json.extensions = {QStringLiteral("json"), QStringLiteral("jsonc")};
        json.rules = {
            words({QStringLiteral("true"), QStringLiteral("false"), QStringLiteral("null")},
                  TokenKind::Keyword),
            rule(QStringLiteral(R"(-?\b\d+(?:\.\d+)?(?:[eE][+-]?\d+)?\b)"), TokenKind::Number),
            rule(kDoubleQuoted, TokenKind::String),
            // Object keys overwrite the generic string format.
            rule(QStringLiteral(R"("(?:[^"\\]|\\.)*"(?=\s*:))"), TokenKind::Builtin),
        };
        // jsonc block comments only. A single-line // rule has no string
        // masking (unlike block rules, which are masked inside strings), so it
        // would paint the tail of any JSON string containing "//" — far more
        // common than jsonc line comments. Line-comment support waits for the
        // tree-sitter highlighter (ROADMAP v0.5).
        json.blockRules = {
            {QStringLiteral("/*"), QStringLiteral("*/"), TokenKind::Comment},
        };
        m_languages.append(json);
    }

    {
        Language cmake;
        cmake.id = QStringLiteral("cmake");
        cmake.name = QStringLiteral("CMake");
        cmake.extensions = {QStringLiteral("cmake")};
        cmake.fileNames = {QStringLiteral("CMakeLists.txt")};
        cmake.rules = {
            rule(QStringLiteral(R"(^\s*[A-Za-z_]\w*(?=\s*\())"), TokenKind::Function),
            rule(QStringLiteral(R"(\b[A-Z_]{2,}\b)"), TokenKind::Keyword),
            rule(QStringLiteral(R"(\$\{[^}]+\})"), TokenKind::Builtin),
            rule(kNumber, TokenKind::Number),
            rule(kDoubleQuoted, TokenKind::String),
            rule(QStringLiteral("#[^\n]*"), TokenKind::Comment),
        };
        cmake.lineComment = QStringLiteral("#");
        m_languages.append(cmake);
    }

    {
        Language markdown;
        markdown.id = QStringLiteral("markdown");
        markdown.name = QStringLiteral("Markdown");
        markdown.extensions = {QStringLiteral("md"), QStringLiteral("markdown")};
        markdown.rules = {
            rule(QStringLiteral(R"(^ {0,3}>.*)"), TokenKind::Comment), // quote
            rule(QStringLiteral(R"(^\s*(?:[-*+]|\d{1,9}[.)])(?=\s))"), TokenKind::Preprocessor),
            // *em* and _em_, not snake_case or a list marker
            rule(QStringLiteral(R"((?<![\w*])\*(?![\s*])(?:[^*]*?[^\s*])?\*(?![\w*]))"),
                 TokenKind::Builtin),
            rule(QStringLiteral(R"((?<!\w)_(?![\s_])(?:[^_]*?[^\s_])?_(?!\w))"),
                 TokenKind::Builtin),
            rule(QStringLiteral(R"(\*\*(?![\s*])(?:.*?[^\s*])?\*\*|__(?![\s_])(?:.*?[^\s_])?__)"),
                 TokenKind::Keyword),
            rule(QStringLiteral(R"(^ {0,3}#{1,6}(?:\s.*)?$)"), TokenKind::Keyword),
            rule(QStringLiteral(R"(^ {0,3}(?:=+|-{2,})\s*$)"), TokenKind::Keyword), // underline
            rule(QStringLiteral(R"(!?\[[^\]]*\](?:\([^)]*\)|\[[^\]]*\])|^ {0,3}\[[^\]]+\]:.*)"),
                 TokenKind::Function),
            rule(QStringLiteral(R"(<(?:https?|mailto):[^>\s]+>)"), TokenKind::Function),
            rule(QStringLiteral(R"((`+)(?!`).*?(?<!`)\1(?!`))"), TokenKind::String),
        };
        // Fenced code spans lines; it is shown as code, nothing inside is colored.
        markdown.blockRules = {
            {QStringLiteral("```"), QStringLiteral("```"), TokenKind::String},
            {QStringLiteral("~~~"), QStringLiteral("~~~"), TokenKind::String},
            {QStringLiteral("<!--"), QStringLiteral("-->"), TokenKind::Comment},
        };
        m_languages.append(markdown); // no line comment
    }

    {
        // A value: after "key: ", "- ", "[", "," or "{", up to the end, a comment or ",]}".
        const QString value = QStringLiteral(R"((?:^\s*|[:\-]\s+|[\[{,]\s*)\K(?:%1))"
                                             R"((?=\s*$|\s*[,\]}]|\s+#))");
        // A quoted string starts the line or follows a space, ":", "[", "{" or ",".
        const QString quoted =
            QStringLiteral(R"((?<![^\s\[{,:])(?:"(?:[^"\\]|\\.)*"|'(?:[^']|'')*'))");

        Language yaml;
        yaml.id = QStringLiteral("yaml");
        yaml.name = QStringLiteral("YAML");
        yaml.extensions = {QStringLiteral("yml"), QStringLiteral("yaml")};
        yaml.rules = {
            rule(value.arg(QStringLiteral("true|True|TRUE|false|False|FALSE|null|Null|NULL|~")),
                 TokenKind::Keyword),
            rule(value.arg(QStringLiteral(R"([-+]?(?:0x[0-9a-fA-F]+|0o[0-7]+|)"
                                          R"(\d+(?:\.\d*)?(?:[eE][-+]?\d+)?|\.\d+|)"
                                          R"(\.(?:inf|Inf|INF|nan|NaN|NAN)))")),
                 TokenKind::Number),
            rule(quoted, TokenKind::String),
            // The key before ": ", after list dashes, an anchor or a tag.
            rule(QStringLiteral(R"(^\s*(?:-\s+)*(?:[&!]\S*\s+)*\K)"
                                R"((?:"(?:[^"\\]|\\.)*"|'(?:[^']|'')*'|)"
                                R"([^\s#'"&*!|>%@`\[\]{},][^#]*?)(?=\s*:(?:\s|$)))"),
                 TokenKind::Builtin),
            rule(QStringLiteral(R"((?<![^\s\[{,:])(?:[&*][^\s\[\]{},]+|![^\s\[\]{},]*))"),
                 TokenKind::Preprocessor), // anchor, alias, tag
            rule(QStringLiteral(R"(^%.*)"), TokenKind::Preprocessor), // directive
            rule(QStringLiteral(R"(^(?:---|\.\.\.)(?=\s|$))"), TokenKind::Keyword),
            // "#" after a space or at the start, not inside a quoted string.
            rule(QStringLiteral(R"(^(?:(?>%1|[^#]|(?<=\S)#))*?(?<!\S)\K#.*)").arg(quoted),
                 TokenKind::Comment),
        };
        yaml.lineComment = QStringLiteral("#");
        m_languages.append(yaml);
    }

    {
        Language html;
        html.id = QStringLiteral("html");
        html.name = QStringLiteral("HTML");
        html.extensions = {QStringLiteral("html"), QStringLiteral("htm")};
        html.rules = {
            rule(QStringLiteral(R"(</?[A-Za-z][\w:-]*)"), TokenKind::Keyword),
            // Only names and values with "=": a bare word may be text.
            rule(QStringLiteral(R"((?<!\S)[A-Za-z_:@][\w:.-]*(?=\s*=))"), TokenKind::Builtin),
            rule(QStringLiteral(R"(=\s*\K(?:"[^"]*"|'[^']*'|[^\s"'=<>`]+))"), TokenKind::String),
            rule(QStringLiteral(R"(&(?:#\d+|#[xX][0-9a-fA-F]+|[A-Za-z]\w*);)"), TokenKind::Number),
            rule(QStringLiteral(R"((?i)<!DOCTYPE[^>]*>)"), TokenKind::Preprocessor),
        };
        html.blockRules = {
            {QStringLiteral("<!--"), QStringLiteral("-->"), TokenKind::Comment},
        };
        m_languages.append(html); // only block comments: no line comment marker
    }

    {
        Language css;
        css.id = QStringLiteral("css");
        css.name = QStringLiteral("CSS");
        css.extensions = {QStringLiteral("css")};
        css.rules = {
            rule(QStringLiteral(R"((?<![\w#.-])[-+]?(?:\d+(?:\.\d+)?|\.\d+)(?:%|[A-Za-z]+)?)"),
                 TokenKind::Number),
            rule(QStringLiteral(R"((?<![\w&])#[0-9a-fA-F]{3,8}\b)"), TokenKind::Number),
            rule(kDoubleQuoted, TokenKind::String),
            rule(kSingleQuoted, TokenKind::String),
            // A property starts the line or follows "{" or ";", and its value
            // ends the line or comes before ";" or "}", so "a:hover {" is none.
            rule(QStringLiteral(R"((?:^|[{;])\s*\K-?[A-Za-z][\w-]*(?=\s*:[^{]*(?:;|\}|$)))"),
                 TokenKind::Builtin),
            // The selector: what comes before "{" on a line, but not an at-rule.
            rule(QStringLiteral(R"(^(?!\s*@)\s*\K[^\s{};][^{};]*?(?=\s*\{))"),
                 TokenKind::Function),
            rule(QStringLiteral(R"(@[\w-]+|!\s*important\b)"), TokenKind::Keyword),
        };
        css.blockRules = {
            {QStringLiteral("/*"), QStringLiteral("*/"), TokenKind::Comment},
        };
        m_languages.append(css); // only block comments: no line comment marker
    }

    {
        // Strings, chars, lifetimes and comments may contain each other's
        // markers. Each of their rules skips the others with (*SKIP)(*F).
        const QString str = QStringLiteral(R"re((?:\b[bc]?r(?<hashes>#*)".*?"\k<hashes>)re"
                                           R"re(|(?:\b[bc])?"(?:[^"\\]|\\.)*"))re");
        const QString chr = QStringLiteral(R"re((?:\bb)?'(?:\\(?:u\{[0-9a-fA-F_]{1,8}\}|)re"
                                           R"re(x[0-9a-fA-F]{2}|.)|[^'\\])')re");
        const QString lifetime = QStringLiteral(R"('[A-Za-z_]\w*+(?!'))");
        const QString lineComment = QStringLiteral("//.*");
        const QString blockComment = QStringLiteral(R"(/\*.*?\*/)");
        const auto skipping = [](const QStringList &skip, const QString &match) {
            return QStringLiteral("(?:%1)(*SKIP)(*F)|%2")
                .arg(skip.join(QLatin1Char('|')), match);
        };

        Language rust;
        rust.id = QStringLiteral("rust");
        rust.name = QStringLiteral("Rust");
        rust.extensions = {QStringLiteral("rs")};
        rust.rules = {
            rule(kCall, TokenKind::Function),
            rule(QStringLiteral(R"(\b[A-Za-z_]\w*!(?=\s*[(\[{]))"), TokenKind::Function), // macro
            words({QStringLiteral("as"),     QStringLiteral("async"),  QStringLiteral("await"),
                   QStringLiteral("break"),  QStringLiteral("const"),  QStringLiteral("continue"),
                   QStringLiteral("crate"),  QStringLiteral("dyn"),    QStringLiteral("else"),
                   QStringLiteral("enum"),   QStringLiteral("extern"), QStringLiteral("false"),
                   QStringLiteral("fn"),     QStringLiteral("for"),    QStringLiteral("if"),
                   QStringLiteral("impl"),   QStringLiteral("in"),     QStringLiteral("let"),
                   QStringLiteral("loop"),   QStringLiteral("match"),  QStringLiteral("mod"),
                   QStringLiteral("move"),   QStringLiteral("mut"),    QStringLiteral("pub"),
                   QStringLiteral("ref"),    QStringLiteral("return"), QStringLiteral("self"),
                   QStringLiteral("Self"),   QStringLiteral("static"), QStringLiteral("struct"),
                   QStringLiteral("super"),  QStringLiteral("trait"),  QStringLiteral("true"),
                   QStringLiteral("type"),   QStringLiteral("union"),  QStringLiteral("unsafe"),
                   QStringLiteral("use"),    QStringLiteral("where"),  QStringLiteral("while"),
                   QStringLiteral("yield")},
                  TokenKind::Keyword),
            words({QStringLiteral("bool"),   QStringLiteral("char"),   QStringLiteral("str"),
                   QStringLiteral("i8"),     QStringLiteral("i16"),    QStringLiteral("i32"),
                   QStringLiteral("i64"),    QStringLiteral("i128"),   QStringLiteral("isize"),
                   QStringLiteral("u8"),     QStringLiteral("u16"),    QStringLiteral("u32"),
                   QStringLiteral("u64"),    QStringLiteral("u128"),   QStringLiteral("usize"),
                   QStringLiteral("f32"),    QStringLiteral("f64"),    QStringLiteral("String"),
                   QStringLiteral("Vec"),    QStringLiteral("Box"),    QStringLiteral("Option"),
                   QStringLiteral("Result"), QStringLiteral("Some"),   QStringLiteral("None"),
                   QStringLiteral("Ok"),     QStringLiteral("Err")},
                  TokenKind::Builtin),
            rule(QStringLiteral(R"(\b(?:0x[0-9a-fA-F_]+|0o[0-7_]+|0b[01_]+|)"
                                R"(\d[\d_]*(?:\.\d[\d_]*)?(?:[eE][+-]?[\d_]+)?))"
                                R"((?:[iu](?:8|16|32|64|128|size)|f32|f64)?\b)"),
                 TokenKind::Number),
            // #[...] and #![...], up to the first "]" outside a string or the line end.
            rule(QStringLiteral(R"(#!?\[(?:[^\]"]|"(?:[^"\\]|\\.)*")*(?:\]|$))"),
                 TokenKind::Preprocessor),
            rule(skipping({str, chr, lineComment, blockComment}, lifetime), TokenKind::Builtin),
            rule(skipping({str, lineComment, blockComment}, chr), TokenKind::String),
            rule(skipping({chr, lineComment, blockComment}, str), TokenKind::String),
            rule(skipping({str, chr, blockComment}, lineComment), TokenKind::Comment),
        };
        // Raw strings with one or two "#" may span lines. A nested /* */ ends
        // at its first "*/": the state between lines has no depth.
        rust.blockRules = {
            {QStringLiteral("/*"), QStringLiteral("*/"), TokenKind::Comment},
            {QStringLiteral("r#\""), QStringLiteral("\"#"), TokenKind::String},
            {QStringLiteral("r##\""), QStringLiteral("\"##"), TokenKind::String},
        };
        rust.lineComment = QStringLiteral("//");
        m_languages.append(rust);
    }
}

const Language *LanguageRegistry::byId(const QString &id) const
{
    for (const Language &lang : m_languages) {
        if (lang.id == id)
            return &lang;
    }
    return nullptr;
}

const Language *LanguageRegistry::forFile(const QString &path) const
{
    const QFileInfo info(path);
    const QString fileName = info.fileName();
    for (const Language &lang : m_languages) {
        if (lang.fileNames.contains(fileName))
            return &lang;
    }
    const QString ext = info.suffix().toLower();
    for (const Language &lang : m_languages) {
        if (lang.extensions.contains(ext))
            return &lang;
    }
    return plainText();
}

const Language *LanguageRegistry::plainText() const
{
    return &m_languages.first();
}
