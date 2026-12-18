// The width of one indent level in a file that indents with spaces: found on
// load and reload, used by Tab, Shift+Tab and Enter and shown in the status
// bar; an unclear file keeps the setting and a choice in the status bar wins.
#include <QtTest>

#include <QMenu>
#include <QSettings>
#include <QTextBlock>
#include <QToolButton>

#include <memory>

#include "app/MainWindow.h"
#include "editor/EditorWidget.h"

namespace {

void writeFile(const QString &path, const QByteArray &content)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(content), content.size());
}

QString line(const EditorWidget &editor, int number)
{
    return editor.document()->findBlockByNumber(number).text();
}

void putCursor(EditorWidget &editor, int line, int column)
{
    QTextCursor cursor(editor.document()->findBlockByNumber(line));
    cursor.setPosition(cursor.position() + column);
    editor.setTextCursor(cursor);
}

void putCursorAtLineEnd(EditorWidget &editor, int line)
{
    QTextCursor cursor(editor.document()->findBlockByNumber(line));
    cursor.movePosition(QTextCursor::EndOfBlock);
    editor.setTextCursor(cursor);
}

// A C file indented by width spaces per level.
QByteArray cFile(int width)
{
    const QByteArray one(width, ' ');
    return "int f(int a)\n"
           "{\n" +
           one + "if (a) {\n" + one + one + "while (a) {\n" + one + one + one + "a--;\n" + one +
           one + "}\n" + one + "}\n" + one + "return a;\n" + "}\n";
}

} // namespace

class TstIndentWidth : public QObject {
    Q_OBJECT

    // Tab width 3 unless given: a width the files below never use, so a
    // detected width cannot be mistaken for the setting.
    std::unique_ptr<EditorWidget> open(const QString &name, const QByteArray &content,
                                       int tabWidth = 3)
    {
        auto editor = std::make_unique<EditorWidget>();
        editor->setTabWidth(tabWidth);
        editor->loadContent(m_files.filePath(name), content);
        return editor;
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_settings.isValid());
        QVERIFY(m_files.isValid());
        qputenv("XDG_CONFIG_HOME", QFile::encodeName(m_settings.path()));
        qputenv("XDG_DATA_HOME", QFile::encodeName(m_settings.path()));
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_settings.path());
        QCoreApplication::setOrganizationName(QStringLiteral("AIditorTest"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_indentwidth"));
    }

    void init()
    {
        QSettings().clear(); // tab width 4, indent with spaces on
    }

    void detectsTheWidth_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QByteArray>("content");
        QTest::addColumn<int>("width");
        QTest::newRow("C, 2 spaces") << "main.c" << cFile(2) << 2;
        QTest::newRow("C, 4 spaces") << "main.c" << cFile(4) << 4;
        QTest::newRow("C, 8 spaces") << "main.c" << cFile(8) << 8;
        QTest::newRow("Python, 2 spaces")
            << "app.py"
            << QByteArray("def f(a):\n  if a:\n    return 1\n  return 0\n\n\nclass C:\n"
                          "  def g(self):\n    pass\n")
            << 2;
        QTest::newRow("YAML, 2 spaces")
            << "ci.yml" << QByteArray("jobs:\n  build:\n    steps:\n      - run: make\n") << 2;
        QTest::newRow("text, 8 spaces")
            << "notes.txt" << QByteArray("Notes\n        one\n                two\n") << 8;
        // Lines of only whitespace, also the last one, neither vote nor
        // break the step between the lines around them.
        QTest::newRow("whitespace-only lines")
            << "notes.txt"
            << QByteArray("a\n"
                          "   \n"
                          "  b\n"
                          "     \n"
                          "  \t \n"
                          "\t\n"
                          "  \xc2\xa0 \n" // a no-break space
                          "    c\n"
                          "       \n"
                          "      d\n"
                          "         ")
            << 2;
    }

    void detectsTheWidth()
    {
        QFETCH(const QString, name);
        QFETCH(const QByteArray, content);
        QFETCH(const int, width);
        auto editor = open(name, content);
        QVERIFY(editor->indentsWithSpaces());
        QCOMPARE(editor->indentWidth(), width);
        QCOMPARE(editor->indentText(0), QString(width, ' '));
    }

    // Continuation lines aligned under a bracket step in by any number of
    // columns; the real levels outvote them.
    void alignedContinuationsDoNotCount_data()
    {
        QTest::addColumn<QByteArray>("content");
        QTest::addColumn<int>("width");
        QTest::newRow("2 spaces") << QByteArray("function f(alpha,\n"
                                                "           beta) {\n"
                                                "  if (alpha) {\n"
                                                "    call(alpha,\n"
                                                "         beta);\n"
                                                "    while (beta) {\n"
                                                "      beta = next(beta,\n"
                                                "                  alpha);\n"
                                                "    }\n"
                                                "  }\n"
                                                "  return beta;\n"
                                                "}\n")
                                  << 2;
        QTest::newRow("4 spaces") << QByteArray("int main(void)\n"
                                                "{\n"
                                                "    int total = compute(first,\n"
                                                "                        second,\n"
                                                "                        third);\n"
                                                "    if (total) {\n"
                                                "        print(total,\n"
                                                "              stderr);\n"
                                                "    }\n"
                                                "    return 0;\n"
                                                "}\n")
                                  << 4;
    }

    void alignedContinuationsDoNotCount()
    {
        QFETCH(const QByteArray, content);
        QFETCH(const int, width);
        auto editor = open("main.js", content);
        QCOMPARE(editor->indentWidth(), width);
    }

    // The lines of block comments step in by 2 more often than the code by 4.
    void blockCommentsDoNotCount()
    {
        auto editor = open("main.c",
                           "/*\n"
                           "  Usage:\n"
                           "    run it\n"
                           "      with care\n"
                           "        always\n"
                           "*/\n"
                           "int f(int x)\n"
                           "{\n"
                           "    /**\n"
                           "     * Doc.\n"
                           "     *   aligned\n"
                           "     *     more\n"
                           "     */\n"
                           "    if (x) {\n"
                           "        return 1;\n"
                           "    }\n"
                           "    return 0;\n"
                           "}\n",
                           8);
        QCOMPARE(editor->indentWidth(), 4);
    }

    void unclearKeepsTheSetting_data()
    {
        QTest::addColumn<QByteArray>("content");
        QTest::newRow("no step in") << QByteArray("  a\n  b\n  c\n");
        QTest::newRow("tie") << QByteArray("a\n  b\nc\n    d\n");
        QTest::newRow("only steps of one") << QByteArray("/*\n * a\n */\nb\n c\n");
        QTest::newRow("only steps over 8") << QByteArray("call(a,\n          b);\n");
    }

    void unclearKeepsTheSetting()
    {
        QFETCH(const QByteArray, content);
        auto editor = open("notes.txt", content);
        QVERIFY(editor->indentsWithSpaces());
        QCOMPARE(editor->indentWidth(), 3);
        // The setting width follows the setting.
        editor->setTabWidth(5);
        QCOMPARE(editor->indentWidth(), 5);
    }

    // A changed tab width does not overrule the width of the file.
    void fileWidthWinsOverTheSetting()
    {
        auto editor = open("main.c", cFile(2));
        QSignalSpy changed(editor.get(), &EditorWidget::indentStyleChanged);
        editor->setTabWidth(8);
        QCOMPARE(editor->indentWidth(), 2);
        QCOMPARE(changed.count(), 0);
    }

    void choiceForTheFileWins()
    {
        auto editor = open("main.c", cFile(2));
        QCOMPARE(editor->indentWidth(), 2);
        editor->setIndentSpaces(8);
        QCOMPARE(editor->indentWidth(), 8);
        putCursor(*editor, 0, 0);
        QTest::keyClick(editor.get(), Qt::Key_Tab);
        QCOMPARE(line(*editor, 0), QString("        int f(int a)"));
        editor->clearIndentOverride();
        QCOMPARE(editor->indentWidth(), 2);
    }

    void enterAndTabUseTheWidth()
    {
        auto editor = open("main.c", "int f(int a)\n"
                                     "{\n"
                                     "  if (a) {\n"
                                     "    return 1;\n"
                                     "  }\n"
                                     "  return 0;\n"
                                     "}\n");
        QCOMPARE(editor->indentWidth(), 2);

        // Enter after an opening brace: one level of 2 more.
        putCursorAtLineEnd(*editor, 2);
        QTest::keyClick(editor.get(), Qt::Key_Return);
        QCOMPARE(line(*editor, 3), QString("    "));

        // Tab at the start of a line: 2 spaces; behind one character: fill to 2.
        putCursor(*editor, 6, 0); // "  return 0;"
        QTest::keyClick(editor.get(), Qt::Key_Tab);
        QCOMPARE(line(*editor, 6), QString("    return 0;"));
        putCursor(*editor, 0, 1);
        QTest::keyClick(editor.get(), Qt::Key_Tab);
        QCOMPARE(line(*editor, 0), QString("i nt f(int a)"));

        // Shift+Tab removes one level of 2.
        putCursor(*editor, 4, 0); // "    return 1;"
        QTest::keyClick(editor.get(), Qt::Key_Backtab, Qt::ShiftModifier);
        QCOMPARE(line(*editor, 4), QString("  return 1;"));
    }

    void tabFilesUnchanged()
    {
        auto editor = open("main.c", "int f(int a)\n"
                                     "{\n"
                                     "\tif (a) {\n"
                                     "\t\treturn 1;\n"
                                     "\t}\n"
                                     "  return 0;\n"
                                     "\treturn 0;\n"
                                     "}\n");
        QVERIFY(!editor->indentsWithSpaces());
        QCOMPARE(editor->indentWidth(), 3);
        putCursorAtLineEnd(*editor, 2);
        QTest::keyClick(editor.get(), Qt::Key_Return);
        QCOMPARE(line(*editor, 3), QString("\t\t"));
    }

    void reloadDetectsAgain()
    {
        const QString path = m_files.filePath("reload.c");
        writeFile(path, cFile(2));
        EditorWidget editor;
        editor.setTabWidth(3);
        QVERIFY(editor.loadFile(path));
        QCOMPARE(editor.indentWidth(), 2);
        QSignalSpy changed(&editor, &EditorWidget::indentStyleChanged);
        writeFile(path, cFile(8));
        editor.reloadFromDisk();
        QCOMPARE(editor.indentWidth(), 8);
        QCOMPARE(changed.count(), 1);
    }

    // The status bar shows the detected width, and a choice there wins.
    void statusBarShowsTheWidthAndItsChoiceWins()
    {
        const QString path = m_files.filePath("status.txt");
        writeFile(path, "Notes\n  one\n    two\n");
        QSettings settings;
        for (const char *language : {"c", "cpp", "python"}) // start no installed server
            settings.setValue(QStringLiteral("lsp/%1/enabled").arg(language), false);
        MainWindow window;
        window.resize(1000, 700);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        window.openFile(path);
        EditorWidget *editor = nullptr;
        for (EditorWidget *candidate : window.findChildren<EditorWidget *>()) {
            if (candidate->filePath() == path)
                editor = candidate;
        }
        QVERIFY(editor);
        auto *button = window.findChild<QToolButton *>(QStringLiteral("statusIndentButton"));
        QVERIFY(button);
        QCOMPARE(button->text(), "Spaces: 2");
        QAction *spaces8 = nullptr;
        for (QAction *action : button->menu()->actions()) {
            QCOMPARE(action->isChecked(), action->text() == "Spaces: 2");
            if (action->text() == "Spaces: 8")
                spaces8 = action;
        }
        QVERIFY(spaces8);

        spaces8->trigger();
        QCOMPARE(button->text(), "Spaces: 8");
        QCOMPARE(editor->indentWidth(), 8);
        // A reload finds 2 again, but the choice stays.
        writeFile(path, "Notes\n  one\n    two\n  three\n");
        editor->reloadFromDisk();
        QCOMPARE(editor->indentWidth(), 8);
        QCOMPARE(button->text(), "Spaces: 8");
    }

private:
    QTemporaryDir m_settings;
    QTemporaryDir m_files;
};

QTEST_MAIN(TstIndentWidth)
#include "tst_indentwidth.moc"
