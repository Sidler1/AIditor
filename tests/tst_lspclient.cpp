// Tests for the LSP client: message framing, and LspClient with a real child
// process, the small language server in fixtures/fake_lsp_server.py.
#include <QtTest>

#include "lsp/LspClient.h"
#include "lsp/LspFrameParser.h"

#include <optional>
#include <utility>

using State = LspClient::State;
using Kind = LspError::Kind;
using namespace std::chrono_literals;

namespace {

// Sets an environment variable until the end of the test.
class ScopedVariable {
public:
    ScopedVariable(const char *name, const QByteArray &value)
        : m_name(name)
        , m_old(qgetenv(name))
        , m_wasSet(qEnvironmentVariableIsSet(name))
    {
        qputenv(name, value);
    }
    ~ScopedVariable()
    {
        if (m_wasSet)
            qputenv(m_name, m_old);
        else
            qunsetenv(m_name);
    }
    Q_DISABLE_COPY_MOVE(ScopedVariable)

private:
    const char *m_name;
    QByteArray m_old;
    bool m_wasSet;
};

// Collects the results of one kind of request in the order they arrive.
template <typename T>
struct Results {
    QList<LspResult<T>> list;

    LspClient::Handler<T> handler()
    {
        return [this](const LspResult<T> &result) { list.append(result); };
    }
};

LspRange range(int line, int start, int end)
{
    return {{line, start}, {line, end}};
}

QList<QByteArray> allFrames(LspFrameParser &parser)
{
    QList<QByteArray> frames;
    while (const std::optional<QByteArray> frame = parser.next())
        frames.append(*frame);
    return frames;
}

} // namespace

class TstLspClient : public QObject {
    Q_OBJECT

private slots:
    void init();
    void cleanup();

    void framesInAnyChunks_data();
    void framesInAnyChunks();
    void brokenHeaderStopsParser_data();
    void brokenHeaderStopsParser();

    void handshakeAndDocuments();
    void documentsFollowSyncCapability_data();
    void documentsFollowSyncCapability();
    void hoverResults_data();
    void hoverResults();
    void definitionAndReferences();
    void responsesMatchRequestsById();
    void responseSplitAcrossReads();
    void serverRequestGetsAnswer();
    void diagnosticsOfCurrentText();
    void keepsDiagnosticsOfCurrentText();
    void completionCapabilityAndTriggers();
    void completionItems();
    void completionIsCapped();
    void completionLists_data();
    void completionLists();
    void lateCompletionNamesItsVersion();
    void completionWithoutProvider();

    void requestWithoutServerFails();
    void serverEndFailsPendingRequests_data();
    void serverEndFailsPendingRequests();
    void restartOpensDocumentsAgain();
    void restartFromStateSlot();
    void stopFromStateSlot();
    void silentServerTimesOutAndRecovers();
    void serverThatStopsReadingFails();
    void startFailures_data();
    void startFailures();
    void silentStartFails();
    void stopFailsPendingRequests();
    void stopKillsStubbornServer();
    void deletedClientLeavesNoProcess();

    void sandboxedServerRunsInBwrap();
    void secretsStayOutOfEnvironment();

private:
    LspServerConfig config(const QStringList &options = {}) const;
    void start(LspClient &client) const;
    QList<QJsonObject> received() const;

    std::optional<QTemporaryDir> m_dir;
    QString m_file; // needs escaping in a URI
    QString m_log;
};

void TstLspClient::init()
{
    m_dir.emplace();
    QVERIFY(m_dir->isValid());
    m_file = m_dir->filePath(QStringLiteral("grün 100%#1.cpp"));
    m_log = m_dir->filePath(QStringLiteral("log"));
}

void TstLspClient::cleanup()
{
    m_dir.reset();
}

LspServerConfig TstLspClient::config(const QStringList &options) const
{
    LspServerConfig config;
    config.command = QStringList{QStringLiteral(PYTHON3_EXECUTABLE),
                                 QStringLiteral(FIXTURES_DIR "/fake_lsp_server.py"),
                                 QStringLiteral("--log"), m_log} +
                     options;
    config.projectRoot = m_dir->path();
    config.sandboxed = false; // it cannot start where user namespaces are switched off
    return config;
}

void TstLspClient::start(LspClient &client) const
{
    client.start();
    QCOMPARE(client.state(), State::Starting);
    QTRY_COMPARE(client.state(), State::Ready);
}

// What the server has read so far.
QList<QJsonObject> TstLspClient::received() const
{
    QFile file(m_log);
    QList<QJsonObject> messages;
    if (file.open(QIODevice::ReadOnly)) {
        for (const QByteArray &line : file.readAll().trimmed().split('\n'))
            messages.append(QJsonDocument::fromJson(line).object());
    }
    return messages;
}

// --- Framing -----------------------------------------------------------------

void TstLspClient::framesInAnyChunks_data()
{
    QTest::addColumn<int>("chunkSize");

    QTest::newRow("single bytes") << 1;
    QTest::newRow("cut in header and body") << 7;
    QTest::newRow("all in one chunk") << 1000;
}

void TstLspClient::framesInAnyChunks()
{
    QFETCH(int, chunkSize);
    // The length counts bytes, so "ü" is two. Content may look like a header.
    const QByteArray stream = "Content-Length: 8\r\n\r\n{\"ü\":1}"
                              "content-length:2\r\nContent-Type: application/json\r\n\r\n{}"
                              "Content-Length: 0\r\n\r\n"
                              "Content-Length: 23\r\n\r\nContent-Length: 1\r\n\r\n{}";
    LspFrameParser parser;
    QList<QByteArray> frames;
    for (qsizetype at = 0; at < stream.size(); at += chunkSize) {
        parser.append(stream.mid(at, chunkSize));
        frames += allFrames(parser);
    }
    QCOMPARE(frames, QList<QByteArray>({"{\"ü\":1}", "{}", "", "Content-Length: 1\r\n\r\n{}"}));
    QVERIFY(parser.error().isEmpty());
}

void TstLspClient::brokenHeaderStopsParser_data()
{
    QTest::addColumn<QByteArray>("header");

    QTest::newRow("no length") << QByteArray("Content-Type: x\r\n\r\n");
    QTest::newRow("no header field") << QByteArray("hello\r\n\r\n");
    QTest::newRow("not a number") << QByteArray("Content-Length: ten\r\n\r\n");
    QTest::newRow("negative") << QByteArray("Content-Length: -1\r\n\r\n");
    QTest::newRow("too large") << QByteArray("Content-Length: 99999999999\r\n\r\n");
    QTest::newRow("no end") << QByteArray(5000, 'x');
}

void TstLspClient::brokenHeaderStopsParser()
{
    QFETCH(QByteArray, header);
    LspFrameParser parser;
    parser.append("Content-Length: 2\r\n\r\n{}" + header);
    QCOMPARE(allFrames(parser), QList<QByteArray>({"{}"}));
    QVERIFY(!parser.error().isEmpty());

    parser.append("Content-Length: 2\r\n\r\n{}");
    QCOMPARE(allFrames(parser), QList<QByteArray>());
}

// --- Protocol ----------------------------------------------------------------

void TstLspClient::handshakeAndDocuments()
{
    LspClient client(config());
    QSignalSpy states(&client, &LspClient::stateChanged);
    // Opened before the server runs: kept and sent once it is ready.
    client.openDocument(m_file, QStringLiteral("cpp"), QStringLiteral("old"));
    client.changeDocument(m_file, QStringLiteral("new"));
    start(client);
    client.changeDocument(m_file, QStringLiteral("newer"));
    client.closeDocument(m_file);
    client.changeDocument(m_file, QStringLiteral("not open any more"));
    client.stop();
    QCOMPARE(client.state(), State::Stopping);
    QTRY_COMPARE(client.state(), State::Stopped);
    QVERIFY(client.errorString().isEmpty());

    QList<State> seen;
    for (const QVariantList &arguments : std::as_const(states))
        seen.append(arguments.at(0).value<State>());
    QCOMPARE(seen, QList<State>({State::Starting, State::Ready, State::Stopping, State::Stopped}));

    const QList<QJsonObject> messages = received();
    QStringList methods;
    for (const QJsonObject &message : messages) {
        QCOMPARE(message.value(QStringLiteral("jsonrpc")).toString(), QStringLiteral("2.0"));
        methods.append(message.value(QStringLiteral("method")).toString());
    }
    QCOMPARE(methods, QStringList({QStringLiteral("initialize"), QStringLiteral("initialized"),
                                   QStringLiteral("textDocument/didOpen"),
                                   QStringLiteral("textDocument/didChange"),
                                   QStringLiteral("textDocument/didClose"),
                                   QStringLiteral("shutdown"), QStringLiteral("exit")}));

    const QJsonObject initialize = messages.at(0).value(QStringLiteral("params")).toObject();
    QCOMPARE(initialize.value(QStringLiteral("rootUri")).toString(),
             QStringLiteral("file://") + m_dir->path());
    QVERIFY(initialize.value(QStringLiteral("processId")).isNull());

    const QString uri =
        QStringLiteral("file://") + m_dir->path() + QStringLiteral("/gr%C3%BCn%20100%25%231.cpp");
    QCOMPARE(messages.at(2).value(QStringLiteral("params")).toObject(),
             QJsonObject({{QStringLiteral("textDocument"),
                           QJsonObject{{QStringLiteral("uri"), uri},
                                       {QStringLiteral("languageId"), QStringLiteral("cpp")},
                                       {QStringLiteral("version"), 2},
                                       {QStringLiteral("text"), QStringLiteral("new")}}}}));
    QCOMPARE(messages.at(3).value(QStringLiteral("params")).toObject(),
             QJsonObject(
                 {{QStringLiteral("textDocument"),
                   QJsonObject{{QStringLiteral("uri"), uri}, {QStringLiteral("version"), 3}}},
                  {QStringLiteral("contentChanges"),
                   QJsonArray{QJsonObject{{QStringLiteral("text"), QStringLiteral("newer")}}}}}));
    QCOMPARE(
        messages.at(4).value(QStringLiteral("params")).toObject(),
        QJsonObject({{QStringLiteral("textDocument"), QJsonObject{{QStringLiteral("uri"), uri}}}}));
    QVERIFY(!messages.at(5).contains(QStringLiteral("params")));
}

void TstLspClient::documentsFollowSyncCapability_data()
{
    QTest::addColumn<QString>("sync");
    QTest::addColumn<QStringList>("sent");

    const QString open = QStringLiteral("textDocument/didOpen");
    const QString change = QStringLiteral("textDocument/didChange");
    const QString close = QStringLiteral("textDocument/didClose");
    QTest::newRow("none") << QStringLiteral("0") << QStringList();
    QTest::newRow("incremental") << QStringLiteral("2") << QStringList({open, change, close});
    QTest::newRow("object, all") << QStringLiteral(R"({"openClose": true, "change": 1})")
                                 << QStringList({open, change, close});
    QTest::newRow("object, no changes")
        << QStringLiteral(R"({"openClose": true})") << QStringList({open, close});
}

void TstLspClient::documentsFollowSyncCapability()
{
    QFETCH(QString, sync);
    QFETCH(QStringList, sent);
    LspClient client(config({QStringLiteral("--sync"), sync}));
    start(client);
    client.openDocument(m_file, QStringLiteral("cpp"), QStringLiteral("a"));
    client.changeDocument(m_file, QStringLiteral("b"));
    client.closeDocument(m_file);
    client.stop();
    QTRY_COMPARE(client.state(), State::Stopped);

    QStringList methods;
    for (const QJsonObject &message : received())
        methods.append(message.value(QStringLiteral("method")).toString());
    QCOMPARE(methods.filter(QStringLiteral("textDocument/")), sent);
}

void TstLspClient::hoverResults_data()
{
    QTest::addColumn<QString>("line");
    QTest::addColumn<QString>("text");
    QTest::addColumn<bool>("markdown");

    QTest::newRow("plain text") << QStringLiteral("int grün;") << QStringLiteral("int grün;")
                                << false;
    QTest::newRow("nothing") << QStringLiteral("!null") << QString() << false;
    QTest::newRow("marked strings")
        << QStringLiteral("!strings") << QStringLiteral("*one*\n\n```cpp\nint x;\n```") << true;
}

void TstLspClient::hoverResults()
{
    QFETCH(QString, line);
    QFETCH(QString, text);
    QFETCH(bool, markdown);
    LspClient client(config());
    start(client);
    client.openDocument(m_file, QStringLiteral("cpp"), QStringLiteral("first\n") + line);
    Results<LspHover> hovers;
    client.hover(m_file, {1, 0}, hovers.handler());
    QCOMPARE(hovers.list.size(), 0);
    QTRY_COMPARE(hovers.list.size(), 1);
    QVERIFY(hovers.list.at(0).has_value());
    QCOMPARE(hovers.list.at(0)->text, text);
    QCOMPARE(hovers.list.at(0)->markdown, markdown);
}

void TstLspClient::definitionAndReferences()
{
    LspClient client(config());
    start(client);
    client.openDocument(m_file, QStringLiteral("cpp"),
                        QStringLiteral("int sum;\nint other;\nsum = sum + 1;"));
    Results<QList<LspLocation>> definitions;
    Results<QList<LspLocation>> references;
    client.definition(m_file, {2, 7}, definitions.handler());
    client.references(m_file, {2, 7}, references.handler());
    QTRY_COMPARE(references.list.size(), 1);
    QCOMPARE(definitions.list.size(), 1);

    // The server answers with a single location here and with a list below.
    QVERIFY(definitions.list.at(0).has_value());
    QCOMPARE(*definitions.list.at(0), QList<LspLocation>({{m_file, range(0, 4, 7)}}));
    QVERIFY(references.list.at(0).has_value());
    QCOMPARE(*references.list.at(0),
             QList<LspLocation>(
                 {{m_file, range(0, 4, 7)}, {m_file, range(2, 0, 3)}, {m_file, range(2, 6, 9)}}));
    const QJsonObject request = received().last();
    QCOMPARE(request.value(QStringLiteral("method")).toString(),
             QStringLiteral("textDocument/references"));
    QCOMPARE(request.value(QStringLiteral("params"))
                 .toObject()
                 .value(QStringLiteral("context"))
                 .toObject(),
             QJsonObject({{QStringLiteral("includeDeclaration"), true}}));
}

void TstLspClient::responsesMatchRequestsById()
{
    LspClient client(config());
    start(client);
    client.openDocument(m_file, QStringLiteral("cpp"),
                        QStringLiteral("!defer\n!fail\n!flush\n!defer"));
    QStringList order;
    const auto note = [&order](const QString &name) {
        return [&order, name](const LspResult<LspHover> &result) {
            order.append(name + QLatin1Char(' ') +
                         (result ? result->text
                                 : QStringLiteral("%1 %2")
                                       .arg(result.error().code)
                                       .arg(result.error().message)));
        };
    };
    client.hover(m_file, {0, 0}, note(QStringLiteral("first")));
    client.hover(m_file, {3, 0}, note(QStringLiteral("second")));
    client.hover(m_file, {1, 0}, note(QStringLiteral("third")));
    client.hover(m_file, {2, 0}, note(QStringLiteral("fourth")));
    QTRY_COMPARE(order.size(), 4);
    QCOMPARE(order,
             QStringList({QStringLiteral("third -32001 refused"), QStringLiteral("fourth !flush"),
                          QStringLiteral("second !defer"), QStringLiteral("first !defer")}));
    QCOMPARE(client.state(), State::Ready);
}

void TstLspClient::responseSplitAcrossReads()
{
    LspClient client(config());
    start(client);
    QSignalSpy published(&client, &LspClient::diagnosticsPublished);
    client.openDocument(m_file, QStringLiteral("cpp"), QStringLiteral("!split\nnext"));
    QTRY_COMPARE(published.size(), 1);

    Results<LspHover> hovers;
    client.hover(m_file, {0, 0}, hovers.handler());
    // Sent in one write with the first half of the answer, so that half is here.
    QTRY_COMPARE(published.size(), 2);
    QCOMPARE(hovers.list.size(), 0);

    client.hover(m_file, {1, 0}, hovers.handler());
    QTRY_COMPARE(hovers.list.size(), 2);
    QCOMPARE(hovers.list.at(0)->text, QStringLiteral("!split"));
    QCOMPARE(hovers.list.at(1)->text, QStringLiteral("next"));
}

void TstLspClient::serverRequestGetsAnswer()
{
    LspClient client(config());
    start(client);
    client.openDocument(m_file, QStringLiteral("cpp"), QStringLiteral("!ask"));
    Results<LspHover> hovers;
    client.hover(m_file, {0, 0}, hovers.handler());
    QTRY_COMPARE(hovers.list.size(), 1);
    QCOMPARE(hovers.list.at(0)->text, QStringLiteral("-32601")); // method not found
    QCOMPARE(received().last().value(QStringLiteral("id")).toString(), QStringLiteral("q-1"));
}

void TstLspClient::diagnosticsOfCurrentText()
{
    LspClient client(config());
    start(client);
    QSignalSpy published(&client, &LspClient::diagnosticsPublished);
    client.openDocument(m_file, QStringLiteral("cpp"), QStringLiteral("ok\n  an error"));
    QTRY_COMPARE(published.size(), 1);
    QCOMPARE(published.at(0).at(0).toString(), m_file);
    QCOMPARE(published.at(0).at(1).value<QList<LspDiagnostic>>(),
             QList<LspDiagnostic>(
                 {{range(1, 5, 10), LspDiagnostic::Severity::Warning, QStringLiteral("an error"),
                   QStringLiteral("fake"), QStringLiteral("7")}}));

    // Fixed: the server takes the diagnostics back.
    client.changeDocument(m_file, QStringLiteral("!stale"));
    QTRY_COMPARE(published.size(), 2);
    QVERIFY(published.at(1).at(1).value<QList<LspDiagnostic>>().isEmpty());

    // Diagnostics for the text before the change are dropped.
    Results<LspHover> hovers;
    client.hover(m_file, {0, 0}, hovers.handler());
    QTRY_COMPARE(hovers.list.size(), 1);
    QCOMPARE(published.size(), 2);
}

void TstLspClient::keepsDiagnosticsOfCurrentText()
{
    LspClient client(config());
    start(client);
    QSignalSpy published(&client, &LspClient::diagnosticsPublished);
    client.openDocument(m_file, QStringLiteral("cpp"), QStringLiteral("error"));
    QVERIFY(!client.diagnostics(m_file));
    QTRY_COMPARE(published.size(), 1);
    QVERIFY(client.diagnostics(m_file));
    QCOMPARE(client.diagnostics(m_file)->size(), 1);
    QCOMPARE(client.diagnostics(m_file)->at(0).range, range(0, 0, 5));

    // Unknown until the server has checked the new text, then known to be fine.
    client.changeDocument(m_file, QStringLiteral("ok"));
    QVERIFY(!client.diagnostics(m_file));
    QTRY_COMPARE(published.size(), 2);
    QVERIFY(client.diagnostics(m_file));
    QVERIFY(client.diagnostics(m_file)->isEmpty());

    client.stop();
    QTRY_COMPARE(client.state(), State::Stopped);
    QVERIFY(!client.diagnostics(m_file));
}

// --- Completion --------------------------------------------------------------

void TstLspClient::completionCapabilityAndTriggers()
{
    LspClient client(config());
    QVERIFY(!client.supportsCompletion());
    start(client);
    QVERIFY(client.supportsCompletion());
    // Empty strings and other values are left out.
    QCOMPARE(client.completionTriggerCharacters(),
             QStringList({QStringLiteral("."), QStringLiteral("->")}));

    const QJsonObject capabilities = received()
                                         .at(0)
                                         .value(QStringLiteral("params"))
                                         .toObject()
                                         .value(QStringLiteral("capabilities"))
                                         .toObject();
    const QJsonObject completion = capabilities.value(QStringLiteral("textDocument"))
                                       .toObject()
                                       .value(QStringLiteral("completion"))
                                       .toObject();
    QCOMPARE(completion,
             QJsonObject({{QStringLiteral("completionItem"),
                           QJsonObject{{QStringLiteral("snippetSupport"), false},
                                       {QStringLiteral("insertReplaceSupport"), false}}}}));

    client.stop();
    QTRY_COMPARE(client.state(), State::Stopped);
    QVERIFY(!client.supportsCompletion());
    QVERIFY(client.completionTriggerCharacters().isEmpty());
}

void TstLspClient::completionItems()
{
    using ItemKind = LspCompletionItem::Kind;
    LspClient client(config());
    start(client);
    client.openDocument(m_file, QStringLiteral("cpp"), QStringLiteral("!items"));
    Results<LspCompletion> completions;
    client.completion(m_file, {0, 6}, completions.handler());
    QCOMPARE(completions.list.size(), 0);
    QTRY_COMPARE(completions.list.size(), 1);
    QVERIFY(completions.list.at(0).has_value());

    // Sorted by sortText. Left out: the snippet and the item without a label.
    // Of "both" only the text and the insert range count, not the other edit
    // or the command.
    const QList<LspCompletionItem> expected{
        {QStringLiteral("grün"), QStringLiteral("gr"), QStringLiteral("b"),
         QStringLiteral("grün()"), range(0, 1, 6), ItemKind::Variable},
        {QStringLiteral("both"), QStringLiteral("both"), QStringLiteral("both"),
         QStringLiteral("replaced"), range(0, 1, 3), ItemKind::Function},
        {QStringLiteral("ins"), QStringLiteral("ins"), QStringLiteral("ins"),
         QStringLiteral("inserted"), std::nullopt, ItemKind::None},
        {QStringLiteral("plain"), QStringLiteral("plain"), QStringLiteral("plain"),
         QStringLiteral("plain"), std::nullopt, ItemKind::None},
    };
    QCOMPARE(completions.list.at(0)->items, expected);
    QVERIFY(!completions.list.at(0)->incomplete);
    QCOMPARE(completions.list.at(0)->documentVersion, 1);

    const QJsonObject request = received().last();
    QCOMPARE(request.value(QStringLiteral("method")).toString(),
             QStringLiteral("textDocument/completion"));
    QCOMPARE(request.value(QStringLiteral("params"))
                 .toObject()
                 .value(QStringLiteral("position"))
                 .toObject(),
             QJsonObject({{QStringLiteral("line"), 0}, {QStringLiteral("character"), 6}}));
}

void TstLspClient::completionIsCapped()
{
    LspClient client(config());
    start(client);
    client.openDocument(m_file, QStringLiteral("cpp"), QStringLiteral("!many"));
    Results<LspCompletion> completions;
    client.completion(m_file, {0, 0}, completions.handler());
    QTRY_COMPARE(completions.list.size(), 1);
    QVERIFY(completions.list.at(0).has_value());

    // 250 items, item249 has sortText "000" and item000 "249": the 200 with the
    // lowest sortText are item249 down to item050.
    const LspCompletion &completion = *completions.list.at(0);
    QCOMPARE(LspClient::kMaxCompletionItems, 200);
    QCOMPARE(completion.items.size(), 200);
    QCOMPARE(completion.items.first().label, QStringLiteral("item249"));
    QCOMPARE(completion.items.last().label, QStringLiteral("item050"));
    QVERIFY(completion.incomplete); // the server said complete, but items are missing
}

void TstLspClient::completionLists_data()
{
    QTest::addColumn<QString>("line");
    QTest::addColumn<QStringList>("labels");
    QTest::addColumn<bool>("incomplete");

    QTest::newRow("null") << QStringLiteral("nothing") << QStringList() << false;
    QTest::newRow("incomplete list")
        << QStringLiteral("!partial") << QStringList(QStringLiteral("a")) << true;
}

void TstLspClient::completionLists()
{
    QFETCH(QString, line);
    QFETCH(QStringList, labels);
    QFETCH(bool, incomplete);
    LspClient client(config());
    start(client);
    client.openDocument(m_file, QStringLiteral("cpp"), line);
    Results<LspCompletion> completions;
    client.completion(m_file, {0, 0}, completions.handler());
    QTRY_COMPARE(completions.list.size(), 1);
    QVERIFY(completions.list.at(0).has_value());
    QStringList got;
    for (const LspCompletionItem &item : completions.list.at(0)->items)
        got.append(item.label);
    QCOMPARE(got, labels);
    QCOMPARE(completions.list.at(0)->incomplete, incomplete);
}

void TstLspClient::lateCompletionNamesItsVersion()
{
    LspClient client(config());
    start(client);
    client.openDocument(m_file, QStringLiteral("cpp"), QStringLiteral("!defer\n!flush"));
    QCOMPARE(client.documentVersion(m_file), 1);
    Results<LspCompletion> completions;
    client.completion(m_file, {0, 0}, completions.handler());
    client.changeDocument(m_file, QStringLiteral("!defer\n!flush"));
    QCOMPARE(client.documentVersion(m_file), 2);

    // The hover lets the server send the deferred answer after its own.
    Results<LspHover> hovers;
    client.hover(m_file, {1, 0}, hovers.handler());
    QTRY_COMPARE(completions.list.size(), 1);
    QCOMPARE(hovers.list.size(), 1);
    QVERIFY(completions.list.at(0).has_value());
    QCOMPARE(completions.list.at(0)->items.size(), 1);
    QCOMPARE(completions.list.at(0)->items.at(0).label, QStringLiteral("late"));
    QCOMPARE(completions.list.at(0)->documentVersion, 1); // for the text before the change
    QCOMPARE(client.documentVersion(QStringLiteral("/not/open")), 0);
}

void TstLspClient::completionWithoutProvider()
{
    // Without a server: as for every request.
    LspClient client(config({QStringLiteral("--completion"), QStringLiteral("null")}));
    Results<LspCompletion> completions;
    client.completion(m_file, {0, 0}, completions.handler());
    QCOMPARE(completions.list.size(), 0);
    QTRY_COMPARE(completions.list.size(), 1);
    QCOMPARE(completions.list.at(0).error().kind, Kind::NotReady);

    // A server that does not complete is not asked.
    start(client);
    QVERIFY(!client.supportsCompletion());
    QVERIFY(client.completionTriggerCharacters().isEmpty());
    client.openDocument(m_file, QStringLiteral("cpp"), QStringLiteral("!items"));
    client.completion(m_file, {0, 0}, completions.handler());
    QCOMPARE(completions.list.size(), 1);
    QTRY_COMPARE(completions.list.size(), 2);
    QVERIFY(completions.list.at(1).has_value());
    QVERIFY(completions.list.at(1)->items.isEmpty());
    QCOMPARE(completions.list.at(1)->documentVersion, 1);

    // A request after it shows that the server has read everything before.
    Results<LspHover> hovers;
    client.hover(m_file, {0, 0}, hovers.handler());
    QTRY_COMPARE(hovers.list.size(), 1);
    for (const QJsonObject &message : received())
        QVERIFY(message.value(QStringLiteral("method")).toString() !=
                QLatin1String("textDocument/completion"));
}

// --- Failures ----------------------------------------------------------------

void TstLspClient::requestWithoutServerFails()
{
    LspClient client(config());
    Results<LspHover> hovers;
    client.hover(m_file, {0, 0}, hovers.handler());
    QCOMPARE(hovers.list.size(), 0); // never from within the call
    QTRY_COMPARE(hovers.list.size(), 1);
    QCOMPARE(hovers.list.at(0).error().kind, Kind::NotReady);
}

void TstLspClient::serverEndFailsPendingRequests_data()
{
    QTest::addColumn<QString>("ending");
    QTest::addColumn<QString>("reason");

    QTest::newRow("exit") << QStringLiteral("!exit")
                          << QStringLiteral("The language server ended with exit code 3.\n"
                                            "out of order");
    QTest::newRow("crash") << QStringLiteral("!crash")
                           << QStringLiteral("The language server crashed.");
    QTest::newRow("no LSP") << QStringLiteral("!garbage")
                            << QStringLiteral("The language server sent invalid data: "
                                              "invalid message header");
}

void TstLspClient::serverEndFailsPendingRequests()
{
    QFETCH(QString, ending);
    QFETCH(QString, reason);
    LspClient client(config());
    start(client);
    client.openDocument(m_file, QStringLiteral("cpp"), QStringLiteral("!defer\n") + ending);
    Results<LspHover> hovers;
    Results<QList<LspLocation>> references;
    client.hover(m_file, {0, 0}, hovers.handler());
    client.hover(m_file, {1, 0}, hovers.handler());
    client.references(m_file, {1, 1}, references.handler());

    QTRY_COMPARE(client.state(), State::Failed);
    QCOMPARE(client.errorString(), reason);
    QCOMPARE(hovers.list.size(), 2);
    QCOMPARE(hovers.list.at(0).error().kind, Kind::Stopped);
    QCOMPARE(hovers.list.at(1).error().kind, Kind::Stopped);
    QCOMPARE(references.list.size(), 1);
    QCOMPARE(references.list.at(0).error().kind, Kind::Stopped);
}

void TstLspClient::restartOpensDocumentsAgain()
{
    LspClient client(config());
    start(client);
    client.openDocument(m_file, QStringLiteral("cpp"), QStringLiteral("!crash"));
    client.hover(m_file, {0, 0}, [](const LspResult<LspHover> &) {});
    QTRY_COMPARE(client.state(), State::Failed);

    client.changeDocument(m_file, QStringLiteral("after"));
    start(client);
    QVERIFY(client.errorString().isEmpty());
    Results<LspHover> hovers;
    client.hover(m_file, {0, 0}, hovers.handler());
    QTRY_COMPARE(hovers.list.size(), 1);
    QCOMPARE(hovers.list.at(0)->text, QStringLiteral("after"));
}

void TstLspClient::restartFromStateSlot()
{
    LspClient client(config({QStringLiteral("--mute")}));
    client.start();
    QTRY_COMPARE(received().size(), 1); // "initialize", which stays open
    bool restarted = false;
    connect(&client, &LspClient::stateChanged, &client, [&](State state) {
        if (state == State::Stopped && !std::exchange(restarted, true))
            client.start();
    });
    client.stop();
    // The end of the first server must not count for the second one.
    QCOMPARE(client.errorString(), QString());
    QCOMPARE(client.state(), State::Starting);
    QTRY_COMPARE(received().size(), 2);
}

void TstLspClient::stopFromStateSlot()
{
    LspClient client(config());
    connect(&client, &LspClient::stateChanged, &client, [&client](State state) {
        if (state == State::Starting)
            client.stop();
    });
    client.start();
    QCOMPARE(client.state(), State::Stopped);
    QVERIFY(client.errorString().isEmpty());
}

void TstLspClient::silentServerTimesOutAndRecovers()
{
    LspServerConfig silent = config();
    silent.requestTimeout = 1ms;
    LspClient client(silent);
    start(client);
    QSignalSpy published(&client, &LspClient::diagnosticsPublished);
    client.openDocument(m_file, QStringLiteral("cpp"), QStringLiteral("!defer"));
    QTRY_COMPARE(published.size(), 1); // nothing more to come from the server

    Results<LspHover> hovers;
    client.hover(m_file, {0, 0}, hovers.handler());
    QTRY_COMPARE(hovers.list.size(), 1);
    QCOMPARE(hovers.list.at(0).error().kind, Kind::Timeout);
    QCOMPARE(client.state(), State::NotResponding);
    QTRY_COMPARE(received().last().value(QStringLiteral("method")).toString(),
                 QStringLiteral("$/cancelRequest"));

    client.changeDocument(m_file, QStringLiteral("a sign of life"));
    QTRY_COMPARE(client.state(), State::Ready);
    QCOMPARE(hovers.list.size(), 1);
}

void TstLspClient::serverThatStopsReadingFails()
{
    LspServerConfig small = config();
    small.maxQueuedBytes = 1000;
    LspClient client(small);
    start(client);
    client.openDocument(m_file, QStringLiteral("cpp"), QStringLiteral("!freeze"));
    Results<LspHover> hovers;
    client.hover(m_file, {0, 0}, hovers.handler());

    // More than fits into the pipe, so the rest stays in the queue.
    client.changeDocument(m_file, QString(2'000'000, QLatin1Char('x')));
    client.changeDocument(m_file, QStringLiteral("one more"));
    QCOMPARE(client.state(), State::Ready);
    QTRY_COMPARE(client.state(), State::Failed);
    QCOMPARE(client.errorString(), QStringLiteral("The language server does not read its input."));
    QCOMPARE(hovers.list.size(), 1);
    QCOMPARE(hovers.list.at(0).error().kind, Kind::Stopped);
}

void TstLspClient::startFailures_data()
{
    QTest::addColumn<QStringList>("command");
    QTest::addColumn<QString>("reason");

    QTest::newRow("missing path") << QStringList(QStringLiteral("/does/not/exist"))
                                  << QStringLiteral("Language server not found: /does/not/exist");
    QTest::newRow("not in the PATH")
        << QStringList(QStringLiteral("aiditor-no-such-server"))
        << QStringLiteral("Language server not found: aiditor-no-such-server");
    QTest::newRow("no command") << QStringList() << QStringLiteral("Language server not found: ");
    QTest::newRow("ends at once") << QStringList({QStringLiteral(PYTHON3_EXECUTABLE),
                                                  QStringLiteral("-c"),
                                                  QStringLiteral("raise SystemExit('no config')")})
                                  << QStringLiteral(
                                         "The language server ended with exit code 1.\nno config");
}

void TstLspClient::startFailures()
{
    QFETCH(QStringList, command);
    QFETCH(QString, reason);
    LspServerConfig broken = config();
    broken.command = command;
    LspClient client(broken);
    client.start();
    QTRY_COMPARE(client.state(), State::Failed);
    QCOMPARE(client.errorString(), reason);
}

void TstLspClient::silentStartFails()
{
    LspServerConfig silent = config({QStringLiteral("--mute")});
    silent.startTimeout = 1ms;
    LspClient client(silent);
    client.start();
    QTRY_COMPARE(client.state(), State::Failed);
    QCOMPARE(client.errorString(), QStringLiteral("The language server did not start: "
                                                  "The language server did not answer in time."));
}

void TstLspClient::stopFailsPendingRequests()
{
    LspClient client(config());
    start(client);
    client.openDocument(m_file, QStringLiteral("cpp"), QStringLiteral("!defer"));
    Results<LspHover> hovers;
    client.hover(m_file, {0, 0}, hovers.handler());
    client.stop();
    QCOMPARE(hovers.list.size(), 1);
    QCOMPARE(hovers.list.at(0).error().kind, Kind::Stopped);
    QTRY_COMPARE(client.state(), State::Stopped);
    QCOMPARE(hovers.list.size(), 1);
}

void TstLspClient::stopKillsStubbornServer()
{
    LspServerConfig stubborn = config({QStringLiteral("--ignore-exit")});
    stubborn.stopTimeout = 1ms;
    LspClient client(stubborn);
    start(client);
    client.stop();
    QTRY_COMPARE(client.state(), State::Stopped);
    QVERIFY(client.errorString().isEmpty());
}

void TstLspClient::deletedClientLeavesNoProcess()
{
    int calls = 0;
    QPointer<QProcess> process;
    {
        LspClient client(config({QStringLiteral("--ignore-exit")}));
        start(client);
        client.openDocument(m_file, QStringLiteral("cpp"), QStringLiteral("!freeze"));
        client.hover(m_file, {0, 0}, [&calls](const LspResult<LspHover> &) { ++calls; });
        process = client.findChild<QProcess *>();
        QVERIFY(process);
    }
    QVERIFY(process); // not waited for
    QTRY_VERIFY(!process);
    QCOMPARE(calls, 0);
}

// --- Sandbox -----------------------------------------------------------------

void TstLspClient::sandboxedServerRunsInBwrap()
{
    // A PATH with nothing in it, then with a bwrap that only notes its arguments
    // and refuses, like the real one without user namespaces.
    const ScopedVariable path("PATH", QFile::encodeName(m_dir->path()));
    LspServerConfig sandboxed = config();
    sandboxed.sandboxed = true;
    sandboxed.readOnlyPaths = {QStringLiteral("/srv/tools")};
    LspClient client(sandboxed);
    client.start();
    QCOMPARE(client.state(), State::Failed);
    QVERIFY(client.errorString().contains(QStringLiteral("Bubblewrap")));
    QVERIFY(received().isEmpty());

    QFile bwrap(m_dir->filePath(QStringLiteral("bwrap")));
    QVERIFY(bwrap.open(QIODevice::WriteOnly));
    bwrap.write("#!/bin/sh\nprintf '%s\\n' \"$@\" > arguments\necho 'no namespaces' >&2\nexit 1\n");
    bwrap.close();
    QVERIFY(bwrap.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
    client.start();
    QTRY_COMPARE(client.state(), State::Failed);
    QVERIFY(client.errorString().endsWith(QStringLiteral("\nno namespaces")));

    QFile file(m_dir->filePath(QStringLiteral("arguments")));
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QStringList arguments =
        QString::fromUtf8(file.readAll().trimmed()).split(QLatin1Char('\n'));
    QVERIFY(arguments.contains(QStringLiteral("--unshare-all")));
    QVERIFY(!arguments.contains(QStringLiteral("--share-net")));
    const QString project = m_dir->path();
    const QString mounts = arguments.join(QLatin1Char(' '));
    QVERIFY(mounts.contains(QStringLiteral("--ro-bind %1 %1 ").arg(project)));
    QVERIFY(mounts.contains(QStringLiteral("--ro-bind-try /srv/tools /srv/tools ")));
    QVERIFY(!arguments.contains(QStringLiteral("--bind")));
    QVERIFY(!arguments.contains(QStringLiteral("--bind-try")));
    QCOMPARE(arguments.last(sandboxed.command.size()), sandboxed.command);
}

void TstLspClient::secretsStayOutOfEnvironment()
{
    const ScopedVariable secret("AIDITOR_TEST_SECRET", "hunter2");
    LspServerConfig printing = config();
    printing.command = {QStringLiteral(PYTHON3_EXECUTABLE), QStringLiteral("-c"),
                        QStringLiteral("import os; raise SystemExit("
                                       "f\"{os.environ.get('AIDITOR_TEST_SECRET')} "
                                       "{'PATH' in os.environ}\")")};
    LspClient client(printing);
    client.start();
    QTRY_COMPARE(client.state(), State::Failed);
    QVERIFY2(client.errorString().endsWith(QStringLiteral("\nNone True")),
             qPrintable(client.errorString()));
}

QTEST_GUILESS_MAIN(TstLspClient)
#include "tst_lspclient.moc"
