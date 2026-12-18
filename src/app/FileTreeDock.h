#pragma once

#include <QDockWidget>

class DockTitleBar;
class GitFileSystemModel;
class GitStatus;
class QModelIndex;
class QSortFilterProxyModel;
class QTreeView;

class FileTreeDock : public QDockWidget {
    Q_OBJECT

public:
    explicit FileTreeDock(QWidget *parent = nullptr);

    void setRootPath(const QString &path);
    // Selects and scrolls to a path in the tree (Reveal Active File).
    void revealPath(const QString &path);
    // Re-query git (call after saves / external changes).
    void refreshGit();

signals:
    void fileActivated(const QString &path);
    // Current git branch of the open folder ("" when not a repo).
    void branchChanged(const QString &branch);
    // A file or folder was renamed on disk from oldPath to newPath (both absolute).
    void renamed(const QString &oldPath, const QString &newPath);

private:
    void showContextMenu(const QPoint &pos);
    // The directory new entries are created in for the clicked index
    // (the dir itself, a file's parent, or the root when nothing is clicked).
    QString targetDir(const QModelIndex &index) const;
    void createFile(const QString &dir);
    void createFolder(const QString &dir);
    // Both act on the path read before the menu opened, never on a model
    // index: the tree may change while the menu or a question is open.
    void renameEntry(const QString &path, bool isDir);
    void deleteEntry(const QString &path, bool isDir);
    // Whether path is still the entry that was clicked; tells the user when not.
    bool stillThere(const QString &path, bool isDir, const QString &title);

    // targetDir takes indexes of m_model; the view shows m_filter.
    GitFileSystemModel *m_model;
    QSortFilterProxyModel *m_filter; // hides .git
    GitStatus *m_git;
    QTreeView *m_view;
    DockTitleBar *m_titleBar = nullptr;
};
