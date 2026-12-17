// Line commands of the editor: move the lines up or down, duplicate and
// delete them.
#include <QtTest>

#include <QClipboard>
#include <QGuiApplication>
#include <QSettings>

#include <memory>

#include "editor/EditorWidget.h"

namespace {

using Command = void (EditorWidget::*)();

Command commandNamed(const QString &name)
{
    if (name == "up")
        return &EditorWidget::moveLinesUp;
    if (name == "down")
        return &EditorWidget::moveLinesDown;
    if (name == "duplicate")
        return &EditorWidget::duplicateLines;
    if (name == "delete")
        return &EditorWidget::deleteLines;
    return nullptr;
}

void select(EditorWidget &editor, int anchor, int position)
{
    QTextCursor cursor(editor.document());
    cursor.setPosition(anchor);
    cursor.setPosition(position, QTextCursor::KeepAnchor);
    editor.setTextCursor(cursor);
}

} // namespace

class TstLineCommands : public QObject {
    Q_OBJECT

    std::unique_ptr<EditorWidget> open(const QByteArray &content)
    {
        auto editor = std::make_unique<EditorWidget>();
        editor->loadContent(m_environment.filePath("notes.txt"), content);
        return editor;
    }

private slots:
    void initTestCase()
    {
        // Neither read nor change the settings of the user.
        QVERIFY(m_environment.isValid());
        qputenv("XDG_CONFIG_HOME", QFile::encodeName(m_environment.path()));
        qputenv("XDG_DATA_HOME", QFile::encodeName(m_environment.path()));
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_environment.path());
        QCoreApplication::setOrganizationName(QStringLiteral("AIditorTest"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_linecommands"));
    }

    // Text and selection after the command; undo gives the text back in one step.
    void commands_data()
    {
        QTest::addColumn<QString>("command");
        QTest::addColumn<QString>("text");
        QTest::addColumn<int>("anchor");
        QTest::addColumn<int>("position");
        QTest::addColumn<QString>("expected");
        QTest::addColumn<int>("expectedAnchor");
        QTest::addColumn<int>("expectedPosition");

        // Move up.
        QTest::newRow("up: cursor line") << "up" << "a\nbc\nd\n" << 4 << 4
                                         << "bc\na\nd\n" << 2 << 2;
        QTest::newRow("up: first line") << "up" << "a\nb\n" << 1 << 1 << "a\nb\n" << 1 << 1;
        QTest::newRow("up: selected lines") << "up" << "a\nb\nc\n" << 2 << 5
                                            << "b\nc\na\n" << 0 << 3;
        QTest::newRow("up: backward selection") << "up" << "a\nb\nc\n" << 5 << 2
                                                << "b\nc\na\n" << 3 << 0;
        QTest::newRow("up: selection ending at line start") << "up" << "a\nb\nc\n" << 2 << 4
                                                            << "b\na\nc\n" << 0 << 2;
        QTest::newRow("up: last line without line break") << "up" << "a\nb" << 3 << 3
                                                          << "b\na" << 1 << 1;
        QTest::newRow("up: end after final line break") << "up" << "a\nb\n" << 4 << 4
                                                        << "a\nb\n" << 4 << 4;

        // Move down.
        QTest::newRow("down: cursor line") << "down" << "ab\nc\nd\n" << 1 << 1
                                           << "c\nab\nd\n" << 3 << 3;
        QTest::newRow("down: last line") << "down" << "a\nb\n" << 3 << 3 << "a\nb\n" << 3 << 3;
        QTest::newRow("down: last line without line break") << "down" << "a\nb" << 3 << 3
                                                            << "a\nb" << 3 << 3;
        QTest::newRow("down: over last line without line break") << "down" << "a\nb" << 0 << 0
                                                                 << "b\na" << 2 << 2;
        QTest::newRow("down: selected lines") << "down" << "a\nb\nc\n" << 0 << 3
                                              << "c\na\nb\n" << 2 << 5;
        QTest::newRow("down: selection ending at line start") << "down" << "a\nb\nc\n" << 0 << 2
                                                              << "b\na\nc\n" << 2 << 4;
        QTest::newRow("down: end after final line break") << "down" << "a\n" << 2 << 2
                                                          << "a\n" << 2 << 2;

        // Duplicate: the copy goes below and the selection to the copy.
        QTest::newRow("duplicate: cursor line") << "duplicate" << "ab\nc\n" << 1 << 1
                                                << "ab\nab\nc\n" << 4 << 4;
        QTest::newRow("duplicate: first line") << "duplicate" << "a\nb" << 0 << 0
                                               << "a\na\nb" << 2 << 2;
        QTest::newRow("duplicate: last line") << "duplicate" << "a\nbc\n" << 2 << 2
                                              << "a\nbc\nbc\n" << 5 << 5;
        QTest::newRow("duplicate: last line without line break")
            << "duplicate" << "a\nbc" << 4 << 4 << "a\nbc\nbc" << 7 << 7;
        QTest::newRow("duplicate: selected lines") << "duplicate" << "a\nb\nc\n" << 1 << 3
                                                   << "a\nb\na\nb\nc\n" << 5 << 7;
        QTest::newRow("duplicate: selection ending at line start")
            << "duplicate" << "a\nb\nc\n" << 0 << 2 << "a\na\nb\nc\n" << 2 << 4;
        QTest::newRow("duplicate: end after final line break") << "duplicate" << "a\n" << 2 << 2
                                                               << "a\n" << 2 << 2;
        QTest::newRow("duplicate: empty file") << "duplicate" << "" << 0 << 0 << "" << 0 << 0;

        // Delete: the cursor goes to its column on the line below, or above
        // after the last line.
        QTest::newRow("delete: cursor line keeps its column") << "delete" << "abc\ndefg\n"
                                                              << 2 << 2 << "defg\n" << 2 << 2;
        QTest::newRow("delete: column past a short line") << "delete" << "abc\nd\nfghi\n"
                                                          << 2 << 2 << "d\nfghi\n" << 1 << 1;
        QTest::newRow("delete: first line") << "delete" << "ab\ncd\n" << 0 << 0
                                            << "cd\n" << 0 << 0;
        QTest::newRow("delete: last line") << "delete" << "ab\ncd\n" << 4 << 4
                                           << "ab\n" << 1 << 1;
        QTest::newRow("delete: last line without line break") << "delete" << "ab\ncd" << 5 << 5
                                                              << "ab" << 2 << 2;
        QTest::newRow("delete: only line") << "delete" << "ab\n" << 1 << 1 << "" << 0 << 0;
        QTest::newRow("delete: only line without line break") << "delete" << "ab" << 1 << 1
                                                              << "" << 0 << 0;
        QTest::newRow("delete: selected lines") << "delete" << "a\nb\nc\nd\n" << 2 << 5
                                                << "a\nd\n" << 3 << 3;
        QTest::newRow("delete: selection ending at line start") << "delete" << "a\nb\nc\n"
                                                                << 0 << 4 << "c\n" << 0 << 0;
        QTest::newRow("delete: end after final line break") << "delete" << "a\n" << 2 << 2
                                                            << "a\n" << 2 << 2;
    }

    void commands()
    {
        QFETCH(const QString, command);
        QFETCH(const QString, text);
        QFETCH(const int, anchor);
        QFETCH(const int, position);
        QFETCH(const QString, expected);
        QFETCH(const int, expectedAnchor);
        QFETCH(const int, expectedPosition);

        const Command run = commandNamed(command);
        QVERIFY(run);
        QClipboard *clipboard = QGuiApplication::clipboard();
        clipboard->setText(QStringLiteral("on the clipboard"));

        auto editor = open(text.toUtf8());
        QCOMPARE(editor->exactText(), text);
        select(*editor, anchor, position);
        (editor.get()->*run)();
        QCOMPARE(editor->exactText(), expected);
        QCOMPARE(editor->textCursor().anchor(), expectedAnchor);
        QCOMPARE(editor->textCursor().position(), expectedPosition);
        QCOMPARE(clipboard->text(), QStringLiteral("on the clipboard"));

        if (expected == text) {
            QVERIFY(!editor->document()->isModified());
            QVERIFY(!editor->document()->isUndoAvailable());
            return;
        }
        editor->undo();
        QCOMPARE(editor->exactText(), text);
        QVERIFY(!editor->document()->isUndoAvailable());
    }

    // Moving up and down again gives the text and the selection back.
    void moveUpAndDownAgain()
    {
        const QString text = "a\nbb\ncc\nd";
        auto editor = open(text.toUtf8());
        select(*editor, 3, 6); // "b\nc"
        editor->moveLinesUp();
        QCOMPARE(editor->exactText(), QString("bb\ncc\na\nd"));
        QCOMPARE(editor->textCursor().selectedText(), QString("b c"));
        editor->moveLinesDown();
        editor->moveLinesDown();
        QCOMPARE(editor->exactText(), QString("a\nd\nbb\ncc"));
        QCOMPARE(editor->textCursor().selectedText(), QString("b c"));
        editor->moveLinesDown(); // the last line stays last
        QCOMPARE(editor->exactText(), QString("a\nd\nbb\ncc"));

        // Each command is one undo step.
        editor->undo();
        QCOMPARE(editor->exactText(), QString("a\nbb\ncc\nd"));
        editor->undo();
        QCOMPARE(editor->exactText(), QString("bb\ncc\na\nd"));
        editor->undo();
        QCOMPARE(editor->exactText(), text);
        QVERIFY(!editor->document()->isUndoAvailable());
    }

    void readOnlyChangesNothing_data()
    {
        QTest::addColumn<QString>("command");
        for (const char *name : {"up", "down", "duplicate", "delete"})
            QTest::newRow(name) << name;
    }

    void readOnlyChangesNothing()
    {
        QFETCH(const QString, command);
        const Command run = commandNamed(command);
        QVERIFY(run);

        auto editor = open("a\nb\nc\n");
        editor->setReadOnly(true);
        select(*editor, 2, 2);
        (editor.get()->*run)();
        QCOMPARE(editor->exactText(), QString("a\nb\nc\n"));
        QCOMPARE(editor->textCursor().position(), 2);
        QVERIFY(!editor->document()->isModified());
        QVERIFY(!editor->document()->isUndoAvailable());

        // Not valid UTF-8: the editor shows it read-only.
        auto broken = open("a\nb\xff\nc\n");
        QVERIFY(broken->hasDecodeError());
        QVERIFY(broken->isReadOnly());
        const QString before = broken->exactText();
        select(*broken, 2, 2);
        (broken.get()->*run)();
        QCOMPARE(broken->exactText(), before);
        QVERIFY(!broken->document()->isModified());
    }

private:
    QTemporaryDir m_environment;
};

QTEST_MAIN(TstLineCommands)
#include "tst_linecommands.moc"
