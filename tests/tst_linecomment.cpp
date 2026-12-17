// Toggle line comment: the editor command on the cursor line or the selected
// lines, and its Edit menu entry (Ctrl+/) in the real window, the command
// palette and the Keyboard page.
#include <QtTest>

#include <QComboBox>
#include <QFormLayout>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QListWidget>
#include <QMenuBar>
#include <QSettings>
#include <QTabWidget>

#include <memory>

#include "app/MainWindow.h"
#include "app/SettingsDialog.h"
#include "editor/EditorWidget.h"
#include "editor/Language.h"

namespace {

const QString kCommand = QStringLiteral("Toggle line co&mment");

void writeFile(const QString &path, const QByteArray &content)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(content), content.size());
}

void select(EditorWidget &editor, int anchor, int position)
{
    QTextCursor cursor(editor.document());
    cursor.setPosition(anchor);
    cursor.setPosition(position, QTextCursor::KeepAnchor);
    editor.setTextCursor(cursor);
}

} // namespace

class TstLineComment : public QObject {
    Q_OBJECT

    std::unique_ptr<EditorWidget> open(const QString &name, const QByteArray &content)
    {
        auto editor = std::make_unique<EditorWidget>();
        editor->loadContent(m_environment.filePath(name), content);
        return editor;
    }

private slots:
    void initTestCase()
    {
        // Neither read nor change the settings and plugins of the user.
        QVERIFY(m_environment.isValid());
        qputenv("XDG_CONFIG_HOME", QFile::encodeName(m_environment.path()));
        qputenv("XDG_DATA_HOME", QFile::encodeName(m_environment.path()));
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_environment.path());
        QCoreApplication::setOrganizationName(QStringLiteral("AIditorTest"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_linecomment"));
    }

    void init()
    {
        QSettings().clear(); // tab width 4
    }

    void cleanup()
    {
        m_window.reset();
    }

    // Comments out, then the same command takes the comments away again.
    void commentsAndUncomments_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QString>("text");
        QTest::addColumn<int>("anchor");
        QTest::addColumn<int>("position");
        QTest::addColumn<QString>("commented");

        QTest::newRow("C, cursor line") << "main.c" << "int a;\nint b;\n"
                                        << 2 << 2 << "// int a;\nint b;\n";
        QTest::newRow("C++, selected lines") << "main.cpp" << "int a;\nint b;\nint c;\n"
                                             << 0 << 10 << "// int a;\n// int b;\nint c;\n";
        QTest::newRow("JavaScript") << "app.js" << "let a = 1;\n" << 0 << 0 << "// let a = 1;\n";
        QTest::newRow("TypeScript") << "app.ts" << "let a = 1;\n" << 0 << 0 << "// let a = 1;\n";
        QTest::newRow("Python, selected lines") << "app.py" << "a = 1\nb = 2\n"
                                                << 0 << 11 << "# a = 1\n# b = 2\n";
        QTest::newRow("CMake") << "CMakeLists.txt" << "project(x)\n" << 0 << 0 << "# project(x)\n";
        QTest::newRow("at the smallest indent") << "app.py" << "    if x:\n        y()\n"
                                                << 0 << 20 << "    # if x:\n    #     y()\n";
        QTest::newRow("empty lines stay empty") << "main.c" << "a();\n\n   \nb();\n"
                                                << 0 << 14 << "// a();\n\n   \n// b();\n";
        QTest::newRow("line under a selection end at its start is left")
            << "main.c" << "a();\nb();\nc();\n"
            << 0 << 10 << "// a();\n// b();\nc();\n";
        QTest::newRow("backward selection") << "main.c" << "a();\nb();\n"
                                            << 7 << 1 << "// a();\n// b();\n";
    }

    void commentsAndUncomments()
    {
        QFETCH(const QString, name);
        QFETCH(const QString, text);
        QFETCH(const int, anchor);
        QFETCH(const int, position);
        QFETCH(const QString, commented);

        auto editor = open(name, text.toUtf8());
        select(*editor, anchor, position);
        editor->toggleLineComment();
        QCOMPARE(editor->exactText(), commented);
        editor->toggleLineComment();
        QCOMPARE(editor->exactText(), text);
    }

    void uncommentRemovesTheMarkerAndOneSpace()
    {
        auto editor = open("main.c", "//  a();\n//b();\n    // c();\n");
        select(*editor, 0, 25);
        editor->toggleLineComment();
        QCOMPARE(editor->exactText(), QString(" a();\nb();\n    c();\n"));
    }

    // Not every line is commented: all of them get a marker.
    void mixedLinesAreCommented()
    {
        auto editor = open("app.py", "# a = 1\nb = 2\n");
        select(*editor, 0, 10);
        editor->toggleLineComment();
        QCOMPARE(editor->exactText(), QString("# # a = 1\n# b = 2\n"));
    }

    void tabsCountAsWideAsOnScreen_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("commented");
        QTest::newRow("tabs") << "\tif (a)\n\t\tb();\n" << "\t// if (a)\n\t// \tb();\n";
        QTest::newRow("a tab and four spaces") << "    a();\n\tb();\n"
                                               << "    // a();\n\t// b();\n";
        // A tab is 4 columns, more than the smallest indent of 2: it stays
        // behind the marker.
        QTest::newRow("a tab and two spaces") << "  a();\n\tb();\n" << "  // a();\n// \tb();\n";
    }

    void tabsCountAsWideAsOnScreen()
    {
        QFETCH(const QString, text);
        QFETCH(const QString, commented);
        auto editor = open("main.c", text.toUtf8());
        select(*editor, 0, text.size() - 1);
        editor->toggleLineComment();
        QCOMPARE(editor->exactText(), commented);
        editor->toggleLineComment();
        QCOMPARE(editor->exactText(), text);
    }

    void undoIsOneStep()
    {
        const QString text = "a();\nb();\nc();\n";
        auto editor = open("main.c", text.toUtf8());
        select(*editor, 0, 13);
        editor->toggleLineComment();
        QCOMPARE(editor->exactText(), QString("// a();\n// b();\n// c();\n"));
        editor->undo();
        QCOMPARE(editor->exactText(), text);
        QVERIFY(!editor->document()->isUndoAvailable());

        editor->redo();
        select(*editor, 0, 22);
        editor->toggleLineComment();
        QCOMPARE(editor->exactText(), text);
        editor->undo();
        QCOMPARE(editor->exactText(), QString("// a();\n// b();\n// c();\n"));
    }

    void selectionStays()
    {
        auto editor = open("main.c", "ab\ncd\nef\n");
        select(*editor, 0, 4); // "ab\nc"
        editor->toggleLineComment();
        QCOMPARE(editor->exactText(), QString("// ab\n// cd\nef\n"));
        QCOMPARE(editor->textCursor().anchor(), 0);
        QCOMPARE(editor->textCursor().position(), 10); // behind "c"
        QCOMPARE(editor->textCursor().selectedText(), QString("// ab\u2029// c"));

        editor->toggleLineComment();
        QCOMPARE(editor->exactText(), QString("ab\ncd\nef\n"));
        QCOMPARE(editor->textCursor().anchor(), 0);
        QCOMPARE(editor->textCursor().position(), 4);

        // The cursor alone keeps its place in the text.
        auto single = open("main.c", "    abc\n");
        select(*single, 5, 5); // "a|bc"
        single->toggleLineComment();
        QCOMPARE(single->exactText(), QString("    // abc\n"));
        QCOMPARE(single->textCursor().position(), 8);
        QVERIFY(!single->textCursor().hasSelection());
    }

    void languageWithoutMarkerChangesNothing_data()
    {
        QTest::addColumn<QString>("name");
        QTest::newRow("JSON") << "data.json";
        QTest::newRow("plain text") << "notes.txt";
    }

    void languageWithoutMarkerChangesNothing()
    {
        QFETCH(const QString, name);
        auto editor = open(name, "{\"a\": 1}\n");
        QVERIFY(editor->language()->lineComment.isEmpty());
        select(*editor, 0, 4);
        editor->toggleLineComment();
        QCOMPARE(editor->exactText(), QString("{\"a\": 1}\n"));
        QVERIFY(!editor->document()->isModified());
        QVERIFY(!editor->document()->isUndoAvailable());
    }

    void readOnlyFileChangesNothing()
    {
        // Not valid UTF-8: the editor shows it read-only.
        auto broken = open("main.c", "int a;\xff\n");
        QVERIFY(broken->hasDecodeError());
        QVERIFY(broken->isReadOnly());
        const QString before = broken->exactText();
        broken->toggleLineComment();
        QCOMPARE(broken->exactText(), before);
        QVERIFY(!broken->document()->isModified());

        auto locked = open("main.c", "int a;\n");
        locked->setReadOnly(true);
        locked->toggleLineComment();
        QCOMPARE(locked->exactText(), QString("int a;\n"));
    }

    // In the Edit menu with Ctrl+/; the key works in the editor.
    void editMenuEntryWithShortcut()
    {
        const QString source = m_environment.filePath("menu.cpp");
        writeFile(source, "int a;\n");
        startWindow();
        m_window->openFile(source);
        EditorWidget *editor = currentEditor();
        QVERIFY(editor);

        QMenu *edit = nullptr;
        for (QAction *top : m_window->menuBar()->actions()) {
            if (top->text() == "&Edit")
                edit = top->menu();
        }
        QVERIFY(edit);
        QAction *toggle = nullptr;
        for (QAction *action : edit->actions()) {
            if (action->text() == kCommand)
                toggle = action;
        }
        QVERIFY(toggle);
        QCOMPARE(toggle->shortcut(), QKeySequence(QStringLiteral("Ctrl+/")));
        QVERIFY(toggle->isEnabled());

        m_window->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(m_window.get()));
        editor->setFocus();
        QTest::keyClick(editor, Qt::Key_Slash, Qt::ControlModifier);
        QCOMPARE(editor->exactText(), QString("// int a;\n"));
        QTest::keyClick(editor, Qt::Key_Slash, Qt::ControlModifier);
        QCOMPARE(editor->exactText(), QString("int a;\n"));
    }

    void paletteAndKeyboardPageListIt()
    {
        const QString source = m_environment.filePath("palette.py");
        writeFile(source, "a = 1\n");
        startWindow();
        m_window->openFile(source);
        QVERIFY(paletteCommands().contains("Toggle line comment"));

        SettingsDialog dialog;
        dialog.setCommands(m_window->menuCommands());
        auto *rows = dialog.findChild<QWidget *>(QStringLiteral("keyboardRows"));
        QVERIFY(rows);
        auto *form = qobject_cast<QFormLayout *>(rows->layout());
        QVERIFY(form);
        QKeySequenceEdit *field = nullptr;
        for (int row = 0; row < form->rowCount(); ++row) {
            auto *label =
                qobject_cast<QLabel *>(form->itemAt(row, QFormLayout::LabelRole)->widget());
            // The field column holds the key field and its Reset button.
            QWidget *column = form->itemAt(row, QFormLayout::FieldRole)->widget();
            if (label && label->text() == "Toggle line comment" && column)
                field = column->findChild<QKeySequenceEdit *>();
        }
        QVERIFY(field);
        QCOMPARE(field->keySequence(), QKeySequence(QStringLiteral("Ctrl+/")));
    }

    // Disabled without a marker; it follows tab changes and the language box.
    void disabledWithoutMarker()
    {
        const QString source = m_environment.filePath("state.c");
        const QString data = m_environment.filePath("state.json");
        writeFile(source, "int a;\n");
        writeFile(data, "{}\n");
        startWindow();
        QAction *toggle = command();
        QVERIFY(toggle);
        QVERIFY(!toggle->isEnabled()); // no file open

        m_window->openFile(source);
        QVERIFY(toggle->isEnabled());
        m_window->openFile(data);
        QVERIFY(!toggle->isEnabled());
        QVERIFY(!paletteCommands().contains("Toggle line comment"));
        toggle->trigger();
        QCOMPARE(currentEditor()->exactText(), QString("{}\n"));

        auto *tabs = m_window->findChild<QTabWidget *>();
        QVERIFY(tabs);
        tabs->setCurrentIndex(0);
        QCOMPARE(currentEditor()->filePath(), source);
        QVERIFY(toggle->isEnabled());

        // The language box sets plain text for this file.
        QComboBox *box = nullptr;
        for (QComboBox *candidate : m_window->findChildren<QComboBox *>()) {
            if (candidate->findData(QStringLiteral("cpp")) >= 0)
                box = candidate;
        }
        QVERIFY(box);
        const int plain = box->findData(QStringLiteral("text"));
        QVERIFY(plain >= 0);
        box->setCurrentIndex(plain);
        emit box->activated(plain);
        QCOMPARE(currentEditor()->language()->id, QString("text"));
        QVERIFY(!toggle->isEnabled());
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

    EditorWidget *currentEditor() const
    {
        auto *tabs = m_window->findChild<QTabWidget *>();
        return tabs ? qobject_cast<EditorWidget *>(tabs->currentWidget()) : nullptr;
    }

    QAction *command() const
    {
        for (QAction *action : m_window->menuCommands()) {
            if (action->text() == kCommand)
                return action;
        }
        return nullptr;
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
    std::unique_ptr<MainWindow> m_window;
};

QTEST_MAIN(TstLineComment)
#include "tst_linecomment.moc"
