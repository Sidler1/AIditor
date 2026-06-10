#include <QApplication>
#include <QCommandLineParser>

#include "app/MainWindow.h"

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
    parser.process(app);

    MainWindow window;
    for (const QString &path : parser.positionalArguments())
        window.openFile(path);
    if (window.tabCount() == 0)
        window.newFile();
    window.show();

    return QApplication::exec();
}
