// tree-sitter itself, and the syntax layer in src/syntax. Without grammars only
// the fallback is tested.
#include "syntax/SyntaxService.h"
#include "syntax/SyntaxTree.h"

#include <QtTest>

#if defined(AIDITOR_TREE_SITTER_CPP) || defined(AIDITOR_TREE_SITTER_PYTHON)
#define HAS_GRAMMAR

#include <tree_sitter/api.h>

#include <atomic>
#include <cstdlib>
#include <memory>

extern "C" {
const TSLanguage *tree_sitter_cpp();
const TSLanguage *tree_sitter_python();
}
Q_DECLARE_OPAQUE_POINTER(const TSLanguage *)
#endif

using Kind = SyntaxSymbol::Kind;

namespace {

// The colored parts of source as "kind text".
QStringList colored(const SyntaxTree &tree, const QString &source, int start, int length)
{
    static const char *const kNames[TokenKindCount] = {
        "keyword", "builtin", "comment", "string", "number", "preprocessor", "function"};
    QStringList result;
    for (const HighlightSpan &span : tree.highlights(start, length)) {
        result +=
            QLatin1String(kNames[int(span.kind)]) + u' ' + source.mid(span.start, span.length);
    }
    return result;
}

const QString kCppSource = QStringLiteral(R"(#include <map>
// Größe 😀
template <typename T>
class Box : public Base { // a box
public:
    Box(int size) : m_size(size) {}
    virtual T *get(int i,  // index
                   int j) const = 0;
    void (*callback)(int);
    int m_size;
};

Box::operator bool() const
{
    QString text("no comment");
    struct Local {
        void run() { go(); }
    };
    return true;
}
)");

const QString kPythonSource = QStringLiteral(R"(import os

@register("box")
class Box(Base):
    """Größe 😀"""

    @property
    def size(self, unit="a:b",  # unit
             *rest) -> int:
        def inner():
            return len(rest)
        return inner()


async def main(): pass
)");

} // namespace

class TstTreeSitter : public QObject {
    Q_OBJECT

private slots:
    void missingGrammar_data();
    void missingGrammar();
#ifdef HAS_GRAMMAR
    void parsesSnippet_data();
    void parsesSnippet();
    void highlights_data();
    void highlights();
    void highlightsOnlyRange();
    void symbols_data();
    void symbols();
    void enclosingSymbol_data();
    void enclosingSymbol();
    void incrementalEqualsFull_data();
    void incrementalEqualsFull();
    void stoppedParseHasNoResult();
    void serviceParsesOnWorker();
    void serviceReportsOnlyLatestText();
    void serviceRunsOneJobAtATime();
    void serviceSwitchesLanguage();
    void serviceDeletedWhileParsing();
#endif
};

void TstTreeSitter::missingGrammar_data()
{
    QTest::addColumn<QString>("language");
    QTest::newRow("plain text") << "text";
    QTest::newRow("no such language") << "nonsense";
#ifndef AIDITOR_TREE_SITTER_CPP
    QTest::newRow("cpp") << "cpp";
#endif
#ifndef AIDITOR_TREE_SITTER_PYTHON
    QTest::newRow("python") << "python";
#endif
}

void TstTreeSitter::missingGrammar()
{
    QFETCH(QString, language);
    const QString source = QStringLiteral("int main() {}");
    QVERIFY(!SyntaxTree::supports(language));
    const SyntaxTree tree = SyntaxTree::parse(language, source);
    QVERIFY(tree.isNull());
    QVERIFY(tree.highlights(0, int(source.size())).isEmpty());
    QVERIFY(tree.symbols().isEmpty());
    QVERIFY(!tree.enclosingSymbol(11));

    SyntaxService service;
    const QSignalSpy parsed(&service, &SyntaxService::parsed);
    service.setDocument(language, source);
    service.edit(0, 3, QStringLiteral("void"));
    QVERIFY(!service.isPending());
    QVERIFY(service.tree().isNull());
    QCOMPARE(parsed.count(), 0);
}

#ifdef HAS_GRAMMAR
void TstTreeSitter::parsesSnippet_data()
{
    QTest::addColumn<const TSLanguage *>("language");
    QTest::addColumn<QByteArray>("source");
    QTest::addColumn<QStringList>("topLevel");
#ifdef AIDITOR_TREE_SITTER_CPP
    QTest::newRow("cpp") << tree_sitter_cpp()
                         << QByteArray("int main() { return f(R\"(// no)\"); } // yes\n")
                         << QStringList{"function_definition", "comment"};
#endif
#ifdef AIDITOR_TREE_SITTER_PYTHON
    QTest::newRow("python") << tree_sitter_python() << QByteArray("s = '# no'  # yes\n")
                            << QStringList{"expression_statement", "comment"};
#endif
}

void TstTreeSitter::parsesSnippet()
{
    QFETCH(const TSLanguage *, language);
    QFETCH(QByteArray, source);

    const std::unique_ptr<TSParser, decltype(&ts_parser_delete)> parser(ts_parser_new(),
                                                                        ts_parser_delete);
    // Fails when the library is too old or too new for the grammar.
    QVERIFY(ts_parser_set_language(parser.get(), language));
    const std::unique_ptr<TSTree, decltype(&ts_tree_delete)> tree(
        ts_parser_parse_string(parser.get(), nullptr, source.constData(), uint32_t(source.size())),
        ts_tree_delete);
    QVERIFY(tree);

    const TSNode root = ts_tree_root_node(tree.get());
    QVERIFY(!ts_node_has_error(root));
    QStringList topLevel;
    for (uint32_t i = 0; i < ts_node_named_child_count(root); ++i)
        topLevel += QString::fromUtf8(ts_node_type(ts_node_named_child(root, i)));
    QTEST(topLevel, "topLevel");
}

void TstTreeSitter::highlights_data()
{
    QTest::addColumn<QString>("language");
    QTest::addColumn<QString>("source");
    QTest::addColumn<QStringList>("expected");
#ifdef AIDITOR_TREE_SITTER_CPP
    QTest::newRow("cpp: comment signs in strings")
        << "cpp" << R"(f("// no", '"', R"x(/* no)x"); // "yes")"
        << QStringList{"function f", "string \"// no\"", "string '\"'", "string R\"x(/* no)x\"",
                       "comment // \"yes\""};
    QTest::newRow("cpp: code over several lines")
        << "cpp" << "/* a\n b */ static int x = 0x1F;"
        << QStringList{"comment /* a\n b */", "keyword static", "keyword int", "number 0x1F"};
    QTest::newRow("cpp: calls and types")
        << "cpp" << "Foo a = std::max(b.c(), d<int>(nullptr), static_cast<size_t>(1));"
        << QStringList{"builtin Foo",    "builtin std", "function max",    "function c",
                       "function d",     "keyword int", "keyword nullptr", "keyword static_cast",
                       "builtin size_t", "number 1"};
    QTest::newRow("cpp: preprocessor")
        << "cpp" << "#include <map>\n#define TWICE(x) x\n#pragma once\n"
        << QStringList{"preprocessor #include", "string <map>", "preprocessor #define",
                       "function TWICE", "preprocessor #pragma"};
    QTest::newRow("cpp: class") << "cpp" << "class A final {\npublic:\n~A() override = default; };"
                                << QStringList{"keyword class",  "builtin A",  "keyword final",
                                               "keyword public", "function A", "keyword override",
                                               "keyword default"};
#endif
#ifdef AIDITOR_TREE_SITTER_PYTHON
    QTest::newRow("python: comment signs in strings")
        << "python" << "s = '# no'  # 'yes'" << QStringList{"string '# no'", "comment # 'yes'"};
    QTest::newRow("python: code over several lines")
        << "python" << "\"\"\"a\nb\"\"\"\nx = 1.5"
        << QStringList{"string \"\"\"a\nb\"\"\"", "number 1.5"};
    QTest::newRow("python: expression in an f-string")
        << "python" << "f'a{len(x['k'])}b'"
        << QStringList{"string f'a", "builtin len", "string 'k'", "string b'"};
    QTest::newRow("python: calls and builtins")
        << "python" << "print(self.open(id=None), f(y))"
        << QStringList{"builtin print", "builtin self", "function open", "keyword None",
                       "function f"};
    QTest::newRow("python: definitions")
        << "python" << "@a.b(1)\nclass C:\n  async def d(x: T): return not x"
        << QStringList{"preprocessor @a.b", "number 1",    "keyword class", "builtin C",
                       "keyword async",     "keyword def", "function d",    "builtin T",
                       "keyword return",    "keyword not"};
    QTest::newRow("python: soft keyword as a name")
        << "python" << "match = 1" << QStringList{"number 1"};
#endif
}

void TstTreeSitter::highlights()
{
    QFETCH(QString, language);
    QFETCH(QString, source);
    const SyntaxTree tree = SyntaxTree::parse(language, source);
    QVERIFY(!tree.isNull());
    QTEST(colored(tree, source, 0, int(source.size())), "expected");
}

void TstTreeSitter::highlightsOnlyRange()
{
#ifndef AIDITOR_TREE_SITTER_PYTHON
    QSKIP("needs the Python grammar");
#endif
    const QString source = QStringLiteral("# 😀\ntext = 'abc'\nreturn 1\n");
    const SyntaxTree tree = SyntaxTree::parse(QStringLiteral("python"), source);
    const int inString = int(source.indexOf(u'b'));
    QCOMPARE(colored(tree, source, inString, 8), (QStringList{"string bc'", "keyword retu"}));
    QCOMPARE(tree.highlights(inString, 1),
             (QList<HighlightSpan>{{inString, 1, TokenKind::String}}));
    QVERIFY(tree.highlights(inString, 0).isEmpty());
    QVERIFY(tree.highlights(int(source.size()) + 5, 10).isEmpty());
    QCOMPARE(tree.highlights(-5, 1000), tree.highlights(0, int(source.size())));
}

void TstTreeSitter::symbols_data()
{
    QTest::addColumn<QString>("language");
    QTest::addColumn<QString>("source");
    QTest::addColumn<QList<Kind>>("kinds");
    QTest::addColumn<QStringList>("names");
    QTest::addColumn<QStringList>("signatures");
#ifdef AIDITOR_TREE_SITTER_CPP
    QTest::newRow("cpp") << "cpp" << kCppSource
                         << QList{Kind::Class, Kind::Function, Kind::Function, Kind::Function}
                         << QStringList{"Box", "Box", "get", "Box::operator bool"}
                         << QStringList{"template <typename T> class Box : public Base",
                                        "Box(int size)", "virtual T *get(int i, int j) const = 0",
                                        "Box::operator bool() const"};
    QTest::newRow("cpp: declarations")
        << "cpp"
        << "namespace n {\n#ifdef X\nstruct S;\nint &f(int);\n#endif\n}\n"
           "int x = g();\nint (*p)(int);\nunion U { int i; } u;\nvoid n::S::h() try {} catch (...) "
           "{}"
        << QList{Kind::Function, Kind::Class, Kind::Function} << QStringList{"f", "U", "n::S::h"}
        << QStringList{"int &f(int)", "union U", "void n::S::h()"};
#endif
#ifdef AIDITOR_TREE_SITTER_PYTHON
    QTest::newRow("python") << "python" << kPythonSource
                            << QList{Kind::Class, Kind::Function, Kind::Function}
                            << QStringList{"Box", "size", "main"}
                            << QStringList{"class Box(Base)",
                                           "def size(self, unit=\"a:b\", *rest) -> int",
                                           "async def main()"};
#endif
}

void TstTreeSitter::symbols()
{
    QFETCH(QString, language);
    QFETCH(QString, source);
    QList<Kind> kinds;
    QStringList names;
    QStringList signatures;
    for (const SyntaxSymbol &symbol : SyntaxTree::parse(language, source).symbols()) {
        kinds += symbol.kind;
        names += symbol.name;
        signatures += symbol.signature;
    }
    QTEST(names, "names");
    QTEST(signatures, "signatures");
    QTEST(kinds, "kinds");
}

void TstTreeSitter::enclosingSymbol_data()
{
    QTest::addColumn<QString>("language");
    QTest::addColumn<QString>("source");
    QTest::addColumn<QString>("before"); // the cursor is behind this text
    QTest::addColumn<QString>("name");   // empty: none
    QTest::addColumn<QString>("startsWith");
    QTest::addColumn<QString>("endsWith");
#ifdef AIDITOR_TREE_SITTER_CPP
    const auto cpp = [](const char *row, const char *before, const char *name,
                        const char *startsWith = "", const char *endsWith = "") {
        QTest::newRow(row) << "cpp" << kCppSource << before << name << startsWith << endsWith;
    };
    cpp("cpp: outside", "#inc", "");
    cpp("cpp: template line", "templ", "Box", "template <typename T>", "int m_size;\n};");
    cpp("cpp: constructor", "m_size(si", "Box", "Box(int size)", "{}");
    cpp("cpp: declaration", "virtual T", "Box", "template", "};");
    cpp("cpp: function", "QString text", "Box::operator bool", "Box::operator", "true;\n}");
    cpp("cpp: local class", "struct Lo", "Local", "struct Local", "    }");
    cpp("cpp: innermost", "go(", "run", "void run()", "go(); }");
#endif
#ifdef AIDITOR_TREE_SITTER_PYTHON
    const auto python = [](const char *row, const char *before, const char *name,
                           const char *startsWith = "", const char *endsWith = "") {
        QTest::newRow(row) << "python" << kPythonSource << before << name << startsWith << endsWith;
    };
    python("python: outside", "impo", "");
    python("python: decorator", "@regi", "Box", "@register", "return inner()");
    python("python: class", "Gr", "Box", "@register", "return inner()");
    python("python: function", "*re", "size", "@property", "return inner()");
    python("python: innermost", "len(", "inner", "def inner()", "len(rest)");
    python("python: end of the last line", "return len(rest)", "inner", "def inner()", "len(rest)");
    python("python: end of the text", "main(): pass", "main", "async def", "pass");
#endif
}

void TstTreeSitter::enclosingSymbol()
{
    QFETCH(QString, language);
    QFETCH(QString, source);
    QFETCH(QString, before);
    QFETCH(QString, name);
    QFETCH(QString, startsWith);
    QFETCH(QString, endsWith);
    QVERIFY(source.contains(before));
    const auto symbol = SyntaxTree::parse(language, source)
                            .enclosingSymbol(int(source.indexOf(before) + before.size()));
    QCOMPARE(symbol.has_value(), !name.isEmpty());
    if (!symbol)
        return;
    QCOMPARE(symbol->name, name);
    const QString text = source.mid(symbol->start, symbol->length);
    QVERIFY2(text.startsWith(startsWith) && text.endsWith(endsWith), qPrintable(text));
}

void TstTreeSitter::incrementalEqualsFull_data()
{
    QTest::addColumn<QString>("language");
    QTest::addColumn<QString>("source");
    QTest::addColumn<QString>("from");
    QTest::addColumn<QString>("to");
    const auto add = [](const QString &language, const QString &source, const char *name) {
        const auto row = [&](const char *edit, const QString &from, const QString &to) {
            QTest::addRow("%s: %s", name, edit) << language << source << from << to;
        };
        row("rename", "Box", "Crate");
        row("remove a line", "    return true;\n", "");
        row("emoji with the same first half", "😀", "😁");
        row("insert a line above", "Größe", "x\ny");
        row("replace everything", source, "int x;");
        row("from empty", "", source);
        row("to empty", source, "");
    };
#ifdef AIDITOR_TREE_SITTER_CPP
    add(QStringLiteral("cpp"), kCppSource, "cpp");
    QTest::newRow("cpp: open a comment") << "cpp" << kCppSource << "public:" << "/* public:";
    QTest::newRow("cpp: open a string") << "cpp" << kCppSource << "\"no" << "no";
#endif
#ifdef AIDITOR_TREE_SITTER_PYTHON
    add(QStringLiteral("python"), kPythonSource, "python");
    QTest::newRow("python: close a string early")
        << "python" << kPythonSource << "Größe" << "\"\"\"";
    QTest::newRow("python: indent") << "python" << kPythonSource << "        return inner()"
                                    << "            return inner()";
#endif
}

void TstTreeSitter::incrementalEqualsFull()
{
    QFETCH(QString, language);
    QFETCH(QString, source);
    QFETCH(QString, from);
    QFETCH(QString, to);
    const QString before = from.isEmpty() ? QString() : source;
    const QString after = from.isEmpty() ? to : QString(source).replace(from, to);

    const SyntaxTree previous = SyntaxTree::parse(language, before);
    const QList<HighlightSpan> previousSpans = previous.highlights(0, int(before.size()));
    const SyntaxTree incremental = SyntaxTree::parse(language, after, previous);
    const SyntaxTree full = SyntaxTree::parse(language, after);
    QVERIFY(!incremental.isNull());
    QCOMPARE(colored(incremental, after, 0, int(after.size())),
             colored(full, after, 0, int(after.size())));
    QCOMPARE(incremental.symbols(), full.symbols());
    // The previous tree still belongs to the previous text.
    QCOMPARE(previous.highlights(0, int(before.size())), previousSpans);
}

void TstTreeSitter::stoppedParseHasNoResult()
{
    std::stop_source stop;
    stop.request_stop();
    for (const QString &language : {QStringLiteral("cpp"), QStringLiteral("python")})
        QVERIFY(SyntaxTree::parse(language, QStringLiteral("x"), {}, stop.get_token()).isNull());
}

#ifdef AIDITOR_TREE_SITTER_CPP
const QString kTestLanguage = QStringLiteral("cpp");
#else
const QString kTestLanguage = QStringLiteral("python");
#endif

// Calls onAllocation, on the same thread, when tree-sitter allocates memory, which
// every parse does. Ends when the result is destroyed.
void (*onAllocation)() = nullptr;
[[nodiscard]] auto watchAllocations(void (*callback)())
{
    onAllocation = callback;
    ts_set_allocator(
        [](size_t size) {
            onAllocation();
            return std::malloc(size);
        },
        [](size_t count, size_t size) {
            onAllocation();
            return std::calloc(count, size);
        },
        [](void *memory, size_t size) {
            onAllocation();
            return std::realloc(memory, size);
        },
        std::free);
    return qScopeGuard([] { ts_set_allocator(nullptr, nullptr, nullptr, nullptr); });
}

std::atomic<int> mainThreadCalls = 0;
std::atomic<int> workerCalls = 0;
void countCall()
{
    const bool onMainThread = QThread::currentThread() == QCoreApplication::instance()->thread();
    ++(onMainThread ? mainThreadCalls : workerCalls);
}

void TstTreeSitter::serviceParsesOnWorker()
{
    SyntaxService service;
    QSignalSpy parsed(&service, &SyntaxService::parsed);
    service.setDocument(kTestLanguage, QStringLiteral("x = 1;"));
    // Watch from here on: checking for a grammar allocates, but does not parse.
    const auto restore = watchAllocations(countCall);
    QVERIFY(service.isPending());
    QVERIFY(service.tree().isNull());
    QVERIFY(parsed.wait());
    service.edit(4, 1, QStringLiteral("23"));
    QVERIFY(parsed.wait());
    QCOMPARE(mainThreadCalls.load(), 0);
    QVERIFY(workerCalls > 0);

    QVERIFY(!service.isPending());
    QCOMPARE(service.tree().highlights(0, 7), (QList<HighlightSpan>{{4, 2, TokenKind::Number}}));
}

void TstTreeSitter::serviceReportsOnlyLatestText()
{
    SyntaxService service;
    QSignalSpy parsed(&service, &SyntaxService::parsed);
    service.setDocument(kTestLanguage, QStringLiteral("x = 1;"));
    service.edit(4, 1, QStringLiteral("22"));
    service.edit(6, 0, QStringLiteral("2"));
    QVERIFY(parsed.wait());
    QVERIFY(!service.isPending());
    QCOMPARE(parsed.count(), 1);
    QCOMPARE(service.tree().highlights(0, 100), (QList<HighlightSpan>{{4, 3, TokenKind::Number}}));

    // A change while a parse runs: one worker, so a wrong result would come first.
    service.setDocument(kTestLanguage, QStringLiteral("x = 1;\n").repeated(20000));
    QCoreApplication::processEvents(); // starts the parse
    service.setDocument(kTestLanguage, QStringLiteral("y = 'z';"));
    QVERIFY(service.isPending());
    QVERIFY(parsed.wait());
    QCOMPARE(parsed.count(), 2);
    QCOMPARE(service.tree().highlights(0, 100), (QList<HighlightSpan>{{4, 3, TokenKind::String}}));
}

// All jobs use the same text, so none may start while a canceled parse still runs.
// Here the second one is due while the first is held: it must wait for its thread.
void TstTreeSitter::serviceRunsOneJobAtATime()
{
    static QSemaphore firstStarted;
    static QSemaphore firstMayGoOn;
    static std::atomic<bool> holdFirst;
    static QMutex mutex;
    static QSet<Qt::HANDLE> workers;
    holdFirst = true;
    workers.clear();
    const auto restore = watchAllocations([] {
        if (QThread::currentThread() == QCoreApplication::instance()->thread())
            return;
        {
            const QMutexLocker lock(&mutex);
            workers.insert(QThread::currentThreadId());
        }
        if (holdFirst.exchange(false)) {
            firstStarted.release();
            firstMayGoOn.acquire();
        }
    });

    SyntaxService service;
    QSignalSpy parsed(&service, &SyntaxService::parsed);
    service.setDocument(kTestLanguage, QStringLiteral("x = 1;"));
    QCoreApplication::processEvents(); // starts the parse
    firstStarted.acquire();
    service.setDocument(kTestLanguage, QStringLiteral("y = 'z';"));
    QCoreApplication::processEvents(); // the second parse is due
    firstMayGoOn.release();

    QVERIFY(parsed.wait());
    QCOMPARE(parsed.count(), 1);
    QCOMPARE(service.tree().highlights(0, 100), (QList<HighlightSpan>{{4, 3, TokenKind::String}}));
    const QMutexLocker lock(&mutex);
    QCOMPARE(workers.size(), 1);
}

void TstTreeSitter::serviceSwitchesLanguage()
{
    SyntaxService service;
    QSignalSpy parsed(&service, &SyntaxService::parsed);
    service.setDocument(kTestLanguage, QStringLiteral("x = 1;"));
    QVERIFY(parsed.wait());
    service.setDocument(QStringLiteral("text"), QStringLiteral("x = 1;"));
    QVERIFY(service.tree().isNull());
    QVERIFY(!service.isPending());
    service.setDocument(kTestLanguage, QStringLiteral("x = 1;"));
    QVERIFY(parsed.wait());
    QVERIFY(!service.tree().isNull());
}

void TstTreeSitter::serviceDeletedWhileParsing()
{
    auto service = std::make_unique<SyntaxService>();
    QSignalSpy parsed(service.get(), &SyntaxService::parsed);
    service->setDocument(kTestLanguage, QStringLiteral("x = 1;\n").repeated(20000));
    QCoreApplication::processEvents(); // starts the parse
    service.reset();
    QCoreApplication::processEvents();
    QCOMPARE(parsed.count(), 0);
}
#endif

QTEST_MAIN(TstTreeSitter)
#include "tst_treesitter.moc"
