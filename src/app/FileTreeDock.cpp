#include "FileTreeDock.h"

#include "DockTitleBar.h"
#include "GitFileSystemModel.h"
#include "GitStatus.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QInputDialog>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSize>
#include <QSortFilterProxyModel>
#include <QTreeView>
#include <QVBoxLayout>

namespace {
// Hides every entry named .git (the repository folder, or the .git file of a
// worktree or submodule) at any depth. Rows keep the order of the source
// model, which sorts itself, so the proxy never sorts.
class HideGitFilter : public QSortFilterProxyModel
{
public:
    HideGitFilter(GitFileSystemModel *source, QObject *parent)
        : QSortFilterProxyModel(parent)
        , m_source(source)
    {
        setSourceModel(source);
    }

protected:
    bool filterAcceptsRow(int row, const QModelIndex &parent) const override
    {
        const QModelIndex index = m_source->index(row, 0, parent);
        if (m_source->fileName(index) != QLatin1String(".git"))
            return true;
        // A folder opened inside .git keeps the path down to it.
        const QString root = m_source->rootPath();
        const QString path = m_source->filePath(index);
        return root == path || root.startsWith(path + QLatin1Char('/'));
    }

private:
    GitFileSystemModel *m_source;
};
} // namespace

FileTreeDock::FileTreeDock(QWidget *parent)
    : QDockWidget(tr("Explorer"), parent)
    , m_model(new GitFileSystemModel(this))
    , m_filter(new HideGitFilter(m_model, this))
    , m_git(new GitStatus(this))
    , m_view(new QTreeView(this))
{
    setObjectName(QStringLiteral("FileTreeDock"));
    setFeatures(features() & ~QDockWidget::DockWidgetFloatable);
    // The tabified Explorer|Search switcher above is the panel header; the
    // title row carries the project name (set in setRootPath) + hide chevron.
    m_titleBar = new DockTitleBar(this, QString(), QStringLiteral("chevron-left"));
    setTitleBarWidget(m_titleBar);

    // Dotfiles and dot-folders are part of the project (.gitignore, .github,
    // .env); only .git is left out, by m_filter.
    m_model->setFilter(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::AllDirs | QDir::Hidden);
    m_view->setModel(m_filter);
    m_view->setHeaderHidden(true);
    m_view->setIconSize(QSize(16, 16));
    // Middle elision + full-path tooltips keep names usable at any width.
    m_view->setTextElideMode(Qt::ElideMiddle);
    for (int col = 1; col < m_model->columnCount(); ++col)
        m_view->hideColumn(col);
    // The island wrapper paints the rounded panel surface; the tree itself is
    // transparent so the bottom corners stay rounded.
    auto *island = new QWidget(this);
    island->setObjectName(QStringLiteral("dockIsland"));
    island->setAttribute(Qt::WA_StyledBackground, true);
    auto *islandLayout = new QVBoxLayout(island);
    islandLayout->setContentsMargins(0, 0, 0, 4);
    islandLayout->setSpacing(0);
    islandLayout->addWidget(m_view);
    setWidget(island);

    connect(m_git, &GitStatus::updated, this,
            [this](const QString &branch, const QHash<QString, int> &states) {
                m_model->setStatuses(states);
                emit branchChanged(branch);
            });

    // The view hands out indexes of m_filter; everything else works on m_model.
    const auto openIndex = [this](const QModelIndex &viewIndex) {
        const QModelIndex index = m_filter->mapToSource(viewIndex);
        if (index.isValid() && !m_model->isDir(index))
            emit fileActivated(m_model->filePath(index));
    };
    connect(m_view, &QTreeView::clicked, this, openIndex);
    connect(m_view, &QTreeView::activated, this, openIndex);

    m_view->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_view, &QTreeView::customContextMenuRequested, this,
            &FileTreeDock::showContextMenu);
}

void FileTreeDock::setRootPath(const QString &path)
{
    m_model->setRootPath(path);
    // Whether a .git row is hidden depends on the root (see HideGitFilter).
    m_filter->invalidate();
    m_view->setRootIndex(m_filter->mapFromSource(m_model->index(path)));
    // The switcher tab keeps saying "Explorer"; the title row shows which
    // project is open (so the name never appears twice).
    m_titleBar->setText(QFileInfo(path).fileName());
    m_git->refresh(path);
}

void FileTreeDock::refreshGit()
{
    const QString root = m_model->rootPath();
    if (!root.isEmpty())
        m_git->refresh(root);
}

void FileTreeDock::revealPath(const QString &path)
{
    // Invalid for a path inside .git: it is not in the tree.
    const QModelIndex index = m_filter->mapFromSource(m_model->index(path));
    if (!index.isValid())
        return;
    m_view->setCurrentIndex(index);
    m_view->scrollTo(index, QAbstractItemView::PositionAtCenter);
}

QString FileTreeDock::targetDir(const QModelIndex &index) const
{
    if (!index.isValid())
        return m_model->rootPath();
    const QString path = m_model->filePath(index);
    return m_model->isDir(index) ? path : QFileInfo(path).absolutePath();
}

void FileTreeDock::showContextMenu(const QPoint &pos)
{
    if (m_model->rootPath().isEmpty())
        return;
    const QModelIndex index = m_filter->mapToSource(m_view->indexAt(pos));
    const QString dir = targetDir(index);

    QMenu menu(this);
    menu.addAction(tr("New file…"), this, [this, dir] { createFile(dir); });
    menu.addAction(tr("New folder…"), this, [this, dir] { createFolder(dir); });
    if (index.isValid()) {
        // Read now: the index may point elsewhere once the menu has closed.
        const QString path = m_model->filePath(index);
        const bool isDir = m_model->isDir(index);
        menu.addSeparator();
        menu.addAction(tr("Rename…"), this, [this, path, isDir] { renameEntry(path, isDir); });
        menu.addAction(tr("Delete…"), this, [this, path, isDir] { deleteEntry(path, isDir); });
    }
    menu.exec(m_view->viewport()->mapToGlobal(pos));
}

void FileTreeDock::createFile(const QString &dir)
{
    bool ok = false;
    const QString name =
        QInputDialog::getText(this, tr("New file"), tr("File name:"), QLineEdit::Normal,
                              QString(), &ok);
    if (!ok || name.isEmpty())
        return;
    const QString path = QDir(dir).filePath(name);
    if (QFileInfo::exists(path)) {
        QMessageBox::warning(this, tr("New file"), tr("\"%1\" already exists.").arg(name));
        return;
    }
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        QMessageBox::warning(this, tr("New file"), tr("Could not create \"%1\".").arg(name));
        return;
    }
    file.close();
    emit fileActivated(path); // open the new file
}

void FileTreeDock::createFolder(const QString &dir)
{
    bool ok = false;
    const QString name =
        QInputDialog::getText(this, tr("New folder"), tr("Folder name:"), QLineEdit::Normal,
                              QString(), &ok);
    if (!ok || name.isEmpty())
        return;
    if (!QDir(dir).mkdir(name)) {
        QMessageBox::warning(this, tr("New folder"),
                             tr("Could not create \"%1\" (it may already exist).").arg(name));
    }
}

namespace {
// True also for a link whose target is gone.
bool onDisk(const QFileInfo &info)
{
    return info.exists() || info.isSymLink();
}
} // namespace

bool FileTreeDock::stillThere(const QString &path, bool isDir, const QString &title)
{
    const QFileInfo info(path);
    // A folder replaced by a file of the same name (or the other way round)
    // is another entry.
    if (onDisk(info) && info.isDir() == isDir)
        return true;
    QMessageBox::warning(this, title, tr("\"%1\" no longer exists.").arg(info.fileName()));
    return false;
}

void FileTreeDock::renameEntry(const QString &source, bool isDir)
{
    if (!stillThere(source, isDir, tr("Rename")))
        return;
    const QString oldName = QFileInfo(source).fileName();
    bool ok = false;
    const QString newName =
        QInputDialog::getText(this, tr("Rename"), tr("New name:"), QLineEdit::Normal, oldName, &ok);
    if (!ok || newName.isEmpty() || newName == oldName)
        return;
    // Check again: the dialog may have been open for a while.
    if (!stillThere(source, isDir, tr("Rename")))
        return;
    const QString target = QDir(QFileInfo(source).absolutePath()).filePath(newName);
    if (onDisk(QFileInfo(target))) {
        QMessageBox::warning(this, tr("Rename"), tr("\"%1\" already exists.").arg(newName));
        return;
    }
    if (!QFile::rename(source, target)) {
        QMessageBox::warning(this, tr("Rename"), tr("Could not rename to \"%1\".").arg(newName));
        return;
    }
    emit renamed(source, target);
}

void FileTreeDock::deleteEntry(const QString &path, bool isDir)
{
    if (!stillThere(path, isDir, tr("Delete")))
        return;
    const QString name = QFileInfo(path).fileName();
    const QString inside = isDir ? tr(" and everything inside it") : QString();
    // Cancel stays the default button, so Enter never deletes.
    const auto ask = [this](const QString &question, const QString &verb) {
        QMessageBox box(QMessageBox::Warning, tr("Delete"), question, QMessageBox::Cancel, this);
        const QPushButton *confirm = box.addButton(verb, QMessageBox::AcceptRole);
        box.setDefaultButton(QMessageBox::Cancel);
        box.exec();
        return box.clickedButton() == confirm;
    };
    // Each question may have been open for a while: check again after it.
    if (!ask(tr("Move \"%1\"%2 to the trash?").arg(name, inside), tr("Move to Trash"))
        || !stillThere(path, isDir, tr("Delete")))
        return;
    if (QFile::moveToTrash(path))
        return;
    if (!ask(tr("\"%1\" could not be moved to the trash. Delete it%2 permanently? "
                "This cannot be undone.")
                 .arg(name, inside),
             tr("Delete Permanently"))
        || !stillThere(path, isDir, tr("Delete")))
        return;
    const bool removed = isDir ? QDir(path).removeRecursively() : QFile::remove(path);
    if (!removed)
        QMessageBox::warning(this, tr("Delete"), tr("Could not delete \"%1\".").arg(name));
}
