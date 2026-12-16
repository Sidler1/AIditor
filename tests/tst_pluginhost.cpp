// Tests for the assistant API of PluginHost (assistant.toolCall). A Python
// plugin relays the calls, so they take the way of a real plugin: process,
// JSON-RPC, permission check, worker thread and back.
#include <QtTest>

#include <QJsonArray>
#include <QJsonObject>
#include <QSettings>
#include <QStandardPaths>

#include "plugins/HostServices.h"
#include "plugins/PluginHost.h"
#include "plugins/PluginProcess.h"

#include <sys/stat.h>
#include <unistd.h>

#include <memory>

namespace {

const QString kPlugin = QStringLiteral("hostapi");
const QString kReadOnlyPlugin = QStringLiteral("hostapi-readonly");
const QString kRun = QStringLiteral("r-1");
const QString kSecret = QStringLiteral("TOP-SECRET");

struct FakeServices : HostServices {
    QString root;

    QString projectRootPath() const override
    {
        return root;
    }
    QString activeFilePath() const override
    {
        return {};
    }
    QString activeFileText() const override
    {
        return {};
    }
    QString selectedText() const override
    {
        return {};
    }
    void insertAtCursor(const QString &) override {}
    void showMessage(const QString &) override {}
};

QString codeOf(const QJsonObject &reply)
{
    return reply[QStringLiteral("result")][QStringLiteral("code")].toString();
}

QString textOf(const QJsonObject &reply)
{
    return reply[QStringLiteral("result")][QStringLiteral("text")].toString();
}

bool okOf(const QJsonObject &reply)
{
    return reply[QStringLiteral("result")][QStringLiteral("ok")].toBool();
}

int rpcErrorOf(const QJsonObject &reply)
{
    return reply[QStringLiteral("error")][QStringLiteral("code")].toInt();
}

} // namespace

class TstPluginHost : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void cleanup();

    void readsFile();
    void readsLineRange();
    void readNormalizesLineEndings();
    void readEscapesFrame();
    void readStopsAtLineLimit();
    void readStopsAtByteLimit();
    void readRefusesUnreadable_data();
    void readRefusesUnreadable();
    void listsFiles_data();
    void listsFiles();
    void listStopsAtLimit();

    void refusesEscape_data();
    void refusesEscape();

    void editIsOnlyProposed_data();
    void editIsOnlyProposed();
    void editNeedsReviewer();
    void editLimitsPerRun();

    void memoryReachesCore_data();
    void memoryReachesCore();
    void memoryIsOffWithoutHandler();
    void outsideContentSticksToRun();

    void refusesArguments_data();
    void refusesArguments();
    void rpcErrors_data();
    void rpcErrors();
    void permissionIsRequired();
    void runBelongsToOnePlugin();
    void repeatedCallRunsOnce();
    void callLimitPerRun();
    void endedRunAnswersOpenCalls();
    void projectChangeEndsRun();
    void handlerMayEndRun();

private:
    using Reply = std::shared_ptr<QJsonObject>; // empty until the host answered

    void writeFile(const QString &relative, const QByteArray &content);
    QByteArray contentOf(const QString &relative) const;
    QStringList projectFiles() const;
    Reply sendParams(const QJsonObject &params, const QString &plugin = kPlugin);
    QJsonObject callParams(const QString &tool, const QJsonObject &arguments);
    QJsonObject wait(const Reply &reply);
    QJsonObject call(const QString &tool, const QJsonObject &arguments);

    QTemporaryDir m_environment;
    std::unique_ptr<QTemporaryDir> m_dir; // holds proj/ and outside/
    QString m_root;
    FakeServices m_services;
    std::unique_ptr<PluginHost> m_host;
    QList<EditProposal> m_edits;
    int m_nextCall = 0;
};

void TstPluginHost::initTestCase()
{
    const QString python = QStandardPaths::findExecutable(QStringLiteral("python3"));
    if (python.isEmpty())
        QSKIP("python3 is needed to run the fixture plugin");

    // Neither read nor change the settings and plugins of the user.
    QVERIFY(m_environment.isValid());
    qputenv("XDG_CONFIG_HOME", QFile::encodeName(m_environment.path()));
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_environment.path());
    QCoreApplication::setOrganizationName(QStringLiteral("AIditorTest"));
    QCoreApplication::setApplicationName(QStringLiteral("tst_pluginhost"));

    // A PATH without bwrap: the sandbox is not under test, and it cannot start
    // where user namespaces are switched off.
    const QString bin = m_environment.filePath(QStringLiteral("bin"));
    QVERIFY(QDir().mkpath(bin));
    QVERIFY(QFile::link(python, bin + QStringLiteral("/python3")));
    qputenv("PATH", QFile::encodeName(bin));
    qputenv("AIDITOR_PLUGIN_PATH", AIDITOR_FIXTURES);

    QSettings settings;
    const QStringList all{QStringLiteral("assistant.context"), QStringLiteral("assistant.edit"),
                          QStringLiteral("assistant.memory")};
    for (const QString &id : {kPlugin, kReadOnlyPlugin})
        settings.setValue(QStringLiteral("plugins/%1/approvedPermissions").arg(id), all);
}

void TstPluginHost::init()
{
    m_dir = std::make_unique<QTemporaryDir>();
    QVERIFY(m_dir->isValid());
    const QString base = QFileInfo(m_dir->path()).canonicalFilePath();
    m_root = base + QStringLiteral("/proj");
    writeFile(QStringLiteral("main.cpp"), "int main()\n{\n    return 0;\n}\n");
    writeFile(QStringLiteral("../outside/secret.txt"), kSecret.toUtf8());

    m_services.root = m_root;
    m_edits.clear();
    m_host = std::make_unique<PluginHost>(&m_services);
    m_host->discoverPlugins();
    QVERIFY(m_host->startPlugin(kPlugin, nullptr));
    QTRY_VERIFY(m_host->runningPlugin(kPlugin) && m_host->runningPlugin(kPlugin)->isRunning());
    QVERIFY(m_host->beginRun(kPlugin, kRun,
                             {QStringLiteral("read_file"), QStringLiteral("list_files"),
                              QStringLiteral("propose_edit"), QStringLiteral("memory_add"),
                              QStringLiteral("memory_update"), QStringLiteral("memory_archive")}));
    connect(m_host.get(), &PluginHost::editProposed, this,
            [this](const EditProposal &proposal) { m_edits.append(proposal); });
}

void TstPluginHost::cleanup()
{
    m_host.reset();
    m_dir.reset();
}

void TstPluginHost::writeFile(const QString &relative, const QByteArray &content)
{
    const QString path = QDir::cleanPath(m_root + QLatin1Char('/') + relative);
    QVERIFY(QDir().mkpath(QFileInfo(path).path()));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(content), content.size());
}

QByteArray TstPluginHost::contentOf(const QString &relative) const
{
    QFile file(m_root + QLatin1Char('/') + relative);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray("<missing>");
}

QStringList TstPluginHost::projectFiles() const
{
    QStringList files;
    QDirIterator it(m_root, QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot,
                    QDirIterator::Subdirectories);
    while (it.hasNext())
        files << it.next();
    files.sort();
    return files;
}

TstPluginHost::Reply TstPluginHost::sendParams(const QJsonObject &params, const QString &plugin)
{
    const auto reply = std::make_shared<QJsonObject>();
    m_host->runningPlugin(plugin)->sendRequest(
        QStringLiteral("fixture.call"),
        {{QStringLiteral("method"), QStringLiteral("assistant.toolCall")},
         {QStringLiteral("params"), params}},
        [reply](const QJsonValue &result, const QJsonObject &) { *reply = result.toObject(); });
    return reply;
}

QJsonObject TstPluginHost::callParams(const QString &tool, const QJsonObject &arguments)
{
    return {{QStringLiteral("run"), kRun},
            {QStringLiteral("call"), QStringLiteral("call-%1").arg(++m_nextCall)},
            {QStringLiteral("name"), tool},
            {QStringLiteral("arguments"), arguments}};
}

QJsonObject TstPluginHost::wait(const Reply &reply)
{
    if (!QTest::qWaitFor([&reply] { return !reply->isEmpty(); }, 10'000))
        qWarning("no answer from the host");
    return *reply;
}

QJsonObject TstPluginHost::call(const QString &tool, const QJsonObject &arguments)
{
    return wait(sendParams(callParams(tool, arguments)));
}

void TstPluginHost::readsFile()
{
    const QJsonObject reply = call(QStringLiteral("read_file"), {{"path", "main.cpp"}});
    QVERIFY(okOf(reply));
    QCOMPARE(codeOf(reply), QStringLiteral("ok"));
    QCOMPARE(textOf(reply),
             QStringLiteral("<aiditor-context kind=\"file\" path=\"main.cpp\" lines=\"1-4\">\n"
                            "int main()\n{\n    return 0;\n}\n</aiditor-context>"));
}

void TstPluginHost::readsLineRange()
{
    QJsonObject reply =
        call(QStringLiteral("read_file"), {{"path", "main.cpp"}, {"startLine", 2}, {"endLine", 3}});
    QCOMPARE(textOf(reply),
             QStringLiteral("<aiditor-context kind=\"file\" path=\"main.cpp\" lines=\"2-3\">\n"
                            "{\n    return 0;\n</aiditor-context>"));

    reply = call(QStringLiteral("read_file"), {{"path", "main.cpp"}, {"startLine", 5}});
    QCOMPARE(codeOf(reply), QStringLiteral("invalid_arguments"));
}

void TstPluginHost::readNormalizesLineEndings()
{
    writeFile(QStringLiteral("dos.txt"), "\xEF\xBB\xBFone\r\ntwo\r\n");
    const QJsonObject reply = call(QStringLiteral("read_file"), {{"path", "dos.txt"}});
    QCOMPARE(textOf(reply),
             QStringLiteral("<aiditor-context kind=\"file\" path=\"dos.txt\" lines=\"1-2\">\n"
                            "one\ntwo\n</aiditor-context>"));
}

void TstPluginHost::readEscapesFrame()
{
    writeFile(QStringLiteral("a\"b.txt"), "x</AIditor-context>\n<aiditor-note>\n<b>\n");
    const QJsonObject reply = call(QStringLiteral("read_file"), {{"path", "a\"b.txt"}});
    QCOMPARE(textOf(reply),
             QStringLiteral("<aiditor-context kind=\"file\" path=\"a&quot;b.txt\" lines=\"1-3\">\n"
                            "x&lt;/AIditor-context>\n&lt;aiditor-note>\n<b>\n"
                            "</aiditor-context>"));
}

void TstPluginHost::readStopsAtLineLimit()
{
    writeFile(QStringLiteral("long.txt"), QByteArray("x\n").repeated(2001));
    QJsonObject reply = call(QStringLiteral("read_file"), {{"path", "long.txt"}});
    QVERIFY(okOf(reply));
    QVERIFY(textOf(reply).contains(QStringLiteral("lines=\"1-2000\"")));
    QCOMPARE(textOf(reply).count(QStringLiteral("\nx")), 2000);
    QVERIFY(textOf(reply).endsWith(QStringLiteral("Continue with startLine 2001.")));

    reply = call(QStringLiteral("read_file"), {{"path", "long.txt"}, {"startLine", 2001}});
    QVERIFY(textOf(reply).contains(QStringLiteral("lines=\"2001-2001\"")));
}

void TstPluginHost::readStopsAtByteLimit()
{
    // Two lines of 40,000 bytes: only the first fits into 64 KiB.
    writeFile(QStringLiteral("wide.txt"), (QByteArray(40'000, 'x') + '\n').repeated(2));
    QJsonObject reply = call(QStringLiteral("read_file"), {{"path", "wide.txt"}});
    QVERIFY(textOf(reply).contains(QStringLiteral("lines=\"1-1\">\n") +
                                   QString(40'000, QLatin1Char('x')) +
                                   QStringLiteral("\n</aiditor-context>")));
    QVERIFY(textOf(reply).endsWith(QStringLiteral("Continue with startLine 2.")));

    // One line that is too long: 1 + 2 * 32,767 = 65,535 bytes fit, and the
    // last one must not be half of an "ä".
    writeFile(QStringLiteral("one.txt"), "x" + QByteArray("\xC3\xA4").repeated(40'000));
    reply = call(QStringLiteral("read_file"), {{"path", "one.txt"}});
    QCOMPARE(textOf(reply).count(QChar(0xE4)), 32'767);
    QVERIFY(!textOf(reply).contains(QChar(QChar::ReplacementCharacter)));
    QVERIFY(textOf(reply).endsWith(QStringLiteral("Line 1 is too long and was cut.")));
}

void TstPluginHost::readRefusesUnreadable_data()
{
    QTest::addColumn<QString>("path");
    QTest::addColumn<QString>("code");

    QTest::newRow("missing") << "missing.txt" << "not_found";
    QTest::newRow("folder") << "folder" << "path_refused";
    QTest::newRow("fifo") << "fifo" << "path_refused"; // must not block either
    QTest::newRow("binary") << "binary" << "not_allowed";
    QTest::newRow("not UTF-8") << "latin1.txt" << "not_allowed";
    QTest::newRow("over 8 MiB") << "huge.txt" << "limit_reached";
}

void TstPluginHost::readRefusesUnreadable()
{
    QFETCH(QString, path);
    QFETCH(QString, code);
    QVERIFY(QDir(m_root).mkdir(QStringLiteral("folder")));
    QCOMPARE(::mkfifo(QFile::encodeName(m_root + QStringLiteral("/fifo")).constData(), 0600), 0);
    writeFile(QStringLiteral("binary"), QByteArray("a\0b", 3));
    writeFile(QStringLiteral("latin1.txt"), "\xE4");
    writeFile(QStringLiteral("huge.txt"), {});
    QVERIFY(QFile::resize(m_root + QStringLiteral("/huge.txt"), 8 * 1024 * 1024 + 1)); // sparse

    const QJsonObject reply = call(QStringLiteral("read_file"), {{"path", path}});
    QVERIFY(!okOf(reply));
    QCOMPARE(codeOf(reply), code);
}

void TstPluginHost::listsFiles_data()
{
    QTest::addColumn<QJsonObject>("arguments");
    QTest::addColumn<QString>("expected");

    QTest::newRow("all") << QJsonObject{}
                         << "main.cpp\nsrc/a.cpp\nsrc/a.h\nsrc/util/b.cpp\nsrc/util/deep/c.cpp";
    QTest::newRow("folder") << QJsonObject{{"folder", "src/util"}}
                            << "src/util/b.cpp\nsrc/util/deep/c.cpp";
    QTest::newRow("name pattern") << QJsonObject{{"glob", "?.h"}} << "src/a.h";
    QTest::newRow("star stays in folder") << QJsonObject{{"glob", "src/*.cpp"}} << "src/a.cpp";
    QTest::newRow("two stars cross folders") << QJsonObject{{"glob", "src/**/*.cpp"}}
                                             << "src/a.cpp\nsrc/util/b.cpp\nsrc/util/deep/c.cpp";
    QTest::newRow("pattern starts at folder")
        << QJsonObject{{"folder", "src"}, {"glob", "util/*"}} << "src/util/b.cpp";
    QTest::newRow("no match") << QJsonObject{{"glob", "*.rs"}} << "No files found.";
}

void TstPluginHost::listsFiles()
{
    QFETCH(QJsonObject, arguments);
    QFETCH(QString, expected);
    for (const char *path : {"src/a.cpp", "src/a.h", "src/util/b.cpp", "src/util/deep/c.cpp",
                             // None of these may show up:
                             ".git/config", "src/.env", "src/.env.local", "src/server.PEM",
                             "src/tls.key", "id_rsa", ".ssh/known_hosts", ".aws/config"})
        writeFile(QString::fromUtf8(path), "x");
    QVERIFY(QFile::link(m_root + QStringLiteral("/../outside"), m_root + QStringLiteral("/link")));
    QVERIFY(QFile::link(m_root, m_root + QStringLiteral("/src/loop")));

    const QJsonObject reply = call(QStringLiteral("list_files"), arguments);
    QVERIFY(okOf(reply));
    QCOMPARE(textOf(reply), expected);
}

void TstPluginHost::listStopsAtLimit()
{
    for (int i = 0; i < 1001; ++i)
        writeFile(QStringLiteral("many/%1.txt").arg(i), {});
    const QJsonObject reply = call(QStringLiteral("list_files"), {{"folder", "many"}});
    QCOMPARE(textOf(reply).count(QStringLiteral(".txt")), 1000);
    QVERIFY(textOf(reply).contains(QStringLiteral("Cut after 1000 files.")));
}

void TstPluginHost::refusesEscape_data()
{
    QTest::addColumn<QString>("tool");
    QTest::addColumn<QString>("path");

    const QList<std::pair<const char *, const char *>> files{
        {"parent", "../outside/secret.txt"},
        {"parent behind folder", "src/../../outside/secret.txt"},
        {"absolute", "/etc/passwd"},
        {"linked file", "link.txt"},
        {"linked folder", "link/secret.txt"},
        {"new file behind link", "link/new.txt"},
        {"git", ".git/config"},
        {"git in other case", "src/.GIT/config"},
        {"link to git", "innocent/config"},
    };
    for (const char *tool : {"read_file", "propose_edit"}) {
        for (const auto &[name, path] : files)
            QTest::addRow("%s: %s", tool, name) << tool << path;
    }
    for (const char *path :
         {".env", "src/.env.local", "src/server.PEM", "id_rsa", ".ssh/config", "linked-env"})
        QTest::addRow("read_file: %s", path) << "read_file" << path;
    for (const char *path : {"..", "/", "link", ".git", "innocent", ".ssh"})
        QTest::addRow("list_files: %s", path) << "list_files" << path;
}

void TstPluginHost::refusesEscape()
{
    QFETCH(QString, tool);
    QFETCH(QString, path);
    for (const char *file : {".git/config", "src/.GIT/config", ".env", "src/.env.local",
                             "src/server.PEM", "id_rsa", ".ssh/config"})
        writeFile(QString::fromUtf8(file), kSecret.toUtf8());
    const QList<std::pair<QString, QString>> links{
        {QStringLiteral("../outside/secret.txt"), QStringLiteral("link.txt")},
        {QStringLiteral("../outside"), QStringLiteral("link")},
        {QStringLiteral(".git"), QStringLiteral("innocent")},
        {QStringLiteral(".env"), QStringLiteral("linked-env")},
    };
    for (const auto &[target, name] : links)
        QVERIFY(QFile::link(target, m_root + QLatin1Char('/') + name));
    const QStringList before = projectFiles();

    QJsonObject arguments{{tool == QLatin1String("list_files") ? "folder" : "path", path}};
    if (tool == QLatin1String("propose_edit"))
        arguments.insert(QStringLiteral("content"), QStringLiteral("overwritten"));
    const QJsonObject reply = call(tool, arguments);

    QVERIFY(!okOf(reply));
    QCOMPARE(codeOf(reply), QStringLiteral("path_refused"));
    QVERIFY(!textOf(reply).contains(kSecret));
    QVERIFY(m_edits.isEmpty());
    QCOMPARE(projectFiles(), before);
    QCOMPARE(contentOf(QStringLiteral("../outside/secret.txt")), kSecret.toUtf8());
    QVERIFY(!QFile::exists(m_root + QStringLiteral("/../outside/new.txt")));
}

void TstPluginHost::editIsOnlyProposed_data()
{
    QTest::addColumn<QJsonObject>("arguments");
    QTest::addColumn<QString>("path");

    const QJsonArray edits{QJsonObject{{"oldText", "return 0;"}, {"newText", "return 1;"}}};
    QTest::newRow("content") << QJsonObject{{"path", "main.cpp"}, {"content", "new"}} << "main.cpp";
    QTest::newRow("empty content")
        << QJsonObject{{"path", "main.cpp"}, {"content", ""}} << "main.cpp";
    QTest::newRow("edits") << QJsonObject{{"path", "src/../main.cpp"}, {"edits", edits}}
                           << "main.cpp";
    QTest::newRow("new file") << QJsonObject{{"path", "src/new.cpp"}, {"content", "new"}}
                              << "src/new.cpp";
}

void TstPluginHost::editIsOnlyProposed()
{
    QFETCH(QJsonObject, arguments);
    QFETCH(QString, path);
    const QStringList before = projectFiles();

    const QJsonObject reply = call(QStringLiteral("propose_edit"), arguments);
    QVERIFY(okOf(reply));
    QCOMPARE(codeOf(reply), QStringLiteral("suggested"));
    QCOMPARE(textOf(reply),
             QStringLiteral("Suggested. The user will review the change to %1.").arg(path));

    QCOMPARE(m_edits.size(), 1);
    const EditProposal &proposal = m_edits.constFirst();
    QCOMPARE(proposal.pluginId, kPlugin);
    QCOMPARE(proposal.runId, kRun);
    QCOMPARE(proposal.path, path);
    QCOMPARE(proposal.absolutePath, m_root + QLatin1Char('/') + path);
    if (arguments.contains(QStringLiteral("content"))) {
        QVERIFY(proposal.content.has_value());
        QCOMPARE(*proposal.content, arguments.value(QStringLiteral("content")).toString());
        QVERIFY(proposal.edits.isEmpty());
    } else {
        QVERIFY(!proposal.content.has_value());
        QCOMPARE(proposal.edits.size(), 1);
        QCOMPARE(proposal.edits.constFirst().oldText, QStringLiteral("return 0;"));
        QCOMPARE(proposal.edits.constFirst().newText, QStringLiteral("return 1;"));
    }

    // Nothing was written, created or left behind.
    QCOMPARE(projectFiles(), before);
    QCOMPARE(contentOf(QStringLiteral("main.cpp")), "int main()\n{\n    return 0;\n}\n");
}

void TstPluginHost::editNeedsReviewer()
{
    m_host->disconnect(this);
    const QJsonObject reply =
        call(QStringLiteral("propose_edit"), {{"path", "main.cpp"}, {"content", "new"}});
    QVERIFY(!okOf(reply));
    QCOMPARE(codeOf(reply), QStringLiteral("not_allowed"));
    QCOMPARE(contentOf(QStringLiteral("main.cpp")), "int main()\n{\n    return 0;\n}\n");
}

void TstPluginHost::editLimitsPerRun()
{
    const QString tool = QStringLiteral("propose_edit");
    for (int i = 0; i < 20; ++i)
        QVERIFY(okOf(call(tool, {{"path", QStringLiteral("%1.txt").arg(i)}, {"content", ""}})));
    QCOMPARE(codeOf(call(tool, {{"path", "20.txt"}, {"content", ""}})),
             QStringLiteral("limit_reached"));

    // A file that is already part of the run is fine, up to 1 MiB in total.
    const QString quarter(255 * 1024, QLatin1Char('x'));
    for (int i = 0; i < 4; ++i)
        QVERIFY(okOf(call(tool, {{"path", "0.txt"}, {"content", quarter}})));
    QCOMPARE(codeOf(call(tool, {{"path", "0.txt"}, {"content", quarter}})),
             QStringLiteral("limit_reached"));
    QCOMPARE(m_edits.size(), 24);
}

void TstPluginHost::memoryReachesCore_data()
{
    QTest::addColumn<QString>("tool");
    QTest::addColumn<QJsonObject>("arguments");
    QTest::addColumn<int>("operation");

    using Operation = MemoryProposal::Operation;
    QTest::newRow("add") << "memory_add"
                         << QJsonObject{{"text", " A note \n"}, {"scope", "user"}, {"reason", "R"}}
                         << int(Operation::Add);
    QTest::newRow("update") << "memory_update"
                            << QJsonObject{{"id", "m-1"},
                                           {"version", 2},
                                           {"text", "A note"},
                                           {"reason", "R"}}
                            << int(Operation::Update);
    QTest::newRow("archive") << "memory_archive"
                             << QJsonObject{{"id", "m-1"}, {"version", 2}, {"reason", "R"}}
                             << int(Operation::Archive);
}

void TstPluginHost::memoryReachesCore()
{
    QFETCH(QString, tool);
    QFETCH(QJsonObject, arguments);
    QFETCH(int, operation);
    const QStringList before = projectFiles();
    QList<MemoryProposal> proposals;
    m_host->setMemoryHandler([&proposals](const MemoryProposal &proposal) {
        proposals.append(proposal);
        return ToolResult::error(QStringLiteral("version_conflict"), QStringLiteral("By the core"));
    });

    const QJsonObject reply = call(tool, arguments);
    // The answer is the core's, whatever it is.
    QVERIFY(!okOf(reply));
    QCOMPARE(codeOf(reply), QStringLiteral("version_conflict"));
    QCOMPARE(textOf(reply), QStringLiteral("By the core"));

    QCOMPARE(proposals.size(), 1);
    const MemoryProposal &proposal = proposals.constFirst();
    QCOMPARE(proposal.pluginId, kPlugin);
    QCOMPARE(proposal.runId, kRun);
    QCOMPARE(int(proposal.operation), operation);
    QCOMPARE(proposal.reason, QStringLiteral("R"));
    const bool add = tool == QLatin1String("memory_add");
    const bool archive = tool == QLatin1String("memory_archive");
    QCOMPARE(proposal.text, archive ? QString() : QStringLiteral("A note"));
    QCOMPARE(proposal.scope, add ? QStringLiteral("user") : QString());
    QCOMPARE(proposal.entryId, add ? QString() : QStringLiteral("m-1"));
    QCOMPARE(proposal.version, add ? 0 : 2);
    QVERIFY(!proposal.outsideContentSeen);
    QCOMPARE(projectFiles(), before);
}

void TstPluginHost::memoryIsOffWithoutHandler()
{
    const QJsonObject reply =
        call(QStringLiteral("memory_add"), {{"text", "A note"}, {"scope", "user"}, {"reason", ""}});
    QVERIFY(!okOf(reply));
    QCOMPARE(codeOf(reply), QStringLiteral("memory_off"));
}

void TstPluginHost::outsideContentSticksToRun()
{
    QList<bool> seen;
    m_host->setMemoryHandler([&seen](const MemoryProposal &proposal) {
        seen.append(proposal.outsideContentSeen);
        return ToolResult::success(QStringLiteral("suggested"), {});
    });
    const QJsonObject note{{"text", "A note"}, {"scope", "user"}, {"reason", ""}};

    wait(sendParams(callParams(QStringLiteral("memory_add"), note)));
    QJsonObject params = callParams(QStringLiteral("read_file"), {{"path", "main.cpp"}});
    params.insert(QStringLiteral("outsideContent"), QJsonObject{{"seen", true}});
    wait(sendParams(params));
    params = callParams(QStringLiteral("memory_add"), note);
    params.insert(QStringLiteral("outsideContent"), QJsonObject{{"seen", false}});
    wait(sendParams(params));
    QCOMPARE(seen, (QList<bool>{false, true}));
}

void TstPluginHost::refusesArguments_data()
{
    QTest::addColumn<QString>("tool");
    QTest::addColumn<QJsonObject>("arguments");
    QTest::addColumn<QString>("code");

    const QString invalid = QStringLiteral("invalid_arguments");
    const QString limit = QStringLiteral("limit_reached");
    const QJsonObject edit{{"oldText", "a"}, {"newText", "b"}};
    QJsonArray manyEdits;
    for (int i = 0; i < 101; ++i)
        manyEdits.append(edit);

    QTest::newRow("read: no path") << "read_file" << QJsonObject{} << invalid;
    QTest::newRow("read: path is a list")
        << "read_file" << QJsonObject{{"path", QJsonArray{"main.cpp"}}} << invalid;
    QTest::newRow("read: line 0") << "read_file"
                                  << QJsonObject{{"path", "main.cpp"}, {"startLine", 0}} << invalid;
    QTest::newRow("read: lines reversed")
        << "read_file" << QJsonObject{{"path", "main.cpp"}, {"startLine", 3}, {"endLine", 2}}
        << invalid;
    QTest::newRow("read: unknown argument")
        << "read_file" << QJsonObject{{"path", "main.cpp"}, {"root", "/"}} << invalid;
    QTest::newRow("list: missing folder")
        << "list_files" << QJsonObject{{"folder", "missing"}} << "not_found";
    QTest::newRow("list: long pattern")
        << "list_files" << QJsonObject{{"glob", QString(201, QLatin1Char('*'))}} << invalid;
    QTest::newRow("edit: neither")
        << "propose_edit" << QJsonObject{{"path", "main.cpp"}} << invalid;
    QTest::newRow("edit: both") << "propose_edit"
                                << QJsonObject{{"path", "main.cpp"},
                                               {"content", "x"},
                                               {"edits", QJsonArray{edit}}}
                                << invalid;
    QTest::newRow("edit: no edits")
        << "propose_edit" << QJsonObject{{"path", "main.cpp"}, {"edits", QJsonArray{}}} << invalid;
    QTest::newRow("edit: empty oldText")
        << "propose_edit"
        << QJsonObject{{"path", "main.cpp"},
                       {"edits", QJsonArray{QJsonObject{{"oldText", ""}, {"newText", "b"}}}}}
        << invalid;
    QTest::newRow("edit: too many")
        << "propose_edit" << QJsonObject{{"path", "main.cpp"}, {"edits", manyEdits}} << limit;
    QTest::newRow("edit: over 256 KiB")
        << "propose_edit"
        << QJsonObject{{"path", "main.cpp"}, {"content", QString(256 * 1024, QLatin1Char('x'))}}
        << limit;
    QTest::newRow("edit: edits in missing file")
        << "propose_edit" << QJsonObject{{"path", "missing.cpp"}, {"edits", QJsonArray{edit}}}
        << "not_found";
    QTest::newRow("edit: project folder")
        << "propose_edit" << QJsonObject{{"path", "."}, {"content", "x"}} << "path_refused";
    QTest::newRow("memory: blank text")
        << "memory_add" << QJsonObject{{"text", " \n"}, {"scope", "user"}, {"reason", ""}}
        << invalid;
    QTest::newRow("memory: 601 characters")
        << "memory_add"
        << QJsonObject{{"text", QString(601, QLatin1Char('x'))}, {"scope", "user"}, {"reason", ""}}
        << invalid;
    QTest::newRow("memory: long reason")
        << "memory_add"
        << QJsonObject{{"text", "x"}, {"scope", "user"}, {"reason", QString(201, QLatin1Char('x'))}}
        << invalid;
    QTest::newRow("memory: unknown scope")
        << "memory_add" << QJsonObject{{"text", "x"}, {"scope", "all"}, {"reason", ""}} << invalid;
    QTest::newRow("memory: no version")
        << "memory_archive" << QJsonObject{{"id", "m-1"}, {"reason", ""}} << invalid;
}

void TstPluginHost::refusesArguments()
{
    QFETCH(QString, tool);
    QFETCH(QJsonObject, arguments);
    QFETCH(QString, code);
    int memoryCalls = 0;
    m_host->setMemoryHandler([&memoryCalls](const MemoryProposal &) {
        ++memoryCalls;
        return ToolResult::success(QStringLiteral("suggested"), {});
    });

    const QJsonObject reply = call(tool, arguments);
    QVERIFY(!okOf(reply));
    QCOMPARE(codeOf(reply), code);
    QVERIFY(m_edits.isEmpty());
    QCOMPARE(memoryCalls, 0);
}

void TstPluginHost::rpcErrors_data()
{
    QTest::addColumn<QJsonObject>("change"); // null removes the key
    QTest::addColumn<int>("error");

    QTest::newRow("no run") << QJsonObject{{"run", QJsonValue()}} << -32602;
    QTest::newRow("no call id") << QJsonObject{{"call", QJsonValue()}} << -32602;
    QTest::newRow("long call id") << QJsonObject{{"call", QString(201, QLatin1Char('x'))}}
                                  << -32602;
    QTest::newRow("no name") << QJsonObject{{"name", QJsonValue()}} << -32602;
    QTest::newRow("arguments are a list") << QJsonObject{{"arguments", QJsonArray{}}} << -32602;
    QTest::newRow("bad outsideContent") << QJsonObject{{"outsideContent", "yes"}} << -32602;
    QTest::newRow("unknown run") << QJsonObject{{"run", "r-2"}} << -32010;
    QTest::newRow("unknown tool") << QJsonObject{{"name", "delete_file"}} << -32011;
    QTest::newRow("tool not in run") << QJsonObject{{"run", "r-small"}} << -32011;
}

void TstPluginHost::rpcErrors()
{
    QFETCH(QJsonObject, change);
    QFETCH(int, error);
    QVERIFY(m_host->beginRun(kPlugin, QStringLiteral("r-small"), {QStringLiteral("list_files")}));
    QJsonObject params = callParams(QStringLiteral("read_file"), {{"path", "main.cpp"}});
    for (auto it = change.constBegin(); it != change.constEnd(); ++it) {
        if (it->isNull())
            params.remove(it.key());
        else
            params.insert(it.key(), it.value());
    }
    const QJsonObject reply = wait(sendParams(params));
    QCOMPARE(rpcErrorOf(reply), error);
    QVERIFY(!reply.contains(QStringLiteral("result")));
}

void TstPluginHost::permissionIsRequired()
{
    QVERIFY(m_host->startPlugin(kReadOnlyPlugin, nullptr));
    QTRY_VERIFY(m_host->runningPlugin(kReadOnlyPlugin)->isRunning());
    const QString run = QStringLiteral("r-readonly");
    QVERIFY(m_host->beginRun(kReadOnlyPlugin, run,
                             {QStringLiteral("read_file"), QStringLiteral("propose_edit")}));

    QJsonObject params =
        callParams(QStringLiteral("propose_edit"), {{"path", "main.cpp"}, {"content", "new"}});
    params.insert(QStringLiteral("run"), run);
    QCOMPARE(rpcErrorOf(wait(sendParams(params, kReadOnlyPlugin))), -32001);
    QVERIFY(m_edits.isEmpty());

    params = callParams(QStringLiteral("read_file"), {{"path", "main.cpp"}});
    params.insert(QStringLiteral("run"), run);
    QVERIFY(okOf(wait(sendParams(params, kReadOnlyPlugin))));
}

void TstPluginHost::runBelongsToOnePlugin()
{
    QVERIFY(m_host->startPlugin(kReadOnlyPlugin, nullptr));
    QTRY_VERIFY(m_host->runningPlugin(kReadOnlyPlugin)->isRunning());
    const QJsonObject params = callParams(QStringLiteral("read_file"), {{"path", "main.cpp"}});
    QCOMPARE(rpcErrorOf(wait(sendParams(params, kReadOnlyPlugin))), -32010);

    QVERIFY(!m_host->beginRun(kReadOnlyPlugin, kRun, {})); // the id is taken
    QVERIFY(!m_host->beginRun(QStringLiteral("not-running"), QStringLiteral("r-3"), {}));
}

void TstPluginHost::repeatedCallRunsOnce()
{
    const QJsonObject params =
        callParams(QStringLiteral("propose_edit"), {{"path", "main.cpp"}, {"content", "new"}});
    const Reply first = sendParams(params);
    const Reply second = sendParams(params); // probably while the first is open
    QCOMPARE(codeOf(wait(first)), QStringLiteral("suggested"));
    QCOMPARE(codeOf(wait(second)), QStringLiteral("suggested"));
    QCOMPARE(codeOf(wait(sendParams(params))), QStringLiteral("suggested")); // surely after it
    QCOMPARE(m_edits.size(), 1);
}

void TstPluginHost::callLimitPerRun()
{
    const QJsonObject arguments{{"path", "main.cpp"}};
    QList<Reply> replies;
    for (int i = 0; i < 101; ++i)
        replies << sendParams(callParams(QStringLiteral("read_file"), arguments));
    QCOMPARE(codeOf(wait(replies.last())), QStringLiteral("limit_reached"));
    replies.removeLast();
    for (const Reply &reply : std::as_const(replies))
        QCOMPARE(codeOf(wait(reply)), QStringLiteral("ok"));
}

void TstPluginHost::endedRunAnswersOpenCalls()
{
    // Ended as soon as the request is in, so the result of the worker comes
    // too late: it must neither be proposed nor answered a second time.
    connect(m_host->runningPlugin(kPlugin), &PluginProcess::requestReceived, m_host.get(),
            [this] { m_host->endRun(kRun); });
    const QJsonObject arguments{{"path", "main.cpp"}, {"content", "new"}};
    QCOMPARE(rpcErrorOf(call(QStringLiteral("propose_edit"), arguments)), -32010);
    QCOMPARE(rpcErrorOf(call(QStringLiteral("propose_edit"), arguments)), -32010);
    QVERIFY(m_edits.isEmpty());
}

void TstPluginHost::projectChangeEndsRun()
{
    m_host->notifyProjectChanged(m_root + QStringLiteral("/../outside"));
    const QJsonObject reply = call(QStringLiteral("read_file"), {{"path", "main.cpp"}});
    QCOMPARE(rpcErrorOf(reply), -32010);
}

void TstPluginHost::handlerMayEndRun()
{
    m_host->setMemoryHandler([this](const MemoryProposal &) {
        m_host->endRun(kRun);
        return ToolResult::success(QStringLiteral("suggested"), {});
    });
    const QJsonObject reply =
        call(QStringLiteral("memory_add"), {{"text", "A note"}, {"scope", "user"}, {"reason", ""}});
    QCOMPARE(rpcErrorOf(reply), -32010);
}

QTEST_MAIN(TstPluginHost)
#include "tst_pluginhost.moc"
