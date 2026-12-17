// Explanatory text in the real stylesheet: one neutral gray that is readable on
// the dialog and on the panels, and does not look like a link or a code comment.
#include <QtTest>

#include <QLabel>
#include <QPushButton>
#include <QSettings>

#include <algorithm>
#include <cmath>

#include "ai/TemplateRenderer.h"
#include "app/MainWindow.h"
#include "app/SettingsDialog.h"
#include "plugins/PermissionDialog.h"
#include "plugins/PluginHost.h"
#include "plugins/PluginManifest.h"

namespace {

// Relative luminance and contrast ratio as defined by WCAG 2.
double luminance(const QColor &color)
{
    const auto linear = [](double c) {
        return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * linear(color.redF()) + 0.7152 * linear(color.greenF()) +
           0.0722 * linear(color.blueF());
}

double contrast(const QColor &a, const QColor &b)
{
    const auto [dark, light] = std::minmax({luminance(a), luminance(b)});
    return (light + 0.05) / (dark + 0.05);
}

QColor textColor(const QWidget *widget)
{
    widget->ensurePolished();
    return widget->palette().color(widget->foregroundRole());
}

PluginManifest demoPlugin()
{
    PluginManifest manifest;
    manifest.id = "demo";
    manifest.name = "Demo";
    manifest.version = "1";
    manifest.networkHosts = QStringList{"api.example.org:443"};
    return manifest;
}

} // namespace

class TstHintText : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        // Neither read nor change the settings and plugins of the user.
        QVERIFY(m_environment.isValid());
        qputenv("XDG_CONFIG_HOME", QFile::encodeName(m_environment.path()));
        qputenv("XDG_DATA_HOME", QFile::encodeName(m_environment.path()));
        qputenv("AIDITOR_PLUGIN_PATH", AIDITOR_PLUGINS);
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_environment.path());
        QCoreApplication::setOrganizationName(QStringLiteral("AIditorTest"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_hinttext"));

        QFile theme(AIDITOR_THEME);
        QVERIFY(theme.open(QIODevice::ReadOnly));
        qApp->setStyleSheet(QString::fromUtf8(theme.readAll()));
    }

    void hintsAreReadable_data()
    {
        QTest::addColumn<QString>("name");
        for (const char *name : {"mutedCaption", "emptyListHint", "pluginRowMeta", "actionOrigin",
                                 "actionNote", "memoryNotice", "memoryBefore", "memoryInfo",
                                 "permissionNote"})
            QTest::newRow(name) << name;
    }

    void hintsAreReadable()
    {
        QFETCH(const QString, name);
        PluginHost host(nullptr);
        host.discoverPlugins();
        SettingsDialog settings;
        settings.setPluginHost(&host);
        settings.setActionContext(TemplateContext());
        PermissionDialog permissions(demoPlugin(), {}, true);

        QList<QWidget *> hints = settings.findChildren<QWidget *>(name);
        hints += permissions.findChildren<QWidget *>(name);
        hints.removeIf([](const QWidget *hint) { return hint->property("warning").toBool(); });
        QVERIFY(!hints.isEmpty());
        for (QWidget *hint : std::as_const(hints)) {
            if (name == "actionOrigin") // says where a value comes from; enabled it is a link
                QTRY_VERIFY(!hint->isEnabled());
            const QColor color = textColor(hint);
            QCOMPARE(color.name(), "#b4b4b4");
            QCOMPARE_GE(contrast(color, "#343649"), 4.5); // dialog
            QCOMPARE_GE(contrast(color, "#1e1f29"), 4.5); // panel
            QCOMPARE_GE(contrast(color, "#424559"), 4.5); // plugin row under the mouse
        }
    }

    void warningsKeepTheirColor()
    {
        PermissionDialog dialog(demoPlugin(), {}, false);
        int warnings = 0;
        for (const QLabel *label : dialog.findChildren<QLabel *>("permissionNote")) {
            if (!label->property("warning").toBool())
                continue;
            ++warnings;
            QCOMPARE(textColor(label).name(), "#ffb86c");
        }
        QCOMPARE(warnings, 2); // the list of servers, and no sandbox
    }

    void commentColorIsNotUsedForLabels()
    {
        MainWindow window;
        const QList<QLabel *> labels = window.findChildren<QLabel *>();
        QVERIFY(!labels.isEmpty());
        for (const QLabel *label : labels)
            QVERIFY2(textColor(label) != QColor("#6272a4"), qPrintable(label->objectName()));
    }

    void themeHintNamesNoFile()
    {
        SettingsDialog dialog;
        QStringList hints;
        for (const QLabel *label : dialog.findChildren<QLabel *>("mutedCaption"))
            hints << label->text();
        QVERIFY(hints.contains("Custom and VSCode themes are planned."));
        QVERIFY(hints.filter("ROADMAP").isEmpty());
    }

private:
    QTemporaryDir m_environment;
};

QTEST_MAIN(TstHintText)
#include "tst_hinttext.moc"
