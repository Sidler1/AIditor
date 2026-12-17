// Deleting a file or folder in the Explorer: it goes to the trash after one
// question. Only when that fails does a second question offer to delete it for
// good. The trash is a private one below a temporary HOME and XDG_DATA_HOME.
#include <QtTest>

#include <QFileSystemModel>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QTreeView>

#include <memory>

#include "app/FileTreeDock.h"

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

// One question of the delete: its text, and the button to press (empty: Cancel).
struct Answer {
    QString question;
    QString press;
};

// Runs "Delete…" of the context menu on path and answers the questions in turn.
// Returns the texts of the questions that were asked.
QStringList deleteInExplorer(FileTreeDock *dock, const QString &path, QList<Answer> answers)
{
    auto *view = dock->findChild<QTreeView *>();
    // The view shows the files through a filter that hides .git.
    auto *model = view->model();
    // Wait until the model lists the item itself. model->index(path) would add
    // it at once, and a listing of the folder from before the item existed could
    // then remove that row while the menu is open.
    const auto listed = [&] {
        const QModelIndex parent = view->rootIndex();
        for (int row = 0; row < model->rowCount(parent); ++row) {
            const QModelIndex child = model->index(row, 0, parent);
            if (child.data(QFileSystemModel::FilePathRole).toString() == path)
                return child;
        }
        return QModelIndex();
    };
    if (!QTest::qWaitFor([&] { return view->visualRect(listed()).isValid(); }))
        return {QStringLiteral("<not in the tree>")};
    const QModelIndex index = listed();
    view->setCurrentIndex(index);
    if (!QTest::qWaitFor([&] {
            return view->currentIndex() == index && view->selectionModel()->isSelected(index);
        }))
        return {QStringLiteral("<not selected>")};

    QStringList asked;
    auto *timer = new QTimer(dock);
    QObject::connect(timer, &QTimer::timeout, dock, [&] {
        auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
        if (!box || !box->isVisible())
            return;
        asked << box->text();
        if (answers.isEmpty()) {
            box->button(QMessageBox::Cancel)->click();
            return;
        }
        // Close the box before any check, so a failed check cannot leave it open.
        const Answer answer = answers.takeFirst();
        const bool cancelIsDefault = box->defaultButton() == box->button(QMessageBox::Cancel);
        QAbstractButton *button = box->button(QMessageBox::Cancel);
        if (!answer.press.isEmpty()) {
            button = nullptr;
            for (QAbstractButton *candidate : box->buttons()) {
                if (candidate->text() == answer.press)
                    button = candidate;
            }
        }
        (button ? button : box->button(QMessageBox::Cancel))->click();
        QVERIFY2(cancelIsDefault, "Cancel is not the default button");
        QVERIFY2(button, qPrintable(QStringLiteral("no button \"%1\"").arg(answer.press)));
    });
    timer->start(5);

    QTimer::singleShot(0, dock, [&] {
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        QVERIFY(menu);
        QAction *remove = nullptr;
        for (QAction *action : menu->actions()) {
            if (action->text() == QStringLiteral("Delete…"))
                remove = action;
        }
        QVERIFY(remove);
        menu->close();
        remove->trigger();
    });
    emit view->customContextMenuRequested(view->visualRect(index).center());
    delete timer;
    return asked;
}

} // namespace

class TstExplorerDelete : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        // A private home and trash on the same file system as the project, so
        // the user's trash is never touched and the move is a plain rename.
        m_home = std::make_unique<QTemporaryDir>();
        QVERIFY(m_home->isValid());
        m_data = m_home->path() + "/data";
        QVERIFY(QDir().mkpath(m_data));
        qputenv("HOME", QFile::encodeName(m_home->path()));
        qputenv("XDG_DATA_HOME", QFile::encodeName(m_data));
        m_root = m_home->path() + "/project";
        QVERIFY(QDir().mkpath(m_root));
        m_root = QFileInfo(m_root).canonicalFilePath();

        m_dock = std::make_unique<FileTreeDock>();
        m_dock->resize(300, 400);
        m_dock->setRootPath(m_root);
        m_dock->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_dock.get()));
    }

    void cleanup()
    {
        m_dock.reset();
        m_home.reset();
    }

    void fileGoesToTheTrash()
    {
        writeFile(m_root + "/notes.txt", "keep me\n");

        const QStringList asked = deleteInExplorer(m_dock.get(), m_root + "/notes.txt",
                                                   {{QString(), "Move to Trash"}});

        QCOMPARE(asked, QStringList{"Move \"notes.txt\" to the trash?"});
        QVERIFY(!QFileInfo::exists(m_root + "/notes.txt"));
        QCOMPARE(readFile(m_data + "/Trash/files/notes.txt"), "keep me\n");
        QVERIFY(QFileInfo::exists(m_data + "/Trash/info/notes.txt.trashinfo"));
    }

    void hiddenFileGoesToTheTrash()
    {
        writeFile(m_root + "/.env", "secret\n");

        const QStringList asked = deleteInExplorer(m_dock.get(), m_root + "/.env",
                                                   {{QString(), "Move to Trash"}});

        QCOMPARE(asked, QStringList{"Move \".env\" to the trash?"});
        QVERIFY(!QFileInfo::exists(m_root + "/.env"));
        QCOMPARE(readFile(m_data + "/Trash/files/.env"), "secret\n");
    }

    void folderGoesToTheTrash()
    {
        writeFile(m_root + "/src/a.txt", "a\n");

        const QStringList asked = deleteInExplorer(m_dock.get(), m_root + "/src",
                                                   {{QString(), "Move to Trash"}});

        QCOMPARE(asked,
                 QStringList{"Move \"src\" and everything inside it to the trash?"});
        QVERIFY(!QFileInfo::exists(m_root + "/src"));
        QCOMPARE(readFile(m_data + "/Trash/files/src/a.txt"), "a\n");
    }

    void cancelKeepsTheFile()
    {
        writeFile(m_root + "/notes.txt", "keep me\n");

        const QStringList asked =
            deleteInExplorer(m_dock.get(), m_root + "/notes.txt", {{QString(), QString()}});

        QCOMPARE(asked.size(), 1);
        QCOMPARE(readFile(m_root + "/notes.txt"), "keep me\n");
        QVERIFY(!QFileInfo::exists(m_data + "/Trash/files/notes.txt"));
    }

    void failedTrashAsksBeforeDeletingForGood()
    {
        writeFile(m_root + "/src/a.txt", "a\n");
        // A plain file where the trash folder should be: the move cannot work.
        writeFile(m_data + "/Trash", "not a folder\n");
        const QString second = "\"src\" could not be moved to the trash. Delete it and "
                               "everything inside it permanently? This cannot be undone.";

        // Cancel at the second question keeps the folder.
        QStringList asked = deleteInExplorer(m_dock.get(), m_root + "/src",
                                             {{QString(), "Move to Trash"}, {}});
        QCOMPARE(asked, QStringList({"Move \"src\" and everything inside it to the trash?",
                                     second}));
        QCOMPARE(readFile(m_root + "/src/a.txt"), "a\n");

        asked = deleteInExplorer(m_dock.get(), m_root + "/src",
                                 {{QString(), "Move to Trash"},
                                  {QString(), "Delete Permanently"}});
        QCOMPARE(asked.size(), 2);
        QCOMPARE(asked.at(1), second);
        QVERIFY(!QFileInfo::exists(m_root + "/src"));
        QCOMPARE(readFile(m_data + "/Trash"), "not a folder\n");
    }

private:
    std::unique_ptr<QTemporaryDir> m_home;
    QString m_data;
    QString m_root;
    std::unique_ptr<FileTreeDock> m_dock;
};

QTEST_MAIN(TstExplorerDelete)
#include "tst_explorerdelete.moc"
