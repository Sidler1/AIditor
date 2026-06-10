#pragma once

#include <QString>
#include <QStringList>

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
    QStringList permissions;  // e.g. "editor.read", "editor.write", "ui"
    QStringList sandboxPaths; // extra paths ("~" ok, ":ro" suffix = read-only)
    bool network = false;     // sandbox grants network access

    bool isValid() const
    {
        return hasSafeId() && !name.isEmpty() && !command.isEmpty();
    }
    // The id becomes a directory name under the install root, so it must be a
    // single safe path segment — no separators, no "."/".." traversal.
    bool hasSafeId() const;

    static PluginManifest fromFile(const QString &manifestPath);
};
