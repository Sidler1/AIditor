// Tests for PluginHost: the assistant API (assistant.toolCall) and the rights
// the user confirms. A Python plugin relays the calls, so they take the way of
// a real plugin: process, JSON-RPC, permission check, worker thread and back.
#include <QtTest>

#include <QApplication>
#include <QDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>

#include "plugins/HostServices.h"
#include "plugins/PluginHost.h"
#include "plugins/PluginProcess.h"

#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <memory>
#include <optional>

namespace {

const QString kPlugin = QStringLiteral("hostapi");
const QString kReadOnlyPlugin = QStringLiteral("hostapi-readonly");
const QString kRightsPlugin = QStringLiteral("rights"); // written by the test itself
const QString kRun = QStringLiteral("r-1");
const QString kSecret = QStringLiteral("TOP-SECRET");

struct FakeServices : HostServices {
    QString root;
    QStringList inserted;
    QStringList messages;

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
        return kSecret;
    }
    QString selectedText() const override
    {
        return {};
    }
    void insertAtCursor(const QString &text) override
    {
        inserted << text;
    }
    void showMessage(const QString &text) override
    {
        messages << text;
    }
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
    void reviewerMayAnswerLater();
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
    void sameProjectKeepsThePlugin();
    void userStopWinsOverProjectChange_data();
    void userStopWinsOverProjectChange();
    void handlerMayEndRun();

    void stopEndsRunsAtOnce();
    void startWhileStoppingStartsAgain();
    void lastStopWins();
    void deletedHostFailsOpenRuns();

    void firstStartNeedsConfirmation();
    void changedRightsAskAgain_data();
    void changedRightsAskAgain();
    void sameOrFewerRightsDoNotAsk();
    void missingSandboxAsksAgain_data();
    void missingSandboxAsksAgain();
    void approvalWithoutSandboxStaysValid();
    void laterApprovalWithSandboxReplacesIt();
    void invalidManifestIsNotOffered();
    void hostMethodsNeedConfirmedRight_data();
    void hostMethodsNeedConfirmedRight();
    void changedManifestGivesRunningPluginNothing();
    void dialogShowsEveryRight();
    void dialogShowsManifestTextAsIs();
    void enterDoesNotConfirm();

    void sameCodeInSameFolderDoesNotAsk();
    void otherFolderAsksAgain();
    void changedCodeAsksAgain_data();
    void changedCodeAsksAgain();
    void codeThatCannotBeCheckedAsksEveryTime();
    void oldApprovalAsksOnce();
    void generatedFilesDoNotAsk_data();
    void generatedFilesDoNotAsk();
    void ignoredPathsAreStillChecked_data();
    void ignoredPathsAreStillChecked();
    void currentFolderIsNotSearched();

    void revokeStopsPluginAndAsksAgain();
    void uninstallEndsRunningPlugin_data();
    void uninstallEndsRunningPlugin();
    void uninstallDoesNotFollowLinksInFolder();
    void pluginOutsideInstallRootIsNotRemoved();
    void linkOutOfInstallRootIsNotRemoved();

private:
    using Reply = std::shared_ptr<QJsonObject>; // empty until the host answered

    void writeFile(const QString &relative, const QByteArray &content);
    QByteArray contentOf(const QString &relative) const;
    QStringList projectFiles() const;
    Reply sendParams(const QJsonObject &params, const QString &plugin = kPlugin);
    QJsonObject callParams(const QString &tool, const QJsonObject &arguments);
    QJsonObject wait(const Reply &reply);
    QJsonObject call(const QString &tool, const QJsonObject &arguments);
    Reply sendMethod(const QString &method, const QJsonObject &params, const QString &plugin);

    // Writes the manifest of kRightsPlugin with these rights and reads it.
    void writeRightsPlugin(const QJsonObject &rights);
    QString rightsFolder() const
    {
        return PluginHost::installRoot() + QLatin1Char('/') + kRightsPlugin;
    }
    // Another place to find plugins in.
    QString otherFolder() const
    {
        return m_environment.filePath(QStringLiteral("other"));
    }
    // Starts kRightsPlugin, presses the button if the dialog appears and keeps
    // its texts in m_dialogTexts (empty: there was no dialog).
    enum class Answer { Cancel, Allow, Enter };
    bool startRightsPlugin(Answer answer);
    static QStringList approvedRights();
    void stopRightsPlugin();
    // Puts a stand-in for bwrap in the PATH, which starts the command without a
    // sandbox, or takes it away.
    void setBwrap(bool available);
    // kRightsPlugin with its code in its folder. The process writes its pid to
    // pidFile() and runs until it is ended; if ignoreTerm, only a kill ends it.
    void writeOwnPlugin(bool ignoreTerm);
    QString pidFile() const
    {
        return m_environment.filePath(QStringLiteral("plugin.pid"));
    }
    // The pid the plugin wrote, once it has.
    pid_t waitForPid() const;
    // Uninstalls the plugin and waits for the answer.
    QString uninstall(const QString &id);

    QTemporaryDir m_environment;
    std::unique_ptr<QTemporaryDir> m_dir; // holds proj/ and outside/
    QString m_root;
    FakeServices m_services;
    std::unique_ptr<PluginHost> m_host;
    QList<EditProposal> m_edits;
    QStringList m_dialogTexts;
    bool m_warningsFit = false; // whether the last dialog showed them in full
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
    qputenv("XDG_DATA_HOME", QFile::encodeName(m_environment.filePath(QStringLiteral("data"))));
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_environment.path());
    QCoreApplication::setOrganizationName(QStringLiteral("AIditorTest"));
    QCoreApplication::setApplicationName(QStringLiteral("tst_pluginhost"));

    // A PATH without bwrap: the sandbox is not under test, and it cannot start
    // where user namespaces are switched off. See setBwrap().
    const QString bin = m_environment.filePath(QStringLiteral("bin"));
    QVERIFY(QDir().mkpath(bin));
    QVERIFY(QFile::link(python, bin + QStringLiteral("/python3")));
    qputenv("PATH", QFile::encodeName(bin));
    qputenv("AIDITOR_PLUGIN_PATH", AIDITOR_FIXTURES);

    // As if the user had allowed them, without a sandbox.
    PluginHost host(nullptr);
    host.discoverPlugins();
    for (const QString &id : {kPlugin, kReadOnlyPlugin}) {
        QVERIFY(host.manifestById(id));
        PluginHost::storeApproval(*host.manifestById(id), false);
    }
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
    m_services.inserted.clear();
    m_services.messages.clear();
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
    setBwrap(false);
    QFile::remove(rightsFolder()); // only if it is a link: never delete through it
    QDir(rightsFolder()).removeRecursively();
    QDir(otherFolder()).removeRecursively();
    QFile::remove(pidFile());
    QSettings().remove(QStringLiteral("plugins/") + kRightsPlugin);
    qputenv("AIDITOR_PLUGIN_PATH", AIDITOR_FIXTURES);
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
    return sendMethod(QStringLiteral("assistant.toolCall"), params, plugin);
}

TstPluginHost::Reply TstPluginHost::sendMethod(const QString &method, const QJsonObject &params,
                                               const QString &plugin)
{
    const auto reply = std::make_shared<QJsonObject>();
    m_host->runningPlugin(plugin)->sendRequest(
        QStringLiteral("fixture.call"),
        {{QStringLiteral("method"), method}, {QStringLiteral("params"), params}},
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

void TstPluginHost::writeRightsPlugin(const QJsonObject &rights)
{
    QJsonObject manifest = rights;
    manifest.insert(QStringLiteral("id"), kRightsPlugin);
    if (!manifest.contains(QStringLiteral("name")))
        manifest.insert(QStringLiteral("name"), QStringLiteral("Rights"));
    if (!manifest.contains(QStringLiteral("command"))) {
        manifest.insert(QStringLiteral("command"),
                        QJsonArray{QStringLiteral("python3"),
                                   QStringLiteral(AIDITOR_FIXTURES "/hostapi/main.py")});
    }
    const QString dir = PluginHost::installRoot() + QLatin1Char('/') + kRightsPlugin;
    QVERIFY(QDir().mkpath(dir));
    QFile file(dir + QStringLiteral("/plugin.json"));
    QVERIFY(file.open(QIODevice::WriteOnly));
    QVERIFY(file.write(QJsonDocument(manifest).toJson()) > 0);
    file.close();
    m_host->discoverPlugins();
}

bool TstPluginHost::startRightsPlugin(Answer answer)
{
    m_dialogTexts.clear();
    // Runs in the event loop of the dialog, or not at all.
    QTimer timer;
    timer.setSingleShot(true);
    connect(&timer, &QTimer::timeout, this, [this, answer] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog)
            return;
        for (const QLabel *label : dialog->findChildren<QLabel *>())
            m_dialogTexts << label->text().remove(QChar(0x200B)); // only there for line breaks
        m_warningsFit = true;
        for (const QLabel *label : dialog->findChildren<QLabel *>()) {
            if (label->property("warning").toBool() &&
                label->height() < label->heightForWidth(label->width()))
                m_warningsFit = false;
        }
        if (answer == Answer::Enter) {
            QTest::keyClick(dialog, Qt::Key_Return);
            QTest::keyClick(dialog->focusWidget(), Qt::Key_Return);
            dialog->reject(); // without effect if Enter has confirmed
            return;
        }
        const QString text =
            answer == Answer::Allow ? QStringLiteral("Allow and start") : QStringLiteral("Cancel");
        for (QPushButton *button : dialog->findChildren<QPushButton *>()) {
            if (button->text() == text)
                button->click();
        }
    });
    timer.start(0);
    if (!m_host->startPlugin(kRightsPlugin, nullptr))
        return false;
    return QTest::qWaitFor([this] {
        const PluginProcess *plugin = m_host->runningPlugin(kRightsPlugin);
        return plugin && plugin->isRunning();
    });
}

QStringList TstPluginHost::approvedRights()
{
    return QSettings()
        .value(QStringLiteral("plugins/%1/approvedPermissions").arg(kRightsPlugin))
        .toStringList();
}

void TstPluginHost::stopRightsPlugin()
{
    m_host->stopPlugin(kRightsPlugin);
    QTRY_VERIFY(!m_host->runningPlugin(kRightsPlugin));
}

void TstPluginHost::setBwrap(bool available)
{
    const QString path = m_environment.filePath(QStringLiteral("bin/bwrap"));
    QFile::remove(path);
    if (!available)
        return;
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("#!/bin/sh\n"
               "while [ \"$1\" != --chdir ]; do shift; done\n"
               "cd \"$2\" && shift 2\n"
               "exec \"$@\"\n");
    file.close();
    QVERIFY(file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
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

void TstPluginHost::reviewerMayAnswerLater()
{
    PluginHost::EditAnswer answer;
    connect(m_host.get(), &PluginHost::editProposed, this,
            [this, &answer] { answer = m_host->takeEditAnswer(); });
    const QJsonObject edit{{"path", "main.cpp"}, {"content", "new"}};
    const Reply reply = sendParams(callParams(QStringLiteral("propose_edit"), edit));
    QTRY_VERIFY(answer);
    // A later call is answered first, so the open one was not just slow.
    QVERIFY(okOf(call(QStringLiteral("read_file"), {{"path", "main.cpp"}})));
    QVERIFY(reply->isEmpty());

    answer(ToolResult::error(QStringLiteral("edit_no_match"), QStringLiteral("Not there.")));
    QCOMPARE(codeOf(wait(reply)), QStringLiteral("edit_no_match"));
    QCOMPARE(textOf(*reply), QStringLiteral("Not there."));

    // Without a proposal there is nothing to answer, and after the end of the
    // run the answer has no effect.
    QVERIFY(!m_host->takeEditAnswer());
    const Reply late = sendParams(callParams(QStringLiteral("propose_edit"), edit));
    answer = {};
    QTRY_VERIFY(answer);
    m_host->endRun(kRun);
    answer(ToolResult::suggested(QStringLiteral("main.cpp")));
    QCOMPARE(rpcErrorOf(wait(late)), -32010);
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
    m_host->setMemoryHandler(
        [&proposals](const MemoryProposal &proposal, const PluginHost::MemoryAnswer &answer) {
            proposals.append(proposal);
            answer(ToolResult::error(QStringLiteral("version_conflict"),
                                     QStringLiteral("By the core")));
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
    m_host->setMemoryHandler(
        [&seen](const MemoryProposal &proposal, const PluginHost::MemoryAnswer &answer) {
            seen.append(proposal.outsideContentSeen);
            answer(ToolResult::success(QStringLiteral("suggested"), {}));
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
    m_host->setMemoryHandler(
        [&memoryCalls](const MemoryProposal &, const PluginHost::MemoryAnswer &answer) {
            ++memoryCalls;
            answer(ToolResult::success(QStringLiteral("suggested"), {}));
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
    const QSignalSpy ended(m_host.get(), &PluginHost::runEnded);
    QSignalSpy started(m_host.get(), &PluginHost::pluginStarted);
    m_services.root = m_root + QStringLiteral("/../outside");
    m_host->restartForProject(nullptr);
    QCOMPARE(ended.size(), 1); // at once
    QCOMPARE(ended.at(0).at(0).toString(), kRun);

    // Nor does the new process get the run back.
    QTRY_COMPARE(started.size(), 1);
    const QJsonObject reply = call(QStringLiteral("read_file"), {{"path", "main.cpp"}});
    QCOMPARE(rpcErrorOf(reply), -32010);
}

void TstPluginHost::sameProjectKeepsThePlugin()
{
    const PluginProcess *plugin = m_host->runningPlugin(kPlugin);
    m_host->restartForProject(nullptr);
    QCOMPARE(m_host->runningPlugin(kPlugin), plugin);
    QVERIFY(plugin->isRunning());
    const QJsonObject reply = call(QStringLiteral("read_file"), {{"path", "main.cpp"}});
    QCOMPARE(rpcErrorOf(reply), -32010); // the run has ended nevertheless
}

void TstPluginHost::userStopWinsOverProjectChange_data()
{
    QTest::addColumn<bool>("stopFirst");
    QTest::newRow("stopped before the change") << true;
    QTest::newRow("stopped during the restart") << false;
}

void TstPluginHost::userStopWinsOverProjectChange()
{
    QFETCH(bool, stopFirst);
    const QSignalSpy started(m_host.get(), &PluginHost::pluginStarted);
    m_services.root = m_root + QStringLiteral("/../outside");
    if (stopFirst)
        m_host->stopPlugin(kPlugin);
    m_host->restartForProject(nullptr);
    if (!stopFirst)
        m_host->stopPlugin(kPlugin);

    QTRY_VERIFY(!m_host->runningPlugin(kPlugin));
    QCoreApplication::processEvents(); // a new start would come now
    QCOMPARE(started.size(), 0);
    QVERIFY(!QSettings().value(QStringLiteral("plugins/%1/enabled").arg(kPlugin)).toBool());
}

void TstPluginHost::handlerMayEndRun()
{
    m_host->setMemoryHandler([this](const MemoryProposal &, const PluginHost::MemoryAnswer &answer) {
        m_host->endRun(kRun);
        answer(ToolResult::success(QStringLiteral("suggested"), {}));
    });
    const QJsonObject reply =
        call(QStringLiteral("memory_add"), {{"text", "A note"}, {"scope", "user"}, {"reason", ""}});
    QCOMPARE(rpcErrorOf(reply), -32010);
}

void TstPluginHost::stopEndsRunsAtOnce()
{
    QSignalSpy ended(m_host.get(), &PluginHost::runEnded);
    m_host->stopPlugin(kPlugin);
    QCOMPARE(ended.size(), 1);
    QCOMPARE(ended.at(0).at(0).toString(), kRun);
    QVERIFY(m_host->runningPlugin(kPlugin)); // the process is still ending

    QTRY_VERIFY(!m_host->runningPlugin(kPlugin));
    QCOMPARE(ended.size(), 1);
}

void TstPluginHost::startWhileStoppingStartsAgain()
{
    QStringList events;
    connect(m_host.get(), &PluginHost::pluginStopped, this, [&events] { events << "stopped"; });
    connect(m_host.get(), &PluginHost::pluginStarted, this, [&events] { events << "started"; });

    m_host->stopPlugin(kPlugin);
    QVERIFY(m_host->startPlugin(kPlugin, nullptr));
    QCOMPARE(events, QStringList{}); // never two processes of one plugin

    QTRY_COMPARE(events, QStringList({"stopped", "started"}));
    QTRY_VERIFY(m_host->runningPlugin(kPlugin)->isRunning());
    QVERIFY(QSettings().value(QStringLiteral("plugins/%1/enabled").arg(kPlugin)).toBool());
}

void TstPluginHost::lastStopWins()
{
    m_host->stopPlugin(kPlugin);
    QVERIFY(m_host->startPlugin(kPlugin, nullptr));
    m_host->stopPlugin(kPlugin);

    QTRY_VERIFY(!m_host->runningPlugin(kPlugin));
    QCoreApplication::processEvents(); // a new start would come now
    QVERIFY(!m_host->runningPlugin(kPlugin));
    QVERIFY(!QSettings().value(QStringLiteral("plugins/%1/enabled").arg(kPlugin)).toBool());
}

void TstPluginHost::deletedHostFailsOpenRuns()
{
    writeRightsPlugin({{"permissions", QJsonArray{"assistant.context"}},
                       {"assistant", QJsonObject{{"protocol", 1}}}});
    QVERIFY(startRightsPlugin(Answer::Allow));
    QList<int> errors;
    RunPackage package;
    package.run = QStringLiteral("r-open");
    QVERIFY(m_host->startRun(kRightsPlugin, package,
                             [&errors](const QJsonValue &, const QJsonObject &error) {
                                 errors << error[QStringLiteral("code")].toInt();
                             }));
    m_host.reset(); // the fixture never answers
    QCOMPARE(errors, QList<int>{-32099});
}

void TstPluginHost::firstStartNeedsConfirmation()
{
    writeRightsPlugin({{"permissions", QJsonArray{"assistant.context"}},
                       {"network", QJsonObject{{"hosts", QJsonArray{"a.example.org"}}}}});

    QVERIFY(!startRightsPlugin(Answer::Cancel));
    QVERIFY(!m_dialogTexts.isEmpty());
    QVERIFY(!m_host->runningPlugin(kRightsPlugin));
    QCOMPARE(approvedRights(), QStringList{});

    QVERIFY(startRightsPlugin(Answer::Allow)); // asked again
    QVERIFY(!m_dialogTexts.isEmpty());
    const QStringList approved{QStringLiteral("assistant.context"),
                               QStringLiteral("network:a.example.org:443")};
    QCOMPARE(approvedRights(), approved);

    // The answer outlives the host.
    m_host = std::make_unique<PluginHost>(&m_services);
    m_host->discoverPlugins();
    QVERIFY(startRightsPlugin(Answer::Cancel));
    QCOMPARE(m_dialogTexts, QStringList{});
}

void TstPluginHost::changedRightsAskAgain_data()
{
    QTest::addColumn<QJsonObject>("rights");
    QTest::addColumn<QString>("newRight"); // the only line that is marked

    const auto network = [](const QJsonArray &hosts) { return QJsonObject{{"hosts", hosts}}; };
    const QJsonArray context{"assistant.context"};
    const QJsonObject host = network({"a.example.org"});
    QTest::newRow("permission") << QJsonObject{{"permissions",
                                                QJsonArray{"assistant.context", "assistant.edit"}},
                                               {"network", host}}
                                << "Suggest changes to project files (new)";
    QTest::newRow("host") << QJsonObject{{"permissions", context},
                                         {"network", network({"a.example.org", "b.example.org"})}}
                          << "Connect to b.example.org:443 (new)";
    QTest::newRow("port") << QJsonObject{{"permissions", context},
                                         {"network", network({"a.example.org:444"})}}
                          << "Connect to a.example.org:444 (new)";
    QTest::newRow("all hosts") << QJsonObject{{"permissions", context}, {"network", true}}
                               << "Access every server on the network (new)";
    QTest::newRow("path") << QJsonObject{{"permissions", context},
                                         {"network", host},
                                         {"paths", QJsonArray{"/opt/x:ro"}}}
                          << "Read /opt/x (new)";
}

void TstPluginHost::changedRightsAskAgain()
{
    QFETCH(QJsonObject, rights);
    QFETCH(QString, newRight);
    const QStringList before{QStringLiteral("assistant.context"),
                             QStringLiteral("network:a.example.org:443"),
                             QStringLiteral("network")};
    // "network" from a version before the host list must not cover a host; where
    // the manifest asks for all hosts it would, so it is left out there.
    QSettings().setValue(QStringLiteral("plugins/%1/approvedPermissions").arg(kRightsPlugin),
                         rights.value(QStringLiteral("network")).isBool() ? before.mid(0, 2)
                                                                          : before);
    const QStringList stored = approvedRights();
    writeRightsPlugin(rights);

    QVERIFY(!startRightsPlugin(Answer::Cancel));
    QCOMPARE(m_dialogTexts.filter(QStringLiteral("(new)")), QStringList{newRight});
    QVERIFY(!m_host->runningPlugin(kRightsPlugin));
    QCOMPARE(approvedRights(), stored);

    QVERIFY(startRightsPlugin(Answer::Allow));
    QVERIFY(!m_dialogTexts.isEmpty());
    QVERIFY(approvedRights() != stored);
}

void TstPluginHost::sameOrFewerRightsDoNotAsk()
{
    writeRightsPlugin({{"permissions", QJsonArray{"ui", "assistant.context"}}});
    QVERIFY(startRightsPlugin(Answer::Allow));
    stopRightsPlugin();
    QVERIFY(startRightsPlugin(Answer::Cancel));
    QCOMPARE(m_dialogTexts, QStringList{});
    stopRightsPlugin();

    // A new manifest is new code, so it asks, but for no new right.
    writeRightsPlugin({{"permissions", QJsonArray{"ui"}}});
    QVERIFY(startRightsPlugin(Answer::Allow));
    QVERIFY(m_dialogTexts.contains(QStringLiteral("The code of this plugin has changed.")));
    QVERIFY(m_dialogTexts.contains(QStringLiteral("Enable Rights?")));
    QCOMPARE(m_dialogTexts.filter(QStringLiteral("(new)")), QStringList{});

    // What the manifest no longer asks for is gone, although it was confirmed.
    const QString run = QStringLiteral("r-rights");
    QVERIFY(m_host->beginRun(kRightsPlugin, run, {QStringLiteral("read_file")}));
    QJsonObject params = callParams(QStringLiteral("read_file"), {{"path", "main.cpp"}});
    params.insert(QStringLiteral("run"), run);
    QCOMPARE(rpcErrorOf(wait(sendParams(params, kRightsPlugin))), -32001);
}

void TstPluginHost::missingSandboxAsksAgain_data()
{
    QTest::addColumn<QJsonArray>("permissions");
    QTest::addColumn<bool>("stored"); // by a version that did not know the sandbox entry
    QTest::addColumn<QString>("line");

    const QJsonArray ui{"ui"};
    QTest::newRow("given with a sandbox") << ui << false << "Show messages in the status bar";
    QTest::newRow("from an older version") << ui << true << "Show messages in the status bar";
    QTest::newRow("no rights, never asked")
        << QJsonArray{} << false << "Start (asks for no rights)";
}

void TstPluginHost::missingSandboxAsksAgain()
{
    QFETCH(QJsonArray, permissions);
    QFETCH(bool, stored);
    QFETCH(QString, line);
    writeRightsPlugin({{"version", "1.0.0"}, {"permissions", permissions}});
    if (stored) {
        PluginHost::storeApproval(*m_host->manifestById(kRightsPlugin), true);
        QSettings().remove(QStringLiteral("plugins/%1/approvedWithoutSandbox").arg(kRightsPlugin));
    }
    setBwrap(true);
    QVERIFY(startRightsPlugin(Answer::Allow));
    QCOMPARE(m_dialogTexts.isEmpty(), stored || permissions.isEmpty());
    QVERIFY(m_host->isSandboxed(kRightsPlugin));
    stopRightsPlugin();

    setBwrap(false);
    // As on a first start without bwrap: nothing is marked as new.
    const QStringList dialog{
        "Enable Rights?", "Version 1.0.0 wants to:", line,
        "Bubblewrap (bwrap) is not installed. The plugin runs without a sandbox and can access "
        "all your files and the network."};
    for (int i = 0; i < 2; ++i) { // a refusal is no answer for the next start
        QVERIFY(!startRightsPlugin(Answer::Cancel));
        QCOMPARE(m_dialogTexts, dialog);
        QVERIFY(m_warningsFit);
        QVERIFY(!m_host->runningPlugin(kRightsPlugin));
    }

    QVERIFY(startRightsPlugin(Answer::Allow));
    QCOMPARE(m_dialogTexts, dialog);
    QVERIFY(!m_host->isSandboxed(kRightsPlugin));
    stopRightsPlugin();
    QVERIFY(startRightsPlugin(Answer::Cancel));
    QCOMPARE(m_dialogTexts, QStringList{}); // the new answer counts
}

void TstPluginHost::approvalWithoutSandboxStaysValid()
{
    writeRightsPlugin({{"permissions", QJsonArray{"ui"}}});
    QVERIFY(startRightsPlugin(Answer::Allow));
    QVERIFY(!m_dialogTexts.isEmpty());
    QVERIFY(!m_host->isSandboxed(kRightsPlugin));
    stopRightsPlugin();

    setBwrap(true);
    QVERIFY(startRightsPlugin(Answer::Cancel));
    QCOMPARE(m_dialogTexts, QStringList{});
    QVERIFY(m_host->isSandboxed(kRightsPlugin));
    stopRightsPlugin();

    // Nor does that start take the answer back.
    setBwrap(false);
    QVERIFY(startRightsPlugin(Answer::Cancel));
    QCOMPARE(m_dialogTexts, QStringList{});
}

void TstPluginHost::laterApprovalWithSandboxReplacesIt()
{
    writeRightsPlugin({{"permissions", QJsonArray{"ui"}}});
    QVERIFY(startRightsPlugin(Answer::Allow));
    stopRightsPlugin();

    setBwrap(true);
    writeRightsPlugin({{"permissions", QJsonArray{"ui", "editor.read"}}});
    QVERIFY(startRightsPlugin(Answer::Allow));
    QVERIFY(!m_dialogTexts.isEmpty());
    stopRightsPlugin();

    // The new right was never allowed without a sandbox.
    setBwrap(false);
    QVERIFY(!startRightsPlugin(Answer::Cancel));
    QVERIFY(!m_dialogTexts.isEmpty());
}

void TstPluginHost::invalidManifestIsNotOffered()
{
    QTest::ignoreMessage(QtWarningMsg,
                         QRegularExpression(QStringLiteral("unknown permission 'root'")));
    writeRightsPlugin({{"permissions", QJsonArray{"root"}}});
    QVERIFY(!m_host->manifestById(kRightsPlugin));
    QVERIFY(!startRightsPlugin(Answer::Allow));
    QCOMPARE(m_dialogTexts, QStringList{});
}

void TstPluginHost::hostMethodsNeedConfirmedRight_data()
{
    QTest::addColumn<QString>("method");
    QTest::addColumn<QString>("right");

    QTest::newRow("activeFile") << "editor.activeFile" << "editor.read";
    QTest::newRow("insert") << "editor.insert" << "editor.write";
    QTest::newRow("message") << "ui.message" << "ui";
}

void TstPluginHost::hostMethodsNeedConfirmedRight()
{
    QFETCH(QString, method);
    QFETCH(QString, right);
    const QJsonObject params{{"text", "hello"}};
    const auto effects = [this] { return m_services.inserted + m_services.messages; };

    // A plugin with every right but this one.
    QJsonArray others;
    for (const QString &permission : PluginManifest::knownPermissions()) {
        if (permission != right)
            others.append(permission);
    }
    writeRightsPlugin({{"permissions", others}});
    QVERIFY(startRightsPlugin(Answer::Allow));
    QJsonObject reply = wait(sendMethod(method, params, kRightsPlugin));
    QCOMPARE(rpcErrorOf(reply), -32001);
    QVERIFY(!QJsonDocument(reply).toJson().contains(kSecret.toUtf8()));
    QCOMPARE(effects(), QStringList{});
    m_host->stopPlugin(kRightsPlugin);
    QTRY_VERIFY(!m_host->runningPlugin(kRightsPlugin));

    // A plugin with only this one.
    writeRightsPlugin({{"permissions", QJsonArray{right}}});
    QVERIFY(startRightsPlugin(Answer::Allow));
    reply = wait(sendMethod(method, params, kRightsPlugin));
    QCOMPARE(rpcErrorOf(reply), 0);
    if (method == QLatin1String("editor.activeFile"))
        QCOMPARE(textOf(reply), kSecret);
    else
        QCOMPARE(effects(), QStringList{QStringLiteral("hello")});
}

void TstPluginHost::changedManifestGivesRunningPluginNothing()
{
    writeRightsPlugin({{"permissions", QJsonArray{"assistant.context"}}});
    QVERIFY(startRightsPlugin(Answer::Allow));

    // The plugin rewrites its own manifest, and the host reads it again.
    writeRightsPlugin({{"permissions", QJsonArray{"assistant.context", "editor.read", "ui"}}});
    QVERIFY(m_host->manifestById(kRightsPlugin)->permissions.contains(QStringLiteral("ui")));
    for (const char *method : {"editor.activeFile", "ui.message"}) {
        const QJsonObject reply =
            wait(sendMethod(QString::fromUtf8(method), {{"text", "x"}}, kRightsPlugin));
        QCOMPARE(rpcErrorOf(reply), -32001);
    }
    QCOMPARE(m_services.messages, QStringList{});
    QCOMPARE(approvedRights(), QStringList{QStringLiteral("assistant.context")});
}

void TstPluginHost::dialogShowsEveryRight()
{
    QJsonArray permissions;
    for (const QString &permission : PluginManifest::knownPermissions())
        permissions.append(permission);
    writeRightsPlugin(
        {{"permissions", permissions},
         {"paths", QJsonArray{"/opt/a", "/opt/b:ro"}},
         {"network", QJsonObject{{"hosts", QJsonArray{"a.example.org", "b.example.org:8443"}}}}});
    QVERIFY(!startRightsPlugin(Answer::Cancel));

    for (const char *text :
         {"Enable Rights?", "Insert and modify text in the active editor",
          "Show messages in the status bar", "Suggest changes to project files",
          "Use notes from the memory, if you switch it on", "Read and change /opt/a", "Read /opt/b",
          "Connect to a.example.org:443", "Connect to b.example.org:8443",
          "These servers can receive everything the plugin can read."})
        QVERIFY2(m_dialogTexts.contains(QString::fromUtf8(text)), text);
    for (const char *start :
         {"Read the active file", "Receive your prompt", "AIditor cannot enforce this list",
          "Bubblewrap (bwrap) is not installed"}) { // the test hides bwrap
        QCOMPARE(m_dialogTexts
                     .filter(QRegularExpression(
                         QLatin1Char('^') + QRegularExpression::escape(QString::fromUtf8(start))))
                     .size(),
                 1);
    }
    QVERIFY(m_dialogTexts.filter(QStringLiteral("(new)")).isEmpty()); // all of them are
}

void TstPluginHost::dialogShowsManifestTextAsIs()
{
    // Markup stays text, and what could disguise a path becomes visible.
    const QString reversed = QStringLiteral("/opt/") + QChar(0x202E) + QStringLiteral("x\ny");
    writeRightsPlugin({{"name", "<b>Safe</b>"}, {"paths", QJsonArray{reversed}}});
    bool plain = false;
    QTimer::singleShot(0, this, [&plain] {
        const QWidget *dialog = QApplication::activeModalWidget();
        const QList<QLabel *> labels =
            dialog ? dialog->findChildren<QLabel *>() : QList<QLabel *>{};
        plain = !labels.isEmpty() &&
                std::all_of(labels.cbegin(), labels.cend(), [](const QLabel *label) {
                    return label->textFormat() == Qt::PlainText;
                });
    });
    QVERIFY(!startRightsPlugin(Answer::Cancel));
    QVERIFY(plain);
    QVERIFY(m_dialogTexts.contains(QStringLiteral("Enable <b>Safe</b>?")));
    QVERIFY(m_dialogTexts.contains(QStringLiteral("Read and change /opt/\uFFFDx\uFFFDy")));
}

void TstPluginHost::enterDoesNotConfirm()
{
    writeRightsPlugin({{"permissions", QJsonArray{"ui"}}});
    QVERIFY(!startRightsPlugin(Answer::Enter));
    QVERIFY(!m_dialogTexts.isEmpty());
    QCOMPARE(approvedRights(), QStringList{});
}

void TstPluginHost::sameCodeInSameFolderDoesNotAsk()
{
    writeRightsPlugin({{"permissions", QJsonArray{"ui"}}});
    QVERIFY(startRightsPlugin(Answer::Allow));
    QVERIFY(!m_dialogTexts.isEmpty());
    stopRightsPlugin();

    for (int i = 0; i < 2; ++i) { // also in a new session
        QVERIFY(startRightsPlugin(Answer::Cancel));
        QCOMPARE(m_dialogTexts, QStringList{});
        stopRightsPlugin();
        m_host = std::make_unique<PluginHost>(&m_services);
        m_host->discoverPlugins();
    }
}

void TstPluginHost::otherFolderAsksAgain()
{
    writeRightsPlugin({{"permissions", QJsonArray{"ui"}}});
    QVERIFY(startRightsPlugin(Answer::Allow));
    stopRightsPlugin();

    // The same files under the same id, found elsewhere.
    const QString other = otherFolder() + QLatin1Char('/') + kRightsPlugin;
    QVERIFY(QDir().mkpath(other));
    QVERIFY(QFile::copy(rightsFolder() + QStringLiteral("/plugin.json"),
                        other + QStringLiteral("/plugin.json")));
    QVERIFY(QDir(rightsFolder()).removeRecursively());
    qputenv("AIDITOR_PLUGIN_PATH", QFile::encodeName(otherFolder()));
    m_host->discoverPlugins();
    QCOMPARE(QFileInfo(m_host->manifestById(kRightsPlugin)->directory).canonicalFilePath(),
             QFileInfo(other).canonicalFilePath());

    const QString reason = QStringLiteral("The plugin was found in another folder: ") +
                           QFileInfo(other).canonicalFilePath();
    QVERIFY(!startRightsPlugin(Answer::Cancel));
    QVERIFY2(m_dialogTexts.contains(reason), qPrintable(m_dialogTexts.join(QLatin1Char('|'))));
    QVERIFY(!m_host->runningPlugin(kRightsPlugin));

    QVERIFY(startRightsPlugin(Answer::Allow));
    QVERIFY(m_dialogTexts.contains(reason));
    stopRightsPlugin();
    QVERIFY(startRightsPlugin(Answer::Cancel));
    QCOMPARE(m_dialogTexts, QStringList{}); // the new folder counts now
}

void TstPluginHost::changedCodeAsksAgain_data()
{
    QTest::addColumn<QString>("change");
    QTest::newRow("command") << QStringLiteral("command");
    QTest::newRow("changed file") << QStringLiteral("content");
    QTest::newRow("new file") << QStringLiteral("add");
    QTest::newRow("renamed file") << QStringLiteral("rename");
}

void TstPluginHost::changedCodeAsksAgain()
{
    QFETCH(QString, change);
    const QJsonObject rights{{"permissions", QJsonArray{"ui"}}};
    writeRightsPlugin(rights);
    const QString helper = rightsFolder() + QStringLiteral("/helper.py");
    QFile file(helper);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QVERIFY(file.write("X = 1\n") > 0);
    file.close();
    QVERIFY(startRightsPlugin(Answer::Allow));
    stopRightsPlugin();

    if (change == QLatin1String("command")) {
        QJsonObject other = rights;
        other.insert(QStringLiteral("command"),
                     QJsonArray{QStringLiteral("python3"), QStringLiteral("-B"),
                                QStringLiteral(AIDITOR_FIXTURES "/hostapi/main.py")});
        writeRightsPlugin(other);
    } else if (change == QLatin1String("content")) {
        QVERIFY(file.open(QIODevice::WriteOnly));
        QVERIFY(file.write("X = 2\n") > 0); // same size
        file.close();
    } else if (change == QLatin1String("add")) {
        QFile added(rightsFolder() + QStringLiteral("/added.py"));
        QVERIFY(added.open(QIODevice::WriteOnly));
    } else {
        QVERIFY(QFile::rename(helper, rightsFolder() + QStringLiteral("/other.py")));
    }

    QVERIFY(!startRightsPlugin(Answer::Cancel));
    QVERIFY(m_dialogTexts.contains(QStringLiteral("The code of this plugin has changed.")));
    QVERIFY(m_dialogTexts.contains(QStringLiteral("Enable Rights?")));
    QCOMPARE(m_dialogTexts.filter(QStringLiteral("(new)")), QStringList{});
    QVERIFY(!m_host->runningPlugin(kRightsPlugin));
    QVERIFY(!startRightsPlugin(Answer::Cancel)); // a refusal is no answer
    QVERIFY(!m_dialogTexts.isEmpty());

    QVERIFY(startRightsPlugin(Answer::Allow));
    stopRightsPlugin();
    QVERIFY(startRightsPlugin(Answer::Cancel));
    QCOMPARE(m_dialogTexts, QStringList{});
}

void TstPluginHost::codeThatCannotBeCheckedAsksEveryTime()
{
    writeRightsPlugin({{"permissions", QJsonArray{"ui"}}});
    QVERIFY(QFile::link(m_environment.path(), rightsFolder() + QStringLiteral("/out")));
    const QString reason =
        QStringLiteral("The code of this plugin cannot be checked, for example because a link "
                       "leads out of its folder. AIditor asks at every start.");
    QVERIFY(startRightsPlugin(Answer::Allow));
    QVERIFY(!m_dialogTexts.contains(reason)); // a first start needs no reason
    stopRightsPlugin();
    QVERIFY(startRightsPlugin(Answer::Allow));
    QVERIFY(m_dialogTexts.contains(reason));
}

void TstPluginHost::oldApprovalAsksOnce()
{
    writeRightsPlugin({{"permissions", QJsonArray{"ui"}}});
    // As a version stored it that knew neither folder nor code.
    QSettings().setValue(QStringLiteral("plugins/%1/approvedPermissions").arg(kRightsPlugin),
                         QStringList{QStringLiteral("ui")});
    QSettings().setValue(QStringLiteral("plugins/%1/approvedWithoutSandbox").arg(kRightsPlugin),
                         true);

    const QString reason = QStringLiteral("This approval is from an older version of AIditor, "
                                          "which did not record the code of the plugin.");
    QVERIFY(!startRightsPlugin(Answer::Cancel));
    QVERIFY(m_dialogTexts.contains(reason));
    QCOMPARE(m_dialogTexts.filter(QStringLiteral("(new)")), QStringList{});
    QVERIFY(startRightsPlugin(Answer::Allow));
    QVERIFY(m_dialogTexts.contains(reason));
    stopRightsPlugin();

    QVERIFY(startRightsPlugin(Answer::Cancel));
    QCOMPARE(m_dialogTexts, QStringList{});
}

void TstPluginHost::generatedFilesDoNotAsk_data()
{
    QTest::addColumn<QString>("path");
    QTest::newRow("__pycache__") << QStringLiteral("__pycache__/helper.cpython-312.pyc");
    QTest::newRow("*.pyc") << QStringLiteral("lib/helper.pyc");
    QTest::newRow(".pytest_cache") << QStringLiteral(".pytest_cache/v/cache/lastfailed");
}

void TstPluginHost::generatedFilesDoNotAsk()
{
    QFETCH(QString, path);
    writeRightsPlugin({{"permissions", QJsonArray{"ui"}}});
    QVERIFY(startRightsPlugin(Answer::Allow));
    stopRightsPlugin();

    const QString generated = rightsFolder() + QLatin1Char('/') + path;
    QVERIFY(QDir().mkpath(QFileInfo(generated).path()));
    QFile file(generated);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QVERIFY(file.write("generated") > 0);
    file.close();
    QVERIFY(startRightsPlugin(Answer::Cancel));
    QCOMPARE(m_dialogTexts, QStringList{});
}

void TstPluginHost::ignoredPathsAreStillChecked_data()
{
    QTest::addColumn<QString>("path");
    QTest::addColumn<bool>("pipe"); // else a link out of the folder
    QTest::newRow("link as __pycache__") << QStringLiteral("__pycache__") << false;
    QTest::newRow("link in __pycache__") << QStringLiteral("__pycache__/helper.pyc") << false;
    QTest::newRow("link as *.pyc") << QStringLiteral("lib/helper.pyc") << false;
    QTest::newRow("pipe as *.pyc") << QStringLiteral("lib/helper.pyc") << true;
    QTest::newRow("pipe in __pycache__") << QStringLiteral("__pycache__/helper") << true;
}

void TstPluginHost::ignoredPathsAreStillChecked()
{
    QFETCH(QString, path);
    QFETCH(bool, pipe);
    writeRightsPlugin({{"permissions", QJsonArray{"ui"}}});
    QVERIFY(startRightsPlugin(Answer::Allow));
    stopRightsPlugin();

    const QString entry = rightsFolder() + QLatin1Char('/') + path;
    QVERIFY(QDir().mkpath(QFileInfo(entry).path()));
    if (pipe)
        QCOMPARE(::mkfifo(QFile::encodeName(entry).constData(), 0600), 0);
    else
        QVERIFY(QFile::link(m_environment.path(), entry));

    const QString reason =
        QStringLiteral("The code of this plugin cannot be checked, for example because a link "
                       "leads out of its folder. AIditor asks at every start.");
    QVERIFY(!startRightsPlugin(Answer::Cancel));
    QVERIFY2(m_dialogTexts.contains(reason), qPrintable(m_dialogTexts.join(QLatin1Char('|'))));
    QVERIFY(!m_host->runningPlugin(kRightsPlugin));
}

void TstPluginHost::currentFolderIsNotSearched()
{
    // A project opened from a terminal must not bring its own plugins.
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const QString plugin = folder.filePath(QStringLiteral("plugins/local"));
    QVERIFY(QDir().mkpath(plugin));
    QFile manifest(plugin + QStringLiteral("/plugin.json"));
    QVERIFY(manifest.open(QIODevice::WriteOnly));
    QVERIFY(manifest.write(R"({"id": "local", "name": "Local", "command": ["true"]})") > 0);
    manifest.close();

    const QString before = QDir::currentPath();
    QVERIFY(QDir::setCurrent(folder.path()));
    const auto restore = qScopeGuard([&before] { QDir::setCurrent(before); });
    m_host->discoverPlugins();
    QVERIFY(!m_host->manifestById(QStringLiteral("local")));
    QVERIFY(m_host->manifestById(kPlugin)); // AIDITOR_PLUGIN_PATH still counts
}

void TstPluginHost::writeOwnPlugin(bool ignoreTerm)
{
    QVERIFY(QDir().mkpath(rightsFolder()));
    QFile code(rightsFolder() + QStringLiteral("/main.py"));
    QVERIFY(code.open(QIODevice::WriteOnly));
    QVERIFY(code.write("import os, signal, sys\n"
                       "if sys.argv[2] == 'ignore':\n"
                       "    signal.signal(signal.SIGTERM, signal.SIG_IGN)\n"
                       "with open(sys.argv[1], 'w') as f:\n"
                       "    f.write(str(os.getpid()))\n"
                       "while True:\n"
                       "    signal.pause()\n") > 0);
    code.close();
    writeRightsPlugin({{"permissions", QJsonArray{"assistant.context"}},
                       {"command", QJsonArray{"python3", "main.py", pidFile(),
                                              ignoreTerm ? "ignore" : "end"}}});
}

pid_t TstPluginHost::waitForPid() const
{
    pid_t pid = 0;
    if (!QTest::qWaitFor([this, &pid] {
            QFile file(pidFile());
            pid = file.open(QIODevice::ReadOnly) ? file.readAll().trimmed().toInt() : 0;
            return pid > 0;
        }))
        qWarning("the plugin wrote no pid");
    return pid;
}

QString TstPluginHost::uninstall(const QString &id)
{
    std::optional<QString> answer;
    m_host->uninstall(id, [&answer](const QString &error) { answer = error; });
    if (!QTest::qWaitFor([&answer] { return answer.has_value(); }, 10'000))
        qWarning("no answer to uninstall");
    return answer.value_or(QStringLiteral("<no answer>"));
}

void TstPluginHost::revokeStopsPluginAndAsksAgain()
{
    writeRightsPlugin({{"permissions", QJsonArray{"assistant.context"}},
                       {"network", QJsonObject{{"hosts", QJsonArray{"a.example.org"}}}}});
    QVERIFY(startRightsPlugin(Answer::Allow));
    // In the words of the dialog.
    const QStringList rights{
        QStringLiteral("Receive your prompt and the attached files, and read project files "
                       "(contents may be sent to external services)"),
        QStringLiteral("Connect to a.example.org:443")};
    QCOMPARE(PluginHost::approvedRightsText(kRightsPlugin), rights);
    for (const QString &line : rights)
        QVERIFY2(m_dialogTexts.contains(line), qPrintable(line));

    QSignalSpy stopped(m_host.get(), &PluginHost::pluginStopped);
    m_host->revokeApproval(kRightsPlugin);
    QVERIFY(m_host->runningPlugin(kRightsPlugin)->isStopping());
    QTRY_COMPARE(stopped.size(), 1);
    QVERIFY(!m_host->runningPlugin(kRightsPlugin));

    QCOMPARE(PluginHost::approvedRightsText(kRightsPlugin), QStringList{});
    QSettings settings;
    settings.beginGroup(QStringLiteral("plugins/") + kRightsPlugin);
    QCOMPARE(settings.allKeys(), QStringList{}); // neither approval nor enabled

    QVERIFY(!startRightsPlugin(Answer::Cancel));
    QVERIFY2(m_dialogTexts.contains(QStringLiteral("Enable Rights?")),
             qPrintable(m_dialogTexts.join(QLatin1Char('|'))));
    QVERIFY(!m_host->runningPlugin(kRightsPlugin));
}

void TstPluginHost::uninstallEndsRunningPlugin_data()
{
    QTest::addColumn<bool>("ignoreTerm");
    QTest::newRow("ends when asked") << false;
    QTest::newRow("killed") << true;
}

void TstPluginHost::uninstallEndsRunningPlugin()
{
    QFETCH(bool, ignoreTerm);
    writeOwnPlugin(ignoreTerm);
    QVERIFY(m_host->isRemovable(kRightsPlugin));
    QVERIFY(startRightsPlugin(Answer::Allow));
    const pid_t pid = waitForPid();
    QVERIFY(pid > 0);

    const QString prefix = QStringLiteral("plugins/") + kRightsPlugin;
    const QString memoryMode = prefix + QStringLiteral("/memory/user/mode");
    QSettings().setValue(memoryMode, QStringLiteral("ask"));
    QSettings().setValue(prefix + QStringLiteral("/other/key"), 1);
    const QString notes = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) +
                          QStringLiteral("/AIditor/notes-of-rights.json");
    QVERIFY(QDir().mkpath(QFileInfo(notes).path()));
    QFile notesFile(notes);
    QVERIFY(notesFile.open(QIODevice::WriteOnly));
    notesFile.close();
    const auto removeNotes = qScopeGuard([&notes] { QFile::remove(notes); });

    std::optional<QString> answer;
    bool endedFirst = false;
    m_host->uninstall(kRightsPlugin, [&](const QString &error) {
        answer = error;
        endedFirst = ::kill(pid, 0) != 0 && errno == ESRCH && !m_host->runningPlugin(kRightsPlugin);
    });
    QVERIFY(!answer); // waits for the process
    QVERIFY(QFile::exists(rightsFolder() + QStringLiteral("/main.py")));
    QVERIFY(!m_host->startPlugin(kRightsPlugin, nullptr)); // not while it is being removed

    QTRY_VERIFY_WITH_TIMEOUT(answer.has_value(), 10'000);
    QCOMPARE(*answer, QString());
    QVERIFY(endedFirst);
    QVERIFY(!QFileInfo::exists(rightsFolder()));
    QVERIFY(!m_host->manifestById(kRightsPlugin));
    QCOMPARE(PluginHost::approvedRightsText(kRightsPlugin), QStringList{});

    QSettings settings;
    settings.beginGroup(prefix);
    QCOMPARE(settings.childKeys(), QStringList{});
    QCOMPARE(settings.childGroups(), QStringList{QStringLiteral("memory")});
    settings.endGroup();
    QCOMPARE(settings.value(memoryMode).toString(), QStringLiteral("ask"));
    QVERIFY(QFile::exists(notes));
}

void TstPluginHost::uninstallDoesNotFollowLinksInFolder()
{
    writeOwnPlugin(false);
    QVERIFY(QDir().mkpath(otherFolder()));
    const QString kept = otherFolder() + QStringLiteral("/kept.txt");
    QFile file(kept);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.close();
    QVERIFY(QFile::link(otherFolder(), rightsFolder() + QStringLiteral("/data")));
    m_host->discoverPlugins();

    std::optional<QString> answer;
    m_host->uninstall(kRightsPlugin, [&answer](const QString &error) { answer = error; });
    QCOMPARE(answer, std::optional<QString>(QString())); // at once: nothing runs
    QVERIFY(!QFileInfo::exists(rightsFolder()));
    QVERIFY(QFile::exists(kept));
}

void TstPluginHost::pluginOutsideInstallRootIsNotRemoved()
{
    // Found through AIDITOR_PLUGIN_PATH and running since init().
    const QString folder = m_host->manifestById(kPlugin)->directory;
    QVERIFY(!m_host->isRemovable(kPlugin));

    std::optional<QString> answer;
    m_host->uninstall(kPlugin, [&answer](const QString &error) { answer = error; });
    QVERIFY(answer.has_value()); // at once
    QVERIFY2(answer->contains(folder), qPrintable(*answer));
    QVERIFY(QFile::exists(folder + QStringLiteral("/plugin.json")));
    QVERIFY(QFile::exists(folder + QStringLiteral("/main.py")));
    QVERIFY(m_host->runningPlugin(kPlugin)->isRunning());
    QVERIFY(QSettings().contains(QStringLiteral("plugins/%1/approvedFolder").arg(kPlugin)));
}

void TstPluginHost::linkOutOfInstallRootIsNotRemoved()
{
    const QString target = otherFolder() + QLatin1Char('/') + kRightsPlugin;
    QVERIFY(QDir().mkpath(target));
    QFile manifest(target + QStringLiteral("/plugin.json"));
    QVERIFY(manifest.open(QIODevice::WriteOnly));
    QVERIFY(manifest.write(QJsonDocument(QJsonObject{{"id", kRightsPlugin},
                                                     {"name", "Rights"},
                                                     {"command", QJsonArray{"true"}}})
                               .toJson()) > 0);
    manifest.close();
    QVERIFY(QDir().mkpath(PluginHost::installRoot()));
    QVERIFY(QFile::link(target, rightsFolder()));
    m_host->discoverPlugins();
    QVERIFY(m_host->manifestById(kRightsPlugin));
    QVERIFY(!m_host->isRemovable(kRightsPlugin));

    const QString error = uninstall(kRightsPlugin);
    QVERIFY(!error.isEmpty());
    QVERIFY(error != QStringLiteral("<no answer>"));
    QVERIFY(QFile::exists(target + QStringLiteral("/plugin.json")));
    QVERIFY(QFileInfo(rightsFolder()).isSymLink());
}

QTEST_MAIN(TstPluginHost)
#include "tst_pluginhost.moc"
