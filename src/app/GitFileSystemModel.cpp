#include "GitFileSystemModel.h"

#include "FileIconProvider.h"
#include "GitStatus.h"

#include <QColor>
#include <QFileInfo>

#include <utility>

namespace {
// Git-semantic decoration colors (Dracula palette). These are data-driven item
// tints that QSS can't express on a QFileSystemModel; kept in one place.
QColor colorFor(int state)
{
    switch (state) {
    case GitStatus::Modified:
        return QColor(0xff, 0xb8, 0x6c); // orange
    case GitStatus::Added:
    case GitStatus::Untracked:
        return QColor(0x50, 0xfa, 0x7b); // green
    default:
        return {};
    }
}
} // namespace

void GitFileSystemModel::setStatuses(const QHash<QString, int> &fileStates)
{
    if (m_states == fileStates)
        return;
    const QHash<QString, int> previous = std::exchange(m_states, fileStates);
    // Per-path repaints for every entry whose tint may have changed: the
    // union of the old and new status sets. (An invalid-index dataChanged is
    // not a "repaint everything" — Qt warns and views ignore it.) Runs once
    // per git refresh, never on a keystroke/paint path.
    const auto signalPath = [this](const QString &path) {
        const QModelIndex idx = index(path);
        if (idx.isValid())
            emit dataChanged(idx, idx, {Qt::ForegroundRole});
    };
    for (auto it = previous.cbegin(); it != previous.cend(); ++it) {
        if (!m_states.contains(it.key()))
            signalPath(it.key()); // tint removed (file reverted/committed)
    }
    for (auto it = m_states.cbegin(); it != m_states.cend(); ++it) {
        const auto old = previous.constFind(it.key());
        if (old == previous.cend() || *old != it.value())
            signalPath(it.key()); // tint added or state changed
    }
}

QVariant GitFileSystemModel::data(const QModelIndex &index, int role) const
{
    // Per-row themed icons: filled folder tint for directories, file-type
    // icons (shared with the editor tabs) for files.
    if (role == Qt::DecorationRole && index.column() == 0) {
        if (isDir(index))
            return FileIconProvider::folderIcon();
        return FileIconProvider::fileIcon(filePath(index));
    }
    // Full path on hover: elided tree items stay identifiable at any width.
    if (role == Qt::ToolTipRole && index.column() == 0)
        return filePath(index);
    if (role == Qt::ForegroundRole) {
        const auto it = m_states.constFind(filePath(index));
        if (it != m_states.constEnd()) {
            const QColor color = colorFor(*it);
            if (color.isValid())
                return color;
        }
    }
    return QFileSystemModel::data(index, role);
}
