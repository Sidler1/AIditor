// The project file index behind a file-open palette: it lists the files of a
// project off the GUI thread, without .git and the excluded folders, up to a
// cap; a cancelled or superseded listing reports nothing. The ranking puts
// name-prefix hits first and recent files first on ties, and "name:42" parses
// into a name and a line.
#include <QtTest>

#include <QDir>
#include <QFile>
#include <QSettings>
#include <QTemporaryDir>

#include <atomic>

#include "app/FindInFilesDock.h"
#include "app/ProjectFileIndex.h"

namespace {

void put(const QTemporaryDir &dir, const QString &rel)
{
    const QString path = dir.filePath(rel);
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write("x\n");
}

// A project with hidden files, generated folders, a .git folder, a .git file
// (as in a worktree), a file named like an excluded folder and a symlink to
// its own root, which a walk that follows it would never leave.
void makeProject(const QTemporaryDir &dir)
{
    put(dir, QStringLiteral("README.md"));
    put(dir, QStringLiteral(".env"));
    put(dir, QStringLiteral(".hidden/conf"));
    put(dir, QStringLiteral("src/main.cpp"));
    put(dir, QStringLiteral("src/node_modules/x.js"));
    put(dir, QStringLiteral("build/out.o"));
    put(dir, QStringLiteral("scripts/build"));
    put(dir, QStringLiteral(".git/config"));
    put(dir, QStringLiteral("sub/.git"));
    put(dir, QStringLiteral("sub/a.txt"));
    QVERIFY(QFile::link(dir.path(), dir.filePath(QStringLiteral("loop"))));
}

// What makeProject lists with build and node_modules left out: the files of a
// folder in UTF-16 order, then its subfolders in that order.
const QStringList kProjectFiles{
    QStringLiteral(".env"),         QStringLiteral("README.md"), QStringLiteral(".hidden/conf"),
    QStringLiteral("scripts/build"), QStringLiteral("src/main.cpp"), QStringLiteral("sub/a.txt"),
};

const QStringList kExcluded{QStringLiteral("build"), QStringLiteral("node_modules")};

} // namespace

class TstProjectFileIndex : public QObject
{
    Q_OBJECT

    QTemporaryDir m_environment;

private slots:
    void initTestCase()
    {
        // Neither read nor change the settings of the user.
        QVERIFY(m_environment.isValid());
        qputenv("XDG_CONFIG_HOME", QFile::encodeName(m_environment.path()));
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_environment.path());
        QCoreApplication::setOrganizationName(QStringLiteral("AIditorTest"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_projectfileindex"));
    }

    void listSkipsGitExcludedFoldersAndFolderLinks()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        makeProject(dir);
        const ProjectFileIndex::Listing listing =
            ProjectFileIndex::list(dir.path(), kExcluded, ProjectFileIndex::kDefaultCap);
        QCOMPARE(listing.files, kProjectFiles);
        QVERIFY(!listing.capped);
        QVERIFY(!listing.cancelled);
    }

    void startListsOffTheCallingThread()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        makeProject(dir);
        ProjectFileIndex index;
        QSignalSpy finished(&index, &ProjectFileIndex::finished);
        index.start(dir.path(), kExcluded);
        // start() returns before the listing is taken over: that happens in
        // this thread's event loop once the worker is done.
        QVERIFY(index.isRunning());
        QVERIFY(!index.isReady());
        QVERIFY(index.files().isEmpty());
        QVERIFY(finished.wait(10000));
        QCOMPARE(finished.count(), 1);
        QVERIFY(!index.isRunning());
        QVERIFY(index.isReady());
        QCOMPARE(index.root(), dir.path());
        QCOMPARE(index.files(), kProjectFiles);
        QVERIFY(!index.isCapped());
    }

    void excludedFoldersAreSharedWithTheSearch()
    {
        ProjectFileIndex::setExcludedFolders({QStringLiteral("gen, out"), QStringLiteral("gen")});
        QCOMPARE(FindInFilesDock::excludedFolders(),
                 QStringList({QStringLiteral("gen"), QStringLiteral("out")}));
        FindInFilesDock::setExcludedFolders({QStringLiteral("vendor")});
        QCOMPARE(ProjectFileIndex::excludedFolders(), QStringList{QStringLiteral("vendor")});
        QSettings().remove(QStringLiteral("search/excludeFolders"));
        QCOMPARE(ProjectFileIndex::excludedFolders(), FindInFilesDock::excludedFolders());
        QVERIFY(ProjectFileIndex::excludedFolders().contains(QStringLiteral("node_modules")));
    }

    void capStopsTheListing()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        for (const char *name : {"a", "b", "c", "d", "e"})
            put(dir, QString::fromLatin1(name));

        const ProjectFileIndex::Listing atCap = ProjectFileIndex::list(dir.path(), {}, 5);
        QCOMPARE(atCap.files.size(), 5);
        QVERIFY(!atCap.capped); // exactly as many files as the cap: nothing left out

        const ProjectFileIndex::Listing over = ProjectFileIndex::list(dir.path(), {}, 3);
        QCOMPARE(over.files,
                 QStringList({QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")}));
        QVERIFY(over.capped);

        ProjectFileIndex index;
        QSignalSpy finished(&index, &ProjectFileIndex::finished);
        index.start(dir.path(), {}, 2);
        QVERIFY(finished.wait(10000));
        QCOMPARE(index.files().size(), 2);
        QVERIFY(index.isCapped());
    }

    void cancelledListStopsAtOnce()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        makeProject(dir);
        std::atomic_bool cancelled{true};
        const ProjectFileIndex::Listing listing =
            ProjectFileIndex::list(dir.path(), kExcluded, ProjectFileIndex::kDefaultCap, &cancelled);
        QVERIFY(listing.cancelled);
        QVERIFY(listing.files.isEmpty());
    }

    void cancelledListingReportsNothing()
    {
        QTemporaryDir big;
        QVERIFY(big.isValid());
        for (int i = 0; i < 300; ++i)
            put(big, QStringLiteral("d%1/f.txt").arg(i));
        QTemporaryDir small;
        QVERIFY(small.isValid());
        put(small, QStringLiteral("only.txt"));

        ProjectFileIndex index;
        QSignalSpy finished(&index, &ProjectFileIndex::finished);
        index.start(big.path(), {});
        index.cancel();
        QVERIFY(!index.isRunning());
        // Whenever the cancelled thread ends, only the second listing is reported.
        index.start(small.path(), {});
        QVERIFY(finished.wait(10000));
        QCOMPARE(finished.count(), 1);
        QCOMPARE(index.root(), small.path());
        QCOMPARE(index.files(), QStringList{QStringLiteral("only.txt")});

        // A start() supersedes the running listing the same way.
        index.start(big.path(), {});
        index.start(small.path(), {});
        QVERIFY(finished.wait(10000));
        QCOMPARE(finished.count(), 2);
        QCOMPARE(index.files(), QStringList{QStringLiteral("only.txt")});
        QCoreApplication::processEvents(); // a late end of the big listing changes nothing
        QCOMPARE(finished.count(), 2);
    }

    void destroyedWhileListing()
    {
        QTemporaryDir big;
        QVERIFY(big.isValid());
        for (int i = 0; i < 300; ++i)
            put(big, QStringLiteral("d%1/f.txt").arg(i));
        auto *index = new ProjectFileIndex;
        int reported = 0;
        connect(index, &ProjectFileIndex::finished, this, [&reported] { ++reported; });
        index->start(big.path(), {});
        delete index; // cancels and waits: no thread outlives it
        QCoreApplication::processEvents();
        QCOMPARE(reported, 0);
    }

    void rank_data()
    {
        QTest::addColumn<QString>("query");
        QTest::addColumn<QStringList>("recent");
        QTest::addColumn<QStringList>("expected");

        // Name prefix (shorter path first), name substring, path substring,
        // name fuzzy, path fuzzy; notes.txt does not match.
        const QStringList byKind{
            QStringLiteral("src/main.cpp"),       QStringLiteral("docs/main-guide.md"),
            QStringLiteral("src/app/MainWindow.cpp"), QStringLiteral("src/domain/maintenance.txt"),
            QStringLiteral("tests/tst_main.cpp"), QStringLiteral("main/readme.md"),
            QStringLiteral("lib/mxaxixn.h"),      QStringLiteral("m/a/i/n.txt"),
        };
        QTest::newRow("kinds") << QStringLiteral("main") << QStringList() << byKind;
        QTest::newRow("ignores case") << QStringLiteral("MAIN") << QStringList() << byKind;
        QTest::newRow("recent first within a kind")
            << QStringLiteral("main")
            << QStringList{QStringLiteral("src/domain/maintenance.txt"),
                           QStringLiteral("tests/tst_main.cpp")}
            << QStringList{
                   QStringLiteral("src/domain/maintenance.txt"), QStringLiteral("src/main.cpp"),
                   QStringLiteral("docs/main-guide.md"), QStringLiteral("src/app/MainWindow.cpp"),
                   QStringLiteral("tests/tst_main.cpp"), QStringLiteral("main/readme.md"),
                   QStringLiteral("lib/mxaxixn.h"), QStringLiteral("m/a/i/n.txt"),
               };
        QTest::newRow("path with folder")
            << QStringLiteral("app/main") << QStringList()
            << QStringList{QStringLiteral("src/app/MainWindow.cpp")};
        QTest::newRow("no match") << QStringLiteral("zzz") << QStringList() << QStringList();
        QTest::newRow("empty: recent first, then shorter paths")
            << QString()
            << QStringList{QStringLiteral("lib/mxaxixn.h"), QStringLiteral("gone.txt"),
                           QStringLiteral("src/main.cpp"), QStringLiteral("lib/mxaxixn.h")}
            << QStringList{
                   QStringLiteral("lib/mxaxixn.h"), QStringLiteral("src/main.cpp"),
                   QStringLiteral("notes.txt"), QStringLiteral("m/a/i/n.txt"),
                   QStringLiteral("main/readme.md"), QStringLiteral("docs/main-guide.md"),
                   QStringLiteral("tests/tst_main.cpp"), QStringLiteral("src/app/MainWindow.cpp"),
                   QStringLiteral("src/domain/maintenance.txt"),
               };
    }

    void rank()
    {
        QFETCH(QString, query);
        QFETCH(QStringList, recent);
        QFETCH(QStringList, expected);
        // Listed in an order unlike the expected one, so the ranking must sort.
        const QStringList files{
            QStringLiteral("notes.txt"),          QStringLiteral("m/a/i/n.txt"),
            QStringLiteral("lib/mxaxixn.h"),      QStringLiteral("main/readme.md"),
            QStringLiteral("tests/tst_main.cpp"), QStringLiteral("src/domain/maintenance.txt"),
            QStringLiteral("src/app/MainWindow.cpp"), QStringLiteral("docs/main-guide.md"),
            QStringLiteral("src/main.cpp"),
        };
        QCOMPARE(ProjectFileIndex::rank(files, query, recent), expected);
    }

    void rankLimit()
    {
        const QStringList files{QStringLiteral("b/main.cpp"), QStringLiteral("main.cpp"),
                                QStringLiteral("x/y/main.h")};
        QCOMPARE(ProjectFileIndex::rank(files, QStringLiteral("main"), {}, 2),
                 QStringList({QStringLiteral("main.cpp"), QStringLiteral("b/main.cpp")}));
        QCOMPARE(ProjectFileIndex::rank(files, QStringLiteral("main"), {}, 0), QStringList());
    }

    void parseQuery_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("name");
        QTest::addColumn<int>("line");

        QTest::newRow("name and line") << "main.cpp:42" << "main.cpp" << 42;
        QTest::newRow("name only") << "main.cpp" << "main.cpp" << 0;
        QTest::newRow("spaces") << "  main.cpp:7  " << "main.cpp" << 7;
        QTest::newRow("line being typed") << "main.cpp:" << "main.cpp" << 0;
        QTest::newRow("not a number") << "main.cpp:abc" << "main.cpp:abc" << 0;
        QTest::newRow("colon in the name") << "src/a:b.txt:12" << "src/a:b.txt" << 12;
        QTest::newRow("line only") << ":15" << "" << 15;
        QTest::newRow("line 0") << "main.cpp:0" << "main.cpp" << 0;
        QTest::newRow("negative") << "main.cpp:-3" << "main.cpp:-3" << 0;
        QTest::newRow("too large") << "main.cpp:99999999999" << "main.cpp" << 0;
        QTest::newRow("non-ASCII digits")
            << QStringLiteral("main.cpp:٤٢") << QStringLiteral("main.cpp:٤٢")
            << 0;
        QTest::newRow("empty") << "" << "" << 0;
    }

    void parseQuery()
    {
        QFETCH(QString, text);
        QFETCH(QString, name);
        QFETCH(int, line);
        const ProjectFileIndex::Query query = ProjectFileIndex::parseQuery(text);
        QCOMPARE(query.name, name);
        QCOMPARE(query.line, line);
    }
};

QTEST_MAIN(TstProjectFileIndex)
#include "tst_projectfileindex.moc"
