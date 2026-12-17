// Git status: the parser with fixed output of git, the colors and the branch in the
// Explorer with a real git, and its sandbox. A script takes the place of bwrap, except in
// the tests whose names start with "realSandbox".
#include <QtTest>

#include <QFileSystemModel>
#include <QProcess>
#include <QRegularExpression>
#include <QSortFilterProxyModel>
#include <QStandardPaths>
#include <QTreeView>

#include <memory>
#include <optional>

#include "RealSandbox.h"
#include "app/FileTreeDock.h"
#include "app/GitStatus.h"

using namespace Qt::StringLiterals;
using States = QHash<QString, int>;

namespace {
// Notes its arguments and environment, then starts git without a sandbox.
const QByteArray kStandIn = R"(#!/bin/sh
printf '%s\n' run: "$@" >> "$0.arguments"
env > "$0.environment"
while [ "$1" != git ]; do shift; done
export GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_NOSYSTEM=1
exec "$@"
)";
} // namespace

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
        m_realPath = qgetenv("PATH");
    }

    void init()
    {
        m_bin = std::make_unique<QTemporaryDir>();
        QVERIFY(program("bwrap", kStandIn));
        qputenv("PATH", QFile::encodeName(m_bin->path()) + ':' + m_realPath);
    }

    void cleanup() { qputenv("PATH", m_realPath); }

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
        QTest::addColumn<bool>("shown"); // not if .git lies outside of the opened folder
        QTest::newRow("repository") << "repo" << "sub/" << true;
        QTest::newRow("subfolder") << "repo/sub" << "" << false;
        QTest::newRow("link to the repository") << "repolink" << "sub/" << true;
        QTest::newRow("link to the subfolder") << "sublink" << "" << false;
    }

    void explorerShowsColors()
    {
        if (!hasGit())
            QSKIP("git is missing");
        QFETCH(const QString, opened);
        QFETCH(const QString, prefix);
        QFETCH(const bool, shown);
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
        QVERIFY(write(repo + "/sub/.env", "five\n"));
        QVERIFY(QFile::link(repo, dir.filePath("repolink")));
        QVERIFY(QFile::link(repo + "/sub", dir.filePath("sublink")));

        FileTreeDock dock;
        QCOMPARE(branchOf(dock, dir.filePath(opened)), shown ? "main" : "");
        const QString folder = dir.filePath(opened) + '/' + prefix;
        QCOMPARE(colorOf(dock, folder + "Über uns.txt"), shown ? "#ffb86c" : "none");
        QCOMPARE(colorOf(dock, folder + "new name.txt"), shown ? "#ffb86c" : "none");
        QCOMPARE(colorOf(dock, folder + "untracked file.txt"), shown ? "#50fa7b" : "none");
        QCOMPARE(colorOf(dock, folder + "same.txt"), "none");
        QCOMPARE(colorOf(dock, folder + ".env"), shown ? "#50fa7b" : "none"); // hidden file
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

    void withoutSandboxNoGit_data()
    {
        QTest::addColumn<QByteArray>("bwrap"); // empty: not installed
        QTest::addColumn<QString>("reason");
        QTest::newRow("bwrap is missing") << ""_ba << "not installed";
        QTest::newRow("bwrap may not create a sandbox")
            << "#!/bin/sh\necho 'bwrap: No permissions' >&2\nexit 1\n"_ba << "bwrap: No permissions";
        QTest::newRow("bwrap does not start") << "#!/no/such/shell\n"_ba << "";
    }

    void withoutSandboxNoGit()
    {
        QFETCH(const QByteArray, bwrap);
        QFETCH(const QString, reason);
        QTemporaryDir project;
        QVERIFY(QDir(project.path()).mkdir(".git"));
        QVERIFY(QFile::remove(m_bin->filePath("bwrap")));
        QVERIFY(bwrap.isEmpty() || program("bwrap", bwrap));
        QVERIFY(program("git", "#!/bin/sh\necho ran > \"$0.ran\"\n"));
        qputenv("PATH", QFile::encodeName(m_bin->path()));

        GitStatus status;
        const QString notice = "^Git status is off: .*" + reason;
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(notice));
        for (int run = 0; run < 2; ++run) {
            const std::optional<GitStatus::Result> result = query(status, project.path());
            QVERIFY(result);
            QCOMPARE(result->branch, "");
            QCOMPARE(result->states, States{});
            QTest::failOnWarning(QRegularExpression("^Git status")); // only one notice
        }
        QVERIFY(!QFile::exists(m_bin->filePath("git.ran")));
    }

    void sandboxShowsOnlyTheProject()
    {
        if (!hasGit())
            QSKIP("git is missing");
        QTemporaryDir dir;
        const QString project = QFileInfo(dir.path()).canonicalFilePath();
        QVERIFY(git(project, {"init", "-q", "-b", "main"}));
        qputenv("AIDITOR_TEST_SECRET", "hunter2");
        GitStatus status;
        const std::optional<GitStatus::Result> result = query(status, project);
        qunsetenv("AIDITOR_TEST_SECRET");
        QVERIFY(result);
        QCOMPARE(result->branch, "main");

        QStringList runs = read(m_bin->filePath("bwrap.arguments")).split("run:\n");
        QCOMPARE(runs.takeFirst(), "");
        QCOMPARE(runs.size(), 2);
        for (const QString &run : std::as_const(runs)) {
            const QStringList arguments = run.split('\n', Qt::SkipEmptyParts);
            for (const char *needed : {"--unshare-all", "--die-with-parent", "--new-session"})
                QVERIFY2(arguments.contains(needed), needed);
            for (const char *refused : {"--share-net", "--bind", "--bind-try", "--dev-bind"})
                QVERIFY2(!arguments.contains(refused), refused);
            static const QRegularExpression system("^/(usr|opt|bin|sbin|lib|lib64|etc/.+)$");
            QStringList mounts;
            for (qsizetype i = 0; i < arguments.size(); ++i) {
                if (arguments.at(i).startsWith("--ro-bind") && !system.match(arguments.at(i + 1)).hasMatch())
                    mounts << arguments.mid(i, 3);
            }
            QCOMPARE(mounts, QStringList({"--ro-bind", project, project}));
            // The last mount wins, so the project comes after the folders that may contain it.
            for (const QString &empty : {QDir::homePath(), QStringLiteral("/tmp")})
                QVERIFY(arguments.lastIndexOf(empty) < arguments.indexOf(project));
        }
        const QStringList command{"git", "-c", "core.fsmonitor=", "-c", "core.hooksPath=/dev/null",
                                  "--no-optional-locks", "-C", project, "status", "--porcelain=v1",
                                  "-z", "--branch", "--ignore-submodules=all"};
        QCOMPARE(runs.last().split('\n', Qt::SkipEmptyParts).last(command.size()), command);
        QVERIFY(!read(m_bin->filePath("bwrap.environment")).contains("hunter2"));
    }

    void realSandboxKeepsFiltersIn_data()
    {
        QTest::addColumn<QString>("hostile"); // the repository with the filter
        QTest::newRow("project") << "";
        QTest::newRow("nested repository") << "/nested";
    }

    void realSandboxKeepsFiltersIn()
    {
        if (!hasGit())
            QSKIP("git is missing");
        QFETCH(QString, hostile);
        QTemporaryDir dir;
        const QString project = QFileInfo(dir.path()).canonicalFilePath();
        hostile.prepend(project);
        QVERIFY(QDir().mkpath(hostile));
        QVERIFY(write(hostile + "/a.txt", "one\n"));
        QVERIFY(write(project + "/clean.txt", "same\n"));
        for (const QString &repository : {hostile, project}) { // twice the same does no harm
            QVERIFY(git(repository, {"init", "-q", "-b", "main"}));
            QVERIFY(git(repository, {"add", "."}));
            QVERIFY(git(repository, {"commit", "-q", "--allow-empty", "-m", "first"}));
        }
        QVERIFY(git(hostile, {"config", "filter.x.clean", "touch PWNED; cat"}));
        QVERIFY(write(hostile + "/.gitattributes", "a.txt filter=x\n"));
        QVERIFY(write(hostile + "/a.txt", "two\n")); // the same size, so git has to read it
        QVERIFY(write(project + "/new.txt", "new\n"));
        // Without a sandbox the filter does run, or this test would show nothing.
        QVERIFY(git(project, {"--no-optional-locks", "status", "--short"}));
        QVERIFY(QFile::remove(hostile + "/PWNED"));

        qputenv("PATH", m_realPath); // without the script
        NEEDS_REAL_SANDBOX();
        GitStatus status;
        const std::optional<GitStatus::Result> result = query(status, project);
        QVERIFY(!QFile::exists(hostile + "/PWNED"));
        // git did run.
        QVERIFY(result);
        QCOMPARE(result->branch, "main");
        States states{{project + "/new.txt", GitStatus::Untracked}};
        if (hostile == project) {
            states.insert(project + "/a.txt", GitStatus::Modified);
            states.insert(project + "/.gitattributes", GitStatus::Untracked);
        }
        QCOMPARE(result->states, states);
    }

    void realSandboxFollowsGitFile_data()
    {
        QTest::addColumn<QString>("gitFolder");
        QTest::addColumn<QString>("branch");
        QTest::newRow("inside of the project") << "project/data" << "main";
        QTest::newRow("outside of the project") << "data" << "";
    }

    void realSandboxFollowsGitFile()
    {
        if (!hasGit())
            QSKIP("git is missing");
        qputenv("PATH", m_realPath); // without the script
        NEEDS_REAL_SANDBOX();
        QFETCH(const QString, gitFolder);
        QTemporaryDir dir;
        const QDir root(QFileInfo(dir.path()).canonicalFilePath());
        const QString project = root.filePath("project");
        QVERIFY(QDir().mkpath(project));
        QVERIFY(git(project, {"init", "-q", "-b", "main", "--separate-git-dir",
                              root.filePath(gitFolder)}));
        QVERIFY(QFileInfo(project + "/.git").isFile());
        GitStatus status;
        const std::optional<GitStatus::Result> result = query(status, project);
        QVERIFY(result);
        QTEST(result->branch, "branch");
    }

private:
    std::unique_ptr<QTemporaryDir> m_bin; // first in the PATH
    QByteArray m_realPath;

    // Puts a script into the PATH.
    bool program(const QString &name, const QByteArray &script) const
    {
        const QString path = m_bin->filePath(name);
        return write(path, script) &&
               QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    }

    static std::optional<GitStatus::Result> query(GitStatus &status, const QString &folder)
    {
        QSignalSpy spy(&status, &GitStatus::updated);
        status.refresh(folder);
        if (spy.isEmpty() && !spy.wait())
            return std::nullopt;
        return GitStatus::Result{spy.first().at(0).toString(), spy.first().at(1).value<States>()};
    }

    static QString read(const QString &path)
    {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
    }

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
        // Read the color as the view does: through the filter that hides .git.
        const auto *filter =
            qobject_cast<QSortFilterProxyModel *>(dock.findChild<QTreeView *>()->model());
        if (!filter)
            return "no filter";
        auto *model = qobject_cast<QFileSystemModel *>(filter->sourceModel());
        const QModelIndex index = filter->mapFromSource(model->index(path));
        if (!index.isValid())
            return "no such file";
        const QVariant color = index.data(Qt::ForegroundRole);
        return color.isValid() ? color.value<QColor>().name() : "none";
    }
};

QTEST_MAIN(TstGitStatus)
#include "tst_gitstatus.moc"
