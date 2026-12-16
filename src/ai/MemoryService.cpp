#include "MemoryService.h"

#include "TemplateStore.h"
#include "plugins/PluginHost.h"
#include "plugins/PluginProcess.h"

#include <QFileInfo>

#include <algorithm>
#include <utility>

MemoryService::MemoryService(PluginHost *host, const QString &dataDir, QObject *parent)
    : QObject(parent)
    , m_host(host)
    , m_store(dataDir)
{
    m_pool.setMaxThreadCount(1);
    connect(&m_store, &MemoryStore::updated, this, &MemoryService::changed);
    connect(host, &PluginHost::runEnded, this, &MemoryService::finishRun);
    connect(host, &PluginHost::pluginStarted, this, [this](const PluginProcess *plugin) {
        if (plugin->manifest().assistant)
            load();
        emit changed();
    });
    connect(host, &PluginHost::pluginStopped, this, &MemoryService::changed);
    host->setMemoryHandler(
        [this](const MemoryProposal &call, const PluginHost::MemoryAnswer &answer) {
            handleCall(call, answer);
        });
}

MemoryService::~MemoryService()
{
    if (m_host)
        m_host->setMemoryHandler({});
    m_pool.waitForDone(); // the worker posts its results to this object
}

void MemoryService::load()
{
    if (!std::exchange(m_loaded, true))
        m_store.openProject(m_projectRoot);
}

void MemoryService::setProjectRoot(const QString &root)
{
    m_projectRoot = root;
    if (m_loaded)
        m_store.openProject(root);
    emit changed(); // the modes are others
}

MemoryPlugin MemoryService::pluginFor(const QString &id) const
{
    const PluginProcess *plugin = m_host->runningPlugin(id);
    if (!plugin)
        return {.id = id, .folder = {}};
    return {.id = id,
            .folder = plugin->manifest().directory,
            .sandboxed = m_host->isSandboxed(id),
            .allowed = m_host->runRights(id).memory};
}

void MemoryService::fillPackage(const QString &pluginId, PackageInput &input) const
{
    input.notes.clear();
    input.omittedNotes = 0;
    input.memoryScopes.clear();
    const MemoryPlugin plugin = pluginFor(pluginId);
    const MemorySnapshot &files = m_store.snapshot();
    QList<const MemoryDocument *> documents;
    const auto add = [&](MemoryScope scope, const MemoryFile &file) {
        if (MemoryModes::allowed(plugin, scope, m_projectRoot) == MemoryMode::Off ||
            !file.error.isEmpty() || file.needsConfirmation)
            return;
        input.memoryScopes.append(MemoryNames::of(scope));
        documents.append(&file.document);
    };
    if (files.project) {
        // It may still be the one of the project before.
        const QString key = TemplateStore::projectKey(QFileInfo(m_projectRoot).canonicalFilePath());
        if (QFileInfo(files.project->path).completeBaseName() == key)
            add(MemoryScope::Project, *files.project);
    }
    add(MemoryScope::User, files.user);
    const MemoryChoice choice = MemoryPolicy::choose(documents);
    input.notes = choice.notes;
    input.omittedNotes = choice.omitted;
}

void MemoryService::beginRun(const QString &pluginId, const PackageInput &input)
{
    const MemoryPlugin plugin = pluginFor(pluginId);
    m_runs.insert(
        input.run,
        {.plugin = pluginId,
         .conversation = input.conversation,
         .model = input.model,
         .mayPropose = input.action.memory == Action::MemoryRight::Propose,
         .userMode = MemoryModes::allowed(plugin, MemoryScope::User, m_projectRoot),
         .projectMode = MemoryModes::allowed(plugin, MemoryScope::Project, m_projectRoot)});
}

void MemoryService::handleCall(const MemoryProposal &call, const MemoryStore::Answer &answer)
{
    const auto run = m_runs.constFind(call.runId);
    if (run == m_runs.cend() || run->plugin != call.pluginId) {
        answer(ToolResult::error(QStringLiteral("memory_off"),
                                 QStringLiteral("The memory is switched off.")));
        return;
    }
    const PluginProcess *process = m_host->runningPlugin(call.pluginId);
    const bool ownTools =
        process && process->manifest().assistant && process->manifest().assistant->ownTools;
    const OutsideContent outside = m_outsideSeen.contains(run->conversation) ? OutsideContent::Yes
                                   : ownTools ? OutsideContent::Unknown
                                              : OutsideContent::No;
    m_store.assistantCall(
        call,
        [run = *run, outside, plugin = pluginFor(call.pluginId), root = m_projectRoot] {
            const auto now = [&](MemoryScope scope, MemoryMode atStart) {
                return std::min(atStart, MemoryModes::effective(plugin, scope, root));
            };
            return MemoryRun{.conversation = run.conversation,
                             .model = run.model,
                             .mayPropose = run.mayPropose,
                             .userMode = now(MemoryScope::User, run.userMode),
                             .projectMode = now(MemoryScope::Project, run.projectMode),
                             .outside = outside,
                             .outsideSources = {}};
        },
        answer);
}

void MemoryService::finishRun(const QString &runId, bool outsideContentSeen)
{
    const auto run = m_runs.constFind(runId);
    if (run == m_runs.cend())
        return;
    if (outsideContentSeen)
        m_outsideSeen.insert(run->conversation);
    m_runs.erase(run);
    m_store.finishRun(runId);
    m_store.refresh(); // for the next run: another window may have changed the notes
}

void MemoryService::setMode(const QString &pluginId, MemoryScope scope, MemoryMode mode,
                            const std::function<void(bool ok)> &done)
{
    const auto finish = [this, done](bool ok) {
        emit changed();
        if (done)
            done(ok);
    };
    if (mode != MemoryMode::Auto) {
        finish(MemoryModes::store(pluginId, scope, m_projectRoot, mode));
        return;
    }
    const PluginManifest *manifest = m_host->manifestById(pluginId);
    const QString folder = manifest ? manifest->directory : QString();
    inBackground(
        [pluginId, scope, root = m_projectRoot, folder] {
            return MemoryModes::store(pluginId, scope, root, MemoryMode::Auto,
                                      MemoryModes::fingerprint(folder));
        },
        finish);
}

void MemoryService::checkAuto(const QString &pluginId, MemoryScope scope,
                              const std::function<void(bool changed)> &done)
{
    const PluginManifest *manifest = m_host->manifestById(pluginId);
    const MemoryPlugin plugin{.id = pluginId,
                              .folder = manifest ? manifest->directory : QString(),
                              .sandboxed = true,
                              .allowed = true};
    inBackground(
        [plugin, scope, root = m_projectRoot] {
            return MemoryModes::stored(plugin.id, scope, root) == MemoryMode::Auto &&
                   MemoryModes::effective(plugin, scope, root) != MemoryMode::Auto;
        },
        done);
}

void MemoryService::inBackground(const std::function<bool()> &work,
                                 const std::function<void(bool)> &done)
{
    m_pool.start([this, work, done] {
        const bool result = work();
        QMetaObject::invokeMethod(this, [done, result] { done(result); }, Qt::QueuedConnection);
    });
}

qsizetype MemoryService::suggestionCount() const
{
    const MemorySnapshot &files = m_store.snapshot();
    return files.user.document.suggestions.size() +
           (files.project ? files.project->document.suggestions.size() : 0);
}

bool MemoryService::savesWithoutAsking(const QString &pluginId) const
{
    const MemoryPlugin plugin = pluginFor(pluginId);
    return MemoryModes::allowed(plugin, MemoryScope::User, m_projectRoot) == MemoryMode::Auto ||
           MemoryModes::allowed(plugin, MemoryScope::Project, m_projectRoot) == MemoryMode::Auto;
}
