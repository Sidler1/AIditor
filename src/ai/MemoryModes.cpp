#include "MemoryModes.h"

#include "TemplateStore.h"
#include "core/Fingerprint.h"

#include <QFileInfo>
#include <QSettings>
#include <QTimeZone>

namespace {

const QString kMode = QStringLiteral("/mode");
const QString kConfirmedAt = QStringLiteral("/autoConfirmedAt");
const QString kFingerprint = QStringLiteral("/autoFingerprint");

QString nameOf(MemoryMode mode)
{
    switch (mode) {
    case MemoryMode::Off:
        break;
    case MemoryMode::Ask:
        return QStringLiteral("ask");
    case MemoryMode::Auto:
        return QStringLiteral("auto");
    }
    return QStringLiteral("off");
}

// Where the settings of one mode are; empty without a project.
QString groupOf(const QString &pluginId, MemoryScope scope, const QString &projectRoot)
{
    const QString memory = QStringLiteral("plugins/%1/memory").arg(pluginId);
    if (scope == MemoryScope::User)
        return memory + QStringLiteral("/user");
    const QString root =
        projectRoot.isEmpty() ? QString() : QFileInfo(projectRoot).canonicalFilePath();
    if (root.isEmpty())
        return {};
    return memory + QStringLiteral("/projects/") + TemplateStore::projectKey(root);
}

} // namespace

MemoryMode MemoryModes::stored(const QString &pluginId, MemoryScope scope,
                               const QString &projectRoot)
{
    const QString group = groupOf(pluginId, scope, projectRoot);
    if (group.isEmpty())
        return MemoryMode::Off;
    const QString name = QSettings().value(group + kMode).toString();
    for (const MemoryMode mode : {MemoryMode::Ask, MemoryMode::Auto}) {
        if (name == nameOf(mode))
            return mode;
    }
    return MemoryMode::Off; // also for a value nobody knows
}

bool MemoryModes::store(const QString &pluginId, MemoryScope scope, const QString &projectRoot,
                        MemoryMode mode, const QString &fingerprint)
{
    const QString group = groupOf(pluginId, scope, projectRoot);
    if (group.isEmpty() || (mode == MemoryMode::Auto && fingerprint.isEmpty()))
        return false;
    QSettings settings;
    if (mode == MemoryMode::Auto) {
        const QDateTime now =
            QDateTime::fromSecsSinceEpoch(QDateTime::currentSecsSinceEpoch(), QTimeZone::UTC);
        settings.setValue(group + kConfirmedAt, now.toString(Qt::ISODate));
        settings.setValue(group + kFingerprint, fingerprint);
    } else {
        settings.remove(group + kConfirmedAt);
        settings.remove(group + kFingerprint);
    }
    settings.setValue(group + kMode, nameOf(mode));
    return settings.status() == QSettings::NoError;
}

MemoryMode MemoryModes::allowed(const MemoryPlugin &plugin, MemoryScope scope,
                                const QString &projectRoot)
{
    return plugin.sandboxed && plugin.allowed ? stored(plugin.id, scope, projectRoot)
                                              : MemoryMode::Off;
}

MemoryMode MemoryModes::effective(const MemoryPlugin &plugin, MemoryScope scope,
                                  const QString &projectRoot)
{
    const MemoryMode mode = allowed(plugin, scope, projectRoot);
    if (mode != MemoryMode::Auto)
        return mode;
    const QSettings settings;
    const QString group = groupOf(plugin.id, scope, projectRoot);
    const QDateTime confirmedAt =
        QDateTime::fromString(settings.value(group + kConfirmedAt).toString(), Qt::ISODate);
    const QString confirmed = settings.value(group + kFingerprint).toString();
    return confirmedAt.isValid() && !confirmed.isEmpty() && confirmed == fingerprint(plugin.folder)
               ? MemoryMode::Auto
               : MemoryMode::Ask;
}

QString MemoryModes::fingerprint(const QString &folder)
{
    return Fingerprint::ofFolder(folder); // nothing ignored: every file counts
}
