#pragma once

#include <QDockWidget>
#include <QString>

#include "plugins/EditApproval.h"

class QLabel;
class QListWidget;
class QPushButton;
class QTimer;
class DiffView;

// Panel below the editor with the changes assistants suggest: the files on the
// left, the diff of the selected one with Accept and Reject on the right. It
// only shows what EditApproval holds and passes the user's decision on.
//
// Opens with the first suggestion, without taking the focus, and closes once
// everything is decided.
class DiffPreview : public QDockWidget {
    Q_OBJECT

public:
    explicit DiffPreview(EditApproval *approval, QWidget *parent = nullptr);

private:
    void refresh();
    void showChange(const EditApproval::Change &change);
    void updateButtons();

    EditApproval *m_approval;
    QList<EditApproval::Change> m_changes;
    QString m_path;     // of the file on screen; empty if there is none
    int m_revision = 0; // of the diff on screen

    QLabel *m_summary; // in the title bar
    QListWidget *m_files;
    QLabel *m_pathLabel;
    QLabel *m_details;
    QLabel *m_note;
    DiffView *m_view;
    QPushButton *m_reject;
    QPushButton *m_update;
    QPushButton *m_accept;
    QTimer *m_settle; // running: the diff is too new to decide about it
};
