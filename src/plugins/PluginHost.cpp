#include "PluginHost.h"

#include "HostServices.h"
#include "PluginProcess.h"
#include "PluginSandbox.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonObject>
#include <QMessageBox>
#include <QMetaMethod>
#include <QSet>

#include <utility>
#include <QSettings>
#include <QStandardPaths>

namespace {

// From docs/design/ai-actions-and-memory.md §2.9, §4.5 and §4.6.
constexpr qsizetype kMaxCallsPerRun = 100;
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
        endRunsOf(plugin->manifest().id);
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
        endRunsOf(plugin->manifest().id); // a run belongs to the project it began in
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
    if (permission == QLatin1String("assistant.context")) {
        return tr("Receive your prompt and the attached files, and read project files "
                  "(contents may be sent to external services)");
    }
    if (permission == QLatin1String("assistant.edit"))
        return tr("Suggest changes to project files");
    if (permission == QLatin1String("assistant.memory"))
        return tr("Use notes from the memory, if you switch it on");
    return permission;
}

bool PluginHost::beginRun(const QString &pluginId, const QString &runId, const QStringList &tools)
{
    const PluginProcess *plugin = m_running.value(pluginId);
    if (!plugin || runId.isEmpty() || m_runs.contains(runId))
        return false;
    Run run;
    run.pluginId = pluginId;
    run.projectRoot = plugin->projectRoot();
    run.tools = tools;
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

    PluginProcess *plugin = m_running.value(run.pluginId);
    if (!plugin)
        return;
    for (const ToolCall &call : run.calls) {
        for (const QJsonValue &id : call.waiting)
            plugin->respondError(id, kRunUnknown, QStringLiteral("the run has ended"));
    }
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
    if (!plugin->manifest().permissions.contains(permission)) {
        plugin->respondError(id, kPermissionMissing,
                             QStringLiteral("permission '%1' not granted").arg(permission));
        return;
    }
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
    if (run->calls.size() >= kMaxCallsPerRun) {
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
    ToolResult result = outcome.result;
    if (outcome.edit)
        result = deliverEdit(runId, *outcome.edit);
    else if (outcome.memory)
        result = deliverMemory(runId, *outcome.memory);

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

ToolResult PluginHost::deliverEdit(const QString &runId, EditProposal proposal)
{
    static const QMetaMethod signal = QMetaMethod::fromSignal(&PluginHost::editProposed);
    if (!isSignalConnected(signal)) {
        return ToolResult::error(QStringLiteral("not_allowed"),
                                 QStringLiteral("Changes cannot be reviewed at the moment."));
    }

    Run &run = m_runs[runId];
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
    emit editProposed(proposal);
    return ToolResult::success(
        QStringLiteral("suggested"),
        QStringLiteral("Suggested. The user will review the change to %1.").arg(proposal.path));
}

ToolResult PluginHost::deliverMemory(const QString &runId, MemoryProposal proposal)
{
    if (!m_memoryHandler)
        return ToolResult::error(QStringLiteral("memory_off"),
                                 QStringLiteral("The memory is switched off."));
    const Run &run = m_runs[runId];
    proposal.pluginId = run.pluginId;
    proposal.runId = runId;
    proposal.outsideContentSeen = run.outsideContentSeen;
    return m_memoryHandler(proposal);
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
