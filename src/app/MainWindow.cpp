#include "MainWindow.h"

#include "AssistantDock.h"
#include "CommandPalette.h"
#include "FileTreeDock.h"
#include "FindBar.h"
#include "FindInFilesDock.h"
#include "SettingsDialog.h"
#include "WelcomeWidget.h"
#include "editor/EditorWidget.h"
#include "editor/Language.h"
#include "plugins/PluginHost.h"
#include "plugins/PluginManifest.h"
#include "plugins/PluginProcess.h"

#include <QCloseEvent>
#include <QComboBox>
#include <QDir>
#include <QDragEnterEvent>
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
#include <QSettings>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStyle>
#include <QTabBar>
#include <QTabWidget>
#include <QToolBar>
#include <QToolButton>

#include <functional>

namespace {

bool copyRecursively(const QString &source, const QString &destination)
{
    if (!QDir().mkpath(destination))
        return false;
    const QDir sourceDir(source);
    const QFileInfoList entries =
        sourceDir.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QFileInfo &entry : entries) {
        const QString target = destination + QLatin1Char('/') + entry.fileName();
        if (entry.isDir()) {
            if (!copyRecursively(entry.absoluteFilePath(), target))
                return false;
        } else if (!QFile::copy(entry.absoluteFilePath(), target)) {
            return false;
        }
    }
    return true;
}

} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , m_tabs(new QTabWidget(this))
    , m_cursorButton(new QToolButton(this))
    , m_languageBox(new QComboBox(this))
    , m_fileTree(new FileTreeDock(this))
    , m_pluginHost(new PluginHost(this, this))
    , m_assistant(nullptr)
{
    configureGroup(m_tabs); // m_tabs is the first (and active) editor group
    m_groups.append(m_tabs);

    m_findBar = new FindBar(this);
    m_findBar->hide();

    // The central area swaps between the welcome page (no tabs open) and the
    // editor splitter (one or two side-by-side groups). The find bar sits above.
    m_welcome = new WelcomeWidget(this);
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

    auto *central = new QWidget(this);
    auto *centralLayout = new QVBoxLayout(central);
    centralLayout->setContentsMargins(0, 0, 0, 0);
    centralLayout->setSpacing(0);
    centralLayout->addWidget(m_findBar);
    centralLayout->addWidget(m_centralStack, 1);
    setCentralWidget(central);

    connect(m_findBar, &FindBar::searchChanged, this,
            [this](const QString &term, bool caseSensitive, bool wholeWord, bool regex) {
                if (auto *editor = currentEditor())
                    editor->setSearchTerm(term, caseSensitive, wholeWord, regex);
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

    addDockWidget(Qt::LeftDockWidgetArea, m_fileTree);
    m_fileTree->hide();
    connect(m_fileTree, &FileTreeDock::fileActivated, this, &MainWindow::openFile);

    m_findInFiles = new FindInFilesDock(this);
    addDockWidget(Qt::LeftDockWidgetArea, m_findInFiles);
    m_findInFiles->hide();
    connect(m_findInFiles, &FindInFilesDock::openLocation, this,
            [this](const QString &path, int line, int) {
                openFile(path);
                if (auto *editor = currentEditor())
                    editor->gotoLine(line);
            });
    connect(m_fileTree, &FileTreeDock::branchChanged, this, [this](const QString &branch) {
        m_branchLabel->setText(branch.isEmpty() ? QString()
                                                : QStringLiteral("⎇ ") + branch);
        m_branchLabel->setVisible(!branch.isEmpty());
    });

    // Bundled monochrome icons keep the chrome consistent across platforms
    // (system icon themes are colorful and clash with the flat dark chrome).
    const auto themeIcon = [](const char *name) {
        return QIcon(QStringLiteral(":/theme/icons/") + QLatin1String(name) +
                     QStringLiteral(".svg"));
    };

    auto *actionNew = new QAction(themeIcon("new-file"), tr("&New"), this);
    actionNew->setShortcut(QKeySequence::New);
    connect(actionNew, &QAction::triggered, this, &MainWindow::newFile);

    auto *actionOpen = new QAction(themeIcon("folder"), tr("&Open…"), this);
    actionOpen->setShortcut(QKeySequence::Open);
    connect(actionOpen, &QAction::triggered, this, &MainWindow::open);

    auto *actionOpenFolder = new QAction(themeIcon("folder-open"), tr("Open &Folder…"), this);
    // VSCode's Open Folder chord; Ctrl+Shift+O is reserved for Go to Symbol.
    actionOpenFolder->setShortcut(QKeySequence(QStringLiteral("Ctrl+K, Ctrl+O")));
    connect(actionOpenFolder, &QAction::triggered, this, &MainWindow::openFolder);

    auto *actionSave = new QAction(themeIcon("save"), tr("&Save"), this);
    actionSave->setShortcut(QKeySequence::Save);
    connect(actionSave, &QAction::triggered, this, &MainWindow::save);

    auto *actionSaveAs = new QAction(tr("Save &As…"), this);
    actionSaveAs->setShortcut(QKeySequence::SaveAs);
    connect(actionSaveAs, &QAction::triggered, this, &MainWindow::saveAs);

    auto *actionSaveAll = new QAction(tr("Save A&ll"), this);
    // QKeySequence::SaveAs already claims Ctrl+Shift+S on Linux.
    actionSaveAll->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+S")));
    connect(actionSaveAll, &QAction::triggered, this, &MainWindow::saveAll);

    auto *actionCloseTab = new QAction(tr("&Close Tab"), this);
    // Plural: QKeySequence::Close is {Ctrl+F4, Ctrl+W} on Linux but
    // setShortcut would bind only the first — Ctrl+W is the expected one.
    actionCloseTab->setShortcuts(QKeySequence::Close);
    connect(actionCloseTab, &QAction::triggered, this,
            [this] { closeTab(m_tabs->currentIndex()); });

    auto *actionReopenTab = new QAction(tr("Reopen Closed Tab"), this);
    actionReopenTab->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+T")));
    connect(actionReopenTab, &QAction::triggered, this, &MainWindow::reopenClosedTab);
    addAction(actionReopenTab);

    auto *actionSettings = new QAction(themeIcon("gear"), tr("Se&ttings…"), this);
    // Preferences resolves to a media key on Linux; Ctrl+, is the convention.
    actionSettings->setShortcuts(
        {QKeySequence(QStringLiteral("Ctrl+,")), QKeySequence(QKeySequence::Preferences)});
    connect(actionSettings, &QAction::triggered, this, &MainWindow::openSettings);

    auto *actionQuit = new QAction(tr("&Quit"), this);
    actionQuit->setShortcuts(
        {QKeySequence(QStringLiteral("Ctrl+Q")), QKeySequence(QKeySequence::Quit)});
    connect(actionQuit, &QAction::triggered, this, &QWidget::close);

    m_actionInstallPlugin = new QAction(themeIcon("install"), tr("&Install Plugin…"), this);
    connect(m_actionInstallPlugin, &QAction::triggered, this, &MainWindow::installPlugin);

    auto *fileMenu = menuBar()->addMenu(tr("&File"));
    fileMenu->addActions({actionNew, actionOpen, actionOpenFolder});
    m_recentFilesMenu = fileMenu->addMenu(tr("Recent F&iles"));
    m_recentFoldersMenu = fileMenu->addMenu(tr("Recent Fo&lders"));
    fileMenu->addActions({actionSave, actionSaveAs, actionSaveAll});
    fileMenu->addSeparator();
    fileMenu->addAction(actionCloseTab);
    rebuildRecentMenus();
    fileMenu->addSeparator();
    fileMenu->addAction(actionSettings);
    fileMenu->addAction(actionQuit);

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
        editorAction(tr("Select &All"), &QPlainTextEdit::selectAll, QKeySequence::SelectAll);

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
    auto *actionFindNext = new QAction(tr("Find &Next"), this);
    actionFindNext->setShortcut(QKeySequence::FindNext);
    connect(actionFindNext, &QAction::triggered, this, [findAgain] { findAgain(false); });
    auto *actionFindPrevious = new QAction(tr("Find &Previous"), this);
    actionFindPrevious->setShortcut(QKeySequence::FindPrevious);
    connect(actionFindPrevious, &QAction::triggered, this, [findAgain] { findAgain(true); });
    auto *actionFindInFiles = new QAction(tr("Find in &Files…"), this);
    actionFindInFiles->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+F")));
    connect(actionFindInFiles, &QAction::triggered, this, [this] {
        m_findInFiles->show();
        m_findInFiles->raise();
        m_findInFiles->focusInput();
    });

    auto *actionGotoLine = new QAction(tr("&Go to Line…"), this);
    actionGotoLine->setShortcut(QKeySequence(QStringLiteral("Ctrl+G")));
    connect(actionGotoLine, &QAction::triggered, this, &MainWindow::gotoLine);

    auto *editMenu = menuBar()->addMenu(tr("&Edit"));
    editMenu->addActions({actionUndo, actionRedo});
    editMenu->addSeparator();
    editMenu->addActions({actionCut, actionCopy, actionPaste, actionSelectAll});
    editMenu->addSeparator();
    editMenu->addActions({actionFind, actionReplace, actionFindNext, actionFindPrevious});
    editMenu->addAction(actionFindInFiles);
    editMenu->addSeparator();
    editMenu->addAction(actionGotoLine);

    m_pluginHost->discoverPlugins();
    m_assistant = new AssistantDock(m_pluginHost, this);
    addDockWidget(Qt::RightDockWidgetArea, m_assistant);
    m_assistant->hide();

    QAction *explorerToggle = m_fileTree->toggleViewAction();
    explorerToggle->setIcon(themeIcon("files"));
    QAction *assistantToggle = m_assistant->toggleViewAction();
    assistantToggle->setIcon(themeIcon("chat"));

    auto *actionRevealActive = new QAction(tr("Reveal Active File in Explorer"), this);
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
    viewMenu->addSeparator();
    viewMenu->addAction(actionRevealActive);
    viewMenu->addSeparator();
    auto *actionWordWrap = new QAction(tr("&Word Wrap"), this);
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
    // Zoom is window-wide (like VSCode/Sublime): all tabs share one level and
    // new tabs inherit it. m_zoom holds the point-size delta over the base.
    const auto zoomBy = [this](int delta) {
        m_zoom = qMax(1 - SettingsDialog::editorFont().pointSize(), m_zoom + delta);
        applyZoom();
    };
    auto *actionZoomIn = new QAction(tr("Zoom &In"), this);
    actionZoomIn->setShortcuts(
        {QKeySequence(QKeySequence::ZoomIn), QKeySequence(QStringLiteral("Ctrl+="))});
    connect(actionZoomIn, &QAction::triggered, this, [zoomBy] { zoomBy(1); });
    auto *actionZoomOut = new QAction(tr("Zoom &Out"), this);
    actionZoomOut->setShortcut(QKeySequence::ZoomOut);
    connect(actionZoomOut, &QAction::triggered, this, [zoomBy] { zoomBy(-1); });
    auto *actionZoomReset = new QAction(tr("&Reset Zoom"), this);
    actionZoomReset->setShortcut(QKeySequence(QStringLiteral("Ctrl+0")));
    connect(actionZoomReset, &QAction::triggered, this, [this] {
        m_zoom = 0;
        applyZoom();
    });
    viewMenu->addActions({actionZoomIn, actionZoomOut, actionZoomReset});
    viewMenu->addSeparator();

    auto *actionSplit = new QAction(tr("Split Editor &Right"), this);
    actionSplit->setShortcut(QKeySequence(QStringLiteral("Ctrl+\\")));
    connect(actionSplit, &QAction::triggered, this, &MainWindow::splitEditorRight);
    viewMenu->addAction(actionSplit);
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

    m_commandPalette = new CommandPalette(this);
    auto *actionCommandPalette = new QAction(tr("Command &Palette…"), this);
    actionCommandPalette->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+P")));
    connect(actionCommandPalette, &QAction::triggered, this,
            [this] { m_commandPalette->showWithCommands(menuCommands()); });
    addAction(actionCommandPalette);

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
        statusBar()->showMessage(tr("Plugin %1 stopped").arg(plugin->manifest().name), 5000);
    });
    rebuildPluginsMenu();

    auto *toolbar = addToolBar(tr("Main"));
    toolbar->setObjectName(QStringLiteral("MainToolbar"));
    toolbar->setMovable(false);
    toolbar->setIconSize(QSize(16, 16));
    toolbar->addActions({actionNew, actionOpen, actionOpenFolder, actionSave});
    toolbar->addSeparator();
    toolbar->addAction(explorerToggle);
    toolbar->addAction(assistantToggle);
    toolbar->addSeparator();
    toolbar->addAction(m_actionInstallPlugin);
    toolbar->addAction(actionSettings);

    for (const Language &lang : LanguageRegistry::instance().all())
        m_languageBox->addItem(lang.name, lang.id);
    connect(m_languageBox, &QComboBox::activated, this, [this](int index) {
        if (auto *editor = currentEditor()) {
            editor->setLanguage(
                LanguageRegistry::instance().byId(m_languageBox->itemData(index).toString()));
        }
    });

    m_eolButton = new QToolButton(this);
    m_eolButton->setObjectName(QStringLiteral("statusEolButton"));
    m_eolButton->setPopupMode(QToolButton::InstantPopup);
    m_eolButton->setToolTip(tr("Line endings (applied on next save)"));
    auto *eolMenu = new QMenu(m_eolButton);
    // Only dirty the document when the line ending actually flips, and never
    // a read-only buffer (its edits could not be saved).
    eolMenu->addAction(QStringLiteral("LF"), this, [this] {
        if (auto *editor = currentEditor();
            editor && !editor->isReadOnly() && editor->crlfLineEndings()) {
            editor->setCrlfLineEndings(false);
            editor->document()->setModified(true);
        }
    });
    eolMenu->addAction(QStringLiteral("CRLF"), this, [this] {
        if (auto *editor = currentEditor();
            editor && !editor->isReadOnly() && !editor->crlfLineEndings()) {
            editor->setCrlfLineEndings(true);
            editor->document()->setModified(true);
        }
    });
    m_eolButton->setMenu(eolMenu);

    m_encodingLabel = new QLabel(QStringLiteral("UTF-8"), this);
    m_encodingLabel->setToolTip(tr("File encoding"));

    m_readOnlyLabel = new QLabel(tr("Read-only"), this);
    m_readOnlyLabel->setObjectName(QStringLiteral("statusReadOnlyLabel"));
    m_readOnlyLabel->setToolTip(tr("The file is write-protected; use Save As to save a copy."));
    m_readOnlyLabel->hide();

    m_branchLabel = new QLabel(this);
    m_branchLabel->setObjectName(QStringLiteral("statusBranchLabel"));
    m_branchLabel->setToolTip(tr("Current git branch"));
    m_branchLabel->hide();

    // Clicking the cursor position opens Go to Line (VSCode/Zed convention).
    m_cursorButton->setObjectName(QStringLiteral("statusCursorButton"));
    m_cursorButton->setAutoRaise(true);
    m_cursorButton->setToolTip(tr("Go to Line…"));
    connect(m_cursorButton, &QToolButton::clicked, this, &MainWindow::gotoLine);

    statusBar()->setSizeGripEnabled(false);
    statusBar()->addPermanentWidget(m_branchLabel);
    statusBar()->addPermanentWidget(m_readOnlyLabel);
    statusBar()->addPermanentWidget(m_cursorButton);
    statusBar()->addPermanentWidget(m_encodingLabel);
    statusBar()->addPermanentWidget(m_eolButton);
    statusBar()->addPermanentWidget(m_languageBox);
    updateEolButton();
    updateEncodingLabel();

    setAcceptDrops(true);

    {
        const QSettings settings;
        if (!restoreGeometry(settings.value(QStringLiteral("session/geometry")).toByteArray()))
            resize(1200, 800);
        restoreState(settings.value(QStringLiteral("session/windowState")).toByteArray());
        // The state may re-show the Explorer; without a root it would list
        // the whole filesystem. restoreSession() re-shows it with one.
        m_fileTree->hide();
    }
    updateWindowTitle();
    updateLanguageBox();
    updateCentralView(); // welcome page until a tab is opened/restored

    // Apply persisted keyboard-shortcut overrides now that all actions exist.
    SettingsDialog::applyShortcutOverrides(menuCommands());

    // Restore plugins the user had enabled last session.
    m_pluginHost->startEnabledPlugins(this);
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
    if (!folder.isEmpty()) {
        m_projectRoot = folder;
        m_fileTree->setRootPath(folder);
        m_findInFiles->setProjectRoot(folder);
    }
    m_fileTree->show();
    m_assistant->show();
}

void MainWindow::openFindForScreenshot(const QString &term)
{
    m_findBar->open(true, term);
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
}

void MainWindow::installPlugin()
{
    const QString source =
        QFileDialog::getExistingDirectory(this, tr("Select Plugin Folder (contains plugin.json)"));
    if (source.isEmpty())
        return;

    const PluginManifest manifest =
        PluginManifest::fromFile(source + QStringLiteral("/plugin.json"));
    if (!manifest.isValid()) {
        QMessageBox::warning(this, tr("AIditor"),
                             tr("\"%1\" does not contain a valid plugin.json.").arg(source));
        return;
    }

    const QString destination = PluginHost::installRoot() + QLatin1Char('/') + manifest.id;
    const bool wasRunning = m_pluginHost->runningPlugin(manifest.id) != nullptr;
    if (QDir(destination).exists()) {
        const auto choice = QMessageBox::question(
            this, tr("AIditor"),
            tr("Plugin \"%1\" is already installed. Replace it?").arg(manifest.name));
        if (choice != QMessageBox::Yes)
            return;
        m_pluginHost->stopPlugin(manifest.id);
        QDir(destination).removeRecursively();
    }

    QDir().mkpath(PluginHost::installRoot());
    if (!copyRecursively(source, destination)) {
        QMessageBox::warning(this, tr("AIditor"),
                             tr("Could not copy the plugin to \"%1\".").arg(destination));
        QDir(destination).removeRecursively();
        return;
    }

    m_pluginHost->discoverPlugins();
    rebuildPluginsMenu();
    if (wasRunning)
        m_pluginHost->startPlugin(manifest.id, this);
    statusBar()->showMessage(tr("Installed plugin %1 %2").arg(manifest.name, manifest.version),
                             5000);
}

void MainWindow::openSettings()
{
    SettingsDialog dialog(this);
    dialog.setCommands(menuCommands());
    if (dialog.exec() == QDialog::Accepted)
        applyEditorSettings();
}

void MainWindow::applyEditorSettings()
{
    const QFont font = SettingsDialog::editorFont();
    const int tabWidth = SettingsDialog::editorTabWidth();
    for (EditorWidget *editor : allEditors()) {
        editor->setBaseFont(font); // re-applies the current zoom over the new base
        editor->setTabWidth(tabWidth);
    }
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
                group->setTabText(i, tabTitle(editor));
        }
    }
}

void MainWindow::open()
{
    const QStringList paths = QFileDialog::getOpenFileNames(this, tr("Open Files"));
    for (const QString &path : paths)
        openFile(path);
}

void MainWindow::openFolder()
{
    const QString path = QFileDialog::getExistingDirectory(this, tr("Open Folder"));
    if (!path.isEmpty())
        openFolderPath(path);
}

void MainWindow::openFolderPath(const QString &path)
{
    m_projectRoot = path;
    m_fileTree->setRootPath(path);
    m_fileTree->show();
    m_findInFiles->setProjectRoot(path);
    recordRecent(QStringLiteral("recent/folders"), path);
    m_sessionTracking = true; // opening a folder makes this the workspace
    saveSession();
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
    rebuildRecentMenus();
}

void MainWindow::rebuildRecentMenus()
{
    const QSettings settings;
    const auto fill = [this, &settings](QMenu *menu, const QString &key, bool folders) {
        menu->clear();
        const QStringList recent = settings.value(key).toStringList();
        if (recent.isEmpty()) {
            menu->addAction(tr("None yet"))->setEnabled(false);
            return;
        }
        for (const QString &path : recent) {
            QAction *action = menu->addAction(path);
            connect(action, &QAction::triggered, this, [this, path, folders] {
                if (folders)
                    openFolderPath(path);
                else
                    openFile(path);
            });
        }
        menu->addSeparator();
        QAction *clear = menu->addAction(tr("Clear List"));
        connect(clear, &QAction::triggered, this, [this, key] {
            QSettings().remove(key);
            rebuildRecentMenus();
        });
    };
    fill(m_recentFilesMenu, QStringLiteral("recent/files"), false);
    fill(m_recentFoldersMenu, QStringLiteral("recent/folders"), true);
}

void MainWindow::saveSession()
{
    if (!m_sessionTracking)
        return;
    QSettings settings;
    settings.setValue(QStringLiteral("session/projectRoot"), m_projectRoot);
    QStringList files; // across all groups, so a split session loses nothing
    for (const EditorWidget *editor : allEditors()) {
        if (!editor->filePath().isEmpty())
            files << editor->filePath();
    }
    settings.setValue(QStringLiteral("session/openFiles"), files);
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
        m_projectRoot = root;
        m_fileTree->setRootPath(root);
        m_findInFiles->setProjectRoot(root);
        m_fileTree->show();
    }
    const QStringList files = settings.value(QStringLiteral("session/openFiles")).toStringList();
    m_restoringSession = true;
    for (const QString &file : files) {
        if (QFile::exists(file))
            openFile(file);
    }
    m_restoringSession = false;
    const QString current = settings.value(QStringLiteral("session/currentFile")).toString();
    for (int i = 0; !current.isEmpty() && i < m_tabs->count(); ++i) {
        const auto *editor = qobject_cast<EditorWidget *>(m_tabs->widget(i));
        if (editor && editor->filePath() == current) { // restored into one group
            m_tabs->setCurrentIndex(i);
            break;
        }
    }
    m_sessionTracking = true;
    saveSession();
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
        QTabWidget *g = groupOf(editor);
        g->setTabText(g->indexOf(editor), tabTitle(editor));
        statusBar()->showMessage(
            tr("%1 was deleted on disk — kept in editor").arg(editor->displayName()), 6000);
    });
    connect(editor, &EditorWidget::urlsDropped, this, &MainWindow::openDroppedUrls);
    connect(editor, &EditorWidget::lineEndingChanged, this, [this, editor] {
        if (editor == currentEditor())
            updateEolButton();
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
        const auto choice = QMessageBox::warning(
            this, tr("File Changed on Disk"),
            tr("\"%1\" changed on disk but has unsaved changes in the editor.\n\n"
               "Reload from disk and lose your edits?")
                .arg(editor->displayName()),
            QMessageBox::Yes | QMessageBox::No);
        if (choice == QMessageBox::Yes)
            editor->reloadFromDisk();
    });
    connect(editor->document(), &QTextDocument::modificationChanged, this,
            [this, editor](bool modified) {
                QTabWidget *g = groupOf(editor);
                g->setTabText(g->indexOf(editor), tabTitle(editor));
                updateWindowTitle();
                if (!modified)
                    m_fileTree->refreshGit(); // a save (clean transition) changes git state
            });
    connect(editor, &EditorWidget::filePathChanged, this, [this, editor] {
        QTabWidget *g = groupOf(editor);
        g->setTabText(g->indexOf(editor), tabTitle(editor));
        updateWindowTitle();
        if (editor == currentEditor())
            updateReadOnlyLabel();
    });
    connect(editor, &EditorWidget::languageChanged, this, [this, editor] {
        if (editor == currentEditor())
            updateLanguageBox();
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

    const int index = m_tabs->addTab(editor, tabTitle(editor));
    m_tabs->setCurrentIndex(index);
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
    return editor;
}

void MainWindow::applyZoom()
{
    for (EditorWidget *editor : allEditors())
        editor->setZoom(m_zoom);
}

void MainWindow::reopenClosedTab()
{
    while (!m_closedTabs.isEmpty()) {
        const QString path = m_closedTabs.takeLast();
        if (QFile::exists(path)) {
            openFile(path);
            return;
        }
    }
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
    if (!editor->saveFile()) {
        if (!editor->isFileWritable()) {
            QMessageBox box(QMessageBox::Warning, tr("AIditor"),
                            tr("\"%1\" is write-protected and cannot be saved "
                               "in place.")
                                .arg(editor->displayName()),
                            QMessageBox::Cancel, this);
            QPushButton *saveAsButton = box.addButton(tr("Save As…"), QMessageBox::AcceptRole);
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
    const QString path = QFileDialog::getSaveFileName(this, tr("Save As"), editor->filePath());
    if (path.isEmpty())
        return false;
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
    int saved = 0;
    for (EditorWidget *editor : allEditors()) {
        // Untitled tabs are skipped: Save All must not pop up dialogs
        // (its main use is flushing edits before an AI plugin reads them).
        if (!editor->document()->isModified() || editor->filePath().isEmpty())
            continue;
        if (editor->saveFile())
            ++saved;
        else
            failed << editor->displayName();
    }
    if (!failed.isEmpty()) {
        QMessageBox::warning(this, tr("AIditor"),
                             tr("Could not save: %1").arg(failed.join(QStringLiteral(", "))));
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
    // Remember the path so Reopen Closed Tab (Ctrl+Shift+T) can restore it.
    if (!editor->filePath().isEmpty()) {
        m_closedTabs.removeAll(editor->filePath());
        m_closedTabs.append(editor->filePath());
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
    return QMainWindow::eventFilter(watched, event);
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
    m_findBar->open(withReplace, selected);
}

void MainWindow::hideFindBar()
{
    m_findBar->hide();
    if (auto *editor = currentEditor()) {
        editor->setSearchTerm(QString(), false);
        editor->setFocus();
    }
}

void MainWindow::gotoLine()
{
    auto *editor = currentEditor();
    if (!editor)
        return;
    bool ok = false;
    const int line = QInputDialog::getInt(this, tr("Go to Line"), tr("Line:"),
                                          editor->textCursor().blockNumber() + 1, 1,
                                          editor->document()->blockCount(), 1, &ok);
    if (ok)
        editor->gotoLine(line);
}

void MainWindow::updateCursorPosition()
{
    auto *editor = currentEditor();
    if (!editor) {
        m_cursorButton->setText(QString());
        return;
    }
    const QTextCursor cursor = editor->textCursor();
    QString text =
        tr("Ln %1, Col %2").arg(cursor.blockNumber() + 1).arg(cursor.positionInBlock() + 1);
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
    m_eolButton->setEnabled(editor != nullptr);
    m_eolButton->setText(editor && editor->crlfLineEndings() ? QStringLiteral("CRLF")
                                                             : QStringLiteral("LF"));
}

void MainWindow::updateReadOnlyLabel()
{
    const auto *editor = currentEditor();
    if (editor && editor->hasDecodeError()) {
        // Read-only because of the encoding, not file permissions.
        m_readOnlyLabel->setToolTip(tr("Read-only: the file is not valid UTF-8."));
        m_readOnlyLabel->setVisible(true);
    } else {
        m_readOnlyLabel->setToolTip(tr("The file is write-protected; use Save As to save a copy."));
        m_readOnlyLabel->setVisible(editor && !editor->isFileWritable());
    }
}

void MainWindow::updateEncodingLabel()
{
    const auto *editor = currentEditor();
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

void MainWindow::updateLanguageBox()
{
    auto *editor = currentEditor();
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
    if (editor->document()->isModified())
        title += QStringLiteral("  •");
    return title;
}

EditorWidget *MainWindow::currentEditor() const
{
    return qobject_cast<EditorWidget *>(m_tabs->currentWidget());
}

QList<QAction *> MainWindow::menuCommands() const
{
    // Every leaf command from the menu bar (recursively).
    QList<QAction *> commands;
    std::function<void(QMenu *)> collect = [&](QMenu *menu) {
        for (QAction *action : menu->actions()) {
            if (action->menu())
                collect(action->menu());
            else if (!action->isSeparator() && !action->text().isEmpty())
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
    group->setTabsClosable(true);
    group->setMovable(true);
    group->setDocumentMode(true);
    group->setElideMode(Qt::ElideRight);
    group->tabBar()->setExpanding(false);
    connect(group, &QTabWidget::tabCloseRequested, this,
            [this, group](int index) { closeTabIn(group, index); });
    connect(group, &QTabWidget::currentChanged, this, [this, group] {
        setActiveGroup(group);
    });
    return group;
}

void MainWindow::setActiveGroup(QTabWidget *group)
{
    if (!group)
        return;
    m_tabs = group; // m_tabs is the active group
    syncToCurrentEditor();
}

void MainWindow::syncToCurrentEditor()
{
    updateWindowTitle();
    updateCursorPosition();
    updateLanguageBox();
    updateEolButton();
    updateEncodingLabel();
    updateReadOnlyLabel();
    // Carry an open search over to the newly focused editor.
    if (auto *editor = currentEditor()) {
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
    auto *right = configureGroup(new QTabWidget(this));
    m_groups.append(right);
    m_editorSplitter->addWidget(right);
    m_editorSplitter->setSizes({1, 1});

    const QString title = m_tabs->tabText(m_tabs->indexOf(editor));
    m_tabs->removeTab(m_tabs->indexOf(editor)); // reparents out
    const int index = right->addTab(editor, title);
    right->setCurrentIndex(index);
    setActiveGroup(right);
    editor->setFocus();
}

void MainWindow::collapseIfEmpty(QTabWidget *group)
{
    // Never remove the last group; the welcome page covers the empty state.
    if (group->count() > 0 || m_groups.size() < 2)
        return;
    m_groups.removeOne(group);
    group->deleteLater();
    setActiveGroup(m_groups.first());
}
