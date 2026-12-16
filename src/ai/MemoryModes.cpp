#include "MemoryModes.h"

#include "TemplateStore.h"

#include <QCryptographicHash>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QTimeZone>

#include <algorithm>
#include <filesystem>
#include <system_error>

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

QByteArray hashOf(const QString &path)
{
    QFile file(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    return file.open(QIODevice::ReadOnly) && hash.addData(&file) ? hash.result().toHex()
                                                                 : QByteArray();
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
    const QString root = QFileInfo(folder).canonicalFilePath();
    if (root.isEmpty())
        return {};

    // No field can contain the null character that ends it.
    QList<QByteArray> lines;
    const auto add = [&lines](const char *kind, const QByteArray &path, const QByteArray &size,
                              const QByteArray &content) {
        lines.append(path + '\0' + kind + '\0' + size + '\0' + content + '\0');
    };
    QDirIterator files(root, QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot,
                       QDirIterator::Subdirectories);
    while (files.hasNext()) {
        const QFileInfo file = files.nextFileInfo();
        const QByteArray path = QFile::encodeName(file.filePath().mid(root.size() + 1));
        if (file.isSymLink()) {
            std::error_code error;
            const std::filesystem::path target =
                std::filesystem::read_symlink(file.filesystemFilePath(), error);
            if (error || !file.canonicalFilePath().startsWith(root + QLatin1Char('/')))
                return {};
            add("link", path, {}, QByteArray::fromStdString(target.string()));
        } else if (file.isFile()) {
            const QByteArray hash = hashOf(file.filePath());
            if (hash.isEmpty())
                return {};
            add("file", path, QByteArray::number(file.size()), hash);
        } else if (!file.isDir()) {
            return {}; // such as a pipe
        }
    }
    std::sort(lines.begin(), lines.end());
    return QString::fromLatin1(
        QCryptographicHash::hash(lines.join(), QCryptographicHash::Sha256).toHex());
}
