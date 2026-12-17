// Go back and Go forward in the real window: jumps across files through a
// search hit, a reference and a definition, a jump to the next problem and Go
// to line, the Edit menu entries and their state, closed, deleted and renamed
// files, and places that move with edits.
#include <QtTest>

#include <QFormLayout>
#include <QInputDialog>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QListWidget>
#include <QMenuBar>
#include <QSettings>
#include <QTabWidget>
#include <QTextBlock>

#include <memory>

#include "app/FileTreeDock.h"
#include "app/FindInFilesDock.h"
#include "app/MainWindow.h"
#include "app/SettingsDialog.h"
#include "editor/EditorWidget.h"
#include "editor/LanguageFeatures.h"
#include "lsp/LspClient.h"
#include "lsp/LspTypes.h"
#include "ui/LocationsPanel.h"

namespace {

// Lines "line 1" to "line n".
QByteArray numberedLines(int count)
{
    QByteArray text;
    for (int i = 1; i <= count; ++i)
        text += "line " + QByteArray::number(i) + '\n';
    return text;
}

void writeFile(const QString &path, const QByteArray &content)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(content), content.size());
}

// Zero-based line and column of the cursor.
QPair<int, int> cursorOf(const EditorWidget *editor)
{
    const QTextCursor cursor = editor->textCursor();
    return {cursor.blockNumber(), cursor.positionInBlock()};
}

void placeCursor(EditorWidget *editor, int line, int column)
{
    QTextCursor cursor(editor->document()->findBlockByNumber(line));
    cursor.movePosition(QTextCursor::Right, QTextCursor::MoveAnchor, column);
    editor->setTextCursor(cursor);
}

} // namespace

class TstGoBackForward : public QObject {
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
        QCoreApplication::setApplicationName(QStringLiteral("tst_gobackforward"));
    }

    void init()
    {
        QSettings().clear();
        m_files.reset(new QTemporaryDir);
        QVERIFY(m_files->isValid());
        m_a = m_files->filePath("a.txt");
        m_b = m_files->filePath("b.txt");
        m_c = m_files->filePath("c.txt");
        writeFile(m_a, numberedLines(40));
        writeFile(m_b, numberedLines(40));
        writeFile(m_c, numberedLines(40));
    }

    void cleanup()
    {
        m_window.reset();
    }

    // Edit menu entries with both keys, disabled until there is a place.
    void editMenuEntries()
    {
        startWindow();
        QAction *back = command("Go bac&k");
        QAction *forward = command("Go for&ward");
        QVERIFY(back);
        QVERIFY(forward);
        QCOMPARE(back->shortcuts(), QList<QKeySequence>({QKeySequence("Ctrl+Alt+Left"),
                                                         QKeySequence("Alt+Left")}));
        QCOMPARE(forward->shortcuts(), QList<QKeySequence>({QKeySequence("Ctrl+Alt+Right"),
                                                            QKeySequence("Alt+Right")}));
        QVERIFY(!back->isEnabled());
        QVERIFY(!forward->isEnabled());

        m_window->openFile(m_a);
        QVERIFY(!back->isEnabled()); // opening a file is no jump
        QVERIFY(!paletteCommands().contains("Go back"));
    }

    // One jump from a to b through a search hit, back and forward again.
    void searchHitAcrossFiles()
    {
        startWindow();
        m_window->openFile(m_a);
        placeCursor(currentEditor(), 9, 3);
        emit findInFiles()->openLocation(m_b, 20, 0); // line 20, one-based

        QCOMPARE(currentEditor()->filePath(), m_b);
        QCOMPARE(cursorOf(currentEditor()), qMakePair(19, 0));
        QAction *back = command("Go bac&k");
        QAction *forward = command("Go for&ward");
        QVERIFY(back->isEnabled());
        QVERIFY(!forward->isEnabled());
        QVERIFY(paletteCommands().contains("Go back"));
        QVERIFY(!paletteCommands().contains("Go forward"));

        back->trigger();
        QCOMPARE(currentEditor()->filePath(), m_a);
        QCOMPARE(cursorOf(currentEditor()), qMakePair(9, 3));
        QVERIFY(!back->isEnabled());
        QVERIFY(forward->isEnabled());
        QVERIFY(paletteCommands().contains("Go forward"));

        forward->trigger();
        QCOMPARE(currentEditor()->filePath(), m_b);
        QCOMPARE(cursorOf(currentEditor()), qMakePair(19, 0));
        QVERIFY(back->isEnabled());
        QVERIFY(!forward->isEnabled());
    }

    // The keys work in the editor; typing and cursor moves record nothing.
    void keysAndTyping()
    {
        startWindow();
        m_window->openFile(m_a);
        placeCursor(currentEditor(), 4, 0);
        emit findInFiles()->openLocation(m_b, 30, 0);
        EditorWidget *b = currentEditor();
        QCOMPARE(b->filePath(), m_b);

        m_window->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(m_window.get()));
        b->setFocus();
        QTest::keyClick(b, Qt::Key_Down);
        QTest::keyClicks(b, "x");
        QTest::keyClick(b, Qt::Key_Left, Qt::AltModifier);
        QCOMPARE(currentEditor()->filePath(), m_a);
        QCOMPARE(cursorOf(currentEditor()), qMakePair(4, 0));
        QVERIFY(!command("Go bac&k")->isEnabled()); // the typing left no place

        QTest::keyClick(currentEditor(), Qt::Key_Right, Qt::ControlModifier | Qt::AltModifier);
        QCOMPARE(currentEditor()->filePath(), m_b);
        QCOMPARE(cursorOf(currentEditor()), qMakePair(30, 1)); // where the user left b
    }

    // A reference opens like a definition with one place: through openLocation.
    void referenceAcrossFiles()
    {
        startWindow();
        m_window->openFile(m_a);
        placeCursor(currentEditor(), 2, 1);
        auto *locations = m_window->findChild<LocationsPanel *>();
        QVERIFY(locations);
        emit locations->activated(LspLocation{m_b, {{11, 4}, {11, 8}}});
        QCOMPARE(currentEditor()->filePath(), m_b);
        QCOMPARE(cursorOf(currentEditor()), qMakePair(11, 4));

        command("Go bac&k")->trigger();
        QCOMPARE(currentEditor()->filePath(), m_a);
        QCOMPARE(cursorOf(currentEditor()), qMakePair(2, 1));
    }

    // Go to definition with a language server, from main.py to lib.py.
    void definitionAcrossFiles()
    {
        startWindowWithServer();
        if (QTest::currentTestFailed() || QTest::currentTestResolved())
            return;
        const QString lib = m_files->filePath("lib.py");
        const QString main = m_files->filePath("main.py");
        writeFile(lib, "\n\ndef target():\n    pass\n");
        writeFile(main, "import lib\n" + numberedLines(9) + "lib.target()\n");
        QVERIFY(openWithServer(lib)); // the server finds the first occurrence in lib.py
        EditorWidget *mainEditor = openWithServer(main);
        QVERIFY(mainEditor);
        placeCursor(mainEditor, 10, 6); // in "target"

        QAction *definition = command("Go to &definition");
        QVERIFY(definition);
        QVERIFY(definition->isEnabled());
        definition->trigger();
        QTRY_COMPARE(currentEditor()->filePath(), lib);
        QCOMPARE(cursorOf(currentEditor()), qMakePair(2, 4));

        command("Go bac&k")->trigger();
        QCOMPARE(currentEditor(), mainEditor);
        QCOMPARE(cursorOf(mainEditor), qMakePair(10, 6));
        command("Go for&ward")->trigger();
        QCOMPARE(currentEditor()->filePath(), lib);
        QCOMPARE(cursorOf(currentEditor()), qMakePair(2, 4));
    }

    // Go to next problem far down the same file, with a language server.
    void nextProblemAndBack()
    {
        startWindowWithServer();
        if (QTest::currentTestFailed() || QTest::currentTestResolved())
            return;
        const QString main = m_files->filePath("main.py");
        // The server sends both problems at once; only the visible one is underlined.
        writeFile(main, "error at top\n" + numberedLines(29) + "an error here\n");
        EditorWidget *editor = openWithServer(main);
        QVERIFY(editor);
        QTRY_VERIFY(hasUnderline(editor)); // the problems have arrived
        placeCursor(editor, 1, 2);

        QAction *problem = command("Go to next pro&blem");
        QVERIFY(problem);
        problem->trigger();
        QCOMPARE(cursorOf(editor), qMakePair(30, 3));
        QVERIFY(command("Go bac&k")->isEnabled());

        command("Go bac&k")->trigger();
        QCOMPARE(cursorOf(editor), qMakePair(1, 2));
        command("Go for&ward")->trigger();
        QCOMPARE(cursorOf(editor), qMakePair(30, 3));
    }

    // Go to line through its dialog.
    void gotoLineAndBack()
    {
        startWindow();
        m_window->openFile(m_a);
        EditorWidget *editor = currentEditor();
        placeCursor(editor, 3, 1);

        bool asked = false;
        auto *poll = new QTimer(m_window.get());
        connect(poll, &QTimer::timeout, m_window.get(), [&asked, poll] {
            auto *dialog = qobject_cast<QInputDialog *>(QApplication::activeModalWidget());
            if (!dialog)
                return;
            poll->stop();
            asked = true;
            dialog->setIntValue(25);
            dialog->accept();
        });
        poll->start(5);
        QAction *gotoLine = command("&Go to line…");
        QVERIFY(gotoLine);
        gotoLine->trigger(); // returns when the dialog is closed
        QVERIFY(asked);
        QCOMPARE(cursorOf(editor), qMakePair(24, 0));

        command("Go bac&k")->trigger();
        QCOMPARE(cursorOf(editor), qMakePair(3, 1));
        command("Go for&ward")->trigger();
        QCOMPARE(cursorOf(editor), qMakePair(24, 0));
    }

    void closedFileIsOpenedAgain()
    {
        startWindow();
        m_window->openFile(m_a);
        placeCursor(currentEditor(), 9, 0);
        emit findInFiles()->openLocation(m_b, 20, 0);
        closeTabOf(m_a);
        QCOMPARE(m_window->tabCount(), 1);

        command("Go bac&k")->trigger();
        QCOMPARE(m_window->tabCount(), 2);
        QCOMPARE(currentEditor()->filePath(), m_a);
        QCOMPARE(cursorOf(currentEditor()), qMakePair(9, 0));
    }

    void deletedFileIsSkipped()
    {
        startWindow();
        m_window->openFile(m_a);
        placeCursor(currentEditor(), 5, 0);
        emit findInFiles()->openLocation(m_b, 10, 0);
        emit findInFiles()->openLocation(m_c, 15, 0);
        closeTabOf(m_b);
        QVERIFY(QFile::remove(m_b));
        m_window->openFile(m_c); // the tab of c, cursor where the jump left it

        command("Go bac&k")->trigger();
        QCOMPARE(currentEditor()->filePath(), m_a);
        QCOMPARE(cursorOf(currentEditor()), qMakePair(5, 0));
        QVERIFY(!command("Go bac&k")->isEnabled());

        command("Go for&ward")->trigger();
        QCOMPARE(currentEditor()->filePath(), m_c);
        QCOMPARE(cursorOf(currentEditor()), qMakePair(14, 0));
    }

    void renamedFileIsFollowed()
    {
        startWindow();
        m_window->openFile(m_a);
        placeCursor(currentEditor(), 7, 2);
        emit findInFiles()->openLocation(m_b, 20, 0);
        closeTabOf(m_a);

        const QString renamed = m_files->filePath("renamed.txt");
        QVERIFY(QFile::rename(m_a, renamed));
        auto *explorer = m_window->findChild<FileTreeDock *>();
        QVERIFY(explorer);
        emit explorer->renamed(m_a, renamed);

        command("Go bac&k")->trigger();
        QCOMPARE(currentEditor()->filePath(), renamed);
        QCOMPARE(cursorOf(currentEditor()), qMakePair(7, 2));
    }

    // Lines inserted above a place in an open tab move it down.
    void placeMovesWithEdits()
    {
        startWindow();
        m_window->openFile(m_a);
        EditorWidget *a = currentEditor();
        placeCursor(a, 20, 2);
        emit findInFiles()->openLocation(m_b, 5, 0);

        QTextCursor top(a->document());
        top.insertText("new 1\nnew 2\nnew 3\n");
        QTextCursor below(a->document()->findBlockByNumber(35));
        below.insertText("after\n"); // below the place: no effect

        command("Go bac&k")->trigger();
        QCOMPARE(currentEditor(), a);
        QCOMPARE(cursorOf(a), qMakePair(23, 2));
        QCOMPARE(a->textCursor().block().text(), QString("line 21"));
    }

    // A reload from disk with lines added above a place moves it down too.
    void placeMovesWithReload()
    {
        startWindow();
        m_window->openFile(m_a);
        EditorWidget *a = currentEditor();
        placeCursor(a, 20, 2);
        emit findInFiles()->openLocation(m_b, 5, 0);

        writeFile(m_a, "new 1\nnew 2\nnew 3\n" + numberedLines(40));
        QTRY_VERIFY(a->exactText().startsWith("new 1\n"));

        command("Go bac&k")->trigger();
        QCOMPARE(currentEditor(), a);
        QCOMPARE(cursorOf(a), qMakePair(23, 2));
        QCOMPARE(a->textCursor().block().text(), QString("line 21"));
    }

    void keyboardPageListsThem()
    {
        startWindow();
        SettingsDialog dialog;
        dialog.setCommands(m_window->menuCommands());
        auto *rows = dialog.findChild<QWidget *>(QStringLiteral("keyboardRows"));
        QVERIFY(rows);
        auto *form = qobject_cast<QFormLayout *>(rows->layout());
        QVERIFY(form);
        QHash<QString, QKeySequence> keys;
        for (int row = 0; row < form->rowCount(); ++row) {
            auto *label =
                qobject_cast<QLabel *>(form->itemAt(row, QFormLayout::LabelRole)->widget());
            // The field column holds the key field and its Reset button.
            QWidget *column = form->itemAt(row, QFormLayout::FieldRole)->widget();
            auto *field = column ? column->findChild<QKeySequenceEdit *>() : nullptr;
            if (label && field)
                keys.insert(label->text(), field->keySequence());
        }
        QCOMPARE(keys.value("Go back"), QKeySequence("Ctrl+Alt+Left"));
        QCOMPARE(keys.value("Go forward"), QKeySequence("Ctrl+Alt+Right"));
    }

private:
    void startWindow()
    {
        QSettings settings;
        for (const char *language : {"c", "cpp", "python"}) // start no installed server
            settings.setValue(QStringLiteral("lsp/%1/enabled").arg(language), false);
        m_window = std::make_unique<MainWindow>();
        m_window->resize(1000, 700);
        m_window->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_window.get()));
    }

    // The window with tests/fixtures/fake_lsp_server.py for Python files.
    void startWindowWithServer()
    {
#ifdef PYTHON3_EXECUTABLE
        m_window = std::make_unique<MainWindow>();
        auto *features = m_window->findChild<LanguageFeatures *>();
        QVERIFY(features);
        const QString root = m_files->path();
        features->setServerConfig(
            [root](const QString &languageId, const QString &) -> std::optional<LspServerConfig> {
                if (languageId != QLatin1String("python"))
                    return std::nullopt;
                LspServerConfig config;
                config.command = {QStringLiteral(PYTHON3_EXECUTABLE),
                                  QStringLiteral(FIXTURES_DIR "/fake_lsp_server.py")};
                config.projectRoot = root;
                config.sandboxed = false; // it cannot start where user namespaces are off
                return config;
            });
        m_window->resize(1000, 700);
        m_window->showAllPanels(root);
        m_window->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_window.get()));
#else
        QSKIP("Python 3 was not found at configure time: no fake language server");
#endif
    }

    // Opens the file and waits until its language server is ready.
    EditorWidget *openWithServer(const QString &path)
    {
        m_window->openFile(path);
        EditorWidget *editor = currentEditor();
        if (!editor || editor->filePath() != path)
            return nullptr;
        auto *features = m_window->findChild<LanguageFeatures *>();
        return QTest::qWaitFor([&] { return features->isAvailable(editor); }) ? editor : nullptr;
    }

    static bool hasUnderline(const EditorWidget *editor)
    {
        for (const QTextEdit::ExtraSelection &selection : editor->extraSelections()) {
            if (selection.format.underlineStyle() == QTextCharFormat::WaveUnderline)
                return true;
        }
        return false;
    }

    FindInFilesDock *findInFiles() const
    {
        return m_window->findChild<FindInFilesDock *>();
    }

    EditorWidget *currentEditor() const
    {
        auto *tabs = m_window->findChild<QTabWidget *>();
        return tabs ? qobject_cast<EditorWidget *>(tabs->currentWidget()) : nullptr;
    }

    QAction *command(const QString &text) const
    {
        for (QAction *action : m_window->menuCommands()) {
            if (action->text() == text)
                return action;
        }
        return nullptr;
    }

    void closeTabOf(const QString &path)
    {
        m_window->openFile(path); // selects its tab
        QCOMPARE(currentEditor()->filePath(), path);
        QAction *close = command("&Close tab");
        QVERIFY(close);
        close->trigger();
    }

    // The entries the command palette offers now.
    QStringList paletteCommands() const
    {
        QAction *palette = nullptr;
        for (QAction *action : m_window->actions()) {
            if (action->text() == "Command &palette…")
                palette = action;
        }
        if (!palette)
            return {};
        palette->trigger();
        auto *list = m_window->findChild<QListWidget *>(QStringLiteral("commandPaletteList"));
        if (!list)
            return {};
        QStringList entries;
        for (int i = 0; i < list->count(); ++i)
            entries << list->item(i)->text();
        list->window()->hide();
        return entries;
    }

    QTemporaryDir m_environment;
    std::unique_ptr<QTemporaryDir> m_files;
    QString m_a;
    QString m_b;
    QString m_c;
    std::unique_ptr<MainWindow> m_window;
};

QTEST_MAIN(TstGoBackForward)
#include "tst_gobackforward.moc"
