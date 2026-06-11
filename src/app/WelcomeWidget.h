#pragma once

#include <QWidget>

class QListWidget;

// Shown in the central area when no editor tab is open (VSCode-style welcome):
// quick actions plus the recent files/folders lists. Pure UI — it emits intent
// signals that MainWindow routes to the real open/new actions.
class WelcomeWidget : public QWidget
{
    Q_OBJECT

public:
    explicit WelcomeWidget(QWidget *parent = nullptr);

    // Reload the recent lists from QSettings (call before showing).
    void refresh();

signals:
    void newFileRequested();
    void openFileRequested();
    void openFolderRequested();
    void recentFileChosen(const QString &path);
    void recentFolderChosen(const QString &path);

private:
    QListWidget *m_recentFiles;
    QListWidget *m_recentFolders;
    QWidget *m_recentColumn = nullptr; // hidden when there is no history yet
};
