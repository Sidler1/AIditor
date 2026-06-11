#pragma once

#include <QFileSystemModel>
#include <QHash>

// QFileSystemModel that tints entries by their git state (modified / added /
// untracked). The colors live in GitFileSystemModel.cpp so the ui-designer
// owns them in one place. Decoration icons come from FileIconProvider (the
// same provider that feeds the editor tab icons).
class GitFileSystemModel : public QFileSystemModel
{
    Q_OBJECT

public:
    using QFileSystemModel::QFileSystemModel;

    // Absolute path -> GitStatus::State.
    void setStatuses(const QHash<QString, int> &fileStates);

    QVariant data(const QModelIndex &index, int role) const override;

private:
    QHash<QString, int> m_states;
};
