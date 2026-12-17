// Hidden files in the Explorer: dotfiles and dot-folders are listed, a .git
// folder or file never is, at any depth. A new hidden file, a rename and
// "Reveal active file" work on them through the filter that hides .git.
#include <QtTest>

#include <QFileSystemModel>
#include <QInputDialog>
#include <QMenu>
#include <QSortFilterProxyModel>
#include <QTreeView>

#include <memory>

#include "app/FileTreeDock.h"

namespace {

void writeFile(const QString &path, const QByteArray &content)
{
    QVERIFY(QDir().mkpath(QFileInfo(path).path()));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(content), content.size());
}

QString pathOf(const QModelIndex &index)
{
    return index.data(QFileSystemModel::FilePathRole).toString();
}

// Runs the context menu entry `entry` at pos of the view and types `text` into
// the dialog it opens. Returns whether the dialog was shown.
bool runMenuEntry(FileTreeDock &dock, const QPoint &pos, const QString &entry,
                  const QString &text)
{
    auto *view = dock.findChild<QTreeView *>();
    bool asked = false;
    QTimer::singleShot(0, &dock, [&] {
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        QVERIFY(menu);
        auto *timer = new QTimer(&dock);
        QObject::connect(timer, &QTimer::timeout, &dock, [&, timer] {
            auto *dialog = qobject_cast<QInputDialog *>(QApplication::activeModalWidget());
            if (!dialog)
                return;
            timer->stop();
            timer->deleteLater();
            asked = true;
            dialog->setTextValue(text);
            dialog->accept();
        });
        timer->start(5);
        QAction *action = nullptr;
        for (QAction *candidate : menu->actions()) {
            if (candidate->text() == entry)
                action = candidate;
        }
        menu->close();
        QVERIFY(action);
        action->trigger();
    });
    emit view->customContextMenuRequested(pos);
    return asked;
}

} // namespace

class TstExplorerHidden : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        m_dir = std::make_unique<QTemporaryDir>();
        QVERIFY(m_dir->isValid());
        m_root = QFileInfo(m_dir->path()).canonicalFilePath();
    }

    void cleanup()
    {
        m_dock.reset();
        m_dir.reset();
    }

    void hiddenEntriesAreListedButNotGit()
    {
        writeFile(m_root + "/README.md", "readme\n");
        writeFile(m_root + "/.gitignore", "build/\n");
        writeFile(m_root + "/.github/workflows/ci.yml", "on: push\n");
        writeFile(m_root + "/.git/HEAD", "ref: refs/heads/main\n");
        // A nested repository, and a worktree whose .git is a file.
        writeFile(m_root + "/sub/.git/HEAD", "ref: refs/heads/main\n");
        writeFile(m_root + "/sub/.hidden", "h\n");
        writeFile(m_root + "/sub/a.txt", "a\n");
        writeFile(m_root + "/wt/.git", "gitdir: /elsewhere\n");
        writeFile(m_root + "/wt/b.txt", "b\n");
        startDock(m_root);

        // Wait until the file model has all six entries, .git too, so the
        // tree is complete when it is compared.
        QTRY_COMPARE(sourceRows(m_root), 6);
        QCOMPARE(names(m_root), QStringList({".github", ".gitignore", "README.md", "sub", "wt"}));

        expand(m_root + "/sub");
        QTRY_COMPARE(sourceRows(m_root + "/sub"), 3);
        QCOMPARE(names(m_root + "/sub"), QStringList({".hidden", "a.txt"}));

        expand(m_root + "/wt");
        QTRY_COMPARE(sourceRows(m_root + "/wt"), 2);
        QCOMPARE(names(m_root + "/wt"), QStringList{"b.txt"});

        expand(m_root + "/.github");
        QTRY_COMPARE(names(m_root + "/.github"), QStringList{"workflows"});
    }

    void folderOpenedInsideGitShowsItsFiles()
    {
        writeFile(m_root + "/.git/HEAD", "ref: refs/heads/main\n");
        writeFile(m_root + "/.git/config", "[core]\n");
        writeFile(m_root + "/a.txt", "a\n");
        // First the project, which hides its .git, then the .git folder itself.
        startDock(m_root);
        QTRY_COMPARE(sourceRows(m_root), 2);
        QCOMPARE(names(m_root), QStringList{"a.txt"});
        m_dock->setRootPath(m_root + "/.git");

        QCOMPARE(pathOf(view()->rootIndex()), m_root + "/.git");
        QTRY_COMPARE(names(m_root + "/.git"), QStringList({"HEAD", "config"}));
    }

    void newHiddenFileAppears()
    {
        writeFile(m_root + "/a.txt", "a\n");
        startDock(m_root);
        QTRY_COMPARE(names(m_root), QStringList{"a.txt"});
        QSignalSpy opened(m_dock.get(), &FileTreeDock::fileActivated);

        // Below the last row: the new file goes into the open folder.
        const QPoint empty(5, view()->viewport()->height() - 5);
        QVERIFY(!view()->indexAt(empty).isValid());
        QVERIFY(runMenuEntry(*m_dock, empty, "New file…", ".gitignore"));

        QVERIFY(QFileInfo::exists(m_root + "/.gitignore"));
        QCOMPARE(opened.size(), 1);
        QCOMPARE(opened.first().first().toString(), m_root + "/.gitignore");
        QTRY_COMPARE(names(m_root), QStringList({".gitignore", "a.txt"}));
    }

    void hiddenFolderIsRenamed()
    {
        writeFile(m_root + "/.config/settings.json", "{}\n");
        writeFile(m_root + "/.git/HEAD", "ref: refs/heads/main\n");
        startDock(m_root);
        QTRY_COMPARE(sourceRows(m_root), 2);
        QSignalSpy renamed(m_dock.get(), &FileTreeDock::renamed);

        const QModelIndex index = viewIndex(m_root + "/.config");
        QTRY_VERIFY(view()->visualRect(index).isValid());
        QVERIFY(runMenuEntry(*m_dock, view()->visualRect(index).center(), "Rename…",
                             ".settings"));

        QCOMPARE(renamed.size(), 1);
        QCOMPARE(renamed.first().at(0).toString(), m_root + "/.config");
        QCOMPARE(renamed.first().at(1).toString(), m_root + "/.settings");
        QVERIFY(QFileInfo::exists(m_root + "/.settings/settings.json"));
        QTRY_COMPARE(names(m_root), QStringList{".settings"});
    }

    void revealFindsHiddenFilesButNotGit()
    {
        writeFile(m_root + "/.github/workflows/ci.yml", "on: push\n");
        writeFile(m_root + "/.git/HEAD", "ref: refs/heads/main\n");
        startDock(m_root);

        m_dock->revealPath(m_root + "/.github/workflows/ci.yml");
        QCOMPARE(pathOf(view()->currentIndex()), m_root + "/.github/workflows/ci.yml");
        QVERIFY(view()->isExpanded(viewIndex(m_root + "/.github/workflows")));

        // A file in .git is not in the tree: the selection stays.
        m_dock->revealPath(m_root + "/.git/HEAD");
        QCOMPARE(pathOf(view()->currentIndex()), m_root + "/.github/workflows/ci.yml");
    }

private:
    void startDock(const QString &root)
    {
        m_dock = std::make_unique<FileTreeDock>();
        m_dock->resize(300, 400);
        m_dock->setRootPath(root);
        m_dock->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_dock.get()));
    }

    QTreeView *view() const { return m_dock->findChild<QTreeView *>(); }

    QSortFilterProxyModel *filter() const
    {
        return qobject_cast<QSortFilterProxyModel *>(view()->model());
    }

    QFileSystemModel *files() const
    {
        return filter() ? qobject_cast<QFileSystemModel *>(filter()->sourceModel()) : nullptr;
    }

    QModelIndex viewIndex(const QString &path) const
    {
        return files() ? filter()->mapFromSource(files()->index(path)) : QModelIndex();
    }

    // Rows the file model itself has for the folder, before the filter.
    int sourceRows(const QString &folder) const
    {
        return files() ? files()->rowCount(files()->index(folder)) : -1;
    }

    // Sorted names the tree shows in the folder.
    QStringList names(const QString &folder) const
    {
        const QModelIndex parent = viewIndex(folder);
        QStringList result;
        for (int row = 0; row < view()->model()->rowCount(parent); ++row)
            result << view()->model()->index(row, 0, parent).data().toString();
        result.sort();
        return result;
    }

    void expand(const QString &folder)
    {
        const QModelIndex index = viewIndex(folder);
        QVERIFY(index.isValid());
        view()->expand(index);
    }

    std::unique_ptr<QTemporaryDir> m_dir;
    QString m_root;
    std::unique_ptr<FileTreeDock> m_dock;
};

QTEST_MAIN(TstExplorerHidden)
#include "tst_explorerhidden.moc"
