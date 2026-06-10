#include "FileTreeDock.h"

#include <QFileInfo>
#include <QFileSystemModel>
#include <QTreeView>

FileTreeDock::FileTreeDock(QWidget *parent)
    : QDockWidget(tr("Explorer"), parent)
    , m_model(new QFileSystemModel(this))
    , m_view(new QTreeView(this))
{
    setObjectName(QStringLiteral("FileTreeDock"));

    m_view->setModel(m_model);
    m_view->setHeaderHidden(true);
    for (int col = 1; col < m_model->columnCount(); ++col)
        m_view->hideColumn(col);
    setWidget(m_view);

    const auto openIndex = [this](const QModelIndex &index) {
        if (index.isValid() && !m_model->isDir(index))
            emit fileActivated(m_model->filePath(index));
    };
    connect(m_view, &QTreeView::clicked, this, openIndex);
    connect(m_view, &QTreeView::activated, this, openIndex);
}

void FileTreeDock::setRootPath(const QString &path)
{
    m_model->setRootPath(path);
    m_view->setRootIndex(m_model->index(path));
    setWindowTitle(QFileInfo(path).fileName());
}
