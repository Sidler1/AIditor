// The Plugins page of the settings: approved rights, "Take back rights" and
// "Remove…", with a fake plugin that runs as a real process.
#include <QtTest>

#include <QApplication>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>

#include "app/SettingsDialog.h"
#include "plugins/PluginHost.h"
#include "plugins/PluginManifest.h"
#include "plugins/PluginProcess.h"

#include <memory>

namespace {

const QString kInstalled = QStringLiteral("installed"); // in the install folder
const QString kOutside = QStringLiteral("outside");     // found through AIDITOR_PLUGIN_PATH

void writeFile(const QString &path, const QByteArray &content)
{
    QVERIFY(QDir().mkpath(QFileInfo(path).path()));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(content), content.size());
}

// A plugin that runs until it is stopped, allowed without a sandbox.
void writePlugin(const QString &folder, const QString &id)
{
    writeFile(folder + QStringLiteral("/main.py"), "import sys\nsys.stdin.read()\n");
    const QJsonObject manifest{{"id", id},
                               {"name", id.toUpper()},
                               {"command", QJsonArray{"python3", "main.py"}},
                               {"permissions", QJsonArray{"ui"}}};
    writeFile(folder + QStringLiteral("/plugin.json"), QJsonDocument(manifest).toJson());
    PluginHost::storeApproval(PluginManifest::fromFile(folder + QStringLiteral("/plugin.json")),
                              false);
}

QStringList buttonTexts(const QMessageBox *box)
{
    QStringList texts;
    for (const QAbstractButton *button : box->findChild<QDialogButtonBox *>()->buttons())
        texts << button->text();
    texts.sort();
    return texts;
}

// Calls use with the next modal message box. A failed check must not leave it open.
template <typename Use>
void withQuestion(QObject *context, const Use &use)
{
    auto *timer = new QTimer(context);
    QObject::connect(timer, &QTimer::timeout, context, [timer, use] {
        auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
        if (!box)
            return;
        timer->stop();
        timer->deleteLater();
        use(box);
        if (box->isVisible())
            box->reject();
    });
    timer->start(5);
}

} // namespace

class TstSettingsPlugins : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void cleanup();

    void rowShowsRightsAndButtons();
    void takeBackRightsStopsAndClears();
    void removeAsksThenDeletes();
    void cancelKeepsEverything_data();
    void cancelKeepsEverything();
    void noRemoveOutsideInstallFolder();

private:
    QWidget *row(const QString &id) const;
    template <typename T>
    T *inRow(const QString &id, const char *name) const
    {
        QWidget *found = row(id);
        return found ? found->findChild<T *>(QLatin1String(name)) : nullptr;
    }
    QString installedFolder() const
    {
        return PluginHost::installRoot() + QLatin1Char('/') + kInstalled;
    }
    QString outsideFolder() const
    {
        return m_environment.filePath(QStringLiteral("elsewhere/") + kOutside);
    }
    // Clicks Remove… of the installed plugin and answers the question.
    void remove(const std::function<void(QMessageBox *)> &answer);

    QTemporaryDir m_environment;
    std::unique_ptr<PluginHost> m_host;
    std::unique_ptr<SettingsDialog> m_dialog;
    QString m_question;
    QStringList m_buttons;
    bool m_cancelIsDefault = false;
};

void TstSettingsPlugins::initTestCase()
{
    const QString python = QStandardPaths::findExecutable(QStringLiteral("python3"));
    if (python.isEmpty())
        QSKIP("python3 is needed to run the fake plugin");

    // Neither read nor change the settings and plugins of the user.
    QVERIFY(m_environment.isValid());
    qputenv("XDG_CONFIG_HOME", QFile::encodeName(m_environment.path()));
    qputenv("XDG_DATA_HOME", QFile::encodeName(m_environment.filePath(QStringLiteral("data"))));
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_environment.path());
    QCoreApplication::setOrganizationName(QStringLiteral("AIditorTest"));
    QCoreApplication::setApplicationName(QStringLiteral("tst_settingsplugins"));

    // A PATH without bwrap: the plugins start without a sandbox, as approved.
    const QString bin = m_environment.filePath(QStringLiteral("bin"));
    QVERIFY(QDir().mkpath(bin));
    QVERIFY(QFile::link(python, bin + QStringLiteral("/python3")));
    qputenv("PATH", QFile::encodeName(bin));
    qputenv("AIDITOR_PLUGIN_PATH", QFile::encodeName(QFileInfo(outsideFolder()).path()));
}

void TstSettingsPlugins::init()
{
    QSettings().clear();
    writePlugin(installedFolder(), kInstalled);
    writePlugin(outsideFolder(), kOutside);
    QSettings().setValue(QStringLiteral("plugins/%1/memory/user/mode").arg(kInstalled), "ask");

    m_host = std::make_unique<PluginHost>(nullptr);
    m_host->discoverPlugins();
    for (const QString &id : {kInstalled, kOutside}) {
        QVERIFY(m_host->startPlugin(id, nullptr));
        QTRY_VERIFY(m_host->runningPlugin(id) && m_host->runningPlugin(id)->isRunning());
    }
    m_dialog = std::make_unique<SettingsDialog>();
    m_dialog->setPluginHost(m_host.get());
    m_dialog->show();
    m_question.clear();
    m_buttons.clear();
    m_cancelIsDefault = false;
}

void TstSettingsPlugins::cleanup()
{
    m_dialog.reset();
    m_host.reset();
    QDir(installedFolder()).removeRecursively();
    QDir(outsideFolder()).removeRecursively();
}

QWidget *TstSettingsPlugins::row(const QString &id) const
{
    for (QWidget *candidate : m_dialog->findChildren<QWidget *>(QStringLiteral("pluginRow"))) {
        const auto *name = candidate->findChild<QLabel *>(QStringLiteral("pluginRowName"));
        if (name && name->text() == id.toUpper())
            return candidate;
    }
    return nullptr;
}

void TstSettingsPlugins::remove(const std::function<void(QMessageBox *)> &answer)
{
    auto *button = inRow<QPushButton>(kInstalled, "pluginRemove");
    QVERIFY(button);
    bool asked = false;
    withQuestion(this, [&](QMessageBox *box) {
        asked = true;
        m_question = box->text();
        m_buttons = buttonTexts(box);
        m_cancelIsDefault = box->defaultButton() == box->button(QMessageBox::Cancel);
        answer(box);
    });
    button->click();
    QVERIFY(asked);
}

void TstSettingsPlugins::rowShowsRightsAndButtons()
{
    QCOMPARE(inRow<QLabel>(kInstalled, "pluginRowRights")->text(),
             QStringLiteral("• Show messages in the status bar"));
    auto *revoke = inRow<QPushButton>(kInstalled, "pluginRevoke");
    QVERIFY(revoke);
    QCOMPARE(revoke->text(), QStringLiteral("Take back rights"));
    QCOMPARE(revoke->accessibleName(), QStringLiteral("Take back rights of INSTALLED"));
    QVERIFY(revoke->isEnabled());
    QCOMPARE(revoke->focusPolicy() & Qt::TabFocus, Qt::TabFocus);
    auto *remove = inRow<QPushButton>(kInstalled, "pluginRemove");
    QVERIFY(remove);
    QCOMPARE(remove->text(), QStringLiteral("Remove…"));
    QCOMPARE(remove->accessibleName(), QStringLiteral("Remove INSTALLED"));
    QCOMPARE(remove->focusPolicy() & Qt::TabFocus, Qt::TabFocus);
    QVERIFY(!remove->autoDefault()); // Enter belongs to OK
}

void TstSettingsPlugins::takeBackRightsStopsAndClears()
{
    auto *revoke = inRow<QPushButton>(kInstalled, "pluginRevoke");
    QVERIFY(revoke);
    revoke->setFocus();
    QTest::keyClick(revoke, Qt::Key_Space); // works from the keyboard

    QCOMPARE(inRow<QLabel>(kInstalled, "pluginRowRights")->text(),
             QStringLiteral("No rights approved"));
    QVERIFY(!revoke->isEnabled());
    QCOMPARE(PluginHost::approvedRightsText(kInstalled), QStringList{});
    QVERIFY(!PluginHost::hasApproval(kInstalled));
    QTRY_VERIFY(!m_host->runningPlugin(kInstalled));
    QVERIFY(!inRow<QCheckBox>(kInstalled, "")->isChecked());
    // The other plugin keeps its rights.
    QVERIFY(m_host->runningPlugin(kOutside));
    QVERIFY(PluginHost::hasApproval(kOutside));
}

void TstSettingsPlugins::removeAsksThenDeletes()
{
    QSignalSpy changed(m_dialog.get(), &SettingsDialog::pluginsChanged);
    remove([](QMessageBox *box) {
        for (QAbstractButton *button : box->buttons()) {
            if (button->text() == QStringLiteral("Remove"))
                button->click();
        }
    });
    QVERIFY2(m_question.contains(QStringLiteral("\"INSTALLED\"")), qPrintable(m_question));
    QVERIFY2(m_question.contains(QStringLiteral("Its folder is deleted: ") + installedFolder()),
             qPrintable(m_question));
    QVERIFY2(m_question.contains(QStringLiteral("Its memory stays.")), qPrintable(m_question));
    QCOMPARE(m_buttons, QStringList({"Cancel", "Remove"}));
    QVERIFY(m_cancelIsDefault);

    QTRY_VERIFY(!row(kInstalled));
    QCOMPARE(changed.size(), 1);
    QVERIFY(!m_host->runningPlugin(kInstalled));
    QVERIFY(!QFileInfo::exists(installedFolder()));
    QVERIFY(!PluginHost::hasApproval(kInstalled));
    QCOMPARE(QSettings().value(QStringLiteral("plugins/%1/memory/user/mode").arg(kInstalled)),
             QVariant("ask"));
    QVERIFY(row(kOutside)); // the other row stays
    QVERIFY(m_host->runningPlugin(kOutside));
}

void TstSettingsPlugins::cancelKeepsEverything_data()
{
    QTest::addColumn<bool>("enter");
    QTest::newRow("cancel") << false;
    QTest::newRow("enter") << true;
}

void TstSettingsPlugins::cancelKeepsEverything()
{
    QFETCH(bool, enter);
    QSignalSpy changed(m_dialog.get(), &SettingsDialog::pluginsChanged);
    remove([enter](QMessageBox *box) {
        if (enter)
            QTest::keyClick(box, Qt::Key_Return);
        else
            box->button(QMessageBox::Cancel)->click();
    });
    QCoreApplication::processEvents();
    QVERIFY(row(kInstalled));
    QVERIFY(row(kInstalled)->isEnabled());
    QCOMPARE(changed.size(), 0);
    QVERIFY(QFile::exists(installedFolder() + QStringLiteral("/plugin.json")));
    QVERIFY(m_host->runningPlugin(kInstalled)->isRunning());
    QVERIFY(PluginHost::hasApproval(kInstalled));
}

void TstSettingsPlugins::noRemoveOutsideInstallFolder()
{
    QVERIFY(row(kOutside));
    QVERIFY(!inRow<QPushButton>(kOutside, "pluginRemove"));
    QVERIFY(inRow<QPushButton>(kOutside, "pluginRevoke")->isEnabled());
    QCOMPARE(inRow<QLabel>(kOutside, "pluginRowRights")->text(),
             QStringLiteral("• Show messages in the status bar"));
    QVERIFY(QFile::exists(outsideFolder() + QStringLiteral("/plugin.json")));
}

QTEST_MAIN(TstSettingsPlugins)
#include "tst_settingsplugins.moc"
