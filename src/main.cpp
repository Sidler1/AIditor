#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QFile>
#include <QPalette>
#include <QSettings>
#include <QTextStream>
#include <QTimer>

#include "app/MainWindow.h"
#include "plugins/PluginHost.h"
#include "plugins/PluginProcess.h"
#include "plugins/PluginSandbox.h"

namespace {

// Editor-grade dark theme: Fusion + dark palette + the central stylesheet.
// Must run before MainWindow is created — the syntax highlighter and the
// editor gutter pick their colors from the application palette.
void applyDarkTheme(QApplication &app)
{
    QApplication::setStyle(QStringLiteral("Fusion"));

    const QColor chrome(0x25, 0x25, 0x26);     // panels, bars, menus
    const QColor surface(0x1e, 0x1e, 0x1e);    // editor / input surfaces
    const QColor text(0xd4, 0xd4, 0xd4);
    const QColor chromeText(0xcc, 0xcc, 0xcc);
    const QColor disabled(0x6b, 0x6b, 0x6b);
    const QColor accent(0x00, 0x7a, 0xcc);

    QPalette palette;
    palette.setColor(QPalette::Window, chrome);
    palette.setColor(QPalette::WindowText, chromeText);
    palette.setColor(QPalette::Base, surface);
    palette.setColor(QPalette::AlternateBase, QColor(0x2a, 0x2d, 0x2e));
    palette.setColor(QPalette::Text, text);
    palette.setColor(QPalette::Button, QColor(0x2d, 0x2d, 0x30));
    palette.setColor(QPalette::ButtonText, chromeText);
    palette.setColor(QPalette::BrightText, Qt::white);
    palette.setColor(QPalette::Highlight, QColor(0x09, 0x47, 0x71));
    palette.setColor(QPalette::HighlightedText, Qt::white);
    palette.setColor(QPalette::Link, QColor(0x37, 0x94, 0xff));
    palette.setColor(QPalette::LinkVisited, QColor(0x37, 0x94, 0xff));
    palette.setColor(QPalette::PlaceholderText, QColor(0x85, 0x85, 0x85));
    palette.setColor(QPalette::ToolTipBase, chrome);
    palette.setColor(QPalette::ToolTipText, chromeText);
    palette.setColor(QPalette::Light, QColor(0x3c, 0x3c, 0x3c));
    palette.setColor(QPalette::Midlight, QColor(0x30, 0x30, 0x31));
    palette.setColor(QPalette::Mid, QColor(0x2a, 0x2a, 0x2b));
    palette.setColor(QPalette::Dark, QColor(0x1a, 0x1a, 0x1a));
    palette.setColor(QPalette::Shadow, QColor(0x14, 0x14, 0x14));
    palette.setColor(QPalette::Disabled, QPalette::WindowText, disabled);
    palette.setColor(QPalette::Disabled, QPalette::Text, disabled);
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, disabled);
    palette.setColor(QPalette::Disabled, QPalette::Highlight, QColor(0x37, 0x37, 0x3d));
    palette.setColor(QPalette::Disabled, QPalette::HighlightedText, QColor(0x9d, 0x9d, 0x9d));
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    palette.setColor(QPalette::Accent, accent);
#else
    Q_UNUSED(accent);
#endif
    QApplication::setPalette(palette);

    QFile stylesheet(QStringLiteral(":/theme/dark.qss"));
    if (stylesheet.open(QIODevice::ReadOnly | QIODevice::Text))
        app.setStyleSheet(QString::fromUtf8(stylesheet.readAll()));
}

} // namespace

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("AIditor"));
    QApplication::setOrganizationName(QStringLiteral("AIditor"));
    QApplication::setApplicationVersion(QStringLiteral("0.1.0"));
    applyDarkTheme(app);

    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(QStringLiteral("files"), QStringLiteral("Files to open."),
                                 QStringLiteral("[files...]"));
    const QCommandLineOption listPluginsOption(
        QStringLiteral("list-plugins"), QStringLiteral("List discovered plugins and exit."));
    parser.addOption(listPluginsOption);
    const QCommandLineOption printSandboxOption(
        QStringLiteral("print-sandbox"),
        QStringLiteral("Print the launch command for a plugin id and exit."),
        QStringLiteral("id"));
    parser.addOption(printSandboxOption);
    const QCommandLineOption runPluginOption(
        QStringLiteral("run-plugin"),
        QStringLiteral("Debug: start a plugin headless (auto-approving its manifest "
                       "permissions), verify a JSON-RPC round trip, and exit."),
        QStringLiteral("id"));
    parser.addOption(runPluginOption);
    const QCommandLineOption screenshotOption(
        QStringLiteral("screenshot"),
        QStringLiteral("Render the main window to <path> as an image and exit "
                       "(for UI review; positional files are opened first)."),
        QStringLiteral("path"));
    parser.addOption(screenshotOption);
    parser.process(app);

    if (parser.isSet(runPluginOption)) {
        const QString id = parser.value(runPluginOption);
        PluginHost host(nullptr);
        host.discoverPlugins();
        const PluginManifest *manifest = host.manifestById(id);
        if (!manifest) {
            QTextStream(stderr) << "unknown plugin id\n";
            return 1;
        }
        // Pre-approve exactly what the dialog would (sandbox still applies).
        QStringList grants = manifest->permissions;
        for (const QString &path : manifest->sandboxPaths)
            grants << QStringLiteral("path:") + path;
        if (manifest->network)
            grants << QStringLiteral("network");
        QSettings().setValue(
            QStringLiteral("plugins/%1/approvedPermissions").arg(id), grants);

        if (!host.startPlugin(id, nullptr)) {
            QTextStream(stderr) << "failed to start plugin\n";
            return 1;
        }
        PluginProcess *plugin = host.runningPlugin(id);
        auto stopWatch = QObject::connect(plugin, &PluginProcess::stopped, &app, [&app] {
            QTextStream(stdout) << "FAIL: plugin stopped unexpectedly\n";
            app.exit(1);
        });
        QObject::connect(plugin, &PluginProcess::started, &app, [&app, plugin, stopWatch] {
            QTextStream(stdout) << "plugin process started: "
                                << plugin->manifest().name << '\n';
            plugin->sendRequest(
                QStringLiteral("debug.ping"), {},
                [&app, stopWatch](const QJsonValue &, const QJsonObject &error) {
                    QObject::disconnect(stopWatch); // shutdown is expected now
                    QTextStream(stdout)
                        << "PASS: JSON-RPC round trip (reply: "
                        << error.value(QStringLiteral("message")).toString() << ")\n";
                    app.exit(0);
                });
        });
        QTimer::singleShot(10000, &app, [&app] {
            QTextStream(stdout) << "FAIL: timeout\n";
            app.exit(1);
        });
        return QApplication::exec();
    }

    if (parser.isSet(printSandboxOption)) {
        PluginHost host(nullptr);
        host.discoverPlugins();
        const PluginManifest *manifest = host.manifestById(parser.value(printSandboxOption));
        if (!manifest) {
            QTextStream(stderr) << "unknown plugin id\n";
            return 1;
        }
        const QStringList argv =
            PluginSandbox::available()
                ? PluginSandbox::wrap(*manifest, QDir::currentPath(),
                                      PluginSandbox::userExtraPaths())
                : manifest->command;
        QTextStream out(stdout);
        for (const QString &arg : argv)
            out << arg << '\n';
        return 0;
    }

    if (parser.isSet(listPluginsOption)) {
        PluginHost host(nullptr);
        host.discoverPlugins();
        QTextStream out(stdout);
        for (const PluginManifest &manifest : host.available()) {
            out << manifest.id << '\t' << manifest.name << ' ' << manifest.version << '\t'
                << manifest.directory << '\n';
        }
        return 0;
    }

    MainWindow window;
    for (const QString &path : parser.positionalArguments())
        window.openFile(path);
    if (window.tabCount() == 0)
        window.newFile();
    if (parser.isSet(screenshotOption))
        window.showAllPanels(QDir::currentPath());
    window.show();

    if (parser.isSet(screenshotOption)) {
        const QString shotPath = parser.value(screenshotOption);
        QTimer::singleShot(600, &window, [&window, shotPath] {
            window.grab().save(shotPath);
            QApplication::quit();
        });
    }

    return QApplication::exec();
}
