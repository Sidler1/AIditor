#pragma once

#include <QDockWidget>

class QFileSystemModel;
class QModelIndex;
class QTreeView;

class FileTreeDock : public QDockWidget {
    Q_OBJECT

public:
    explicit FileTreeDock(QWidget *parent = nullptr);

    void setRootPath(const QString &path);
    // Selects and scrolls to a path in the tree (Reveal Active File).
    void revealPath(const QString &path);

signals:
    void fileActivated(const QString &path);

private:
    void showContextMenu(const QPoint &pos);
    // The directory new entries are created in for the clicked index
    // (the dir itself, a file's parent, or the root when nothing is clicked).
    QString targetDir(const QModelIndex &index) const;
    void createFile(const QString &dir);
    void createFolder(const QString &dir);
    void renameEntry(const QModelIndex &index);
    void deleteEntry(const QModelIndex &index);

    QFileSystemModel *m_model;
    QTreeView *m_view;
};
