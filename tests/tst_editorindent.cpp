// Indent style in the editor: Tab, Enter after an opener and indenting a
// selection, with the setting, the style of the file and the Makefile rule.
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
