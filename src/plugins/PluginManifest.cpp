#include "PluginManifest.h"

#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

bool PluginManifest::hasSafeId() const
{
    // One path segment of [A-Za-z0-9._-], but not "." or ".." — keeps the id
    // from escaping the install root when used as a directory name.
    static const QRegularExpression re(QStringLiteral("\\A[A-Za-z0-9._-]+\\z"));
    return re.match(id).hasMatch() && id != QLatin1String(".")
           && id != QLatin1String("..");
}

namespace {

QStringList toStringList(const QJsonValue &value)
{
    QStringList list;
    for (const QJsonValue &entry : value.toArray()) {
        if (entry.isString())
            list.append(entry.toString());
    }
    return list;
}

} // namespace

PluginManifest PluginManifest::fromFile(const QString &manifestPath)
{
    PluginManifest manifest;

    QFile file(manifestPath);
    if (!file.open(QIODevice::ReadOnly))
        return manifest;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    if (!doc.isObject())
        return manifest;
    const QJsonObject obj = doc.object();

    manifest.id = obj.value(QStringLiteral("id")).toString();
    manifest.name = obj.value(QStringLiteral("name")).toString();
    manifest.version = obj.value(QStringLiteral("version")).toString();
    manifest.description = obj.value(QStringLiteral("description")).toString();
    manifest.directory = QFileInfo(manifestPath).absolutePath();
    manifest.command = toStringList(obj.value(QStringLiteral("command")));
    manifest.capabilities = toStringList(obj.value(QStringLiteral("capabilities")));
    manifest.permissions = toStringList(obj.value(QStringLiteral("permissions")));
    manifest.sandboxPaths = toStringList(obj.value(QStringLiteral("paths")));
    manifest.network = obj.value(QStringLiteral("network")).toBool();
    return manifest;
}
