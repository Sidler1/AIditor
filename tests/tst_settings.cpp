// Regression tests for the keyboard-shortcut override logic: a persisted
// override re-applies to a live action, and the command key is stable.
#include <QtTest>

#include <QAction>
#include <QSettings>

#include "app/SettingsDialog.h"

class TstSettings : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QCoreApplication::setOrganizationName(QStringLiteral("AIditorTest"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_settings"));
        QSettings().clear();
    }

    void commandKeyStripsDecoration()
    {
        QAction a(QStringLiteral("Save &As…"));
        QCOMPARE(SettingsDialog::commandKey(&a), QStringLiteral("Save As"));
    }

    void overrideReappliesToAction()
    {
        QSettings().setValue(QStringLiteral("shortcuts/Go to Line"), QStringLiteral("Ctrl+J"));
        QAction a(QStringLiteral("&Go to Line…"));
        a.setShortcut(QKeySequence(QStringLiteral("Ctrl+G")));
        SettingsDialog::applyShortcutOverrides({&a});
        QCOMPARE(a.shortcut(), QKeySequence(QStringLiteral("Ctrl+J")));
    }

    void noOverrideLeavesDefault()
    {
        QAction a(QStringLiteral("&New"));
        a.setShortcut(QKeySequence(QStringLiteral("Ctrl+N")));
        SettingsDialog::applyShortcutOverrides({&a}); // no setting for "New"
        QCOMPARE(a.shortcut(), QKeySequence(QStringLiteral("Ctrl+N")));
    }
};

QTEST_MAIN(TstSettings)
#include "tst_settings.moc"
