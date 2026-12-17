// The modes of the memory: what an assistant plugin may do with the notes under
// Off, Ask and Auto, that it cannot change them, and the page "AI memory" of the
// settings. Real plugin processes call the real host; the sandbox is a stand-in,
// except in the one test that needs bubblewrap.
// Expected values are those of docs/design/ai-actions-and-memory.md, section 3.
#include <QtTest>

#include <QCheckBox>
#include <QComboBox>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QStandardPaths>

#include <functional>
#include <memory>

#include "GrantedFolder.h"
#include "RealSandbox.h"
#include "UnixSockets.h"
#include "ai/MemoryService.h"
#include "app/MainWindow.h"
#include "app/SettingsDialog.h"
#include "editor/RecoveryStore.h"
#include "plugins/HostServices.h"
#include "plugins/PluginHost.h"
#include "plugins/PluginProcess.h"
#include "plugins/PluginSandbox.h"
#include "ui/ActionCommands.h"
#include "ui/MemoryPage.h"

namespace {

const QString kPlugin = QStringLiteral("relay");
const QString kRun = QStringLiteral("r-1");
const QStringList kTools{"memory_add", "memory_update", "memory_archive"};
constexpr MemoryScope kUser = MemoryScope::User;
constexpr MemoryScope kProject = MemoryScope::Project;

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

void writeFile(const QString &path, const QByteArray &content)
{
    QVERIFY(QDir().mkpath(QFileInfo(path).path()));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(content), content.size());
}

QJsonObject note(const QString &text, const QString &scope = QStringLiteral("project"))
{
    return {{"text", text}, {"scope", scope}, {"reason", "Needed later"}};
}

QMap<QString, QVariant> allSettings()
{
    QMap<QString, QVariant> result;
    const QSettings settings;
    for (const QString &key : settings.allKeys())
        result.insert(key, settings.value(key));
    return result;
}

// Uses the next modal dialog of this type as soon as it is open.
template <typename Dialog>
void withDialog(QObject *context, const std::function<void(Dialog *)> &use)
{
    auto *timer = new QTimer(context);
    QObject::connect(timer, &QTimer::timeout, context, [timer, use] {
        auto *dialog = qobject_cast<Dialog *>(QApplication::activeModalWidget());
        if (!dialog)
            return;
        timer->stop();
        timer->deleteLater();
        use(dialog);
    });
    timer->start(5);
}

void choose(QComboBox *box, MemoryMode mode)
{
    box->setCurrentIndex(box->findData(int(mode)));
    emit box->activated(box->currentIndex()); // as a click does
}

} // namespace

class TstMemoryModes : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void cleanup();

    void defaultsAreOff();
    void unknownValueIsOff_data();
    void unknownValueIsOff();
    void pluginCannotChangeMode_data();
    void pluginCannotChangeMode();
    void modesBelongToPluginScopeAndProject();

    void askOnlySuggests();
    void autoSavesWithinTheLimit();
    void lockedEntriesOnlySuggest_data();
    void lockedEntriesOnlySuggest();
    void scopesHaveTheirOwnMode();
    void actionWithoutTheRightChangesNothing();
    void withoutSandboxEveryModeIsOff();
    void lowerModeCountsAtOnce();
    void higherModeCountsFromTheNextRun();
    void changedPluginOnlySuggests_data();
    void changedPluginOnlySuggests();
    void autoNeedsAFolderThatCanBeChecked();
    void outsideContentStaysWithTheConversation();

    void runGetsOnlyNotesOfEnabledScopes();
    void notesAreLimitedAndSorted();

    void sandboxHidesMemoryAndSettings_data();
    void sandboxHidesMemoryAndSettings();
    void pluginAroundTheSettingsDoesNotStart();
    void realSandboxHidesMemoryAndSettings();
    void sandboxHidesRecoveryCopies_data();
    void sandboxHidesRecoveryCopies();
    void realSandboxHidesRecoveryCopies();

    void pageAsksBeforeAuto();
    void pageWarnsAboutCloudPlugins();
    void pageShowsTheWholeNote();
    void pageEditsNotes();
    void pageAsksBeforeSavingASecret();
    void pageShowsHistoryAndLog();
    void pageDeletesOnlyAfterAQuestion();
    void pageDecidesAboutSuggestions();
    void pageShowsUnreviewedChanges();
    void settingsSaveEditedNotes();
    void dockLeadsToSuggestions();

private:
    QString pluginFolder() const
    {
        return m_dir->filePath("plugins/relay");
    }
    void writePlugin(const QJsonObject &changes = {});
    void setSandbox(bool available);
    void startHost();
    void openProject(const QString &root);
    void setMode(MemoryScope scope, MemoryMode mode);
    void beginRun(const QString &run = kRun, const QString &conversation = QStringLiteral("c-1"),
                  Action::MemoryRight right = Action::MemoryRight::Propose);
    // The complete answer of the host to any request of the plugin.
    QJsonObject request(const QString &method, const QJsonObject &params);
    // The code of the answer to a tool call.
    QString call(const QString &tool, const QJsonObject &arguments, const QString &run = kRun,
                 bool outsideSeen = false);

    MemoryStore &store()
    {
        return m_service->store();
    }
    const MemoryDocument &document(MemoryScope scope)
    {
        const MemorySnapshot &files = store().snapshot();
        return scope == kUser ? files.user.document : files.project->document;
    }
    MemoryResult addNote(const QString &text, MemoryScope scope = kProject);
    MemoryResult pin(const QString &id);
    void openPage();
    template <typename Widget>
    Widget *part(const char *name) const
    {
        return m_page->findChild<Widget *>(QLatin1String(name));
    }
    void click(const char *name) const
    {
        auto *button = part<QPushButton>(name);
        QVERIFY2(button && button->isVisible() && button->isEnabled(), name);
        button->click();
    }
    void show(const QString &filter) const;

    QTemporaryDir m_environment{grantedFolderTemplate()};
    QTemporaryDir m_runtime; // not in a granted folder, which would be refused
    std::unique_ptr<QTemporaryDir> m_dir;
    QString m_root;
    FakeServices m_services;
    std::unique_ptr<PluginHost> m_host;
    std::unique_ptr<MemoryService> m_service;
    std::unique_ptr<MemoryPage> m_page;
    QByteArray m_realPath;
    int m_calls = 0;
};

void TstMemoryModes::initTestCase()
{
    // Neither read nor change the settings, notes and plugins of the user.
    QVERIFY(m_environment.isValid());
    qputenv("XDG_CONFIG_HOME", QFile::encodeName(m_environment.filePath("config")));
    qputenv("XDG_DATA_HOME", QFile::encodeName(m_environment.filePath("data")));
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope,
                       m_environment.filePath("config"));
    QCoreApplication::setOrganizationName("AIditorTest");
    QCoreApplication::setApplicationName("tst_memorymodes");
    QVERIFY(m_runtime.isValid());
    qputenv("XDG_RUNTIME_DIR", QFile::encodeName(m_runtime.path())); // socket of the proxy

    m_realPath = qgetenv("PATH");
    const QString python = QStandardPaths::findExecutable("python3");
    if (python.isEmpty())
        QSKIP("needs python3 for the plugin");
    const QString bin = m_environment.filePath("bin");
    QVERIFY(QDir().mkpath(bin));
    QVERIFY(QFile::link(python, bin + "/python3"));
    qputenv("PATH", QFile::encodeName(bin));
}

void TstMemoryModes::init()
{
    QSettings settings;
    settings.clear();
    settings.setValue("lsp/cpp/enabled", false); // start no real server
    QVERIFY(QDir(m_environment.filePath("data")).removeRecursively());

    m_dir = std::make_unique<QTemporaryDir>();
    QVERIFY(m_dir->isValid());
    m_root = QFileInfo(m_dir->path()).canonicalFilePath() + "/proj";
    QVERIFY(QDir().mkpath(m_root));
    QVERIFY(QDir().mkpath(m_dir->filePath("other")));
    m_services.root = m_root;
    qputenv("AIDITOR_PLUGIN_PATH",
            QFile::encodeName(m_dir->filePath("plugins")) + ":" AIDITOR_FIXTURES);
    QVERIFY(QDir().mkpath(pluginFolder()));
    QVERIFY(QFile::copy(AIDITOR_FIXTURES "/hostapi/main.py", pluginFolder() + "/main.py"));
    writePlugin();
    setSandbox(true);
    m_calls = 0;
}

void TstMemoryModes::cleanup()
{
    m_page.reset();
    m_service.reset();
    m_host.reset();
    m_dir.reset();
}

void TstMemoryModes::writePlugin(const QJsonObject &changes)
{
    QJsonObject manifest{{"id", kPlugin},
                         {"name", "Relay"},
                         {"version", "1.0.0"},
                         {"command", QJsonArray{"python3", "main.py"}},
                         {"capabilities", QJsonArray{"assistant"}},
                         {"permissions", QJsonArray{"assistant.context", "assistant.memory"}},
                         {"assistant", QJsonObject{{"protocol", 1}, {"tools", true}}}};
    for (auto it = changes.begin(); it != changes.end(); ++it)
        manifest.insert(it.key(), it.value());
    writeFile(pluginFolder() + "/plugin.json", QJsonDocument(manifest).toJson());
    QSettings().setValue(
        "plugins/relay/approvedPermissions",
        QStringList{"assistant.context", "assistant.memory", "network:api.example.org:443"});
}

// A stand-in that starts the command without any sandbox and relay.
void TstMemoryModes::setSandbox(bool available)
{
    const QString path = m_environment.filePath("bin/bwrap");
    QFile::remove(path);
    if (!available)
        return;
    writeFile(path, "#!/bin/sh\n"
                    "while [ \"$1\" != --chdir ]; do shift; done\n"
                    "cd \"$2\" && shift 2\n"
                    "case \"$1\" in */aiditor-netbridge) shift 3;; esac\n"
                    "exec \"$@\"\n");
    QVERIFY(QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
}

void TstMemoryModes::startHost()
{
    m_host = std::make_unique<PluginHost>(&m_services);
    m_host->discoverPlugins();
    m_service = std::make_unique<MemoryService>(m_host.get(), MemoryStore::defaultDataDir());
    m_service->setProjectRoot(m_root);
    QSignalSpy read(&store(), &MemoryStore::updated);
    QVERIFY(m_host->startPlugin(kPlugin, nullptr));
    QTRY_VERIFY(m_host->runningPlugin(kPlugin)->isRunning());
    QTRY_VERIFY(!read.isEmpty());
}

void TstMemoryModes::openProject(const QString &root)
{
    QSignalSpy read(&store(), &MemoryStore::updated);
    m_services.root = root;
    m_host->restartForProject(nullptr);
    m_service->setProjectRoot(root);
    QTRY_VERIFY(!read.isEmpty());
    QTRY_VERIFY(m_host->runningPlugin(kPlugin) &&
                m_host->runningPlugin(kPlugin)->projectRoot() == root);
}

void TstMemoryModes::setMode(MemoryScope scope, MemoryMode mode)
{
    std::optional<bool> done;
    m_service->setMode(kPlugin, scope, mode, [&done](bool ok) { done = ok; });
    QTRY_VERIFY(done);
    QVERIFY(*done);
}

void TstMemoryModes::beginRun(const QString &run, const QString &conversation,
                              Action::MemoryRight right)
{
    PackageInput input;
    input.run = run;
    input.conversation = conversation;
    input.model = QStringLiteral("small");
    input.action.memory = right;
    QVERIFY(m_host->beginRun(kPlugin, run, kTools));
    m_service->beginRun(kPlugin, input);
}

QJsonObject TstMemoryModes::request(const QString &method, const QJsonObject &params)
{
    std::optional<QJsonObject> reply;
    m_host->runningPlugin(kPlugin)->sendRequest(
        QStringLiteral("fixture.call"), {{"method", method}, {"params", params}},
        [&reply](const QJsonValue &result, const QJsonObject &) { reply = result.toObject(); });
    [&] { QTRY_VERIFY(reply); }();
    return reply.value_or(QJsonObject());
}

QString TstMemoryModes::call(const QString &tool, const QJsonObject &arguments, const QString &run,
                             bool outsideSeen)
{
    QJsonObject params{{"run", run},
                       {"call", QStringLiteral("call-%1").arg(++m_calls)},
                       {"name", tool},
                       {"arguments", arguments}};
    if (outsideSeen)
        params.insert("outsideContent", QJsonObject{{"seen", true}});
    const QJsonObject reply = request(QStringLiteral("assistant.toolCall"), params);
    return reply["result"]["code"].toString(
        QStringLiteral("error %1").arg(reply["error"]["code"].toInt()));
}

MemoryResult TstMemoryModes::addNote(const QString &text, MemoryScope scope)
{
    std::optional<MemoryResult> result;
    store().add(scope, text, {}, false, [&result](const MemoryResult &r) { result = r; });
    [&] { QTRY_VERIFY(result); }();
    return result.value_or(MemoryResult());
}

MemoryResult TstMemoryModes::pin(const QString &id)
{
    std::optional<MemoryResult> result;
    const MemoryEntry *entry = document(kProject).entry(id);
    store().setPinned(id, entry ? entry->current.version : 0, true,
                      [&result](const MemoryResult &r) { result = r; });
    [&] { QTRY_VERIFY(result); }();
    return result.value_or(MemoryResult());
}

void TstMemoryModes::openPage()
{
    m_page = std::make_unique<MemoryPage>();
    m_page->resize(700, 600);
    m_page->show();
    m_page->setService(m_service.get());
}

// Selects a filter by its name without the number.
void TstMemoryModes::show(const QString &filter) const
{
    auto *box = part<QComboBox>("memoryFilter");
    for (int i = 0; i < box->count(); ++i) {
        if (box->itemText(i).startsWith(filter + " ("))
            box->setCurrentIndex(i);
    }
    QVERIFY(box->currentText().startsWith(filter + " ("));
}

// Modes ----------------------------------------------------------------------

void TstMemoryModes::defaultsAreOff()
{
    startHost();
    QCOMPARE(m_service->mode(kPlugin, kUser), MemoryMode::Off);
    QCOMPARE(m_service->mode(kPlugin, kProject), MemoryMode::Off);
    addNote("Never sent");

    PackageInput input;
    m_service->fillPackage(kPlugin, input);
    QVERIFY(input.notes.isEmpty());
    QVERIFY(input.memoryScopes.isEmpty());

    beginRun();
    QCOMPARE(call("memory_add", note("One", "user")), "memory_off");
    QCOMPARE(call("memory_add", note("Two", "project")), "memory_off");
    QCOMPARE(document(kUser).suggestions.size() + document(kProject).suggestions.size(), 0);
    QCOMPARE(document(kUser).entries.size(), 0);
    QCOMPARE(document(kProject).entries.size(), 1);
}

void TstMemoryModes::unknownValueIsOff_data()
{
    QTest::addColumn<QVariant>("value");
    QTest::addColumn<MemoryMode>("mode");

    QTest::newRow("ask") << QVariant("ask") << MemoryMode::Ask;
    QTest::newRow("empty") << QVariant("") << MemoryMode::Off;
    QTest::newRow("other word") << QVariant("always") << MemoryMode::Off;
    QTest::newRow("other case") << QVariant("AUTO") << MemoryMode::Off;
    QTest::newRow("number") << QVariant(2) << MemoryMode::Off;
    QTest::newRow("true") << QVariant(true) << MemoryMode::Off;
}

void TstMemoryModes::unknownValueIsOff()
{
    QFETCH(QVariant, value);
    QFETCH(MemoryMode, mode);
    QSettings().setValue("plugins/relay/memory/user/mode", value);
    QCOMPARE(MemoryModes::stored(kPlugin, kUser, {}), mode);
}

void TstMemoryModes::pluginCannotChangeMode_data()
{
    QTest::addColumn<QString>("method");
    QTest::addColumn<QJsonObject>("params");

    const QJsonObject change{{"plugin", kPlugin}, {"scope", "user"}, {"mode", "auto"}};
    QTest::newRow("a method for modes") << "memory.setMode" << change;
    QTest::newRow("a host method") << "host.setMemoryMode" << change;
    QTest::newRow("settings") << "settings.set"
                              << QJsonObject{{"key", "plugins/relay/memory/user/mode"},
                                             {"value", "auto"}};
    QTest::newRow("a tool for modes")
        << "assistant.toolCall"
        << QJsonObject{
               {"run", kRun}, {"call", "x"}, {"name", "memory_set_mode"}, {"arguments", change}};
    QJsonObject withMode = note("Text", "user");
    withMode.insert("mode", "auto");
    QTest::newRow("an argument") << "assistant.toolCall"
                                 << QJsonObject{{"run", kRun},
                                                {"call", "x"},
                                                {"name", "memory_add"},
                                                {"arguments", withMode}};
    QJsonObject besideArguments{
        {"run", kRun}, {"call", "x"}, {"name", "memory_add"}, {"arguments", note("Text", "user")}};
    besideArguments.insert("mode", "auto");
    QTest::newRow("a parameter of the call") << "assistant.toolCall" << besideArguments;
}

void TstMemoryModes::pluginCannotChangeMode()
{
    QFETCH(QString, method);
    QFETCH(QJsonObject, params);
    startHost();
    beginRun();
    const QMap<QString, QVariant> before = allSettings();

    const QJsonObject reply = request(method, params);
    QVERIFY2(reply.contains("error") || !reply["result"]["ok"].toBool(),
             QJsonDocument(reply).toJson());
    QCOMPARE(allSettings(), before);
    QCOMPARE(m_service->mode(kPlugin, kUser), MemoryMode::Off);
    QCOMPARE(call("memory_add", note("Still off", "user")), "memory_off");
    QCOMPARE(document(kUser).entries.size(), 0);
    QCOMPARE(document(kUser).suggestions.size(), 0);
}

void TstMemoryModes::modesBelongToPluginScopeAndProject()
{
    const QString other = m_dir->filePath("other");
    QVERIFY(MemoryModes::store(kPlugin, kProject, m_root, MemoryMode::Ask));
    QCOMPARE(MemoryModes::stored(kPlugin, kProject, m_root), MemoryMode::Ask);
    QCOMPARE(MemoryModes::stored(kPlugin, kProject, other), MemoryMode::Off);
    QCOMPARE(MemoryModes::stored(kPlugin, kUser, m_root), MemoryMode::Off);
    QCOMPARE(MemoryModes::stored("another", kProject, m_root), MemoryMode::Off);

    // Without a project there is nothing to store a mode for.
    QVERIFY(!MemoryModes::store(kPlugin, kProject, {}, MemoryMode::Ask));
    QCOMPARE(MemoryModes::stored(kPlugin, kProject, {}), MemoryMode::Off);
    // Auto is never stored without the code it was chosen for.
    QVERIFY(!MemoryModes::store(kPlugin, kUser, {}, MemoryMode::Auto));
    QCOMPARE(MemoryModes::stored(kPlugin, kUser, {}), MemoryMode::Off);
}

// Calls ----------------------------------------------------------------------

void TstMemoryModes::askOnlySuggests()
{
    startHost();
    setMode(kProject, MemoryMode::Ask);
    beginRun();
    QCOMPARE(call("memory_add", note("Tests run with ctest")), "suggested");
    QCOMPARE(call("memory_add", note("Builds need ninja")), "suggested");
    QCOMPARE(document(kProject).entries.size(), 0);
    QCOMPARE(document(kProject).suggestions.size(), 2);
    const MemorySuggestion first = document(kProject).suggestions.at(0);
    const MemorySuggestion second = document(kProject).suggestions.at(1);
    QCOMPARE(first.by.plugin, kPlugin);
    QCOMPARE(first.by.model, "small");
    QCOMPARE(first.conversation, "c-1");

    std::optional<MemoryResult> accepted;
    store().acceptSuggestion(first.id, 0, {}, false,
                             [&](const MemoryResult &result) { accepted = result; });
    QTRY_VERIFY(accepted);
    QVERIFY(accepted->ok);
    QCOMPARE(document(kProject).entries.size(), 1);
    QCOMPARE(document(kProject).entries.first().current.text, "Tests run with ctest");

    std::optional<MemoryResult> rejected;
    store().rejectSuggestion(second.id, [&](const MemoryResult &result) { rejected = result; });
    QTRY_VERIFY(rejected);
    QVERIFY(rejected->ok);
    QCOMPARE(document(kProject).entries.size(), 1);
    QCOMPARE(document(kProject).suggestions.size(), 0);
    QCOMPARE(call("memory_add", note("Builds need ninja")), "rejected_before");
}

void TstMemoryModes::autoSavesWithinTheLimit()
{
    startHost();
    setMode(kProject, MemoryMode::Auto);
    beginRun();
    QStringList codes;
    for (int i = 0; i < 25; ++i)
        codes << call("memory_add", note(QStringLiteral("Fact number %1").arg(i)));
    QCOMPARE(codes.mid(0, 10), QStringList(10, "saved"));
    QCOMPARE(codes.mid(10, 10), QStringList(10, "suggested"));
    QCOMPARE(codes.mid(20), QStringList(5, "limit_reached"));
    QCOMPARE(document(kProject).entries.size(), 10);
    QCOMPARE(document(kProject).suggestions.size(), 10);
    QVERIFY(!document(kProject).entries.first().reviewed);

    // The next run may save again.
    m_host->endRun(kRun);
    beginRun("r-2");
    QCOMPARE(call("memory_add", note("A new fact"), "r-2"), "saved");
}

void TstMemoryModes::lockedEntriesOnlySuggest_data()
{
    QTest::addColumn<bool>("byUser");
    QTest::addColumn<QString>("tool");

    QTest::newRow("change of a note by the user") << true << "memory_update";
    QTest::newRow("archive of a note by the user") << true << "memory_archive";
    QTest::newRow("change of a pinned note") << false << "memory_update";
    QTest::newRow("archive of a pinned note") << false << "memory_archive";
}

void TstMemoryModes::lockedEntriesOnlySuggest()
{
    QFETCH(bool, byUser);
    QFETCH(QString, tool);
    startHost();
    setMode(kProject, MemoryMode::Auto);
    beginRun();
    if (byUser)
        addNote("The old text");
    else
        QCOMPARE(call("memory_add", note("The old text")), "saved");
    const QString id = document(kProject).entries.first().id;
    const auto change = [&] {
        QJsonObject arguments{{"id", id},
                              {"version", document(kProject).entries.first().current.version},
                              {"reason", "Outdated"}};
        if (tool == "memory_update")
            arguments.insert("text", "The new text");
        return call(tool, arguments);
    };
    if (!byUser)
        QVERIFY(pin(id).ok);

    QCOMPARE(change(), "suggested");
    QCOMPARE(document(kProject).entries.first().current.text, "The old text");
    QVERIFY(!document(kProject).entries.first().current.archived);
    QCOMPARE(document(kProject).suggestions.size(), 1);
    QCOMPARE(document(kProject).suggestions.first().because, "locked");
}

void TstMemoryModes::scopesHaveTheirOwnMode()
{
    startHost();
    setMode(kProject, MemoryMode::Auto);
    beginRun();
    QCOMPARE(call("memory_add", note("For all", "user")), "memory_off");
    QCOMPARE(call("memory_add", note("For this one", "project")), "saved");
    setMode(kUser, MemoryMode::Ask);
    m_host->endRun(kRun);
    beginRun("r-2");
    QCOMPARE(call("memory_add", note("For all", "user"), "r-2"), "suggested");
}

void TstMemoryModes::actionWithoutTheRightChangesNothing()
{
    startHost();
    setMode(kProject, MemoryMode::Auto);
    beginRun(kRun, "c-1", Action::MemoryRight::Read);
    QCOMPARE(call("memory_add", note("Not allowed")), "not_allowed");
    // A run the core did not start with a package has no modes at all.
    QVERIFY(m_host->beginRun(kPlugin, "r-unknown", kTools));
    QCOMPARE(call("memory_add", note("Not known"), "r-unknown"), "memory_off");
    QCOMPARE(document(kProject).entries.size(), 0);
}

void TstMemoryModes::withoutSandboxEveryModeIsOff()
{
    startHost();
    setMode(kProject, MemoryMode::Auto);
    addNote("Never sent");
    m_service.reset();
    m_host.reset();

    setSandbox(false);
    QSettings().setValue("plugins/relay/approvedWithoutSandbox", true);
    QTest::ignoreMessage(QtWarningMsg,
                         "bwrap not found: plugin relay runs without filesystem sandboxing");
    startHost();
    QCOMPARE(m_service->mode(kPlugin, kProject), MemoryMode::Auto); // still what the user chose
    PackageInput input;
    m_service->fillPackage(kPlugin, input);
    QVERIFY(input.notes.isEmpty());
    QVERIFY(input.memoryScopes.isEmpty());
    beginRun();
    QCOMPARE(call("memory_add", note("Not saved")), "memory_off");
}

void TstMemoryModes::lowerModeCountsAtOnce()
{
    startHost();
    setMode(kProject, MemoryMode::Auto);
    beginRun();
    QCOMPARE(call("memory_add", note("One")), "saved");
    setMode(kProject, MemoryMode::Ask);
    QCOMPARE(call("memory_add", note("Two")), "suggested");
    setMode(kProject, MemoryMode::Off);
    QCOMPARE(call("memory_add", note("Three")), "memory_off");
}

void TstMemoryModes::higherModeCountsFromTheNextRun()
{
    startHost();
    beginRun();
    setMode(kProject, MemoryMode::Auto);
    QCOMPARE(call("memory_add", note("One")), "memory_off");
    m_host->endRun(kRun);
    beginRun("r-2");
    QCOMPARE(call("memory_add", note("One"), "r-2"), "saved");
}

void TstMemoryModes::changedPluginOnlySuggests_data()
{
    QTest::addColumn<QString>("change");

    QTest::newRow("one byte more") << "byte";
    QTest::newRow("a new hidden file") << "file";
    QTest::newRow("another name") << "name";
    QTest::newRow("a link out of the folder") << "link";
}

void TstMemoryModes::changedPluginOnlySuggests()
{
    QFETCH(QString, change);
    startHost();
    writeFile(pluginFolder() + "/lib/data.txt", "data");
    setMode(kProject, MemoryMode::Auto);
    beginRun();
    QCOMPARE(call("memory_add", note("Before")), "saved");

    if (change == "byte") {
        QFile code(pluginFolder() + "/main.py");
        QVERIFY(code.open(QIODevice::Append));
        QCOMPARE(code.write("\n"), 1);
    } else if (change == "file") {
        writeFile(pluginFolder() + "/lib/.hidden", "");
    } else if (change == "name") {
        QVERIFY(QFile::rename(pluginFolder() + "/lib/data.txt", pluginFolder() + "/lib/d.txt"));
    } else {
        QVERIFY(QFile::link(m_root, pluginFolder() + "/lib/out"));
    }
    QCOMPARE(call("memory_add", note("After")), "suggested");
    QCOMPARE(document(kProject).entries.size(), 1);
}

void TstMemoryModes::autoNeedsAFolderThatCanBeChecked()
{
    startHost();
    setMode(kProject, MemoryMode::Ask);
    QVERIFY(QFile::link(m_root, pluginFolder() + "/out"));
    std::optional<bool> done;
    m_service->setMode(kPlugin, kProject, MemoryMode::Auto, [&done](bool ok) { done = ok; });
    QTRY_VERIFY(done);
    QVERIFY(!*done);
    QCOMPARE(m_service->mode(kPlugin, kProject), MemoryMode::Ask);
}

void TstMemoryModes::outsideContentStaysWithTheConversation()
{
    startHost();
    setMode(kProject, MemoryMode::Auto);
    beginRun();
    QCOMPARE(call("memory_add", note("One")), "saved");
    QCOMPARE(call("memory_add", note("Two"), kRun, true), "suggested");
    QCOMPARE(document(kProject).suggestions.first().outside, OutsideContent::Yes);
    m_host->endRun(kRun);

    beginRun("r-2", "c-1"); // the model still has the text of the first run
    QCOMPARE(call("memory_add", note("Three"), "r-2"), "suggested");
    beginRun("r-3", "c-2");
    QCOMPARE(call("memory_add", note("Four"), "r-3"), "saved");
}

// Notes for a run ------------------------------------------------------------

void TstMemoryModes::runGetsOnlyNotesOfEnabledScopes()
{
    startHost();
    addNote("For this project");
    addNote("For all projects", kUser);
    const auto sent = [this] {
        PackageInput input;
        m_service->fillPackage(kPlugin, input);
        QStringList texts;
        for (const PackageNote &sentNote : input.notes)
            texts << sentNote.text;
        return std::pair(input.memoryScopes, texts);
    };
    using Sent = std::pair<QStringList, QStringList>;
    QCOMPARE(sent(), Sent());
    setMode(kProject, MemoryMode::Ask);
    QCOMPARE(sent(), Sent({"project"}, {"For this project"}));
    setMode(kUser, MemoryMode::Ask);
    QCOMPARE(sent(), Sent({"project", "user"}, {"For all projects", "For this project"}));

    // The modes and notes of another project are its own.
    openProject(m_dir->filePath("other"));
    QCOMPARE(sent(), Sent({"user"}, {"For all projects"}));
}

void TstMemoryModes::notesAreLimitedAndSorted()
{
    const QDateTime start(QDate(2026, 1, 1), QTime(12, 0), QTimeZone::UTC);
    const auto entry = [&start](const QString &id, int minute, qsizetype size, bool pinned) {
        MemoryEntry result;
        result.id = id;
        result.createdAt = start.addSecs(minute * 60);
        result.current.at = result.createdAt;
        result.current.text = QString(size, 'x');
        result.current.pinned = pinned;
        return result;
    };
    MemoryDocument user;
    user.entries = {entry("u-pinned", 0, 1000, true), entry("u-new", 99, 500, false)};
    MemoryDocument project;
    project.scope = kProject;
    for (int i = 0; i < 14; ++i)
        project.entries.append(
            entry(QStringLiteral("p-%1").arg(i, 2, 10, QChar('0')), i, 600, false));
    project.entries.append(entry("p-archived", 50, 10, true));
    project.entries.last().current.archived = true;

    const MemoryChoice choice = MemoryPolicy::choose({&project, &user});
    // 1000 bytes pinned and eleven times 600 fit into 8 KiB, so the three oldest
    // notes of the project and the unpinned one of the user do not.
    QStringList ids;
    for (const PackageNote &chosen : choice.notes)
        ids << chosen.id;
    QCOMPARE(ids, QStringList({"u-pinned", "p-03", "p-04", "p-05", "p-06", "p-07", "p-08", "p-09",
                               "p-10", "p-11", "p-12", "p-13"}));
    QCOMPARE(choice.omitted, 4);
}

// Sandbox --------------------------------------------------------------------

void TstMemoryModes::sandboxHidesMemoryAndSettings_data()
{
    QTest::addColumn<QString>("granted"); // below the environment folder
    QTest::addColumn<QStringList>("hidden");

    const QStringList always{"config/AIditor", "data/AIditor"};
    QTest::newRow("nothing granted") << QString() << always;
    QTest::newRow("folder around them") << "." << always;
    QTest::newRow("the folder itself") << "data/AIditor" << always;
    QTest::newRow("a folder in it")
        << "data/AIditor/memory" << always + QStringList{"data/AIditor/memory"};
    QTest::newRow("a link to the folder around them")
        << "link" << always + QStringList{"link/config/AIditor", "link/data/AIditor"};
}

void TstMemoryModes::sandboxHidesMemoryAndSettings()
{
    QFETCH(QString, granted);
    QFETCH(QStringList, hidden);
    PluginSandbox::createAppFolders();
    QVERIFY(QDir().mkpath(m_environment.filePath("data/AIditor/memory")));
    QFile::remove(m_environment.filePath("link"));
    QVERIFY(QFile::link(m_environment.path(), m_environment.filePath("link")));

    PluginManifest manifest = PluginManifest::fromFile(pluginFolder() + "/plugin.json");
    QStringList extra;
    if (!granted.isEmpty())
        extra << QDir::cleanPath(m_environment.filePath(granted));
    const QStringList args = PluginSandbox::wrap(manifest, m_root, extra);
    // The mounts in their order. The last one for a place wins.
    for (const QString &place : std::as_const(hidden)) {
        const qsizetype at = args.lastIndexOf(m_environment.filePath(place));
        QVERIFY2(at > 0, qPrintable(place));
        QCOMPARE(args.at(at - 1), "--tmpfs");
    }
    if (!extra.isEmpty())
        QVERIFY(args.indexOf(extra.first()) < args.indexOf("--tmpfs", args.indexOf(extra.first())));

    // An installed plugin lies in the folder of the settings, and still starts.
    manifest.directory = m_environment.filePath("config/AIditor/plugins/relay");
    const QStringList installed = PluginSandbox::wrap(manifest, m_root, extra);
    const qsizetype own = installed.lastIndexOf("--ro-bind");
    QCOMPARE(installed.mid(own + 1, 2), QStringList(2, manifest.directory));
    QVERIFY(own > installed.lastIndexOf(m_environment.filePath("config/AIditor")));
}

void TstMemoryModes::pluginAroundTheSettingsDoesNotStart()
{
    QVERIFY(QDir().mkpath(m_environment.filePath("data/AIditor")));
    QFile::remove(m_environment.filePath("plugin.json"));
    QVERIFY(QFile::copy(pluginFolder() + "/plugin.json", m_environment.filePath("plugin.json")));
    qputenv("AIDITOR_PLUGIN_PATH", QFile::encodeName(QFileInfo(m_environment.path()).path()));
    PluginHost host(&m_services);
    host.discoverPlugins();
    const PluginManifest *manifest = host.manifestById(kPlugin);
    QVERIFY(manifest);
    QCOMPARE(manifest->directory, m_environment.path());
    QVERIFY(!host.startPlugin(kPlugin, nullptr));
    QFile::remove(m_environment.filePath("plugin.json"));
}

void TstMemoryModes::realSandboxHidesMemoryAndSettings()
{
    qputenv("PATH", m_realPath);
    const auto restorePath =
        qScopeGuard([this] { qputenv("PATH", QFile::encodeName(m_environment.filePath("bin"))); });
    NEEDS_REAL_SANDBOX();

    PluginSandbox::createAppFolders();
    const QString notes = m_environment.filePath("data/AIditor/memory/user.json");
    const QString settings = m_environment.filePath("config/AIditor/settings.conf");
    writeFile(notes, "secret");
    writeFile(settings, "secret");
    // In the same granted folder, but not hidden. Without it the test would also
    // pass if the plugin never started.
    const QString visible = m_environment.filePath("visible.txt");
    writeFile(visible, "visible");
    PluginManifest manifest = PluginManifest::fromFile(pluginFolder() + "/plugin.json");
    manifest.command = {
        "/bin/sh", "-c",
        QStringLiteral("cat '%1' '%2' '%3'; echo changed > '%1'; echo changed > '%2'")
            .arg(notes, settings, visible)};
    QStringList args = PluginSandbox::wrap(manifest, m_root, {m_environment.path()});
    QProcess plugin;
    plugin.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    plugin.start(args.takeFirst(), args);
    QVERIFY(plugin.waitForFinished());
    QCOMPARE(plugin.readAllStandardOutput(), "visible");
    for (const QString &path : {notes, settings}) {
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), "secret");
    }
}

// The recovery copies hold unsaved text of any file, also outside the project.
// Their folder is the app data folder, which with these names does not lie in
// the folder of the notes.
void TstMemoryModes::sandboxHidesRecoveryCopies_data()
{
    QTest::addColumn<QString>("granted"); // below the environment folder
    QTest::addColumn<QString>("hidden");

    QTest::newRow("folder around it") << "." << "data/AIditorTest/tst_memorymodes/recovery";
    QTest::newRow("the folder itself") << "data/AIditorTest/tst_memorymodes/recovery"
                                       << "data/AIditorTest/tst_memorymodes/recovery";
    QTest::newRow("a link to the folder around it")
        << "link" << "link/data/AIditorTest/tst_memorymodes/recovery";
}

void TstMemoryModes::sandboxHidesRecoveryCopies()
{
    QFETCH(QString, granted);
    QFETCH(QString, hidden);
    QCOMPARE(RecoveryStore::defaultDir(),
             m_environment.filePath("data/AIditorTest/tst_memorymodes/recovery"));
    PluginSandbox::createAppFolders();
    QVERIFY(QDir().mkpath(m_environment.filePath("data/AIditorTest/tst_memorymodes/recovery")));
    QFile::remove(m_environment.filePath("link"));
    QVERIFY(QFile::link(m_environment.path(), m_environment.filePath("link")));

    const PluginManifest manifest = PluginManifest::fromFile(pluginFolder() + "/plugin.json");
    const QString extra = QDir::cleanPath(m_environment.filePath(granted));
    const QStringList args = PluginSandbox::wrap(manifest, m_root, {extra});
    const qsizetype at = args.lastIndexOf(m_environment.filePath(hidden));
    QVERIFY2(at > 0, qPrintable(hidden));
    QCOMPARE(args.at(at - 1), "--tmpfs");
    QVERIFY(args.indexOf(extra) > 0);
    QVERIFY(at > args.indexOf(extra)); // after the grant: the last mount of a place wins
    QVERIFY(PluginSandbox::containsAppFolders(m_environment.filePath("data/AIditorTest")));
}

void TstMemoryModes::realSandboxHidesRecoveryCopies()
{
    qputenv("PATH", m_realPath);
    const auto restorePath =
        qScopeGuard([this] { qputenv("PATH", QFile::encodeName(m_environment.filePath("bin"))); });
    NEEDS_REAL_SANDBOX();

    PluginSandbox::createAppFolders();
    RecoveryStore store;
    RecoveryStore::Origin origin;
    origin.untitledName = "Untitled 1";
    QVERIFY(store.write("buffer", "secret", origin));
    store.waitForWrites();
    const QStringList folders =
        QDir(store.dir()).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    QCOMPARE(folders.size(), 1);
    const QString folder = store.dir() + "/" + folders.first();
    const QStringList copies = QDir(folder).entryList(QDir::Files);
    QCOMPARE(copies.size(), 1);
    const QString copy = folder + "/" + copies.first();
    // In the same granted folder, but not hidden: proves that the plugin ran.
    const QString visible = m_environment.filePath("visible.txt");
    writeFile(visible, "visible");

    PluginManifest manifest = PluginManifest::fromFile(pluginFolder() + "/plugin.json");
    manifest.command = {"/bin/sh", "-c",
                        QStringLiteral("cat '%1' '%2'; echo changed > '%1'").arg(copy, visible)};
    QStringList args = PluginSandbox::wrap(manifest, m_root, {m_environment.path()});
    QProcess plugin;
    plugin.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    plugin.start(args.takeFirst(), args);
    QVERIFY(plugin.waitForFinished());
    QCOMPARE(plugin.readAllStandardOutput(), "visible");
    QFile file(copy);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QVERIFY(file.readAll().contains("\"secret\""));
}

// The page -------------------------------------------------------------------

void TstMemoryModes::pageAsksBeforeAuto()
{
    startHost();
    openPage();
    auto *project = part<QComboBox>("memoryProjectMode");
    auto *user = part<QComboBox>("memoryUserMode");
    QCOMPARE(project->currentText(), "Off");
    QCOMPARE(user->currentText(), "Off");
    choose(project, MemoryMode::Ask); // without a question
    QCOMPARE(m_service->mode(kPlugin, kProject), MemoryMode::Ask);

    // Enter in the dialog must not confirm anything.
    withDialog<QDialog>(m_page.get(), [](QDialog *dialog) {
        QCOMPARE(dialog->windowTitle(), "Save without asking in this project?");
        QVERIFY(dialog->findChild<QPushButton *>("memoryCancel")->isDefault());
        QTest::keyClick(dialog, Qt::Key_Return);
    });
    choose(project, MemoryMode::Auto);
    QCOMPARE(m_service->mode(kPlugin, kProject), MemoryMode::Ask);
    QCOMPARE(project->currentText(), "Ask");

    withDialog<QDialog>(m_page.get(), [](QDialog *dialog) {
        dialog->findChild<QPushButton *>("memoryConfirm")->click();
    });
    choose(project, MemoryMode::Auto);
    QTRY_COMPARE(m_service->mode(kPlugin, kProject), MemoryMode::Auto);

    // For all projects the user must also say that they have understood it.
    withDialog<QDialog>(m_page.get(), [](QDialog *dialog) {
        QCOMPARE(dialog->windowTitle(), "Save without asking in all projects?");
        QVERIFY(dialog->findChild<QLabel *>("memoryAutoText")->text().contains("Warning:"));
        auto *confirm = dialog->findChild<QPushButton *>("memoryConfirm");
        QVERIFY(!confirm->isEnabled());
        dialog->findChild<QCheckBox *>("memoryAutoUnderstood")->click();
        QVERIFY(confirm->isEnabled());
        confirm->click();
    });
    choose(user, MemoryMode::Auto);
    QTRY_COMPARE(m_service->mode(kPlugin, kUser), MemoryMode::Auto);
    QTRY_COMPARE(user->currentText(), "Auto");
}

void TstMemoryModes::pageWarnsAboutCloudPlugins()
{
    if (!mayCreateUnixSockets())
        QSKIP("a plugin with a network right needs a Unix socket, which is not allowed here");
    writePlugin({{"network", QJsonObject{{"hosts", QJsonArray{"api.example.org:443"}}}}});
    startHost();
    openPage();
    QVERIFY(!part<QLabel>("memoryModeWarning")->isVisible());
    choose(part<QComboBox>("memoryProjectMode"), MemoryMode::Ask);
    QTRY_COMPARE(part<QLabel>("memoryModeWarning")->text(),
                 "Relay sends the notes to api.example.org:443.");
    QVERIFY(part<QLabel>("memoryModeWarning")->isVisible());

    withDialog<QDialog>(m_page.get(), [](QDialog *dialog) {
        const auto *cloud = dialog->findChild<QLabel *>("memoryAutoCloud");
        QVERIFY(cloud);
        QVERIFY(cloud->text().contains("api.example.org:443"));
        dialog->reject();
    });
    choose(part<QComboBox>("memoryProjectMode"), MemoryMode::Auto);
    QCOMPARE(m_service->mode(kPlugin, kProject), MemoryMode::Ask);
}

void TstMemoryModes::pageShowsTheWholeNote()
{
    startHost();
    addNote("Percent values are limited in src/clamp.cpp. Do not limit them again in the user "
            "interface, because the second limit hides errors in the calculation.");
    // As in the settings: the page gets its notes before it is shown.
    m_page = std::make_unique<MemoryPage>();
    m_page->setService(m_service.get());
    QTRY_COMPARE(part<QListWidget>("memoryList")->count(), 1);
    for (const int width : {700, 1600, 640}) {
        m_page->resize(width, 600);
        m_page->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_page.get()));
        QCoreApplication::processEvents();
        const auto *text = part<QPlainTextEdit>("memoryNote");
        QVERIFY(text->toPlainText().endsWith("calculation."));
        QVERIFY2(text->verticalScrollBar()->maximum() == 0,
                 qPrintable(QStringLiteral("cut off at width %1").arg(width)));
    }
}

void TstMemoryModes::pageEditsNotes()
{
    startHost();
    openPage();
    withDialog<QDialog>(m_page.get(), [](QDialog *dialog) {
        auto *text = dialog->findChild<QPlainTextEdit *>("memoryNoteText");
        auto *save = dialog->findChild<QPushButton *>("memoryConfirm");
        QVERIFY(!save->isEnabled());
        text->setPlainText(QString(601, 'x'));
        QVERIFY(!save->isEnabled());
        text->setPlainText("Use tabs");
        save->click();
    });
    click("memoryNew");
    auto *list = part<QListWidget>("memoryList");
    QTRY_COMPARE(list->count(), 1);
    const QString id = document(kProject).entries.first().id;
    const auto entry = [&] { return *document(kProject).entry(id); };
    QCOMPARE(entry().current.text, "Use tabs");

    auto *text = part<QPlainTextEdit>("memoryNote");
    text->setPlainText("Use spaces");
    QCOMPARE(entry().current.text, "Use tabs"); // not before it is saved
    click("memoryDiscard");
    QCOMPARE(text->toPlainText(), "Use tabs");
    text->setPlainText("Use spaces");
    click("memorySave");
    QTRY_COMPARE(entry().current.text, "Use spaces");

    click("memoryPin");
    QTRY_VERIFY(entry().current.pinned);
    click("memoryPin");
    QTRY_VERIFY(!entry().current.pinned);
    click("memoryArchive");
    QTRY_VERIFY(entry().current.archived);
    QTRY_COMPARE(list->count(), 0);

    show("Archive");
    QCOMPARE(list->count(), 1);
    QVERIFY(text->isReadOnly());
    QCOMPARE(part<QPushButton>("memoryArchive")->text(), "Restore");
    click("memoryArchive");
    QTRY_VERIFY(!entry().current.archived);

    show("Notes");
    click("memoryMove");
    QTRY_COMPARE(document(kUser).entries.size(), 1);
    QCOMPARE(document(kUser).entries.first().current.text, "Use spaces");
    QVERIFY(entry().current.archived);
}

void TstMemoryModes::pageAsksBeforeSavingASecret()
{
    startHost();
    addNote("The server is in the cellar");
    openPage();
    QTRY_COMPARE(part<QListWidget>("memoryList")->count(), 1);
    const QString secret = "password = hunter2hunter2";
    const auto answer = [this](const QString &choice) {
        withDialog<QMessageBox>(m_page.get(), [choice](QMessageBox *box) {
            for (QAbstractButton *button : box->buttons()) {
                if (button->text().remove('&') == choice)
                    button->click();
            }
        });
    };
    part<QPlainTextEdit>("memoryNote")->setPlainText(secret);
    answer("Cancel");
    std::optional<bool> saved;
    m_page->save([&saved](bool ok) { saved = ok; });
    QTRY_VERIFY(saved);
    QVERIFY(!*saved);
    QCOMPARE(document(kProject).entries.first().current.text, "The server is in the cellar");
    QCOMPARE(part<QPlainTextEdit>("memoryNote")->toPlainText(), secret); // not lost

    saved.reset();
    answer("Save");
    m_page->save([&saved](bool ok) { saved = ok; });
    QTRY_VERIFY(saved);
    QVERIFY(*saved);
    QCOMPARE(document(kProject).entries.first().current.text, secret);
}

void TstMemoryModes::pageShowsHistoryAndLog()
{
    startHost();
    addNote("First");
    openPage();
    QTRY_COMPARE(part<QListWidget>("memoryList")->count(), 1);
    part<QPlainTextEdit>("memoryNote")->setPlainText("Second");
    click("memorySave");
    QTRY_COMPARE(document(kProject).entries.first().current.version, 2);

    withDialog<QDialog>(m_page.get(), [](QDialog *dialog) {
        auto *versions = dialog->findChild<QListWidget *>("memoryVersions");
        QCOMPARE(versions->count(), 2);
        QVERIFY(versions->item(0)->text().startsWith("Version 2: changed by you on "));
        QVERIFY(!dialog->findChild<QPushButton *>("memoryUseVersion")->isEnabled());
        versions->setCurrentRow(1);
        QCOMPARE(dialog->findChild<QPlainTextEdit *>("memoryVersionText")->toPlainText(), "First");
        dialog->findChild<QPushButton *>("memoryUseVersion")->click();
    });
    click("memoryHistory");
    QTRY_COMPARE(document(kProject).entries.first().current.text, "First");
    QCOMPARE(document(kProject).entries.first().current.version, 3);

    bool seen = false;
    withDialog<QDialog>(m_page.get(), [&seen](QDialog *dialog) {
        const QStringList lines =
            dialog->findChild<QPlainTextEdit *>("memoryLog")->toPlainText().split('\n');
        QCOMPARE(lines.size(), 3);
        QVERIFY2(lines.at(0).contains("you: revert"), qPrintable(lines.at(0))); // the latest first
        QVERIFY2(lines.at(2).contains("you: create"), qPrintable(lines.at(2)));
        QVERIFY(!lines.join(' ').contains("First")); // never the text
        seen = true;
        dialog->accept();
    });
    click("memoryShowLog");
    QTRY_VERIFY(seen);
}

void TstMemoryModes::pageDeletesOnlyAfterAQuestion()
{
    startHost();
    addNote("Keep the log");
    addNote("keep the log short");
    addNote("Something else");
    openPage();
    auto *list = part<QListWidget>("memoryList");
    QTRY_COMPARE(list->count(), 3);
    for (int i = 0; i < 3; ++i) {
        if (list->item(i)->text().startsWith("Keep the log\n"))
            list->setCurrentRow(i);
    }
    withDialog<QDialog>(m_page.get(), [](QDialog *dialog) {
        QCOMPARE(dialog->findChild<QPlainTextEdit *>("memoryDeleteText")->toPlainText(),
                 "Keep the log");
        QCOMPARE(dialog->findChild<QPlainTextEdit *>("memoryRelated")->toPlainText(),
                 "keep the log short");
        dialog->reject();
    });
    click("memoryDelete");
    QCOMPARE(list->count(), 3);
    withDialog<QDialog>(m_page.get(), [](QDialog *dialog) {
        dialog->findChild<QPushButton *>("memoryConfirm")->click();
    });
    click("memoryDelete");
    QTRY_COMPARE(list->count(), 2);
    for (const MemoryEntry &left : document(kProject).entries)
        QVERIFY(left.current.text != "Keep the log");
}

void TstMemoryModes::pageDecidesAboutSuggestions()
{
    startHost();
    setMode(kProject, MemoryMode::Ask);
    beginRun();
    QCOMPARE(call("memory_add", note(QStringLiteral("Hidden​ text"))), "suggested");
    QCOMPARE(call("memory_add", note("Bad idea")), "suggested");
    openPage();
    show("Suggestions");
    auto *list = part<QListWidget>("memoryList");
    QCOMPARE(list->count(), 2);
    QCOMPARE(part<QLabel>("memoryState")->text(), "Relay wants to remember:");
    QCOMPARE(part<QPlainTextEdit>("memoryNote")->toPlainText(), "Hidden[U+200B] text");
    QVERIFY(part<QPlainTextEdit>("memoryNote")->isReadOnly());
    QVERIFY(part<QLabel>("memoryInfo")->text().contains("Reason: Needed later"));

    click("memoryEditSuggestion");
    QCOMPARE(part<QPlainTextEdit>("memoryNote")->toPlainText(), "Hidden text");
    part<QPlainTextEdit>("memoryNote")->setPlainText("Better text");
    click("memoryAccept");
    QTRY_COMPARE(document(kProject).entries.size(), 1);
    QCOMPARE(document(kProject).entries.first().current.text, "Better text");

    QTRY_COMPARE(list->count(), 1);
    QCOMPARE(part<QPlainTextEdit>("memoryNote")->toPlainText(), "Bad idea");
    click("memoryReject");
    QTRY_COMPARE(list->count(), 0);
    QCOMPARE(document(kProject).entries.size(), 1);
}

void TstMemoryModes::pageShowsUnreviewedChanges()
{
    startHost();
    setMode(kProject, MemoryMode::Auto);
    beginRun();
    QCOMPARE(call("memory_add", note("Seen")), "saved");
    QCOMPARE(call("memory_add", note("Undone")), "saved");
    openPage();
    show("Not reviewed");
    auto *list = part<QListWidget>("memoryList");
    QCOMPARE(list->count(), 2);
    const auto select = [list](const QString &text) {
        for (int i = 0; i < list->count(); ++i) {
            if (list->item(i)->text().startsWith(text))
                list->setCurrentRow(i);
        }
    };
    select("Seen");
    click("memoryKeep");
    QTRY_COMPARE(list->count(), 1);
    select("Undone");
    click("memoryUndo");
    QTRY_COMPARE(list->count(), 0);
    for (const MemoryEntry &entry : document(kProject).entries) {
        QVERIFY(entry.reviewed);
        QCOMPARE(entry.current.archived, entry.current.text == "Undone");
    }
}

void TstMemoryModes::settingsSaveEditedNotes()
{
    startHost();
    addNote("Before");
    SettingsDialog dialog;
    dialog.setMemory(m_service.get());
    dialog.showMemory();
    dialog.show();
    auto *text = dialog.findChild<QPlainTextEdit *>("memoryNote");
    QTRY_COMPARE(text->toPlainText(), "Before");
    text->setPlainText(QString(601, 'x'));
    dialog.accept();
    QTRY_VERIFY(dialog.findChild<QPushButton *>("memoryDiscard")->isVisible());
    QVERIFY(dialog.isVisible()); // it cannot be saved, so nothing is lost
    text->setPlainText("After");
    dialog.accept();
    QTRY_VERIFY(!dialog.isVisible());
    QCOMPARE(document(kProject).entries.first().current.text, "After");
}

void TstMemoryModes::dockLeadsToSuggestions()
{
    QSettings().setValue("plugins/plaintransport/approvedPermissions",
                         QStringList{"assistant.context", "assistant.edit", "assistant.memory"});
    QVERIFY(MemoryModes::store("plaintransport", kProject, m_root, MemoryMode::Ask));
    writeFile(m_root + "/notes.txt", "text\n");
    MainWindow window;
    window.resize(1200, 800);
    window.openFile(m_root + "/notes.txt");
    window.showAllPanels(m_root);
    window.show();
    auto *link = window.findChild<QPushButton *>("assistantMemoryLink");
    QVERIFY(!link->isVisible());

    PluginHost *host = window.pluginHost();
    QVERIFY(host->startPlugin("plaintransport", &window));
    QTRY_VERIFY(host->runningPlugin("plaintransport")->isRunning());
    // The actions and the notes have been read.
    QTRY_VERIFY(window.findChild<ActionCommands *>()->action("chat"));
    QTRY_VERIFY(window.findChild<MemoryService *>()->store().snapshot().project);
    window.findChild<QPlainTextEdit *>("assistantInput")
        ->setPlainText(QString::fromUtf8(
            QJsonDocument(QJsonObject{{"calls", QJsonArray{QJsonArray{"memory_add",
                                                                      note("From the panel")}}}})
                .toJson(QJsonDocument::Compact)));
    QTest::keyClick(window.findChild<QPlainTextEdit *>("assistantInput"), Qt::Key_Return);
    QTRY_VERIFY(link->isVisible());
    QCOMPARE(link->text(), "1 memory suggestion");

    bool seen = false;
    withDialog<SettingsDialog>(&window, [&seen](SettingsDialog *dialog) {
        const auto close = qScopeGuard([dialog] { dialog->reject(); });
        seen = dialog->findChild<QPlainTextEdit *>("memoryNote")->isVisible();
        QCOMPARE(dialog->findChild<QPlainTextEdit *>("memoryNote")->toPlainText(),
                 "From the panel");
        dialog->findChild<QPushButton *>("memoryAccept")->click();
        QTRY_COMPARE(dialog->findChild<QListWidget *>("memoryList")->count(), 0);
    });
    link->click();
    QVERIFY(seen);
    QTRY_VERIFY(!link->isVisible());
}

QTEST_MAIN(TstMemoryModes)
#include "tst_memorymodes.moc"
