#include "TemplateStore.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QLockFile>
#include <QSaveFile>
#include <QStandardPaths>

namespace {

const QString kFormat = QStringLiteral("aiditor-actions");
constexpr int kFormatVersion = 1;
constexpr int kLockTimeoutMs = 1000;
const QString kActions = QStringLiteral("actions");

// Not derived from anything inside the project, which could name a foreign one.
QString projectKey(const QString &canonicalRoot)
{
    const QByteArray hash =
        QCryptographicHash::hash(canonicalRoot.toUtf8(), QCryptographicHash::Sha256);
    return QString::fromLatin1(hash.toHex().first(32));
}

ActionProblems fileProblem(const QString &path, const QString &message)
{
    return {{QString(), QStringLiteral("%1: %2").arg(path, message)}};
}

} // namespace

TemplateStore::TemplateStore(const QString &configDir, const QString &projectRoot)
    : m_projectRoot(projectRoot.isEmpty() ? QString() : QFileInfo(projectRoot).canonicalFilePath())
{
    m_global.path = configDir + QStringLiteral("/actions.json");
    if (!m_projectRoot.isEmpty()) {
        m_project.path =
            QStringLiteral("%1/projects/%2/actions.json").arg(configDir, projectKey(m_projectRoot));
    }
    reload();
}

QString TemplateStore::defaultConfigDir()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) +
           QStringLiteral("/AIditor");
}

std::expected<QJsonObject, QString> TemplateStore::parse(const QByteArray &bytes)
{
    QJsonParseError parseError;
    const QJsonDocument json = QJsonDocument::fromJson(bytes, &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        return std::unexpected(QStringLiteral("is not valid JSON (%1 at byte %2)")
                                   .arg(parseError.errorString())
                                   .arg(parseError.offset));
    }
    const QJsonObject root = json.object();
    if (root.value(QStringLiteral("format")).toString() != kFormat)
        return std::unexpected(QStringLiteral("is not a file with actions"));
    const QJsonValue version = root.value(QStringLiteral("formatVersion"));
    if (version.toDouble() > kFormatVersion)
        return std::unexpected(QStringLiteral("was written by a newer version of AIditor"));
    if (version.toInteger() != kFormatVersion)
        return std::unexpected(QStringLiteral("has no valid formatVersion"));
    if (!root.value(kActions).isObject())
        return std::unexpected(QStringLiteral("has no object \"actions\""));
    return root;
}

QJsonObject TemplateStore::document(const QJsonObject &actions)
{
    return {{QStringLiteral("format"), kFormat},
            {QStringLiteral("formatVersion"), kFormatVersion},
            {kActions, actions}};
}

void TemplateStore::reload()
{
    for (File *file : {&m_global, &m_project}) {
        file->error.clear();
        file->document = {};
        QFile source(file->path);
        if (file->path.isEmpty() || !source.exists())
            continue;
        if (!source.open(QIODevice::ReadOnly)) {
            file->error = QStringLiteral("cannot be read: %1").arg(source.errorString());
            continue;
        }
        if (auto parsed = parse(source.readAll()))
            file->document = *parsed;
        else
            file->error = parsed.error();
    }
}

const TemplateStore::File &TemplateStore::file(ActionLayer layer) const
{
    return layer == ActionLayer::Global ? m_global : m_project;
}

TemplateStore::File &TemplateStore::file(ActionLayer layer)
{
    return layer == ActionLayer::Global ? m_global : m_project;
}

QString TemplateStore::path(ActionLayer layer) const
{
    return file(layer).path;
}

QString TemplateStore::error(ActionLayer layer) const
{
    return file(layer).error;
}

QJsonObject TemplateStore::actions(ActionLayer layer) const
{
    return file(layer).document.value(kActions).toObject();
}

ActionProblems TemplateStore::update(ActionLayer layer, const Change &change)
{
    const QString path = file(layer).path;
    if (path.isEmpty())
        return {{QString(), QStringLiteral("No project is open.")}};
    if (!QDir().mkpath(QFileInfo(path).path()))
        return fileProblem(path, QStringLiteral("the folder cannot be created"));
    QLockFile lock(path + QStringLiteral(".lock"));
    if (!lock.tryLock(kLockTimeoutMs))
        return fileProblem(path, QStringLiteral("is locked by another window"));

    reload();
    File &target = file(layer);
    if (!target.error.isEmpty())
        return fileProblem(path, target.error);
    const QJsonObject before = actions(layer);
    QJsonObject after = before;
    const ActionProblems problems = change(after);
    if (!problems.isEmpty() || after == before)
        return problems;

    QJsonObject changed = target.document.isEmpty() ? document(after) : target.document;
    changed.insert(kActions, after);
    if (layer == ActionLayer::Project) {
        // Only tells a reader of the file which project it belongs to.
        changed.insert(QStringLiteral("project"),
                       QJsonObject{{QStringLiteral("root"), m_projectRoot},
                                   {QStringLiteral("name"), QFileInfo(m_projectRoot).fileName()}});
    }

    QSaveFile output(path);
    if (!output.open(QIODevice::WriteOnly) ||
        !output.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner) ||
        output.write(QJsonDocument(changed).toJson()) < 0 || !output.commit())
        return fileProblem(path, QStringLiteral("cannot be written: %1").arg(output.errorString()));
    target.document = changed;
    return {};
}
