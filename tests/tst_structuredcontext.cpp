// The structured context of a cursor position, from the syntax tree and from
// the language server in fixtures/fake_lsp_server.py.
#include <QtTest>

#include "context/StructuredContext.h"
#include "lsp/LspClient.h"

#include <memory>
#include <optional>

using Kind = SyntaxSymbol::Kind;
using State = LspClient::State;

namespace {

const QString kCpp = QStringLiteral("cpp");
// The server reports each line with the word "error".
const QString kSource = QStringLiteral(R"(// Größe 😀
class Box {
public:
    int size() const { return m_size; } // error: unused
private:
    int m_size;
};

int twice(const Box &box)
{
    return 2 * box.size();
}
)");

#ifdef AIDITOR_TREE_SITTER_CPP
constexpr bool kHasGrammar = true;
#else
constexpr bool kHasGrammar = false;
#endif

// The contexts in the order they arrive.
struct Contexts {
    QList<StructuredContext> list;

    StructuredContextProvider::Handler handler()
    {
        return [this](const StructuredContext &context) {
            QCOMPARE(QThread::currentThread(), QCoreApplication::instance()->thread());
            list.append(context);
        };
    }
};

// The parts for a cursor in the body of twice().
void checkSyntaxParts(const StructuredContext &context)
{
    QCOMPARE(context.scope.has_value(), kHasGrammar);
    QCOMPARE(context.signatures.has_value(), kHasGrammar);
    if (!kHasGrammar)
        return;
    QCOMPARE(context.scope->kind, Kind::Function);
    QCOMPARE(context.scope->name, QStringLiteral("twice"));
    QCOMPARE(kSource.mid(context.scope->start, context.scope->length),
             QStringLiteral("int twice(const Box &box)\n{\n    return 2 * box.size();\n}"));

    QStringList signatures;
    for (const SyntaxSymbol &symbol : *context.signatures)
        signatures.append(symbol.signature);
    QCOMPARE(signatures,
             QStringList({QStringLiteral("class Box"), QStringLiteral("int size() const"),
                          QStringLiteral("int twice(const Box &box)")}));
}

} // namespace

class TstStructuredContext : public QObject {
    Q_OBJECT

private slots:
    void init();
    void cleanup();

    void allParts();
    void withoutServer_data();
    void withoutServer();
    void withoutGrammar();
    void cursorPositions_data();
    void cursorPositions();
    void clientDeletedMeanwhile();
    void deletedProviderDropsRequests();

private:
    std::unique_ptr<LspClient> newClient(const QStringList &command) const;
    std::unique_ptr<LspClient> newServer(const QStringList &options = {}) const;
    CodePosition inTwice() const;

    std::optional<QTemporaryDir> m_dir;
    QString m_file;
};

void TstStructuredContext::init()
{
    m_dir.emplace();
    QVERIFY(m_dir->isValid());
    m_file = m_dir->filePath(QStringLiteral("box.cpp"));
}

void TstStructuredContext::cleanup()
{
    m_dir.reset();
}

std::unique_ptr<LspClient> TstStructuredContext::newClient(const QStringList &command) const
{
    LspServerConfig config;
    config.command = command;
    config.projectRoot = m_dir->path();
    config.sandboxed = false; // it cannot start where user namespaces are switched off
    return std::make_unique<LspClient>(config);
}

std::unique_ptr<LspClient> TstStructuredContext::newServer(const QStringList &options) const
{
    return newClient(QStringList{QStringLiteral(PYTHON3_EXECUTABLE),
                                 QStringLiteral(FIXTURES_DIR "/fake_lsp_server.py")} +
                     options);
}

// Right behind "size" in the body of twice().
CodePosition TstStructuredContext::inTwice() const
{
    return {m_file, kCpp, kSource, int(kSource.indexOf(QStringLiteral("();\n}")))};
}

void TstStructuredContext::allParts()
{
    const auto client = newServer();
    client->openDocument(m_file, kCpp, kSource);
    client->start();
    QTRY_COMPARE(client->state(), State::Ready);

    StructuredContextProvider provider;
    Contexts contexts;
    provider.request(inTwice(), client.get(), contexts.handler());
    QCOMPARE(contexts.list.size(), 0); // never from within the call
    QTRY_COMPARE(contexts.list.size(), 1);

    const StructuredContext &context = contexts.list.at(0);
    checkSyntaxParts(context);
    QVERIFY(context.references);
    QCOMPARE(*context.references,
             QList<LspLocation>({{m_file, {{3, 8}, {3, 12}}}, {m_file, {{10, 19}, {10, 23}}}}));
    QVERIFY(context.diagnostics);
    QCOMPARE(*context.diagnostics,
             QList<LspDiagnostic>(
                 {{{{3, 43}, {3, 48}},
                   LspDiagnostic::Severity::Warning,
                   QStringLiteral("int size() const { return m_size; } // error: unused"),
                   QStringLiteral("fake"),
                   QStringLiteral("7")}}));
}

void TstStructuredContext::withoutServer_data()
{
    QTest::addColumn<QString>("server");
    QTest::addColumn<State>("state");

    QTest::newRow("none") << QString() << State::Stopped;
    QTest::newRow("starting") << QStringLiteral("mute") << State::Starting;
    QTest::newRow("failed") << QStringLiteral("missing") << State::Failed;
}

void TstStructuredContext::withoutServer()
{
    QFETCH(QString, server);
    QFETCH(State, state);
    std::unique_ptr<LspClient> client;
    if (server == QLatin1String("mute"))
        client = newServer({QStringLiteral("--mute")});
    else if (!server.isEmpty())
        client = newClient({m_dir->filePath(server)});
    if (client) {
        client->openDocument(m_file, kCpp, kSource);
        client->start();
        QCOMPARE(client->state(), state);
    }

    StructuredContextProvider provider;
    Contexts contexts;
    provider.request(inTwice(), client.get(), contexts.handler());
    QCOMPARE(contexts.list.size(), 0);
    QTRY_COMPARE(contexts.list.size(), 1);
    checkSyntaxParts(contexts.list.at(0));
    QVERIFY(!contexts.list.at(0).references);
    QVERIFY(!contexts.list.at(0).diagnostics);
}

void TstStructuredContext::withoutGrammar()
{
    const auto client = newServer();
    client->openDocument(m_file, kCpp, kSource);
    client->start();
    QTRY_COMPARE(client->state(), State::Ready);

    StructuredContextProvider provider;
    Contexts contexts;
    CodePosition position = inTwice();
    position.languageId = QStringLiteral("no such language");
    provider.request(position, client.get(), contexts.handler());
    QTRY_COMPARE(contexts.list.size(), 1);
    const StructuredContext &context = contexts.list.at(0);
    QVERIFY(!context.scope);
    QVERIFY(!context.signatures);
    QVERIFY(context.references);
    QCOMPARE(context.references->size(), 2);
    QVERIFY(context.diagnostics);
    QCOMPARE(context.diagnostics->size(), 1);
}

void TstStructuredContext::cursorPositions_data()
{
    QTest::addColumn<int>("offset");
    QTest::addColumn<bool>("onName");

    // In "int sum;\n\nsum = 1;\n".
    QTest::newRow("before a name") << 4 << true;
    QTest::newRow("in a name") << 5 << true;
    QTest::newRow("behind a name") << 7 << true;
    QTest::newRow("start of a line") << 10 << true;
    QTest::newRow("empty line") << 9 << false;
    QTest::newRow("end of the text") << 19 << false;
    QTest::newRow("behind the text") << 1000 << false;
    QTest::newRow("before the text") << -1 << false;
}

void TstStructuredContext::cursorPositions()
{
    QFETCH(int, offset);
    QFETCH(bool, onName);
    const QString text = QStringLiteral("int sum;\n\nsum = 1;\n");
    const auto client = newServer();
    client->openDocument(m_file, kCpp, text);
    client->start();
    QSignalSpy published(client.get(), &LspClient::diagnosticsPublished);
    QTRY_COMPARE(published.size(), 1);

    StructuredContextProvider provider;
    Contexts contexts;
    provider.request({m_file, kCpp, text, offset}, client.get(), contexts.handler());
    QTRY_COMPARE(contexts.list.size(), 1);
    const StructuredContext &context = contexts.list.at(0);
    QVERIFY(!context.scope);
    QCOMPARE(context.references.has_value(), onName);
    if (onName)
        QCOMPARE(*context.references,
                 QList<LspLocation>({{m_file, {{0, 4}, {0, 7}}}, {m_file, {{2, 0}, {2, 3}}}}));
    // Checked and fine, which is not the same as not checked.
    QVERIFY(context.diagnostics);
    QVERIFY(context.diagnostics->isEmpty());
}

void TstStructuredContext::clientDeletedMeanwhile()
{
    auto client = newServer();
    const QString other = m_dir->filePath(QStringLiteral("other.cpp"));
    client->openDocument(m_file, kCpp, kSource);
    client->openDocument(other, kCpp, QStringLiteral("!freeze"));
    client->start();
    QTRY_COMPARE(client->state(), State::Ready);
    client->hover(other, {0, 0}, [](const LspResult<LspHover> &) {});

    StructuredContextProvider provider;
    Contexts contexts;
    provider.request(inTwice(), client.get(), contexts.handler());
    client.reset();
    QCOMPARE(contexts.list.size(), 0);
    QTRY_COMPARE(contexts.list.size(), 1);
    checkSyntaxParts(contexts.list.at(0));
    QVERIFY(!contexts.list.at(0).references);
    QVERIFY(!contexts.list.at(0).diagnostics);
}

void TstStructuredContext::deletedProviderDropsRequests()
{
    const auto client = newServer();
    client->openDocument(m_file, kCpp, kSource);
    client->start();
    QTRY_COMPARE(client->state(), State::Ready);

    Contexts contexts;
    {
        StructuredContextProvider provider;
        provider.request(inTwice(), client.get(), contexts.handler()); // waits for the server
        provider.request(inTwice(), nullptr, contexts.handler());      // is being parsed
    }
    bool answered = false; // after the references, since the server keeps the order
    client->hover(m_file, {0, 0}, [&](const LspResult<LspHover> &) { answered = true; });
    QTRY_VERIFY(answered);
    QCOMPARE(contexts.list.size(), 0);
}

QTEST_GUILESS_MAIN(TstStructuredContext)
#include "tst_structuredcontext.moc"
