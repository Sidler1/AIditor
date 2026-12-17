#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QPalette>
#include <QTextStream>
#include <QTimer>

#include "app/DialogButtonLocalizer.h"
#include "app/MainWindow.h"
#include "app/SettingsDialog.h"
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

    // Official Dracula palette (draculatheme.com, JetBrains variant).
    const QColor chrome(0x21, 0x22, 0x2c);     // popup chrome: menus, tooltips
    const QColor canvas(0x34, 0x36, 0x49);     // window canvas behind the islands
    const QColor surface(0x28, 0x2a, 0x36);    // editor background
    const QColor text(0xf8, 0xf8, 0xf2);       // foreground
    const QColor chromeText(0xe8, 0xe8, 0xe2); // slightly dimmed chrome text
    const QColor comment(0x62, 0x72, 0xa4);    // secondary / muted
    const QColor selection(0x44, 0x47, 0x5a);
    const QColor disabled(0x5a, 0x5d, 0x72);
    const QColor accent(0xbd, 0x93, 0xf9); // purple

    QPalette palette;
    palette.setColor(QPalette::Window, canvas);
    palette.setColor(QPalette::WindowText, chromeText);
    palette.setColor(QPalette::Base, surface);
    palette.setColor(QPalette::AlternateBase, QColor(0x2f, 0x31, 0x42)); // current line
    palette.setColor(QPalette::Text, text);
    palette.setColor(QPalette::Button, chrome);
    palette.setColor(QPalette::ButtonText, chromeText);
    palette.setColor(QPalette::BrightText, Qt::white);
    palette.setColor(QPalette::Highlight, selection);
    palette.setColor(QPalette::HighlightedText, text);
    palette.setColor(QPalette::Link, QColor(0x8b, 0xe9, 0xfd));
    palette.setColor(QPalette::LinkVisited, QColor(0x8b, 0xe9, 0xfd));
    palette.setColor(QPalette::PlaceholderText, comment);
    palette.setColor(QPalette::ToolTipBase, chrome);
    palette.setColor(QPalette::ToolTipText, chromeText);
    palette.setColor(QPalette::Light, QColor(0x3c, 0x3f, 0x51));
    palette.setColor(QPalette::Midlight, QColor(0x32, 0x34, 0x44));
    palette.setColor(QPalette::Mid, canvas);
    palette.setColor(QPalette::Dark, QColor(0x19, 0x1a, 0x21));
    palette.setColor(QPalette::Shadow, QColor(0x12, 0x13, 0x18));
    palette.setColor(QPalette::Disabled, QPalette::WindowText, disabled);
    palette.setColor(QPalette::Disabled, QPalette::Text, disabled);
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, disabled);
    palette.setColor(QPalette::Disabled, QPalette::Highlight, QColor(0x32, 0x34, 0x44));
    palette.setColor(QPalette::Disabled, QPalette::HighlightedText, QColor(0x9a, 0x9d, 0xb2));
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
    // Qt 6.11's font database emits an "OpenType support missing for <family>,
    // script N" warning for every installed font while resolving script
    // fallbacks — hundreds of lines per launch, none actionable by the app.
    // QT_LOGGING_RULES in the environment still overrides this for debugging.
    QLoggingCategory::setFilterRules(QStringLiteral("qt.text.font.db=false"));

    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("AIditor"));
    QApplication::setOrganizationName(QStringLiteral("AIditor"));
    QApplication::setApplicationVersion(QStringLiteral(AIDITOR_VERSION));
    applyDarkTheme(app);
    new DialogButtonLocalizer(&app);

    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(QStringLiteral("files"), QStringLiteral("Files to open."),
                                 QStringLiteral("[files...]"));
    const QCommandLineOption listPluginsOption(QStringLiteral("list-plugins"),
                                               QStringLiteral("List discovered plugins and exit."));
    parser.addOption(listPluginsOption);
    const QCommandLineOption printSandboxOption(
        QStringLiteral("print-sandbox"),
        QStringLiteral("Print the launch command for a plugin id and exit."), QStringLiteral("id"));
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
        PluginHost::storeApproval(*manifest, PluginSandbox::available());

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
            QTextStream(stdout) << "plugin process started: " << plugin->manifest().name << '\n';
            plugin->sendRequest(QStringLiteral("debug.ping"), {},
                                [&app, stopWatch](const QJsonValue &, const QJsonObject &error) {
                                    QObject::disconnect(stopWatch); // shutdown is expected now
                                    QTextStream(stdout)
                                        << "PASS: JSON-RPC round trip (reply: "
                                        << error.value(QStringLiteral("message")).toString()
                                        << ")\n";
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
        // The socket of the proxy only exists while a plugin runs.
        const QStringList launchArgv = PluginSandbox::available()
                                           ? PluginSandbox::wrap(*manifest, QDir::currentPath(),
                                                                 PluginSandbox::userExtraPaths(),
                                                                 QStringLiteral("<proxy socket>"))
                                           : manifest->command;
        QTextStream out(stdout);
        for (const QString &arg : launchArgv)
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
    if (parser.positionalArguments().isEmpty())
        window.restoreSession();
    // No forced empty tab: with nothing to open/restore the window shows its
    // welcome page (quick actions + recent files/folders).
    if (parser.isSet(screenshotOption))
        window.showAllPanels(QDir::currentPath());
    window.show();
    // After show: the question belongs on top of the window and its restored tabs.
    if (!parser.isSet(screenshotOption))
        QTimer::singleShot(0, &window, &MainWindow::offerRecovery);

    if (parser.isSet(screenshotOption)) {
        const QString shotPath = parser.value(screenshotOption);
        QTimer::singleShot(600, &window, [&window, shotPath] {
            // Open find only now, with the layout settled: doing it before
            // show() let ensureCursorVisible scroll against a 0-width
            // viewport, capturing a bogus horizontal offset.
            if (window.tabCount() > 0)
                window.openFindForScreenshot(QStringLiteral("QString"));
            // Grab after the match-count debounce (200ms) has fired and the
            // count / status labels got their layout pass; grabbing
            // synchronously clips them.
            QTimer::singleShot(350, &window, [&window, shotPath] {
                window.grab().save(shotPath);
                // Also capture the settings dialog (non-modal) for UI review:
                // the Appearance page, then the Plugins page.
                auto *dialog = new SettingsDialog(&window);
                dialog->setPluginHost(window.pluginHost());
                dialog->setCommands(window.menuCommands()); // fills the Keyboard page
                dialog->show();
                QTimer::singleShot(300, dialog, [dialog, shotPath] {
                    const QFileInfo info(shotPath);
                    const QString base =
                        info.path() + QLatin1Char('/') + info.completeBaseName();
                    dialog->grab().save(base + QStringLiteral("-settings.") + info.suffix());
                    dialog->setCurrentPage(3); // Plugins
                    QTimer::singleShot(150, dialog, [dialog, base, info] {
                        dialog->grab().save(base + QStringLiteral("-settings-plugins.") +
                                            info.suffix());
                        QApplication::quit();
                    });
                });
            });
        });
    }

    return QApplication::exec();
}
