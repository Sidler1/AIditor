#include "PluginHost.h"

#include "HostServices.h"
#include "PluginProcess.h"
#include "PluginSandbox.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonObject>
#include <QMessageBox>
#include <QSet>

#include <utility>
#include <QSettings>
#include <QStandardPaths>

PluginHost::PluginHost(HostServices *services, QObject *parent)
    : QObject(parent)
    , m_services(services)
{}

PluginHost::~PluginHost()
{
    // stop() waits on the process, which delivers QProcess::finished
    // synchronously and would run the stopped-lambda that removes the entry
    // from m_running mid-iteration; detach the plugins first.
    const QHash<QString, PluginProcess *> running = std::exchange(m_running, {});
    for (PluginProcess *plugin : running) {
        plugin->disconnect(this);
        plugin->stop();
    }
}

QString PluginHost::installRoot()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) +
           QStringLiteral("/AIditor/plugins");
}

const PluginManifest *PluginHost::manifestById(const QString &id) const
{
    const auto it = std::find_if(m_manifests.cbegin(), m_manifests.cend(),
                                 [&id](const PluginManifest &m) { return m.id == id; });
    return it == m_manifests.cend() ? nullptr : &*it;
}

QStringList PluginHost::searchPaths()
{
    QStringList dirs;
    dirs << installRoot();
    const QString appDir = QCoreApplication::applicationDirPath();
    dirs << appDir + QStringLiteral("/plugins");
    // Covers running from a build directory inside the source tree.
    dirs << QDir::cleanPath(appDir + QStringLiteral("/../plugins"));
    dirs << QDir::currentPath() + QStringLiteral("/plugins");
    const QStringList extra =
        qEnvironmentVariable("AIDITOR_PLUGIN_PATH").split(QLatin1Char(':'), Qt::SkipEmptyParts);
    dirs << extra;
    dirs.removeDuplicates();
    return dirs;
}

void PluginHost::discoverPlugins()
{
    m_manifests.clear();
    QSet<QString> seen;
    for (const QString &dirPath : searchPaths()) {
        const QDir dir(dirPath);
        const QFileInfoList entries = dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QFileInfo &entry : entries) {
            const QString manifestPath = entry.absoluteFilePath() + QStringLiteral("/plugin.json");
            if (!QFile::exists(manifestPath))
                continue;
            const PluginManifest manifest = PluginManifest::fromFile(manifestPath);
            if (!manifest.isValid()) {
                qWarning("Ignoring invalid plugin manifest: %s", qPrintable(manifestPath));
                continue;
            }
            if (seen.contains(manifest.id))
                continue;
            seen.insert(manifest.id);
            m_manifests.append(manifest);
        }
    }
}

bool PluginHost::startPlugin(const QString &id, QWidget *dialogParent)
{
    if (m_running.contains(id))
        return true;
    const PluginManifest *manifest = manifestById(id);
    if (!manifest)
        return false;
    if (!ensurePermissions(*manifest, dialogParent))
        return false;

    auto *plugin = new PluginProcess(*manifest, this);
    const QString projectRoot = m_services ? m_services->projectRootPath() : QString();
    plugin->setProjectRoot(projectRoot);
    if (PluginSandbox::available()) {
        plugin->setLaunchCommand(
            PluginSandbox::wrap(*manifest, projectRoot, PluginSandbox::userExtraPaths()));
    } else {
        qWarning("bwrap not found: plugin %s runs without filesystem sandboxing", qPrintable(id));
    }
    connect(plugin, &PluginProcess::requestReceived, this,
            [this, plugin](const QJsonObject &message) { handleRequest(plugin, message); });
    connect(plugin, &PluginProcess::started, plugin, [plugin] {
        plugin->sendNotification(
            QStringLiteral("host.initialize"),
            QJsonObject{{QStringLiteral("hostVersion"), QCoreApplication::applicationVersion()},
                        {QStringLiteral("projectRoot"), plugin->projectRoot()},
                        {QStringLiteral("permissions"),
                         QJsonValue::fromVariant(plugin->manifest().permissions)}});
    });
    connect(plugin, &PluginProcess::stopped, this, [this, plugin] {
        m_running.remove(plugin->manifest().id);
        emit pluginStopped(plugin);
        plugin->deleteLater();
    });

    m_running.insert(id, plugin);
    plugin->start();
    QSettings().setValue(QStringLiteral("plugins/%1/enabled").arg(id), true);
    emit pluginStarted(plugin);
    return true;
}

void PluginHost::stopPlugin(const QString &id)
{
    QSettings().setValue(QStringLiteral("plugins/%1/enabled").arg(id), false);
    if (PluginProcess *plugin = m_running.value(id))
        plugin->stop(); // cleanup happens in the stopped() handler
}

void PluginHost::startEnabledPlugins(QWidget *dialogParent)
{
    QSettings settings;
    for (const PluginManifest &manifest : std::as_const(m_manifests)) {
        if (settings.value(QStringLiteral("plugins/%1/enabled").arg(manifest.id)).toBool())
            startPlugin(manifest.id, dialogParent);
    }
}

void PluginHost::notifyProjectChanged(const QString &projectRoot)
{
    for (PluginProcess *plugin : std::as_const(m_running)) {
        plugin->setProjectRoot(projectRoot);
        plugin->sendNotification(
            QStringLiteral("host.projectChanged"),
            QJsonObject{{QStringLiteral("projectRoot"), projectRoot}});
    }
}

bool PluginHost::ensurePermissions(const PluginManifest &manifest, QWidget *dialogParent)
{
    // Everything the user is asked to approve, as one stable signature; a
    // manifest change (new permission, path, or network) re-prompts.
    QStringList grants = manifest.permissions;
    for (const QString &path : manifest.sandboxPaths)
        grants << QStringLiteral("path:") + path;
    if (manifest.network)
        grants << QStringLiteral("network");
    if (grants.isEmpty())
        return true;

    QSettings settings;
    const QString key = QStringLiteral("plugins/%1/approvedPermissions").arg(manifest.id);
    const QStringList approved = settings.value(key).toStringList();
    const bool allApproved =
        std::all_of(grants.cbegin(), grants.cend(),
                    [&approved](const QString &grant) { return approved.contains(grant); });
    if (allApproved)
        return true;

    QStringList lines;
    for (const QString &permission : manifest.permissions)
        lines << QStringLiteral("•  ") + describePermission(permission);
    for (const QString &entry : manifest.sandboxPaths) {
        bool readOnly = false;
        const QString path = PluginSandbox::expandPath(entry, &readOnly);
        lines << tr("•  Access %1 (%2)").arg(path, readOnly ? tr("read-only") : tr("read/write"));
    }
    if (manifest.network)
        lines << tr("•  Access the network");

    const QString sandboxNote =
        PluginSandbox::available()
            ? tr("The plugin runs sandboxed: besides the items above it can only "
                 "access the open project folder and a private /tmp.")
            : tr("WARNING: bubblewrap (bwrap) is not installed — the plugin will "
                 "run WITHOUT filesystem sandboxing.");

    const auto choice = QMessageBox::question(
        dialogParent, tr("Enable %1?").arg(manifest.name),
        tr("The plugin \"%1\" (%2) requests:\n\n%3\n\n%4\n\nAllow and start the plugin?")
            .arg(manifest.name, manifest.version, lines.join(QLatin1Char('\n')), sandboxNote),
        QMessageBox::Yes | QMessageBox::Cancel);
    if (choice != QMessageBox::Yes)
        return false;

    settings.setValue(key, grants);
    return true;
}

QString PluginHost::describePermission(const QString &permission)
{
    if (permission == QLatin1String("editor.read")) {
        return tr("Read the active file, its path, and the selection "
                  "(contents may be sent to external services)");
    }
    if (permission == QLatin1String("editor.write"))
        return tr("Insert and modify text in the active editor");
    if (permission == QLatin1String("ui"))
        return tr("Show messages in the status bar");
    return permission;
}

void PluginHost::handleRequest(PluginProcess *plugin, const QJsonObject &message)
{
    const QString method = message.value(QStringLiteral("method")).toString();
    const QJsonValue id = message.value(QStringLiteral("id"));
    const QJsonObject params = message.value(QStringLiteral("params")).toObject();

    static const QHash<QString, QString> requiredPermission = {
        {QStringLiteral("editor.activeFile"), QStringLiteral("editor.read")},
        {QStringLiteral("editor.insert"), QStringLiteral("editor.write")},
        {QStringLiteral("ui.message"), QStringLiteral("ui")},
    };

    if (!requiredPermission.contains(method)) {
        plugin->respondError(id, -32601, QStringLiteral("unknown method '%1'").arg(method));
        return;
    }
    const QString permission = requiredPermission.value(method);
    if (!plugin->manifest().permissions.contains(permission)) {
        plugin->respondError(id, -32001,
                             QStringLiteral("permission '%1' not granted").arg(permission));
        return;
    }
    if (!m_services) {
        plugin->respondError(id, -32002, QStringLiteral("host services unavailable"));
        return;
    }

    if (method == QLatin1String("editor.activeFile")) {
        plugin->respond(id, QJsonObject{
                                {QStringLiteral("path"), m_services->activeFilePath()},
                                {QStringLiteral("text"), m_services->activeFileText()},
                                {QStringLiteral("selection"), m_services->selectedText()},
                            });
    } else if (method == QLatin1String("editor.insert")) {
        m_services->insertAtCursor(params.value(QStringLiteral("text")).toString());
        plugin->respond(id, QJsonObject{{QStringLiteral("ok"), true}});
    } else if (method == QLatin1String("ui.message")) {
        m_services->showMessage(params.value(QStringLiteral("text")).toString());
        plugin->respond(id, QJsonObject{{QStringLiteral("ok"), true}});
    }
}
