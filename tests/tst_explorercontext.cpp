// Rename and Delete of the Explorer's context menu act on the path that was
// clicked. When that entry is gone, or another one took its place, by the time
// the menu entry runs or a question is answered, a message says so and nothing
// on disk changes. The trash is a private one below a temporary HOME and
// XDG_DATA_HOME.
#include <QtTest>

#include <QFileSystemModel>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QScopeGuard>
#include <QTreeView>

#include <functional>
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

// The answer to one dialog. For a question: the button to press (empty: Cancel,
// or OK when there is no Cancel). For the rename dialog: the new name (empty:
// cancel). `before` runs while the dialog is open, before it is answered.
struct Answer {
    QString answer;
    std::function<void()> before;
};

// Names the tree shows at its top level, in the order shown.
QStringList shownNames(QTreeView *view)
{
    QStringList names;
    for (int row = 0; row < view->model()->rowCount(view->rootIndex()); ++row)
        names << view->model()->index(row, 0, view->rootIndex()).data().toString();
    return names;
}

// Opens the context menu on path, runs whileMenuOpen, then the menu entry, and
// answers the dialogs in turn. Returns what the dialogs said: the text of a
// question or message, or "New name: <proposed name>" for the rename dialog.
QStringList runEntry(FileTreeDock *dock, const QString &path, const QString &entry,
                     const std::function<void()> &whileMenuOpen, QList<Answer> answers)
{
    auto *view = dock->findChild<QTreeView *>();
    auto *model = view->model();
    // Wait until the model lists the item itself (see tst_explorerdelete).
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

    QStringList said;
    auto *timer = new QTimer(dock);
    QObject::connect(timer, &QTimer::timeout, dock, [&] {
        QWidget *modal = QApplication::activeModalWidget();
        if (!modal || !modal->isVisible())
            return;
        const Answer answer = answers.isEmpty() ? Answer{} : answers.takeFirst();
        if (auto *dialog = qobject_cast<QInputDialog *>(modal)) {
            said << dialog->labelText() + ' ' + dialog->textValue();
            if (answer.before)
                answer.before();
            if (answer.answer.isEmpty()) {
                dialog->reject();
            } else {
                dialog->setTextValue(answer.answer);
                dialog->accept();
            }
            return;
        }
        auto *box = qobject_cast<QMessageBox *>(modal);
        if (!box) {
            modal->close();
            said << QStringLiteral("<unknown dialog>");
            return;
        }
        said << box->text();
        if (answer.before)
            answer.before();
        QAbstractButton *button = box->button(QMessageBox::Cancel);
        if (!button)
            button = box->button(QMessageBox::Ok);
        for (QAbstractButton *candidate : box->buttons()) {
            if (!answer.answer.isEmpty() && candidate->text() == answer.answer)
                button = candidate;
        }
        if (button)
            button->click();
        else
            box->reject();
    });
    timer->start(5);

    QTimer::singleShot(0, dock, [&] {
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        // Never leave the menu open, also when a check below fails.
        const auto close = qScopeGuard([menu] {
            if (menu)
                menu->close();
        });
        QVERIFY(menu);
        if (whileMenuOpen)
            whileMenuOpen();
        if (QTest::currentTestFailed())
            return;
        QAction *action = nullptr;
        for (QAction *candidate : menu->actions()) {
            if (candidate->text() == entry)
                action = candidate;
        }
        QVERIFY(action);
        menu->close();
        action->trigger();
    });
    emit view->customContextMenuRequested(view->visualRect(index).center());
    delete timer;
    return said;
}

} // namespace

class TstExplorerContext : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        // A private home and trash on the same file system as the project.
        m_home = std::make_unique<QTemporaryDir>();
        QVERIFY(m_home->isValid());
        m_data = m_home->path() + "/data";
        QVERIFY(QDir().mkpath(m_data));
        qputenv("HOME", QFile::encodeName(m_home->path()));
        qputenv("XDG_DATA_HOME", QFile::encodeName(m_data));
        m_root = m_home->path() + "/project";
        QVERIFY(QDir().mkpath(m_root));
        m_root = QFileInfo(m_root).canonicalFilePath();
    }

    void cleanup()
    {
        m_dock.reset();
        m_home.reset();
    }

    void deleteOfFileRemovedWhileMenuIsOpen()
    {
        writeFile(m_root + "/notes.txt", "n\n");
        writeFile(m_root + "/other.txt", "o\n");
        startDock();

        const QStringList said =
            runEntry(m_dock.get(), m_root + "/notes.txt", "Delete…", [&] {
                QVERIFY(QFile::remove(m_root + "/notes.txt"));
                QVERIFY(QTest::qWaitFor(
                    [&] { return shownNames(view()) == QStringList{"other.txt"}; }));
            }, {});

        QCOMPARE(said, QStringList{"\"notes.txt\" no longer exists."});
        QCOMPARE(readFile(m_root + "/other.txt"), "o\n");
        QCOMPARE(QDir(m_root).entryList(QDir::AllEntries | QDir::NoDotAndDotDot),
                 QStringList{"other.txt"});
        QVERIFY(trashIsEmpty());
    }

    // The folder goes, a new file takes its row: neither is asked about or touched.
    void deleteOfFolderReplacedByAnotherRow()
    {
        writeFile(m_root + "/src/a.txt", "a\n");
        writeFile(m_root + "/b.txt", "b\n");
        startDock();

        const QStringList said = runEntry(m_dock.get(), m_root + "/src", "Delete…", [&] {
            replaceSrcByNewFile();
        }, {{"Move to Trash"}, {"Move to Trash"}});

        QCOMPARE(said, QStringList{"\"src\" no longer exists."});
        QCOMPARE(readFile(m_root + "/0new"), "new\n");
        QCOMPARE(readFile(m_root + "/b.txt"), "b\n");
        QVERIFY(trashIsEmpty());
    }

    void renameOfFolderReplacedByAnotherRow()
    {
        writeFile(m_root + "/src/a.txt", "a\n");
        writeFile(m_root + "/b.txt", "b\n");
        startDock();
        QSignalSpy renamed(m_dock.get(), &FileTreeDock::renamed);

        const QStringList said = runEntry(m_dock.get(), m_root + "/src", "Rename…", [&] {
            replaceSrcByNewFile();
        }, {{"lib"}});

        QCOMPARE(said, QStringList{"\"src\" no longer exists."});
        QCOMPARE(QDir(m_root).entryList(QDir::AllEntries | QDir::NoDotAndDotDot),
                 QStringList({"0new", "b.txt"}));
        QCOMPARE(readFile(m_root + "/0new"), "new\n");
        QCOMPARE(renamed.size(), 0);
    }

    // A file with the name of the clicked folder is another entry.
    void deleteOfFolderReplacedBySameName()
    {
        writeFile(m_root + "/src/a.txt", "a\n");
        startDock();

        const QStringList said = runEntry(m_dock.get(), m_root + "/src", "Delete…", [&] {
            QVERIFY(QDir(m_root + "/src").removeRecursively());
            writeFile(m_root + "/src", "file\n");
        }, {{"Move to Trash"}});

        QCOMPARE(said, QStringList{"\"src\" no longer exists."});
        QCOMPARE(readFile(m_root + "/src"), "file\n");
        QVERIFY(trashIsEmpty());
    }

    void deleteOfFileRemovedWhileQuestionIsOpen()
    {
        writeFile(m_root + "/notes.txt", "n\n");
        writeFile(m_root + "/other.txt", "o\n");
        startDock();

        const QStringList said = runEntry(m_dock.get(), m_root + "/notes.txt", "Delete…", {},
                                          {{"Move to Trash", [&] {
                                                QVERIFY(QFile::remove(m_root + "/notes.txt"));
                                                writeFile(m_root + "/0new", "new\n");
                                            }},
                                           {"Delete Permanently"}});

        QCOMPARE(said, QStringList({"Move \"notes.txt\" to the trash?",
                                    "\"notes.txt\" no longer exists."}));
        QCOMPARE(QDir(m_root).entryList(QDir::AllEntries | QDir::NoDotAndDotDot),
                 QStringList({"0new", "other.txt"}));
        QVERIFY(trashIsEmpty());
    }

    // The trash cannot be used; the file goes while the second question is open.
    void deleteOfFileRemovedWhileSecondQuestionIsOpen()
    {
        writeFile(m_root + "/notes.txt", "n\n");
        writeFile(m_data + "/Trash", "not a folder\n");
        startDock();

        const QStringList said = runEntry(
            m_dock.get(), m_root + "/notes.txt", "Delete…", {},
            {{"Move to Trash"},
             {"Delete Permanently", [&] { QVERIFY(QFile::remove(m_root + "/notes.txt")); }}});

        QCOMPARE(said, QStringList({"Move \"notes.txt\" to the trash?",
                                    "\"notes.txt\" could not be moved to the trash. Delete it "
                                    "permanently? This cannot be undone.",
                                    "\"notes.txt\" no longer exists."}));
        QCOMPARE(readFile(m_data + "/Trash"), "not a folder\n");
    }

    void renameOfFileRemovedWhileDialogIsOpen()
    {
        writeFile(m_root + "/notes.txt", "n\n");
        startDock();
        QSignalSpy renamed(m_dock.get(), &FileTreeDock::renamed);

        const QStringList said = runEntry(m_dock.get(), m_root + "/notes.txt", "Rename…", {},
                                          {{"notes.md", [&] {
                                                QVERIFY(QFile::remove(m_root + "/notes.txt"));
                                            }}});

        QCOMPARE(said, QStringList({"New name: notes.txt", "\"notes.txt\" no longer exists."}));
        QVERIFY(!QFileInfo::exists(m_root + "/notes.md"));
        QCOMPARE(renamed.size(), 0);
    }

    // The new name is taken while the dialog is open: the other entry stays.
    void renameToNameTakenWhileDialogIsOpen()
    {
        writeFile(m_root + "/notes.txt", "n\n");
        startDock();
        QSignalSpy renamed(m_dock.get(), &FileTreeDock::renamed);

        const QStringList said = runEntry(m_dock.get(), m_root + "/notes.txt", "Rename…", {},
                                          {{"notes.md", [&] {
                                                writeFile(m_root + "/notes.md", "other\n");
                                            }}});

        QCOMPARE(said, QStringList({"New name: notes.txt", "\"notes.md\" already exists."}));
        QCOMPARE(readFile(m_root + "/notes.txt"), "n\n");
        QCOMPARE(readFile(m_root + "/notes.md"), "other\n");
        QCOMPARE(renamed.size(), 0);
    }

    void renameToNameOfDanglingLink()
    {
        writeFile(m_root + "/notes.txt", "n\n");
        QVERIFY(QFile::link(m_root + "/gone", m_root + "/notes.md"));
        startDock();

        const QStringList said = runEntry(m_dock.get(), m_root + "/notes.txt", "Rename…", {},
                                          {{"notes.md"}});

        QCOMPARE(said, QStringList({"New name: notes.txt", "\"notes.md\" already exists."}));
        QCOMPARE(readFile(m_root + "/notes.txt"), "n\n");
        QCOMPARE(QFileInfo(m_root + "/notes.md").symLinkTarget(), m_root + "/gone");
    }

    void normalDeleteAndRename_data()
    {
        QTest::addColumn<bool>("folder");
        QTest::newRow("file") << false;
        QTest::newRow("folder") << true;
    }

    void normalDeleteAndRename()
    {
        QFETCH(bool, folder);
        const QString name = folder ? "src" : "notes.txt";
        const QString path = m_root + '/' + name;
        const QString content = folder ? "/a.txt" : "";
        writeFile(path + content, "x\n");
        writeFile(m_root + "/other.txt", "o\n");
        startDock();
        QSignalSpy renamed(m_dock.get(), &FileTreeDock::renamed);

        QStringList said = runEntry(m_dock.get(), path, "Rename…", {}, {{"moved"}});
        QCOMPARE(said, QStringList{"New name: " + name});
        QCOMPARE(renamed.size(), 1);
        QCOMPARE(renamed.first(), QVariantList({path, m_root + "/moved"}));
        QCOMPARE(readFile(m_root + "/moved" + content), "x\n");
        QVERIFY(!QFileInfo::exists(path));

        said = runEntry(m_dock.get(), m_root + "/moved", "Delete…", {}, {{"Move to Trash"}});
        QCOMPARE(said, QStringList{folder ? "Move \"moved\" and everything inside it to the trash?"
                                          : "Move \"moved\" to the trash?"});
        QVERIFY(!QFileInfo::exists(m_root + "/moved"));
        QCOMPARE(readFile(m_data + "/Trash/files/moved" + content), "x\n");
        QCOMPARE(readFile(m_root + "/other.txt"), "o\n");
    }

private:
    void startDock()
    {
        m_dock = std::make_unique<FileTreeDock>();
        m_dock->resize(300, 400);
        m_dock->setRootPath(m_root);
        m_dock->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_dock.get()));
    }

    QTreeView *view() const { return m_dock->findChild<QTreeView *>(); }

    // Folder src goes and file 0new takes the first row; waits until the tree shows it.
    void replaceSrcByNewFile()
    {
        QVERIFY(QDir(m_root + "/src").removeRecursively());
        writeFile(m_root + "/0new", "new\n");
        QVERIFY(QTest::qWaitFor(
            [&] { return shownNames(view()) == QStringList({"0new", "b.txt"}); }));
    }

    bool trashIsEmpty() const
    {
        return QDir(m_data + "/Trash/files").isEmpty()
               && QDir(m_data + "/Trash/info").isEmpty();
    }

    std::unique_ptr<QTemporaryDir> m_home;
    QString m_data;
    QString m_root;
    std::unique_ptr<FileTreeDock> m_dock;
};

QTEST_MAIN(TstExplorerContext)
#include "tst_explorercontext.moc"
