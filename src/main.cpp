#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QSettings>
#include <QTextStream>
#include <QTimer>

#include "app/MainWindow.h"
#include "plugins/PluginHost.h"
#include "plugins/PluginProcess.h"
#include "plugins/PluginSandbox.h"

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("AIditor"));
    QApplication::setOrganizationName(QStringLiteral("AIditor"));
    QApplication::setApplicationVersion(QStringLiteral("0.1.0"));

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
    window.show();

    return QApplication::exec();
}
