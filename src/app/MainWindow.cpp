#include "MainWindow.h"

#include "AssistantDock.h"
#include "CommandPalette.h"
#include "DockTitleBar.h"
#include "FileIconProvider.h"
#include "FileTreeDock.h"
#include "FindBar.h"
#include "FindInFilesDock.h"
#include "SettingsDialog.h"
#include "WelcomeWidget.h"
#include "ai/ContextBuilder.h"
#include "ai/MemoryService.h"
#include "editor/EditorWidget.h"
#include "editor/Language.h"
#include "editor/LanguageFeatures.h"
#include "editor/RecoveryStore.h"
#include "editor/TextPositions.h"
#include "plugins/LineDiff.h"
#include "plugins/PathConfinement.h"
#include "plugins/PluginHost.h"
#include "plugins/PluginInstaller.h"
#include "plugins/PluginManifest.h"
#include "plugins/PluginProcess.h"
#include "ui/ActionCommands.h"
#include "ui/DiffPreview.h"
#include "ui/LocationsPanel.h"

#include <QActionGroup>
#include <QCloseEvent>
#include <QComboBox>
#include <QCursor>
#include <QDir>
#include <QDragEnterEvent>
#include <QEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QInputDialog>
#include <QVBoxLayout>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QScopeGuard>
#include <QSettings>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStyle>
#include <QTabBar>
#include <QTabWidget>
#include <QTextBlock>
#include <QTextDocument>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>

#include <algorithm>
#include <functional>
#include <memory>
#include <utility>

namespace {

// Editor tabs show the whole name up to kMaxTabWidth; a longer name is
// elided in the middle (the elide mode of the group), so its ending stays.
// Tabs never shrink below that: the strip scrolls instead.
class EditorTabBar : public QTabBar {
public:
    static constexpr int kMaxTabWidth = 200;

    explicit EditorTabBar(QWidget *parent)
        : QTabBar(parent)
    {
        setObjectName(QStringLiteral("editorTabBar"));
    }

protected:
    QSize tabSizeHint(int index) const override
    {
        QSize size = QTabBar::tabSizeHint(index);
        size.setWidth(qMin(size.width(), kMaxTabWidth));
        return size;
    }

    QSize minimumTabSizeHint(int index) const override { return tabSizeHint(index); }
};

// QTabWidget::setTabBar is protected.
class EditorTabWidget : public QTabWidget {
public:
    explicit EditorTabWidget(QWidget *parent)
        : QTabWidget(parent)
    {
        setTabBar(new EditorTabBar(this));
    }
};

// Tab close button that doubles as the modified indicator (IntelliJ style):
// a dot while the document is dirty, the close glyph on hover or on the
// active tab, and nothing at all on clean unselected tabs.
class TabCloseButton : public QToolButton {
public:
    explicit TabCloseButton(QWidget *parent)
        : QToolButton(parent)
    {
        setObjectName(QStringLiteral("tabCloseButton"));
        setAutoRaise(true);
        setFocusPolicy(Qt::NoFocus);
        setFixedSize(18, 18);
        setIconSize(QSize(12, 12));
        setToolTip(QObject::tr("Close tab"));
    }

    void setState(bool modified, bool selected)
    {
        m_modified = modified;
        m_selected = selected;
        updateIcon();
    }

protected:
    void enterEvent(QEnterEvent *event) override
    {
        m_hover = true;
        updateIcon();
        QToolButton::enterEvent(event);
    }

    void leaveEvent(QEvent *event) override
    {
        m_hover = false;
        updateIcon();
        QToolButton::leaveEvent(event);
    }

private:
    void updateIcon()
    {
        if (m_hover)
            setIcon(QIcon(QStringLiteral(":/theme/icons/close.svg")));
        else if (m_modified)
            setIcon(QIcon(QStringLiteral(":/theme/icons/dot.svg")));
        else if (m_selected)
            setIcon(QIcon(QStringLiteral(":/theme/icons/close-dim.svg")));
        else
            setIcon(QIcon()); // calm: no glyph on clean unselected tabs
    }

    bool m_modified = false;
    bool m_selected = false;
    bool m_hover = false;
};

// Bundled monochrome icons keep the chrome consistent across platforms
// (system icon themes are colorful and clash with the flat dark chrome).
QIcon themeIcon(const char *name)
{
    return QIcon(QStringLiteral(":/theme/icons/") + QLatin1String(name) + QStringLiteral(".svg"));
}

// Recovery copies are written this long after the last change of the text.
constexpr int kRecoveryDelayMs = 3000;

// The file is not the one the copy was made against: another time or size, or
// it was created or deleted since.
bool changedOnDiskSince(const RecoveryStore::Origin &origin)
{
    const QFileInfo file(origin.path);
    if (!origin.diskModified.isValid() || !file.exists())
        return origin.diskModified.isValid() != file.exists();
    return file.size() != origin.diskSize ||
           file.lastModified().toMSecsSinceEpoch() != origin.diskModified.toMSecsSinceEpoch();
}

} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , m_tabs(new EditorTabWidget(this))
    , m_cursorButton(new QToolButton(this))
    , m_languageBox(new QComboBox(this))
    , m_fileTree(new FileTreeDock(this))
    , m_pluginHost(new PluginHost(this, this))
    , m_actionCommands(new ActionCommands(this))
    , m_contextBuilder(new ContextBuilder(this))
    , m_assistant(nullptr)
    , m_editApproval(new EditApproval(this, this))
    , m_languageFeatures(new LanguageFeatures(this))
    , m_recovery(std::make_unique<RecoveryStore>())
    , m_recoveryTimer(new QTimer(this))
{
    // One timer for all tabs, restarted by each change: the text is copied only
    // when it fires, never per key.
    m_recoveryTimer->setSingleShot(true);
    m_recoveryTimer->setInterval(kRecoveryDelayMs);
    connect(m_recoveryTimer, &QTimer::timeout, this, &MainWindow::writeRecoveryCopies);

    createCentralArea();
    connectFindBar();
    createTabShortcuts();
    createLeftDocks();
    QMenu *fileMenu = createFileMenu();
    QMenu *editMenu = createEditMenu();
    createAssistant();
    connectAssistant();
    createLocationsPanel();
    QMenu *viewMenu = createViewMenu();
    createCommandPalette(fileMenu, viewMenu);
    createPluginsMenu();
    createToolBar({fileMenu, editMenu, viewMenu, m_pluginsMenu});
    createLanguageBox();
    createEolButton();
    createIndentButton();
    createStatusBar();
    setAcceptDrops(true);
    restoreLayout();
    syncToCurrentEditor(); // hides the file-state status items (no editor yet)
    updateCentralView();   // welcome page until a tab is opened/restored

    // Apply persisted keyboard-shortcut overrides now that all actions exist.
    SettingsDialog::applyShortcutOverrides(menuCommands());
}

void MainWindow::createCentralArea()
{
    configureGroup(m_tabs); // m_tabs is the first (and active) editor group
    m_groups.append(m_tabs);

    // Island layout: the window background is the (lighter) canvas plane and
    // every panel floats on it. The 4px outer gutter is invisible on the
    // chrome bars (they share the canvas color) but lets the islands breathe.
    setContentsMargins(4, 4, 4, 4);
    // Explorer|Search switcher on top of the left panel (JetBrains header).
    setTabPosition(Qt::LeftDockWidgetArea, QTabWidget::North);

    // The find bar overlays the top of the active editor group, below its tab
    // bar (VSCode/IntelliJ placement); positionFindBar() keeps it anchored.
    m_findBar = new FindBar(this);
    m_findBar->hide();

    // The central area swaps between the welcome page (no tabs open) and the
    // editor splitter (one or two side-by-side groups).
    m_welcome = new WelcomeWidget(this);
    // Ignored: the (usually hidden) welcome page must not inflate the central
    // stack's minimum width — that pins the docks at their minimum sizes.
    m_welcome->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    connect(m_welcome, &WelcomeWidget::newFileRequested, this, &MainWindow::newFile);
    connect(m_welcome, &WelcomeWidget::openFileRequested, this, &MainWindow::open);
    connect(m_welcome, &WelcomeWidget::openFolderRequested, this, &MainWindow::openFolder);
    connect(m_welcome, &WelcomeWidget::recentFileChosen, this, &MainWindow::openFile);
    connect(m_welcome, &WelcomeWidget::recentFolderChosen, this, [this](const QString &path) {
        openFolderPath(path);
    });

    m_editorSplitter = new QSplitter(Qt::Horizontal, this);
    m_editorSplitter->setChildrenCollapsible(false);
    m_editorSplitter->addWidget(m_tabs);

    m_centralStack = new QStackedWidget(this);
    m_centralStack->addWidget(m_welcome);        // index 0
    m_centralStack->addWidget(m_editorSplitter); // index 1

    setCentralWidget(m_centralStack);
}

void MainWindow::connectFindBar()
{
    connect(m_findBar, &FindBar::searchChanged, this,
            [this](const QString &term, bool caseSensitive, bool wholeWord, bool regex) {
                if (auto *editor = currentEditor()) {
                    editor->setSearchTerm(term, caseSensitive, wholeWord, regex);
                    // Select the first match right away so the count reads
                    // "1/N" from the first keystroke. Re-anchor at the current
                    // selection start so extending the term keeps the same
                    // match instead of skipping past it.
                    QTextCursor cursor = editor->textCursor();
                    if (cursor.hasSelection()) {
                        cursor.setPosition(cursor.selectionStart());
                        editor->setTextCursor(cursor);
                    }
                    editor->findNextMatch(false);
                }
            });
    connect(m_findBar, &FindBar::findRequested, this, [this](bool backward) {
        if (auto *editor = currentEditor())
            editor->findNextMatch(backward);
    });
    connect(m_findBar, &FindBar::replaceRequested, this, [this](const QString &replacement) {
        if (auto *editor = currentEditor())
            editor->replaceCurrent(replacement);
    });
    connect(m_findBar, &FindBar::replaceAllRequested, this, [this](const QString &replacement) {
        if (auto *editor = currentEditor()) {
            const int count = editor->replaceAll(replacement);
            statusBar()->showMessage(tr("Replaced %n occurrence(s)", nullptr, count), 4000);
        }
    });
    connect(m_findBar, &FindBar::closeRequested, this, &MainWindow::hideFindBar);
}

void MainWindow::createTabShortcuts()
{
    // Ctrl+PgDown / Ctrl+PgUp cycle tabs within the active group.
    const auto cycleTab = [this](int delta) {
        const int count = m_tabs->count();
        if (count > 1)
            m_tabs->setCurrentIndex((m_tabs->currentIndex() + delta + count) % count);
    };
    auto *nextTab = new QAction(this);
    nextTab->setShortcut(QKeySequence(QStringLiteral("Ctrl+PgDown")));
    connect(nextTab, &QAction::triggered, this, [cycleTab] { cycleTab(1); });
    addAction(nextTab);
    auto *prevTab = new QAction(this);
    prevTab->setShortcut(QKeySequence(QStringLiteral("Ctrl+PgUp")));
    connect(prevTab, &QAction::triggered, this, [cycleTab] { cycleTab(-1); });
    addAction(prevTab);
}

void MainWindow::createLeftDocks()
{
    addDockWidget(Qt::LeftDockWidgetArea, m_fileTree);
    m_fileTree->setMinimumWidth(200);
    m_fileTree->hide();
    connect(m_fileTree, &FileTreeDock::fileActivated, this, &MainWindow::openFile);
    connect(m_fileTree, &FileTreeDock::renamed, this, &MainWindow::followRename);

    m_findInFiles = new FindInFilesDock(this);
    addDockWidget(Qt::LeftDockWidgetArea, m_findInFiles);
    m_findInFiles->setMinimumWidth(200);
    m_findInFiles->hide();
    // Explorer and Search share the left edge as switchable tabs (JetBrains
    // tool-window behavior) instead of stacking and squashing each other.
    tabifyDockWidget(m_fileTree, m_findInFiles);
    connect(m_findInFiles, &FindInFilesDock::openLocation, this, &MainWindow::openSearchHit);
    // Modified tabs are searched in their text. Copied when a search starts,
    // never while typing; untitled tabs are not project files.
    m_findInFiles->setUnsavedTexts([this] {
        QHash<QString, QString> texts;
        for (const EditorWidget *editor : allEditors()) {
            if (!editor->filePath().isEmpty() && editor->document()->isModified())
                texts.insert(editor->filePath(), editor->toPlainText());
        }
        return texts;
    });
    createDockSwitcherHide();
    connect(m_fileTree, &FileTreeDock::branchChanged, this, [this](const QString &branch) {
        // Rich text so the themed 12px branch icon precedes the name.
        m_branchLabel->setText(
            branch.isEmpty()
                ? QString()
                : QStringLiteral(
                      "<img src=':/theme/icons/branch.svg' width='12' height='12'/> %1")
                      .arg(branch.toHtmlEscaped()));
        m_branchLabel->setVisible(!branch.isEmpty());
    });
}

void MainWindow::createDockSwitcherHide()
{
    // Hide chevron for the tabified left island: while the Explorer|Search
    // switcher is the island's (single) header, the docks' own title bars
    // collapse and this button takes over on the switcher row's right edge.
    m_dockSwitcherHide = new QToolButton(this);
    m_dockSwitcherHide->setObjectName(QStringLiteral("dockHideButton"));
    m_dockSwitcherHide->setAutoRaise(true);
    m_dockSwitcherHide->setFocusPolicy(Qt::NoFocus);
    m_dockSwitcherHide->setIcon(QIcon(QStringLiteral(":/theme/icons/chevron-left.svg")));
    m_dockSwitcherHide->setIconSize(QSize(16, 16));
    m_dockSwitcherHide->setFixedSize(24, 24);
    m_dockSwitcherHide->setToolTip(tr("Hide"));
    m_dockSwitcherHide->hide();
    connect(m_dockSwitcherHide, &QToolButton::clicked, this, [this] {
        m_fileTree->hide();
        m_findInFiles->hide();
    });

    // When only one of Explorer/Search is shown there is no switcher tab bar
    // above it, so the title row becomes the island's rounded top (the
    // stylesheet keys on the property). While both are shown, the switcher is
    // the island's only header: the title rows collapse to 0px (a dock title
    // widget cannot be removed) and the hide chevron overlays the switcher.
    const auto updateDockCorners = [this] {
        const bool tabbed = !m_fileTree->isHidden() && !m_findInFiles->isHidden();
        const QList<QDockWidget *> leftDocks = {m_fileTree, m_findInFiles};
        for (QDockWidget *dock : leftDocks) {
            QWidget *bar = dock->titleBarWidget();
            if (auto *title = qobject_cast<DockTitleBar *>(bar))
                title->setCompact(tabbed);
            if (bar && bar->property("roundedTop").toBool() == tabbed) {
                bar->setProperty("roundedTop", !tabbed);
                bar->style()->unpolish(bar);
                bar->style()->polish(bar);
            }
        }
        // After the dock layout settles (the switcher tab bar is created and
        // placed lazily by QMainWindow).
        QTimer::singleShot(0, this, &MainWindow::positionDockSwitcherHide);
    };
    connect(m_fileTree, &QDockWidget::visibilityChanged, this, updateDockCorners);
    connect(m_findInFiles, &QDockWidget::visibilityChanged, this, updateDockCorners);
    updateDockCorners();
}

QMenu *MainWindow::createFileMenu()
{
    auto *actionNew = new QAction(themeIcon("new-file"), tr("&New"), this);
    actionNew->setShortcut(QKeySequence::New);
    connect(actionNew, &QAction::triggered, this, &MainWindow::newFile);

    auto *actionOpen = new QAction(themeIcon("folder"), tr("&Open…"), this);
    actionOpen->setShortcut(QKeySequence::Open);
    connect(actionOpen, &QAction::triggered, this, &MainWindow::open);

    m_actionOpenFolder = new QAction(themeIcon("folder-open"), tr("Open &folder…"), this);
    // VSCode's Open Folder chord; Ctrl+Shift+O is reserved for Go to Symbol.
    m_actionOpenFolder->setShortcut(QKeySequence(QStringLiteral("Ctrl+K, Ctrl+O")));
    connect(m_actionOpenFolder, &QAction::triggered, this, &MainWindow::openFolder);

    auto *actionSave = new QAction(themeIcon("save"), tr("&Save"), this);
    actionSave->setShortcut(QKeySequence::Save);
    connect(actionSave, &QAction::triggered, this, &MainWindow::save);

    auto *actionSaveAs = new QAction(tr("Save &as…"), this);
    actionSaveAs->setShortcut(QKeySequence::SaveAs);
    connect(actionSaveAs, &QAction::triggered, this, &MainWindow::saveAs);

    auto *actionSaveAll = new QAction(tr("Save a&ll"), this);
    // QKeySequence::SaveAs already claims Ctrl+Shift+S on Linux.
    actionSaveAll->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+S")));
    connect(actionSaveAll, &QAction::triggered, this, &MainWindow::saveAll);

    auto *actionCloseTab = new QAction(tr("&Close tab"), this);
    // Plural: QKeySequence::Close is {Ctrl+F4, Ctrl+W} on Linux but
    // setShortcut would bind only the first — Ctrl+W is the expected one.
    actionCloseTab->setShortcuts(QKeySequence::Close);
    connect(actionCloseTab, &QAction::triggered, this,
            [this] { closeTab(m_tabs->currentIndex()); });

    auto *actionReopenTab = new QAction(tr("Reopen closed tab"), this);
    actionReopenTab->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+T")));
    connect(actionReopenTab, &QAction::triggered, this, &MainWindow::reopenClosedTab);

    m_actionSettings = new QAction(themeIcon("gear"), tr("Se&ttings…"), this);
    // Preferences resolves to a media key on Linux; Ctrl+, is the convention.
    m_actionSettings->setShortcuts(
        {QKeySequence(QStringLiteral("Ctrl+,")), QKeySequence(QKeySequence::Preferences)});
    connect(m_actionSettings, &QAction::triggered, this, &MainWindow::openSettings);

    auto *actionQuit = new QAction(tr("&Quit"), this);
    actionQuit->setShortcuts(
        {QKeySequence(QStringLiteral("Ctrl+Q")), QKeySequence(QKeySequence::Quit)});
    connect(actionQuit, &QAction::triggered, this, &QWidget::close);

    m_actionInstallPlugin = new QAction(themeIcon("install"), tr("&Install plugin…"), this);
    connect(m_actionInstallPlugin, &QAction::triggered, this, &MainWindow::installPlugin);

    auto *fileMenu = menuBar()->addMenu(tr("&File"));
    fileMenu->addActions({actionNew, actionOpen, m_actionOpenFolder});
    m_recentFilesMenu = fileMenu->addMenu(tr("Recent f&iles"));
    m_recentFoldersMenu = fileMenu->addMenu(tr("Recent fo&lders"));
    fileMenu->addActions({actionSave, actionSaveAs, actionSaveAll});
    fileMenu->addSeparator();
    fileMenu->addActions({actionCloseTab, actionReopenTab});
    rebuildRecentMenus();
    fileMenu->addSeparator();
    fileMenu->addAction(m_actionSettings);
    fileMenu->addAction(actionQuit);
    return fileMenu;
}

QMenu *MainWindow::createEditMenu()
{
    // Edit actions act on the focused editor; QPlainTextEdit already binds the
    // standard shortcuts itself, so the menu entries skip shortcut ownership
    // (menu shortcuts would fire instead of the widget and steal them from
    // line edits in the find bar / assistant).
    const auto editorAction = [this](const QString &text, void (QPlainTextEdit::*slot)(),
                                     const QKeySequence &shortcutHint) {
        auto *action = new QAction(text, this);
        action->setShortcut(shortcutHint);
        action->setShortcutContext(Qt::WidgetShortcut); // display only
        connect(action, &QAction::triggered, this, [this, slot] {
            if (auto *editor = currentEditor())
                (editor->*slot)();
        });
        return action;
    };
    auto *actionUndo = editorAction(tr("&Undo"), &QPlainTextEdit::undo, QKeySequence::Undo);
    auto *actionRedo = editorAction(tr("&Redo"), &QPlainTextEdit::redo, QKeySequence::Redo);
    auto *actionCut = editorAction(tr("Cu&t"), &QPlainTextEdit::cut, QKeySequence::Cut);
    auto *actionCopy = editorAction(tr("&Copy"), &QPlainTextEdit::copy, QKeySequence::Copy);
    auto *actionPaste = editorAction(tr("&Paste"), &QPlainTextEdit::paste, QKeySequence::Paste);
    auto *actionSelectAll =
        editorAction(tr("Select &all"), &QPlainTextEdit::selectAll, QKeySequence::SelectAll);

    m_actionToggleComment = new QAction(tr("Toggle line co&mment"), this);
    m_actionToggleComment->setShortcut(QKeySequence(QStringLiteral("Ctrl+/")));
    connect(m_actionToggleComment, &QAction::triggered, this, [this] {
        if (auto *editor = currentEditor())
            editor->toggleLineComment();
    });

    // Line commands, with the keys of VSCode.
    const auto lineAction = [this](const QString &text, const char *key,
                                   void (EditorWidget::*command)()) {
        auto *action = new QAction(text, this);
        action->setShortcut(QKeySequence(QString::fromLatin1(key)));
        connect(action, &QAction::triggered, this, [this, command] {
            if (auto *editor = currentEditor())
                (editor->*command)();
        });
        m_lineActions.append(action);
        return action;
    };
    lineAction(tr("Move line u&p"), "Alt+Up", &EditorWidget::moveLinesUp);
    lineAction(tr("Move line do&wn"), "Alt+Down", &EditorWidget::moveLinesDown);
    lineAction(tr("Duplicate &line"), "Shift+Alt+Down", &EditorWidget::duplicateLines);
    lineAction(tr("&Delete line"), "Ctrl+Shift+K", &EditorWidget::deleteLines);

    auto *actionFind = new QAction(tr("&Find…"), this);
    actionFind->setShortcut(QKeySequence::Find);
    connect(actionFind, &QAction::triggered, this, [this] { showFindBar(false); });
    auto *actionReplace = new QAction(tr("&Replace…"), this);
    actionReplace->setShortcut(QKeySequence::Replace);
    connect(actionReplace, &QAction::triggered, this, [this] { showFindBar(true); });
    // F3 / Shift+F3 keep working after the find bar is closed: re-apply the
    // term the bar still remembers, then navigate (VSCode/Sublime behavior).
    const auto findAgain = [this](bool backward) {
        auto *editor = currentEditor();
        if (!editor || m_findBar->searchTerm().isEmpty())
            return;
        editor->setSearchTerm(m_findBar->searchTerm(), m_findBar->caseSensitive(),
                              m_findBar->wholeWord(), m_findBar->regex());
        editor->findNextMatch(backward);
    };
    auto *actionFindNext = new QAction(tr("Find &next"), this);
    actionFindNext->setShortcut(QKeySequence::FindNext);
    connect(actionFindNext, &QAction::triggered, this, [findAgain] { findAgain(false); });
    auto *actionFindPrevious = new QAction(tr("Find &previous"), this);
    actionFindPrevious->setShortcut(QKeySequence::FindPrevious);
    connect(actionFindPrevious, &QAction::triggered, this, [findAgain] { findAgain(true); });
    auto *actionFindInFiles = new QAction(tr("Find in &files…"), this);
    actionFindInFiles->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+F")));
    connect(actionFindInFiles, &QAction::triggered, this, [this] {
        m_findInFiles->show();
        m_findInFiles->raise();
        m_findInFiles->focusInput();
    });

    auto *actionGotoLine = new QAction(tr("&Go to line…"), this);
    actionGotoLine->setShortcut(QKeySequence(QStringLiteral("Ctrl+G")));
    connect(actionGotoLine, &QAction::triggered, this, &MainWindow::gotoLine);

    // JetBrains keys first (the menu shows them), then those of VSCode.
    m_actionBack = new QAction(tr("Go bac&k"), this);
    m_actionBack->setShortcuts({QKeySequence(QStringLiteral("Ctrl+Alt+Left")),
                                QKeySequence(QStringLiteral("Alt+Left"))});
    connect(m_actionBack, &QAction::triggered, this, [this] { navigate(false); });
    m_actionForward = new QAction(tr("Go for&ward"), this);
    m_actionForward->setShortcuts({QKeySequence(QStringLiteral("Ctrl+Alt+Right")),
                                   QKeySequence(QStringLiteral("Alt+Right"))});
    connect(m_actionForward, &QAction::triggered, this, [this] { navigate(true); });
    updateNavigationActions();

    createCodeActions();
    auto *actionRestartServers = new QAction(tr("Restart &language servers"), this);
    connect(actionRestartServers, &QAction::triggered, m_languageFeatures,
            &LanguageFeatures::restart);

    auto *editMenu = menuBar()->addMenu(tr("&Edit"));
    editMenu->addActions({actionUndo, actionRedo});
    editMenu->addSeparator();
    editMenu->addActions({actionCut, actionCopy, actionPaste, actionSelectAll});
    editMenu->addSeparator();
    editMenu->addAction(m_actionToggleComment);
    editMenu->addActions(m_lineActions);
    editMenu->addSeparator();
    editMenu->addActions({actionFind, actionReplace, actionFindNext, actionFindPrevious});
    editMenu->addAction(actionFindInFiles);
    editMenu->addSeparator();
    editMenu->addActions({actionGotoLine, m_actionBack, m_actionForward});
    editMenu->addActions(m_codeActions);
    editMenu->addAction(actionRestartServers);
    return editMenu;
}

void MainWindow::createCodeActions()
{
    // JetBrains keys first (the menu shows them), then those of VSCode.
    const auto searchAtCaret = [this](LanguageFeatures::Search what) {
        if (auto *editor = currentEditor())
            m_languageFeatures->search(
                what, editor,
                TextPositions::symbolOffset(editor->document(), editor->textCursor().position()));
    };
    auto *actionDefinition = new QAction(tr("Go to &definition"), this);
    actionDefinition->setShortcuts(
        {QKeySequence(QStringLiteral("Ctrl+B")), QKeySequence(QStringLiteral("F12"))});
    connect(actionDefinition, &QAction::triggered, this,
            [searchAtCaret] { searchAtCaret(LanguageFeatures::Search::Definition); });
    auto *actionReferences = new QAction(tr("Find r&eferences"), this);
    actionReferences->setShortcuts(
        {QKeySequence(QStringLiteral("Alt+F7")), QKeySequence(QStringLiteral("Shift+F12"))});
    connect(actionReferences, &QAction::triggered, this,
            [searchAtCaret] { searchAtCaret(LanguageFeatures::Search::References); });
    auto *actionNextProblem = new QAction(tr("Go to next pro&blem"), this);
    actionNextProblem->setShortcuts(
        {QKeySequence(QStringLiteral("F2")), QKeySequence(QStringLiteral("F8"))});
    connect(actionNextProblem, &QAction::triggered, this, [this] {
        auto *editor = currentEditor();
        if (!editor)
            return;
        const std::optional<NavigationPlace> before = currentPlace();
        const QString problem = editor->gotoNextDiagnostic().simplified();
        recordJump(before);
        statusBar()->showMessage(problem.isEmpty() ? tr("No problems in this file") : problem,
                                 8000);
    });
    auto *actionComplete = new QAction(tr("Show &completions"), this);
    actionComplete->setShortcut(QKeySequence(QStringLiteral("Ctrl+Space")));
    connect(actionComplete, &QAction::triggered, this, [this] {
        if (auto *editor = currentEditor())
            editor->requestCompletion();
    });
    m_codeActions = {actionComplete, actionDefinition, actionReferences, actionNextProblem};
}

void MainWindow::createAssistant()
{
    m_pluginHost->discoverPlugins();
    m_memory = new MemoryService(m_pluginHost, MemoryStore::defaultDataDir(), this);
    m_assistant = new AssistantDock(m_pluginHost, this);
    m_assistant->setMemory(m_memory);
    connect(m_assistant, &AssistantDock::memoryRequested, this, &MainWindow::openMemory);
    addDockWidget(Qt::RightDockWidgetArea, m_assistant);
    m_assistant->setMinimumWidth(280);
    m_assistant->hide();
    // Empty-state "Enable an assistant plugin" link opens the Plugins menu.
    connect(m_assistant, &AssistantDock::pluginsMenuRequested, this,
            [this] { m_pluginsMenu->popup(QCursor::pos()); });

    // Changes an assistant suggests: shown below the editor while there are any.
    m_diffPreview = new DiffPreview(m_editApproval, this);
    addDockWidget(Qt::BottomDockWidgetArea, m_diffPreview);
    m_diffPreview->hide();
}

void MainWindow::connectAssistant()
{
    connect(m_pluginHost, &PluginHost::editProposed, this, [this](const EditProposal &proposal) {
        m_editApproval->propose(proposal, m_pluginHost->takeEditAnswer());
    });

    connect(m_actionCommands, &ActionCommands::triggered, this, &MainWindow::startAiAction);
    m_assistant->setChatSource([this](const QString &text) -> std::optional<PackageInput> {
        const std::optional<Action> chat = m_actionCommands->action(QStringLiteral("chat"));
        return chat ? std::optional(packageInput(*chat, text)) : std::nullopt;
    });
    m_assistant->setContextSource(
        [this](const PackageInput &input, const ContextBuilder::Handler &handler) {
            LspClient *server = m_languageFeatures->clientFor(input.context.filePath, input.text);
            m_contextBuilder->request(input, input.languageId, server, handler);
        });
    connect(m_assistant, &AssistantDock::runDiscarded, m_editApproval, &EditApproval::discardRun);
    connect(m_actionCommands, &ActionCommands::message, this, &MainWindow::showMessage);
    connect(m_pluginHost, &PluginHost::pluginStarted, this, &MainWindow::updateAiAvailability);
    connect(m_pluginHost, &PluginHost::pluginStopped, this, &MainWindow::updateAiAvailability);
}

void MainWindow::createLocationsPanel()
{
    m_locations = new LocationsPanel(this);
    addDockWidget(Qt::BottomDockWidgetArea, m_locations);
    m_locations->hide();
    connect(m_locations, &LocationsPanel::activated, this, &MainWindow::openLocation);
    connect(m_languageFeatures, &LanguageFeatures::message, this, &MainWindow::showMessage);
    connect(m_languageFeatures, &LanguageFeatures::availabilityChanged, this,
            &MainWindow::updateCodeActions);
    connect(m_languageFeatures, &LanguageFeatures::found, this,
            [this](LanguageFeatures::Search what, EditorWidget *editor, const QString &symbol,
                   const QList<LspLocation> &places) {
                if (editor != currentEditor())
                    return; // the user has gone on to another file
                const bool definition = what == LanguageFeatures::Search::Definition;
                if (definition && places.size() == 1) {
                    openLocation(places.first());
                    return;
                }
                QHash<QString, QString> openTexts;
                for (const EditorWidget *open : allEditors()) {
                    if (!open->filePath().isEmpty())
                        openTexts.insert(QDir::cleanPath(open->filePath()), open->exactText());
                }
                m_locations->showLocations(
                    (definition ? tr("Definitions of “%1”") : tr("References to “%1”")).arg(symbol),
                    places, openTexts);
            });
}

QMenu *MainWindow::createViewMenu()
{
    // Dock toggles carry a brighter QIcon::On variant: checked state reads as
    // a lit icon + accent underline (styled by objectName), not a filled pill.
    QAction *explorerToggle = m_fileTree->toggleViewAction();
    QIcon explorerIcon = themeIcon("files");
    explorerIcon.addFile(QStringLiteral(":/theme/icons/files-on.svg"), QSize(), QIcon::Normal,
                         QIcon::On);
    explorerToggle->setIcon(explorerIcon);
    QAction *assistantToggle = m_assistant->toggleViewAction();
    QIcon assistantIcon = themeIcon("chat");
    assistantIcon.addFile(QStringLiteral(":/theme/icons/chat-on.svg"), QSize(), QIcon::Normal,
                          QIcon::On);
    assistantToggle->setIcon(assistantIcon);

    auto *actionRevealActive = new QAction(tr("Reveal active file in Explorer"), this);
    connect(actionRevealActive, &QAction::triggered, this, [this] {
        const QString path = activeFilePath();
        if (path.isEmpty())
            return;
        if (m_fileTree->isHidden())
            m_fileTree->show();
        m_fileTree->revealPath(path);
    });

    auto *viewMenu = menuBar()->addMenu(tr("&View"));
    viewMenu->addAction(explorerToggle);
    viewMenu->addAction(assistantToggle);
    viewMenu->addAction(m_diffPreview->toggleViewAction());
    viewMenu->addAction(m_locations->toggleViewAction());
    viewMenu->addSeparator();
    viewMenu->addAction(actionRevealActive);
    viewMenu->addSeparator();
    auto *actionWordWrap = new QAction(tr("&Word wrap"), this);
    actionWordWrap->setShortcut(QKeySequence(QStringLiteral("Alt+Z")));
    actionWordWrap->setCheckable(true);
    actionWordWrap->setChecked(
        QSettings().value(QStringLiteral("editor/wordWrap"), false).toBool());
    connect(actionWordWrap, &QAction::toggled, this, [this](bool on) {
        QSettings().setValue(QStringLiteral("editor/wordWrap"), on);
        for (EditorWidget *editor : allEditors())
            editor->setWordWrap(on);
    });
    viewMenu->addAction(actionWordWrap);
    viewMenu->addSeparator();
    addZoomActions(viewMenu);
    viewMenu->addSeparator();
    addSplitActions(viewMenu);
    return viewMenu;
}

void MainWindow::addZoomActions(QMenu *menu)
{
    // Zoom is window-wide (like VSCode/Sublime): all tabs share one level and
    // new tabs inherit it. m_zoom holds the point-size delta over the base.
    const auto zoomBy = [this](int delta) {
        m_zoom = qMax(1 - SettingsDialog::editorFont().pointSize(), m_zoom + delta);
        applyZoom();
    };
    auto *actionZoomIn = new QAction(tr("Zoom &in"), this);
    actionZoomIn->setShortcuts(
        {QKeySequence(QKeySequence::ZoomIn), QKeySequence(QStringLiteral("Ctrl+="))});
    connect(actionZoomIn, &QAction::triggered, this, [zoomBy] { zoomBy(1); });
    auto *actionZoomOut = new QAction(tr("Zoom &out"), this);
    actionZoomOut->setShortcut(QKeySequence::ZoomOut);
    connect(actionZoomOut, &QAction::triggered, this, [zoomBy] { zoomBy(-1); });
    auto *actionZoomReset = new QAction(tr("&Reset zoom"), this);
    actionZoomReset->setShortcut(QKeySequence(QStringLiteral("Ctrl+0")));
    connect(actionZoomReset, &QAction::triggered, this, [this] {
        m_zoom = 0;
        applyZoom();
    });
    menu->addActions({actionZoomIn, actionZoomOut, actionZoomReset});
}

void MainWindow::addSplitActions(QMenu *menu)
{
    auto *actionSplit = new QAction(tr("Split editor &right"), this);
    actionSplit->setShortcut(QKeySequence(QStringLiteral("Ctrl+\\")));
    connect(actionSplit, &QAction::triggered, this, &MainWindow::splitEditorRight);
    menu->addAction(actionSplit);
    // Ctrl+1 / Ctrl+2 focus the left / right editor group.
    const auto focusGroup = [this](int i) {
        if (i < m_groups.size()) {
            setActiveGroup(m_groups.at(i));
            if (auto *editor = currentEditor())
                editor->setFocus();
        }
    };
    auto *focusLeft = new QAction(this);
    focusLeft->setShortcut(QKeySequence(QStringLiteral("Ctrl+1")));
    connect(focusLeft, &QAction::triggered, this, [focusGroup] { focusGroup(0); });
    addAction(focusLeft);
    auto *focusRight = new QAction(this);
    focusRight->setShortcut(QKeySequence(QStringLiteral("Ctrl+2")));
    connect(focusRight, &QAction::triggered, this, [focusGroup] { focusGroup(1); });
    addAction(focusRight);
}

void MainWindow::createCommandPalette(QMenu *fileMenu, QMenu *viewMenu)
{
    m_commandPalette = new CommandPalette(this);
    // In the menus, so that they are on the Keyboard page like other commands.
    auto *actionGoToFile = new QAction(tr("&Go to file…"), this);
    actionGoToFile->setShortcut(QKeySequence(QStringLiteral("Ctrl+P")));
    connect(actionGoToFile, &QAction::triggered, this,
            [this] { showCommandPalette(CommandPalette::Mode::Files); });
    fileMenu->insertAction(m_recentFilesMenu->menuAction(), actionGoToFile);
    auto *actionCommandPalette = new QAction(tr("Command &palette…"), this);
    actionCommandPalette->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+P")));
    connect(actionCommandPalette, &QAction::triggered, this,
            [this] { showCommandPalette(CommandPalette::Mode::Commands); });
    QAction *firstViewEntry = viewMenu->actions().value(0);
    viewMenu->insertAction(firstViewEntry, actionCommandPalette);
    viewMenu->insertSeparator(firstViewEntry);
    m_commandPalette->setModeActions(actionGoToFile, actionCommandPalette);

    connect(m_commandPalette, &CommandPalette::fileChosen, this,
            [this](const QString &path, int line) {
                const std::optional<NavigationPlace> before = currentPlace();
                openFile(path);
                EditorWidget *editor = currentEditor();
                if (!editor || editor->filePath() != QFileInfo(path).absoluteFilePath())
                    return; // could not be opened
                if (line > 0)
                    editor->gotoLine(line);
                editor->setFocus();
                recordJump(before);
            });
}

void MainWindow::createPluginsMenu()
{
    m_pluginsMenu = menuBar()->addMenu(tr("&Plugins"));
    connect(m_pluginHost, &PluginHost::pluginStarted, this, [this](PluginProcess *plugin) {
        if (QAction *action = m_pluginActions.value(plugin->manifest().id)) {
            const QSignalBlocker blocker(action);
            action->setChecked(true);
        }
    });
    connect(m_pluginHost, &PluginHost::pluginStopped, this, [this](PluginProcess *plugin) {
        if (QAction *action = m_pluginActions.value(plugin->manifest().id)) {
            const QSignalBlocker blocker(action);
            action->setChecked(false);
        }
        if (!m_pluginHost->startsAgain(plugin->manifest().id))
            statusBar()->showMessage(tr("Plugin %1 stopped").arg(plugin->manifest().name), 5000);
    });
    rebuildPluginsMenu();
}

void MainWindow::createToolBar(const QList<QMenu *> &menus)
{
    auto *toolbar = addToolBar(tr("Main"));
    toolbar->setObjectName(QStringLiteral("MainToolbar"));
    toolbar->setMovable(false);
    toolbar->setIconSize(QSize(16, 16));
    // One top chrome row: the menu bar is hidden behind a hamburger button at
    // the toolbar's far left, opening the same File/Edit/View/Plugins menus.
    auto *menuButton = new QToolButton(toolbar);
    menuButton->setObjectName(QStringLiteral("toolbarMenuButton"));
    menuButton->setIcon(themeIcon("menu"));
    menuButton->setPopupMode(QToolButton::InstantPopup);
    menuButton->setToolTip(tr("Menu"));
    auto *hamburgerMenu = new QMenu(menuButton);
    for (QMenu *menu : menus)
        hamburgerMenu->addMenu(menu);
    menuButton->setMenu(hamburgerMenu);
    toolbar->addWidget(menuButton);
    menuBar()->hide();
    // Shortcuts on actions inside a hidden menu bar no longer fire — add every
    // leaf command to the window so the accelerators keep working.
    registerWindowCommands();
    // Project widget left (file actions live in the File menu, JetBrains
    // style): the open folder's name opening a menu of Open Folder + recents.
    m_projectButton = new QToolButton(toolbar);
    m_projectButton->setObjectName(QStringLiteral("toolbarProjectButton"));
    m_projectButton->setPopupMode(QToolButton::InstantPopup);
    m_projectButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
    auto *projectMenu = new QMenu(m_projectButton);
    projectMenu->addAction(m_actionOpenFolder);
    projectMenu->addMenu(m_recentFoldersMenu);
    m_projectButton->setMenu(projectMenu);
    toolbar->addWidget(m_projectButton);
    updateProjectButton();
    // Command palette + panel toggles + settings right.
    auto *toolbarSpacer = new QWidget(toolbar);
    toolbarSpacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    toolbar->addWidget(toolbarSpacer);
    toolbar->addWidget(createSearchButton(toolbar));
    QAction *explorerToggle = m_fileTree->toggleViewAction();
    QAction *assistantToggle = m_assistant->toggleViewAction();
    toolbar->addAction(explorerToggle);
    toolbar->addAction(assistantToggle);
    // Dedicated objectName: checked dock toggles get the quiet lit-icon +
    // underline style without touching other checkable tool buttons.
    for (QAction *toggle : {explorerToggle, assistantToggle}) {
        if (QWidget *button = toolbar->widgetForAction(toggle))
            button->setObjectName(QStringLiteral("toolbarDockToggle"));
    }
    toolbar->addSeparator();
    toolbar->addAction(m_actionSettings);
}

QPushButton *MainWindow::createSearchButton(QToolBar *toolbar)
{
    // QPushButton, not QToolButton: the pill is wider than its text and only
    // push buttons support text-align:left in the stylesheet.
    auto *searchButton = new QPushButton(toolbar);
    searchButton->setObjectName(QStringLiteral("toolbarSearchButton"));
    searchButton->setText(tr("Search…"));
    searchButton->setIcon(themeIcon("search"));
    searchButton->setFixedWidth(160);
    searchButton->setFocusPolicy(Qt::NoFocus);
    searchButton->setToolTip(tr("Go to file (Ctrl+P); type > for commands (Ctrl+Shift+P)"));
    // Right-aligned shortcut hint inside the pill (Fleet/VSCode search box).
    auto *searchHint = new QLabel(QStringLiteral("Ctrl+P"), searchButton);
    searchHint->setObjectName(QStringLiteral("toolbarSearchHint"));
    searchHint->setAttribute(Qt::WA_TransparentForMouseEvents);
    auto *searchHintLayout = new QHBoxLayout(searchButton);
    searchHintLayout->setContentsMargins(0, 0, 10, 0);
    searchHintLayout->addStretch(1);
    searchHintLayout->addWidget(searchHint);
    connect(searchButton, &QPushButton::clicked, this,
            [this] { showCommandPalette(CommandPalette::Mode::Files); });
    return searchButton;
}

void MainWindow::createLanguageBox()
{
    // Size to the current language name so the hover pill hugs the text
    // (the chevron is suppressed in the stylesheet).
    m_languageBox->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    for (const Language &lang : LanguageRegistry::instance().all())
        m_languageBox->addItem(lang.name, lang.id);
    connect(m_languageBox, &QComboBox::activated, this, [this](int index) {
        if (auto *editor = currentEditor()) {
            editor->setLanguage(
                LanguageRegistry::instance().byId(m_languageBox->itemData(index).toString()));
        }
    });
}

void MainWindow::createEolButton()
{
    m_eolButton = new QToolButton(this);
    m_eolButton->setObjectName(QStringLiteral("statusEolButton"));
    m_eolButton->setPopupMode(QToolButton::InstantPopup);
    m_eolButton->setToolTip(tr("Line endings (applied on next save)"));
    auto *eolMenu = new QMenu(m_eolButton);
    // Only dirty the document when the line ending actually changes, and never
    // a read-only buffer (its edits could not be saved). In a file with mixed
    // endings either choice converts all lines.
    eolMenu->addAction(QStringLiteral("LF"), this, [this] {
        auto *editor = currentEditor();
        if (editor && !editor->isReadOnly() &&
            (editor->crlfLineEndings() || editor->mixedLineEndings())) {
            editor->setCrlfLineEndings(false);
            editor->document()->setModified(true);
        }
    });
    eolMenu->addAction(QStringLiteral("CRLF"), this, [this] {
        auto *editor = currentEditor();
        if (editor && !editor->isReadOnly() &&
            (!editor->crlfLineEndings() || editor->mixedLineEndings())) {
            editor->setCrlfLineEndings(true);
            editor->document()->setModified(true);
        }
    });
    m_eolButton->setMenu(eolMenu);
}

void MainWindow::createIndentButton()
{
    m_indentButton = new QToolButton(this);
    m_indentButton->setObjectName(QStringLiteral("statusIndentButton"));
    m_indentButton->setPopupMode(QToolButton::InstantPopup);
    m_indentButton->setToolTip(tr("Indentation of this file"));
    auto *indentMenu = new QMenu(m_indentButton);
    m_indentChoices = new QActionGroup(indentMenu);
    // The choice holds for the file while its tab is open; it wins over the
    // setting, the file's own style and the Makefile rule.
    QAction *tabs = indentMenu->addAction(tr("Tabs"), this, [this] {
        if (auto *editor = currentEditor())
            editor->setIndentTabs();
    });
    tabs->setData(0);
    for (const int width : {2, 4, 8}) {
        QAction *spaces = indentMenu->addAction(tr("Spaces: %1").arg(width), this, [this, width] {
            if (auto *editor = currentEditor())
                editor->setIndentSpaces(width);
        });
        spaces->setData(width);
    }
    for (QAction *action : indentMenu->actions()) {
        action->setCheckable(true);
        m_indentChoices->addAction(action);
    }
    m_indentButton->setMenu(indentMenu);
}

void MainWindow::createStatusBar()
{
    m_encodingLabel = new QLabel(QStringLiteral("UTF-8"), this);
    m_encodingLabel->setObjectName(QStringLiteral("statusEncodingLabel"));
    m_encodingLabel->setToolTip(tr("File encoding"));

    // Active file's project-relative path, on the left like JetBrains IDEs.
    m_pathLabel = new QLabel(this);
    m_pathLabel->setObjectName(QStringLiteral("statusPathLabel"));

    m_readOnlyLabel = new QLabel(tr("Read-only"), this);
    m_readOnlyLabel->setObjectName(QStringLiteral("statusReadOnlyLabel"));
    m_readOnlyLabel->setToolTip(tr("The file is write-protected; use Save as to save a copy."));
    m_readOnlyLabel->hide();

    m_branchLabel = new QLabel(this);
    m_branchLabel->setObjectName(QStringLiteral("statusBranchLabel"));
    m_branchLabel->setToolTip(tr("Current git branch"));
    m_branchLabel->hide();

    // Clicking the cursor position opens Go to Line (VSCode/Zed convention).
    m_cursorButton->setObjectName(QStringLiteral("statusCursorButton"));
    m_cursorButton->setAutoRaise(true);
    m_cursorButton->setToolTip(tr("Go to line…"));
    connect(m_cursorButton, &QToolButton::clicked, this, &MainWindow::gotoLine);

    statusBar()->setSizeGripEnabled(false);
    statusBar()->addWidget(m_pathLabel);
    connect(statusBar(), &QStatusBar::messageChanged, this,
            &MainWindow::updatePathLabelVisibility);
    statusBar()->addPermanentWidget(m_branchLabel);
    statusBar()->addPermanentWidget(m_readOnlyLabel);
    statusBar()->addPermanentWidget(m_cursorButton);
    statusBar()->addPermanentWidget(m_indentButton);
    statusBar()->addPermanentWidget(m_encodingLabel);
    statusBar()->addPermanentWidget(m_eolButton);
    statusBar()->addPermanentWidget(m_languageBox);
    updateEolButton();
    updateIndentButton();
    updateEncodingLabel();
}

void MainWindow::restoreLayout()
{
    const QSettings settings;
    if (!restoreGeometry(settings.value(QStringLiteral("session/geometry")).toByteArray()))
        resize(1200, 800);
    if (!restoreState(settings.value(QStringLiteral("session/windowState")).toByteArray()))
        applyDefaultDockSizes();
    // A state saved before Explorer/Search were tabified restores them
    // stacked — re-tabify so the left edge is always one switchable panel.
    if (!tabifiedDockWidgets(m_fileTree).contains(m_findInFiles))
        tabifyDockWidget(m_fileTree, m_findInFiles);
    // The state may re-show the Explorer; without a root it would list
    // the whole filesystem. restoreSession() re-shows it with one.
    m_fileTree->hide();
    m_diffPreview->hide(); // nothing is suggested yet
    m_locations->hide();   // nor searched for
}

MainWindow::~MainWindow()
{
    // ~PluginHost (a child, destroyed during deleteChildren) emits
    // pluginStopped while our members are already gone — mute it first.
    m_pluginHost->disconnect();
}

int MainWindow::tabCount() const
{
    return static_cast<int>(allEditors().size());
}

void MainWindow::showAllPanels(const QString &folder)
{
    if (!folder.isEmpty())
        setProjectRoot(folder);
    m_fileTree->show();
    m_fileTree->raise(); // Explorer tab in front of the tabified Search
    m_assistant->show();
    applyDefaultDockSizes();
    updatePathLabel();
}

void MainWindow::applyDefaultDockSizes()
{
    // Sane tool-window proportions: Explorer/Search ~260px, Assistant ~340px
    // (the minimum widths set at construction clamp absurd saved sizes).
    if (isVisible()) {
        // The tabified Search panel shares (inherits) the Explorer slot width.
        resizeDocks({m_fileTree}, {260}, Qt::Horizontal);
        resizeDocks({m_assistant}, {340}, Qt::Horizontal);
    } else {
        // Before the window is shown the dock layout isn't realized yet (and a
        // restored state would overwrite the sizes) — defer to showEvent().
        m_applyDockSizesOnShow = true;
    }
}

void MainWindow::openFindForScreenshot(const QString &term)
{
    if (m_findBar->parentWidget() != m_tabs)
        m_findBar->setParent(m_tabs);
    m_findBar->open(true, term);
    positionFindBar();
}

void MainWindow::rebuildPluginsMenu()
{
    m_pluginsMenu->clear();
    m_pluginActions.clear();
    m_pluginsMenu->addAction(m_actionInstallPlugin);
    m_pluginsMenu->addSeparator();

    const QList<PluginManifest> manifests = m_pluginHost->available();
    if (manifests.isEmpty()) {
        m_pluginsMenu->addAction(tr("No plugins found"))->setEnabled(false);
        registerWindowCommands();
        return;
    }
    for (const PluginManifest &manifest : manifests) {
        QAction *action = m_pluginsMenu->addAction(manifest.name);
        action->setCheckable(true);
        action->setToolTip(manifest.description);
        {
            const QSignalBlocker blocker(action);
            action->setChecked(m_pluginHost->runningPlugin(manifest.id) != nullptr);
        }
        m_pluginActions.insert(manifest.id, action);
        connect(action, &QAction::toggled, this, [this, id = manifest.id, action](bool on) {
            if (on) {
                if (!m_pluginHost->startPlugin(id, this)) {
                    const QSignalBlocker blocker(action);
                    action->setChecked(false);
                }
            } else {
                m_pluginHost->stopPlugin(id);
            }
        });
    }
    registerWindowCommands();
}

void MainWindow::registerWindowCommands()
{
    // The menu bar is hidden, so the commands' shortcuts only fire while the
    // actions are registered on the window. A menu rebuild (clear()) cannot
    // delete its old menu-owned actions while they are still added here —
    // unregister the previous generation first, then delete the ones nothing
    // references anymore (the persistent window-owned actions live on in the
    // new set; only the stranded menu-generation actions go).
    const QList<QAction *> commands = menuCommands();
    for (const QPointer<QAction> &stale : std::as_const(m_windowCommands)) {
        if (!stale)
            continue;
        removeAction(stale);
        if (!commands.contains(stale.get()) && stale->associatedObjects().isEmpty())
            stale->deleteLater();
    }
    addActions(commands);
    m_windowCommands = QList<QPointer<QAction>>(commands.cbegin(), commands.cend());
}

void MainWindow::installPlugin()
{
    const QString source =
        QFileDialog::getExistingDirectory(this, tr("Select plugin folder (contains plugin.json)"));
    if (source.isEmpty())
        return;

    // Read plugin.json only as a regular file: a link could point at anything.
    const QString manifestPath = source + QStringLiteral("/plugin.json");
    const QFileInfo manifestFile(manifestPath);
    if (manifestFile.isSymLink() || !manifestFile.isFile()) {
        QMessageBox::warning(
            this, tr("AIditor"),
            tr("\"%1\" does not contain plugin.json as a regular file.").arg(source));
        return;
    }
    const PluginManifest manifest = PluginManifest::fromFile(manifestPath);
    if (!manifest.isValid()) {
        QString text = tr("\"%1\" does not contain a valid plugin.json.").arg(source);
        if (!manifest.error.isEmpty())
            text += QLatin1Char('\n') + manifest.error;
        QMessageBox::warning(this, tr("AIditor"), text);
        return;
    }

    const QString destination = PluginHost::installRoot() + QLatin1Char('/') + manifest.id;
    const bool wasRunning = m_pluginHost->runningPlugin(manifest.id) != nullptr;
    if (QDir(destination).exists()) {
        QMessageBox box(QMessageBox::Question, tr("AIditor"),
                        tr("Plugin \"%1\" is already installed. Replace it?").arg(manifest.name),
                        QMessageBox::Cancel, this);
        const QPushButton *replace = box.addButton(tr("Replace"), QMessageBox::AcceptRole);
        box.exec();
        if (box.clickedButton() != replace)
            return;
        m_pluginHost->stopPlugin(manifest.id);
    }

    // The new version takes the place of the old one only if the whole copy
    // worked; otherwise the old one stays and starts again if it ran.
    const PluginInstaller::Result result =
        PluginInstaller::install(source, PluginHost::installRoot());
    if (!result.ok) {
        QMessageBox::warning(this, tr("AIditor"),
                             tr("Could not install plugin \"%1\".").arg(manifest.name)
                                 + QLatin1Char('\n') + result.error);
        if (wasRunning)
            m_pluginHost->startPlugin(manifest.id, this);
        return;
    }

    m_pluginHost->discoverPlugins();
    rebuildPluginsMenu();
    if (wasRunning)
        m_pluginHost->startPlugin(result.manifest.id, this);
    statusBar()->showMessage(
        tr("Installed plugin %1 %2").arg(result.manifest.name, result.manifest.version), 5000);
}

void MainWindow::showCommandPalette(CommandPalette::Mode mode)
{
    const TemplateContext context = templateContext();
    m_commandPalette->showPalette(
        mode,
        menuCommands() + m_actionCommands->paletteCommands(context.hasFile, context.hasSelection),
        m_projectRoot, QSettings().value(QStringLiteral("recent/files")).toStringList());
}

TemplateContext MainWindow::templateContext() const
{
    TemplateContext context;
    context.projectRoot = m_projectRoot;
    if (const EditorWidget *editor = currentEditor()) {
        context.hasFile = true;
        context.hasSelection = editor->textCursor().hasSelection();
        context.filePath = editor->filePath();
        context.language = editor->language()->name;
    }
    return context;
}

PackageInput MainWindow::packageInput(const Action &action, const QString &input) const
{
    PackageInput result;
    result.action = action;
    result.context = templateContext();
    result.context.input = input;
    if (const EditorWidget *editor = currentEditor()) {
        const QTextCursor cursor = editor->textCursor();
        result.text = editor->exactText(); // proposed edits must match it
        result.languageId = editor->language()->id;
        result.selectionStart = cursor.selectionStart();
        result.selectionEnd = cursor.selectionEnd();
    }
    return result;
}

void MainWindow::startAiAction(const Action &action)
{
    QString input;
    if (action.inputMode == Action::InputMode::Required) {
        QInputDialog dialog(this);
        dialog.setWindowTitle(LineDiff::markHidden(action.title));
        dialog.setLabelText(action.inputLabel.isEmpty() ? tr("Your request")
                                                        : LineDiff::markHidden(action.inputLabel));
        for (QLabel *label : dialog.findChildren<QLabel *>())
            label->setTextFormat(Qt::PlainText); // it may come from an imported file
        if (dialog.exec() != QDialog::Accepted || dialog.textValue().trimmed().isEmpty())
            return;
        input = dialog.textValue();
    }
    m_assistant->setPrompt(packageInput(action, input));
}

void MainWindow::updateAiAvailability()
{
    const QList<PluginProcess *> plugins = m_pluginHost->runningPlugins();
    m_actionCommands->setAvailable(std::ranges::any_of(plugins, [](const PluginProcess *plugin) {
        return plugin->manifest().capabilities.contains(QLatin1String("assistant"));
    }));
}

void MainWindow::openSettings()
{
    showSettings(false);
}

void MainWindow::openMemory()
{
    showSettings(true);
}

void MainWindow::showSettings(bool memory)
{
    // Last, when the dialog has written everything.
    const auto reloadActions = qScopeGuard([this] { m_actionCommands->reload(); });
    SettingsDialog dialog(this);
    dialog.setCommands(menuCommands());
    // The Plugins page drives the same host the Plugins menu does (the menu
    // stays in sync via the host's started/stopped signals).
    dialog.setPluginHost(m_pluginHost);
    dialog.setActionContext(templateContext());
    dialog.setMemory(m_memory);
    if (memory)
        dialog.showMemory();
    connect(&dialog, &SettingsDialog::installPluginRequested, this, [this, &dialog] {
        installPlugin();
        dialog.refreshPluginRows();
        // installPlugin() rebuilt the Plugins menu, deleting and recreating
        // its actions — refresh the Keyboard page's snapshot so it never
        // touches the dead generation.
        dialog.setCommands(menuCommands());
    });
    connect(&dialog, &SettingsDialog::pluginsChanged, this, [this, &dialog] {
        rebuildPluginsMenu();
        dialog.setCommands(menuCommands()); // the menu's actions were recreated
    });
    // Apply (and OK) persist settings and push them to the open editors live.
    connect(&dialog, &SettingsDialog::applied, this, &MainWindow::applyEditorSettings);
    dialog.exec();
}

void MainWindow::applyEditorSettings()
{
    const QFont font = SettingsDialog::editorFont();
    const int tabWidth = SettingsDialog::editorTabWidth();
    const bool indentWithSpaces = SettingsDialog::editorIndentWithSpaces();
    for (EditorWidget *editor : allEditors()) {
        editor->setBaseFont(font); // re-applies the current zoom over the new base
        editor->setTabWidth(tabWidth);
        editor->setIndentWithSpaces(indentWithSpaces);
    }
    m_languageFeatures->applySettings();
}

QString MainWindow::projectRootPath() const
{
    return m_projectRoot;
}

QString MainWindow::activeFilePath() const
{
    auto *editor = currentEditor();
    return editor ? editor->filePath() : QString();
}

QString MainWindow::activeFileText() const
{
    auto *editor = currentEditor();
    return editor ? editor->toPlainText() : QString();
}

QString MainWindow::selectedText() const
{
    auto *editor = currentEditor();
    if (!editor)
        return {};
    // QTextCursor uses U+2029 as the line separator in selections.
    return editor->textCursor().selectedText().replace(QChar(0x2029), QLatin1Char('\n'));
}

void MainWindow::insertAtCursor(const QString &text)
{
    // Plugins must not dirty a read-only buffer (e.g. a decode-error file
    // that saveFile() refuses to write — edits would be unsavable).
    if (auto *editor = currentEditor(); editor && !editor->isReadOnly())
        editor->textCursor().insertText(text);
}

void MainWindow::showMessage(const QString &text)
{
    statusBar()->showMessage(text, 5000);
}

EditorWidget *MainWindow::editorForFile(const QString &absolutePath) const
{
    for (EditorWidget *editor : allEditors()) {
        // The project may have been opened through a link.
        if (!editor->filePath().isEmpty() &&
            (editor->filePath() == absolutePath ||
             PathConfinement::resolve(m_projectRoot, editor->filePath()) == absolutePath))
            return editor;
    }
    return nullptr;
}

std::optional<QString> MainWindow::bufferText(const QString &absolutePath) const
{
    const EditorWidget *editor = editorForFile(absolutePath);
    return editor ? std::optional(editor->exactText()) : std::nullopt;
}

bool MainWindow::applyEdit(const AcceptedEdit &edit)
{
    EditorWidget *editor = editorForFile(edit.absolutePath);
    if (editor) {
        if (editor->isReadOnly() || editor->exactText() != edit.oldText)
            return false;
        setActiveGroup(groupOf(editor));
        m_tabs->setCurrentWidget(editor);
    } else {
        if (!edit.fileContent)
            return false; // closed since the texts were compared
        // Named like a file opened from the Explorer, so that it is found again.
        const QDir realRoot(QFileInfo(edit.projectRoot).canonicalFilePath());
        auto opened = std::make_unique<EditorWidget>(this);
        opened->loadContent(
            QDir(edit.projectRoot).filePath(realRoot.relativeFilePath(edit.absolutePath)),
            *edit.fileContent);
        if (opened->exactText() != edit.oldText)
            return false;
        editor = opened.release();
        insertEditorTab(editor);
        saveSession();
    }
    editor->replaceText(edit.newText);
    editor->document()->setModified(true); // also for a new file without text

    // A plugin can swap a folder for a link between now and the save, which
    // would then write outside the project.
    editor->setSaveCheck([root = edit.projectRoot, path = editor->filePath(),
                          absolute = edit.absolutePath](const QString &target) {
        return target != path || // the user picked another place
               (PathConfinement::resolve(root, path) == absolute &&
                QDir().mkpath(QFileInfo(absolute).path()));
    });
    statusBar()->showMessage(tr("%1 changed, not saved yet").arg(editor->displayName()), 5000);
    return true;
}

void MainWindow::newFile()
{
    addEditorTab();
}

void MainWindow::updateCentralView()
{
    const bool hasTabs = !allEditors().isEmpty();
    if (!hasTabs) {
        m_welcome->refresh();
        if (m_findBar->isVisible())
            hideFindBar();
    }
    m_centralStack->setCurrentWidget(hasTabs ? static_cast<QWidget *>(m_editorSplitter)
                                             : static_cast<QWidget *>(m_welcome));
}

void MainWindow::refreshTabTitles()
{
    for (QTabWidget *group : m_groups) {
        for (int i = 0; i < group->count(); ++i) {
            if (auto *editor = qobject_cast<EditorWidget *>(group->widget(i)))
                setTabLabel(group, editor);
        }
    }
}

void MainWindow::open()
{
    const QStringList paths = QFileDialog::getOpenFileNames(this, tr("Open files"));
    for (const QString &path : paths)
        openFile(path);
}

void MainWindow::openFolder()
{
    const QString path = QFileDialog::getExistingDirectory(this, tr("Open folder"));
    if (!path.isEmpty())
        openFolderPath(path);
}

void MainWindow::openFolderPath(const QString &path)
{
    setProjectRoot(path);
    m_fileTree->show();
    m_fileTree->raise(); // in front of the tabified Search panel
    updatePathLabel(); // paths may now be project-relative
    recordRecent(QStringLiteral("recent/folders"), path);
    m_sessionTracking = true; // opening a folder makes this the workspace
    saveSession();
}

void MainWindow::followRename(const QString &oldPath, const QString &newPath)
{
    const QString from = QDir::cleanPath(QFileInfo(oldPath).absoluteFilePath());
    const QString to = QDir::cleanPath(QFileInfo(newPath).absoluteFilePath());
    // The path after the rename, or an empty one for a path outside oldPath.
    const auto moved = [&from, &to](const QString &path) {
        if (path == from)
            return to;
        if (path.startsWith(from + QLatin1Char('/')))
            return to + path.sliced(from.size());
        return QString();
    };

    bool changed = false;
    for (EditorWidget *editor : allEditors()) {
        const QString path = moved(editor->filePath());
        if (path.isEmpty())
            continue;
        // Emits filePathChanged: tab text and icon, window title, status bar
        // and the language server document follow it.
        editor->setPathAfterRename(path);
        changed = true;
    }

    for (ClosedTab &closed : m_closedTabs) {
        if (const QString renamed = moved(closed.path); !renamed.isEmpty())
            closed.path = renamed;
    }
    m_history.renameFile(from, to);
    updateNavigationActions();
    QSettings settings;
    const QString recentKey = QStringLiteral("recent/files");
    QStringList recent = settings.value(recentKey).toStringList();
    bool recentChanged = false;
    for (QString &path : recent) {
        if (const QString renamed = moved(path); !renamed.isEmpty()) {
            path = renamed;
            recentChanged = true;
        }
    }
    if (recentChanged) {
        recent.removeDuplicates();
        settings.setValue(recentKey, recent);
        scheduleRebuildRecentMenus();
    }

    if (changed) {
        refreshTabTitles(); // the new name may clash with another tab, or no longer
        saveSession();
    }
}

void MainWindow::setProjectRoot(const QString &root)
{
    m_projectRoot = root;
    m_fileTree->setRootPath(root);
    m_findInFiles->setProjectRoot(root);
    m_pluginHost->restartForProject(this);
    m_editApproval->setProjectRoot(root);
    m_languageFeatures->setProjectRoot(root);
    m_locations->setProjectRoot(root);
    m_actionCommands->setProjectRoot(root);
    m_memory->setProjectRoot(root);
    updateProjectButton();
}

void MainWindow::openLocation(const LspLocation &location)
{
    // A server may name a file by its real path while the tab has one through a
    // link, and the other way round.
    const auto findTab = [this, &location]() -> EditorWidget * {
        const QString realPath = QFileInfo(location.path).canonicalFilePath();
        for (EditorWidget *editor : allEditors()) {
            if (editor->filePath() == location.path ||
                (!realPath.isEmpty() && !editor->filePath().isEmpty() &&
                 QFileInfo(editor->filePath()).canonicalFilePath() == realPath))
                return editor;
        }
        return nullptr;
    };
    const std::optional<NavigationPlace> before = currentPlace();
    EditorWidget *editor = findTab();
    if (!editor) {
        openFile(location.path);
        editor = findTab();
    }
    if (!editor)
        return; // openFile() has told the user
    setActiveGroup(groupOf(editor));
    m_tabs->setCurrentWidget(editor);
    editor->gotoPosition(location.range.start);
    recordJump(before);
}

void MainWindow::openSearchHit(const QString &path, int line, int column, int length)
{
    const std::optional<NavigationPlace> before = currentPlace();
    openFile(path);
    EditorWidget *editor = currentEditor();
    if (!editor || editor->filePath() != QFileInfo(path).absoluteFilePath()) {
        statusBar()->showMessage(tr("Could not open %1").arg(QFileInfo(path).fileName()), 5000);
        return; // the current tab keeps its cursor
    }
    const QTextBlock block = editor->document()->findBlockByNumber(line - 1);
    if (block.isValid()) {
        // The file may have changed since the search: stay inside the line.
        const int end = block.length() - 1;
        const int start = qBound(0, column - 1, end);
        QTextCursor cursor(block);
        cursor.setPosition(block.position() + start);
        cursor.setPosition(block.position() + qBound(start, start + length, end),
                           QTextCursor::KeepAnchor);
        editor->setTextCursor(cursor);
        editor->centerCursor();
    }
    editor->setFocus();
    recordJump(before);
}

std::optional<NavigationPlace> MainWindow::currentPlace() const
{
    const EditorWidget *editor = currentEditor();
    if (!editor || editor->filePath().isEmpty())
        return std::nullopt; // an untitled file cannot be opened again
    const QTextCursor cursor = editor->textCursor();
    return NavigationPlace{editor->filePath(), cursor.blockNumber(), cursor.positionInBlock()};
}

void MainWindow::recordJump(const std::optional<NavigationPlace> &before)
{
    if (before && currentPlace() != before) {
        m_history.record(*before);
        updateNavigationActions();
    }
}

void MainWindow::navigate(bool forward)
{
    // Without a file, a stand-in that no real path matches holds the place of
    // the way back; it is dropped again below.
    const NavigationPlace none{QStringLiteral("untitled:"), 0, 0};
    const NavigationPlace current = currentPlace().value_or(none);
    while (const std::optional<NavigationPlace> place =
               forward ? m_history.forward(current) : m_history.back(current)) {
        if (showPlace(*place))
            break;
        m_history.removeFile(place->path); // deleted: go on to the next place
    }
    m_history.removeFile(none.path);
    updateNavigationActions();
}

bool MainWindow::showPlace(const NavigationPlace &place)
{
    const auto findTab = [this, &place]() -> EditorWidget * {
        for (EditorWidget *editor : allEditors()) {
            if (editor->filePath() == place.path)
                return editor;
        }
        return nullptr;
    };
    EditorWidget *editor = findTab();
    if (!editor) {
        if (!QFileInfo(place.path).isFile())
            return false;
        openFile(place.path);
        editor = findTab();
        if (!editor)
            return false;
    }
    setActiveGroup(groupOf(editor));
    m_tabs->setCurrentWidget(editor);
    // The file may have fewer lines now, if it was changed while closed.
    QTextDocument *document = editor->document();
    const QTextBlock block = document->findBlockByNumber(qMin(place.line, document->blockCount() - 1));
    QTextCursor cursor(block);
    cursor.setPosition(block.position() + qMin(place.column, block.length() - 1));
    editor->setTextCursor(cursor);
    editor->centerCursor();
    editor->setFocus();
    return true;
}

void MainWindow::updateNavigationActions()
{
    m_actionBack->setEnabled(m_history.canGoBack());
    m_actionForward->setEnabled(m_history.canGoForward());
}

void MainWindow::trackPlaces(EditorWidget *editor)
{
    QTextDocument *document = editor->document();
    auto blockCount = std::make_shared<int>(document->blockCount());
    connect(document, &QTextDocument::contentsChange, this,
            [this, editor, document, blockCount](int position, int, int added) {
                const int blocks = document->blockCount();
                const int lineDelta = blocks - std::exchange(*blockCount, blocks);
                const int length = document->characterCount() - 1;
                // The whole text replaced, as a reload of a large file does: keep the lines.
                if (editor->filePath().isEmpty() || (position == 0 && added >= length))
                    return;
                const int line = document->findBlock(position).blockNumber();
                const int end = qMin(position + added, length);
                const int addedLines = document->findBlock(end).blockNumber() - line;
                const int removedLines = qMax(0, addedLines - lineDelta);
                if (addedLines == 0 && removedLines == 0)
                    return; // typing within a line
                m_history.adjustLines(editor->filePath(), line, removedLines, addedLines);
                updateNavigationActions();
            });
}

void MainWindow::updateCodeActions()
{
    const bool available = m_languageFeatures->isAvailable(currentEditor());
    for (QAction *action : std::as_const(m_codeActions))
        action->setEnabled(available);
}

void MainWindow::updateCommentAction()
{
    const EditorWidget *editor = currentEditor();
    m_actionToggleComment->setEnabled(editor && !editor->language()->lineComment.isEmpty());
    for (QAction *action : std::as_const(m_lineActions))
        action->setEnabled(editor);
}

void MainWindow::recordRecent(const QString &key, const QString &path)
{
    QSettings settings;
    QStringList recent = settings.value(key).toStringList();
    if (!recent.isEmpty() && recent.first() == path)
        return; // already on top — skip the settings write and menu rebuild
    recent.removeAll(path);
    recent.prepend(path);
    while (recent.size() > 10)
        recent.removeLast();
    settings.setValue(key, recent);
    scheduleRebuildRecentMenus();
}

void MainWindow::scheduleRebuildRecentMenus()
{
    // recordRecent (and "Clear list") can run from inside a recent action's
    // own triggered() — a synchronous rebuild's menu->clear() would delete
    // the emitting action while its emission is still on the stack. Defer
    // (coalesced) until control is back in the event loop.
    if (m_recentRebuildQueued)
        return;
    m_recentRebuildQueued = true;
    QMetaObject::invokeMethod(
        this,
        [this] {
            m_recentRebuildQueued = false;
            rebuildRecentMenus();
        },
        Qt::QueuedConnection);
}

void MainWindow::rebuildRecentMenus()
{
    const QSettings settings;
    const auto fill = [this, &settings](QMenu *menu, const QString &key, bool folders) {
        menu->clear();
        // Transient entries (recent paths, their Clear action) are no commands:
        // menuCommands(), the palette and the Keyboard settings page skip them.
        const auto transient = [](QAction *action) {
            action->setProperty("transientCommand", true);
            return action;
        };
        const QStringList recent = settings.value(key).toStringList();
        if (recent.isEmpty()) {
            transient(menu->addAction(tr("None yet")))->setEnabled(false);
            return;
        }
        for (const QString &path : recent) {
            QAction *action = transient(menu->addAction(path));
            connect(action, &QAction::triggered, this, [this, path, folders] {
                if (folders)
                    openFolderPath(path);
                else
                    openFile(path);
            });
        }
        menu->addSeparator();
        QAction *clear = transient(menu->addAction(tr("Clear list")));
        connect(clear, &QAction::triggered, this, [this, key] {
            QSettings().remove(key);
            scheduleRebuildRecentMenus();
        });
    };
    fill(m_recentFilesMenu, QStringLiteral("recent/files"), false);
    fill(m_recentFoldersMenu, QStringLiteral("recent/folders"), true);
    registerWindowCommands();
}

void MainWindow::saveSession()
{
    if (!m_sessionTracking)
        return;
    QSettings settings;
    settings.setValue(QStringLiteral("session/projectRoot"), m_projectRoot);
    QStringList files; // across all groups, so a split session loses nothing
    // Parallel to openFiles, which sessions before them read alone.
    QVariantList places;
    for (const EditorWidget *editor : allEditors()) {
        if (editor->filePath().isEmpty())
            continue;
        files << editor->filePath();
        const EditorPlace place = placeOf(editor);
        const QTabWidget *group = groupOf(editor);
        places << QVariantMap{
            {QStringLiteral("line"), place.line},
            {QStringLiteral("column"), place.column},
            {QStringLiteral("firstVisibleLine"), place.firstVisibleLine},
            {QStringLiteral("group"), place.group},
            {QStringLiteral("groupCurrent"), group->currentWidget() == editor},
        };
    }
    settings.setValue(QStringLiteral("session/openFiles"), files);
    settings.setValue(QStringLiteral("session/places"), places);
    // The path, not the tab index: untitled tabs are skipped above, so an
    // index would point at the wrong tab after restore.
    const auto *current = currentEditor();
    settings.setValue(QStringLiteral("session/currentFile"),
                      current ? current->filePath() : QString());
}

void MainWindow::restoreSession()
{
    QSettings settings;
    settings.remove(QStringLiteral("session/currentTab")); // pre-currentFile key
    const QString root = settings.value(QStringLiteral("session/projectRoot")).toString();
    if (!root.isEmpty() && QDir(root).exists()) {
        setProjectRoot(root);
        m_fileTree->show();
        m_fileTree->raise(); // in front of the tabified Search panel
    }
    const QStringList files = settings.value(QStringLiteral("session/openFiles")).toStringList();
    // Sessions saved before places have none: one group, the top of each file.
    QVariantList places = settings.value(QStringLiteral("session/places")).toList();
    if (places.size() != files.size())
        places.clear();
    QStringList groupCurrent; // the selected file of each group
    m_restoringSession = true;
    for (qsizetype i = 0; i < files.size(); ++i) {
        if (!QFile::exists(files[i]))
            continue;
        if (places.isEmpty()) {
            openFile(files[i]);
            continue;
        }
        const QVariantMap map = places[i].toMap();
        EditorPlace place;
        place.line = map.value(QStringLiteral("line")).toInt();
        place.column = map.value(QStringLiteral("column")).toInt();
        place.firstVisibleLine = map.value(QStringLiteral("firstVisibleLine")).toInt();
        place.group = map.value(QStringLiteral("group")).toInt();
        openFileAt(files[i], place);
        if (map.value(QStringLiteral("groupCurrent")).toBool())
            groupCurrent << files[i];
    }
    m_restoringSession = false;
    const QString current = settings.value(QStringLiteral("session/currentFile")).toString();
    QTabWidget *activeGroup = m_groups.first();
    for (EditorWidget *editor : allEditors()) {
        if (groupCurrent.contains(editor->filePath()))
            groupOf(editor)->setCurrentWidget(editor);
    }
    for (EditorWidget *editor : allEditors()) {
        if (!current.isEmpty() && editor->filePath() == current) {
            activeGroup = groupOf(editor);
            activeGroup->setCurrentWidget(editor);
        }
    }
    setActiveGroup(activeGroup);
    m_sessionTracking = true;
    saveSession();
}

QString MainWindow::recoveryId(const EditorWidget *editor)
{
    auto it = m_recoveryIds.find(editor);
    if (it == m_recoveryIds.end())
        it = m_recoveryIds.insert(editor, QString::number(++m_lastRecoveryId));
    return *it;
}

void MainWindow::writeRecoveryCopies()
{
    m_recoveryTimer->stop();
    const QSet<const EditorWidget *> pending = std::exchange(m_recoveryPending, {});
    for (const EditorWidget *editor : allEditors()) {
        if (!pending.contains(editor))
            continue;
        if (!editor->document()->isModified()) {
            dropRecoveryCopy(const_cast<EditorWidget *>(editor));
            continue;
        }
        RecoveryStore::Origin origin;
        origin.path = editor->filePath();
        if (origin.path.isEmpty()) {
            origin.untitledName = editor->displayName();
        } else {
            origin.diskModified = editor->diskModifiedAtSync();
            origin.diskSize = editor->diskSizeAtSync();
        }
        // The store's worker writes it; a text too large has no copy.
        if (m_recovery->write(recoveryId(editor), editor->exactText(), origin))
            m_recoveryCopied.insert(editor);
        else
            m_recoveryCopied.remove(editor);
    }
}

void MainWindow::dropRecoveryCopy(EditorWidget *editor)
{
    m_recoveryPending.remove(editor);
    if (m_recoveryCopied.remove(editor))
        m_recovery->remove(recoveryId(editor));
}

void MainWindow::offerRecovery()
{
    const QList<RecoveryStore::Entry> entries = m_recovery->list();
    if (entries.isEmpty())
        return;
    QStringList names;
    QStringList changed;
    for (const RecoveryStore::Entry &entry : entries) {
        if (entry.origin.path.isEmpty()) {
            names << entry.origin.untitledName;
        } else if (changedOnDiskSince(entry.origin)) {
            names << tr("%1 (changed on disk since)").arg(QDir::toNativeSeparators(entry.origin.path));
            changed << QFileInfo(entry.origin.path).fileName();
        } else {
            names << QDir::toNativeSeparators(entry.origin.path);
        }
    }
    QString text = tr("AIditor did not close normally. Unsaved changes were kept for:\n\n%1\n\n"
                      "Restore opens them as unsaved changes; nothing is saved until you save. "
                      "Discard deletes them.")
                       .arg(names.join(QLatin1Char('\n')));
    if (!changed.isEmpty())
        text += tr("\n\nA file changed on disk since: it stays as it is until you save.");
    QMessageBox box(QMessageBox::Question, tr("Restore unsaved changes"), text,
                    QMessageBox::Discard, this);
    QPushButton *restore = box.addButton(tr("Restore"), QMessageBox::AcceptRole);
    // Only the click on Discard loses the text.
    box.setDefaultButton(restore);
    box.setEscapeButton(restore);
    box.exec();
    if (box.clickedButton() != restore) {
        for (const RecoveryStore::Entry &entry : entries)
            m_recovery->discard(entry);
        statusBar()->showMessage(tr("Unsaved changes discarded"), 5000);
        return;
    }

    for (const RecoveryStore::Entry &entry : entries) {
        EditorWidget *editor = nullptr;
        if (!entry.origin.path.isEmpty()) {
            const QString path = QFileInfo(entry.origin.path).absoluteFilePath();
            for (EditorWidget *open : allEditors()) {
                if (open->filePath() == path && !open->document()->isModified())
                    editor = open; // opened with the session
            }
            if (!editor && QFileInfo(path).isReadable()) {
                editor = addEditorTab(path);
            } else if (!editor && !QFileInfo::exists(path)) {
                editor = new EditorWidget(this);
                editor->loadContent(path, {}); // saving creates it again
                insertEditorTab(editor);
            }
            // A text that is not UTF-8 now could not be saved there.
            if (editor && editor->hasDecodeError())
                editor = nullptr;
        }
        if (!editor) {
            editor = addEditorTab();
            if (!entry.origin.path.isEmpty())
                changed << QFileInfo(entry.origin.path).fileName();
        }
        setActiveGroup(groupOf(editor));
        m_tabs->setCurrentWidget(editor);
        editor->replaceText(entry.text); // one undo step back to the file
        editor->document()->setModified(true);
        m_recoveryPending.insert(editor); // also when the text is the same
    }
    saveSession();
    // Copies of the new tabs first, then the old ones go: a crash now loses nothing.
    writeRecoveryCopies();
    m_recovery->waitForWrites();
    for (const RecoveryStore::Entry &entry : entries)
        m_recovery->discard(entry);
    if (changed.isEmpty()) {
        statusBar()->showMessage(tr("Restored %n unsaved file(s)", nullptr, int(entries.size())),
                                 8000);
    } else {
        statusBar()->showMessage(tr("Restored %n unsaved file(s); changed on disk since: %1",
                                    nullptr, int(entries.size()))
                                     .arg(changed.join(QStringLiteral(", "))),
                                 15000);
    }
}

void MainWindow::openFile(const QString &path)
{
    const QString absolute = QFileInfo(path).absoluteFilePath();
    // Already open in either group? focus that tab and make its group active.
    for (QTabWidget *group : m_groups) {
        for (int i = 0; i < group->count(); ++i) {
            auto *editor = qobject_cast<EditorWidget *>(group->widget(i));
            if (editor && editor->filePath() == absolute) {
                setActiveGroup(group);
                group->setCurrentIndex(i);
                return;
            }
        }
    }
    if (addEditorTab(absolute) && !m_restoringSession)
        recordRecent(QStringLiteral("recent/files"), absolute);
    saveSession();
}

EditorWidget *MainWindow::addEditorTab(const QString &path)
{
    auto *editor = new EditorWidget(this);
    if (!path.isEmpty() && !editor->loadFile(path)) {
        QMessageBox::warning(this, tr("AIditor"), tr("Could not open \"%1\".").arg(path));
        delete editor;
        return nullptr;
    }
    if (path.isEmpty())
        editor->setUntitledNumber(++m_untitledCounter);
    insertEditorTab(editor);
    return editor;
}

void MainWindow::insertEditorTab(EditorWidget *editor)
{
    editor->installEventFilter(this); // focus-in marks its group active

    // Wire signals before inserting the tab: addTab/setCurrentIndex fire
    // currentChanged synchronously, which carries an open search to the new
    // editor and makes it emit searchMatchesChanged — that must be connected
    // already or the find bar keeps the old tab's count.
    connect(editor, &QPlainTextEdit::cursorPositionChanged, this,
            &MainWindow::updateCursorPosition);
    connect(editor, &EditorWidget::searchMatchesChanged, this,
            [this, editor](int current, int total) {
                if (editor == currentEditor())
                    m_findBar->setMatchCount(current, total);
            });
    connect(editor, &EditorWidget::reloadedFromDisk, this, [this, editor] {
        statusBar()->showMessage(tr("%1 was changed on disk — reloaded").arg(editor->displayName()),
                                 4000);
        m_fileTree->refreshGit();
    });
    connect(editor, &EditorWidget::fileRemovedFromDisk, this, [this, editor] {
        setTabLabel(groupOf(editor), editor);
        statusBar()->showMessage(
            tr("%1 was deleted on disk — kept in editor").arg(editor->displayName()), 6000);
    });
    connect(editor, &EditorWidget::urlsDropped, this, &MainWindow::openDroppedUrls);
    connect(editor, &EditorWidget::contextMenuRequested, this, [this, editor](QMenu *menu) {
        m_actionCommands->addSubmenu(menu, true, editor->textCursor().hasSelection());
    });
    connect(editor, &EditorWidget::lineEndingChanged, this, [this, editor] {
        if (editor == currentEditor())
            updateEolButton();
    });
    connect(editor, &EditorWidget::indentStyleChanged, this, [this, editor] {
        if (editor == currentEditor())
            updateIndentButton();
    });
    connect(editor, &EditorWidget::encodingChanged, this, [this, editor] {
        if (editor == currentEditor()) {
            updateEncodingLabel();
            updateReadOnlyLabel(); // decode errors imply read-only
        }
    });
    connect(editor, &EditorWidget::externalChangeConflict, this, [this, editor] {
        setActiveGroup(groupOf(editor));
        m_tabs->setCurrentWidget(editor);
        QMessageBox box(QMessageBox::Warning, tr("File changed on disk"),
                        tr("\"%1\" changed on disk but has unsaved changes in the editor.\n\n"
                           "Reload from disk? Undo brings your edits back.")
                            .arg(editor->displayName()),
                        QMessageBox::NoButton, this);
        const QPushButton *reload = box.addButton(tr("Reload"), QMessageBox::DestructiveRole);
        // The box may open while the user types: Enter must not lose the edits.
        box.setDefaultButton(box.addButton(tr("Keep my edits"), QMessageBox::RejectRole));
        box.exec();
        if (box.clickedButton() == reload)
            editor->reloadFromDisk();
    });
    connect(editor->document(), &QTextDocument::modificationChanged, this,
            [this, editor](bool modified) {
                QTabWidget *g = groupOf(editor);
                updateTabIndicators(g); // dirty dot lives on the close button
                updateWindowTitle();
                if (!modified) {
                    dropRecoveryCopy(editor); // saved, reloaded or undone
                    m_fileTree->refreshGit(); // a save (clean transition) changes git state
                }
            });
    // Per key only a note and a timer restart; the text is copied when it fires.
    connect(editor->document(), &QTextDocument::contentsChanged, this, [this, editor] {
        m_recoveryPending.insert(editor);
        m_recoveryTimer->start();
    });
    connect(editor, &EditorWidget::filePathChanged, this, [this, editor] {
        QTabWidget *g = groupOf(editor);
        setTabLabel(g, editor);
        g->setTabIcon(g->indexOf(editor), FileIconProvider::fileIcon(editor->filePath()));
        updateWindowTitle();
        if (editor == currentEditor()) {
            updateReadOnlyLabel();
            updatePathLabel();
        }
    });
    connect(editor, &EditorWidget::languageChanged, this, [this, editor] {
        if (editor == currentEditor()) {
            updateLanguageBox();
            updateCommentAction();
        }
    });
    connect(editor, &EditorWidget::zoomRequested, this, [this](int steps) {
        m_zoom = qMax(1 - SettingsDialog::editorFont().pointSize(), m_zoom + steps);
        applyZoom();
    });
    connect(editor, &EditorWidget::escapePressed, this, [this] {
        if (m_findBar->isVisible())
            hideFindBar();
    });
    editor->setZoom(m_zoom); // new tab inherits the window zoom level
    m_languageFeatures->addEditor(editor);
    trackPlaces(editor);

    const int index =
        m_tabs->addTab(editor, FileIconProvider::fileIcon(editor->filePath()), tabTitle(editor));
    m_tabs->setCurrentIndex(index);
    updateTabIndicators(m_tabs);
    updateCentralView(); // leave the welcome page now that a tab exists
    refreshTabTitles();  // a new same-named file disambiguates existing tabs
    if (editor->hasDecodeError()) {
        statusBar()->showMessage(
            tr("\"%1\" is not valid UTF-8 — opened read-only").arg(editor->displayName()), 8000);
    } else if (editor->isLargeFileMode()) {
        statusBar()->showMessage(
            tr("\"%1\" is large — syntax highlighting and word wrap are disabled")
                .arg(editor->displayName()),
            8000);
    }

    editor->setFocus();
    updateLanguageBox();
}

void MainWindow::applyZoom()
{
    for (EditorWidget *editor : allEditors())
        editor->setZoom(m_zoom);
}

void MainWindow::reopenClosedTab()
{
    while (!m_closedTabs.isEmpty()) {
        const ClosedTab closed = m_closedTabs.takeLast();
        if (QFile::exists(closed.path)) {
            openFileAt(closed.path, closed.place);
            return;
        }
    }
}

void MainWindow::openFileAt(const QString &path, const EditorPlace &place)
{
    const QString absolute = QFileInfo(path).absoluteFilePath();
    for (const EditorWidget *editor : allEditors()) {
        if (editor->filePath() == absolute) {
            openFile(absolute); // selects it where it is
            return;
        }
    }
    setActiveGroup(groupForPlace(place));
    openFile(absolute);
    auto *editor = currentEditor();
    if (!editor || editor->filePath() != absolute) {
        collapseIfEmpty(m_tabs); // could not open it: no empty group is left
        return;
    }
    editor->applyPlace(place);
    saveSession(); // openFile() saved the place before it was applied
}

QTabWidget *MainWindow::groupForPlace(const EditorPlace &place)
{
    if (place.group <= 0)
        return m_groups.first();
    if (m_groups.size() >= 2)
        return m_groups[1];
    return m_groups.first()->count() > 0 ? addRightGroup() : m_groups.first();
}

EditorPlace MainWindow::placeOf(const EditorWidget *editor) const
{
    EditorPlace place = editor->place();
    place.group = qMax(0, int(m_groups.indexOf(groupOf(editor))));
    return place;
}

bool MainWindow::save()
{
    auto *editor = currentEditor();
    if (!editor)
        return false;
    if (editor->filePath().isEmpty())
        return saveAs();
    if (editor->hasDecodeError()) {
        QMessageBox::warning(this, tr("AIditor"),
                             tr("\"%1\" is not valid UTF-8 and is read-only; saving "
                                "would corrupt the file.")
                                 .arg(editor->displayName()));
        return false;
    }
    bool saved = editor->saveFile();
    if (!saved && editor->diskChangedSinceSync()) {
        QMessageBox box(QMessageBox::Warning, tr("File changed on disk"),
                        tr("\"%1\" changed on disk since it was opened or last saved.\n\n"
                           "Overwrite it with the text in the editor? Reload takes the text on "
                           "disk; undo brings your edits back.")
                            .arg(editor->displayName()),
                        QMessageBox::Cancel, this);
        const QPushButton *overwrite = box.addButton(tr("Overwrite"), QMessageBox::DestructiveRole);
        const QPushButton *reload = box.addButton(tr("Reload"), QMessageBox::ActionRole);
        // Enter must not write over the other program's text.
        box.setDefaultButton(QMessageBox::Cancel);
        box.setEscapeButton(QMessageBox::Cancel);
        editor->noteDiskChangeAsked(); // the file watch must not ask again meanwhile
        box.exec();
        if (box.clickedButton() == reload) {
            editor->reloadFromDisk();
            return false;
        }
        if (box.clickedButton() != overwrite)
            return false;
        saved = editor->saveFile({}, EditorWidget::DiskChange::Overwrite);
    }
    if (!saved) {
        if (!editor->isFileWritable()) {
            QMessageBox box(QMessageBox::Warning, tr("AIditor"),
                            tr("\"%1\" is write-protected and cannot be saved "
                               "in place.")
                                .arg(editor->displayName()),
                            QMessageBox::Cancel, this);
            QPushButton *saveAsButton = box.addButton(tr("Save as…"), QMessageBox::AcceptRole);
            box.exec();
            if (box.clickedButton() == saveAsButton)
                return saveAs();
            return false;
        }
        QMessageBox::warning(this, tr("AIditor"),
                             tr("Could not save \"%1\".").arg(editor->filePath()));
        return false;
    }
    return true;
}

bool MainWindow::saveAs()
{
    auto *editor = currentEditor();
    if (!editor)
        return false;
    if (editor->hasDecodeError()) {
        QMessageBox::warning(this, tr("AIditor"),
                             tr("\"%1\" is not valid UTF-8; saving a copy would "
                                "replace the undecodable bytes with �.")
                                 .arg(editor->displayName()));
        return false;
    }
    const QString path = QFileDialog::getSaveFileName(this, tr("Save as"), editor->filePath());
    if (path.isEmpty())
        return false;
    if (QFileInfo(path).absoluteFilePath() == editor->filePath())
        return save(); // asks if the file changed on disk
    if (!editor->saveFile(path)) {
        QMessageBox::warning(this, tr("AIditor"), tr("Could not save \"%1\".").arg(path));
        return false;
    }
    recordRecent(QStringLiteral("recent/files"), editor->filePath());
    saveSession();
    return true;
}

void MainWindow::saveAll()
{
    QStringList failed;
    QStringList changedOnDisk;
    int saved = 0;
    for (EditorWidget *editor : allEditors()) {
        // Untitled tabs and files changed on disk are skipped: Save All must
        // not ask (its main use is flushing edits before an AI plugin reads them).
        if (!editor->document()->isModified() || editor->filePath().isEmpty())
            continue;
        if (editor->saveFile())
            ++saved;
        else if (editor->diskChangedSinceSync())
            changedOnDisk << editor->displayName();
        else
            failed << editor->displayName();
    }
    QStringList problems;
    if (!changedOnDisk.isEmpty())
        problems << tr("Not saved, changed on disk: %1").arg(changedOnDisk.join(QStringLiteral(", ")));
    if (!failed.isEmpty())
        problems << tr("Could not save: %1").arg(failed.join(QStringLiteral(", ")));
    if (!problems.isEmpty()) {
        QMessageBox::warning(this, tr("AIditor"), problems.join(QStringLiteral("\n\n")));
    } else if (saved > 0) {
        statusBar()->showMessage(tr("Saved %n file(s)", nullptr, saved), 4000);
    }
}

void MainWindow::closeTab(int index)
{
    closeTabIn(m_tabs, index);
}

void MainWindow::closeTabIn(QTabWidget *group, int index)
{
    auto *editor = qobject_cast<EditorWidget *>(group->widget(index));
    if (!editor || !maybeSave(editor))
        return;
    // Saved, or its changes discarded. Forgotten here, the only place a tab ends
    // before the window does.
    dropRecoveryCopy(editor);
    disconnect(editor->document(), &QTextDocument::contentsChanged, this, nullptr);
    m_recoveryIds.remove(editor);
    // Remember the file and place so Reopen Closed Tab (Ctrl+Shift+T) can restore them.
    if (!editor->filePath().isEmpty()) {
        m_closedTabs.removeIf(
            [path = editor->filePath()](const ClosedTab &closed) { return closed.path == path; });
        m_closedTabs.append({editor->filePath(), placeOf(editor)});
        while (m_closedTabs.size() > 20)
            m_closedTabs.removeFirst();
    }
    group->removeTab(index);
    editor->deleteLater();
    collapseIfEmpty(group); // remove a now-empty second group
    refreshTabTitles();     // a removed duplicate may no longer need its dir suffix
    updateCentralView();    // back to the welcome page if that was the last tab
    saveSession();
}

bool MainWindow::maybeSave(EditorWidget *editor)
{
    if (!editor->document()->isModified())
        return true;
    setActiveGroup(groupOf(editor));
    m_tabs->setCurrentWidget(editor);
    const auto choice = QMessageBox::warning(
        this, tr("AIditor"), tr("\"%1\" has unsaved changes.").arg(editor->displayName()),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
    switch (choice) {
    case QMessageBox::Save:
        return save();
    case QMessageBox::Cancel:
        return false;
    default:
        return true;
    }
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    // Focusing an editor makes its group the active one (so find / status bar
    // track the pane you're typing in), even without a tab change.
    if (event->type() == QEvent::FocusIn) {
        if (auto *editor = qobject_cast<EditorWidget *>(watched)) {
            QTabWidget *group = groupOf(editor);
            if (group != m_tabs)
                setActiveGroup(group);
        }
    }
    // Keep the overlaid find bar anchored when its editor group resizes.
    // (m_findBar may not exist yet: the first group is configured before it.)
    if (event->type() == QEvent::Resize && m_findBar) {
        if (auto *group = qobject_cast<QTabWidget *>(watched);
            group && group == m_findBar->parentWidget())
            positionFindBar();
    }
    // Keep the overlaid hide chevron glued to the dock switcher row.
    if (watched == m_leftDockTabBar) {
        switch (event->type()) {
        case QEvent::Resize:
        case QEvent::Move:
        case QEvent::Show:
            positionDockSwitcherHide();
            break;
        case QEvent::Hide:
            m_dockSwitcherHide->hide();
            break;
        default:
            break;
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::showEvent(QShowEvent *event)
{
    QMainWindow::showEvent(event);
    if (m_applyDockSizesOnShow) {
        m_applyDockSizesOnShow = false;
        // Queued: the (possibly restored) dock layout is applied during the
        // first layout activation; resizeDocks before that would be undone.
        QTimer::singleShot(0, this, [this] { applyDefaultDockSizes(); });
    }
    // Not earlier: a sandbox needs the restored project, and the dialog for rights
    // belongs on top of the window.
    if (!std::exchange(m_pluginsStarted, true))
        QTimer::singleShot(0, this, [this] { m_pluginHost->startEnabledPlugins(this); });
}

void MainWindow::resizeEvent(QResizeEvent *event)
{
    QMainWindow::resizeEvent(event);
    if (m_dockSwitcherHide)
        positionDockSwitcherHide();
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    // maybeSave() focuses each modified tab it prompts for; restore the tab
    // the user actually had focused before persisting the session (saving
    // afterwards also captures paths assigned by Save As during the prompts).
    QTabWidget *currentGroup = m_tabs;
    QWidget *current = m_tabs->currentWidget();
    for (EditorWidget *editor : allEditors()) {
        if (!maybeSave(editor)) {
            event->ignore();
            return;
        }
    }
    setActiveGroup(currentGroup);
    if (current && currentGroup->indexOf(current) >= 0)
        currentGroup->setCurrentWidget(current);
    // A normal close: every tab was saved or its changes discarded.
    m_recoveryTimer->stop();
    m_recoveryPending.clear();
    m_recoveryCopied.clear();
    m_recovery->clear();
    saveSession();
    QSettings settings;
    settings.setValue(QStringLiteral("session/geometry"), saveGeometry());
    settings.setValue(QStringLiteral("session/windowState"), saveState());
    event->accept();
}

void MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasUrls())
        event->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent *event)
{
    openDroppedUrls(event->mimeData()->urls());
    event->acceptProposedAction();
}

void MainWindow::openDroppedUrls(const QList<QUrl> &urls)
{
    for (const QUrl &url : urls) {
        if (!url.isLocalFile())
            continue;
        const QString path = url.toLocalFile();
        if (QFileInfo(path).isDir())
            openFolderPath(path);
        else
            openFile(path);
    }
}

void MainWindow::showFindBar(bool withReplace)
{
    auto *editor = currentEditor();
    if (!editor)
        return;
    QString selected = editor->textCursor().selectedText();
    if (selected.contains(QChar(0x2029))) // multi-line selection: don't prefill
        selected.clear();
    if (m_findBar->parentWidget() != m_tabs)
        m_findBar->setParent(m_tabs);
    m_findBar->open(withReplace, selected);
    positionFindBar();
}

void MainWindow::positionFindBar()
{
    // Anchor the bar to the top of the active editor group, just below its tab
    // bar — where IntelliJ/VSCode attach the search widget. isHidden(), not
    // isVisible(): this also runs from resize events delivered while the
    // window itself is still becoming visible.
    auto *group = qobject_cast<QTabWidget *>(m_findBar->parentWidget());
    if (!m_findBar->isHidden() && group) {
        const int top = group->tabBar()->isHidden() ? 0 : group->tabBar()->height();
        m_findBar->setGeometry(0, top, group->width(), m_findBar->sizeHint().height());
        m_findBar->raise();
    }
    updateFindBarMargins(); // the height changes with Replace
}

void MainWindow::updateFindBarMargins()
{
    if (!m_findBar)
        return; // the first group is configured before the bar exists
    const auto *group =
        m_findBar->isHidden() ? nullptr : qobject_cast<QTabWidget *>(m_findBar->parentWidget());
    const auto *covered = group ? qobject_cast<EditorWidget *>(group->currentWidget()) : nullptr;
    for (EditorWidget *editor : allEditors())
        editor->setTopMargin(editor == covered ? m_findBar->height() : 0);
}

void MainWindow::positionDockSwitcherHide()
{
    // The Explorer|Search switcher is QMainWindow's internal dock tab bar (a
    // direct child); overlay the hide chevron on its right edge so the
    // tabified island keeps a single header row. The bar only exists (and is
    // only visible) while both docks are shown.
    QTabBar *bar = nullptr;
    const QList<QTabBar *> bars = findChildren<QTabBar *>(QString(), Qt::FindDirectChildrenOnly);
    for (QTabBar *candidate : bars) {
        if (candidate->isVisible()) {
            bar = candidate;
            break;
        }
    }
    if (m_leftDockTabBar != bar) {
        if (m_leftDockTabBar)
            m_leftDockTabBar->removeEventFilter(this);
        if (bar) {
            bar->installEventFilter(this); // follow resizes/moves of the row
            // QMainWindow deletes its dock tab bars when docks untabify —
            // never hold (or later removeEventFilter on) a dangling pointer.
            connect(bar, &QObject::destroyed, this, [this, bar] {
                if (m_leftDockTabBar == bar)
                    m_leftDockTabBar = nullptr;
            });
        }
        m_leftDockTabBar = bar;
    }
    if (!bar) {
        m_dockSwitcherHide->hide();
        return;
    }
    const QRect row = bar->geometry();
    const int size = m_dockSwitcherHide->width();
    m_dockSwitcherHide->move(row.right() - size - 3, row.y() + (row.height() - size) / 2);
    m_dockSwitcherHide->raise();
    m_dockSwitcherHide->show();
}

void MainWindow::hideFindBar()
{
    m_findBar->hide();
    updateFindBarMargins(); // no editor keeps room for the bar
    // No group keeps marks; the bar still remembers the term for F3.
    for (QTabWidget *group : std::as_const(m_groups)) {
        if (auto *editor = qobject_cast<EditorWidget *>(group->currentWidget()))
            editor->setSearchTerm(QString(), false);
    }
    if (m_searchEditor)
        m_searchEditor->setSearchTerm(QString(), false);
    if (auto *editor = currentEditor())
        editor->setFocus();
}

void MainWindow::gotoLine()
{
    auto *editor = currentEditor();
    if (!editor)
        return;
    const std::optional<NavigationPlace> before = currentPlace();
    bool ok = false;
    const int line = QInputDialog::getInt(this, tr("Go to line"), tr("Line:"),
                                          editor->textCursor().blockNumber() + 1, 1,
                                          editor->document()->blockCount(), 1, &ok);
    if (ok && editor == currentEditor()) {
        editor->gotoLine(line);
        recordJump(before);
    }
}

void MainWindow::updateCursorPosition()
{
    auto *editor = currentEditor();
    // File-state status items disappear (not just disable) without an editor:
    // on the welcome page they would describe a file that doesn't exist.
    m_cursorButton->setVisible(editor != nullptr);
    if (!editor) {
        m_cursorButton->setText(QString());
        return;
    }
    const QTextCursor cursor = editor->textCursor();
    QString text =
        QStringLiteral("%1:%2").arg(cursor.blockNumber() + 1).arg(cursor.positionInBlock() + 1);
    if (cursor.hasSelection()) {
        const int selected = cursor.selectionEnd() - cursor.selectionStart();
        text += tr(" (%1 selected)").arg(selected);
    }
    m_cursorButton->setText(text);
}

void MainWindow::updateWindowTitle()
{
    auto *editor = currentEditor();
    setWindowTitle(editor ? tr("%1 — AIditor").arg(tabTitle(editor)) : QStringLiteral("AIditor"));
}

void MainWindow::updateEolButton()
{
    auto *editor = currentEditor();
    m_eolButton->setVisible(editor != nullptr);
    m_eolButton->setEnabled(editor != nullptr);
    if (editor && editor->mixedLineEndings())
        m_eolButton->setText(tr("Mixed"));
    else
        m_eolButton->setText(editor && editor->crlfLineEndings() ? QStringLiteral("CRLF")
                                                                 : QStringLiteral("LF"));
}

void MainWindow::updateIndentButton()
{
    auto *editor = currentEditor();
    m_indentButton->setVisible(editor != nullptr);
    m_indentButton->setEnabled(editor != nullptr);
    if (!editor)
        return;
    const int checked = editor->indentsWithSpaces() ? editor->indentWidth() : 0;
    m_indentButton->setText(checked ? tr("Spaces: %1").arg(checked) : tr("Tabs"));
    // A width the menu does not offer (a tab width of 3, say) checks nothing.
    if (QAction *current = m_indentChoices->checkedAction())
        current->setChecked(false);
    for (QAction *action : m_indentChoices->actions()) {
        if (action->data().toInt() == checked)
            action->setChecked(true);
    }
}

void MainWindow::updateReadOnlyLabel()
{
    const auto *editor = currentEditor();
    if (editor && editor->hasDecodeError()) {
        // Read-only because of the encoding, not file permissions.
        m_readOnlyLabel->setToolTip(tr("Read-only: the file is not valid UTF-8."));
        m_readOnlyLabel->setVisible(true);
    } else {
        m_readOnlyLabel->setToolTip(tr("The file is write-protected; use Save as to save a copy."));
        m_readOnlyLabel->setVisible(editor && !editor->isFileWritable());
    }
}

void MainWindow::updateEncodingLabel()
{
    const auto *editor = currentEditor();
    m_encodingLabel->setVisible(editor != nullptr);
    const bool warning = editor && editor->hasDecodeError();
    if (warning) {
        m_encodingLabel->setText(tr("Invalid UTF-8"));
        m_encodingLabel->setToolTip(tr("Not valid UTF-8 — shown read-only; saving is disabled to "
                                       "protect the file."));
    } else {
        m_encodingLabel->setText(editor && editor->utf8Bom() ? QStringLiteral("UTF-8 BOM")
                                                             : QStringLiteral("UTF-8"));
        m_encodingLabel->setToolTip(tr("File encoding"));
    }
    if (m_encodingLabel->property("warning").toBool() != warning) {
        m_encodingLabel->setProperty("warning", warning);
        m_encodingLabel->style()->unpolish(m_encodingLabel);
        m_encodingLabel->style()->polish(m_encodingLabel);
    }
}

void MainWindow::updatePathLabel()
{
    const auto *editor = currentEditor();
    const QString path = editor ? editor->filePath() : QString();
    if (path.isEmpty()) {
        m_pathLabel->clear();
        m_pathLabel->setToolTip(QString());
    } else {
        QString shown = path;
        if (!m_projectRoot.isEmpty() && path.startsWith(m_projectRoot + QLatin1Char('/')))
            shown = QDir(m_projectRoot).relativeFilePath(path);
        // QLabel doesn't elide; do it here so a deep path can't push the
        // permanent status items off the right edge.
        m_pathLabel->setText(m_pathLabel->fontMetrics().elidedText(shown, Qt::ElideMiddle, 420));
        m_pathLabel->setToolTip(path);
    }
    updatePathLabelVisibility();
}

void MainWindow::updatePathLabelVisibility()
{
    // The path and status messages share the left of the status bar: the path
    // gives way to a message and comes back when it ends.
    m_pathLabel->setVisible(!m_pathLabel->text().isEmpty()
                            && statusBar()->currentMessage().isEmpty());
}

void MainWindow::updateLanguageBox()
{
    auto *editor = currentEditor();
    m_languageBox->setVisible(editor != nullptr);
    m_languageBox->setEnabled(editor != nullptr);
    if (!editor)
        return;
    const int index = m_languageBox->findData(editor->language()->id);
    if (index >= 0)
        m_languageBox->setCurrentIndex(index);
}

QString MainWindow::tabTitle(const EditorWidget *editor) const
{
    QString title = editor->displayName();
    // Disambiguate identically-named files by their parent directory
    // (two CMakeLists.txt would otherwise be indistinguishable).
    if (!editor->filePath().isEmpty()) {
        for (const EditorWidget *other : allEditors()) {
            if (other != editor && !other->filePath().isEmpty() &&
                other->displayName() == title) {
                title += QStringLiteral(" — %1").arg(QFileInfo(editor->filePath()).dir().dirName());
                break;
            }
        }
    }
    return title;
}

void MainWindow::setTabLabel(QTabWidget *group, const EditorWidget *editor)
{
    const int index = group->indexOf(const_cast<EditorWidget *>(editor));
    if (index < 0)
        return;
    group->setTabText(index, tabTitle(editor));
    group->setTabToolTip(index, editor->filePath().isEmpty()
                                    ? editor->displayName()
                                    : QDir::toNativeSeparators(editor->filePath()));
}

EditorWidget *MainWindow::currentEditor() const
{
    return qobject_cast<EditorWidget *>(m_tabs->currentWidget());
}

QList<QAction *> MainWindow::menuCommands() const
{
    // Every leaf command from the menu bar (recursively), without the
    // transient entries of the recent menus: the palette lists recent files
    // in its file mode, and they are no targets for shortcuts.
    QList<QAction *> commands;
    std::function<void(QMenu *)> collect = [&](QMenu *menu) {
        for (QAction *action : menu->actions()) {
            if (action->menu())
                collect(action->menu());
            else if (!action->isSeparator() && !action->text().isEmpty() &&
                     !action->property("transientCommand").toBool())
                commands.append(action);
        }
    };
    for (QAction *top : menuBar()->actions()) {
        if (top->menu())
            collect(top->menu());
    }
    return commands;
}

QTabWidget *MainWindow::configureGroup(QTabWidget *group)
{
    group->installEventFilter(this); // resize keeps the find bar anchored
    // No setTabsClosable: the close buttons are custom (they double as the
    // modified-dot indicator) and are installed by updateTabIndicators().
    group->setMovable(true);
    group->setDocumentMode(true);
    // Long names keep their ending; tabs keep their width and the strip
    // scrolls (EditorTabBar).
    group->setElideMode(Qt::ElideMiddle);
    group->setUsesScrollButtons(true);
    group->tabBar()->setExpanding(false);
    // The group is an island: the stylesheet paints its rounded tab strip
    // (a plain QTabWidget skips stylesheet backgrounds without the
    // attribute), and the style's tab-base hairline would cut across it.
    group->setAttribute(Qt::WA_StyledBackground, true);
    group->tabBar()->setDrawBase(false);
    // Split-editor affordance in the tab strip's right corner (the action
    // itself lives in the View menu; this is just the visible handle).
    auto *splitButton = new QToolButton(group);
    splitButton->setObjectName(QStringLiteral("tabCornerButton"));
    splitButton->setAutoRaise(true);
    splitButton->setFocusPolicy(Qt::NoFocus);
    splitButton->setIcon(QIcon(QStringLiteral(":/theme/icons/split.svg")));
    splitButton->setIconSize(QSize(16, 16));
    splitButton->setFixedSize(24, 24);
    splitButton->setToolTip(tr("Split editor right (Ctrl+\\)"));
    connect(splitButton, &QToolButton::clicked, this, &MainWindow::splitEditorRight);
    auto *corner = new QWidget(group);
    auto *cornerLayout = new QHBoxLayout(corner);
    cornerLayout->setContentsMargins(4, 0, 4, 0);
    cornerLayout->setSpacing(0);
    cornerLayout->addWidget(splitButton);
    group->setCornerWidget(corner, Qt::TopRightCorner);
    connect(group, &QTabWidget::currentChanged, this, [this, group] {
        setActiveGroup(group);
        updateTabIndicators(group);
    });
    return group;
}

void MainWindow::updateTabIndicators(QTabWidget *group)
{
    QTabBar *bar = group->tabBar();
    for (int i = 0; i < bar->count(); ++i) {
        auto *button = static_cast<TabCloseButton *>(bar->tabButton(i, QTabBar::RightSide));
        if (!button) {
            button = new TabCloseButton(bar);
            // The button resolves its tab at click time — indices shift as
            // tabs are moved/closed, the button follows its tab.
            connect(button, &QToolButton::clicked, this, [this, group, button] {
                QTabBar *b = group->tabBar();
                for (int j = 0; j < b->count(); ++j) {
                    if (b->tabButton(j, QTabBar::RightSide) == button) {
                        closeTabIn(group, j);
                        return;
                    }
                }
            });
            bar->setTabButton(i, QTabBar::RightSide, button);
        }
        const auto *editor = qobject_cast<EditorWidget *>(group->widget(i));
        button->setState(editor && editor->document()->isModified(),
                         i == group->currentIndex());
    }
}

void MainWindow::updateProjectButton()
{
    m_projectButton->setText(m_projectRoot.isEmpty() ? tr("Open folder")
                                                     : QFileInfo(m_projectRoot).fileName());
    m_projectButton->setToolTip(m_projectRoot.isEmpty() ? tr("Open a project folder")
                                                        : m_projectRoot);
}

void MainWindow::setActiveGroup(QTabWidget *group)
{
    if (!group)
        return;
    m_tabs = group; // m_tabs is the active group
    // An open find bar follows the active group (it searches that editor).
    if (m_findBar && m_findBar->isVisible() && m_findBar->parentWidget() != m_tabs) {
        m_findBar->setParent(m_tabs);
        m_findBar->show(); // setParent hides the widget
        positionFindBar();
    }
    syncToCurrentEditor();
    updateFindBarMargins(); // a tab change moves the room to the new current editor
}

void MainWindow::syncToCurrentEditor()
{
    updateWindowTitle();
    updateCursorPosition();
    updateLanguageBox();
    updateEolButton();
    updateIndentButton();
    updateEncodingLabel();
    updateReadOnlyLabel();
    updatePathLabel();
    updateCodeActions();
    updateCommentAction();
    // Carry an open search over to the newly focused editor. Only that editor
    // shows matches, so the one that is left drops its search.
    auto *current = currentEditor();
    if (m_searchEditor && m_searchEditor != current)
        m_searchEditor->setSearchTerm(QString(), false);
    m_searchEditor = current;
    if (auto *editor = current) {
        editor->setSearchTerm(m_findBar->isVisible() ? m_findBar->searchTerm() : QString(),
                              m_findBar->caseSensitive(), m_findBar->wholeWord(),
                              m_findBar->regex());
    }
}

QTabWidget *MainWindow::groupOf(const EditorWidget *editor) const
{
    for (QTabWidget *group : m_groups) {
        if (group->indexOf(const_cast<EditorWidget *>(editor)) >= 0)
            return group;
    }
    return m_tabs;
}

QList<EditorWidget *> MainWindow::allEditors() const
{
    QList<EditorWidget *> editors;
    for (QTabWidget *group : m_groups) {
        for (int i = 0; i < group->count(); ++i) {
            if (auto *editor = qobject_cast<EditorWidget *>(group->widget(i)))
                editors.append(editor);
        }
    }
    return editors;
}

void MainWindow::splitEditorRight()
{
    // Move the active tab into a second group. Splitting a lone tab away from
    // its own group would just collapse back — no-op.
    if (m_groups.size() >= 2 || m_tabs->count() <= 1)
        return;
    auto *editor = currentEditor();
    if (!editor)
        return;
    auto *right = addRightGroup();

    m_tabs->removeTab(m_tabs->indexOf(editor)); // reparents out
    const int index =
        right->addTab(editor, FileIconProvider::fileIcon(editor->filePath()), QString());
    setTabLabel(right, editor);
    right->setCurrentIndex(index);
    updateTabIndicators(right);
    setActiveGroup(right);
    editor->setFocus();
    saveSession();
}

QTabWidget *MainWindow::addRightGroup()
{
    auto *right = configureGroup(new EditorTabWidget(this));
    m_groups.append(right);
    m_editorSplitter->addWidget(right);
    m_editorSplitter->setSizes({1, 1});
    return right;
}

void MainWindow::collapseIfEmpty(QTabWidget *group)
{
    // Never remove the last group; the welcome page covers the empty state.
    if (group->count() > 0 || m_groups.size() < 2)
        return;
    m_groups.removeOne(group);
    // The find bar must not die with the group it is overlaid on.
    if (m_findBar->parentWidget() == group) {
        const bool wasOpen = !m_findBar->isHidden();
        m_findBar->setParent(m_groups.first()); // setParent hides the widget
        if (wasOpen)
            m_findBar->show();
    }
    group->deleteLater();
    setActiveGroup(m_groups.first());
    positionFindBar();
}
