#pragma once

#include <QDockWidget>

class QFileSystemModel;
class QTreeView;

class FileTreeDock : public QDockWidget {
    Q_OBJECT

public:
    explicit FileTreeDock(QWidget *parent = nullptr);

    void setRootPath(const QString &path);

signals:
    void fileActivated(const QString &path);

private:
    QFileSystemModel *m_model;
    QTreeView *m_view;
};
