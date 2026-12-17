// Indent style in the editor: Tab, Enter after an opener and indenting a
// selection, with the setting, the style of the file and the Makefile rule;
// the indent Enter copies and the lines Tab and Shift+Tab take.
#include <QtTest>

#include <QSettings>
#include <QTextBlock>

#include <memory>

#include "editor/EditorWidget.h"

class TstEditorIndent : public QObject {
    Q_OBJECT

    std::unique_ptr<EditorWidget> open(const QString &name, const QByteArray &content)
    {
        auto editor = std::make_unique<EditorWidget>();
        editor->loadContent(m_files.filePath(name), content);
        return editor;
    }

    static QString line(const EditorWidget &editor, int number)
    {
        return editor.document()->findBlockByNumber(number).text();
    }

    static void putCursor(EditorWidget &editor, int line, int column)
    {
        QTextCursor cursor(editor.document()->findBlockByNumber(line));
        cursor.setPosition(cursor.position() + column);
        editor.setTextCursor(cursor);
    }

    static void putCursorAtLineEnd(EditorWidget &editor, int line)
    {
        QTextCursor cursor(editor.document()->findBlockByNumber(line));
        cursor.movePosition(QTextCursor::EndOfBlock);
        editor.setTextCursor(cursor);
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_settings.isValid());
        QVERIFY(m_files.isValid());
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_settings.path());
        QCoreApplication::setOrganizationName(QStringLiteral("AIditorTest"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_editorindent"));
    }

    void init()
    {
        QSettings().clear(); // tab width 4, indent with spaces on
    }

    void pythonTabAfterEnterGivesOnlySpaces()
    {
        auto editor = open("script.py", "");
        QTest::keyClicks(editor.get(), "if x:");
        QTest::keyClick(editor.get(), Qt::Key_Return);
        QTest::keyClicks(editor.get(), "line");
        QTest::keyClick(editor.get(), Qt::Key_Return);
        QTest::keyClick(editor.get(), Qt::Key_Tab);
        QCOMPARE(editor->exactText(), QString("if x:\n    line\n        "));
    }

    void tabsFileIndentsAfterBraceWithTabs()
    {
        auto editor = open("main.c", "int f(int a)\n"
                                     "{\n"
                                     "\tif (a) {\n"
                                     "\t\treturn 1;\n"
                                     "\t}\n"
                                     "\treturn 0;\n"
                                     "}\n");
        QVERIFY(!editor->indentsWithSpaces());
        putCursorAtLineEnd(*editor, 2);
        QTest::keyClick(editor.get(), Qt::Key_Return);
        QCOMPARE(line(*editor, 3), QString("\t\t"));
        QCOMPARE(line(*editor, 4), QString("\t\treturn 1;"));
    }

    void makefileIndentsWithTabs_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QByteArray>("content");
        QTest::newRow("Makefile without indentation") << "Makefile" << QByteArray("all: build\n");
        QTest::newRow("Makefile indented with spaces")
            << "Makefile" << QByteArray("all: build\n    echo a\n    echo b\n");
        QTest::newRow("makefile") << "makefile" << QByteArray("all: build\n");
        QTest::newRow("GNUmakefile") << "GNUmakefile" << QByteArray("all: build\n");
        QTest::newRow(".mk") << "rules.mk" << QByteArray("all: build\n");
    }

    void makefileIndentsWithTabs()
    {
        QFETCH(const QString, name);
        QFETCH(const QByteArray, content);
        auto editor = open(name, content);
        QVERIFY(!editor->indentsWithSpaces());
        putCursorAtLineEnd(*editor, 0);
        QTest::keyClick(editor.get(), Qt::Key_Return);
        QTest::keyClick(editor.get(), Qt::Key_Tab);
        QCOMPARE(line(*editor, 1), QString("\t"));
    }

    void withoutIndentationTheSettingDecides_data()
    {
        QTest::addColumn<bool>("spaces");
        QTest::addColumn<QString>("level");    // Tab at the start of a line
        QTest::addColumn<QString>("afterTwo"); // Tab behind two characters
        QTest::newRow("spaces") << true << "    " << "  ";
        QTest::newRow("tabs") << false << "\t" << "\t";
    }

    void withoutIndentationTheSettingDecides()
    {
        QFETCH(const bool, spaces);
        QFETCH(const QString, level);
        QFETCH(const QString, afterTwo);
        QSettings().setValue("editor/indentWithSpaces", spaces);
        const QByteArray content = "ab\ncd\n";

        auto start = open("notes.txt", content);
        QCOMPARE(start->indentsWithSpaces(), spaces);
        putCursor(*start, 0, 0);
        QTest::keyClick(start.get(), Qt::Key_Tab);
        QCOMPARE(line(*start, 0), level + "ab");

        auto behind = open("notes.txt", content);
        putCursor(*behind, 0, 2);
        QTest::keyClick(behind.get(), Qt::Key_Tab);
        QCOMPARE(line(*behind, 0), "ab" + afterTwo);

        auto selection = open("notes.txt", content);
        QTextCursor cursor(selection->document());
        cursor.setPosition(0);
        cursor.setPosition(5, QTextCursor::KeepAnchor); // "ab\ncd"
        selection->setTextCursor(cursor);
        QTest::keyClick(selection.get(), Qt::Key_Tab);
        QCOMPARE(line(*selection, 0), level + "ab");
        QCOMPARE(line(*selection, 1), level + "cd");
    }

    // Enter copies only the part of the indent before the cursor, so the
    // line keeps its own indent.
    void enterCopiesIndentBeforeCursor_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<int>("column");
        QTest::addColumn<QString>("above");
        QTest::addColumn<QString>("below");
        QTest::addColumn<int>("cursor"); // column of the cursor in the new line
        QTest::newRow("spaces, column 0") << "    foo" << 0 << "" << "    foo" << 0;
        QTest::newRow("spaces, inside the indent") << "    foo" << 2 << "  " << "    foo" << 2;
        QTest::newRow("spaces, behind the indent") << "    foo" << 4 << "    " << "    foo" << 4;
        QTest::newRow("spaces, in the text") << "    foo" << 5 << "    f" << "    oo" << 4;
        QTest::newRow("tabs, column 0") << "\t\tfoo" << 0 << "" << "\t\tfoo" << 0;
        QTest::newRow("tabs, inside the indent") << "\t\tfoo" << 1 << "\t" << "\t\tfoo" << 1;
        QTest::newRow("tabs, behind the indent") << "\t\tfoo" << 2 << "\t\t" << "\t\tfoo" << 2;
        QTest::newRow("tabs, in the text") << "\t\tfoo" << 3 << "\t\tf" << "\t\too" << 2;
    }

    void enterCopiesIndentBeforeCursor()
    {
        QFETCH(const QString, text);
        QFETCH(const int, column);
        QFETCH(const QString, above);
        QFETCH(const QString, below);
        QFETCH(const int, cursor);
        auto editor = open("notes.txt", text.toUtf8() + '\n');
        putCursor(*editor, 0, column);
        QTest::keyClick(editor.get(), Qt::Key_Return);
        QCOMPARE(line(*editor, 0), above);
        QCOMPARE(line(*editor, 1), below);
        QCOMPARE(editor->textCursor().blockNumber(), 1);
        QCOMPARE(editor->textCursor().positionInBlock(), cursor);
    }

    // "{|}" and Enter over a selection behave as before.
    void enterBetweenBracesAndOverSelection()
    {
        auto braces = open("main.c", "    if (x) {}\n");
        putCursor(*braces, 0, 12);
        QTest::keyClick(braces.get(), Qt::Key_Return);
        QCOMPARE(braces->exactText(), QString("    if (x) {\n        \n    }\n"));
        QCOMPARE(braces->textCursor().blockNumber(), 1);
        QCOMPARE(braces->textCursor().positionInBlock(), 8);

        auto selected = open("notes.txt", "    ab\n    cd\n");
        QTextCursor cursor(selected->document());
        cursor.setPosition(5);
        cursor.setPosition(12, QTextCursor::KeepAnchor); // "b\n    c"
        selected->setTextCursor(cursor);
        QTest::keyClick(selected.get(), Qt::Key_Return);
        QCOMPARE(selected->exactText(), QString("    a\n    d\n"));
    }

    // Tab and Shift+Tab leave out a last line the selection reaches only at
    // its start, in both directions of the selection.
    void indentWholeLines_data()
    {
        QTest::addColumn<bool>("outdent");
        QTest::addColumn<int>("lines"); // whole lines selected, from line 1
        QTest::addColumn<bool>("upwards");
        QTest::addColumn<QString>("expected");
        for (const bool upwards : {false, true}) {
            const char *way = upwards ? ", bottom up" : ", top down";
            QTest::addRow("Tab, one line%s", way) << false << 1 << upwards << "a\n    b\nc\nd\n";
            QTest::addRow("Tab, two lines%s", way)
                << false << 2 << upwards << "a\n    b\n    c\nd\n";
            QTest::addRow("Shift+Tab, one line%s", way)
                << true << 1 << upwards << "    a\nb\n    c\n    d\n";
            QTest::addRow("Shift+Tab, two lines%s", way)
                << true << 2 << upwards << "    a\nb\nc\n    d\n";
        }
    }

    void indentWholeLines()
    {
        QFETCH(const bool, outdent);
        QFETCH(const int, lines);
        QFETCH(const bool, upwards);
        QFETCH(const QString, expected);
        auto editor = open("notes.txt", outdent ? "    a\n    b\n    c\n    d\n" : "a\nb\nc\nd\n");
        const int start = editor->document()->findBlockByNumber(1).position();
        const int end = editor->document()->findBlockByNumber(1 + lines).position();
        QTextCursor cursor(editor->document());
        cursor.setPosition(upwards ? end : start);
        cursor.setPosition(upwards ? start : end, QTextCursor::KeepAnchor);
        editor->setTextCursor(cursor);
        if (outdent)
            QTest::keyClick(editor.get(), Qt::Key_Backtab, Qt::ShiftModifier);
        else
            QTest::keyClick(editor.get(), Qt::Key_Tab);
        QCOMPARE(editor->exactText(), expected);
    }

    void fileStyleWinsOverTheSetting()
    {
        auto editor = open("app.py", "def f():\n    return 1\n\n\ndef g():\n    return 2\n");
        QSignalSpy changed(editor.get(), &EditorWidget::indentStyleChanged);
        editor->setIndentWithSpaces(false);
        QVERIFY(editor->indentsWithSpaces());
        QCOMPARE(changed.count(), 0);
        QCOMPARE(editor->indentText(), QString("    "));
    }

    void overrideWinsAndSignals()
    {
        auto editor = open("app.py", "def f():\n    return 1\n");
        QSignalSpy changed(editor.get(), &EditorWidget::indentStyleChanged);

        editor->setIndentTabs();
        QCOMPARE(changed.count(), 1);
        QVERIFY(!editor->indentsWithSpaces());
        putCursorAtLineEnd(*editor, 1);
        QTest::keyClick(editor.get(), Qt::Key_Return);
        QTest::keyClick(editor.get(), Qt::Key_Tab);
        QCOMPARE(line(*editor, 2), QString("    \t"));

        editor->setIndentSpaces(2);
        QCOMPARE(changed.count(), 2);
        QCOMPARE(editor->indentWidth(), 2);
        QCOMPARE(editor->indentText(0), QString("  "));
        QCOMPARE(editor->indentText(3), QString(" "));

        editor->clearIndentOverride();
        QCOMPARE(changed.count(), 3);
        QVERIFY(editor->indentsWithSpaces());
        QCOMPARE(editor->indentText(0), QString("    "));

        auto makefile = open("Makefile", "all:\n");
        makefile->setIndentSpaces(4);
        QCOMPARE(makefile->indentText(0), QString("    "));
    }

private:
    QTemporaryDir m_settings;
    QTemporaryDir m_files;
};

QTEST_MAIN(TstEditorIndent)
#include "tst_editorindent.moc"
