// Standard buttons stay English on a German desktop, and questions name what
// their buttons do. A translator stands in for the platform theme: both give a
// standard button its text before the dialog is shown.
#include <QtTest>

#include <QDialogButtonBox>
#include <QFileDialog>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QTreeView>

#include <memory>

#include "app/DialogButtonLocalizer.h"
#include "app/FileTreeDock.h"
#include "app/MainWindow.h"
#include "app/SettingsDialog.h"
#include "editor/EditorWidget.h"
#include "editor/RecoveryStore.h"
#include "plugins/PluginHost.h"

namespace {

using Box = QDialogButtonBox;

class GermanTranslator : public QTranslator {
public:
    QString translate(const char *context, const char *source, const char *, int) const override
    {
        static const QHash<QString, QString> texts{
            {"OK", "&OK"},
            {"Save", "Speichern"},
            {"Save All", "Alles speichern"},
            {"Open", "Öffnen"},
            {"&Yes", "&Ja"},
            {"Yes to &All", "Ja, &alle"},
            {"&No", "&Nein"},
            {"N&o to All", "N&ein, keine"},
            {"Abort", "Abbruch"},
            {"Retry", "Wiederholen"},
            {"Ignore", "Ignorieren"},
            {"Close", "Schließen"},
            {"Cancel", "Abbrechen"},
            {"Discard", "Verwerfen"},
            {"Help", "Hilfe"},
            {"Apply", "Anwenden"},
            {"Reset", "Zurücksetzen"},
            {"Restore Defaults", "Voreinstellungen"},
        };
        return qstrcmp(context, "QPlatformTheme") == 0 ? texts.value(source) : QString();
    }
    bool isEmpty() const override
    {
        return false;
    }
};

// Sorted, because the order of the buttons depends on the platform.
QStringList buttonTexts(const QWidget *dialog)
{
    QStringList texts;
    for (const QAbstractButton *button : dialog->findChild<Box *>()->buttons())
        texts << button->text();
    texts.sort();
    return texts;
}

void clickButton(const QWidget *dialog, const QString &text)
{
    for (QAbstractButton *button : dialog->findChild<Box *>()->buttons()) {
        if (button->text() == text) {
            button->click();
            return;
        }
    }
    QFAIL(qPrintable(QStringLiteral("No button ") + text));
}

// Calls use with the next modal dialog of this type. A failed check in use must
// not leave it open.
template <typename Dialog, typename Use>
void withDialog(QObject *context, const Use &use)
{
    auto *timer = new QTimer(context);
    QObject::connect(timer, &QTimer::timeout, context, [timer, use] {
        auto *dialog = qobject_cast<Dialog *>(QApplication::activeModalWidget());
        if (!dialog)
            return;
        timer->stop();
        timer->deleteLater();
        use(dialog);
        if (dialog->isVisible())
            dialog->reject();
    });
    timer->start(5);
}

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

} // namespace

class TstDialogButtons : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        // Neither read nor change the settings and plugins of the user.
        QVERIFY(m_environment.isValid());
        qputenv("XDG_CONFIG_HOME", QFile::encodeName(m_environment.path()));
        qputenv("XDG_DATA_HOME", QFile::encodeName(m_environment.path()));
        // Deleted files go to a trash in it, on the same file system as the project.
        qputenv("HOME", QFile::encodeName(m_environment.path()));
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_environment.path());
        QCoreApplication::setOrganizationName(QStringLiteral("AIditorTest"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_dialogbuttons"));

        QVERIFY(QCoreApplication::installTranslator(&m_german));
        new DialogButtonLocalizer(qApp);
    }

    void init()
    {
        QSettings().clear();
        m_dir = std::make_unique<QTemporaryDir>();
        QVERIFY(m_dir->isValid());
        m_root = QFileInfo(m_dir->path()).canonicalFilePath();
    }

    void standardButtons_data()
    {
        QTest::addColumn<Box::StandardButton>("button");
        QTest::addColumn<QString>("german");
        QTest::addColumn<QString>("english");
        QTest::newRow("ok") << Box::Ok << "&OK" << "OK";
        QTest::newRow("save") << Box::Save << "Speichern" << "Save";
        QTest::newRow("save all") << Box::SaveAll << "Alles speichern" << "Save All";
        QTest::newRow("open") << Box::Open << "Öffnen" << "Open";
        QTest::newRow("yes") << Box::Yes << "&Ja" << "&Yes";
        QTest::newRow("yes to all") << Box::YesToAll << "Ja, &alle" << "Yes to &All";
        QTest::newRow("no") << Box::No << "&Nein" << "&No";
        QTest::newRow("no to all") << Box::NoToAll << "N&ein, keine" << "N&o to All";
        QTest::newRow("abort") << Box::Abort << "Abbruch" << "Abort";
        QTest::newRow("retry") << Box::Retry << "Wiederholen" << "Retry";
        QTest::newRow("ignore") << Box::Ignore << "Ignorieren" << "Ignore";
        QTest::newRow("close") << Box::Close << "Schließen" << "Close";
        QTest::newRow("cancel") << Box::Cancel << "Abbrechen" << "Cancel";
        QTest::newRow("discard") << Box::Discard << "Verwerfen" << "Discard";
        QTest::newRow("help") << Box::Help << "Hilfe" << "Help";
        QTest::newRow("apply") << Box::Apply << "Anwenden" << "Apply";
        QTest::newRow("reset") << Box::Reset << "Zurücksetzen" << "Reset";
        QTest::newRow("restore defaults")
            << Box::RestoreDefaults << "Voreinstellungen" << "Restore Defaults";
    }

    void standardButtons()
    {
        QFETCH(const Box::StandardButton, button);
        QFETCH(const QString, german);
        QFETCH(const QString, english);
        Box box(button);
        QCOMPARE(box.button(button)->text(), german);
        box.show();
        QCOMPARE(box.button(button)->text(), english);
    }

    void messageBoxKeepsOwnTexts()
    {
        QMessageBox box(QMessageBox::Question, "Title", "Text",
                        QMessageBox::Ok | QMessageBox::Cancel);
        box.addButton("Nur hier", QMessageBox::ActionRole);
        QCOMPARE(buttonTexts(&box), QStringList({"&OK", "Abbrechen", "Nur hier"}));
        box.show();
        QCOMPARE(buttonTexts(&box), QStringList({"Cancel", "Nur hier", "OK"}));
    }

    void inputDialog()
    {
        QInputDialog dialog;
        dialog.show();
        QCOMPARE(buttonTexts(&dialog), QStringList({"Cancel", "OK"}));
    }

    void settingsDialog()
    {
        SettingsDialog dialog;
        auto *box = dialog.findChild<QWidget *>("settingsFooter");
        QVERIFY(box);
        QCOMPARE(buttonTexts(box), QStringList({"&OK", "Abbrechen", "Anwenden"}));
        dialog.show();
        QCOMPARE(buttonTexts(box), QStringList({"Apply", "Cancel", "OK"}));
    }

    void changedOnDisk()
    {
        const QString path = m_root + "/notes.txt";
        writeFile(path, "old\n");
        MainWindow window;
        window.show();
        window.openFile(path);
        auto *editor = window.findChild<EditorWidget *>();
        QVERIFY(editor);

        // Wait for the question, as the watcher of the file raises it.
        const auto change = [&](const QByteArray &onDisk, const auto &answer) {
            editor->setPlainText("my edits");
            editor->document()->setModified(true);
            bool asked = false;
            withDialog<QMessageBox>(&window, [&](QMessageBox *box) {
                asked = true;
                // Reload keeps the edits in the undo history: the question must not say they are lost.
                QCOMPARE(box->text(), "\"notes.txt\" changed on disk but has unsaved changes in the "
                                      "editor.\n\nReload from disk? Undo brings your edits back.");
                QCOMPARE(buttonTexts(box), QStringList({"Keep my edits", "Reload"}));
                answer(box);
            });
            writeFile(path, onDisk);
            QTRY_VERIFY(asked);
        };
        change("first\n", [](QMessageBox *box) { QTest::keyClick(box, Qt::Key_Return); });
        QCOMPARE(editor->toPlainText(), "my edits");
        change("second\n", [](QMessageBox *box) { QTest::keyClick(box, Qt::Key_Escape); });
        QCOMPARE(editor->toPlainText(), "my edits");
        change("third\n", [](QMessageBox *box) { clickButton(box, "Reload"); });
        QTRY_COMPARE(editor->toPlainText(), "third\n");
    }

    // Another program writes the file right before Save, so the tab has not
    // noticed it yet: Save asks, and Enter keeps both texts.
    void saveOverChangedFile()
    {
        const QString path = m_root + "/notes.txt";
        writeFile(path, "old\n");
        MainWindow window;
        window.show();
        window.openFile(path);
        auto *editor = window.findChild<EditorWidget *>();
        QVERIFY(editor);

        bool saved = false;
        const auto save = [&](const QByteArray &onDisk, const auto &answer) {
            editor->setPlainText("my edits\n");
            editor->document()->setModified(true);
            writeFile(path, onDisk);
            bool asked = false;
            withDialog<QMessageBox>(&window, [&](QMessageBox *box) {
                asked = true;
                QCOMPARE(box->text(), "\"notes.txt\" changed on disk since it was opened or last "
                                      "saved.\n\nOverwrite it with the text in the editor? Reload "
                                      "takes the text on disk; undo brings your edits back.");
                QCOMPARE(buttonTexts(box), QStringList({"Cancel", "Overwrite", "Reload"}));
                QCOMPARE(box->defaultButton(), box->button(QMessageBox::Cancel));
                answer(box);
            });
            saved = true;
            QVERIFY(QMetaObject::invokeMethod(&window, "save", Q_RETURN_ARG(bool, saved)));
            QVERIFY(asked);
        };

        save("first\n", [](QMessageBox *box) { QTest::keyClick(box, Qt::Key_Return); });
        QVERIFY(!saved);
        QCOMPARE(readFile(path), "first\n");
        QCOMPARE(editor->toPlainText(), "my edits\n");
        QVERIFY(editor->document()->isModified());

        save("second\n", [](QMessageBox *box) { QTest::keyClick(box, Qt::Key_Escape); });
        QVERIFY(!saved);
        QCOMPARE(readFile(path), "second\n");
        QCOMPARE(editor->toPlainText(), "my edits\n");

        save("third\n", [](QMessageBox *box) { clickButton(box, "Reload"); });
        QVERIFY(!saved);
        QCOMPARE(readFile(path), "third\n");
        QCOMPARE(editor->toPlainText(), "third\n");
        QVERIFY(!editor->document()->isModified());
        editor->undo();
        QCOMPARE(editor->toPlainText(), "my edits\n");

        save("fourth\n", [](QMessageBox *box) { clickButton(box, "Overwrite"); });
        QVERIFY(saved);
        QCOMPARE(readFile(path), "my edits\n");
        QVERIFY(!editor->document()->isModified());
    }

    // Save all asks nothing: it names the file it did not save.
    void saveAllSkipsChangedFile()
    {
        const QString changed = m_root + "/a.txt";
        const QString other = m_root + "/b.txt";
        writeFile(changed, "a\n");
        writeFile(other, "b\n");
        MainWindow window;
        window.show();
        window.openFile(changed);
        window.openFile(other);
        const QList<EditorWidget *> editors = window.findChildren<EditorWidget *>();
        QCOMPARE(editors.size(), 2);
        for (EditorWidget *editor : editors) {
            editor->setPlainText("mine " + QFileInfo(editor->filePath()).fileName() + '\n');
            editor->document()->setModified(true);
        }
        writeFile(changed, "theirs\n");

        QString text;
        withDialog<QMessageBox>(&window, [&](QMessageBox *box) {
            text = box->text();
            QCOMPARE(buttonTexts(box), QStringList({"OK"}));
        });
        QVERIFY(QMetaObject::invokeMethod(&window, "saveAll"));
        QCOMPARE(text, "Not saved, changed on disk: a.txt");
        QCOMPARE(readFile(changed), "theirs\n");
        QCOMPARE(readFile(other), "mine b.txt\n");
        for (EditorWidget *editor : editors)
            QCOMPARE(editor->document()->isModified(), editor->filePath() == changed);
    }

    void unsavedChanges()
    {
        const QString path = m_root + "/notes.txt";
        writeFile(path, "old\n");
        MainWindow window;
        window.show();
        window.openFile(path);
        const auto close = [&](const QString &answer) {
            bool asked = false;
            withDialog<QMessageBox>(&window, [&](QMessageBox *box) {
                asked = true;
                QCOMPARE(buttonTexts(box), QStringList({"Cancel", "Discard", "Save"}));
                clickButton(box, answer);
            });
            QMetaObject::invokeMethod(&window, "closeTab", 0);
            QVERIFY(asked);
        };
        auto *editor = window.findChild<EditorWidget *>();
        editor->setPlainText("new\n");
        editor->document()->setModified(true);
        close("Cancel");
        QCOMPARE(window.tabCount(), 1);
        close("Save");
        QCOMPARE(window.tabCount(), 0);
        QCOMPARE(readFile(path), "new\n");
    }

    // Unsaved changes of a window that ended without closing. Enter restores.
    void recoveryQuestion()
    {
        {
            RecoveryStore left; // ends without clear(), as at a crash
            RecoveryStore::Origin origin;
            origin.untitledName = "Untitled-1";
            QVERIFY(left.write("buffer", "kept\n", origin));
        }
        MainWindow window;
        window.show();
        bool asked = false;
        withDialog<QMessageBox>(&window, [&](QMessageBox *box) {
            asked = true;
            QCOMPARE(buttonTexts(box), QStringList({"Discard", "Restore"}));
            QCOMPARE(box->defaultButton()->text(), "Restore");
            clickButton(box, "Discard");
        });
        window.offerRecovery();
        QVERIFY(asked);
        QCOMPARE(window.tabCount(), 0);
        QVERIFY(RecoveryStore().list().isEmpty());
    }

    void deleteFile()
    {
        const QString path = m_root + "/notes.txt";
        writeFile(path, "old\n");
        FileTreeDock dock;
        dock.setRootPath(m_root);
        dock.resize(300, 300);
        dock.show();
        auto *view = dock.findChild<QTreeView *>();
        QTRY_COMPARE(view->model()->rowCount(view->rootIndex()), 1);

        const auto remove = [&](const auto &answer) {
            bool asked = false;
            QTimer::singleShot(0, &dock, [&] {
                auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
                QVERIFY(menu);
                withDialog<QMessageBox>(&dock, [&](QMessageBox *box) {
                    asked = true;
                    QCOMPARE(buttonTexts(box), QStringList({"Cancel", "Move to Trash"}));
                    answer(box);
                });
                QAction *entry = menu->actions().constLast();
                QCOMPARE(entry->text(), "Delete…");
                menu->close();
                entry->trigger();
            });
            const QModelIndex index = view->model()->index(0, 0, view->rootIndex());
            emit view->customContextMenuRequested(view->visualRect(index).center());
            QVERIFY(asked);
        };
        remove([](QMessageBox *box) { QTest::keyClick(box, Qt::Key_Return); });
        QVERIFY(QFile::exists(path));
        remove([](QMessageBox *box) { clickButton(box, "Move to Trash"); });
        QVERIFY(!QFile::exists(path));
        QCOMPARE(readFile(m_environment.path() + "/Trash/files/notes.txt"), "old\n");
    }

    // Also shows that a file dialog drawn by Qt keeps its own "Choose".
    void replacePlugin()
    {
        const QString source = m_root + "/plugin";
        const QString installed = PluginHost::installRoot() + "/demo/plugin.json";
        const QByteArray manifest =
            R"({"id": "demo", "name": "Demo", "version": "%1", "command": ["true"]})";
        const QByteArray before = QByteArray(manifest).replace("%1", "1");
        const QByteArray after = QByteArray(manifest).replace("%1", "2");
        writeFile(installed, before);
        writeFile(source + "/plugin.json", after);
        MainWindow window;
        window.show();

        const auto install = [&](const QString &answer) {
            bool asked = false;
            withDialog<QFileDialog>(&window, [&](QFileDialog *dialog) {
                withDialog<QMessageBox>(&window, [&](QMessageBox *box) {
                    asked = true;
                    QCOMPARE(buttonTexts(box), QStringList({"Cancel", "Replace"}));
                    clickButton(box, answer);
                });
                dialog->findChild<QLineEdit *>("fileNameEdit")->setText(source);
                clickButton(dialog, "&Choose");
            });
            QMetaObject::invokeMethod(&window, "installPlugin");
            QVERIFY(asked);
        };
        install("Cancel");
        QCOMPARE(readFile(installed), before);
        install("Replace");
        QCOMPARE(readFile(installed), after);
    }

    // Removing a plugin names it, says what is deleted and what stays; Enter keeps it.
    void removePlugin()
    {
        const QString folder = PluginHost::installRoot() + "/gone";
        writeFile(folder + "/plugin.json",
                  R"({"id": "gone", "name": "Gone", "version": "1", "command": ["true"]})");
        PluginHost host(nullptr);
        host.discoverPlugins();
        SettingsDialog dialog;
        dialog.setPluginHost(&host);
        dialog.show();
        // Earlier tests leave their plugins in the install folder too.
        const auto removeButton = [&dialog]() -> QPushButton * {
            for (QPushButton *button : dialog.findChildren<QPushButton *>("pluginRemove")) {
                if (button->accessibleName() == "Remove Gone")
                    return button;
            }
            return nullptr;
        };
        QPushButton *button = removeButton();
        QVERIFY(button);

        const auto remove = [&](const auto &answer) {
            bool asked = false;
            withDialog<QMessageBox>(&dialog, [&](QMessageBox *box) {
                asked = true;
                QCOMPARE(box->text(), "Remove the plugin \"Gone\"?\n\nIts folder is deleted: " +
                                          folder + "\n\nIts memory stays.");
                QCOMPARE(buttonTexts(box), QStringList({"Cancel", "Remove"}));
                answer(box);
            });
            button->click();
            QVERIFY(asked);
        };
        remove([](QMessageBox *box) { QTest::keyClick(box, Qt::Key_Return); });
        QVERIFY(QFile::exists(folder + "/plugin.json"));
        remove([](QMessageBox *box) { clickButton(box, "Remove"); });
        QTRY_VERIFY(!removeButton());
        QVERIFY(!QFileInfo::exists(folder));
    }

    // A refused or failed install keeps the installed version.
    void replacePluginRefusesLink()
    {
        const QString source = m_root + "/plugin";
        const QString installed = PluginHost::installRoot() + "/linked/plugin.json";
        const QByteArray manifest =
            R"({"id": "linked", "name": "Linked", "version": "%1", "command": ["true"]})";
        const QByteArray before = QByteArray(manifest).replace("%1", "1");
        writeFile(installed, before);
        writeFile(source + "/plugin.json", QByteArray(manifest).replace("%1", "2"));
        writeFile(m_root + "/secret.txt", "secret\n");
        QVERIFY(QFile::link(m_root + "/secret.txt", source + "/lib.txt"));

        const QString text = replaceAndReadError(source);
        QVERIFY2(text.contains("\"lib.txt\" is a symbolic link"), qPrintable(text));
        QCOMPARE(readFile(installed), before);
        QVERIFY(!QFileInfo::exists(PluginHost::installRoot() + "/linked/lib.txt"));
    }

    void installFromInstalledFolderKeepsIt()
    {
        const QString folder = PluginHost::installRoot() + "/self";
        const QByteArray manifest =
            R"({"id": "self", "name": "Self", "version": "1", "command": ["true"]})";
        writeFile(folder + "/plugin.json", manifest);
        writeFile(folder + "/run.sh", "exit 0\n");

        const QString text = replaceAndReadError(folder);
        QVERIFY2(text.contains("overlaps the installed plugin folder"), qPrintable(text));
        QCOMPARE(readFile(folder + "/plugin.json"), manifest);
        QCOMPARE(readFile(folder + "/run.sh"), "exit 0\n");
    }

    void refusedPluginNamesTheReason()
    {
        const QString source = m_root + "/plugin";
        writeFile(source + "/plugin.json",
                  R"({"id": "refused", "name": "R", "command": ["true"], "paths": ["/run"]})");
        MainWindow window;
        window.show();
        QString text;
        withDialog<QFileDialog>(&window, [&](QFileDialog *dialog) {
            withDialog<QMessageBox>(&window, [&](QMessageBox *box) { text = box->text(); });
            dialog->findChild<QLineEdit *>("fileNameEdit")->setText(source);
            clickButton(dialog, "&Choose");
        });
        QMetaObject::invokeMethod(&window, "installPlugin");
        QVERIFY2(text.contains("path '/run' is not allowed"), qPrintable(text));
        QVERIFY(!QFile::exists(PluginHost::installRoot() + "/refused"));
    }

private:
    // Installs source over an installed plugin, confirms Replace and returns
    // the text of the warning that follows (empty if none).
    QString replaceAndReadError(const QString &source)
    {
        MainWindow window;
        window.show();
        bool asked = false;
        QString text;
        withDialog<QFileDialog>(&window, [&](QFileDialog *dialog) {
            withDialog<QMessageBox>(&window, [&](QMessageBox *box) {
                asked = true;
                withDialog<QMessageBox>(&window, [&](QMessageBox *warning) {
                    text = warning->text();
                });
                clickButton(box, "Replace");
            });
            dialog->findChild<QLineEdit *>("fileNameEdit")->setText(source);
            clickButton(dialog, "&Choose");
        });
        QMetaObject::invokeMethod(&window, "installPlugin");
        [&] { QVERIFY(asked); }();
        return text;
    }

    QTemporaryDir m_environment;
    GermanTranslator m_german;
    std::unique_ptr<QTemporaryDir> m_dir;
    QString m_root;
};

QTEST_MAIN(TstDialogButtons)
#include "tst_dialogbuttons.moc"
