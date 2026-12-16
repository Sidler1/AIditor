// Regression tests for EditorWidget's encoding/line-ending handling: invalid
// UTF-8 must open read-only (never silently corrupted), a BOM and no-break
// spaces round-trip, and CRLF / lone-CR endings are detected/normalized.
#include <QtTest>

#include <QFile>
#include <QSettings>
#include <QTemporaryDir>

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
};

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

QTEST_MAIN(TstEncoding)
#include "tst_encoding.moc"
