// "Refactor with AI" from end to end: select code, start the action, send it to
// an assistant, look at the suggested change, accept or reject it. The assistants
// are real plugin processes with the scripted model of fixtures/scripted_model.py;
// nothing reaches a network.
#include <QtTest>

#include <QAction>
#include <QContextMenuEvent>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>

#include <algorithm>
#include <memory>

#include "UnixSockets.h"
#include "ai/MemoryService.h"
#include "app/AssistantDock.h"
#include "app/CommandPalette.h"
#include "app/MainWindow.h"
#include "editor/EditorWidget.h"
#include "editor/LanguageFeatures.h"
#include "lsp/LspClient.h"
#include "plugins/PluginHost.h"
#include "plugins/PluginProcess.h"
#include "ui/ActionCommands.h"
#include "ui/DiffPreview.h"

namespace {

const QString kPlain = QStringLiteral("plaintransport");
const QString kClaude = QStringLiteral("codeclaude");
constexpr char kNoSockets[] = "codeclaude needs a Unix socket, which is not allowed here";

// CodeClaude has a network right, so it starts only with its proxy.
bool needsMissingSocket(const QString &plugin)
{
    return plugin == kClaude && !mayCreateUnixSockets();
}
const QString kFile = QStringLiteral("main.cpp");
const QString kMenu = QStringLiteral("context menu");
const QString kPalette = QStringLiteral("command palette");

const QString kOld = QStringLiteral("int sign(int value)\n"
                                    "{\n"
                                    "    if (value < 0)\n"
                                    "        return -1;\n"
                                    "    else\n"
                                    "        return value > 0 ? 1 : 0;\n"
                                    "}\n");
const QString kNew = QStringLiteral("int sign(int value)\n"
                                    "{\n"
                                    "    return (value > 0) - (value < 0);\n"
                                    "}\n");

// The selected function between many others, more than the budget of the action.
QString source(const QString &selected)
{
    const auto others = [](int from, int to) {
        QString text;
        for (int i = from; i < to; ++i)
            text += QStringLiteral("int number%1()\n{\n    return %1;\n}\n\n").arg(i);
        return text;
    };
    return others(0, 600) + selected + QLatin1Char('\n') + others(600, 1200);
}

const QJsonArray kSuggestion{
    "propose_edit",
    QJsonObject{{"path", kFile},
                {"edits", QJsonArray{QJsonObject{{"oldText", kOld}, {"newText", kNew}}}}}};

void writeFile(const QString &path, const QByteArray &content)
{
    QVERIFY(QDir().mkpath(QFileInfo(path).path()));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(content), content.size());
}

} // namespace

class TstRefactorFlow : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void cleanup();

    void acceptApplies_data();
    void acceptApplies();
    void rejectChangesNothing();
    void stopTakesSuggestionsBack_data();
    void stopTakesSuggestionsBack();
    void stopBeforeSending();
    void nextPromptIsKept();
    void failureIsShownInThePanel_data();
    void failureIsShownInThePanel();
    void refusalIsShownInThePanel();
    void notesFollowTheMemoryMode_data();
    void notesFollowTheMemoryMode();
    void problemsOfTheServerAreSent();
    void editorWorksWithoutAssistant();

private:
    void openWindow();
    void startAssistant(const QString &plugin);
    void select(const QString &text);
    // Triggers the entry "Refactor with AI"; false if there is none.
    bool startAction(const QString &way = kMenu);
    // Sends what the action put into the input, with these steps for the model
    // as its last paragraph.
    void send(const QJsonObject &steps);
    // What the model got to see in the only run that has ended so far.
    QJsonObject seen() const;
    QString transcript() const;
    void clickInPreview(const char *name); // as soon as the button works
    void expectUnchanged() const;

    EditorWidget *editor() const
    {
        return m_window->findChild<EditorWidget *>();
    }
    QPlainTextEdit *input() const
    {
        return m_window->findChild<QPlainTextEdit *>("assistantInput");
    }
    QLabel *notice() const
    {
        return m_window->findChild<QLabel *>("assistantNotice");
    }
    DiffPreview *preview() const
    {
        return m_window->findChild<DiffPreview *>();
    }
    QPushButton *stopButton() const;
    QByteArray onDisk() const;

    QTemporaryDir m_environment;
    std::unique_ptr<QTemporaryDir> m_dir;
    QString m_root;
    std::unique_ptr<MainWindow> m_window;
    QString m_streamed; // by the assistant, of all runs
};

void TstRefactorFlow::initTestCase()
{
    const QString python = QStandardPaths::findExecutable("python3");
    if (python.isEmpty())
        QSKIP("python3 is needed to run the plugins");

    // Neither read nor change the settings, notes and plugins of the user.
    QVERIFY(m_environment.isValid());
    qputenv("XDG_CONFIG_HOME", QFile::encodeName(m_environment.path()));
    qputenv("XDG_DATA_HOME", QFile::encodeName(m_environment.path()));
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_environment.path());
    QCoreApplication::setOrganizationName("AIditorTest");
    QCoreApplication::setApplicationName("tst_refactorflow");
    qputenv("XDG_RUNTIME_DIR", QFile::encodeName(m_environment.path())); // socket of the proxy

    // A PATH with stand-ins for the CLI that codeclaude starts and for bwrap,
    // which cannot start everywhere. Notes are only sent to a plugin with bwrap.
    const QString bin = m_environment.filePath("bin");
    QVERIFY(QDir().mkpath(bin));
    QVERIFY(QFile::link(python, bin + "/python3"));
    QVERIFY(QFile::link(AIDITOR_FIXTURES "/fake_claude.py", bin + "/claude"));
    writeFile(bin + "/bwrap", "#!/bin/sh\n"
                              "while [ \"$1\" != --chdir ]; do shift; done\n"
                              "cd \"$2\" && shift 2\n"
                              "case \"$1\" in */aiditor-netbridge) shift 3;; esac\n"
                              "exec \"$@\"\n");
    QVERIFY(QFile::setPermissions(bin + "/bwrap",
                                  QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
    qputenv("PATH", QFile::encodeName(bin));
    qputenv("AIDITOR_PLUGIN_PATH", AIDITOR_FIXTURES ":" AIDITOR_PLUGINS);
}

void TstRefactorFlow::init()
{
    QDir(MemoryStore::defaultDataDir()).removeRecursively();
    QSettings settings;
    settings.clear();
    settings.setValue("lsp/cpp/enabled", false); // start no real server
    const QStringList approved{"assistant.context",
                               "assistant.edit",
                               "assistant.memory",
                               "workspace:read",
                               "path:~/.claude",
                               "path:~/.claude.json",
                               "path:~/.local/bin:ro",
                               "path:~/.local/share/claude:ro",
                               "network:api.anthropic.com:443"};
    for (const QString &id : {kPlain, kClaude})
        settings.setValue(QStringLiteral("plugins/%1/approvedPermissions").arg(id), approved);

    m_dir = std::make_unique<QTemporaryDir>();
    QVERIFY(m_dir->isValid());
    m_root = QFileInfo(m_dir->path()).canonicalFilePath() + "/proj";
    writeFile(m_root + '/' + kFile, source(kOld).toUtf8());
    m_streamed.clear();
    openWindow();
}

void TstRefactorFlow::cleanup()
{
    m_window.reset();
    m_dir.reset();
}

void TstRefactorFlow::openWindow()
{
    m_window = std::make_unique<MainWindow>();
    m_window->resize(1200, 800);
    m_window->showAllPanels(m_root);
    m_window->show();
    QVERIFY(QTest::qWaitForWindowExposed(m_window.get()));
    m_window->openFile(m_root + '/' + kFile);
    QVERIFY(editor());
}

void TstRefactorFlow::startAssistant(const QString &plugin)
{
    PluginHost *host = m_window->pluginHost();
    QVERIFY(host->startPlugin(plugin, nullptr));
    QTRY_VERIFY(host->runningPlugin(plugin)->isRunning());
    connect(host->runningPlugin(plugin), &PluginProcess::notificationReceived, this,
            [this](const QString &method, const QJsonObject &params) {
                if (method == QLatin1String("assistant.delta"))
                    m_streamed += params["text"].toString();
            });
    // The actions and the notes have been read.
    QTRY_VERIFY(m_window->findChild<ActionCommands *>()->action("refactor"));
    QTRY_VERIFY(m_window->findChild<MemoryService *>()->store().snapshot().project);
}

void TstRefactorFlow::select(const QString &text)
{
    const int start = int(editor()->exactText().indexOf(text));
    QVERIFY(start >= 0);
    QTextCursor cursor(editor()->document());
    cursor.setPosition(start);
    cursor.setPosition(start + int(text.size()), QTextCursor::KeepAnchor);
    editor()->setTextCursor(cursor);
}

bool TstRefactorFlow::startAction(const QString &way)
{
    const QString title = QStringLiteral("Refactor with AI");
    if (way == kPalette) {
        for (QAction *action : m_window->actions()) {
            if (action->shortcut() == QKeySequence("Ctrl+Shift+P"))
                action->trigger();
        }
        auto *palette = m_window->findChild<CommandPalette *>();
        auto *filter = palette->findChild<QLineEdit *>();
        QTest::keyClicks(filter, title);
        const QListWidgetItem *first = palette->findChild<QListWidget *>()->item(0);
        const bool found = first && first->text() == "Assistant: " + title;
        QTest::keyClick(filter, found ? Qt::Key_Return : Qt::Key_Escape);
        return found;
    }

    QWidget *viewport = editor()->viewport();
    QContextMenuEvent event(QContextMenuEvent::Keyboard, QPoint(5, 5),
                            viewport->mapToGlobal(QPoint(5, 5)));
    QApplication::sendEvent(viewport, &event);
    const QPointer<QWidget> menu = QApplication::activePopupWidget();
    auto *entry = menu ? menu->findChild<QAction *>("aiAction_refactor") : nullptr;
    const bool found = entry && entry->text() == title;
    if (found)
        entry->trigger();
    if (menu)
        menu->close();
    return found;
}

void TstRefactorFlow::send(const QJsonObject &steps)
{
    input()->moveCursor(QTextCursor::End);
    input()->insertPlainText(
        "\n\n" + QString::fromUtf8(QJsonDocument(steps).toJson(QJsonDocument::Compact)));
    QTest::keyClick(input(), Qt::Key_Return);
}

QJsonObject TstRefactorFlow::seen() const
{
    return QJsonDocument::fromJson(m_streamed.toUtf8()).object();
}

QString TstRefactorFlow::transcript() const
{
    QStringList texts;
    const auto *scroll = m_window->findChild<QWidget *>("assistantScrollBody");
    for (const QLabel *label : scroll->findChildren<QLabel *>())
        texts << label->text();
    return texts.join('\n');
}

void TstRefactorFlow::clickInPreview(const char *name)
{
    auto *button = preview()->findChild<QPushButton *>(QLatin1String(name));
    QTRY_VERIFY(button->isVisible() && button->isEnabled());
    QTest::mouseClick(button, Qt::LeftButton);
}

QPushButton *TstRefactorFlow::stopButton() const
{
    for (QPushButton *button :
         m_window->findChild<AssistantDock *>()->findChildren<QPushButton *>()) {
        if (button->toolTip() == "Stop")
            return button;
    }
    return nullptr;
}

QByteArray TstRefactorFlow::onDisk() const
{
    QFile file(m_root + '/' + kFile);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

void TstRefactorFlow::expectUnchanged() const
{
    QCOMPARE(editor()->exactText(), source(kOld));
    QVERIFY(!editor()->document()->isModified());
    QVERIFY(!editor()->document()->isUndoAvailable());
    QCOMPARE(onDisk(), source(kOld).toUtf8());
}

void TstRefactorFlow::acceptApplies_data()
{
    QTest::addColumn<QString>("plugin");
    QTest::addColumn<QString>("way");
    QTest::newRow("plain transport, context menu") << kPlain << kMenu;
    QTest::newRow("codeclaude, command palette") << kClaude << kPalette;
}

void TstRefactorFlow::acceptApplies()
{
    QFETCH(QString, plugin);
    QFETCH(QString, way);
    if (needsMissingSocket(plugin))
        QSKIP(kNoSockets);
    startAssistant(plugin);
    select(kOld);
    QVERIFY(startAction(way));
    const QString task = input()->toPlainText();
    QVERIFY2(task.startsWith("Refactor the selected text (context ctx-2) from \"main.cpp\"."),
             qPrintable(task));

    send({{"calls", QJsonArray{kSuggestion}}});
    QTRY_VERIFY_WITH_TIMEOUT(input()->isEnabled() && !input()->toPlainText().contains("calls"),
                             20'000);

    // The model got the task and the selection in its surroundings, not all of
    // the file, which is larger than the budget of 4000 tokens.
    const QJsonObject model = seen();
    const QString message = model["message"].toString();
    QVERIFY2(message.contains(task), qPrintable(transcript()));
    QVERIFY(message.contains("kind=\"selection\" path=\"main.cpp\" lines=\"3001-3007\">\n" + kOld));
    QVERIFY(message.contains("kind=\"surroundings\" path=\"main.cpp\""));
    QVERIFY(message.contains("\n@@ -")); // the form of ContextBuilder
    QVERIFY(message.contains("int number599()"));
    QVERIFY(message.contains("int number600()"));
    QVERIFY(!message.contains("int number0()"));
    QVERIFY(!message.contains("int number1199()"));
    QVERIFY(model["tools"].toArray().contains("propose_edit"));
    QVERIFY(model["results"][0].toString().startsWith("Suggested."));

    // It is only a suggestion until the user accepts it.
    QTRY_VERIFY(preview()->isVisible());
    const QString diff = preview()->findChild<QPlainTextEdit *>("diffPreviewText")->toPlainText();
    QVERIFY(diff.contains("return (value > 0) - (value < 0);"));
    QVERIFY(diff.contains("return value > 0 ? 1 : 0;"));
    expectUnchanged();

    clickInPreview("accentButton");
    QTRY_VERIFY(preview()->isHidden());
    QCOMPARE(editor()->exactText(), source(kNew));
    QVERIFY(editor()->document()->isModified());
    QCOMPARE(onDisk(), source(kOld).toUtf8()); // saving is up to the user
    editor()->undo();
    expectUnchanged(); // it was one step
}

void TstRefactorFlow::rejectChangesNothing()
{
    startAssistant(kPlain);
    select(kOld);
    QVERIFY(startAction());
    send({{"calls", QJsonArray{kSuggestion}}});
    QTRY_VERIFY(preview()->isVisible());
    clickInPreview("diffPreviewReject");
    QTRY_VERIFY(preview()->isHidden());
    expectUnchanged();
    QCOMPARE(m_window->tabCount(), 1);
}

void TstRefactorFlow::stopTakesSuggestionsBack_data()
{
    QTest::addColumn<QString>("plugin");
    QTest::newRow("plain transport") << kPlain;
    QTest::newRow("codeclaude") << kClaude;
}

void TstRefactorFlow::stopTakesSuggestionsBack()
{
    QFETCH(QString, plugin);
    if (needsMissingSocket(plugin))
        QSKIP(kNoSockets);
    startAssistant(plugin);
    select(kOld);
    QVERIFY(startAction());
    send({{"calls", QJsonArray{kSuggestion}}, {"wait", true}});
    QTRY_VERIFY_WITH_TIMEOUT(m_streamed == "waiting" && preview()->isVisible(), 20'000);

    // Meanwhile the user can go on.
    editor()->moveCursor(QTextCursor::End);
    QTest::keyClicks(editor(), "// mine");
    const QString typed = source(kOld) + "// mine";
    QCOMPARE(editor()->exactText(), typed);

    QTest::mouseClick(stopButton(), Qt::LeftButton);
    QTRY_VERIFY(preview()->isHidden());
    QTRY_VERIFY_WITH_TIMEOUT(input()->isEnabled(), 20'000);
    QVERIFY(transcript().contains("Stopped."));
    QCOMPARE(editor()->exactText(), typed);

    // The next run works as usual.
    m_streamed.clear();
    select(kOld);
    QVERIFY(startAction());
    send({{"calls", QJsonArray{kSuggestion}}});
    QTRY_VERIFY_WITH_TIMEOUT(preview()->isVisible(), 20'000);
    clickInPreview("accentButton");
    QTRY_COMPARE(editor()->exactText(), source(kNew) + "// mine");
}

void TstRefactorFlow::stopBeforeSending()
{
    startAssistant(kPlain);
    select(kOld);
    QVERIFY(startAction());
    send({{"calls", QJsonArray{kSuggestion}}});
    const QString text = input()->toPlainText();
    QVERIFY(!input()->isEnabled()); // the context is being chosen
    QVERIFY(stopButton()->isEnabled());
    stopButton()->click();
    QVERIFY(input()->isEnabled());
    QCOMPARE(input()->toPlainText(), text);

    // Another run right after it is the only one that is sent.
    QTest::keyClick(input(), Qt::Key_Return);
    QTRY_VERIFY(input()->isEnabled() && input()->toPlainText().isEmpty());
    QVERIFY(!seen().isEmpty());
    QCOMPARE(m_window->findChildren<QLabel *>("assistantMessageRole").size(), 2);
}

void TstRefactorFlow::nextPromptIsKept()
{
    startAssistant(kPlain);
    select(kOld);
    QVERIFY(startAction());
    const QString next = input()->toPlainText();
    send({});
    QVERIFY(!input()->isEnabled()); // the context is being chosen
    QVERIFY(startAction());
    QTRY_VERIFY(input()->isEnabled());
    QVERIFY(!seen().isEmpty()); // the first one was sent
    QCOMPARE(input()->toPlainText(), next);
}

void TstRefactorFlow::failureIsShownInThePanel_data()
{
    QTest::addColumn<QString>("plugin");
    QTest::addColumn<QJsonObject>("end");
    QTest::addColumn<QString>("shown");
    const QJsonObject error{{"error", "no credit left"}};
    QTest::newRow("plain transport fails") << kPlain << error << "[error] no credit left";
    QTest::newRow("codeclaude fails") << kClaude << error << "[error] no credit left";
    QTest::newRow("plugin ends") << kPlain << QJsonObject{{"exit", true}}
                                 << "[error] plugin stopped";
}

void TstRefactorFlow::failureIsShownInThePanel()
{
    QFETCH(QString, plugin);
    QFETCH(QJsonObject, end);
    QFETCH(QString, shown);
    if (needsMissingSocket(plugin))
        QSKIP(kNoSockets);
    startAssistant(plugin);
    select(kOld);
    QVERIFY(startAction());
    // A dialog would keep the test from getting here until it is closed.
    bool dialog = false;
    QTimer timer;
    connect(&timer, &QTimer::timeout, this, [&dialog] {
        if (QWidget *modal = QApplication::activeModalWidget()) {
            dialog = true;
            modal->close();
        }
    });
    timer.start(5);
    QSignalSpy proposed(m_window->pluginHost(), &PluginHost::editProposed);

    end.insert("calls", QJsonArray{kSuggestion});
    send(end);
    QTRY_VERIFY2_WITH_TIMEOUT(transcript().contains(shown), qPrintable(transcript()), 20'000);
    QCOMPARE(proposed.size(), 1);
    QTRY_VERIFY(preview()->isHidden());
    QVERIFY(!dialog);
    expectUnchanged();
    editor()->moveCursor(QTextCursor::End);
    QTest::keyClicks(editor(), "// mine");
    QCOMPARE(editor()->exactText(), source(kOld) + "// mine");
}

void TstRefactorFlow::refusalIsShownInThePanel()
{
    startAssistant(kPlain);
    select("    "); // nothing to refactor
    QVERIFY(startAction());
    const QString text = input()->toPlainText();
    QVERIFY(notice()->isHidden());
    QTest::keyClick(input(), Qt::Key_Return);
    QTRY_VERIFY(notice()->isVisible());
    QCOMPARE(notice()->text(), "The selection contains no text.");
    QVERIFY(input()->isEnabled());
    QCOMPARE(input()->toPlainText(), text);
    QVERIFY(m_window->findChildren<QLabel *>("assistantMessageRole").isEmpty()); // nothing sent

    QTest::keyClicks(input(), "x");
    QVERIFY(notice()->isHidden());
}

void TstRefactorFlow::notesFollowTheMemoryMode_data()
{
    QTest::addColumn<MemoryMode>("mode");
    QTest::addColumn<bool>("sent");
    QTest::newRow("off") << MemoryMode::Off << false;
    QTest::newRow("ask") << MemoryMode::Ask << true;
    QTest::newRow("auto") << MemoryMode::Auto << true;
}

void TstRefactorFlow::notesFollowTheMemoryMode()
{
    QFETCH(MemoryMode, mode);
    QFETCH(bool, sent);
    startAssistant(kPlain);
    auto *memory = m_window->findChild<MemoryService *>();
    const QString note = QStringLiteral("Functions stay short.");
    bool added = false;
    memory->store().add(MemoryScope::Project, note, {}, false,
                        [&added](const MemoryResult &result) { added = result.ok; });
    QTRY_VERIFY(added);
    bool stored = false;
    memory->setMode(kPlain, MemoryScope::Project, mode, [&stored](bool ok) { stored = ok; });
    QTRY_VERIFY(stored);
    QCOMPARE(memory->mode(kPlain, MemoryScope::Project), mode);

    select(kOld);
    QVERIFY(startAction());
    send({});
    QTRY_VERIFY(!seen().isEmpty());
    QCOMPARE(seen()["message"].toString().contains(note), sent);
    // The action may read notes, but not change them.
    QVERIFY(!seen()["tools"].toArray().contains("memory_add"));
}

void TstRefactorFlow::problemsOfTheServerAreSent()
{
    m_window.reset();
    const QString problem = QStringLiteral("int error = number1(); // unused");
    writeFile(m_root + '/' + kFile, source(problem + '\n' + kOld).toUtf8());
    m_window = std::make_unique<MainWindow>();
    auto *features = m_window->findChild<LanguageFeatures *>();
    features->setServerConfig([this](const QString &, const QString &) {
        LspServerConfig config;
        config.command = {"python3", AIDITOR_FIXTURES "/fake_lsp_server.py"};
        config.projectRoot = m_root;
        config.sandboxed = false; // it needs no stand-in
        return std::optional(config);
    });
    m_window->showAllPanels(m_root);
    m_window->show();
    m_window->openFile(m_root + '/' + kFile);
    QTRY_VERIFY(features->isAvailable(editor()));
    startAssistant(kPlain);
    select(kOld);
    QVERIFY(startAction());
    send({});
    QTRY_VERIFY(!seen().isEmpty());
    const QString message = seen()["message"].toString();
    const qsizetype start = message.indexOf("kind=\"diagnostics\"");
    QVERIFY2(start >= 0, qPrintable(message.left(2000)));
    QVERIFY(message.indexOf(problem, start) > start);
}

void TstRefactorFlow::editorWorksWithoutAssistant()
{
    select(kOld);
    QVERIFY(!startAction(kMenu));
    QVERIFY(!startAction(kPalette));
    editor()->moveCursor(QTextCursor::End);
    QTest::keyClicks(editor(), "// mine");
    QAction *save = nullptr;
    for (QAction *action : m_window->findChildren<QAction *>()) {
        if (action->shortcut() == QKeySequence(QKeySequence::Save))
            save = action;
    }
    QVERIFY(save);
    save->trigger();
    QTRY_COMPARE(onDisk(), (source(kOld) + "// mine").toUtf8());
}

QTEST_MAIN(TstRefactorFlow)
#include "tst_refactorflow.moc"
