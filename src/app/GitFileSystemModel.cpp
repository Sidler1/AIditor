#include "GitFileSystemModel.h"

#include "GitStatus.h"

#include <QColor>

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
    m_states = fileStates;
    // Repaint the whole visible tree; the foreground role may have changed.
    emit dataChanged(QModelIndex(), QModelIndex(), {Qt::ForegroundRole});
    emit layoutChanged();
}

QVariant GitFileSystemModel::data(const QModelIndex &index, int role) const
{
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
