// The shared fingerprint of a folder: it changes with the code and stays the same
// for what the ignore list leaves out.
#include <QtTest>

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include "ai/MemoryModes.h"
#include "core/Fingerprint.h"

namespace {

void write(const QString &path, const QByteArray &content)
{
    QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(content), content.size());
}

// A small plugin: two files, one in a subfolder.
void fill(const QString &root)
{
    write(root + QStringLiteral("/main.py"), "print('hi')\n");
    write(root + QStringLiteral("/lib/util.py"), "X = 1\n");
}

} // namespace

class TestFingerprint : public QObject {
    Q_OBJECT

private slots:
    void sameContentSameHash();
    void changeChangesHash_data();
    void changeChangesHash();
    void ignoredPathsKeepHash_data();
    void ignoredPathsKeepHash();
    void memoryModeIgnoresNothing();
    void missingFolderHasNone();
};

void TestFingerprint::sameContentSameHash()
{
    QTemporaryDir a;
    QTemporaryDir b;
    QVERIFY(a.isValid() && b.isValid());
    fill(a.path());
    fill(b.path());

    const QString hash = Fingerprint::ofFolder(a.path());
    QVERIFY(!hash.isEmpty());
    QCOMPARE(Fingerprint::ofFolder(a.path()), hash);
    QCOMPARE(Fingerprint::ofFolder(b.path()), hash);
}

void TestFingerprint::changeChangesHash_data()
{
    QTest::addColumn<QString>("change");
    QTest::newRow("changed file") << QStringLiteral("change");
    QTest::newRow("added file") << QStringLiteral("add");
    QTest::newRow("renamed file") << QStringLiteral("rename");
    QTest::newRow("removed file") << QStringLiteral("remove");
}

void TestFingerprint::changeChangesHash()
{
    QFETCH(QString, change);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    fill(dir.path());
    const QString before = Fingerprint::ofFolder(dir.path(), Fingerprint::generatedNames());
    QVERIFY(!before.isEmpty());

    const QString util = dir.path() + QStringLiteral("/lib/util.py");
    if (change == QLatin1String("change"))
        write(util, "X = 2\n"); // same size
    else if (change == QLatin1String("add"))
        write(dir.path() + QStringLiteral("/lib/extra.py"), "");
    else if (change == QLatin1String("rename"))
        QVERIFY(QFile::rename(util, dir.path() + QStringLiteral("/lib/tools.py")));
    else
        QVERIFY(QFile::remove(util));

    const QString after = Fingerprint::ofFolder(dir.path(), Fingerprint::generatedNames());
    QVERIFY(!after.isEmpty());
    QVERIFY(after != before);
}

void TestFingerprint::ignoredPathsKeepHash_data()
{
    QTest::addColumn<QString>("path");
    QTest::newRow("__pycache__") << QStringLiteral("__pycache__/main.cpython-312.pyc");
    QTest::newRow("nested __pycache__") << QStringLiteral("lib/__pycache__/util.cpython-312.pyc");
    QTest::newRow("*.pyc") << QStringLiteral("lib/util.pyc");
    QTest::newRow(".pytest_cache") << QStringLiteral(".pytest_cache/v/cache/lastfailed");
}

void TestFingerprint::ignoredPathsKeepHash()
{
    QFETCH(QString, path);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    fill(dir.path());
    const QString before = Fingerprint::ofFolder(dir.path(), Fingerprint::generatedNames());
    const QString beforeAll = Fingerprint::ofFolder(dir.path());

    write(dir.path() + QLatin1Char('/') + path, "generated");

    QCOMPARE(Fingerprint::ofFolder(dir.path(), Fingerprint::generatedNames()), before);
    // Without the list the same file counts.
    QVERIFY(Fingerprint::ofFolder(dir.path()) != beforeAll);
}

void TestFingerprint::memoryModeIgnoresNothing()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    fill(dir.path());
    const QString before = MemoryModes::fingerprint(dir.path());
    QCOMPARE(before, Fingerprint::ofFolder(dir.path()));

    write(dir.path() + QStringLiteral("/__pycache__/main.cpython-312.pyc"), "generated");
    QVERIFY(MemoryModes::fingerprint(dir.path()) != before);
}

void TestFingerprint::missingFolderHasNone()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QVERIFY(Fingerprint::ofFolder(dir.path() + QStringLiteral("/missing")).isEmpty());
}

QTEST_GUILESS_MAIN(TestFingerprint)
#include "tst_fingerprint.moc"
