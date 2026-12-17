// Renaming a file or folder in the Explorer of the real window: open tabs take
// the new path and keep their unsaved edits and undo history, and Save writes
// only the new file. The rename goes through the context menu and its dialog.
#include <QtTest>

#include <QFileSystemModel>
#include <QInputDialog>
#include <QMenu>
#include <QSortFilterProxyModel>
#include <QSettings>
#include <QTabWidget>
#include <QTreeView>

#include <memory>

#include "app/FileTreeDock.h"
#include "app/MainWindow.h"
#include "editor/EditorWidget.h"
#include "editor/Language.h"

namespace {

void writeFile(const QString &path, const QByteArray &content)
{
    QVERIFY(QDir().mkpath(QFileInfo(path).path()));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(content), content.size());
}

QByteArray readFile(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

EditorWidget *editorAt(const MainWindow &window, const QString &path)
{
    for (EditorWidget *editor : window.findChildren<EditorWidget *>()) {
        if (editor->filePath() == path)
            return editor;
    }
    return nullptr;
}

QString tabText(const MainWindow &window, EditorWidget *editor)
{
    for (const QTabWidget *group : window.findChildren<QTabWidget *>()) {
        if (const int i = group->indexOf(editor); i >= 0)
            return group->tabText(i);
    }
    return {};
}

// Renames path to newName with "Rename…" of the Explorer's context menu.
void renameInExplorer(const MainWindow &window, const QString &path, const QString &newName)
{
    auto *dock = window.findChild<FileTreeDock *>();
    QVERIFY(dock);
    auto *view = dock->findChild<QTreeView *>();
    // The view shows the files through a filter that hides .git.
    auto *filter = qobject_cast<QSortFilterProxyModel *>(view->model());
    QVERIFY(filter);
    auto *model = qobject_cast<QFileSystemModel *>(filter->sourceModel());
    QVERIFY(model);
    QTRY_VERIFY(view->visualRect(filter->mapFromSource(model->index(path))).isValid());
    const QModelIndex index = filter->mapFromSource(model->index(path));

    bool asked = false;
    QTimer::singleShot(0, dock, [&] {
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        QVERIFY(menu);
        auto *timer = new QTimer(dock);
        QObject::connect(timer, &QTimer::timeout, dock, [&, timer] {
            auto *dialog = qobject_cast<QInputDialog *>(QApplication::activeModalWidget());
            if (!dialog)
                return;
            timer->stop();
            timer->deleteLater();
            asked = true;
            QCOMPARE(dialog->textValue(), QFileInfo(path).fileName());
            dialog->setTextValue(newName);
            dialog->accept();
        });
        timer->start(5);
        QAction *rename = nullptr;
        for (QAction *action : menu->actions()) {
            if (action->text() == QStringLiteral("Rename…"))
                rename = action;
        }
        QVERIFY(rename);
        menu->close();
        rename->trigger();
    });
    emit view->customContextMenuRequested(view->visualRect(index).center());
    QVERIFY(asked);
}

} // namespace

class TstExplorerRename : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        // Neither read nor change the settings and plugins of the user.
        QVERIFY(m_environment.isValid());
        qputenv("XDG_CONFIG_HOME", QFile::encodeName(m_environment.path()));
        qputenv("XDG_DATA_HOME", QFile::encodeName(m_environment.path()));
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_environment.path());
        QCoreApplication::setOrganizationName(QStringLiteral("AIditorTest"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_explorerrename"));
    }

    void init()
    {
        QSettings().clear();
        m_dir = std::make_unique<QTemporaryDir>();
        QVERIFY(m_dir->isValid());
        m_root = QFileInfo(m_dir->path()).canonicalFilePath();
    }

    void cleanup()
    {
        m_window.reset();
        m_dir.reset();
    }

    void renamedFileKeepsEditsAndSavesOnlyTheNewName()
    {
        const QString oldPath = m_root + "/notes.txt";
        const QString newPath = m_root + "/notes.json";
        writeFile(oldPath, "old\n");
        startWindow();
        m_window->openFile(oldPath);
        EditorWidget *editor = editorAt(*m_window, oldPath);
        QVERIFY(editor);
        QCOMPARE(editor->language()->id, "text");
        editor->moveCursor(QTextCursor::End);
        QTest::keyClicks(editor, "new");
        QVERIFY(editor->document()->isModified());

        renameInExplorer(*m_window, oldPath, "notes.json");
        if (QTest::currentTestFailed())
            return;

        QCOMPARE(editor->filePath(), newPath);
        QCOMPARE(tabText(*m_window, editor), "notes.json");
        QCOMPARE(m_window->windowTitle(), "notes.json — AIditor");
        QCOMPARE(editor->language()->id, "json");
        QCOMPARE(editor->exactText(), "old\nnew");
        QVERIFY(editor->document()->isModified());
        QCOMPARE(QSettings().value("session/openFiles").toStringList(), QStringList{newPath});
        QCOMPARE(QSettings().value("session/currentFile").toString(), newPath);
        QCOMPARE(QSettings().value("recent/files").toStringList(), QStringList{newPath});

        // The whole undo history is still there.
        while (editor->document()->isUndoAvailable())
            editor->undo();
        QCOMPARE(editor->exactText(), "old\n");
        while (editor->document()->isRedoAvailable())
            editor->redo();
        QCOMPARE(editor->exactText(), "old\nnew");

        QVERIFY(QMetaObject::invokeMethod(m_window.get(), "save"));
        QVERIFY(!editor->document()->isModified());
        QCOMPARE(readFile(newPath), "old\nnew");
        QCOMPARE(QDir(m_root).entryList(QDir::Files), QStringList{"notes.json"});
    }

    void renamedFolderMovesItsOpenFiles()
    {
        writeFile(m_root + "/src/a.txt", "a\n");
        writeFile(m_root + "/src/b.txt", "b\n");
        writeFile(m_root + "/other.txt", "other\n");
        startWindow();
        m_window->openFile(m_root + "/other.txt");
        m_window->openFile(m_root + "/src/a.txt");
        m_window->openFile(m_root + "/src/b.txt");
        EditorWidget *other = editorAt(*m_window, m_root + "/other.txt");
        EditorWidget *a = editorAt(*m_window, m_root + "/src/a.txt");
        EditorWidget *b = editorAt(*m_window, m_root + "/src/b.txt");
        QVERIFY(other && a && b);
        a->moveCursor(QTextCursor::End);
        QTest::keyClicks(a, "edit");

        renameInExplorer(*m_window, m_root + "/src", "lib");
        if (QTest::currentTestFailed())
            return;

        QCOMPARE(a->filePath(), m_root + "/lib/a.txt");
        QCOMPARE(b->filePath(), m_root + "/lib/b.txt");
        QCOMPARE(other->filePath(), m_root + "/other.txt");
        QCOMPARE(tabText(*m_window, a), "a.txt");
        QCOMPARE(tabText(*m_window, b), "b.txt");
        QCOMPARE(a->exactText(), "a\nedit");
        QVERIFY(a->document()->isModified());
        QVERIFY(!b->document()->isModified());
        QCOMPARE(QSettings().value("session/openFiles").toStringList(),
                 QStringList({m_root + "/other.txt", m_root + "/lib/a.txt",
                              m_root + "/lib/b.txt"}));
        QCOMPARE(QSettings().value("recent/files").toStringList(),
                 QStringList({m_root + "/lib/b.txt", m_root + "/lib/a.txt",
                              m_root + "/other.txt"}));

        // The file watch moved along: a change at the new place reloads the clean tab.
        writeFile(m_root + "/lib/b.txt", "changed\n");
        QTRY_COMPARE(b->exactText(), "changed\n");

        QVERIFY(QMetaObject::invokeMethod(m_window.get(), "saveAll"));
        QCOMPARE(readFile(m_root + "/lib/a.txt"), "a\nedit");
        QVERIFY(!QFileInfo::exists(m_root + "/src"));
    }

private:
    // A window with the project as its session, so it keeps session and recent files.
    void startWindow()
    {
        QSettings settings;
        for (const char *language : {"c", "cpp", "python"}) // start no installed server
            settings.setValue(QStringLiteral("lsp/%1/enabled").arg(language), false);
        settings.setValue("session/projectRoot", m_root);
        m_window = std::make_unique<MainWindow>();
        m_window->resize(1000, 700);
        m_window->restoreSession();
        m_window->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_window.get()));
    }

    QTemporaryDir m_environment;
    std::unique_ptr<QTemporaryDir> m_dir;
    QString m_root;
    std::unique_ptr<MainWindow> m_window;
};

QTEST_MAIN(TstExplorerRename)
#include "tst_explorerrename.moc"
