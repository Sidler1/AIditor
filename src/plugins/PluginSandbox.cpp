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
    QStringList args{QStringLiteral("bwrap"),
                     QStringLiteral("--die-with-parent"),
                     QStringLiteral("--unshare-all")};
    if (manifest.network)
        args << QStringLiteral("--share-net");

    args << QStringLiteral("--proc") << QStringLiteral("/proc")
         << QStringLiteral("--dev") << QStringLiteral("/dev")
         << QStringLiteral("--tmpfs") << QStringLiteral("/tmp")
         << QStringLiteral("--ro-bind") << QStringLiteral("/usr") << QStringLiteral("/usr")
         << QStringLiteral("--ro-bind") << QStringLiteral("/etc") << QStringLiteral("/etc")
         << QStringLiteral("--ro-bind-try") << QStringLiteral("/run") << QStringLiteral("/run")
         << QStringLiteral("--ro-bind-try") << QStringLiteral("/opt") << QStringLiteral("/opt");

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
        args << (readOnly ? QStringLiteral("--ro-bind-try") : QStringLiteral("--bind-try"))
             << path << path;
    }

    args << QStringLiteral("--chdir") << manifest.directory;
    args << manifest.command;
    return args;
}
