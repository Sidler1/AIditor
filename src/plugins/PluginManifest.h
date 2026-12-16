#pragma once

#include <QString>
#include <QStringList>

#include <optional>

// Parsed plugin.json. A plugin is a directory containing a manifest and
// whatever its command needs; the command runs with the plugin directory
// as working directory and speaks ndjson JSON-RPC on stdin/stdout.
struct PluginManifest {
    QString id;
    QString name;
    QString version;
    QString description;
    QString directory;        // absolute path to the plugin directory
    QStringList command;      // argv; argv[0] is resolved via PATH
    QStringList capabilities; // e.g. "assistant"
    QStringList permissions;  // only names from knownPermissions()
    QStringList sandboxPaths; // extra paths ("~" ok, ":ro" suffix = read-only)
    // Network right (docs/features/plugin-permissions.md). At most one is set.
    QStringList networkHosts; // "name:port", e.g. "api.example.org:443"
    bool allHosts = false;    // the explicit form "network": true
    // The "assistant" object: the plugin gets finished packages (assistant.run).
    // Without it an assistant only gets the typed text (assistant.prompt).
    struct AssistantProtocol {
        bool readsProject = false; // "workspace": "read"; otherwise it is not mounted
        bool tools = false;        // can carry tool calls
        // Only what the plugin says about itself. AIditor shows it and is more
        // careful, but gives no right for it.
        bool ownTools = false;  // its vendor's tools may read outside content
        bool ownMemory = false; // its vendor keeps notes AIditor does not control
    };
    std::optional<AssistantProtocol> assistant;
    QString error;            // why fromFile refused the manifest

    bool isValid() const
    {
        return error.isEmpty() && hasSafeId() && !name.isEmpty() && !command.isEmpty();
    }
    bool usesNetwork() const
    {
        return allHosts || !networkHosts.isEmpty();
    }
    // Every right the plugin asks for, one stable entry each. The user confirms
    // exactly these, and they are what the settings remember.
    QStringList grants() const;
    // The id becomes a directory name under the install root, so it must be a
    // single safe path segment — no separators, no "."/".." traversal.
    bool hasSafeId() const;

    static const QStringList &knownPermissions();

    // A manifest with an unknown or malformed right is invalid as a whole: a
    // right is never dropped silently, nor read as something wider.
    static PluginManifest fromFile(const QString &manifestPath);
};
