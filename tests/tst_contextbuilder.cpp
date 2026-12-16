// What a run sends about the open file: the budget, what is left out first, the
// local checks, and what is left without a language server or a grammar.
// Expected values come from docs/features/ai-actions.md, "Context within a budget".
#include <QtTest>

#include <QJsonArray>
#include <QTemporaryDir>

#include <memory>
#include <optional>

#include "ai/ActionRegistry.h"
#include "ai/ContextBuilder.h"
#include "lsp/LspClient.h"

namespace {

using Severity = LspDiagnostic::Severity;

const QString kCpp = QStringLiteral("cpp");

// Line 1 is "int v1;". Lines 81 to 120 are the function work(), and the cursor
// is in line 100.
constexpr int kLineCount = 200;
constexpr int kScopeFirst = 81;
constexpr int kScopeLast = 120;
constexpr int kCursorLine = 100;

QString lineText(int line)
{
    if (line == kScopeFirst)
        return QStringLiteral("void work() {");
    if (line == kScopeLast)
        return QStringLiteral("}");
    return QStringLiteral("int v%1;").arg(line);
}

QString sampleText()
{
    QString text;
    for (int line = 1; line <= kLineCount; ++line)
        text += lineText(line) + u'\n';
    return text;
}

qsizetype startOfLine(const QString &text, int line)
{
    qsizetype position = 0;
    while (--line > 0)
        position = text.indexOf(u'\n', position) + 1;
    return position;
}

LspRange inLine(int line)
{
    return {{line - 1, 4}, {line - 1, 6}};
}

int bytesOf(const QJsonArray &items)
{
    qsizetype bytes = 0;
    for (const QJsonValue &item : items)
        bytes += item["text"].toString().toUtf8().size();
    return int(bytes);
}

QStringList kindsOf(const QJsonArray &items)
{
    QStringList kinds;
    for (const QJsonValue &item : items)
        kinds << item["kind"].toString();
    return kinds;
}

// The text without its frame; empty if there is no such item.
QString contentOf(const QJsonArray &items, const QString &kind)
{
    for (const QJsonValue &item : items) {
        if (item["kind"].toString() == kind)
            return item["text"].toString().section(u'\n', 1, -2);
    }
    return {};
}

// The first and the last line of the code.
std::pair<int, int> codeLines(const QJsonArray &items)
{
    for (const QJsonValue &item : items) {
        if (item["id"].toString() == "ctx-1")
            return {item["lines"][0].toInt(), item["lines"][1].toInt()};
    }
    return {0, 0};
}

} // namespace

class TstContextBuilder : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();

    void choosesPartsByRule();
    void selectedLinesAreNotRepeated();
    void partlySelectedLinesAreShown();
    void fileIsTheSubjectWithoutSelection();
    void onlyTheSelectionIfTheActionSaysSo();

    void neverExceedsTheBudget_data();
    void neverExceedsTheBudget();
    void isDeterministic();
    void leavesOutInOrder();
    void listsHaveTheirOwnLimit();

    void worksWithMissingParts_data();
    void worksWithMissingParts();

    void localChecks_data();
    void localChecks();
    void chatIsSentWithoutAnUnsuitableFile();

    void packageUsesTheContext();
    void contentCannotLeaveItsFrame();

    void requestWithoutServer_data();
    void requestWithoutServer();
    void requestReportsTheProblem();
    void requestUsesTheServer();
    void requestDoesNotWaitForASilentServer();
    void deletedBuilderDropsRequests();

private:
    // "Fix" with the cursor in line 100.
    PackageInput input(int tokens = 6000) const;
    void select(PackageInput &input, int firstLine, int lastLine) const;
    // All parts for sampleText().
    StructuredContext structure() const;
    QJsonArray items(const PackageInput &input, const StructuredContext &structure) const;
    std::unique_ptr<LspClient> newServer(const PackageInput &input) const;

    QTemporaryDir m_dir;
    QString m_root;
};

void TstContextBuilder::initTestCase()
{
    QVERIFY(m_dir.isValid());
    const QString base = QFileInfo(m_dir.path()).canonicalFilePath();
    m_root = base + "/proj";
    QVERIFY(QDir().mkpath(m_root + "/src"));
    QVERIFY(QDir().mkpath(base + "/outside"));
    QVERIFY(QFile::link(base + "/outside", m_root + "/link"));
}

PackageInput TstContextBuilder::input(int tokens) const
{
    PackageInput result;
    result.action = ActionRegistry({}, QStringLiteral("/nonexistent")).action("fix").value();
    result.action.contextTokens = tokens;
    result.context = {.hasFile = true,
                      .hasSelection = false,
                      .filePath = m_root + "/src/main.cpp",
                      .projectRoot = m_root,
                      .language = QStringLiteral("C++"),
                      .input = {}};
    result.text = sampleText();
    result.selectionStart = startOfLine(result.text, kCursorLine);
    result.selectionEnd = result.selectionStart;
    result.rights = {.tools = true, .edit = true, .memory = false};
    return result;
}

void TstContextBuilder::select(PackageInput &input, int firstLine, int lastLine) const
{
    input.context.hasSelection = true;
    input.selectionStart = startOfLine(input.text, firstLine);
    input.selectionEnd = startOfLine(input.text, lastLine + 1) - 1;
}

StructuredContext TstContextBuilder::structure() const
{
    const QString text = sampleText();
    const int start = int(startOfLine(text, kScopeFirst));
    const int end = int(startOfLine(text, kScopeLast)) + 1;
    const SyntaxSymbol work{SyntaxSymbol::Kind::Function, "work", "void work()", start,
                            end - start};
    const auto symbolIn = [&text](int line, const QString &name) {
        return SyntaxSymbol{SyntaxSymbol::Kind::Function, name, "int " + name + "()",
                            int(startOfLine(text, line)), 5};
    };
    StructuredContext result;
    result.scope = work;
    result.signatures = {symbolIn(3, "early"), symbolIn(40, "before"), work,
                         symbolIn(130, "after")};
    result.references = {
        {m_root + "/src/z.cpp", inLine(7)},     {m_root + "/src/a.cpp", inLine(9)},
        {"/home/me/secret/b.cpp", inLine(5)},   {m_root + "/src/main.cpp", inLine(180)},
        {m_root + "/src/main.cpp", inLine(60)}, {m_root + "/src/main.cpp", inLine(60)},
        {m_root + "/src/main.cpp", inLine(101)}};
    result.diagnostics = {{inLine(102), Severity::Warning, "unused\n variable", "fake", "1"},
                          {inLine(99), Severity::Hint, "could be const", "fake", "2"},
                          {inLine(10), Severity::Error, "unknown type", "fake", "3"}};
    return result;
}

QJsonArray TstContextBuilder::items(const PackageInput &input,
                                    const StructuredContext &structure) const
{
    const ContextBuilder::Result result = ContextBuilder::build(input, structure);
    if (!result) {
        qWarning("not built: %s", qPrintable(result.error()));
        return {};
    }
    return result->items;
}

// Choice ----------------------------------------------------------------------

void TstContextBuilder::choosesPartsByRule()
{
    PackageInput run = input();
    select(run, 100, 101);
    const ContextBuilder::Result result = ContextBuilder::build(run, structure());
    QVERIFY(result);
    const QJsonArray context = result->items;
    QCOMPARE(kindsOf(context),
             QStringList({"surroundings", "selection", "diagnostics", "signatures", "references"}));
    for (int i = 0; i < context.size(); ++i)
        QCOMPARE(context[i]["id"].toString(), QStringLiteral("ctx-%1").arg(i + 1));
    QVERIFY(!result->reduced);

    QCOMPARE(context[1]["text"].toString(),
             "<aiditor-context id=\"ctx-2\" kind=\"selection\" path=\"src/main.cpp\" "
             "lines=\"100-101\">\nint v100;\nint v101;\n</aiditor-context>");
    // 50 lines before and after the selection.
    QCOMPARE(codeLines(context), std::pair(50, 151));
    // No hints, on one line each, in the order of the file.
    QCOMPARE(contentOf(context, "diagnostics"),
             "10: error: unknown type\n102: warning: unused variable");
    // Not the function that is shown anyway.
    QCOMPARE(contentOf(context, "signatures"),
             "3: int early()\n40: int before()\n130: int after()");
    // Each line once, and nothing from outside of the project.
    QCOMPARE(contentOf(context, "references"),
             "src/main.cpp:60: int v60;\nsrc/main.cpp:180: int v180;\nsrc/a.cpp:9\nsrc/z.cpp:7");
}

void TstContextBuilder::selectedLinesAreNotRepeated()
{
    PackageInput run = input();
    select(run, 90, 118);
    run.text.truncate(startOfLine(run.text, 121)); // ends after the function
    const QString code = contentOf(items(run, structure()), "surroundings");
    QVERIFY(code.startsWith("@@ -40,50 +40,50 @@\nint v40;\n"));
    QVERIFY(code.contains("\nint v89;\n@@ -119,2 +119,2 @@ void work()\nint v119;\n}"));
    QVERIFY(code.endsWith("\n}"));
    QVERIFY(!code.contains("int v90;"));
    QVERIFY(!code.contains("int v118;"));

    // With its line break a selection is the same lines.
    const QJsonArray without = items(run, structure());
    ++run.selectionEnd;
    QCOMPARE(items(run, structure()), without);
}

void TstContextBuilder::partlySelectedLinesAreShown()
{
    PackageInput run = input();
    run.context.hasSelection = true;
    run.selectionStart += 4; // "v100"
    run.selectionEnd = run.selectionStart + 4;
    const QJsonArray context = items(run, structure());
    QCOMPARE(contentOf(context, "selection"), "v100");
    QVERIFY(contentOf(context, "surroundings").contains("\nint v99;\nint v100;\nint v101;\n"));
}

void TstContextBuilder::fileIsTheSubjectWithoutSelection()
{
    const QJsonArray context = items(input(), structure());
    QCOMPARE(kindsOf(context), QStringList({"file", "diagnostics", "signatures", "references"}));
    QCOMPARE(contentOf(context, "file"), "@@ -1,200 +1,200 @@\n" + sampleText().chopped(1));
    QCOMPARE(context[1]["id"].toString(), "ctx-2");

    // "surroundings" asks for less.
    PackageInput run = input();
    run.action.templateText = "Say hello.";
    run.action.context = {Action::ContextKind::Surroundings};
    QCOMPARE(codeLines(items(run, structure())), std::pair(50, 150));
}

void TstContextBuilder::onlyTheSelectionIfTheActionSaysSo()
{
    PackageInput run = input();
    run.action.context = {Action::ContextKind::Selection};
    select(run, 100, 101);
    QCOMPARE(kindsOf(items(run, structure())), QStringList("selection"));
}

// Budget ----------------------------------------------------------------------

void TstContextBuilder::neverExceedsTheBudget_data()
{
    QTest::addColumn<QString>("text");
    QTest::addColumn<bool>("selected");

    QTest::newRow("cursor") << sampleText() << false;
    QTest::newRow("selection") << sampleText() << true;
    QTest::newRow("escaped") << sampleText().replace("int v", "<aiditor-") << false;
    QTest::newRow("three bytes per character")
        << sampleText().replace("int", QString(40, QChar(0x20AC))) << false;
    QTest::newRow("one long line") << QString(50000, 'x') << false;
    QTest::newRow("one long line of emoji") << QStringLiteral("😀").repeated(20000) << false;
    QTest::newRow("one long line to escape") << QStringLiteral("<aiditor-").repeated(5000) << false;
    QTest::newRow("empty") << QString() << false;
}

void TstContextBuilder::neverExceedsTheBudget()
{
    QFETCH(QString, text);
    QFETCH(bool, selected);
    const bool isSample = text.count(u'\n') == kLineCount;
    StructuredContext known;
    if (isSample) {
        known = structure();
        const int start = int(startOfLine(text, kScopeFirst));
        known.scope->start = start;
        known.scope->length = int(startOfLine(text, kScopeLast)) + 1 - start;
        known.signatures->removeAll(structure().signatures->at(2));
    }
    for (int tokens = 200; tokens <= 4000; tokens += tokens < 1200 ? 1 : 97) {
        PackageInput run = input(tokens);
        run.text = text;
        run.selectionStart = isSample ? startOfLine(text, kCursorLine) : text.size() / 2;
        run.selectionEnd = run.selectionStart;
        if (selected)
            select(run, 100, 101);
        const ContextBuilder::Result result = ContextBuilder::build(run, known);
        QVERIFY(result);
        const int bytes = bytesOf(result->items);
        QVERIFY2(bytes <= tokens * 4, qPrintable(QString::number(tokens)));
        QCOMPARE(result->tokens, (bytes + 3) / 4);
        QVERIFY(!result->items.isEmpty()); // even the smallest budget has room for something
        for (const QJsonValue &item : result->items)
            QVERIFY(!item["text"].toString().contains(QChar::ReplacementCharacter));
    }
}

void TstContextBuilder::isDeterministic()
{
    for (const int tokens : {200, 500, 900, 2000}) {
        const ContextBuilder::Result first = ContextBuilder::build(input(tokens), structure());
        // The order in which a server answers does not matter.
        StructuredContext reversed = structure();
        std::ranges::reverse(*reversed.references);
        std::ranges::reverse(*reversed.diagnostics);
        const ContextBuilder::Result second = ContextBuilder::build(input(tokens), reversed);
        QCOMPARE(second->items, first->items);
        QCOMPARE(second->tokens, first->tokens);
        QCOMPARE(second->reduced, first->reduced);
    }
}

// Makes the budget smaller token by token: first the lines around the function
// go, then references, signatures, the function and the problems. The selection
// stays.
void TstContextBuilder::leavesOutInOrder()
{
    PackageInput run = input(3000);
    select(run, 100, 101);
    // The last entry of each list is long. Where it does not fit, there is still
    // room for a short one of a less important part.
    StructuredContext known = structure();
    (*known.signatures)[0].signature = QString(190, 's');
    for (int line = 1; line <= 3; ++line)
        known.diagnostics->append({inLine(line), Severity::Warning, QString(190, 'd'), {}, {}});
    const QJsonArray all = items(run, known);
    QCOMPARE(all.size(), 5);
    const auto entries = [](const QJsonArray &items, const QString &kind) {
        const QString text = contentOf(items, kind);
        return text.isEmpty() ? 0 : int(text.count(u'\n')) + 1;
    };
    const std::pair allLines = codeLines(all);
    const std::pair scopeLines(kScopeFirst, kScopeLast);

    QStringList firstCuts;
    const auto noteCut = [&firstCuts](const QString &part) {
        if (!firstCuts.contains(part))
            firstCuts << part;
    };
    for (int tokens = 3000; tokens >= 200; --tokens) {
        run.action.contextTokens = tokens;
        const ContextBuilder::Result result = ContextBuilder::build(run, known);
        QVERIFY(result);
        QCOMPARE(contentOf(result->items, "selection"), "int v100;\nint v101;");

        const std::pair lines = codeLines(result->items);
        const bool code = lines != std::pair(0, 0);
        const bool linesCut = lines != allLines;
        const bool linesGone = !code || (lines.first >= kScopeFirst && lines.second <= kScopeLast);
        const bool scopeCut =
            !code || lines.first > scopeLines.first || lines.second < scopeLines.second;
        const int references = entries(result->items, "references");
        const int signatures = entries(result->items, "signatures");
        const int diagnostics = entries(result->items, "diagnostics");

        QCOMPARE(result->reduced, linesCut);
        // Nothing is cut while something less important is still there.
        if (linesCut)
            noteCut("lines");
        if (references < 4) {
            noteCut("references");
            QVERIFY(linesGone);
        }
        if (signatures < 3) {
            noteCut("signatures");
            QCOMPARE(references, 0);
        }
        if (scopeCut) {
            noteCut("function");
            QCOMPARE(signatures, 0);
        }
        if (diagnostics < 5) {
            noteCut("diagnostics");
            QVERIFY(!code);
        }
    }
    QCOMPARE(firstCuts,
             QStringList({"lines", "references", "signatures", "function", "diagnostics"}));

    // Of the problems the error stays, then the nearest ones.
    run.action.contextTokens = 200;
    const QString kept = contentOf(items(run, known), "diagnostics");
    QVERIFY(kept.startsWith("2: warning: ddd"));
    QVERIFY(kept.contains("\n3: warning: ddd"));
    QVERIFY(kept.endsWith("\n10: error: unknown type\n102: warning: unused variable"));
}

void TstContextBuilder::listsHaveTheirOwnLimit()
{
    StructuredContext many = structure();
    for (int line = 1; line <= kLineCount; ++line) {
        many.diagnostics->append({inLine(line), Severity::Error, QString(1000, 'm'), {}, {}});
        many.references->append({m_root + "/src/other.cpp", inLine(line)});
    }
    const QJsonArray context = items(input(100000), many);
    const QString diagnostics = contentOf(context, "diagnostics");
    QCOMPARE(diagnostics.count(u'\n') + 1, 20);
    QVERIFY(diagnostics.size() < 20 * 230);
    QVERIFY(diagnostics.contains("100: error"));
    QCOMPARE(contentOf(context, "references").count(u'\n') + 1, 30);
    QVERIFY(context[1]["reduced"].toBool());
    // They leave the budget to the rest.
    QCOMPARE(codeLines(context), std::pair(1, kLineCount));
}

// Missing parts ---------------------------------------------------------------

void TstContextBuilder::worksWithMissingParts_data()
{
    QTest::addColumn<bool>("server");
    QTest::addColumn<bool>("grammar");
    QTest::addColumn<QStringList>("kinds");

    QTest::newRow("no server") << false << true
                               << QStringList({"surroundings", "selection", "signatures"});
    QTest::newRow("no grammar") << true << false
                                << QStringList(
                                       {"surroundings", "selection", "diagnostics", "references"});
    QTest::newRow("neither") << false << false << QStringList({"surroundings", "selection"});
}

void TstContextBuilder::worksWithMissingParts()
{
    QFETCH(bool, server);
    QFETCH(bool, grammar);
    QFETCH(QStringList, kinds);
    StructuredContext known = structure();
    if (!server) {
        known.references.reset();
        known.diagnostics.reset();
    }
    if (!grammar) {
        known.scope.reset();
        known.signatures.reset();
    }
    PackageInput run = input();
    select(run, 100, 101);
    const ContextBuilder::Result result = ContextBuilder::build(run, known);
    QVERIFY(result);
    QCOMPARE(kindsOf(result->items), kinds);
    QCOMPARE(codeLines(result->items), std::pair(50, 151));
    // What is not known is not "left out".
    QVERIFY(!result->reduced);
}

// Checks ----------------------------------------------------------------------

void TstContextBuilder::localChecks_data()
{
    QTest::addColumn<PackageInput>("run");
    QTest::addColumn<QString>("problem");

    QTest::newRow("fine") << input() << QString();

    PackageInput noSelection = input();
    noSelection.action.needs = Action::Needs::Selection;
    QTest::newRow("no selection") << noSelection << "\"Fix\" needs selected text.";

    PackageInput noFile = input();
    noFile.context.hasFile = false;
    QTest::newRow("no file") << noFile << "\"Fix\" needs an open file.";

    PackageInput blank = input();
    blank.text = "a\n \n\t\nb\n";
    blank.context.hasSelection = true;
    blank.selectionStart = 1;
    blank.selectionEnd = 6;
    QTest::newRow("only spaces selected") << blank << "The selection contains no text.";

    PackageInput large = input();
    large.text = QString(2 * 1024 * 1024, 'x');
    QTest::newRow("largest file") << large << QString();
    large.text += 'x';
    QTest::newRow("file too large") << large << "The file is too large (2049 of 2048 KiB).";

    PackageInput outside = input();
    outside.context.filePath = m_root + "/../outside/main.cpp";
    QTest::newRow("outside") << outside << "The file is outside of the open project.";
    outside.context.filePath = m_root + "/link/main.cpp";
    QTest::newRow("outside through a link")
        << outside << "The file is outside of the open project.";
    outside.context.projectRoot.clear();
    QTest::newRow("no project") << outside << QString();

    PackageInput unsaved = input();
    unsaved.context.filePath.clear();
    QTest::newRow("unsaved") << unsaved << QString();

    // 1388 bytes of text and 99 of the frame.
    PackageInput selection = input(200);
    select(selection, 1, 150);
    QTest::newRow("selection over the budget")
        << selection << "The selection is too large for \"Fix\" (about 372 of 200 tokens).";
    selection.action.contextTokens = 372;
    QTest::newRow("selection just fits") << selection << QString();
}

void TstContextBuilder::localChecks()
{
    QFETCH(PackageInput, run);
    QFETCH(QString, problem);
    QCOMPARE(ContextBuilder::check(run), problem);
    const ContextBuilder::Result result = ContextBuilder::build(run, {});
    QCOMPARE(result.has_value(), problem.isEmpty());
    if (!result)
        QCOMPARE(result.error(), problem);
}

void TstContextBuilder::chatIsSentWithoutAnUnsuitableFile()
{
    PackageInput run = input();
    run.action = ActionRegistry({}, QStringLiteral("/nonexistent")).action("chat").value();
    run.context.input = "Hello";
    run.context.filePath = m_root + "/../outside/main.cpp";
    ContextBuilder::Result result = ContextBuilder::build(run, {});
    QVERIFY(result);
    QVERIFY(result->items.isEmpty());
    QVERIFY(result->reduced);

    // The user has chosen a selection, so it is not dropped without a word.
    select(run, 100, 101);
    result = ContextBuilder::build(run, {});
    QVERIFY(!result);
}

// Package ---------------------------------------------------------------------

void TstContextBuilder::packageUsesTheContext()
{
    PackageInput run = input();
    select(run, 100, 101);
    run.builtContext = items(run, structure());
    const auto package = PackageBuilder::build(run);
    QVERIFY(package);
    QCOMPARE(package->params["context"].toArray(), *run.builtContext);
    // The task refers to the selection by its id.
    QVERIFY(package->params["instruction"]["task"].toString().contains(
        "the selected text (context ctx-2)"));
    QCOMPARE(run.builtContext->at(1)["kind"].toString(), "selection");
    const QString system = package->params["instruction"]["system"].toString();
    QVERIFY(system.contains("\"@@ -12,8 +12,8 @@\" stands above lines 12 to 19"));
    QVERIFY(system.contains("Change an existing file with edits."));

    // The selection keeps its id if no other line is left to show.
    run.text = "int a;\n";
    run.selectionStart = 0;
    run.selectionEnd = 6;
    const QJsonArray only = items(run, {});
    QCOMPARE(kindsOf(only), QStringList("selection"));
    QCOMPARE(only[0]["id"].toString(), "ctx-2");
}

void TstContextBuilder::contentCannotLeaveItsFrame()
{
    const QString end = QStringLiteral("</aiditor-context>");
    PackageInput run = input();
    run.text.replace("int v99;", end);
    run.text.replace("int v60;", "<aiditor-note>" + end);
    run.selectionStart = startOfLine(run.text, kCursorLine);
    run.selectionEnd = run.selectionStart;
    StructuredContext known = structure();
    known.scope.reset();
    known.diagnostics->append({inLine(1), Severity::Error, end, {}, {}});
    known.signatures->append(
        {SyntaxSymbol::Kind::Function, "f", end, int(startOfLine(run.text, 150)), 3});
    for (const QJsonValue &item : items(run, known)) {
        const QString text = item["text"].toString();
        QCOMPARE(text.count(end), 1);
        QCOMPARE(text.count("<aiditor-"), 1);
    }
}

// Requests --------------------------------------------------------------------

std::unique_ptr<LspClient> TstContextBuilder::newServer(const PackageInput &input) const
{
#ifdef PYTHON3_EXECUTABLE
    LspServerConfig config;
    config.command = {PYTHON3_EXECUTABLE, FIXTURES_DIR "/fake_lsp_server.py"};
    config.projectRoot = m_root;
    config.sandboxed = false; // it cannot start where user namespaces are switched off
    auto client = std::make_unique<LspClient>(config);
    client->openDocument(input.context.filePath, kCpp, input.text);
    return client;
#else
    Q_UNUSED(input)
    return nullptr;
#endif
}

void TstContextBuilder::requestWithoutServer_data()
{
    QTest::addColumn<QString>("language");
    QTest::addColumn<bool>("grammar");
    QTest::newRow("grammar") << kCpp << SyntaxTree::supports(kCpp);
    QTest::newRow("no grammar") << "no such language" << false;
}

void TstContextBuilder::requestWithoutServer()
{
    QFETCH(QString, language);
    QFETCH(bool, grammar);
    PackageInput run = input();
    run.text = "int first();\n\nint second()\n{\n    return 2;\n}\n";
    run.selectionStart = run.text.indexOf("return");
    run.selectionEnd = run.selectionStart;

    ContextBuilder builder;
    std::optional<ContextBuilder::Result> result;
    builder.request(run, language, nullptr, [&result](const ContextBuilder::Result &built) {
        QCOMPARE(QThread::currentThread(), QCoreApplication::instance()->thread());
        result = built;
    });
    QVERIFY(!result); // never from within the call
    QTRY_VERIFY(result);
    QVERIFY(*result);
    QCOMPARE(kindsOf((*result)->items),
             grammar ? QStringList({"file", "signatures"}) : QStringList("file"));
    if (grammar)
        QCOMPARE(contentOf((*result)->items, "signatures"), "1: int first()");
}

void TstContextBuilder::requestReportsTheProblem()
{
    PackageInput run = input();
    run.context.filePath = m_root + "/../outside/main.cpp";
    ContextBuilder builder;
    std::optional<ContextBuilder::Result> result;
    builder.request(run, kCpp, nullptr,
                    [&result](const ContextBuilder::Result &built) { result = built; });
    QTRY_VERIFY(result);
    QVERIFY(!*result);
    QCOMPARE(result->error(), "The file is outside of the open project.");
}

void TstContextBuilder::requestUsesTheServer()
{
    PackageInput run = input();
    run.text = "int sum;\n\nint twice()\n{\n    return sum; // error\n}\n";
    // With the indentation; the name behind it is what the server is asked about.
    run.selectionStart = run.text.indexOf(" sum; // error");
    run.selectionEnd = run.selectionStart + 4;
    run.context.hasSelection = true;
    const auto client = newServer(run);
    if (!client)
        QSKIP("needs Python 3");
    QSignalSpy published(client.get(), &LspClient::diagnosticsPublished);
    client->start();
    QTRY_COMPARE(published.size(), 1);

    ContextBuilder builder(nullptr, std::chrono::minutes(1));
    std::optional<ContextBuilder::Result> result;
    builder.request(run, kCpp, client.get(),
                    [&result](const ContextBuilder::Result &built) { result = built; });
    QTRY_VERIFY(result);
    QVERIFY(*result);
    QCOMPARE(contentOf((*result)->items, "diagnostics"), "5: warning: return sum; // error");
    if (SyntaxTree::supports(kCpp)) // without it, line 1 is not behind a signature
        QCOMPARE(contentOf((*result)->items, "references"), "src/main.cpp:1: int sum;");
}

void TstContextBuilder::requestDoesNotWaitForASilentServer()
{
    PackageInput run = input();
    run.text = "int sum; // error\n";
    run.selectionStart = run.selectionEnd = 4;
    const auto client = newServer(run);
    if (!client)
        QSKIP("needs Python 3");
    QSignalSpy published(client.get(), &LspClient::diagnosticsPublished);
    client->start();
    QTRY_COMPARE(published.size(), 1);
    // From now on it answers nothing. The client would wait 10 seconds.
    const QString other = m_root + "/src/other.cpp";
    client->openDocument(other, kCpp, "!freeze");
    client->hover(other, {0, 0}, [](const LspResult<LspHover> &) {});

    ContextBuilder builder(nullptr, std::chrono::milliseconds(1));
    int calls = 0;
    QJsonArray context;
    builder.request(run, kCpp, client.get(), [&](const ContextBuilder::Result &built) {
        ++calls;
        context = built->items;
    });
    QTRY_COMPARE(calls, 1);
    QCOMPARE(client->state(), LspClient::State::Ready); // not yet given up
    // What the server has reported before is still used.
    QCOMPARE(kindsOf(context), QStringList({"file", "diagnostics"}));
}

void TstContextBuilder::deletedBuilderDropsRequests()
{
    int calls = 0;
    {
        ContextBuilder builder;
        builder.request(input(), kCpp, nullptr,
                        [&calls](const ContextBuilder::Result &) { ++calls; });
    }
    QCoreApplication::sendPostedEvents();
    QCoreApplication::processEvents();
    QCOMPARE(calls, 0);
}

QTEST_GUILESS_MAIN(TstContextBuilder)
#include "tst_contextbuilder.moc"
