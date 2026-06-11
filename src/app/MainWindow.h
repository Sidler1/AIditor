#pragma once

#include <QHash>
#include <QMainWindow>

#include "plugins/HostServices.h"

class QComboBox;
class QLabel;
class QSplitter;
class QStackedWidget;
class QTabWidget;
class QToolButton;
class AssistantDock;
class CommandPalette;
class EditorWidget;
class FileTreeDock;
class FindBar;
class FindInFilesDock;
class PluginHost;
class PluginProcess;
class WelcomeWidget;

class MainWindow : public QMainWindow, public HostServices {
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

    void openFile(const QString &path);
    int tabCount() const;
    // Shows the Explorer (rooted at folder) and Assistant docks; used by
    // --screenshot so UI review shots include the panels.
    void showAllPanels(const QString &folder);
    // Opens the find bar in replace mode with a prefilled term; used by
    // --screenshot so UI review shots include it with match highlights.
    void openFindForScreenshot(const QString &term);
    // Re-applies the persisted editor font / tab width to all open editors.
    void applyEditorSettings();
    // Reopens last session's folder and tabs; called on launch without files.
    void restoreSession();

    // HostServices (plugin-facing editor access)
    QString projectRootPath() const override;
    QString activeFilePath() const override;
    QString activeFileText() const override;
    QString selectedText() const override;
    void insertAtCursor(const QString &text) override;
    void showMessage(const QString &text) override;

public slots:
    void newFile();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private slots:
    void open();
    void openFolder();
    bool save();
    bool saveAs();
    void saveAll();
    void closeTab(int index);
    void reopenClosedTab();
    void installPlugin();
    void openSettings();
    void showFindBar(bool withReplace);
    void hideFindBar();
    void gotoLine();
    void updateCursorPosition();
    void updateWindowTitle();
    void updateLanguageBox();
    void updateEolButton();
    void updateEncodingLabel();
    void updateReadOnlyLabel();

private:
    QString tabTitle(const EditorWidget *editor) const;
    void refreshTabTitles();
    QList<QAction *> menuCommands() const; // every leaf command from the menu bar

    EditorWidget *currentEditor() const;
    EditorWidget *addEditorTab(const QString &path = {});
    bool maybeSave(EditorWidget *editor);
    void rebuildPluginsMenu();
    void saveSession();
    void recordRecent(const QString &key, const QString &path);
    void rebuildRecentMenus();
    void openDroppedUrls(const QList<QUrl> &urls);
    void openFolderPath(const QString &path); // shared folder-open logic
    void updateCentralView();                 // welcome page vs tab stack
    void applyZoom();                         // push m_zoom to every open editor

    // Editor groups (side-by-side split). m_tabs is the *active* group; m_groups
    // holds all (1 or 2). Most code uses currentEditor() → m_tabs and is split-
    // agnostic; "all open editors" work iterates allEditors().
    QTabWidget *configureGroup(QTabWidget *group);
    void setActiveGroup(QTabWidget *group);
    void syncToCurrentEditor();
    QTabWidget *groupOf(const EditorWidget *editor) const;
    QList<EditorWidget *> allEditors() const;
    void splitEditorRight();
    void closeTabIn(QTabWidget *group, int index);
    void collapseIfEmpty(QTabWidget *group);

    QTabWidget *m_tabs; // the active group
    QList<QTabWidget *> m_groups;
    QSplitter *m_editorSplitter = nullptr;
    QStackedWidget *m_centralStack = nullptr;
    WelcomeWidget *m_welcome = nullptr;
    FindBar *m_findBar = nullptr;
    QToolButton *m_cursorButton;
    QLabel *m_readOnlyLabel = nullptr;
    QLabel *m_branchLabel = nullptr;
    QLabel *m_encodingLabel = nullptr;
    QToolButton *m_eolButton = nullptr;
    QComboBox *m_languageBox;
    FileTreeDock *m_fileTree;
    FindInFilesDock *m_findInFiles = nullptr;
    CommandPalette *m_commandPalette = nullptr;
    PluginHost *m_pluginHost;
    AssistantDock *m_assistant;
    QMenu *m_pluginsMenu = nullptr;
    QMenu *m_recentFilesMenu = nullptr;
    QMenu *m_recentFoldersMenu = nullptr;
    QAction *m_actionInstallPlugin = nullptr;
    QHash<QString, QAction *> m_pluginActions;
    QString m_projectRoot;
    int m_zoom = 0;            // window-wide font-size delta
    int m_untitledCounter = 0; // numbers Untitled-1, Untitled-2, …
    QStringList m_closedTabs;  // recently closed file paths (reopen stack)
    // saveSession() is a no-op until restoreSession() ran or the user opened
    // a folder, so a quick `aiditor file.txt` launch can't wipe the saved
    // workspace session.
    bool m_sessionTracking = false;
    // Reopening last session's tabs must not reshuffle the Recent Files order.
    bool m_restoringSession = false;
};
