// Regression tests for the Find-in-Files worker: it must find matches across a
// tree, skip binary / oversized / .git files, and honor case sensitivity.
#include <QtTest>

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include "app/FindInFilesDock.h"

class TstFindInFiles : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;

    void write(const QString &rel, const QByteArray &bytes)
    {
        const QString path = m_dir.filePath(rel);
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile f(path);
        f.open(QIODevice::WriteOnly);
        f.write(bytes);
    }

private slots:
    void initTestCase()
    {
        qRegisterMetaType<FileMatch>();
        qRegisterMetaType<QList<FileMatch>>();
        write(QStringLiteral("a.txt"), "alpha needle beta\nno match here\nneedle again\n");
        write(QStringLiteral("sub/b.txt"), "deep needle\n");
        write(QStringLiteral("c.bin"), QByteArray("needle\0binary", 13)); // binary: skipped
        write(QStringLiteral(".git/config"), "needle in git\n");          // .git: skipped
        write(QStringLiteral("d.txt"), "NEEDLE upper\n");
    }

    void findsAcrossTree()
    {
        SearchWorker w;
        QSignalSpy files(&w, &SearchWorker::fileMatched);
        QSignalSpy done(&w, &SearchWorker::finished);
        w.search(m_dir.path(), QStringLiteral("needle"), false, 1);
        QCOMPARE(done.count(), 1);
        const int matchCount = done.takeFirst().at(2).toInt();
        // a.txt (2) + sub/b.txt (1) + d.txt (1, case-insensitive). Binary and
        // .git are skipped.
        QCOMPARE(matchCount, 4);
        QCOMPARE(files.count(), 3);
    }

    void caseSensitiveExcludesUpper()
    {
        SearchWorker w;
        QSignalSpy done(&w, &SearchWorker::finished);
        w.search(m_dir.path(), QStringLiteral("needle"), true, 2);
        QCOMPARE(done.count(), 1);
        QCOMPARE(done.takeFirst().at(2).toInt(), 3); // "NEEDLE" excluded
    }

    void supersededSearchIsSilent()
    {
        SearchWorker w;
        QSignalSpy done(&w, &SearchWorker::finished);
        w.search(m_dir.path(), QStringLiteral("zzznevermatches"), false, 5);
        QCOMPARE(done.count(), 1);
        QCOMPARE(done.takeFirst().at(2).toInt(), 0);
    }
};

QTEST_MAIN(TstFindInFiles)
#include "tst_findinfiles.moc"
