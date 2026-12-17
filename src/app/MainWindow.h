#pragma once

#include <QHash>
#include <QMainWindow>
#include <QPointer>
#include <QSet>

#include <memory>

#include "CommandPalette.h"
#include "NavigationHistory.h"
#include "ai/PackageBuilder.h"
#include "editor/EditorWidget.h"
#include "plugins/EditApproval.h"
#include "plugins/HostServices.h"

struct LspLocation;

class QAction;
class QActionGroup;
class QComboBox;
class QLabel;
class QPushButton;
class QSplitter;
class QStackedWidget;
class QTabBar;
class QTabWidget;
class QToolBar;
class QToolButton;
class ActionCommands;
class AssistantDock;
class ContextBuilder;
class DiffPreview;
class EditorWidget;
class FileTreeDock;
class FindBar;
class FindInFilesDock;
class LanguageFeatures;
class LocationsPanel;
class MemoryService;
class PluginHost;
class PluginProcess;
class QTimer;
class RecoveryStore;
class WelcomeWidget;

class MainWindow : public QMainWindow, public HostServices, private EditBuffers {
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
    // The window's plugin host; used by --screenshot to populate the Settings
    // dialog's Plugins page the same way openSettings() does.
    PluginHost *pluginHost() const
    {
        return m_pluginHost;
    }
    // Every leaf command from the menu bar but the recent paths and their
    // "Clear list"; public so --screenshot can fill
    // the Settings dialog's Keyboard page the same way openSettings() does.
    QList<QAction *> menuCommands() const;
    // Re-applies the persisted editor font / tab width to all open editors.
    void applyEditorSettings();
    // Reopens last session's folder and tabs; called on launch without files.
    void restoreSession();
    // Asks about the unsaved changes that windows which did not close normally
    // (a crash) left behind: Restore opens them as unsaved tabs, Discard deletes
    // them. Does nothing if there are none. Called once the window is shown.
    void offerRecovery();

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
    void showEvent(QShowEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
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
    void openMemory(); // the settings on the page "AI memory"
    void showSettings(bool memory);
    void showFindBar(bool withReplace);
    void hideFindBar();
    void gotoLine();
    void updateCursorPosition();
    void updateWindowTitle();
    void updateLanguageBox();
    void updateEolButton();
    void updateIndentButton();
    void updateEncodingLabel();
    void updateReadOnlyLabel();
    void updatePathLabel(); // text and tooltip of the current tab's path
    void updatePathLabelVisibility();

private:
    // Steps of the constructor, in this order. Later ones use what earlier ones create.
    void createCentralArea(); // welcome page, editor groups and find bar
    void connectFindBar();
    void createTabShortcuts();
    void createLeftDocks(); // Explorer and Search
    void createDockSwitcherHide();
    QMenu *createFileMenu();
    QMenu *createEditMenu();
    void createCodeActions(); // part of the Edit menu
    void createAssistant();   // plugins, memory, Assistant dock and suggested changes
    void connectAssistant();
    void createLocationsPanel(); // and what else the language servers report
    QMenu *createViewMenu();
    void addZoomActions(QMenu *menu);
    void addSplitActions(QMenu *menu);
    // "Go to file…" (Ctrl+P) into fileMenu, "Command palette…" (Ctrl+Shift+P) into viewMenu.
    void createCommandPalette(QMenu *fileMenu, QMenu *viewMenu);
    void createPluginsMenu();
    void createToolBar(const QList<QMenu *> &menus); // menus: behind the hamburger button
    QPushButton *createSearchButton(QToolBar *toolbar);
    void createLanguageBox();
    void createEolButton();
    void createIndentButton();
    void createStatusBar();
    void restoreLayout(); // window geometry and docks of the last session

    // EditBuffers (changes the user has accepted)
    std::optional<QString> bufferText(const QString &absolutePath) const override;
    bool applyEdit(const AcceptedEdit &edit) override;
    // The tab of a project file given by its canonical path, or nullptr.
    EditorWidget *editorForFile(const QString &absolutePath) const;

    QString tabTitle(const EditorWidget *editor) const;
    // Title and tooltip (the full path, or the name of an untitled file).
    void setTabLabel(QTabWidget *group, const EditorWidget *editor);
    void refreshTabTitles();

    EditorWidget *currentEditor() const;
    // Opens a project search hit and selects it (line, column 1-based). If the
    // file cannot be opened, no cursor moves.
    void openSearchHit(const QString &path, int line, int column, int length);
    EditorWidget *addEditorTab(const QString &path = {});
    void insertEditorTab(EditorWidget *editor); // wires it up and selects it
    bool maybeSave(EditorWidget *editor);
    void rebuildPluginsMenu();
    // Hands the project folder to every part that works on it. Restarts the plugins.
    void setProjectRoot(const QString &root);
    // Shows a place a language server has named, in its tab or a new one.
    void openLocation(const LspLocation &location);
    void showCommandPalette(CommandPalette::Mode mode);
    // Back and forward between the places of jumps (definition, references,
    // problems, search hits, go to line).
    std::optional<NavigationPlace> currentPlace() const;
    // Call after a jump: records the place before it if the cursor left it.
    void recordJump(const std::optional<NavigationPlace> &before);
    void navigate(bool forward);
    // Opens the file again if its tab was closed. False if it is gone.
    bool showPlace(const NavigationPlace &place);
    void updateNavigationActions();
    // Places in the editor's file follow lines inserted and removed above them.
    void trackPlaces(EditorWidget *editor);
    // What the placeholders of an AI action refer to now.
    TemplateContext templateContext() const;
    // What a run of the action with this input gets to see.
    PackageInput packageInput(const Action &action, const QString &input) const;
    // Puts the instruction of an AI action into the assistant's input. The user sends it.
    void startAiAction(const Action &action);
    void updateAiAvailability();
    void updateCodeActions();
    // Toggle comment: enabled when the current language has a line comment;
    // the line commands: when there is an editor.
    void updateCommentAction();
    void saveSession();
    // Recovery copies: written for the modified tabs whose text changed, a few
    // seconds after the last change; dropped when a tab is saved, its changes are
    // discarded or it is closed.
    void writeRecoveryCopies();
    void dropRecoveryCopy(EditorWidget *editor);
    QString recoveryId(const EditorWidget *editor);
    void recordRecent(const QString &key, const QString &path);
    void rebuildRecentMenus();
    // Queued, coalesced rebuildRecentMenus(): safe to call from inside a
    // recent action's own triggered() (a synchronous rebuild would delete the
    // emitting action while its emission is still on the stack).
    void scheduleRebuildRecentMenus();
    // (Re-)registers every leaf menu command on the window so the shortcut
    // accelerators fire with the menu bar hidden; drops (and deletes) the
    // previous generation a menu rebuild stranded.
    void registerWindowCommands();
    void openDroppedUrls(const QList<QUrl> &urls);
    void openFolderPath(const QString &path); // shared folder-open logic
    // The Explorer renamed oldPath (a file or folder): open tabs at or below it,
    // the session, Recent Files and Reopen Closed Tab take the new path.
    void followRename(const QString &oldPath, const QString &newPath);
    void updateCentralView();                 // welcome page vs tab stack
    void applyZoom();                         // push m_zoom to every open editor
    void applyDefaultDockSizes();             // Explorer/Search 260px, Assistant 340px
    void positionFindBar();                   // anchor the bar below the active tab bar
    // The editor under the open find bar starts its text below the bar; every
    // other editor, and all of them once the bar is closed, has no top margin.
    void updateFindBarMargins();
    void updateProjectButton();               // toolbar project widget text/tooltip
    // Overlays the hide chevron on the right edge of the Explorer|Search
    // switcher row, so the tabified left island keeps a single header.
    void positionDockSwitcherHide();
    // Per-tab close buttons double as the modified indicator (dot when dirty,
    // close glyph on the active/hovered tab); creates missing buttons lazily.
    void updateTabIndicators(QTabWidget *group);

    // Editor groups (side-by-side split). m_tabs is the *active* group; m_groups
    // holds all (1 or 2). Most code uses currentEditor() → m_tabs and is split-
    // agnostic; "all open editors" work iterates allEditors().
    QTabWidget *configureGroup(QTabWidget *group);
    void setActiveGroup(QTabWidget *group);
    void syncToCurrentEditor();
    QTabWidget *groupOf(const EditorWidget *editor) const;
    QList<EditorWidget *> allEditors() const;
    void splitEditorRight();
    QTabWidget *addRightGroup(); // the second group, empty
    // The group a file with this place opens in: the right group is made again
    // if the left one has tabs, else it goes to the left one.
    QTabWidget *groupForPlace(const EditorPlace &place);
    // The cursor, view and group of the editor.
    EditorPlace placeOf(const EditorWidget *editor) const;
    // Opens the file in the group of place and moves to place. A file that is
    // open already only gets selected.
    void openFileAt(const QString &path, const EditorPlace &place);
    void closeTabIn(QTabWidget *group, int index);
    void collapseIfEmpty(QTabWidget *group);

    QTabWidget *m_tabs; // the active group
    QList<QTabWidget *> m_groups;
    QSplitter *m_editorSplitter = nullptr;
    QStackedWidget *m_centralStack = nullptr;
    WelcomeWidget *m_welcome = nullptr;
    FindBar *m_findBar = nullptr;
    QPointer<EditorWidget> m_searchEditor; // the editor the search was last given to
    QToolButton *m_cursorButton;
    QLabel *m_readOnlyLabel = nullptr;
    QLabel *m_branchLabel = nullptr;
    QLabel *m_encodingLabel = nullptr;
    QLabel *m_pathLabel = nullptr;
    QToolButton *m_eolButton = nullptr;
    // "Spaces: 4" / "Tabs"; its menu sets the indent style of the current file.
    QToolButton *m_indentButton = nullptr;
    QActionGroup *m_indentChoices = nullptr; // Tabs, Spaces: 2/4/8
    QToolButton *m_projectButton = nullptr; // toolbar project/folder widget
    QToolButton *m_dockSwitcherHide = nullptr; // hide chevron on the dock switcher row
    QTabBar *m_leftDockTabBar = nullptr;       // observed Explorer|Search switcher
    QComboBox *m_languageBox;
    FileTreeDock *m_fileTree;
    FindInFilesDock *m_findInFiles = nullptr;
    CommandPalette *m_commandPalette = nullptr;
    PluginHost *m_pluginHost;
    ActionCommands *m_actionCommands;
    MemoryService *m_memory;
    ContextBuilder *m_contextBuilder;
    AssistantDock *m_assistant;
    EditApproval *m_editApproval; // suggested changes waiting for the user
    DiffPreview *m_diffPreview = nullptr;
    LanguageFeatures *m_languageFeatures;
    LocationsPanel *m_locations = nullptr; // references
    QList<QAction *> m_codeActions;        // need a language server
    QMenu *m_pluginsMenu = nullptr;
    QMenu *m_recentFilesMenu = nullptr;
    QMenu *m_recentFoldersMenu = nullptr;
    QAction *m_actionToggleComment = nullptr;
    QList<QAction *> m_lineActions; // move, duplicate, delete lines; need an editor
    QAction *m_actionBack = nullptr;
    QAction *m_actionForward = nullptr;
    NavigationHistory m_history;
    QAction *m_actionOpenFolder = nullptr;
    QAction *m_actionSettings = nullptr;
    QAction *m_actionInstallPlugin = nullptr;
    QHash<QString, QAction *> m_pluginActions;
    // Commands currently registered on the window (see registerWindowCommands).
    QList<QPointer<QAction>> m_windowCommands;
    bool m_recentRebuildQueued = false; // a queued recent-menus rebuild is pending
    QString m_projectRoot;
    int m_zoom = 0;            // window-wide font-size delta
    int m_untitledCounter = 0; // numbers Untitled-1, Untitled-2, …
    struct ClosedTab {
        QString path;
        EditorPlace place;
    };
    QList<ClosedTab> m_closedTabs; // recently closed files (reopen stack)
    // saveSession() is a no-op until restoreSession() ran or the user opened
    // a folder, so a quick `aiditor file.txt` launch can't wipe the saved
    // workspace session.
    bool m_sessionTracking = false;
    // Reopening last session's tabs must not reshuffle the Recent Files order.
    bool m_restoringSession = false;
    // Default dock sizes requested before the window was shown (see showEvent).
    bool m_applyDockSizesOnShow = false;
    bool m_pluginsStarted = false; // the enabled ones, when the window was first shown
    std::unique_ptr<RecoveryStore> m_recovery;
    QTimer *m_recoveryTimer = nullptr;
    QHash<const EditorWidget *, QString> m_recoveryIds;
    QSet<const EditorWidget *> m_recoveryPending; // changed since the last copy
    QSet<const EditorWidget *> m_recoveryCopied;  // have a copy
    quint64 m_lastRecoveryId = 0;
};
