// The palette's two modes: files (Ctrl+P, the toolbar box) lists the project's
// files, recent ones first, with the folder beside the name, and "name:42"
// opens a file at a line; commands (Ctrl+Shift+P, or '>' typed first) lists
// the commands. In the window: the menu entries and their keys, the Keyboard
// page, the toolbar box, and no recent paths among the commands.
#include <QtTest>

#include <QFormLayout>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QPushButton>
#include <QSettings>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTextBlock>

#include <memory>

#include "app/CommandPalette.h"
#include "app/MainWindow.h"
#include "app/ProjectFileIndex.h"
#include "app/SettingsDialog.h"
#include "editor/EditorWidget.h"

namespace {

void put(const QString &path, const QByteArray &content = "x\n")
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(content), content.size());
}

// Lines "line 1" to "line n".
QByteArray numberedLines(int count)
{
    QByteArray text;
    for (int i = 1; i <= count; ++i)
        text += "line " + QByteArray::number(i) + '\n';
    return text;
}

QStringList column(const QListWidget *list, int role)
{
    QStringList values;
    for (int i = 0; i < list->count(); ++i)
        values << list->item(i)->data(role).toString();
    return values;
}

QStringList names(const QListWidget *list)
{
    return column(list, Qt::DisplayRole);
}

// The folder shown beside a file's name.
QStringList folders(const QListWidget *list)
{
    return column(list, Qt::UserRole + 2);
}

} // namespace

class TstCommandPalette : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        // Neither read nor change the settings and plugins of the user.
        QVERIFY(m_environment.isValid());
        qputenv("XDG_CONFIG_HOME", QFile::encodeName(m_environment.path()));
        qputenv("XDG_DATA_HOME", QFile::encodeName(m_environment.path()));
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_environment.path());
        QCoreApplication::setOrganizationName(QStringLiteral("AIditorTest"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_commandpalette"));
    }

    void init()
    {
        QSettings().clear(); // the default excluded folders, no recent files
        m_project.reset(new QTemporaryDir);
        m_outside.reset(new QTemporaryDir);
        QVERIFY(m_project->isValid());
        QVERIFY(m_outside->isValid());
        put(m_project->filePath("README.md"));
        put(m_project->filePath("src/main.txt"), numberedLines(60));
        put(m_project->filePath("src/util.txt"));
        put(m_project->filePath("build/out.txt"));
        put(m_project->filePath(".git/config"));
        put(m_outside->filePath("notes.txt"));
    }

    void cleanup()
    {
        m_window.reset();
        m_palette.reset();
        m_host.reset();
    }

    // Recent files come at once, the listing fills in the rest when it ends.
    void filesModeListsRecentFirst()
    {
        makePalette();
        const QStringList recent{m_project->filePath("src/util.txt"),
                                 m_outside->filePath("notes.txt"),
                                 m_outside->filePath("gone.txt")};
        QSignalSpy listed(m_palette->fileIndex(), &ProjectFileIndex::finished);
        m_palette->showPalette(CommandPalette::Mode::Files, m_commands, m_project->path(), recent);
        QVERIFY(m_palette->isVisible());
        QCOMPARE(m_palette->mode(), CommandPalette::Mode::Files);
        QCOMPARE(input()->text(), QString());
        // Before the listing ends (it reports in the event loop): the recent
        // files that exist.
        QCOMPARE(names(list()), QStringList({"util.txt", "notes.txt"}));
        QVERIFY(listed.wait(10000));
        // Recent first, then the shorter paths; build/ and .git are left out.
        QCOMPARE(names(list()), QStringList({"util.txt", "notes.txt", "README.md", "main.txt"}));
        QCOMPARE(folders(list()),
                 QStringList({"src", QDir::cleanPath(m_outside->path()), "", "src"}));
        QCOMPARE(column(list(), Qt::UserRole).at(3), m_project->filePath("src/main.txt"));

        // notes.txt may still match the letters scattered over its absolute
        // folder, but only after the name match.
        QTest::keyClicks(input(), "main");
        QCOMPARE(names(list()).first(), QString("main.txt"));
        QVERIFY(!names(list()).contains("util.txt"));
        QVERIFY(!names(list()).contains("README.md"));
    }

    // The folder is painted in the hint color of the theme, like hint labels.
    void folderColorComesFromTheTheme()
    {
        QFile theme(AIDITOR_THEME);
        QVERIFY(theme.open(QIODevice::ReadOnly));
        qApp->setStyleSheet(QString::fromUtf8(theme.readAll()));
        makePalette();
        showFilesAndWait();
        list()->ensurePolished();
        const QColor color = list()->property("hintColor").value<QColor>();
        qApp->setStyleSheet(QString());
        QCOMPARE(color.name(), QString("#b4b4b4"));
    }

    // A file listed while the palette is closed is there when it opens again.
    void filesAreListedAgainOnOpening()
    {
        makePalette();
        showFilesAndWait();
        QVERIFY(!names(list()).contains("added.txt"));
        m_palette->hide();
        put(m_project->filePath("added.txt"));
        showFilesAndWait();
        QVERIFY(names(list()).contains("added.txt"));
    }

    void typingGreaterThanSwitchesToCommands()
    {
        makePalette();
        showFilesAndWait();
        QTest::keyClicks(input(), ">");
        QCOMPARE(m_palette->mode(), CommandPalette::Mode::Commands);
        // The disabled command and the separator are left out.
        QCOMPARE(names(list()), QStringList({"Save all", "Word wrap", "Go to file…",
                                             "Command palette…"}));
        QCOMPARE(list()->item(0)->data(Qt::UserRole + 1).toString(),
                 QKeySequence("Ctrl+Alt+S").toString(QKeySequence::NativeText));
        QTest::keyClicks(input(), "wrap");
        QCOMPARE(names(list()), QStringList({"Word wrap"}));

        // Removing the '>' goes back to the files.
        input()->setText(QString());
        QCOMPARE(m_palette->mode(), CommandPalette::Mode::Files);
        QCOMPARE(names(list()), QStringList({"README.md", "main.txt", "util.txt"}));
    }

    void commandsModeStartsWithGreaterThan()
    {
        makePalette();
        QSignalSpy triggered(m_wordWrap, &QAction::triggered);
        m_palette->showPalette(CommandPalette::Mode::Commands, m_commands, m_project->path(), {});
        QCOMPARE(input()->text(), QString(">"));
        QCOMPARE(m_palette->mode(), CommandPalette::Mode::Commands);
        QCOMPARE(names(list()).first(), QString("Save all"));
        QTest::keyClicks(input(), "word"); // typed after the '>'
        QCOMPARE(input()->text(), QString(">word"));
        QCOMPARE(names(list()), QStringList({"Word wrap"}));
        QTest::keyClick(input(), Qt::Key_Return);
        QCOMPARE(triggered.count(), 1);
        QVERIFY(!m_palette->isVisible());
    }

    // The keys of both modes switch the open palette, which the window's
    // shortcuts do not reach.
    void modeKeysSwitchTheOpenPalette()
    {
        makePalette();
        showFilesAndWait();
        QTest::keyClicks(input(), "util");
        QTest::keyClick(input(), Qt::Key_P, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(m_palette->mode(), CommandPalette::Mode::Commands);
        QCOMPARE(input()->text(), QString(">"));
        QTest::keyClick(input(), Qt::Key_P, Qt::ControlModifier);
        QCOMPARE(m_palette->mode(), CommandPalette::Mode::Files);
        QCOMPARE(input()->text(), QString());
    }

    void nameWithLineChoosesFileAndLine()
    {
        makePalette();
        showFilesAndWait();
        QSignalSpy chosen(m_palette.get(), &CommandPalette::fileChosen);
        QTest::keyClicks(input(), "main.txt:42");
        QCOMPARE(names(list()), QStringList({"main.txt"}));
        QTest::keyClick(input(), Qt::Key_Return);
        QCOMPARE(chosen.count(), 1);
        QCOMPARE(chosen.at(0).at(0).toString(), m_project->filePath("src/main.txt"));
        QCOMPARE(chosen.at(0).at(1).toInt(), 42);
        QVERIFY(!m_palette->isVisible());

        showFilesAndWait();
        QTest::keyClicks(input(), "readme");
        QTest::keyClick(input(), Qt::Key_Return);
        QCOMPARE(chosen.count(), 2);
        QCOMPARE(chosen.at(1).at(0).toString(), m_project->filePath("README.md"));
        QCOMPARE(chosen.at(1).at(1).toInt(), 0);
    }

    void otherProjectDropsTheOldFiles()
    {
        makePalette();
        showFilesAndWait();
        QSignalSpy listed(m_palette->fileIndex(), &ProjectFileIndex::finished);
        m_palette->showPalette(CommandPalette::Mode::Files, m_commands, m_outside->path(), {});
        QCOMPARE(names(list()), QStringList()); // not the first project's files
        QVERIFY(listed.wait(10000));
        QCOMPARE(names(list()), QStringList({"notes.txt"}));
    }

    // Ctrl+P in the File menu, Ctrl+Shift+P in the View menu, both on the
    // Keyboard page; the toolbar box opens the files.
    void windowEntriesAndKeys()
    {
        startWindow();
        QAction *goToFile = command("&Go to file…");
        QAction *palette = command("Command &palette…");
        QVERIFY(goToFile);
        QVERIFY(palette);
        QCOMPARE(goToFile->shortcut(), QKeySequence("Ctrl+P"));
        QCOMPARE(palette->shortcut(), QKeySequence("Ctrl+Shift+P"));
        QCOMPARE(menuOf(goToFile), QString("&File"));
        QCOMPARE(menuOf(palette), QString("&View"));

        SettingsDialog dialog;
        dialog.setCommands(m_window->menuCommands());
        const QHash<QString, QKeySequence> keys = keyboardPage(dialog);
        QCOMPARE(keys.value("Go to file"), QKeySequence("Ctrl+P")); // labels drop '…'
        QCOMPARE(keys.value("Command palette"), QKeySequence("Ctrl+Shift+P"));

        auto *box = m_window->findChild<QPushButton *>("toolbarSearchButton");
        QVERIFY(box);
        QCOMPARE(box->toolTip(), QString("Go to file (Ctrl+P); type > for commands (Ctrl+Shift+P)"));
        auto *hint = box->findChild<QLabel *>("toolbarSearchHint");
        QVERIFY(hint);
        QCOMPARE(hint->text(), QString("Ctrl+P"));

        auto *shown = m_window->findChild<CommandPalette *>();
        QSignalSpy listed(shown->fileIndex(), &ProjectFileIndex::finished);
        box->click();
        QVERIFY(shown->isVisible());
        QCOMPARE(shown->mode(), CommandPalette::Mode::Files);
        QVERIFY(listed.wait(10000));
        QCOMPARE(names(shown->findChild<QListWidget *>()),
                 QStringList({"README.md", "main.txt", "util.txt"}));
        shown->hide();

        palette->trigger();
        QCOMPARE(shown->mode(), CommandPalette::Mode::Commands);
        QVERIFY(names(shown->findChild<QListWidget *>()).contains("Go to file…"));
        shown->hide();
    }

    // Reopen closed tab is in the File menu, on the Keyboard page and in the
    // palette, and Ctrl+Shift+T still reopens the last closed file.
    void reopenClosedTabIsACommand()
    {
        startWindow();
        QAction *reopen = command("Reopen closed tab");
        QVERIFY(reopen);
        QCOMPARE(reopen->shortcut(), QKeySequence("Ctrl+Shift+T"));
        QCOMPARE(menuOf(reopen), QString("&File"));

        SettingsDialog dialog;
        dialog.setCommands(m_window->menuCommands());
        QCOMPARE(keyboardPage(dialog).value("Reopen closed tab"), QKeySequence("Ctrl+Shift+T"));

        auto *shown = m_window->findChild<CommandPalette *>();
        command("Command &palette…")->trigger();
        QVERIFY(names(shown->findChild<QListWidget *>()).contains("Reopen closed tab"));
        shown->hide();

        const QString path = m_project->filePath("src/main.txt");
        m_window->openFile(path);
        QCOMPARE(currentEditor()->filePath(), path);
        command("&Close tab")->trigger();
        QVERIFY(!currentEditor());
        m_window->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(m_window.get()));
        QTest::keyClick(m_window.get(), Qt::Key_T, Qt::ControlModifier | Qt::ShiftModifier);
        QVERIFY(currentEditor());
        QCOMPARE(currentEditor()->filePath(), path);
    }

    // name:42 in the window opens the file with the cursor on line 42.
    void windowOpensFileAtLine()
    {
        startWindow();
        auto *shown = m_window->findChild<CommandPalette *>();
        QSignalSpy listed(shown->fileIndex(), &ProjectFileIndex::finished);
        command("&Go to file…")->trigger();
        QVERIFY(listed.wait(10000));
        auto *filter = shown->findChild<QLineEdit *>();
        QTest::keyClicks(filter, "main:42");
        QTest::keyClick(filter, Qt::Key_Return);
        EditorWidget *editor = currentEditor();
        QVERIFY(editor);
        QCOMPARE(editor->filePath(), m_project->filePath("src/main.txt"));
        QCOMPARE(editor->textCursor().block().text(), QString("line 42"));
    }

    // Recent paths and "Clear list" stay in their menus, not among the commands.
    void recentEntriesAreNoCommands()
    {
        const QString recentFile = m_outside->filePath("notes.txt");
        QSettings().setValue("recent/files", QStringList{recentFile});
        startWindow();
        QStringList inMenu;
        for (QAction *top : m_window->menuBar()->actions()) {
            for (QAction *entry : top->menu() ? top->menu()->actions() : QList<QAction *>()) {
                if (entry->menu() && entry->text() == "Recent f&iles") {
                    for (QAction *recent : entry->menu()->actions())
                        inMenu << recent->text();
                }
            }
        }
        QVERIFY(inMenu.contains(recentFile)); // the entries exist ...
        QVERIFY(inMenu.contains("Clear list"));
        QStringList commands;
        for (QAction *action : m_window->menuCommands())
            commands << action->text();
        QVERIFY(!commands.isEmpty());
        QVERIFY(!commands.contains(recentFile)); // ... but are no commands
        QVERIFY(!commands.contains("Clear list"));
        QVERIFY(!commands.contains("None yet"));

        auto *shown = m_window->findChild<CommandPalette *>();
        command("Command &palette…")->trigger();
        const QStringList offered = names(shown->findChild<QListWidget *>());
        QVERIFY(offered.contains("Go to file…"));
        QVERIFY(!offered.contains(recentFile));
        QVERIFY(!offered.contains("Clear list"));
        shown->hide();

        // In file mode the recent file is listed, outside the project too.
        QSignalSpy listed(shown->fileIndex(), &ProjectFileIndex::finished);
        command("&Go to file…")->trigger();
        QVERIFY(listed.wait(10000));
        QCOMPARE(names(shown->findChild<QListWidget *>()).first(), QString("notes.txt"));
        shown->hide();
    }

private:
    void makePalette()
    {
        m_host = std::make_unique<QWidget>();
        m_host->resize(800, 600);
        m_host->show();
        m_palette = std::make_unique<CommandPalette>(m_host.get());
        m_commands.clear();
        auto *saveAll = new QAction("Save a&ll", m_palette.get());
        saveAll->setShortcut(QKeySequence("Ctrl+Alt+S"));
        m_wordWrap = new QAction("&Word wrap", m_palette.get());
        auto *disabled = new QAction("Disabled", m_palette.get());
        disabled->setEnabled(false);
        auto *separator = new QAction(m_palette.get());
        separator->setSeparator(true);
        auto *files = new QAction("&Go to file…", m_palette.get());
        files->setShortcut(QKeySequence("Ctrl+P"));
        auto *commands = new QAction("Command &palette…", m_palette.get());
        commands->setShortcut(QKeySequence("Ctrl+Shift+P"));
        m_commands = {saveAll, separator, m_wordWrap, disabled, files, commands};
        m_palette->setModeActions(files, commands);
    }

    void showFilesAndWait()
    {
        QSignalSpy listed(m_palette->fileIndex(), &ProjectFileIndex::finished);
        m_palette->showPalette(CommandPalette::Mode::Files, m_commands, m_project->path(), {});
        QVERIFY(listed.wait(10000));
    }

    void startWindow()
    {
        m_window = std::make_unique<MainWindow>();
        m_window->resize(1000, 700);
        m_window->showAllPanels(m_project->path());
        m_window->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_window.get()));
    }

    QAction *command(const QString &text) const
    {
        for (QAction *action : m_window->menuCommands()) {
            if (action->text() == text)
                return action;
        }
        return nullptr;
    }

    QString menuOf(const QAction *action) const
    {
        for (QAction *top : m_window->menuBar()->actions()) {
            if (top->menu() && top->menu()->actions().contains(action))
                return top->text();
        }
        return {};
    }

    static QHash<QString, QKeySequence> keyboardPage(const SettingsDialog &dialog)
    {
        QHash<QString, QKeySequence> keys;
        auto *rows = dialog.findChild<QWidget *>(QStringLiteral("keyboardRows"));
        auto *form = rows ? qobject_cast<QFormLayout *>(rows->layout()) : nullptr;
        for (int row = 0; form && row < form->rowCount(); ++row) {
            auto *label =
                qobject_cast<QLabel *>(form->itemAt(row, QFormLayout::LabelRole)->widget());
            // The field column holds the key field and its Reset button.
            QWidget *column = form->itemAt(row, QFormLayout::FieldRole)->widget();
            auto *field = column ? column->findChild<QKeySequenceEdit *>() : nullptr;
            if (label && field)
                keys.insert(label->text(), field->keySequence());
        }
        return keys;
    }

    EditorWidget *currentEditor() const
    {
        auto *tabs = m_window->findChild<QTabWidget *>();
        return tabs ? qobject_cast<EditorWidget *>(tabs->currentWidget()) : nullptr;
    }

    QLineEdit *input() const { return m_palette->findChild<QLineEdit *>(); }
    QListWidget *list() const { return m_palette->findChild<QListWidget *>(); }

    QTemporaryDir m_environment;
    std::unique_ptr<QTemporaryDir> m_project;
    std::unique_ptr<QTemporaryDir> m_outside;
    std::unique_ptr<QWidget> m_host;
    std::unique_ptr<CommandPalette> m_palette;
    std::unique_ptr<MainWindow> m_window;
    QList<QAction *> m_commands;
    QAction *m_wordWrap = nullptr;
};

QTEST_MAIN(TstCommandPalette)
#include "tst_commandpalette.moc"
