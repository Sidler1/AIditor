#include "PluginSandbox.h"

#include "PluginManifest.h"
#include "ai/MemoryStore.h"
#include "ai/TemplateStore.h"
#include "editor/RecoveryStore.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>

#include <algorithm>
#include <utility>

namespace {
const QString kExtraPathsKey = QStringLiteral("sandbox/extraPaths");
const QString kBridgePort = QStringLiteral("3128"); // each sandbox has a loopback of its own

QString canonical(const QString &path)
{
    const QString resolved = QFileInfo(path).canonicalFilePath();
    return resolved.isEmpty() ? QDir::cleanPath(path) : resolved;
}

// Whether a clean path is the folder or lies in it, by its name alone.
bool isWrittenWithin(const QString &inner, const QString &outer)
{
    return inner == outer || outer == QLatin1String("/") ||
           inner.startsWith(outer + QLatin1Char('/'));
}

// The same, with links resolved.
bool isWithin(const QString &path, const QString &folder)
{
    return isWrittenWithin(canonical(path), canonical(folder));
}

// The folders with the memory, with the settings (modes, confirmed rights and
// AI actions) and with the recovery copies of unsaved text. No plugin may reach them.
QStringList appFolders()
{
    return {MemoryStore::defaultDataDir(), TemplateStore::defaultConfigDir(),
            RecoveryStore::defaultDir()};
}

// Every path in the sandbox at which an app folder would show up with these mounts.
QStringList placesOfAppFolders(const QStringList &mounted)
{
    QStringList places;
    for (const QString &folder : appFolders()) {
        const QString real = canonical(folder);
        places << QDir::cleanPath(folder) << real;
        // A mounted link shows its target under its own name.
        for (const QString &path : mounted) {
            const QString target = canonical(path);
            if (isWithin(target, real))
                places << QDir::cleanPath(path);
            else if (isWithin(real, target))
                places << QDir::cleanPath(path + QLatin1Char('/') +
                                          QDir(target).relativeFilePath(real));
        }
    }
    places.removeDuplicates();
    return places;
}

// Both keep their place, so that no mount point appears in a granted folder.
QStringList bridgeMounts(const QString &bridge, const QString &proxySocket)
{
    const QString mount = QStringLiteral("--ro-bind");
    return {mount, proxySocket, proxySocket, mount, bridge, bridge};
}

QStringList proxyVariables()
{
    const QString url = QStringLiteral("http://127.0.0.1:") + kBridgePort;
    QStringList args;
    // Programs differ in which case they read.
    for (const char *name : {"HTTPS_PROXY", "https_proxy", "HTTP_PROXY", "http_proxy"})
        args << QStringLiteral("--setenv") << QLatin1String(name) << url;
    for (const char *name : {"NO_PROXY", "no_proxy"})
        args << QStringLiteral("--setenv") << QLatin1String(name) << QString();
    return args;
}
} // namespace

bool PluginSandbox::available()
{
    return !QStandardPaths::findExecutable(QStringLiteral("bwrap")).isEmpty();
}

QProcessEnvironment PluginSandbox::environment()
{
    const QProcessEnvironment host = QProcessEnvironment::systemEnvironment();
    QProcessEnvironment env;
    for (const QString &key :
         {QStringLiteral("PATH"), QStringLiteral("HOME"), QStringLiteral("USER"),
          QStringLiteral("LANG"), QStringLiteral("TERM"), QStringLiteral("TZ"),
          QStringLiteral("XDG_RUNTIME_DIR")}) {
        if (host.contains(key))
            env.insert(key, host.value(key));
    }
    for (const QString &key : host.keys()) {
        if (key.startsWith(QStringLiteral("LC_")))
            env.insert(key, host.value(key));
    }
    return env;
}

QString PluginSandbox::expandPath(QString path, bool *readOnly)
{
    bool ro = false;
    if (path.endsWith(QLatin1String(":ro"))) {
        ro = true;
        path.chop(3);
    }
    if (readOnly)
        *readOnly = ro;
    if (path == QLatin1String("~"))
        return QDir::homePath();
    if (path.startsWith(QLatin1String("~/")))
        return QDir::homePath() + path.mid(1);
    return path;
}

QString PluginSandbox::pathProblem(const QString &entry)
{
    const QString path = expandPath(entry);
    // bwrap may look for a relative path in the root folder, so "run" would be /run.
    if (!path.startsWith(QLatin1Char('/')))
        return QStringLiteral("path '%1' must be absolute or start with ~/").arg(entry);

    QStringList folders{QStringLiteral("/run"), QStringLiteral("/var/run")};
    const QString runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (!runtime.isEmpty())
        folders << runtime;
    // Both as written and resolved: /var/run is a link, and /var is around it.
    for (const QString &folder : std::as_const(folders)) {
        for (const QString &place : {QDir::cleanPath(folder), canonical(folder)}) {
            for (const QString &asked : {QDir::cleanPath(path), canonical(path)}) {
                if (isWrittenWithin(asked, place) || isWrittenWithin(place, asked)) {
                    return QStringLiteral("path '%1' is not allowed: it reaches %2, and sockets "
                                          "there lead around the network limit")
                        .arg(entry, folder);
                }
            }
        }
    }
    return {};
}

QStringList PluginSandbox::userExtraPaths()
{
    return QSettings().value(kExtraPathsKey).toStringList();
}

void PluginSandbox::setUserExtraPaths(const QStringList &paths)
{
    QSettings().setValue(kExtraPathsKey, paths);
}

void PluginSandbox::createAppFolders()
{
    for (const QString &folder : appFolders()) {
        if (!QFileInfo::exists(folder) && QDir().mkpath(folder)) {
            QFile::setPermissions(folder, QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                              QFileDevice::ExeOwner);
        }
    }
}

bool PluginSandbox::containsAppFolders(const QString &path)
{
    const QStringList folders = appFolders();
    return std::any_of(folders.cbegin(), folders.cend(),
                       [&path](const QString &folder) { return isWithin(folder, path); });
}

QStringList PluginSandbox::wrap(const PluginManifest &manifest, const QString &projectRoot,
                                const QStringList &extraPaths, const QString &proxySocket)
{
    QStringList args{QStringLiteral("bwrap"), QStringLiteral("--die-with-parent"),
                     QStringLiteral("--unshare-all")};
    // Part of --unshare-all, but said where it matters: the proxy is the only way out.
    if (manifest.usesNetwork())
        args << QStringLiteral("--unshare-net");

    args << QStringLiteral("--proc") << QStringLiteral("/proc") << QStringLiteral("--dev")
         << QStringLiteral("/dev") << QStringLiteral("--tmpfs") << QStringLiteral("/tmp")
         << QStringLiteral("--ro-bind") << QStringLiteral("/usr") << QStringLiteral("/usr")
         << QStringLiteral("--ro-bind-try") << QStringLiteral("/opt") << QStringLiteral("/opt");

    // Privacy-first: expose only the /etc entries needed for runtime linking,
    // name resolution, and TLS — not the whole directory.
    const QStringList etcAllowlist{QStringLiteral("/etc/ld.so.cache"),
                                   QStringLiteral("/etc/ld.so.conf"),
                                   QStringLiteral("/etc/ld.so.conf.d"),
                                   QStringLiteral("/etc/alternatives"),
                                   QStringLiteral("/etc/resolv.conf"),
                                   QStringLiteral("/etc/hosts"),
                                   QStringLiteral("/etc/host.conf"),
                                   QStringLiteral("/etc/nsswitch.conf"),
                                   QStringLiteral("/etc/gai.conf"),
                                   QStringLiteral("/etc/passwd"),
                                   QStringLiteral("/etc/group"),
                                   QStringLiteral("/etc/localtime"),
                                   QStringLiteral("/etc/ssl"),
                                   QStringLiteral("/etc/pki"),
                                   QStringLiteral("/etc/ca-certificates"),
                                   QStringLiteral("/etc/ca-certificates.conf")};
    for (const QString &path : etcAllowlist)
        args << QStringLiteral("--ro-bind-try") << path << path;

    // Usr-merge symlinks (/bin -> usr/bin etc.) or real dirs, distro-dependent.
    const QStringList systemDirs{QStringLiteral("/bin"), QStringLiteral("/sbin"),
                                 QStringLiteral("/lib"), QStringLiteral("/lib64")};
    for (const QString &dir : systemDirs) {
        const QFileInfo info(dir);
        if (info.isSymLink())
            args << QStringLiteral("--symlink") << info.symLinkTarget() << dir;
        else if (info.isDir())
            args << QStringLiteral("--ro-bind") << dir << dir;
    }

    // Empty home; explicitly granted paths are mounted back in below.
    args << QStringLiteral("--tmpfs") << QDir::homePath();

    // A plugin of the assistant protocol only suggests changes, so it can read
    // the project at most. A later mount wins: no granted path may open more.
    const bool limited = manifest.assistant && !projectRoot.isEmpty();
    const bool readsProject = manifest.assistant && manifest.assistant->readsProject;
    QStringList granted;
    QStringList mounted;
    for (const QString &entry : manifest.sandboxPaths + extraPaths) {
        // Only a language server has no id. The user alone chooses its folders, and
        // some systems keep their programs in /run.
        const QString problem = manifest.id.isEmpty() ? QString() : pathProblem(entry);
        if (!problem.isEmpty()) {
            qWarning("[plugin %s] not mounted: %s", qPrintable(manifest.id), qPrintable(problem));
            continue;
        }
        bool readOnly = false;
        const QString path = expandPath(entry, &readOnly);
        if (limited && isWithin(path, projectRoot)) {
            if (!readsProject)
                continue;
            readOnly = true;
        }
        mounted << path;
        const QStringList mount{
            readOnly ? QStringLiteral("--ro-bind-try") : QStringLiteral("--bind-try"), path, path};
        if (limited && isWithin(projectRoot, path))
            args << mount;
        else
            granted << mount;
    }

    // Project first: if the plugin directory lies inside the project, the
    // later read-only bind must win.
    if (limited && !readsProject)
        args << QStringLiteral("--tmpfs") << projectRoot;
    else if (!projectRoot.isEmpty())
        args << (limited ? QStringLiteral("--ro-bind") : QStringLiteral("--bind")) << projectRoot
             << projectRoot;
    args << QStringLiteral("--ro-bind") << manifest.directory << manifest.directory;
    args << granted;

    // After all other mounts, since the last one wins.
    if (!projectRoot.isEmpty())
        mounted << projectRoot;
    const QStringList hidden = placesOfAppFolders(mounted);
    for (const QString &place : hidden)
        args << QStringLiteral("--tmpfs") << place;
    // Installed plugins lie in the folder of the settings.
    const bool pluginIsHidden =
        std::any_of(hidden.cbegin(), hidden.cend(), [&manifest](const QString &place) {
            return isWithin(manifest.directory, place);
        });
    if (pluginIsHidden)
        args << QStringLiteral("--ro-bind") << manifest.directory << manifest.directory;

    const bool usesProxy = manifest.usesNetwork() && !proxySocket.isEmpty();
    const QString bridge =
        QCoreApplication::applicationDirPath() + QStringLiteral("/aiditor-netbridge");
    if (usesProxy)
        args << bridgeMounts(bridge, proxySocket) << proxyVariables();
    args << QStringLiteral("--chdir") << manifest.directory;
    if (usesProxy)
        args << bridge << kBridgePort << proxySocket;
    args << manifest.command;
    return args;
}
