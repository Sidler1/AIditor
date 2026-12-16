#include "PluginSandbox.h"

#include "PluginManifest.h"

#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>

namespace {
const QString kExtraPathsKey = QStringLiteral("sandbox/extraPaths");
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

QStringList PluginSandbox::userExtraPaths()
{
    return QSettings().value(kExtraPathsKey).toStringList();
}

void PluginSandbox::setUserExtraPaths(const QStringList &paths)
{
    QSettings().setValue(kExtraPathsKey, paths);
}

QStringList PluginSandbox::wrap(const PluginManifest &manifest, const QString &projectRoot,
                                const QStringList &extraPaths)
{
    QStringList args{QStringLiteral("bwrap"), QStringLiteral("--die-with-parent"),
                     QStringLiteral("--unshare-all")};
    // TODO: a host list needs the proxy of ai-threat-model-budget-guardrails.md
    // §4.4. Until then bwrap can only open the whole network, and
    // PermissionDialog tells the user so before they allow it.
    if (manifest.usesNetwork())
        args << QStringLiteral("--share-net");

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

    // Project first: if the plugin directory lies inside the project, the
    // later read-only bind must win.
    if (!projectRoot.isEmpty())
        args << QStringLiteral("--bind") << projectRoot << projectRoot;
    args << QStringLiteral("--ro-bind") << manifest.directory << manifest.directory;

    const QStringList granted = manifest.sandboxPaths + extraPaths;
    for (const QString &entry : granted) {
        bool readOnly = false;
        const QString path = expandPath(entry, &readOnly);
        args << (readOnly ? QStringLiteral("--ro-bind-try") : QStringLiteral("--bind-try")) << path
             << path;
    }

    args << QStringLiteral("--chdir") << manifest.directory;
    args << manifest.command;
    return args;
}
