// Regression tests for EditorWidget's encoding/line-ending handling: invalid
// UTF-8 must open read-only (never silently corrupted), a BOM and no-break
// spaces round-trip, and CRLF / lone-CR endings are detected/normalized. In a
// file with mixed endings untouched lines keep theirs on save.
#include <QtTest>

#include <QFile>
#include <QMenu>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QToolButton>

#include "app/MainWindow.h"
#include "editor/EditorWidget.h"
#include "editor/Language.h"

class TstEncoding : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;

    QString writeFile(const QByteArray &bytes, const QString &name)
    {
        const QString path = m_dir.filePath(name);
        QFile f(path);
        f.open(QIODevice::WriteOnly);
        f.write(bytes);
        f.close();
        return path;
    }

    QByteArray readFile(const QString &path)
    {
        QFile f(path);
        f.open(QIODevice::ReadOnly);
        return f.readAll();
    }

private slots:
    void initTestCase();
    void plainUtf8RoundTrip();
    void noBreakSpaceRoundTrip_data();
    void noBreakSpaceRoundTrip();
    void bomStrippedAndRestored();
    void invalidUtf8OpensReadOnly();
    void loneCrNormalized();
    void crlfDetectedAndPreserved();
    void trimTrailingWhitespaceOnSave();
    void largeFileDegradedMode();
    void longLineDegradedMode();
    void mixedEndingsKeptOnSave_data();
    void mixedEndingsKeptOnSave();
    void mixedEditsFarApart();
    void mixedDeleteLine();
    void mixedUndoBeforeSave();
    void pureEndingsUnchanged_data();
    void pureEndingsUnchanged();
    void choiceConvertsAllLines_data();
    void choiceConvertsAllLines();
    void mixedStateFollowsSaveAndReload();
    void statusBarShowsMixed();

private:
    QTemporaryDir m_environment;
};

namespace {

// Six lines: LF 4 times, CRLF twice, so new lines get LF.
const QByteArray kMixed = "one\ntwo\r\nthree\r\nfour\nfive\nsix\n";

// column -1: end of the line.
void insertAt(EditorWidget &ed, int line, int column, const QString &text)
{
    const QTextBlock block = ed.document()->findBlockByNumber(line);
    QTextCursor cursor(block);
    cursor.setPosition(block.position() + (column < 0 ? block.length() - 1 : column));
    cursor.insertText(text);
}

void removeLine(EditorWidget &ed, int line)
{
    QTextCursor cursor(ed.document()->findBlockByNumber(line));
    cursor.movePosition(QTextCursor::NextBlock, QTextCursor::KeepAnchor);
    cursor.removeSelectedText();
}

} // namespace

void TstEncoding::initTestCase()
{
    // Neither read nor change the settings and plugins of the user.
    QVERIFY(m_environment.isValid());
    qputenv("XDG_CONFIG_HOME", QFile::encodeName(m_environment.path()));
    qputenv("XDG_DATA_HOME", QFile::encodeName(m_environment.path()));
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_environment.path());
    QCoreApplication::setOrganizationName(QStringLiteral("AIditorTest"));
    QCoreApplication::setApplicationName(QStringLiteral("tst_encoding"));
}

void TstEncoding::plainUtf8RoundTrip()
{
    const QString path = writeFile("hello\nwörld\n", QStringLiteral("plain.txt"));
    EditorWidget ed;
    QVERIFY(ed.loadFile(path));
    QVERIFY(!ed.hasDecodeError());
    QVERIFY(!ed.utf8Bom());
    QVERIFY(!ed.isReadOnly());
    QCOMPARE(ed.toPlainText(), QStringLiteral("hello\nwörld\n"));

    const QString out = m_dir.filePath(QStringLiteral("plain-out.txt"));
    QVERIFY(ed.saveFile(out));
    QCOMPARE(readFile(out), QByteArray("hello\nwörld\n"));
}

void TstEncoding::noBreakSpaceRoundTrip_data()
{
    QTest::addColumn<QByteArray>("bytes");
    QTest::newRow("lf") << QByteArray("normal line\n1\xC2\xA0" "000\n");
    QTest::newRow("crlf with bom")
        << QByteArray("\xEF\xBB\xBF" "normal line\r\n1\xC2\xA0" "000\r\n");
}

void TstEncoding::noBreakSpaceRoundTrip()
{
    QFETCH(QByteArray, bytes);
    const QString path = writeFile(bytes, QStringLiteral("nbsp.txt"));
    EditorWidget ed;
    QVERIFY(ed.loadFile(path));

    const QString out = m_dir.filePath(QStringLiteral("nbsp-out.txt"));
    QVERIFY(ed.saveFile(out));
    QCOMPARE(readFile(out), bytes);
}

void TstEncoding::bomStrippedAndRestored()
{
    const QString path = writeFile("\xEF\xBB\xBF" "data\n", QStringLiteral("bom.txt"));
    EditorWidget ed;
    QVERIFY(ed.loadFile(path));
    QVERIFY(ed.utf8Bom());
    QVERIFY(!ed.hasDecodeError());
    // The BOM is not an editable character in the buffer.
    QCOMPARE(ed.toPlainText(), QStringLiteral("data\n"));

    const QString out = m_dir.filePath(QStringLiteral("bom-out.txt"));
    QVERIFY(ed.saveFile(out));
    QVERIFY(readFile(out).startsWith("\xEF\xBB\xBF"));
}

void TstEncoding::invalidUtf8OpensReadOnly()
{
    // 0xFC is 'ü' in Latin-1 — invalid as a standalone UTF-8 byte.
    const QString path = writeFile("gr\xFC\xDF\n", QStringLiteral("latin1.txt"));
    EditorWidget ed;
    QVERIFY(ed.loadFile(path));
    QVERIFY(ed.hasDecodeError());
    QVERIFY(ed.isReadOnly());
    // saveFile must refuse so the U+FFFD-mangled buffer can't overwrite the file.
    QVERIFY(!ed.saveFile(m_dir.filePath(QStringLiteral("latin1-out.txt"))));
}

void TstEncoding::loneCrNormalized()
{
    const QString path = writeFile("a\rb\rc", QStringLiteral("mac.txt"));
    EditorWidget ed;
    QVERIFY(ed.loadFile(path));
    QVERIFY(!ed.crlfLineEndings());
    QCOMPARE(ed.toPlainText(), QStringLiteral("a\nb\nc"));
}

void TstEncoding::crlfDetectedAndPreserved()
{
    const QString path = writeFile("a\r\nb\r\n", QStringLiteral("crlf.txt"));
    EditorWidget ed;
    QVERIFY(ed.loadFile(path));
    QVERIFY(ed.crlfLineEndings());
    QCOMPARE(ed.toPlainText(), QStringLiteral("a\nb\n"));

    const QString out = m_dir.filePath(QStringLiteral("crlf-out.txt"));
    QVERIFY(ed.saveFile(out));
    QCOMPARE(readFile(out), QByteArray("a\r\nb\r\n"));
}

void TstEncoding::trimTrailingWhitespaceOnSave()
{
    QSettings().setValue(QStringLiteral("editor/trimTrailingWhitespace"), true);
    const QString path = writeFile("a  \nb\t\nc\n", QStringLiteral("trim.txt"));
    EditorWidget ed;
    QVERIFY(ed.loadFile(path));
    QVERIFY(ed.saveFile());
    QCOMPARE(readFile(path), QByteArray("a\nb\nc\n"));
    QSettings().setValue(QStringLiteral("editor/trimTrailingWhitespace"), false);
}

void TstEncoding::largeFileDegradedMode()
{
    QByteArray big;
    big.reserve(6 * 1024 * 1024);
    while (big.size() < 6 * 1024 * 1024)
        big += "int value = 42;\n";
    const QString path = writeFile(big, QStringLiteral("big.cpp"));
    EditorWidget ed;
    QVERIFY(ed.loadFile(path));
    QVERIFY(ed.isLargeFileMode());
    // Despite the .cpp extension, highlighting is off (plain text).
    QCOMPARE(ed.language()->id, QStringLiteral("text"));
    QVERIFY(!ed.isReadOnly()); // still editable
}

void TstEncoding::longLineDegradedMode()
{
    QByteArray minified = "{\"a\":\"";
    minified += QByteArray(200000, 'x');
    minified += "\"}\n";
    const QString path = writeFile(minified, QStringLiteral("min.json"));
    EditorWidget ed;
    QVERIFY(ed.loadFile(path));
    QVERIFY(ed.isLargeFileMode());
    QCOMPARE(ed.language()->id, QStringLiteral("text"));
}

void TstEncoding::mixedEndingsKeptOnSave_data()
{
    QTest::addColumn<QByteArray>("bytes");
    QTest::addColumn<int>("line");
    QTest::addColumn<int>("column");
    QTest::addColumn<QString>("text");
    QTest::addColumn<QByteArray>("expected");

    QTest::newRow("one char in line 1")
        << QByteArray("one\ntwo\r\nthree\nfour\n") << 0 << -1 << "1"
        << QByteArray("one1\ntwo\r\nthree\nfour\n");
    QTest::newRow("edit at the start")
        << kMixed << 0 << 0 << "X" << QByteArray("Xone\ntwo\r\nthree\r\nfour\nfive\nsix\n");
    QTest::newRow("edit in the middle")
        << kMixed << 3 << 2 << "X" << QByteArray("one\ntwo\r\nthree\r\nfoXur\nfive\nsix\n");
    QTest::newRow("edit at the end")
        << kMixed << 5 << -1 << "X" << QByteArray("one\ntwo\r\nthree\r\nfour\nfive\nsixX\n");
    QTest::newRow("edited CRLF line takes the most frequent ending")
        << kMixed << 2 << -1 << "!" << QByteArray("one\ntwo\r\nthree!\nfour\nfive\nsix\n");
    QTest::newRow("new line after a CRLF line")
        << kMixed << 1 << -1 << "\nnew"
        << QByteArray("one\ntwo\r\nnew\nthree\r\nfour\nfive\nsix\n");
    QTest::newRow("line break before a CRLF line")
        << kMixed << 2 << 0 << "\n" << QByteArray("one\ntwo\r\n\nthree\r\nfour\nfive\nsix\n");
    QTest::newRow("lone CR kept")
        << QByteArray("a\rb\nc\r\nd\n") << 3 << -1 << "X" << QByteArray("a\rb\nc\r\ndX\n");
    QTest::newRow("new line gets CRLF when it is the most frequent")
        << QByteArray("a\r\nb\r\nc\n") << 0 << -1 << "\nnew"
        << QByteArray("a\r\nnew\r\nb\r\nc\n");
    QTest::newRow("last line without a line break gets one")
        << QByteArray("a\nb\r\nc\nd") << 3 << -1 << "\ne" << QByteArray("a\nb\r\nc\nd\ne");
}

void TstEncoding::mixedEndingsKeptOnSave()
{
    QFETCH(QByteArray, bytes);
    QFETCH(int, line);
    QFETCH(int, column);
    QFETCH(QString, text);
    QFETCH(QByteArray, expected);
    const QString path = writeFile(bytes, QStringLiteral("mixed.txt"));
    EditorWidget ed;
    QVERIFY(ed.loadFile(path));
    insertAt(ed, line, column, text);
    QVERIFY(ed.saveFile());
    QCOMPARE(readFile(path), expected);
}

void TstEncoding::mixedEditsFarApart()
{
    const QString path = writeFile(kMixed, QStringLiteral("apart.txt"));
    EditorWidget ed;
    QVERIFY(ed.loadFile(path));
    insertAt(ed, 0, 0, QStringLiteral("X"));
    insertAt(ed, 5, -1, QStringLiteral("\nseven"));
    QVERIFY(ed.saveFile());
    QCOMPARE(readFile(path), QByteArray("Xone\ntwo\r\nthree\r\nfour\nfive\nsix\nseven\n"));

    // The endings of the saved file count for the next save.
    insertAt(ed, 2, -1, QStringLiteral("!"));
    QVERIFY(ed.saveFile());
    QCOMPARE(readFile(path), QByteArray("Xone\ntwo\r\nthree!\nfour\nfive\nsix\nseven\n"));
}

void TstEncoding::mixedDeleteLine()
{
    const QString path = writeFile(kMixed, QStringLiteral("delete.txt"));
    EditorWidget ed;
    QVERIFY(ed.loadFile(path));
    removeLine(ed, 1); // "two", a CRLF line
    removeLine(ed, 2); // "four", after the other CRLF line
    QVERIFY(ed.saveFile());
    QCOMPARE(readFile(path), QByteArray("one\nthree\r\nfive\nsix\n"));
}

void TstEncoding::mixedUndoBeforeSave()
{
    const QString path = writeFile(kMixed, QStringLiteral("undo.txt"));
    EditorWidget ed;
    QVERIFY(ed.loadFile(path));
    removeLine(ed, 1);
    insertAt(ed, 0, -1, QStringLiteral("\nnew"));
    ed.undo();
    ed.undo();
    QCOMPARE(ed.exactText(), QStringLiteral("one\ntwo\nthree\nfour\nfive\nsix\n"));
    QVERIFY(ed.saveFile());
    QCOMPARE(readFile(path), kMixed);
}

void TstEncoding::pureEndingsUnchanged_data()
{
    QTest::addColumn<QByteArray>("bytes");
    QTest::addColumn<bool>("crlf");
    QTest::addColumn<QByteArray>("expected");
    QTest::newRow("pure LF") << QByteArray("a\nb\n") << false << QByteArray("a\nnew\nb\n");
    QTest::newRow("pure CRLF") << QByteArray("a\r\nb\r\n") << true
                               << QByteArray("a\r\nnew\r\nb\r\n");
}

void TstEncoding::pureEndingsUnchanged()
{
    QFETCH(QByteArray, bytes);
    QFETCH(bool, crlf);
    QFETCH(QByteArray, expected);
    const QString path = writeFile(bytes, QStringLiteral("pure.txt"));
    EditorWidget ed;
    QVERIFY(ed.loadFile(path));
    QVERIFY(!ed.mixedLineEndings());
    QCOMPARE(ed.crlfLineEndings(), crlf);
    insertAt(ed, 0, -1, QStringLiteral("\nnew"));
    QVERIFY(ed.saveFile());
    QCOMPARE(readFile(path), expected);
    QVERIFY(!ed.mixedLineEndings());
}

void TstEncoding::choiceConvertsAllLines_data()
{
    QTest::addColumn<bool>("crlf");
    QTest::addColumn<QByteArray>("expected");
    QTest::newRow("LF") << false << QByteArray("a\nb\nc\nd\n");
    QTest::newRow("CRLF") << true << QByteArray("a\r\nb\r\nc\r\nd\r\n");
}

void TstEncoding::choiceConvertsAllLines()
{
    QFETCH(bool, crlf);
    QFETCH(QByteArray, expected);
    // CRLF is the most frequent, so choosing CRLF changes the kind of no ending.
    const QString path = writeFile("a\rb\r\nc\r\nd\n", QStringLiteral("convert.txt"));
    EditorWidget ed;
    QVERIFY(ed.loadFile(path));
    QVERIFY(ed.mixedLineEndings());
    QSignalSpy lineEnding(&ed, &EditorWidget::lineEndingChanged);
    ed.setCrlfLineEndings(crlf);
    QVERIFY(!ed.mixedLineEndings());
    QCOMPARE(ed.crlfLineEndings(), crlf);
    QCOMPARE(lineEnding.size(), 1);
    QVERIFY(ed.saveFile());
    QCOMPARE(readFile(path), expected);
    QVERIFY(!ed.mixedLineEndings());
}

void TstEncoding::mixedStateFollowsSaveAndReload()
{
    const QString path = writeFile("a\nb\r\nc\n", QStringLiteral("state.txt"));
    EditorWidget ed;
    QVERIFY(ed.loadFile(path));
    QVERIFY(ed.mixedLineEndings());
    QVERIFY(!ed.crlfLineEndings());
    QSignalSpy lineEnding(&ed, &EditorWidget::lineEndingChanged);

    // The only CRLF line changes, so the saved file has LF only.
    insertAt(ed, 1, -1, QStringLiteral("!"));
    QVERIFY(ed.saveFile());
    QCOMPARE(readFile(path), QByteArray("a\nb!\nc\n"));
    QVERIFY(!ed.mixedLineEndings());
    QCOMPARE(lineEnding.size(), 1);

    // A reload takes the endings of the file on disk.
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("x\r\ny\nz\r\n");
    file.close();
    ed.reloadFromDisk();
    QVERIFY(ed.mixedLineEndings());
    QVERIFY(ed.crlfLineEndings()); // the most frequent
    QCOMPARE(lineEnding.size(), 2);
    insertAt(ed, 1, -1, QStringLiteral("!"));
    QVERIFY(ed.saveFile());
    QCOMPARE(readFile(path), QByteArray("x\r\ny!\r\nz\r\n"));
}

void TstEncoding::statusBarShowsMixed()
{
    QDir(m_dir.path()).mkdir(QStringLiteral("window"));
    const QString path = writeFile(kMixed, QStringLiteral("window/mixed.txt"));
    const QString pure = writeFile("a\r\n", QStringLiteral("window/pure.txt"));
    MainWindow window;
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto *button = window.findChild<QToolButton *>(QStringLiteral("statusEolButton"));
    QVERIFY(button);

    window.openFile(pure);
    QCOMPARE(button->text(), QStringLiteral("CRLF"));
    window.openFile(path);
    QCOMPARE(button->text(), QStringLiteral("Mixed"));

    EditorWidget *editor = nullptr;
    for (EditorWidget *candidate : window.findChildren<EditorWidget *>()) {
        if (QFileInfo(candidate->filePath()) == QFileInfo(path))
            editor = candidate;
    }
    QVERIFY(editor);
    QVERIFY(!editor->document()->isModified());
    QAction *lf = nullptr;
    for (QAction *action : button->menu()->actions()) {
        if (action->text() == QStringLiteral("LF"))
            lf = action;
    }
    QVERIFY(lf);
    // LF is already the most frequent ending; the choice still converts.
    lf->trigger();
    QCOMPARE(button->text(), QStringLiteral("LF"));
    QVERIFY(editor->document()->isModified());
    QVERIFY(editor->saveFile());
    QCOMPARE(readFile(path), QByteArray("one\ntwo\nthree\nfour\nfive\nsix\n"));
}

QTEST_MAIN(TstEncoding)
#include "tst_encoding.moc"
