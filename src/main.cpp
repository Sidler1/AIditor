#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QTextStream>

#include "app/MainWindow.h"
#include "plugins/PluginHost.h"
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
    parser.process(app);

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
