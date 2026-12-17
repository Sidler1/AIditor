// The line commands in the window: Edit menu entries with the keys of VSCode,
// keys no other command or text-edit binding has, the command palette and
// the Keyboard page.
#include <QtTest>

#include <QFormLayout>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QListWidget>
#include <QMenuBar>
#include <QSettings>
#include <QTabWidget>

#include <memory>

#include "app/MainWindow.h"
#include "app/SettingsDialog.h"
#include "editor/EditorWidget.h"

namespace {

struct Command {
    const char *text; // in the menu
    const char *name; // in the palette and on the Keyboard page
    const char *key;
};

const Command kCommands[] = {
    {"Move line u&p", "Move line up", "Alt+Up"},
    {"Move line do&wn", "Move line down", "Alt+Down"},
    {"Duplicate &line", "Duplicate line", "Shift+Alt+Down"},
    {"&Delete line", "Delete line", "Ctrl+Shift+K"},
};

void writeFile(const QString &path, const QByteArray &content)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(content), content.size());
}

void select(EditorWidget &editor, int anchor, int position)
{
    QTextCursor cursor(editor.document());
    cursor.setPosition(anchor);
    cursor.setPosition(position, QTextCursor::KeepAnchor);
    editor.setTextCursor(cursor);
}

} // namespace

class TstMainWindowLineCommands : public QObject {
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
        QCoreApplication::setApplicationName(QStringLiteral("tst_mainwindowlinecommands"));
    }

    void init()
    {
        QSettings settings;
        settings.clear();
        for (const char *language : {"c", "cpp", "python"}) // start no installed server
            settings.setValue(QStringLiteral("lsp/%1/enabled").arg(language), false);
        m_window = std::make_unique<MainWindow>();
        m_window->resize(1000, 700);
        m_window->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_window.get()));
    }

    void cleanup() { m_window.reset(); }

    // In the Edit menu with their keys; disabled without a file.
    void editMenuEntries()
    {
        QMenu *edit = nullptr;
        for (QAction *top : m_window->menuBar()->actions()) {
            if (top->text() == "&Edit")
                edit = top->menu();
        }
        QVERIFY(edit);
        for (const Command &command : kCommands) {
            QAction *action = nullptr;
            for (QAction *candidate : edit->actions()) {
                if (candidate->text() == command.text)
                    action = candidate;
            }
            QVERIFY2(action, command.text);
            QCOMPARE(action->shortcuts(), QList<QKeySequence>{QKeySequence(command.key)});
            QCOMPARE(SettingsDialog::defaultShortcuts(action),
                     QList<QKeySequence>{QKeySequence(command.key)});
            QVERIFY2(!action->isEnabled(), command.text);
            action->trigger(); // no editor: nothing happens
        }

        const QString path = m_environment.filePath("menu.txt");
        writeFile(path, "a\n");
        m_window->openFile(path);
        for (const Command &command : kCommands)
            QVERIFY2(action(command)->isEnabled(), command.text);
    }

    // No other command of the window has the key, nor does a standard key of
    // Qt (the text edit's own bindings).
    void keysAreFree()
    {
        const QList<QAction *> all = m_window->findChildren<QAction *>();
        for (const Command &command : kCommands) {
            QAction *mine = action(command);
            QVERIFY2(mine, command.text);
            const QKeySequence key = mine->shortcut();
            QCOMPARE(key, QKeySequence(command.key));
            for (QAction *other : all) {
                if (other == mine)
                    continue;
                QList<QKeySequence> keys = other->shortcuts();
                keys += SettingsDialog::defaultShortcuts(other);
                for (const QKeySequence &theirs : std::as_const(keys))
                    QVERIFY2(!SettingsDialog::shortcutsCollide(key, theirs),
                             qPrintable(QString("%1 has %2 of %3")
                                            .arg(other->text(), theirs.toString(),
                                                 QString::fromLatin1(command.text))));
            }
            const QMetaEnum standard = QMetaEnum::fromType<QKeySequence::StandardKey>();
            for (int i = 0; i < standard.keyCount(); ++i) {
                const auto which = QKeySequence::StandardKey(standard.value(i));
                QVERIFY2(!QKeySequence::keyBindings(which).contains(key),
                         qPrintable(QString("%1 is the standard key %2")
                                        .arg(key.toString(), standard.key(i))));
            }
        }
    }

    // No two commands of the window share a key by default.
    void noTwoCommandsShareAKey()
    {
        const QList<QAction *> commands = m_window->menuCommands();
        QStringList clashes;
        for (int i = 0; i < commands.size(); ++i)
            for (int j = i + 1; j < commands.size(); ++j)
                for (const QKeySequence &a : SettingsDialog::defaultShortcuts(commands[i]))
                    for (const QKeySequence &b : SettingsDialog::defaultShortcuts(commands[j]))
                        if (SettingsDialog::shortcutsCollide(a, b))
                            clashes << commands[i]->text() + " / " + commands[j]->text() + ": " +
                                           a.toString();
        QVERIFY2(clashes.isEmpty(), qPrintable(clashes.join("; ")));
    }

    // The keys work in the editor, one undo step each.
    void keysChangeTheText()
    {
        const QString path = m_environment.filePath("keys.txt");
        writeFile(path, "a\nb\nc\n");
        m_window->openFile(path);
        EditorWidget *editor = currentEditor();
        QVERIFY(editor);
        m_window->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(m_window.get()));
        editor->setFocus();
        select(*editor, 2, 2); // on "b"

        QTest::keyClick(editor, Qt::Key_Up, Qt::AltModifier);
        QCOMPARE(editor->exactText(), QString("b\na\nc\n"));
        QTest::keyClick(editor, Qt::Key_Down, Qt::AltModifier);
        QCOMPARE(editor->exactText(), QString("a\nb\nc\n"));
        QTest::keyClick(editor, Qt::Key_Down, Qt::AltModifier | Qt::ShiftModifier);
        QCOMPARE(editor->exactText(), QString("a\nb\nb\nc\n"));
        QCOMPARE(editor->textCursor().position(), 4); // on the copy
        QTest::keyClick(editor, Qt::Key_K, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(editor->exactText(), QString("a\nb\nc\n"));

        editor->undo();
        QCOMPARE(editor->exactText(), QString("a\nb\nb\nc\n"));
    }

    // Triggering the commands, as the menu and the palette do.
    void triggerChangesTheCurrentEditor()
    {
        const QString path = m_environment.filePath("trigger.txt");
        writeFile(path, "a\nb\n");
        m_window->openFile(path);
        EditorWidget *editor = currentEditor();
        QVERIFY(editor);
        select(*editor, 0, 0);

        action(kCommands[1])->trigger(); // down
        QCOMPARE(editor->exactText(), QString("b\na\n"));
        action(kCommands[0])->trigger(); // up
        QCOMPARE(editor->exactText(), QString("a\nb\n"));
        action(kCommands[2])->trigger(); // duplicate
        QCOMPARE(editor->exactText(), QString("a\na\nb\n"));
        action(kCommands[3])->trigger(); // delete
        QCOMPARE(editor->exactText(), QString("a\nb\n"));
    }

    void paletteAndKeyboardPageListThem()
    {
        const QString path = m_environment.filePath("palette.txt");
        writeFile(path, "a\n");
        m_window->openFile(path);
        const QStringList palette = paletteCommands();

        SettingsDialog dialog;
        dialog.setCommands(m_window->menuCommands());
        auto *rows = dialog.findChild<QWidget *>(QStringLiteral("keyboardRows"));
        QVERIFY(rows);
        auto *form = qobject_cast<QFormLayout *>(rows->layout());
        QVERIFY(form);

        for (const Command &command : kCommands) {
            QVERIFY2(palette.contains(command.name), command.name);
            QKeySequenceEdit *field = nullptr;
            for (int row = 0; row < form->rowCount(); ++row) {
                auto *label =
                    qobject_cast<QLabel *>(form->itemAt(row, QFormLayout::LabelRole)->widget());
                QWidget *column = form->itemAt(row, QFormLayout::FieldRole)->widget();
                if (label && label->text() == command.name && column)
                    field = column->findChild<QKeySequenceEdit *>();
            }
            QVERIFY2(field, command.name);
            QCOMPARE(field->keySequence(), QKeySequence(command.key));
        }
    }

private:
    QAction *action(const Command &command) const
    {
        for (QAction *action : m_window->menuCommands()) {
            if (action->text() == command.text)
                return action;
        }
        return nullptr;
    }

    EditorWidget *currentEditor() const
    {
        auto *tabs = m_window->findChild<QTabWidget *>();
        return tabs ? qobject_cast<EditorWidget *>(tabs->currentWidget()) : nullptr;
    }

    // The entries the command palette offers now.
    QStringList paletteCommands() const
    {
        QAction *palette = nullptr;
        for (QAction *action : m_window->actions()) {
            if (action->text() == "Command &palette…")
                palette = action;
        }
        if (!palette)
            return {};
        palette->trigger();
        auto *list = m_window->findChild<QListWidget *>(QStringLiteral("commandPaletteList"));
        if (!list)
            return {};
        QStringList entries;
        for (int i = 0; i < list->count(); ++i)
            entries << list->item(i)->text();
        list->window()->hide();
        return entries;
    }

    QTemporaryDir m_environment;
    std::unique_ptr<MainWindow> m_window;
};

QTEST_MAIN(TstMainWindowLineCommands)
#include "tst_mainwindowlinecommands.moc"
