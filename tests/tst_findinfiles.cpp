// Regression tests for the Find-in-Files worker: it must find matches across a
// tree, skip binary / oversized / .git files, and honor case sensitivity. It
// leaves out excluded folders without entering them, in a sorted order, and
// the panel and the settings dialog can change that. Every hit of a line is
// counted, unsaved tab text is searched, and a jump selects the hit.
#include <QtTest>

#include <QAction>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QTimer>
#include <QTreeWidget>

#include <memory>

#include "app/FindInFilesDock.h"
#include "app/MainWindow.h"
#include "app/SettingsDialog.h"
#include "editor/EditorWidget.h"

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

EditorWidget *editorFor(const MainWindow &window, const QString &path)
{
    for (EditorWidget *editor : window.findChildren<EditorWidget *>()) {
        if (editor->filePath() == path)
            return editor;
    }
    return nullptr;
}

QAction *command(const MainWindow &window, const QString &text)
{
    for (QAction *action : window.menuCommands()) {
        if (action->text() == text)
            return action;
    }
    return nullptr;
}

// Types the query into the panel and starts the search at once.
void search(FindInFilesDock *dock, const QString &text)
{
    auto *query = dock->findChild<QLineEdit *>();
    QVERIFY(query);
    query->setText(text);
    QTest::keyClick(query, Qt::Key_Return);
}

QLabel *summaryOf(const QWidget *dock)
{
    return dock->findChild<QLabel *>(QStringLiteral("searchSummary"));
}

QTreeWidget *resultsOf(const QWidget *dock)
{
    return dock->findChild<QTreeWidget *>(QStringLiteral("searchResults"));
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
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(bytes);
    }

    // A window on the project that starts no real language server.
    std::unique_ptr<MainWindow> shownWindow(const QString &project)
    {
        QSettings settings;
        for (const char *language : {"c", "cpp", "python"})
            settings.setValue(QStringLiteral("lsp/%1/enabled").arg(QLatin1String(language)), false);
        auto window = std::make_unique<MainWindow>();
        window->resize(1000, 700);
        window->showAllPanels(project);
        window->show();
        if (!QTest::qWaitForWindowExposed(window.get()))
            qWarning("the window was not exposed");
        return window;
    }

private slots:
    void initTestCase()
    {
        // Neither read nor change the settings of the user.
        QVERIFY(m_environment.isValid());
        qputenv("HOME", QFile::encodeName(m_environment.path()));
        qputenv("XDG_CONFIG_HOME", QFile::encodeName(m_environment.path()));
        qputenv("XDG_DATA_HOME", QFile::encodeName(m_environment.path()));
        for (const char *name : {"cache", "state"}) { // the window keeps recovery data there
            const QString folder = m_environment.filePath(QLatin1String(name));
            QVERIFY(QDir().mkpath(folder));
            qputenv(QByteArray("XDG_") + QByteArray(name).toUpper() + "_HOME",
                    QFile::encodeName(folder));
        }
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
                     QStringLiteral("1 result in 1 file (excluded: build, node_modules)"));
        QCOMPARE(results->topLevelItemCount(), 1);

        toggle->setChecked(true);
        QTRY_COMPARE(summary->text(), QStringLiteral("122 results in 122 files"));
        QCOMPARE(results->topLevelItemCount(), 122);

        toggle->setChecked(false);
        QTRY_COMPARE(summary->text(),
                     QStringLiteral("1 result in 1 file (excluded: build, node_modules)"));
    }

    void everyHitOfALineCounts()
    {
        QTemporaryDir dir;
        put(dir, QStringLiteral("t.txt"), "yy needle zz needle\n");
        SearchWorker w;
        QSignalSpy files(&w, &SearchWorker::fileMatched);
        QSignalSpy done(&w, &SearchWorker::finished);
        w.search(dir.path(), QStringLiteral("needle"), false, 1);
        QCOMPARE(files.count(), 1);
        const auto matches = files.at(0).at(2).value<QList<FileMatch>>();
        QCOMPARE(matches.size(), 1); // one row for the line
        QCOMPARE(matches.at(0).column, 4);
        QCOMPARE(matches.at(0).hits, QList<int>({4, 14}));
        QCOMPARE(matches.at(0).length, 6);
        QCOMPARE(done.count(), 1);
        QCOMPARE(done.at(0).at(1).toInt(), 1); // files
        QCOMPARE(done.at(0).at(2).toInt(), 2); // hits
    }

    void rowMarksEveryHit()
    {
        QTemporaryDir dir;
        put(dir, QStringLiteral("t.txt"), "    yy needle zz needle\n");
        FindInFilesDock dock;
        dock.setProjectRoot(dir.path());
        search(&dock, QStringLiteral("needle"));
        QTRY_COMPARE(summaryOf(&dock)->text(), QStringLiteral("2 results in 1 file"));
        QTreeWidget *results = resultsOf(&dock);
        QCOMPARE(results->topLevelItemCount(), 1);
        QCOMPARE(results->topLevelItem(0)->text(0), QStringLiteral("t.txt  (2)"));
        QCOMPARE(results->topLevelItem(0)->childCount(), 1);

        const QTreeWidgetItem *row = results->topLevelItem(0)->child(0);
        QCOMPARE(row->text(0), QStringLiteral("1: yy needle zz needle"));
        const QVariantList marks = row->data(0, FindInFilesDock::MarksRole).toList();
        QCOMPARE(marks, QVariantList({QPoint(6, 6), QPoint(16, 6)}));
        QCOMPARE(row->data(0, FindInFilesDock::ColumnRole).toInt(), 8); // in the untrimmed line
        QCOMPARE(row->data(0, FindInFilesDock::LengthRole).toInt(), 6);
        dock.resize(320, 200);
        QVERIFY(!dock.grab().isNull()); // paints the marked row

        QSignalSpy open(&dock, &FindInFilesDock::openLocation);
        emit results->itemActivated(results->topLevelItem(0)->child(0), 0);
        QCOMPARE(open.count(), 1);
        QCOMPARE(open.at(0),
                 QVariantList({dir.filePath(QStringLiteral("t.txt")), 1, 8, 6}));
    }

    void summaryUsesSingularAndPlural()
    {
        QTemporaryDir dir;
        put(dir, QStringLiteral("a.txt"), "pair pair once\n");
        put(dir, QStringLiteral("b.txt"), "twice\ntwice\n");
        FindInFilesDock dock;
        dock.setProjectRoot(dir.path());
        QLabel *summary = summaryOf(&dock);
        QVERIFY(summary);

        search(&dock, QStringLiteral("once"));
        QTRY_COMPARE(summary->text(), QStringLiteral("1 result in 1 file"));
        search(&dock, QStringLiteral("pair"));
        QTRY_COMPARE(summary->text(), QStringLiteral("2 results in 1 file"));
        search(&dock, QStringLiteral("twice"));
        QTRY_COMPARE(summary->text(), QStringLiteral("2 results in 1 file"));
        search(&dock, QStringLiteral("i")); // pair, pair, twice, twice
        QTRY_COMPARE(summary->text(), QStringLiteral("4 results in 2 files"));
        search(&dock, QStringLiteral("zzz"));
        QTRY_COMPARE(summary->text(), QStringLiteral("No results"));
    }

    void jumpSelectsTheFirstHit()
    {
        QTemporaryDir project;
        put(project, QStringLiteral("t.txt"), "first line\nyy needle zz needle\n");
        auto window = shownWindow(project.path());
        auto *dock = window->findChild<FindInFilesDock *>();
        QVERIFY(dock);
        search(dock, QStringLiteral("needle"));
        QTreeWidget *results = resultsOf(dock);
        QTRY_COMPARE(results->topLevelItemCount(), 1);
        QCOMPARE(results->topLevelItem(0)->childCount(), 1);

        emit results->itemActivated(results->topLevelItem(0)->child(0), 0);
        EditorWidget *editor = editorFor(*window, project.filePath(QStringLiteral("t.txt")));
        QVERIFY(editor);
        const QTextCursor cursor = editor->textCursor();
        const int lineStart = editor->document()->findBlockByNumber(1).position();
        QCOMPARE(cursor.selectionStart(), lineStart + 3);
        QCOMPARE(cursor.selectionEnd(), lineStart + 9);
        QCOMPARE(cursor.selectedText(), QStringLiteral("needle"));
    }

    void unsavedTabTextIsSearched()
    {
        QTemporaryDir project;
        put(project, QStringLiteral("u.txt"), "plain text\nold needle\n");
        auto window = shownWindow(project.path());
        const QString path = project.filePath(QStringLiteral("u.txt"));
        window->openFile(path);
        EditorWidget *editor = editorFor(*window, path);
        QVERIFY(editor);
        editor->selectAll();
        editor->insertPlainText(QStringLiteral("plain text\nfresh word\n"));
        QVERIFY(editor->document()->isModified());
        // An untitled tab is not part of the project: its text is not searched.
        command(*window, QStringLiteral("&New"))->trigger();
        EditorWidget *untitled = editorFor(*window, QString());
        QVERIFY(untitled);
        untitled->insertPlainText(QStringLiteral("fresh untitled\n"));

        auto *dock = window->findChild<FindInFilesDock *>();
        QVERIFY(dock);
        QLabel *summary = summaryOf(dock);
        QTreeWidget *results = resultsOf(dock);
        search(dock, QStringLiteral("fresh"));
        QTRY_COMPARE(summary->text(), QStringLiteral("1 result in 1 file"));
        QCOMPARE(results->topLevelItem(0)->child(0)->text(0), QStringLiteral("2: fresh word"));
        // The disk still has "old needle", but the tab no longer does.
        search(dock, QStringLiteral("needle"));
        QTRY_COMPARE(summary->text(), QStringLiteral("No results"));
        QCOMPARE(editor->toPlainText(), QStringLiteral("plain text\nfresh word\n"));
    }

    void failedOpenKeepsTheCursor()
    {
        QTemporaryDir project;
        put(project, QStringLiteral("keep.txt"), "a\nbb\nccc\n");
        put(project, QStringLiteral("gone.txt"), "needle\n");
        auto window = shownWindow(project.path());
        const QString keepPath = project.filePath(QStringLiteral("keep.txt"));
        window->openFile(keepPath);
        EditorWidget *keep = editorFor(*window, keepPath);
        QVERIFY(keep);
        QTextCursor place(keep->document()->findBlockByNumber(2));
        place.movePosition(QTextCursor::Right);
        keep->setTextCursor(place);

        auto *dock = window->findChild<FindInFilesDock *>();
        QVERIFY(dock);
        search(dock, QStringLiteral("needle"));
        QTreeWidget *results = resultsOf(dock);
        QTRY_COMPARE(results->topLevelItemCount(), 1);
        QVERIFY(QFile::remove(project.filePath(QStringLiteral("gone.txt"))));

        bool warned = false; // openFile() tells the user in a message box
        auto *closer = new QTimer(window.get());
        connect(closer, &QTimer::timeout, closer, [closer, &warned] {
            if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                warned = true;
                closer->stop();
                box->reject();
            }
        });
        closer->start(5);
        emit results->itemActivated(results->topLevelItem(0)->child(0), 0);
        closer->stop();

        QVERIFY(warned);
        QVERIFY(!editorFor(*window, project.filePath(QStringLiteral("gone.txt"))));
        QCOMPARE(keep->textCursor().blockNumber(), 2);
        QCOMPARE(keep->textCursor().positionInBlock(), 1);
        QVERIFY(!keep->textCursor().hasSelection());
        QVERIFY(window->statusBar()->currentMessage().contains(QStringLiteral("gone.txt")));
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
