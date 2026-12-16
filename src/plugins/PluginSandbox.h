#pragma once

#include <QProcessEnvironment>
#include <QStringList>

struct PluginManifest;

// Wraps plugin commands in a bubblewrap (bwrap) sandbox. Default visibility:
// system dirs read-only, a private /tmp, an empty home, the plugin directory
// read-only, and the open project folder read/write. Anything else must come
// from the manifest's "paths" (":ro" suffix = read-only) or the user's
// additional paths in settings; network only if the manifest asks for it
// (a host list does not limit the connection yet).
class PluginSandbox {
public:
    static bool available();

    // Full launch argv (starting with bwrap). projectRoot may be empty.
    static QStringList wrap(const PluginManifest &manifest, const QString &projectRoot,
                            const QStringList &extraPaths);

    // What a child process gets of the host's environment. Not all of it: a shell
    // that exported secrets (API keys, tokens) would leak them to the child. This
    // also covers a start without bwrap, and wrap() has no --clearenv.
    static QProcessEnvironment environment();

    // Expands a leading "~" and strips a ":ro" suffix (reported via readOnly).
    static QString expandPath(QString path, bool *readOnly = nullptr);

    // User-configured paths granted to all plugins (settings).
    static QStringList userExtraPaths();
    static void setUserExtraPaths(const QStringList &paths);
};
