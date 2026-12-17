#include "PluginManifest.h"

#include "PluginSandbox.h"

#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

#include <utility>

bool PluginManifest::hasSafeId() const
{
    // One path segment of [A-Za-z0-9._-], but not "." or ".." — keeps the id
    // from escaping the install root when used as a directory name.
    static const QRegularExpression re(QStringLiteral("\\A[A-Za-z0-9._-]+\\z"));
    return re.match(id).hasMatch() && id != QLatin1String(".") && id != QLatin1String("..");
}

const QStringList &PluginManifest::knownPermissions()
{
    static const QStringList known{
        QStringLiteral("editor.read"),
        QStringLiteral("editor.write"),
        QStringLiteral("ui"),
        QStringLiteral("assistant.context"),
        QStringLiteral("assistant.edit"),
        QStringLiteral("assistant.memory"),
    };
    return known;
}

QStringList PluginManifest::grants() const
{
    QStringList grants = permissions;
    if (assistant && assistant->readsProject)
        grants << QStringLiteral("workspace:read");
    for (const QString &path : sandboxPaths)
        grants << QStringLiteral("path:") + path;
    for (const QString &host : networkHosts)
        grants << QStringLiteral("network:") + host;
    if (allHosts)
        grants << QStringLiteral("network");
    return grants;
}

namespace {

constexpr qsizetype kMaxHosts = 20;

QStringList toStringList(const QJsonValue &value)
{
    QStringList list;
    for (const QJsonValue &entry : value.toArray()) {
        if (entry.isString())
            list.append(entry.toString());
    }
    return list;
}

// For rights: a missing list is empty, but a malformed one is an error.
bool readRights(const QJsonValue &value, QStringList *list)
{
    if (value.isUndefined())
        return true;
    if (!value.isArray())
        return false;
    for (const QJsonValue &entry : value.toArray()) {
        if (entry.toString().isEmpty())
            return false;
        list->append(entry.toString());
    }
    list->removeDuplicates();
    return true;
}

// "name" or "name:port" as "name:port"; empty if it is not a full host name in
// lower case. The last label starts with a letter, as every top-level domain
// does. That rules out IP addresses in all notations (127.0.0.1, 127.1, 0x7f.1).
QString normalizedHost(const QString &entry)
{
    static const QRegularExpression re(
        QStringLiteral("\\A((?:[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?\\.)+"
                       "[a-z](?:[a-z0-9-]{0,61}[a-z0-9])?)(?::([1-9][0-9]{0,4}))?\\z"));
    const QRegularExpressionMatch match = re.match(entry);
    const int port = match.hasCaptured(2) ? match.captured(2).toInt() : 443;
    if (!match.hasMatch() || match.captured(1).size() > 253 || port > 65535)
        return {};
    return match.captured(1) + QLatin1Char(':') + QString::number(port);
}

// Reads "network" into the manifest and returns what is wrong with it, if anything.
QString readNetwork(const QJsonValue &value, PluginManifest *manifest)
{
    if (value.isUndefined())
        return {};
    if (value.isBool()) {
        manifest->allHosts = value.toBool();
        return {};
    }
    if (!value.isObject())
        return QStringLiteral("network must be true, false or an object with hosts");

    const QJsonObject network = value.toObject();
    for (const QString &key : network.keys()) {
        if (key != QLatin1String("hosts") && key != QLatin1String("userHosts"))
            return QStringLiteral("unknown key '%1' in network").arg(key);
    }
    // Lets the user add hosts in the settings. There is no setting for it yet,
    // so it gives the plugin nothing and only allows an empty list.
    const QJsonValue userHosts = network.value(QStringLiteral("userHosts"));
    if (!userHosts.isUndefined() && !userHosts.isBool())
        return QStringLiteral("network.userHosts must be true or false");

    QStringList entries;
    if (!readRights(network.value(QStringLiteral("hosts")), &entries))
        return QStringLiteral("network.hosts must be a list of host names");
    if (entries.size() > kMaxHosts || (entries.isEmpty() && !userHosts.toBool()))
        return QStringLiteral("network.hosts must name 1 to %1 hosts").arg(kMaxHosts);
    for (const QString &entry : std::as_const(entries)) {
        const QString host = normalizedHost(entry);
        if (host.isEmpty()) {
            return QStringLiteral("'%1' in network.hosts is not a full host name in lower case "
                                  "(wildcards and IP addresses are not allowed)")
                .arg(entry);
        }
        manifest->networkHosts.append(host);
    }
    manifest->networkHosts.removeDuplicates();
    return {};
}

// Reads "assistant" into the manifest and returns what is wrong with it, if anything.
QString readAssistant(const QJsonValue &value, PluginManifest *manifest)
{
    if (value.isUndefined())
        return {};
    if (value[QStringLiteral("protocol")].toInt() != 1)
        return QStringLiteral("assistant.protocol must be 1");
    const QJsonValue workspace = value[QStringLiteral("workspace")];
    const QJsonValue tools = value[QStringLiteral("tools")];
    const bool readsProject = workspace.toString() == QLatin1String("read");
    if (!workspace.isUndefined() && !readsProject && workspace.toString() != QLatin1String("none"))
        return QStringLiteral("assistant.workspace must be \"read\" or \"none\"");
    if (!tools.isUndefined() && !tools.isBool())
        return QStringLiteral("assistant.tools must be true or false");
    // Anything unexpected counts as yes, which is the careful reading.
    const QJsonValue ownTools = value[QStringLiteral("ownTools")];
    const QJsonValue ownMemory = value[QStringLiteral("ownMemory")];
    manifest->assistant = {.readsProject = readsProject,
                           .tools = tools.toBool(),
                           .ownTools = !ownTools.isUndefined() &&
                                       (!ownTools.isArray() || !ownTools.toArray().isEmpty()),
                           .ownMemory = !ownMemory.isUndefined() && ownMemory.toBool(true)};
    return {};
}

// Reads all rights into the manifest and returns what is wrong, if anything.
QString readAllRights(const QJsonObject &obj, PluginManifest *manifest)
{
    if (!readRights(obj.value(QStringLiteral("permissions")), &manifest->permissions))
        return QStringLiteral("permissions must be a list of names");
    for (const QString &permission : std::as_const(manifest->permissions)) {
        if (!PluginManifest::knownPermissions().contains(permission))
            return QStringLiteral("unknown permission '%1'").arg(permission);
    }
    if (!readRights(obj.value(QStringLiteral("paths")), &manifest->sandboxPaths))
        return QStringLiteral("paths must be a list of paths");
    for (const QString &path : std::as_const(manifest->sandboxPaths)) {
        const QString problem = PluginSandbox::pathProblem(path);
        if (!problem.isEmpty())
            return problem;
    }
    const QString networkError = readNetwork(obj.value(QStringLiteral("network")), manifest);
    if (!networkError.isEmpty())
        return networkError;

    const QString assistantError = readAssistant(obj.value(QStringLiteral("assistant")), manifest);
    if (!assistantError.isEmpty())
        return assistantError;
    // Plugins of the assistant protocol get the context the user chose and only
    // suggest edits; these rights would lead around both.
    if (manifest->assistant) {
        if (manifest->permissions.contains(QLatin1String("editor.read")) ||
            manifest->permissions.contains(QLatin1String("editor.write")))
            return QStringLiteral("editor.read and editor.write are not allowed with assistant");
        if (manifest->allHosts)
            return QStringLiteral("network must name its hosts with assistant");
    }
    return {};
}

} // namespace

PluginManifest PluginManifest::fromFile(const QString &manifestPath)
{
    PluginManifest manifest;

    QFile file(manifestPath);
    if (!file.open(QIODevice::ReadOnly)) {
        manifest.error = QStringLiteral("cannot be read");
        return manifest;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    if (!doc.isObject()) {
        manifest.error = QStringLiteral("not a JSON object");
        return manifest;
    }
    const QJsonObject obj = doc.object();

    manifest.id = obj.value(QStringLiteral("id")).toString();
    manifest.name = obj.value(QStringLiteral("name")).toString();
    manifest.version = obj.value(QStringLiteral("version")).toString();
    manifest.description = obj.value(QStringLiteral("description")).toString();
    manifest.directory = QFileInfo(manifestPath).absolutePath();
    manifest.command = toStringList(obj.value(QStringLiteral("command")));
    manifest.capabilities = toStringList(obj.value(QStringLiteral("capabilities")));
    manifest.error = readAllRights(obj, &manifest);
    return manifest;
}
