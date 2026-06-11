#pragma once

#include <QHash>
#include <QList>
#include <QObject>

#include "PluginManifest.h"

class QWidget;
class HostServices;
class PluginProcess;

// Discovers plugins, manages their lifecycle, and answers their JSON-RPC
// requests subject to manifest permissions the user approved.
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

    // Prompts the user to approve manifest permissions on first start.
    // A successful start marks the plugin enabled (persisted); stopPlugin
    // marks it disabled. startEnabledPlugins restores the set on launch.
    bool startPlugin(const QString &id, QWidget *dialogParent);
    void stopPlugin(const QString &id);
    void startEnabledPlugins(QWidget *dialogParent);

    // Tells every running plugin the project folder changed (a
    // "host.projectChanged" notification) and records the new root on each
    // PluginProcess. Sandbox mounts are fixed at start, so a plugin may still
    // need a restart to *access* the new folder — but it must at least know.
    void notifyProjectChanged(const QString &projectRoot);

signals:
    void pluginStarted(PluginProcess *plugin);
    void pluginStopped(PluginProcess *plugin);

private:
    void handleRequest(PluginProcess *plugin, const QJsonObject &message);
    bool ensurePermissions(const PluginManifest &manifest, QWidget *dialogParent);
    static QString describePermission(const QString &permission);

    HostServices *m_services;
    QList<PluginManifest> m_manifests;
    QHash<QString, PluginProcess *> m_running;
};
