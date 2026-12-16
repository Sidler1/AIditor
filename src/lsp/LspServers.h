#pragma once

#include <QVariantMap>

#include <optional>

#include "LspClient.h"

// Which language server runs for a language (an id of LanguageRegistry). A
// language has a known server that is used if it is installed, unless the user
// switched the language off or chose another command. Only the settings of the
// user count, never a file of the project.
namespace LspServers {

struct Choice {
    bool enabled = true;
    QString command; // with arguments, quoted like in a shell; empty: the known server

    bool operator==(const Choice &) const = default;
};

Choice choice(const QString &languageId);
void setChoice(const QString &languageId, const Choice &choice);
// What servers may read besides the project and the system folders ("~" ok).
QStringList readOnlyPaths();
void setReadOnlyPaths(const QStringList &paths);
// Everything above as it is stored, to find out whether it has changed.
QVariantMap storedSettings();

// The first known server found in the PATH, or empty.
QString knownCommand(const QString &languageId);
// What to start for the language, or nullopt if it has no server.
std::optional<LspServerConfig> config(const QString &languageId, const QString &projectRoot);

} // namespace LspServers
