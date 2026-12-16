#include "LspServers.h"

#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QSettings>
#include <QStandardPaths>

namespace {

const QString kGroup = QStringLiteral("lsp");
const QString kReadOnlyPaths = QStringLiteral("lsp/readOnlyPaths");

QString key(const QString &languageId, const char *name)
{
    return QStringLiteral("lsp/%1/%2").arg(languageId, QLatin1String(name));
}

// Best one first.
QStringList knownCommands(const QString &languageId)
{
    if (languageId == QLatin1String("c") || languageId == QLatin1String("cpp"))
        return {QStringLiteral("clangd --log=error")};
    if (languageId == QLatin1String("python"))
        return {QStringLiteral("basedpyright-langserver --stdio"),
                QStringLiteral("pyright-langserver --stdio"), QStringLiteral("pylsp"),
                QStringLiteral("jedi-language-server")};
    return {};
}

// The sandbox hides the home folder, so a server there has to be let in: the
// program itself, and all of a Python virtual environment.
QStringList pathsOfServer(const QString &executable)
{
    if (!executable.startsWith(QDir::homePath() + QLatin1Char('/')))
        return {};
    QStringList paths{executable};
    QDir environment = QFileInfo(QFileInfo(executable).canonicalFilePath()).dir();
    if (environment.cdUp() && environment.exists(QStringLiteral("pyvenv.cfg")))
        paths.append(environment.path());
    return paths;
}

} // namespace

LspServers::Choice LspServers::choice(const QString &languageId)
{
    const QSettings settings;
    return {settings.value(key(languageId, "enabled"), true).toBool(),
            settings.value(key(languageId, "command")).toString().trimmed()};
}

void LspServers::setChoice(const QString &languageId, const Choice &choice)
{
    QSettings settings;
    // Defaults are not stored, so that they may change later.
    if (choice.enabled)
        settings.remove(key(languageId, "enabled"));
    else
        settings.setValue(key(languageId, "enabled"), false);
    if (choice.command.isEmpty())
        settings.remove(key(languageId, "command"));
    else
        settings.setValue(key(languageId, "command"), choice.command);
}

QStringList LspServers::readOnlyPaths()
{
    return QSettings().value(kReadOnlyPaths).toStringList();
}

void LspServers::setReadOnlyPaths(const QStringList &paths)
{
    if (paths.isEmpty())
        QSettings().remove(kReadOnlyPaths);
    else
        QSettings().setValue(kReadOnlyPaths, paths);
}

QVariantMap LspServers::storedSettings()
{
    QSettings settings;
    settings.beginGroup(kGroup);
    QVariantMap stored;
    const QStringList keys = settings.allKeys();
    for (const QString &name : keys)
        stored.insert(name, settings.value(name));
    return stored;
}

QString LspServers::knownCommand(const QString &languageId)
{
    const QStringList commands = knownCommands(languageId);
    for (const QString &command : commands) {
        if (!QStandardPaths::findExecutable(command.section(QLatin1Char(' '), 0, 0)).isEmpty())
            return command;
    }
    return {};
}

std::optional<LspServerConfig> LspServers::config(const QString &languageId,
                                                  const QString &projectRoot)
{
    const Choice chosen = choice(languageId);
    if (!chosen.enabled)
        return std::nullopt;
    LspServerConfig config;
    config.command = QProcess::splitCommand(chosen.command.isEmpty() ? knownCommand(languageId)
                                                                     : chosen.command);
    if (config.command.isEmpty())
        return std::nullopt;
    config.projectRoot = projectRoot;
    config.readOnlyPaths =
        pathsOfServer(QStandardPaths::findExecutable(config.command.first())) + readOnlyPaths();
    return config;
}
