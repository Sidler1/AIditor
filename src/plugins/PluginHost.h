#pragma once

#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QThreadPool>

#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <utility>

#include "AssistantTools.h"
#include "PluginManifest.h"
#include "ai/PackageBuilder.h"

class QWidget;
class HostServices;
class PluginProcess;

// Discovers plugins, manages their lifecycle, and answers their JSON-RPC
// requests subject to the rights the user confirmed. A plugin cannot change
// them: no method does, and a changed manifest is asked about again.
class PluginHost : public QObject {
    Q_OBJECT

public:
    explicit PluginHost(HostServices *services, QObject *parent = nullptr);
    ~PluginHost() override;

    static QStringList searchPaths();
    // Where "Install Plugin…" copies plugins to (first search path).
    static QString installRoot();
    void discoverPlugins();
    const PluginManifest *manifestById(const QString &id) const;

    const QList<PluginManifest> &available() const
    {
        return m_manifests;
    }
    QList<PluginProcess *> runningPlugins() const
    {
        return m_running.values();
    }
    PluginProcess *runningPlugin(const QString &id) const
    {
        return m_running.value(id);
    }

    // Asks the user to confirm the manifest's rights on the first start, whenever
    // it asks for more, if the sandbox is missing but was there when they
    // confirmed, and if the plugin's folder or the code in it is not the one they
    // confirmed (PermissionDialog). False if they decline.
    // A successful start marks the plugin enabled (persisted); stopPlugin
    // marks it disabled. startEnabledPlugins restores the set on launch.
    // stopPlugin does not wait: the plugin counts as running until pluginStopped.
    // If it is started before that, it starts after it.
    bool startPlugin(const QString &id, QWidget *dialogParent);
    void stopPlugin(const QString &id);
    void startEnabledPlugins(QWidget *dialogParent);
    // Stores that the user allowed all rights of the manifest, with or without a
    // sandbox, for the plugin's folder and the code now in it. Reads all its files.
    static void storeApproval(const PluginManifest &manifest, bool sandboxed);
    // The rights the user allowed, one line each in the words of the dialog. Empty
    // if there is no approval.
    static QStringList approvedRightsText(const QString &id);
    // Whether an approval is stored, also one of a plugin without rights.
    static bool hasApproval(const QString &id);
    // Stops the plugin and forgets the approval and that it was enabled, so that
    // the next start asks again. A plugin that is still stopping gets no right.
    void revokeApproval(const QString &id);

    // Whether uninstall may delete the plugin: its folder lies in installRoot(),
    // is not that folder itself and is no link.
    bool isRemovable(const QString &id) const;
    // Stops the plugin, waits until its process has ended (stop() kills it if it
    // takes too long), deletes its folder and its settings, but not its memory.
    // onDone gets an empty text on success or what went wrong, for the user; at
    // once if nothing runs. It is not called if the host is deleted first.
    using UninstallHandler = std::function<void(const QString &error)>;
    void uninstall(const QString &id, UninstallHandler onDone);

    // To be called when HostServices::projectRootPath() has changed. Ends all runs.
    // A sandbox keeps the folder it was started with, so the running plugins are
    // stopped and start again with the new one. They stay enabled.
    void restartForProject(QWidget *dialogParent);
    // During pluginStopped: whether the plugin was stopped only to start again.
    bool startsAgain(const QString &id) const
    {
        return m_startAfterStop.contains(id);
    }

    // What a running plugin can do in a run: its manifest, limited to what the
    // user confirmed.
    RunRights runRights(const QString &pluginId) const;
    // Whether the plugin runs in the sandbox, so that it cannot reach the files of
    // the app. False if it is not running.
    bool isSandboxed(const QString &pluginId) const
    {
        return m_sandboxed.contains(m_running.value(pluginId));
    }

    // Sends a package as "assistant.run" and offers its tools until the plugin
    // answers, stops or the run is cancelled. Returns the id of the request, which
    // "assistant.delta" names in "for"; nullopt if the plugin is not running, does
    // not take packages or may not receive context. onFinished gets the answer
    // once, with a non-empty error if it failed.
    using RunHandler = std::function<void(const QJsonValue &result, const QJsonObject &error)>;
    std::optional<qint64> startRun(const QString &pluginId, const RunPackage &package,
                                   RunHandler onFinished);
    // Ends the run at once and tells the plugin, which then answers the request
    // with the error "cancelled". Also works if another project has ended the run.
    void cancelRun(const QString &pluginId, const QString &runId);

    // assistant.toolCall (docs/design/ai-actions-and-memory.md §4.5) is the API
    // an assistant plugin reads the project and suggests changes with. It works
    // only between beginRun and endRun, only for the plugin of the run, and only
    // for the tools named here. False if the plugin is not running or the run id
    // is empty or in use. Stopping the plugin or changing the project ends its
    // runs; calls that are still open are then answered with an error. If editFile
    // is set, propose_edit is refused for every other file.
    bool beginRun(const QString &pluginId, const QString &runId, const QStringList &tools,
                  const std::optional<QString> &editFile = std::nullopt);
    void endRun(const QString &runId);

    // Decides about memory suggestions. Called in the UI thread, and answers for the
    // model in the UI thread, now or later; after the end of the run the answer does
    // nothing. The run does not wait for the user, so the answer must not either.
    // Without a handler every suggestion gets "memory_off".
    using MemoryAnswer = std::function<void(const ToolResult &result)>;
    using MemoryHandler =
        std::function<void(const MemoryProposal &proposal, const MemoryAnswer &answer)>;
    void setMemoryHandler(MemoryHandler handler)
    {
        m_memoryHandler = std::move(handler);
    }

    // For the receiver of editProposed, during the signal: takes over the answer
    // to the tool call, so that it can compare the change with the file first.
    // The call stays open until the returned function is called, in the UI
    // thread; after the end of the run that does nothing. If nobody takes it,
    // the plugin is told at once that the change was suggested.
    using EditAnswer = std::function<void(const ToolResult &result)>;
    EditAnswer takeEditAnswer()
    {
        return std::exchange(m_editAnswer, {});
    }

signals:
    // An assistant suggests a change. The host never applies it: the receiver
    // shows the review and writes only what the user accepts. While nobody is
    // connected, the plugin is told that the change was not suggested.
    void editProposed(const EditProposal &proposal);
    // outsideContentSeen: the plugin has reported content from outside the project,
    // such as a web page, with a call or with its answer.
    void runEnded(const QString &runId, bool outsideContentSeen);
    void pluginStarted(PluginProcess *plugin);
    void pluginStopped(PluginProcess *plugin);

private:
    struct ToolCall {
        std::optional<ToolResult> result; // empty while the call is being worked on
        QList<QJsonValue> waiting;        // ids of the requests to answer
    };
    struct Run {
        QString pluginId;
        QString projectRoot;
        QStringList tools;
        std::optional<QString> editFile; // canonical; empty if it cannot be changed
        QHash<QString, ToolCall> calls; // by the plugin's call id
        QSet<QString> editedFiles;
        qint64 newTextBytes = 0;
        bool outsideContentSeen = false;
        // Shared with the worker, which may outlive the run.
        std::shared_ptr<std::atomic_bool> ended = std::make_shared<std::atomic_bool>(false);
    };

    void handleRequest(PluginProcess *plugin, const QJsonObject &message);
    void handleToolCall(PluginProcess *plugin, const QJsonValue &id, const QJsonObject &params);
    void finishToolCall(const QString &runId, const QString &callId, const ToolOutcome &outcome);
    void answerToolCall(const QString &runId, const QString &callId, const ToolResult &result);
    // Nothing if the receiver has taken over the answer.
    std::optional<ToolResult> deliverEdit(const QString &runId, const QString &callId,
                                          EditProposal proposal);
    void deliverMemory(const QString &runId, const QString &callId, MemoryProposal proposal);
    void endRunsOf(const QString &pluginId);
    QString projectRoot() const;
    // The manifest's rights if the user confirmed all of them, now or earlier. The only
    // place that decides whether an earlier approval counts.
    static std::optional<QStringList> confirmedRights(const PluginManifest &manifest,
                                                      bool sandboxed, QWidget *dialogParent);
    // Why an earlier approval does not count for this folder and fingerprint; empty
    // if it does.
    static QString changeSinceApproval(const QString &approvedFolder,
                                       const QString &approvedFingerprint, const QString &folder,
                                       const QString &fingerprint);
    // The canonical folder of the plugin if uninstall may delete it, else empty
    // with the reason in *error.
    QString removableFolder(const QString &id, QString *error) const;
    void removePlugin(const QString &id, const UninstallHandler &onDone);
    // Answers the request with an error unless the user confirmed the right.
    bool checkRight(PluginProcess *plugin, const QJsonValue &id, const QString &permission) const;

    HostServices *m_services;
    QList<PluginManifest> m_manifests;
    QHash<QString, PluginProcess *> m_running;
    // Started again while still stopping, each with the parent for a dialog.
    QHash<QString, QPointer<QWidget>> m_startAfterStop;
    QSet<QString> m_uninstalling; // cannot start until it is gone
    // What the user confirmed when the plugin started. Requests are checked
    // against this and never against the manifest.
    QHash<const PluginProcess *, QStringList> m_confirmed;
    QSet<const PluginProcess *> m_sandboxed;
    QHash<QString, Run> m_runs;
    MemoryHandler m_memoryHandler;
    EditAnswer m_editAnswer; // only set while editProposed is emitted
    // One thread, so that calls are handled in the order they arrive.
    QThreadPool m_toolPool;
};
