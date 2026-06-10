#include "MainWindow.h"

#include "AssistantDock.h"
#include "FileTreeDock.h"
#include "editor/EditorWidget.h"
#include "editor/Language.h"
#include "plugins/PluginHost.h"
#include "plugins/PluginManifest.h"
#include "plugins/PluginProcess.h"

#include <QCloseEvent>
#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QMenuBar>
#include <QMessageBox>
#include <QStatusBar>
#include <QTabWidget>

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , m_tabs(new QTabWidget(this))
    , m_cursorLabel(new QLabel(this))
    , m_languageBox(new QComboBox(this))
    , m_fileTree(new FileTreeDock(this))
    , m_pluginHost(new PluginHost(this, this))
    , m_assistant(nullptr)
{
    m_tabs->setTabsClosable(true);
    m_tabs->setMovable(true);
    m_tabs->setDocumentMode(true);
    setCentralWidget(m_tabs);

    connect(m_tabs, &QTabWidget::tabCloseRequested, this, &MainWindow::closeTab);
    connect(m_tabs, &QTabWidget::currentChanged, this, [this] {
        updateWindowTitle();
        updateCursorPosition();
        updateLanguageBox();
    });

    addDockWidget(Qt::LeftDockWidgetArea, m_fileTree);
    m_fileTree->hide();
    connect(m_fileTree, &FileTreeDock::fileActivated, this, &MainWindow::openFile);

    auto *fileMenu = menuBar()->addMenu(tr("&File"));
    fileMenu->addAction(tr("&New"), QKeySequence::New, this, &MainWindow::newFile);
    fileMenu->addAction(tr("&Open…"), QKeySequence::Open, this, &MainWindow::open);
    fileMenu->addAction(tr("Open &Folder…"), QKeySequence(QStringLiteral("Ctrl+Shift+O")),
                        this, &MainWindow::openFolder);
    fileMenu->addAction(tr("&Save"), QKeySequence::Save, this, &MainWindow::save);
    fileMenu->addAction(tr("Save &As…"), QKeySequence::SaveAs, this, &MainWindow::saveAs);
    fileMenu->addSeparator();
    fileMenu->addAction(tr("&Close Tab"), QKeySequence::Close, this,
                        [this] { closeTab(m_tabs->currentIndex()); });
    fileMenu->addAction(tr("&Quit"), QKeySequence::Quit, this, &QWidget::close);

    m_pluginHost->discoverPlugins();
    m_assistant = new AssistantDock(m_pluginHost, this);
    addDockWidget(Qt::RightDockWidgetArea, m_assistant);
    m_assistant->hide();

    auto *viewMenu = menuBar()->addMenu(tr("&View"));
    viewMenu->addAction(m_fileTree->toggleViewAction());
    viewMenu->addAction(m_assistant->toggleViewAction());

    setupPluginsMenu();

    for (const Language &lang : LanguageRegistry::instance().all())
        m_languageBox->addItem(lang.name, lang.id);
    connect(m_languageBox, &QComboBox::activated, this, [this](int index) {
        if (auto *editor = currentEditor()) {
            editor->setLanguage(
                LanguageRegistry::instance().byId(m_languageBox->itemData(index).toString()));
        }
    });

    statusBar()->addPermanentWidget(m_cursorLabel);
    statusBar()->addPermanentWidget(m_languageBox);

    resize(1200, 800);
    updateWindowTitle();
    updateLanguageBox();
}

int MainWindow::tabCount() const
{
    return m_tabs->count();
}

void MainWindow::setupPluginsMenu()
{
    auto *menu = menuBar()->addMenu(tr("&Plugins"));
    const QList<PluginManifest> manifests = m_pluginHost->available();
    if (manifests.isEmpty()) {
        menu->addAction(tr("No plugins found"))->setEnabled(false);
        return;
    }
    for (const PluginManifest &manifest : manifests) {
        QAction *action = menu->addAction(manifest.name);
        action->setCheckable(true);
        action->setToolTip(manifest.description);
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
    connect(m_pluginHost, &PluginHost::pluginStopped, this, [this](PluginProcess *plugin) {
        if (QAction *action = m_pluginActions.value(plugin->manifest().id)) {
            const QSignalBlocker blocker(action);
            action->setChecked(false);
        }
    });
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
    if (auto *editor = currentEditor())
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

void MainWindow::open()
{
    const QStringList paths = QFileDialog::getOpenFileNames(this, tr("Open Files"));
    for (const QString &path : paths)
        openFile(path);
}

void MainWindow::openFolder()
{
    const QString path = QFileDialog::getExistingDirectory(this, tr("Open Folder"));
    if (path.isEmpty())
        return;
    m_fileTree->setRootPath(path);
    m_fileTree->show();
}

void MainWindow::openFile(const QString &path)
{
    const QString absolute = QFileInfo(path).absoluteFilePath();
    for (int i = 0; i < m_tabs->count(); ++i) {
        auto *editor = qobject_cast<EditorWidget *>(m_tabs->widget(i));
        if (editor && editor->filePath() == absolute) {
            m_tabs->setCurrentIndex(i);
            return;
        }
    }
    addEditorTab(absolute);
}

EditorWidget *MainWindow::addEditorTab(const QString &path)
{
    auto *editor = new EditorWidget(this);
    if (!path.isEmpty() && !editor->loadFile(path)) {
        QMessageBox::warning(this, tr("AIditor"), tr("Could not open \"%1\".").arg(path));
        delete editor;
        return nullptr;
    }

    const int index = m_tabs->addTab(editor, tabTitle(editor));
    m_tabs->setCurrentIndex(index);

    connect(editor, &QPlainTextEdit::cursorPositionChanged,
            this, &MainWindow::updateCursorPosition);
    connect(editor->document(), &QTextDocument::modificationChanged, this, [this, editor] {
        m_tabs->setTabText(m_tabs->indexOf(editor), tabTitle(editor));
        updateWindowTitle();
    });
    connect(editor, &EditorWidget::filePathChanged, this, [this, editor] {
        m_tabs->setTabText(m_tabs->indexOf(editor), tabTitle(editor));
        updateWindowTitle();
    });
    connect(editor, &EditorWidget::languageChanged, this, [this, editor] {
        if (editor == currentEditor())
            updateLanguageBox();
    });

    editor->setFocus();
    updateLanguageBox();
    return editor;
}

bool MainWindow::save()
{
    auto *editor = currentEditor();
    if (!editor)
        return false;
    if (editor->filePath().isEmpty())
        return saveAs();
    if (!editor->saveFile()) {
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
    const QString path = QFileDialog::getSaveFileName(this, tr("Save As"), editor->filePath());
    if (path.isEmpty())
        return false;
    if (!editor->saveFile(path)) {
        QMessageBox::warning(this, tr("AIditor"), tr("Could not save \"%1\".").arg(path));
        return false;
    }
    return true;
}

void MainWindow::closeTab(int index)
{
    auto *editor = qobject_cast<EditorWidget *>(m_tabs->widget(index));
    if (!editor || !maybeSave(editor))
        return;
    m_tabs->removeTab(index);
    editor->deleteLater();
}

bool MainWindow::maybeSave(EditorWidget *editor)
{
    if (!editor->document()->isModified())
        return true;
    m_tabs->setCurrentWidget(editor);
    const auto choice = QMessageBox::warning(
        this, tr("AIditor"),
        tr("\"%1\" has unsaved changes.").arg(editor->displayName()),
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

void MainWindow::closeEvent(QCloseEvent *event)
{
    for (int i = 0; i < m_tabs->count(); ++i) {
        auto *editor = qobject_cast<EditorWidget *>(m_tabs->widget(i));
        if (editor && !maybeSave(editor)) {
            event->ignore();
            return;
        }
    }
    event->accept();
}

void MainWindow::updateCursorPosition()
{
    auto *editor = currentEditor();
    if (!editor) {
        m_cursorLabel->clear();
        return;
    }
    const QTextCursor cursor = editor->textCursor();
    m_cursorLabel->setText(tr("Ln %1, Col %2")
                               .arg(cursor.blockNumber() + 1)
                               .arg(cursor.positionInBlock() + 1));
}

void MainWindow::updateWindowTitle()
{
    auto *editor = currentEditor();
    setWindowTitle(editor ? tr("%1 — AIditor").arg(tabTitle(editor))
                          : QStringLiteral("AIditor"));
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

QString MainWindow::tabTitle(const EditorWidget *editor)
{
    QString title = editor->displayName();
    if (editor->document()->isModified())
        title += QStringLiteral(" •");
    return title;
}

EditorWidget *MainWindow::currentEditor() const
{
    return qobject_cast<EditorWidget *>(m_tabs->currentWidget());
}
