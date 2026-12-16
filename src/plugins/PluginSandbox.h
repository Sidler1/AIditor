#pragma once

#include <QProcessEnvironment>
#include <QStringList>

struct PluginManifest;

// Wraps plugin commands in a bubblewrap (bwrap) sandbox. Default visibility:
// system dirs read-only, a private /tmp, an empty home, the plugin directory
// read-only, and the open project folder read/write. Anything else must come
// from the manifest's "paths" (":ro" suffix = read-only) or the user's
// additional paths in settings, and never shows the app's own data and settings.
// No sandbox has the network of the host. A plugin with a network right reaches the
// socket of its NetworkProxy, through aiditor-netbridge and the proxy variables.
class PluginSandbox {
public:
    static bool available();

    // Full launch argv (starting with bwrap). projectRoot may be empty. Without the
    // socket of a proxy the plugin has no network, whatever its manifest says.
    static QStringList wrap(const PluginManifest &manifest, const QString &projectRoot,
                            const QStringList &extraPaths, const QString &proxySocket = {});

    // The folders of the app with the memory, the modes and the confirmed rights.
    // wrap() hides them from every plugin, whatever is mounted around them. They
    // must exist for that, or a plugin could create them in a granted folder.
    static void createAppFolders();
    // Whether a plugin in this folder would carry one of them into its sandbox.
    static bool containsAppFolders(const QString &path);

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
