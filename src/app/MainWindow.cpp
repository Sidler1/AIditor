#include "MainWindow.h"

#include "editor/EditorWidget.h"

#include <QCloseEvent>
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
{
    m_tabs->setTabsClosable(true);
    m_tabs->setMovable(true);
    m_tabs->setDocumentMode(true);
    setCentralWidget(m_tabs);

    connect(m_tabs, &QTabWidget::tabCloseRequested, this, &MainWindow::closeTab);
    connect(m_tabs, &QTabWidget::currentChanged, this, [this] {
        updateWindowTitle();
        updateCursorPosition();
    });

    auto *fileMenu = menuBar()->addMenu(tr("&File"));
    fileMenu->addAction(tr("&New"), QKeySequence::New, this, &MainWindow::newFile);
    fileMenu->addAction(tr("&Open…"), QKeySequence::Open, this, &MainWindow::open);
    fileMenu->addAction(tr("&Save"), QKeySequence::Save, this, &MainWindow::save);
    fileMenu->addAction(tr("Save &As…"), QKeySequence::SaveAs, this, &MainWindow::saveAs);
    fileMenu->addSeparator();
    fileMenu->addAction(tr("&Close Tab"), QKeySequence::Close, this,
                        [this] { closeTab(m_tabs->currentIndex()); });
    fileMenu->addAction(tr("&Quit"), QKeySequence::Quit, this, &QWidget::close);

    statusBar()->addPermanentWidget(m_cursorLabel);

    resize(1200, 800);
    updateWindowTitle();
}

int MainWindow::tabCount() const
{
    return m_tabs->count();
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

    editor->setFocus();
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
