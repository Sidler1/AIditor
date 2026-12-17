#pragma once

#include <QList>
#include <QPointer>
#include <QStringList>
#include <QWidget>

class QAction;
class QLineEdit;
class QListWidget;
class ProjectFileIndex;

// VSCode-style palette with two modes. Files (Ctrl+P): the files of the
// project, recent ones first, ranked by ProjectFileIndex; "name:42" opens the
// file at line 42. Commands (Ctrl+Shift+P, or '>' typed at the start): a
// fuzzy-filtered list of the commands; Enter triggers the selected one. A
// frameless popup over the main window. It does not own the actions.
class CommandPalette : public QWidget
{
    Q_OBJECT

public:
    enum class Mode { Files, Commands };

    explicit CommandPalette(QWidget *parent = nullptr);

    // Shows the palette in mode, the input empty (files) or holding ">"
    // (commands). commands: the actions command mode offers (enabled,
    // non-separator, with visible text). projectRoot: the folder whose files
    // are listed again now, in the background; until that is done the list
    // shows the files of the last listing. recentFiles: absolute paths, most
    // recent first; those that exist are listed even outside the project.
    void showPalette(Mode mode, const QList<QAction *> &commands, const QString &projectRoot,
                     const QStringList &recentFiles);

    // The mode the input is in: commands when it starts with '>'.
    Mode mode() const;

    // While the palette is open, the shortcuts of these actions switch it to
    // files and to commands.
    void setModeActions(QAction *files, QAction *commands);

    // The index the palette lists files with; its finished() refreshes the list.
    ProjectFileIndex *fileIndex() const { return m_index; }

signals:
    // A file was chosen: its absolute path, and the line typed after ':' (0: none).
    void fileChosen(const QString &path, int line);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    void refilter();
    void listFiles(const QString &text);
    void listCommands(const QString &query);
    void updateCandidates();
    void accept();
    void reposition();

    QLineEdit *m_input;
    QListWidget *m_list;
    QList<QAction *> m_actions;
    ProjectFileIndex *m_index;
    QString m_root;           // the project whose files m_listed holds
    QStringList m_listed;     // the last finished listing of m_root, relative paths
    QStringList m_recent;     // existing recent files: relative in m_root, else absolute
    QStringList m_candidates; // m_recent and m_listed without repeats
    int m_line = 0;           // the line typed after the name in file mode
    QPointer<QAction> m_filesAction;
    QPointer<QAction> m_commandsAction;
};
