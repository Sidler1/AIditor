#include "PluginHost.h"

#include "HostServices.h"
#include "PathConfinement.h"
#include "PermissionDialog.h"
#include "PluginProcess.h"
#include "PluginSandbox.h"
#include "core/Fingerprint.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonObject>
#include <QMetaMethod>
#include <QSet>
#include <QTimer>

#include <utility>
#include <QSettings>
#include <QStandardPaths>

namespace {

// From docs/design/ai-actions-and-memory.md §2.9, §4.5 and §4.6.
constexpr qsizetype kMaxEditedFilesPerRun = 20;
constexpr qint64 kMaxNewTextPerRun = 1024 * 1024;
constexpr qsizetype kMaxLabel = 200;

constexpr int kInvalidParams = -32602;
constexpr int kPermissionMissing = -32001;
constexpr int kRunUnknown = -32010;
constexpr int kToolNotOffered = -32011;

void respondToolResult(PluginProcess *plugin, const QJsonValue &id, const ToolResult &result)
{
    plugin->respond(id, QJsonObject{{QStringLiteral("ok"), result.ok},
                                    {QStringLiteral("code"), result.code},
                                    {QStringLiteral("text"), result.text}});
}

// What the user allowed for a plugin. Each field is a settings key of its own, so a
// new field can be added and older records stay readable.
struct Approval {
    bool stored = false; // any entry exists
    QStringList rights;
    bool withoutSandbox = false; // given while bwrap was missing
    QString folder;              // canonical; empty in records from before it was stored
    QString fingerprint;         // of the folder; empty if it could not be made
};

QString approvalKey(const QString &pluginId, QLatin1StringView name)
{
    return QStringLiteral("plugins/%1/").arg(pluginId) + name;
}

constexpr QLatin1StringView kRightsKey("approvedPermissions");
constexpr QLatin1StringView kWithoutSandboxKey("approvedWithoutSandbox");
constexpr QLatin1StringView kFolderKey("approvedFolder");
constexpr QLatin1StringView kFingerprintKey("approvedFingerprint");
constexpr QLatin1StringView kEnabledKey("enabled");
// Kept on uninstall, like the notes: they belong to the user, not to the code.
constexpr QLatin1StringView kMemoryGroup("memory");

Approval readApproval(const QString &pluginId)
{
    const QSettings settings;
    Approval approval;
    for (const QLatin1StringView key : {kRightsKey, kWithoutSandboxKey, kFolderKey})
        approval.stored = approval.stored || settings.contains(approvalKey(pluginId, key));
    approval.rights = settings.value(approvalKey(pluginId, kRightsKey)).toStringList();
    // An older record has no entry and was given with a sandbox.
    approval.withoutSandbox = settings.value(approvalKey(pluginId, kWithoutSandboxKey)).toBool();
    approval.folder = settings.value(approvalKey(pluginId, kFolderKey)).toString();
    approval.fingerprint = settings.value(approvalKey(pluginId, kFingerprintKey)).toString();
    return approval;
}

void writeApproval(const QString &pluginId, const Approval &approval)
{
    QSettings settings;
    settings.setValue(approvalKey(pluginId, kRightsKey), approval.rights);
    settings.setValue(approvalKey(pluginId, kWithoutSandboxKey), approval.withoutSandbox);
    settings.setValue(approvalKey(pluginId, kFolderKey), approval.folder);
    settings.setValue(approvalKey(pluginId, kFingerprintKey), approval.fingerprint);
}

QString folderOf(const PluginManifest &manifest)
{
    return QFileInfo(manifest.directory).canonicalFilePath();
}

// Files that Python writes next to the code when it runs do not count.
QString fingerprintOf(const QString &folder)
{
    return folder.isEmpty() ? QString()
                            : Fingerprint::ofFolder(folder, Fingerprint::generatedNames());
}

} // namespace

PluginHost::PluginHost(HostServices *services, QObject *parent)
    : QObject(parent)
    , m_services(services)
{
    m_toolPool.setMaxThreadCount(1);
}

PluginHost::~PluginHost()
{
    const QStringList runs = m_runs.keys();
    for (const QString &runId : runs)
        endRun(runId);
    m_toolPool.waitForDone(); // the worker posts its results to this object

    // Deleted here and not as children: that waits for the processes and fails
    // open requests, whose handlers use this object. All are stopped first, so
    // that they end at the same time.
    const QHash<QString, PluginProcess *> running = std::exchange(m_running, {});
    for (PluginProcess *plugin : running) {
        plugin->disconnect(this);
        plugin->stop();
    }
    qDeleteAll(running);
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
                qWarning("Ignoring invalid plugin manifest %s: %s", qPrintable(manifestPath),
                         qPrintable(manifest.error.isEmpty()
                                        ? QStringLiteral("needs a safe id, a name and a command")
                                        : manifest.error));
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
    if (m_uninstalling.contains(id))
        return false;
    if (const PluginProcess *plugin = m_running.value(id)) {
        if (plugin->isStopping())
            m_startAfterStop.insert(id, dialogParent);
        return true;
    }
    const PluginManifest *found = manifestById(id);
    if (!found)
        return false;
    // A copy: what starts must be what the user saw, even if the plugins are
    // read again while the dialog is open.
    const PluginManifest manifest = *found;
    if (PluginSandbox::containsAppFolders(manifest.directory)) {
        // It would see the settings and the memory, whatever the sandbox hides.
        if (m_services) {
            m_services->showMessage(
                tr("%1 cannot start: its folder contains the data of AIditor.").arg(manifest.name));
        }
        return false;
    }
    // Asked once, so that the plugin starts as the dialog said.
    const bool sandboxed = PluginSandbox::available();
    const std::optional<QStringList> confirmed = confirmedRights(manifest, sandboxed, dialogParent);
    if (!confirmed)
        return false;

    auto *plugin = new PluginProcess(manifest, this);
    plugin->setProjectRoot(projectRoot());
    if (sandboxed) {
        PluginSandbox::createAppFolders();
        const QString error = plugin->useSandbox(PluginSandbox::userExtraPaths());
        if (!error.isEmpty()) {
            // Never with the open network or without the sandbox instead.
            qWarning("[plugin %s] %s", qPrintable(id), qPrintable(error));
            if (m_services)
                m_services->showMessage(tr("%1 cannot start: %2").arg(manifest.name, error));
            delete plugin;
            return false;
        }
        m_sandboxed.insert(plugin);
    } else {
        qWarning("bwrap not found: plugin %s runs without filesystem sandboxing", qPrintable(id));
    }
    m_confirmed.insert(plugin, *confirmed);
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
        m_confirmed.remove(plugin);
        m_sandboxed.remove(plugin);
        endRunsOf(plugin->manifest().id);
        emit pluginStopped(plugin);
        plugin->deleteLater();
        // Later, since it may open a dialog, and the old process is still emitting.
        QTimer::singleShot(0, this, [this, id = plugin->manifest().id] {
            if (m_startAfterStop.contains(id))
                startPlugin(id, m_startAfterStop.take(id));
        });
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
    m_startAfterStop.remove(id);
    if (PluginProcess *plugin = m_running.value(id)) {
        endRunsOf(id); // now, since the process may take a moment to end
        plugin->stop(); // cleanup happens in the stopped() handler
    }
}

void PluginHost::startEnabledPlugins(QWidget *dialogParent)
{
    QSettings settings;
    for (const PluginManifest &manifest : std::as_const(m_manifests)) {
        if (settings.value(QStringLiteral("plugins/%1/enabled").arg(manifest.id)).toBool())
            startPlugin(manifest.id, dialogParent);
    }
}

void PluginHost::restartForProject(QWidget *dialogParent)
{
    for (PluginProcess *plugin : std::as_const(m_running)) {
        const QString id = plugin->manifest().id;
        endRunsOf(id); // a run belongs to the project it began in
        // One that is stopping reads the folder when it starts again, if it does.
        if (plugin->isStopping() || plugin->projectRoot() == projectRoot())
            continue;
        m_startAfterStop.insert(id, dialogParent);
        plugin->stop();
    }
}

QString PluginHost::projectRoot() const
{
    return m_services ? m_services->projectRootPath() : QString();
}

void PluginHost::storeApproval(const PluginManifest &manifest, bool sandboxed)
{
    const QString folder = folderOf(manifest);
    writeApproval(manifest.id, {.stored = true,
                                .rights = manifest.grants(),
                                .withoutSandbox = !sandboxed,
                                .folder = folder,
                                .fingerprint = fingerprintOf(folder)});
}

QStringList PluginHost::approvedRightsText(const QString &id)
{
    QStringList lines;
    for (const QString &grant : readApproval(id).rights)
        lines << PermissionDialog::describeGrant(grant);
    return lines;
}

bool PluginHost::hasApproval(const QString &id)
{
    return readApproval(id).stored;
}

void PluginHost::revokeApproval(const QString &id)
{
    if (PluginProcess *plugin = m_running.value(id))
        m_confirmed.insert(plugin, {}); // nothing more while it ends
    stopPlugin(id);
    QSettings settings;
    for (const QLatin1StringView key :
         {kRightsKey, kWithoutSandboxKey, kFolderKey, kFingerprintKey, kEnabledKey})
        settings.remove(approvalKey(id, key));
}

QString PluginHost::removableFolder(const QString &id, QString *error) const
{
    const PluginManifest *manifest = manifestById(id);
    if (!manifest) {
        *error = tr("The plugin %1 is not installed.").arg(id);
        return {};
    }
    const QString root = QFileInfo(installRoot()).canonicalFilePath();
    const QFileInfo folder(manifest->directory);
    const QString canonical = folder.canonicalFilePath();
    // Deleting through a link would delete where it leads.
    if (root.isEmpty() || folder.isSymLink() || canonical.isEmpty() || canonical == root ||
        QFileInfo(canonical).path() != root) {
        *error = tr("%1 was not installed by AIditor and is not removed: %2")
                     .arg(manifest->name, manifest->directory);
        return {};
    }
    return canonical;
}

bool PluginHost::isRemovable(const QString &id) const
{
    QString error;
    return !removableFolder(id, &error).isEmpty();
}

void PluginHost::uninstall(const QString &id, UninstallHandler onDone)
{
    QString error;
    if (m_uninstalling.contains(id))
        error = tr("The plugin %1 is already being removed.").arg(id);
    else
        removableFolder(id, &error);
    if (!error.isEmpty()) {
        onDone(error);
        return;
    }
    PluginProcess *plugin = m_running.value(id);
    if (!plugin) {
        removePlugin(id, onDone);
        return;
    }
    m_uninstalling.insert(id);
    m_confirmed.insert(plugin, {}); // nothing more while it ends
    // After the handler of startPlugin, which has let go of the process by then.
    connect(plugin, &PluginProcess::stopped, this, [this, id, onDone = std::move(onDone)] {
        m_uninstalling.remove(id);
        removePlugin(id, onDone);
    });
    stopPlugin(id); // kills the process if it does not end in time
}

void PluginHost::removePlugin(const QString &id, const UninstallHandler &onDone)
{
    QString error;
    // Checked again: the folder may have changed while the plugin was ending.
    const QString folder = removableFolder(id, &error);
    if (folder.isEmpty()) {
        onDone(error);
        return;
    }
    // Before the files: a plugin that is left over must be confirmed again.
    QSettings settings;
    settings.beginGroup(QStringLiteral("plugins/") + id);
    for (const QString &key : settings.childKeys())
        settings.remove(key);
    for (const QString &group : settings.childGroups()) {
        if (group != kMemoryGroup)
            settings.remove(group);
    }
    settings.endGroup();

    // Does not follow links in the folder.
    const bool removed = QDir(folder).removeRecursively();
    discoverPlugins();
    onDone(removed ? QString() : tr("Not all files in %1 could be deleted.").arg(folder));
}

QString PluginHost::changeSinceApproval(const QString &approvedFolder,
                                        const QString &approvedFingerprint, const QString &folder,
                                        const QString &fingerprint)
{
    if (approvedFolder.isEmpty())
        return tr("This approval is from an older version of AIditor, which did not record the "
                  "code of the plugin.");
    if (approvedFolder != folder)
        return tr("The plugin was found in another folder: %1").arg(folder);
    if (fingerprint.isEmpty())
        return tr("The code of this plugin cannot be checked, for example because a link leads "
                  "out of its folder. AIditor asks at every start.");
    if (fingerprint != approvedFingerprint)
        return tr("The code of this plugin has changed.");
    return {};
}

std::optional<QStringList> PluginHost::confirmedRights(const PluginManifest &manifest,
                                                       bool sandboxed, QWidget *dialogParent)
{
    const QStringList grants = manifest.grants();
    // In a sandbox a plugin without rights gains nothing from an approval.
    if (grants.isEmpty() && sandboxed)
        return grants;

    const Approval approval = readApproval(manifest.id);
    const bool allApproved =
        std::all_of(grants.cbegin(), grants.cend(),
                    [&approval](const QString &grant) { return approval.rights.contains(grant); });
    // Without a sandbox the plugin can reach everything, so only an approval given with
    // that warning counts.
    const bool warned = approval.withoutSandbox;
    // An approval counts only for the code it was given for. Read at each start, so
    // that a change made while AIditor runs counts too, and before the dialog, so
    // that a change during it asks next time.
    const QString folder = folderOf(manifest);
    const QString fingerprint = fingerprintOf(folder);
    const QString change =
        approval.stored
            ? changeSinceApproval(approval.folder, approval.fingerprint, folder, fingerprint)
            : QString();
    if (allApproved && (sandboxed || warned) && change.isEmpty())
        return grants;

    // If only the sandbox or the code is new, no right is: ask as on a first start.
    PermissionDialog dialog(manifest, allApproved ? QStringList() : approval.rights, sandboxed,
                            change, dialogParent);
    if (dialog.exec() != QDialog::Accepted)
        return std::nullopt;
    writeApproval(manifest.id, {.stored = true,
                                .rights = grants,
                                .withoutSandbox = !sandboxed,
                                .folder = folder,
                                .fingerprint = fingerprint});
    return grants;
}

bool PluginHost::checkRight(PluginProcess *plugin, const QJsonValue &id,
                            const QString &permission) const
{
    if (m_confirmed.value(plugin).contains(permission))
        return true;
    plugin->respondError(id, kPermissionMissing,
                         QStringLiteral("permission '%1' not granted").arg(permission));
    return false;
}

RunRights PluginHost::runRights(const QString &pluginId) const
{
    const PluginProcess *plugin = m_running.value(pluginId);
    if (!plugin || !plugin->manifest().assistant)
        return {};
    const QStringList confirmed = m_confirmed.value(plugin);
    return {.tools = plugin->manifest().assistant->tools,
            .edit = confirmed.contains(QLatin1String("assistant.edit")),
            .memory = confirmed.contains(QLatin1String("assistant.memory"))};
}

std::optional<qint64> PluginHost::startRun(const QString &pluginId, const RunPackage &package,
                                           RunHandler onFinished)
{
    PluginProcess *plugin = m_running.value(pluginId);
    if (!plugin || !plugin->isRunning() || !plugin->manifest().assistant ||
        !m_confirmed.value(plugin).contains(QLatin1String("assistant.context")) ||
        !beginRun(pluginId, package.run, package.tools, package.editFile))
        return std::nullopt;
    return plugin->sendRequest(
        QStringLiteral("assistant.run"), package.params,
        [this, runId = package.run, onFinished = std::move(onFinished)](const QJsonValue &result,
                                                                        const QJsonObject &error) {
            const auto run = m_runs.find(runId);
            if (run != m_runs.end() &&
                result[QStringLiteral("outsideContent")][QStringLiteral("seen")].toBool())
                run->outsideContentSeen = true;
            endRun(runId);
            if (onFinished)
                onFinished(result, error);
        });
}

void PluginHost::cancelRun(const QString &pluginId, const QString &runId)
{
    endRun(runId);
    if (PluginProcess *plugin = m_running.value(pluginId)) {
        plugin->sendNotification(QStringLiteral("assistant.cancel"),
                                 QJsonObject{{QStringLiteral("run"), runId}});
    }
}

bool PluginHost::beginRun(const QString &pluginId, const QString &runId, const QStringList &tools,
                          const std::optional<QString> &editFile)
{
    const PluginProcess *plugin = m_running.value(pluginId);
    if (!plugin || runId.isEmpty() || m_runs.contains(runId))
        return false;
    Run run;
    run.pluginId = pluginId;
    run.projectRoot = plugin->projectRoot();
    run.tools = tools;
    if (editFile)
        run.editFile = PathConfinement::resolve(run.projectRoot, *editFile).value_or(QString());
    m_runs.insert(runId, run);
    return true;
}

void PluginHost::endRun(const QString &runId)
{
    const auto it = m_runs.constFind(runId);
    if (it == m_runs.cend())
        return;
    const Run run = *it;
    m_runs.erase(it);
    *run.ended = true;

    if (PluginProcess *plugin = m_running.value(run.pluginId)) {
        for (const ToolCall &call : run.calls) {
            for (const QJsonValue &id : call.waiting)
                plugin->respondError(id, kRunUnknown, QStringLiteral("the run has ended"));
        }
    }
    emit runEnded(runId, run.outsideContentSeen);
}

void PluginHost::endRunsOf(const QString &pluginId)
{
    const QStringList runs = m_runs.keys();
    for (const QString &runId : runs) {
        if (m_runs.value(runId).pluginId == pluginId)
            endRun(runId);
    }
}

void PluginHost::handleToolCall(PluginProcess *plugin, const QJsonValue &id,
                                const QJsonObject &params)
{
    const QString runId = params.value(QStringLiteral("run")).toString();
    const QString callId = params.value(QStringLiteral("call")).toString();
    const QString tool = params.value(QStringLiteral("name")).toString();
    const QJsonValue arguments = params.value(QStringLiteral("arguments"));
    const QJsonValue outside = params.value(QStringLiteral("outsideContent"));
    if (runId.isEmpty() || callId.isEmpty() || callId.size() > kMaxLabel || tool.isEmpty() ||
        !arguments.isObject() ||
        (!outside.isUndefined() && !outside[QStringLiteral("seen")].isBool())) {
        plugin->respondError(id, kInvalidParams,
                             QStringLiteral("expected run, call, name and arguments"));
        return;
    }

    const auto run = m_runs.find(runId);
    if (run == m_runs.end() || run->pluginId != plugin->manifest().id) {
        plugin->respondError(id, kRunUnknown, QStringLiteral("unknown or finished run"));
        return;
    }
    const QString permission = AssistantTools::requiredPermission(tool);
    if (permission.isEmpty() || !run->tools.contains(tool)) {
        plugin->respondError(id, kToolNotOffered,
                             QStringLiteral("tool '%1' is not offered").arg(tool.left(kMaxLabel)));
        return;
    }
    if (!checkRight(plugin, id, permission))
        return;
    // Never goes back to false within a run (§3.7).
    if (outside[QStringLiteral("seen")].toBool())
        run->outsideContentSeen = true;

    const auto known = run->calls.find(callId);
    if (known != run->calls.end()) { // a repeated call does nothing twice
        if (known->result)
            respondToolResult(plugin, id, *known->result);
        else
            known->waiting.append(id);
        return;
    }
    if (run->calls.size() >= RunPackage::kMaxToolCalls) {
        respondToolResult(plugin, id,
                          ToolResult::error(QStringLiteral("limit_reached"),
                                            QStringLiteral("No more tool calls in this run.")));
        return;
    }
    run->calls.insert(callId, ToolCall{std::nullopt, {id}});

    // Everything that touches a file happens in the worker, the rest here.
    m_toolPool.start([this, runId, callId, tool, projectRoot = run->projectRoot,
                      arguments = arguments.toObject(), ended = run->ended] {
        if (*ended)
            return;
        const ToolOutcome outcome = AssistantTools::run(projectRoot, tool, arguments, *ended);
        QMetaObject::invokeMethod(
            this,
            [this, runId, callId, outcome, ended] {
                if (!*ended)
                    finishToolCall(runId, callId, outcome);
            },
            Qt::QueuedConnection);
    });
}

void PluginHost::finishToolCall(const QString &runId, const QString &callId,
                                const ToolOutcome &outcome)
{
    if (outcome.memory) {
        deliverMemory(runId, callId, *outcome.memory);
        return;
    }
    std::optional<ToolResult> result = outcome.result;
    if (outcome.edit)
        result = deliverEdit(runId, callId, *outcome.edit);
    if (result)
        answerToolCall(runId, callId, *result);
}

void PluginHost::answerToolCall(const QString &runId, const QString &callId,
                                const ToolResult &result)
{
    // The receiver may have ended the run, which has answered the call already.
    const auto run = m_runs.find(runId);
    if (run == m_runs.end())
        return;
    ToolCall &call = run->calls[callId];
    call.result = result;
    const QList<QJsonValue> waiting = std::exchange(call.waiting, {});
    PluginProcess *plugin = m_running.value(run->pluginId);
    for (const QJsonValue &id : waiting) {
        if (plugin)
            respondToolResult(plugin, id, result);
    }
}

std::optional<ToolResult> PluginHost::deliverEdit(const QString &runId, const QString &callId,
                                                  EditProposal proposal)
{
    static const QMetaMethod signal = QMetaMethod::fromSignal(&PluginHost::editProposed);
    if (!isSignalConnected(signal)) {
        return ToolResult::error(QStringLiteral("not_allowed"),
                                 QStringLiteral("Changes cannot be reviewed at the moment."));
    }

    Run &run = m_runs[runId];
    if (run.editFile && proposal.absolutePath != *run.editFile) {
        return ToolResult::error(
            QStringLiteral("edit_out_of_scope"),
            QStringLiteral("This task may only change the file it was started for."));
    }
    qint64 bytes = proposal.content ? proposal.content->toUtf8().size() : 0;
    for (const TextEdit &edit : std::as_const(proposal.edits))
        bytes += edit.newText.toUtf8().size();
    const bool newFile = !run.editedFiles.contains(proposal.path);
    if ((newFile && run.editedFiles.size() >= kMaxEditedFilesPerRun) ||
        run.newTextBytes + bytes > kMaxNewTextPerRun) {
        return ToolResult::error(
            QStringLiteral("limit_reached"),
            QStringLiteral("A run can change at most 20 files and add at most 1 MiB of text."));
    }
    run.editedFiles.insert(proposal.path);
    run.newTextBytes += bytes;

    proposal.pluginId = run.pluginId;
    proposal.runId = runId;
    m_editAnswer = [this, runId, callId, ended = run.ended](const ToolResult &result) {
        if (!*ended) // also true once this object is gone
            answerToolCall(runId, callId, result);
    };
    emit editProposed(proposal);
    if (!std::exchange(m_editAnswer, {}))
        return std::nullopt;
    return ToolResult::suggested(proposal.path);
}

void PluginHost::deliverMemory(const QString &runId, const QString &callId,
                               MemoryProposal proposal)
{
    const Run &run = m_runs[runId];
    const MemoryAnswer answer = [this, runId, callId, ended = run.ended](const ToolResult &result) {
        if (!*ended) // also true once this object is gone
            answerToolCall(runId, callId, result);
    };
    if (!m_memoryHandler) {
        answer(ToolResult::error(QStringLiteral("memory_off"),
                                 QStringLiteral("The memory is switched off.")));
        return;
    }
    proposal.pluginId = run.pluginId;
    proposal.runId = runId;
    proposal.outsideContentSeen = run.outsideContentSeen;
    m_memoryHandler(proposal, answer);
}

void PluginHost::handleRequest(PluginProcess *plugin, const QJsonObject &message)
{
    const QString method = message.value(QStringLiteral("method")).toString();
    const QJsonValue id = message.value(QStringLiteral("id"));
    const QJsonObject params = message.value(QStringLiteral("params")).toObject();

    if (method == QLatin1String("assistant.toolCall")) { // the permission depends on the tool
        handleToolCall(plugin, id, params);
        return;
    }

    static const QHash<QString, QString> requiredPermission = {
        {QStringLiteral("editor.activeFile"), QStringLiteral("editor.read")},
        {QStringLiteral("editor.insert"), QStringLiteral("editor.write")},
        {QStringLiteral("ui.message"), QStringLiteral("ui")},
    };

    if (!requiredPermission.contains(method)) {
        plugin->respondError(id, -32601, QStringLiteral("unknown method '%1'").arg(method));
        return;
    }
    if (!checkRight(plugin, id, requiredPermission.value(method)))
        return;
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
