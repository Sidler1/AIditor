#pragma once

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QThreadPool>

#include <functional>

#include "MemoryModes.h"
#include "MemoryStore.h"

class PluginHost;

// Connects the assistants to the memory: it answers their tool calls under the
// modes the user has chosen, and gives a run the notes it may see. Plugins only
// reach it through the memory handler of PluginHost, which cannot change a mode.
class MemoryService : public QObject {
    Q_OBJECT

public:
    // host must outlive this object or be destroyed together with it.
    MemoryService(PluginHost *host, const QString &dataDir, QObject *parent = nullptr);
    ~MemoryService() override;

    PluginHost *host() const
    {
        return m_host;
    }
    // For the user. Empty until load().
    MemoryStore &store()
    {
        return m_store;
    }
    // Reads the files, the first time only. Called when an assistant starts.
    void load();
    void setProjectRoot(const QString &root); // empty: no project
    const QString &projectRoot() const
    {
        return m_projectRoot;
    }

    // Adds the notes the assistant gets to see, and where it may suggest some.
    void fillPackage(const QString &pluginId, PackageInput &input) const;
    // A run was started with this package. Memory calls of other runs are refused.
    void beginRun(const QString &pluginId, const PackageInput &input);

    // The stored mode of any plugin, running or not.
    MemoryMode mode(const QString &pluginId, MemoryScope scope) const
    {
        return MemoryModes::stored(pluginId, scope, m_projectRoot);
    }
    // Only for a choice the user has made, and for Auto only after the warning.
    // Lower modes also apply to a running run, higher ones from the next run. done
    // gets false if the mode could not be set, such as Auto for a plugin whose files
    // cannot all be read.
    void setMode(const QString &pluginId, MemoryScope scope, MemoryMode mode,
                 const std::function<void(bool ok)> &done = {});
    // Whether the files of the plugin have changed since the user chose Auto. Reads
    // them on another thread.
    void checkAuto(const QString &pluginId, MemoryScope scope,
                   const std::function<void(bool changed)> &done);

    // For the assistant panel.
    qsizetype suggestionCount() const;
    bool savesWithoutAsking(const QString &pluginId) const;

signals:
    // The notes or a mode.
    void changed();

private:
    struct Run {
        QString plugin;
        QString conversation;
        QString model;
        bool mayPropose = false;
        MemoryMode userMode = MemoryMode::Off; // these two: when the run began
        MemoryMode projectMode = MemoryMode::Off;
    };

    MemoryPlugin pluginFor(const QString &id) const;
    void handleCall(const MemoryProposal &call, const MemoryStore::Answer &answer);
    void finishRun(const QString &runId, bool outsideContentSeen);
    // Runs work on another thread and done in this one.
    void inBackground(const std::function<bool()> &work, const std::function<void(bool)> &done);

    QPointer<PluginHost> m_host;
    MemoryStore m_store;
    bool m_loaded = false;
    QString m_projectRoot;
    QHash<QString, Run> m_runs;
    QSet<QString> m_outsideSeen; // conversations with content from outside the project
    QThreadPool m_pool;
};
