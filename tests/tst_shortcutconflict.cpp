// The Keyboard page of the settings: a key another command already has is
// named below the field and can be taken over, Apply and OK refuse while such
// a conflict is left, and Reset brings back the keys a command had by default
// without storing them as an override.
#include <QtTest>

#include <QAction>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QStackedWidget>

#include "app/MainWindow.h"
#include "app/SettingsDialog.h"

namespace {

QMap<QString, QVariant> allSettings()
{
    const QSettings settings;
    QMap<QString, QVariant> all;
    for (const QString &key : settings.allKeys())
        all.insert(key, settings.value(key));
    return all;
}

QList<QKeySequence> keys(std::initializer_list<const char *> texts)
{
    QList<QKeySequence> result;
    for (const char *text : texts)
        result << QKeySequence(QString::fromLatin1(text));
    return result;
}

// The parts of the row of one command on the Keyboard page.
struct Row {
    QKeySequenceEdit *field = nullptr;
    QPushButton *reset = nullptr;
    QLabel *conflict = nullptr;
    QPushButton *takeOver = nullptr;
};

Row row(const SettingsDialog &dialog, const QString &command)
{
    auto *rows = dialog.findChild<QWidget *>(QStringLiteral("keyboardRows"));
    auto *form = rows ? qobject_cast<QFormLayout *>(rows->layout()) : nullptr;
    for (int i = 0; form && i < form->rowCount(); ++i) {
        auto *label = qobject_cast<QLabel *>(form->itemAt(i, QFormLayout::LabelRole)->widget());
        QWidget *field = form->itemAt(i, QFormLayout::FieldRole)->widget();
        if (!label || label->text() != command || !field)
            continue;
        return {field->findChild<QKeySequenceEdit *>(QStringLiteral("shortcutField")),
                field->findChild<QPushButton *>(QStringLiteral("shortcutReset")),
                field->findChild<QLabel *>(QStringLiteral("shortcutConflict")),
                field->findChild<QPushButton *>(QStringLiteral("shortcutTakeOver"))};
    }
    return {};
}

void showKeyboardPage(SettingsDialog &dialog)
{
    dialog.show();
    dialog.setCurrentPage(1);
}

void press(QKeySequenceEdit *field, Qt::Key key, Qt::KeyboardModifiers modifiers)
{
    field->setFocus();
    QTest::keyClick(field, key, modifiers);
}

} // namespace

class TstShortcutConflict : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        // Neither read nor change the settings of the user.
        QVERIFY(m_environment.isValid());
        qputenv("XDG_CONFIG_HOME", QFile::encodeName(m_environment.path()));
        qputenv("XDG_DATA_HOME", QFile::encodeName(m_environment.path()));
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_environment.path());
        QCoreApplication::setOrganizationName(QStringLiteral("AIditorTest"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_shortcutconflict"));
    }

    void init()
    {
        QSettings settings;
        settings.clear();
        for (const char *language : {"c", "cpp", "python"}) // start no installed server
            settings.setValue(QStringLiteral("lsp/%1/enabled").arg(language), false);

        m_owner = std::make_unique<QObject>();
        m_commands.clear();
        m_new = command("&New file", {"Ctrl+N"});
        m_open = command("&Open file…", {"Ctrl+O"});
        m_closeTab = command("&Close tab", {"Ctrl+F4", "Ctrl+W"});
        m_comment = command("Toggle comment", {"Ctrl+K, Ctrl+C"});
        m_kill = command("Kill line", {});
    }

    void cleanup() { m_owner.reset(); }

    void collisions_data()
    {
        QTest::addColumn<QString>("a");
        QTest::addColumn<QString>("b");
        QTest::addColumn<bool>("collide");
        QTest::newRow("equal") << "Ctrl+N" << "Ctrl+N" << true;
        QTest::newRow("different") << "Ctrl+N" << "Ctrl+O" << false;
        QTest::newRow("start of a chord") << "Ctrl+K" << "Ctrl+K, Ctrl+C" << true;
        QTest::newRow("chord, then its start") << "Ctrl+K, Ctrl+C" << "Ctrl+K" << true;
        QTest::newRow("chords with the same start") << "Ctrl+K, Ctrl+C" << "Ctrl+K, Ctrl+U"
                                                    << false;
        QTest::newRow("second key of a chord") << "Ctrl+C" << "Ctrl+K, Ctrl+C" << false;
        QTest::newRow("no key") << "" << "" << false;
    }

    void collisions()
    {
        QFETCH(QString, a);
        QFETCH(QString, b);
        QFETCH(bool, collide);
        QCOMPARE(SettingsDialog::shortcutsCollide(QKeySequence(a), QKeySequence(b)), collide);
    }

    // Typing shows the conflict below the field, a new key removes it again.
    void typingShowsTheConflict()
    {
        SettingsDialog dialog;
        dialog.setCommands(m_commands);
        showKeyboardPage(dialog);
        const Row open = row(dialog, "Open file");
        QVERIFY(open.field && open.conflict && open.takeOver);
        QVERIFY(!open.conflict->isVisible());

        press(open.field, Qt::Key_N, Qt::ControlModifier);
        QCOMPARE(open.field->keySequence(), QKeySequence("Ctrl+N"));
        QVERIFY(open.conflict->isVisible());
        QCOMPARE(open.conflict->text(), "Already used by New file");
        QVERIFY(open.takeOver->isVisible());
        QCOMPARE(open.takeOver->text(), "Take over");
        QVERIFY(!open.takeOver->accessibleName().isEmpty());
        QVERIFY(open.takeOver->focusPolicy() & Qt::TabFocus);

        press(open.field, Qt::Key_J, Qt::ControlModifier);
        QVERIFY(!open.conflict->isVisible());
    }

    // The second key of Close tab and the start of a chord count, too.
    void otherKeysCollide_data()
    {
        QTest::addColumn<Qt::Key>("key");
        QTest::addColumn<QString>("owner");
        QTest::newRow("second key") << Qt::Key_W << "Close tab";
        QTest::newRow("first key of a chord") << Qt::Key_K << "Toggle comment";
    }

    void otherKeysCollide()
    {
        QFETCH(Qt::Key, key);
        QFETCH(QString, owner);
        SettingsDialog dialog;
        dialog.setCommands(m_commands);
        showKeyboardPage(dialog);
        const Row kill = row(dialog, "Kill line");
        QVERIFY(kill.field);
        press(kill.field, key, Qt::ControlModifier);
        QVERIFY(kill.conflict->isVisible());
        QCOMPARE(kill.conflict->text(), "Already used by " + owner);
    }

    // The other way round: in an earlier session Kill line took Ctrl+K and
    // Toggle comment lost its chord. Reset gives the chord back, and its start
    // is taken. The chord survives the one-key field.
    void chordCollidesWithItsStart()
    {
        QSettings().setValue("shortcuts/Kill line", "Ctrl+K");
        QSettings().setValue("shortcuts/Toggle comment", "");
        SettingsDialog::applyShortcutOverrides(m_commands);
        QCOMPARE(m_kill->shortcuts(), keys({"Ctrl+K"}));
        QVERIFY(m_comment->shortcuts().isEmpty());

        SettingsDialog dialog;
        dialog.setCommands(m_commands);
        showKeyboardPage(dialog);
        const Row kill = row(dialog, "Kill line");
        const Row comment = row(dialog, "Toggle comment");
        QVERIFY(!comment.conflict->isVisible()); // a clash from before is no reason to refuse

        comment.reset->click();
        QVERIFY(comment.conflict->isVisible());
        QCOMPARE(comment.conflict->text(), "Already used by Kill line");
        QVERIFY(!kill.conflict->isVisible()); // only the changed command says it
        auto *apply = dialog.findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Apply);
        apply->click();
        QVERIFY(m_comment->shortcuts().isEmpty());
        QCOMPARE(QSettings().value("shortcuts/Toggle comment").toString(), "");

        // Taking the chord over leaves Kill line without a key.
        comment.takeOver->click();
        QVERIFY(!comment.conflict->isVisible());
        QVERIFY(kill.field->keySequence().isEmpty());
        apply->click();
        QCOMPARE(m_comment->shortcuts(), keys({"Ctrl+K, Ctrl+C"}));
        QVERIFY(m_kill->shortcuts().isEmpty());
        QVERIFY(!QSettings().contains("shortcuts/Toggle comment"));
        QVERIFY(!QSettings().contains("shortcuts/Kill line"));
    }

    void conflictIsRefused_data()
    {
        QTest::addColumn<QDialogButtonBox::StandardButton>("button");
        QTest::newRow("Apply") << QDialogButtonBox::Apply;
        QTest::newRow("OK") << QDialogButtonBox::Ok;
    }

    // As with wrong JSON: the dialog stays open on the page with the conflict
    // and nothing is saved, neither on this page nor on another one.
    void conflictIsRefused()
    {
        QFETCH(QDialogButtonBox::StandardButton, button);
        SettingsDialog dialog;
        dialog.setCommands(m_commands);
        showKeyboardPage(dialog);
        QSignalSpy applied(&dialog, &SettingsDialog::applied);
        const Row open = row(dialog, "Open file");
        const Row new_ = row(dialog, "New file");
        press(open.field, Qt::Key_N, Qt::ControlModifier);
        dialog.setCurrentPage(0); // the conflict is on another page than the one shown
        const auto before = allSettings();

        dialog.findChild<QDialogButtonBox *>()->button(button)->click();

        QCOMPARE(allSettings(), before);
        QCOMPARE(applied.count(), 0);
        QVERIFY(dialog.isVisible());
        QVERIFY(open.field->isVisible()); // its page is the current one
        QVERIFY(open.conflict->isVisible());
        QCOMPARE(open.field->keySequence(), QKeySequence("Ctrl+N"));
        QCOMPARE(m_open->shortcuts(), keys({"Ctrl+O"}));
        QCOMPARE(m_new->shortcuts(), keys({"Ctrl+N"}));

        // A key nobody has lets it pass.
        press(open.field, Qt::Key_J, Qt::ControlModifier);
        dialog.findChild<QDialogButtonBox *>()->button(button)->click();
        QTRY_COMPARE(dialog.isVisible(), button == QDialogButtonBox::Apply);
        QCOMPARE(applied.count(), 1);
        QCOMPARE(m_open->shortcuts(), keys({"Ctrl+J"}));
        QCOMPARE(QSettings().value("shortcuts/Open file").toString(), "Ctrl+J");
        QVERIFY(!new_.conflict->isVisible());
    }

    // Take over clears the field of the other command and gives the key to this one.
    void takeOver()
    {
        SettingsDialog dialog;
        dialog.setCommands(m_commands);
        showKeyboardPage(dialog);
        const Row open = row(dialog, "Open file");
        const Row new_ = row(dialog, "New file");
        press(open.field, Qt::Key_N, Qt::ControlModifier);
        QVERIFY(open.takeOver->isVisible());

        open.takeOver->click();

        QVERIFY(!open.conflict->isVisible());
        QCOMPARE(open.field->keySequence(), QKeySequence("Ctrl+N"));
        QVERIFY(new_.field->keySequence().isEmpty());
        QVERIFY(!new_.conflict->isVisible());

        dialog.findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Apply)->click();
        QCOMPARE(m_open->shortcuts(), keys({"Ctrl+N"}));
        QVERIFY(m_new->shortcuts().isEmpty());
        QCOMPARE(QSettings().value("shortcuts/Open file").toString(), "Ctrl+N");
        QVERIFY(QSettings().contains("shortcuts/New file"));
        QCOMPARE(QSettings().value("shortcuts/New file").toString(), "");
    }

    // Close tab gives up only the key that was taken, and keeps that after a restart.
    void takeOverLeavesTheOtherKeys()
    {
        SettingsDialog dialog;
        dialog.setCommands(m_commands);
        showKeyboardPage(dialog);
        const Row kill = row(dialog, "Kill line");
        const Row close = row(dialog, "Close tab");
        press(kill.field, Qt::Key_W, Qt::ControlModifier);
        kill.takeOver->click();
        QCOMPARE(close.field->keySequence(), QKeySequence("Ctrl+F4"));
        dialog.findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Apply)->click();
        QCOMPARE(m_closeTab->shortcuts(), keys({"Ctrl+F4"}));
        QCOMPARE(m_kill->shortcuts(), keys({"Ctrl+W"}));

        QObject owner;
        auto *restarted = new QAction("&Close tab", &owner);
        restarted->setShortcuts(keys({"Ctrl+F4", "Ctrl+W"}));
        SettingsDialog::applyShortcutOverrides({restarted});
        QCOMPARE(restarted->shortcuts(), keys({"Ctrl+F4"}));
    }

    // The window's own Close tab, changed in an earlier session.
    void resetBringsBackBothKeysOfCloseTab()
    {
        QSettings().setValue("shortcuts/Close tab", "Ctrl+Shift+W");
        MainWindow window;
        QAction *close = nullptr;
        for (QAction *action : window.menuCommands())
            if (SettingsDialog::commandKey(action) == "Close tab")
                close = action;
        QVERIFY(close);
        QCOMPARE(close->shortcuts(), keys({"Ctrl+Shift+W"}));

        SettingsDialog dialog;
        dialog.setCommands(window.menuCommands());
        showKeyboardPage(dialog);
        const Row row_ = row(dialog, "Close tab");
        QVERIFY(row_.reset);
        QVERIFY(row_.reset->isEnabled());
        QCOMPARE(row_.reset->text(), "Reset");
        QVERIFY(!row_.reset->accessibleName().isEmpty());
        QCOMPARE(row_.field->keySequence(), QKeySequence("Ctrl+Shift+W"));

        row_.reset->click();
        QCOMPARE(row_.field->keySequence(), QKeySequence("Ctrl+F4"));
        QVERIFY(!row_.reset->isEnabled());
        dialog.findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Apply)->click();

        // The window binds QKeySequence::Close: Ctrl+F4 and Ctrl+W, and on
        // some platforms also the Close key of a keyboard.
        QVERIFY(close->shortcuts().contains(QKeySequence("Ctrl+F4")));
        QVERIFY(close->shortcuts().contains(QKeySequence("Ctrl+W")));
        QCOMPARE(close->shortcuts(), QKeySequence::keyBindings(QKeySequence::Close));
        QVERIFY(!QSettings().contains("shortcuts/Close tab"));
    }

    // Reset on every command of the window must not end in a conflict.
    void windowDefaultsDoNotCollide()
    {
        MainWindow window;
        QStringList clashes;
        const QList<QAction *> commands = window.menuCommands();
        for (int i = 0; i < commands.size(); ++i)
            for (int j = i + 1; j < commands.size(); ++j)
                for (const QKeySequence &a : SettingsDialog::defaultShortcuts(commands[i]))
                    for (const QKeySequence &b : SettingsDialog::defaultShortcuts(commands[j]))
                        if (commands[i] != commands[j] && SettingsDialog::shortcutsCollide(a, b))
                            clashes << SettingsDialog::commandKey(commands[i]) + " / " +
                                           SettingsDialog::commandKey(commands[j]) + ": " +
                                           a.toString();
        QVERIFY2(clashes.isEmpty(), qPrintable(clashes.join("; ")));
    }

    // Typing the default key back removes the override instead of storing it.
    void defaultStoresNoOverride()
    {
        SettingsDialog dialog;
        dialog.setCommands(m_commands);
        showKeyboardPage(dialog);
        const Row new_ = row(dialog, "New file");
        QVERIFY(!new_.reset->isEnabled());
        press(new_.field, Qt::Key_M, Qt::ControlModifier);
        QVERIFY(new_.reset->isEnabled());
        auto *apply = dialog.findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Apply);
        apply->click();
        QCOMPARE(QSettings().value("shortcuts/New file").toString(), "Ctrl+M");

        press(new_.field, Qt::Key_N, Qt::ControlModifier);
        apply->click();
        QCOMPARE(m_new->shortcuts(), keys({"Ctrl+N"}));
        QVERIFY(!QSettings().contains("shortcuts/New file"));
        // Commands nobody touched store nothing either.
        QSettings settings;
        settings.beginGroup("shortcuts");
        QCOMPARE(settings.allKeys(), QStringList());
    }

    // Typing the first key of Close tab again keeps its second key.
    void retypingTheFirstKeyKeepsTheOthers()
    {
        SettingsDialog dialog;
        dialog.setCommands(m_commands);
        showKeyboardPage(dialog);
        const Row close = row(dialog, "Close tab");
        press(close.field, Qt::Key_F4, Qt::ControlModifier);
        QVERIFY(!close.conflict->isVisible());
        dialog.findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Apply)->click();
        QCOMPARE(m_closeTab->shortcuts(), keys({"Ctrl+F4", "Ctrl+W"}));
        QVERIFY(!QSettings().contains("shortcuts/Close tab"));
    }

private:
    QAction *command(const char *text, std::initializer_list<const char *> shortcuts)
    {
        auto *action = new QAction(QString::fromUtf8(text), m_owner.get());
        action->setShortcuts(keys(shortcuts));
        m_commands << action;
        return action;
    }

    QTemporaryDir m_environment;
    std::unique_ptr<QObject> m_owner;
    QList<QAction *> m_commands;
    QAction *m_new = nullptr;
    QAction *m_open = nullptr;
    QAction *m_closeTab = nullptr;
    QAction *m_comment = nullptr;
    QAction *m_kill = nullptr;
};

QTEST_MAIN(TstShortcutConflict)
#include "tst_shortcutconflict.moc"
