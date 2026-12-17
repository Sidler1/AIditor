// Regression tests for the Find-in-Files worker: it must find matches across a
// tree, skip binary / oversized / .git files, and honor case sensitivity. It
// leaves out excluded folders without entering them, in a sorted order, and
// the panel and the settings dialog can change that.
#include <QtTest>

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>
#include <QTemporaryDir>
#include <QTreeWidget>

#include "app/FindInFilesDock.h"
#include "app/SettingsDialog.h"

namespace {

void put(const QTemporaryDir &dir, const QString &rel, const QByteArray &bytes = "needle\n")
{
    const QString path = dir.filePath(rel);
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(bytes);
}

QString number(int i)
{
    return QStringLiteral("%1").arg(i, 2, 10, QLatin1Char('0'));
}

// A project whose one real hit is src/main.cpp, next to 60 generated files in
// each of build/ and node_modules/, a nested node_modules and a .git folder.
void makeProject(const QTemporaryDir &dir)
{
    put(dir, QStringLiteral("src/main.cpp"), "int main() { return needle; }\n");
    for (int i = 0; i < 60; ++i) {
        put(dir, QStringLiteral("build/out_%1.txt").arg(number(i)));
        put(dir, QStringLiteral("node_modules/mod_%1.js").arg(number(i)));
    }
    put(dir, QStringLiteral("src/node_modules/deep.js"));
    put(dir, QStringLiteral(".git/config"));
}

const QStringList kDefaults{
    QStringLiteral("node_modules"), QStringLiteral("build"), QStringLiteral("dist"),
    QStringLiteral("target"),       QStringLiteral(".venv"), QStringLiteral("__pycache__"),
};

QStringList matchedPaths(const QSignalSpy &files, const QString &root)
{
    QStringList paths;
    for (const QList<QVariant> &args : files)
        paths << QDir(root).relativeFilePath(args.at(1).toString());
    return paths;
}

} // namespace

class TstFindInFiles : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    QTemporaryDir m_environment;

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
        // Neither read nor change the settings of the user.
        QVERIFY(m_environment.isValid());
        qputenv("XDG_CONFIG_HOME", QFile::encodeName(m_environment.path()));
        qputenv("XDG_DATA_HOME", QFile::encodeName(m_environment.path()));
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_environment.path());
        QCoreApplication::setOrganizationName(QStringLiteral("AIditorTest"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_findinfiles"));

        qRegisterMetaType<FileMatch>();
        qRegisterMetaType<QList<FileMatch>>();
        write(QStringLiteral("a.txt"), "alpha needle beta\nno match here\nneedle again\n");
        write(QStringLiteral("sub/b.txt"), "deep needle\n");
        write(QStringLiteral("c.bin"), QByteArray("needle\0binary", 13)); // binary: skipped
        write(QStringLiteral(".git/config"), "needle in git\n");          // .git: skipped
        write(QStringLiteral("d.txt"), "NEEDLE upper\n");
    }

    void init()
    {
        QSettings().clear();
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

    void defaultExcludedFolders()
    {
        QCOMPARE(FindInFilesDock::excludedFolders(), kDefaults);
    }

    void excludedFoldersAreNotEntered()
    {
        QTemporaryDir dir;
        makeProject(dir);
        SearchWorker w;
        QSignalSpy files(&w, &SearchWorker::fileMatched);
        QSignalSpy done(&w, &SearchWorker::finished);
        w.search(dir.path(), QStringLiteral("needle"), false, 1, kDefaults);

        QCOMPARE(matchedPaths(files, dir.path()), QStringList{QStringLiteral("src/main.cpp")});
        QCOMPARE(done.count(), 1);
        const QList<QVariant> args = done.takeFirst();
        QCOMPARE(args.at(4).toStringList(),
                 (QStringList{QStringLiteral("build"), QStringLiteral("node_modules")}));
        // Only the root and src/ are read: build/, node_modules/,
        // src/node_modules/ and .git/ are not entered.
        QCOMPARE(args.at(5).toInt(), 2);
    }

    void emptyListSearchesAllButGit()
    {
        QTemporaryDir dir;
        makeProject(dir);
        SearchWorker w;
        QSignalSpy files(&w, &SearchWorker::fileMatched);
        QSignalSpy done(&w, &SearchWorker::finished);
        w.search(dir.path(), QStringLiteral("needle"), false, 1, {});

        // Sorted by name in each folder; .git is never searched.
        QStringList expected;
        for (int i = 0; i < 60; ++i)
            expected << QStringLiteral("build/out_%1.txt").arg(number(i));
        for (int i = 0; i < 60; ++i)
            expected << QStringLiteral("node_modules/mod_%1.js").arg(number(i));
        expected << QStringLiteral("src/main.cpp") << QStringLiteral("src/node_modules/deep.js");
        QCOMPARE(matchedPaths(files, dir.path()), expected);
        QCOMPARE(done.count(), 1);
        const QList<QVariant> args = done.takeFirst();
        QVERIFY(args.at(4).toStringList().isEmpty());
        QCOMPARE(args.at(5).toInt(), 5); // root, build, node_modules, src, src/node_modules
    }

    void gitIsSkippedEvenWhenListed()
    {
        QTemporaryDir dir;
        put(dir, QStringLiteral(".git/HEAD"));
        put(dir, QStringLiteral("lib/.git/config"));
        put(dir, QStringLiteral("lib/a.txt"));
        put(dir, QStringLiteral("wt/.git"), "gitdir: needle\n"); // a worktree's .git file
        SearchWorker w;
        QSignalSpy files(&w, &SearchWorker::fileMatched);
        QSignalSpy done(&w, &SearchWorker::finished);
        w.search(dir.path(), QStringLiteral("needle"), false, 1, {QStringLiteral("other")});
        QCOMPARE(matchedPaths(files, dir.path()), QStringList{QStringLiteral("lib/a.txt")});
        QCOMPARE(done.takeFirst().at(5).toInt(), 3); // root, lib and wt
    }

    void orderIsSortedAndStable()
    {
        QTemporaryDir dir;
        // Created out of order, so the file system order is not the sorted one.
        for (const QString &rel : {QStringLiteral("dir.txt"), QStringLiteral("b.txt"),
                                   QStringLiteral("dir/x.txt"), QStringLiteral("Z.txt"),
                                   QStringLiteral("a.txt"), QStringLiteral("dir/B.txt")})
            put(dir, rel);
        // Code-unit order: upper case before lower case, "dir" before "dir.txt".
        const QStringList expected{QStringLiteral("Z.txt"),     QStringLiteral("a.txt"),
                                   QStringLiteral("b.txt"),     QStringLiteral("dir/B.txt"),
                                   QStringLiteral("dir/x.txt"), QStringLiteral("dir.txt")};
        for (int run = 0; run < 2; ++run) {
            SearchWorker w;
            QSignalSpy files(&w, &SearchWorker::fileMatched);
            w.search(dir.path(), QStringLiteral("needle"), false, 1, kDefaults);
            QCOMPARE(matchedPaths(files, dir.path()), expected);
        }
    }

    void settingTakesListsAndCommas()
    {
        FindInFilesDock::setExcludedFolders(
            {QStringLiteral(" out , gen"), QString(), QStringLiteral("out")});
        QCOMPARE(FindInFilesDock::excludedFolders(),
                 (QStringList{QStringLiteral("out"), QStringLiteral("gen")}));

        QSettings().setValue(QStringLiteral("search/excludeFolders"),
                             QStringLiteral("dist,  target"));
        QCOMPARE(FindInFilesDock::excludedFolders(),
                 (QStringList{QStringLiteral("dist"), QStringLiteral("target")}));

        FindInFilesDock::setExcludedFolders({}); // nothing left out, not the defaults
        QCOMPARE(FindInFilesDock::excludedFolders(), QStringList());
    }

    void panelToggleIncludesExcludedFolders()
    {
        QTemporaryDir dir;
        makeProject(dir);
        FindInFilesDock dock;
        dock.resize(260, 500);
        dock.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dock));
        auto *toggle = dock.findChild<QCheckBox *>(QStringLiteral("searchIncludeExcluded"));
        auto *summary = dock.findChild<QLabel *>(QStringLiteral("searchSummary"));
        auto *results = dock.findChild<QTreeWidget *>(QStringLiteral("searchResults"));
        auto *query = dock.findChild<QLineEdit *>();
        QVERIFY(toggle && summary && results && query);
        QCOMPARE(toggle->text(), QStringLiteral("Include excluded folders"));
        QVERIFY(!toggle->isChecked());
        QVERIFY2(toggle->width() >= toggle->sizeHint().width(), "the label is cut");

        dock.setProjectRoot(dir.path());
        query->setText(QStringLiteral("needle"));
        QTest::keyClick(query, Qt::Key_Return);
        QTRY_COMPARE(summary->text(),
                     QStringLiteral("1 results in 1 files (excluded: build, node_modules)"));
        QCOMPARE(results->topLevelItemCount(), 1);

        toggle->setChecked(true);
        QTRY_COMPARE(summary->text(), QStringLiteral("122 results in 122 files"));
        QCOMPARE(results->topLevelItemCount(), 122);

        toggle->setChecked(false);
        QTRY_COMPARE(summary->text(),
                     QStringLiteral("1 results in 1 files (excluded: build, node_modules)"));
    }

    void settingsDialogEditsTheList()
    {
        SettingsDialog dialog;
        auto *edit = dialog.findChild<QLineEdit *>(QStringLiteral("searchExcludeFolders"));
        QVERIFY(edit);
        QCOMPARE(edit->text(),
                 QStringLiteral("node_modules, build, dist, target, .venv, __pycache__"));
        edit->setText(QStringLiteral("out, gen"));
        dialog.findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Apply)->click();
        QCOMPARE(FindInFilesDock::excludedFolders(),
                 (QStringList{QStringLiteral("out"), QStringLiteral("gen")}));
    }
};

QTEST_MAIN(TstFindInFiles)
#include "tst_findinfiles.moc"
