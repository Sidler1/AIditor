#include "PluginManifest.h"

#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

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
