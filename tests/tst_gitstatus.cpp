// Git status: the parser with fixed output of git, and the colors and the branch in the
// Explorer with a real git.
#include <QtTest>

#include <QFileSystemModel>
#include <QProcess>
#include <QStandardPaths>
#include <QTreeView>

#include "app/FileTreeDock.h"
#include "app/GitStatus.h"

using namespace Qt::StringLiterals;
using States = QHash<QString, int>;

class TstGitStatus : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        // The settings of the user must not change what git prints.
        qputenv("GIT_CONFIG_GLOBAL", "/dev/null");
        qputenv("GIT_CONFIG_NOSYSTEM", "1");
        for (const char *role : {"AUTHOR", "COMMITTER"}) {
            qputenv(QByteArray("GIT_") + role + "_NAME", "Test");
            qputenv(QByteArray("GIT_") + role + "_EMAIL", "test@example.org");
        }
    }

    void parse_data()
    {
        QTest::addColumn<QByteArray>("output");
        QTest::addColumn<QString>("branch");
        QTest::addColumn<States>("states");

        QTest::newRow("no output") << ""_ba << "" << States{};
        QTest::newRow("clean") << "## main\0"_ba << "main" << States{};
        QTest::newRow("each state")
            << "## main\0 M src/a.cpp\0M  b.cpp\0A  c.cpp\0AM d.cpp\0 D e.cpp\0?? f.cpp\0"_ba
            << "main"
            << States{{"/repo/src/a.cpp", GitStatus::Modified}, {"/repo/b.cpp", GitStatus::Modified},
                      {"/repo/c.cpp", GitStatus::Added},        {"/repo/d.cpp", GitStatus::Added},
                      {"/repo/e.cpp", GitStatus::Modified},     {"/repo/f.cpp", GitStatus::Untracked}};
        QTest::newRow("umlauts, spaces, quotes and arrows are literal")
            << "## main\0 M sub/\303\234ber uns.txt\0?? a \"b\".txt\0?? x -> y\0"_ba << "main"
            << States{{u"/repo/sub/\u00DCber uns.txt"_s, GitStatus::Modified},
                      {"/repo/a \"b\".txt", GitStatus::Untracked},
                      {"/repo/x -> y", GitStatus::Untracked}};
        // The old names look like records of their own on purpose.
        QTest::newRow("rename")
            << "## main\0R  new name.txt\0?? old.txt\0 M next.txt\0"_ba << "main"
            << States{{"/repo/new name.txt", GitStatus::Modified},
                      {"/repo/next.txt", GitStatus::Modified}};
        QTest::newRow("rename, not staged")
            << "## main\0 R new.txt\0?? old.txt\0?? next.txt\0"_ba << "main"
            << States{{"/repo/new.txt", GitStatus::Modified},
                      {"/repo/next.txt", GitStatus::Untracked}};
        QTest::newRow("copy")
            << "## main\0C  copy.txt\0?? source.txt\0A  next.txt\0"_ba << "main"
            << States{{"/repo/copy.txt", GitStatus::Modified}, {"/repo/next.txt", GitStatus::Added}};

        QTest::newRow("upstream") << "## main...origin/main\0"_ba << "main" << States{};
        QTest::newRow("ahead and behind")
            << "## feature/x.y...origin/feature/x.y [ahead 1, behind 2]\0"_ba << "feature/x.y"
            << States{};
        QTest::newRow("no commit") << "## No commits yet on main\0A  a.txt\0"_ba << "main"
                                   << States{{"/repo/a.txt", GitStatus::Added}};
        QTest::newRow("no commit, upstream")
            << "## No commits yet on main...origin/main [gone]\0"_ba << "main" << States{};
        QTest::newRow("branch named No") << "## No\0"_ba << "No" << States{};
        QTest::newRow("detached") << "## HEAD (no branch)\0"_ba << "HEAD (detached)" << States{};
    }

    void parse()
    {
        QFETCH(const QByteArray, output);
        const GitStatus::Result result = GitStatus::parse(output, "/repo");
        QTEST(result.branch, "branch");
        QTEST(result.states, "states");
    }

    void explorerShowsColors_data()
    {
        QTest::addColumn<QString>("opened");
        QTest::addColumn<QString>("prefix"); // of the files in "sub", seen from the opened folder
        QTest::newRow("repository") << "repo" << "sub/";
        QTest::newRow("subfolder") << "repo/sub" << "";
        QTest::newRow("link to the repository") << "repolink" << "sub/";
        QTest::newRow("link to the subfolder") << "sublink" << "";
    }

    void explorerShowsColors()
    {
        if (!hasGit())
            QSKIP("git is missing");
        QFETCH(const QString, opened);
        QFETCH(const QString, prefix);
        QTemporaryDir dir;
        const QString repo = dir.filePath("repo");
        QVERIFY(QDir().mkpath(repo + "/sub"));
        QVERIFY(write(repo + "/sub/Über uns.txt", "one\n"));
        QVERIFY(write(repo + "/sub/same.txt", "two\n"));
        QVERIFY(write(repo + "/old.txt", "three\n"));
        QVERIFY(git(repo, {"init", "-q", "-b", "main"}));
        QVERIFY(git(repo, {"add", "."}));
        QVERIFY(git(repo, {"commit", "-q", "-m", "first"}));
        QVERIFY(write(repo + "/sub/Über uns.txt", "changed\n"));
        QVERIFY(git(repo, {"mv", "old.txt", "sub/new name.txt"}));
        QVERIFY(write(repo + "/sub/untracked file.txt", "four\n"));
        QVERIFY(QFile::link(repo, dir.filePath("repolink")));
        QVERIFY(QFile::link(repo + "/sub", dir.filePath("sublink")));

        FileTreeDock dock;
        QCOMPARE(branchOf(dock, dir.filePath(opened)), "main");
        const QString folder = dir.filePath(opened) + '/' + prefix;
        QCOMPARE(colorOf(dock, folder + "Über uns.txt"), "#ffb86c");
        QCOMPARE(colorOf(dock, folder + "new name.txt"), "#ffb86c");
        QCOMPARE(colorOf(dock, folder + "untracked file.txt"), "#50fa7b");
        QCOMPARE(colorOf(dock, folder + "same.txt"), "none");
    }

    void branchIsReported()
    {
        if (!hasGit())
            QSKIP("git is missing");
        QTemporaryDir dir;
        FileTreeDock dock;
        QCOMPARE(branchOf(dock, dir.path()), ""); // not a repository

        QVERIFY(git(dir.path(), {"init", "-q", "-b", "feature/start"}));
        QCOMPARE(branchOf(dock, dir.path()), "feature/start");

        QVERIFY(git(dir.path(), {"commit", "-q", "--allow-empty", "-m", "first"}));
        QCOMPARE(branchOf(dock, dir.path()), "feature/start");

        QVERIFY(git(dir.path(), {"checkout", "-q", "--detach"}));
        QCOMPARE(branchOf(dock, dir.path()), "HEAD (detached)");
    }

private:
    static bool hasGit() { return !QStandardPaths::findExecutable("git").isEmpty(); }

    static bool git(const QString &folder, const QStringList &arguments)
    {
        return QProcess::execute("git", QStringList{"-C", folder} + arguments) == 0;
    }

    static bool write(const QString &path, const QByteArray &text)
    {
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(text) == text.size();
    }

    // Opens the folder and returns the branch for the status bar.
    static QString branchOf(FileTreeDock &dock, const QString &folder)
    {
        QSignalSpy spy(&dock, &FileTreeDock::branchChanged);
        dock.setRootPath(folder);
        if (spy.isEmpty() && !spy.wait())
            return "no answer";
        return spy.first().first().toString();
    }

    static QString colorOf(const FileTreeDock &dock, const QString &path)
    {
        const auto *model =
            qobject_cast<QFileSystemModel *>(dock.findChild<QTreeView *>()->model());
        const QModelIndex index = model->index(path);
        if (!index.isValid())
            return "no such file";
        const QVariant color = index.data(Qt::ForegroundRole);
        return color.isValid() ? color.value<QColor>().name() : "none";
    }
};

QTEST_MAIN(TstGitStatus)
#include "tst_gitstatus.moc"
