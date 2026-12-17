#include "PluginInstaller.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include <cerrno>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <optional>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("PluginInstaller", text);
}

QString systemError()
{
    return QString::fromLocal8Bit(std::strerror(errno));
}

class Fd {
public:
    explicit Fd(int fd) : m_fd(fd) {}
    ~Fd()
    {
        if (m_fd >= 0)
            ::close(m_fd);
    }
    Fd(const Fd &) = delete;
    Fd &operator=(const Fd &) = delete;
    int get() const { return m_fd; }
    int release() { return std::exchange(m_fd, -1); }

private:
    int m_fd;
};

bool isSameOrInside(const QString &path, const QString &folder)
{
    return folder == QLatin1String("/") || path == folder
        || path.startsWith(folder + QLatin1Char('/'));
}

// Copies one folder level by level through file descriptors, so that every
// entry is checked without following links (lstat semantics) and the entry
// that is opened is the one that was checked.
class Copier {
public:
    QString error;

    // Takes ownership of sourceFd. With targetFd -1 the entries are only checked.
    bool copyFolder(int sourceFd, int targetFd, const QString &relative)
    {
        DIR *dir = ::fdopendir(sourceFd);
        if (!dir) {
            ::close(sourceFd);
            return fail(tr("Could not read \"%1\": %2"), relative);
        }
        bool ok = true;
        errno = 0;
        while (const dirent *entry = ::readdir(dir)) {
            const char *name = entry->d_name;
            if (std::strcmp(name, ".") == 0 || std::strcmp(name, "..") == 0)
                continue;
            const QString path = relative.isEmpty()
                ? QFile::decodeName(name)
                : relative + QLatin1Char('/') + QFile::decodeName(name);
            // Hidden entries are not copied, but checked like all others.
            const int target = name[0] == '.' ? -1 : targetFd;
            if (!copyEntry(::dirfd(dir), name, target, path)) {
                ok = false;
                break;
            }
            errno = 0;
        }
        if (ok && errno != 0)
            ok = fail(tr("Could not read \"%1\": %2"), relative);
        ::closedir(dir);
        return ok;
    }

private:
    bool fail(const QString &message, const QString &path)
    {
        error = message.arg(path.isEmpty() ? QStringLiteral(".") : path, systemError());
        return false;
    }
    bool refuse(const QString &message, const QString &path)
    {
        error = message.arg(path);
        return false;
    }

    bool copyEntry(int sourceDir, const char *name, int targetDir, const QString &path)
    {
        struct stat info {};
        if (::fstatat(sourceDir, name, &info, AT_SYMLINK_NOFOLLOW) != 0)
            return fail(tr("Could not read \"%1\": %2"), path);
        if (S_ISLNK(info.st_mode))
            return refuse(tr("\"%1\" is a symbolic link. A plugin may contain only regular "
                             "files and folders."),
                          path);
        if (S_ISDIR(info.st_mode))
            return targetDir < 0 ? checkSubfolder(sourceDir, name, path)
                                 : copySubfolder(sourceDir, name, targetDir, path);
        if (S_ISREG(info.st_mode))
            return targetDir < 0 || copyFile(sourceDir, name, targetDir, path);
        return refuse(tr("\"%1\" is not a regular file or folder. A plugin may contain only "
                         "regular files and folders."),
                      path);
    }

    // An entry swapped for a link after the check makes O_NOFOLLOW fail.
    bool refuseOpenError(const QString &path)
    {
        if (errno == ELOOP || errno == ENOTDIR)
            return refuse(tr("\"%1\" changed while it was copied."), path);
        return fail(tr("Could not read \"%1\": %2"), path);
    }

    bool checkSubfolder(int sourceDir, const char *name, const QString &path)
    {
        const int source = ::openat(sourceDir, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (source < 0)
            return refuseOpenError(path);
        return copyFolder(source, -1, path);
    }

    bool copySubfolder(int sourceDir, const char *name, int targetDir, const QString &path)
    {
        const int source = ::openat(sourceDir, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (source < 0)
            return refuseOpenError(path);
        struct stat info {};
        if (::fstat(source, &info) != 0) {
            ::close(source);
            return fail(tr("Could not read \"%1\": %2"), path);
        }
        if (::mkdirat(targetDir, name, 0700) != 0) {
            ::close(source);
            return fail(tr("Could not create \"%1\": %2"), path);
        }
        const Fd target(::openat(targetDir, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
        if (target.get() < 0) {
            ::close(source);
            return fail(tr("Could not create \"%1\": %2"), path);
        }
        if (!copyFolder(source, target.get(), path))
            return false;
        // Set last, so that a read-only source folder can still be filled. The
        // owner keeps full access, so that a later replace can remove it.
        if (::fchmod(target.get(), (info.st_mode & 0777) | S_IRWXU) != 0)
            return fail(tr("Could not create \"%1\": %2"), path);
        return true;
    }

    bool copyFile(int sourceDir, const char *name, int targetDir, const QString &path)
    {
        // O_NONBLOCK: a FIFO put in place after the check must not hang here.
        const Fd source(::openat(sourceDir, name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC));
        if (source.get() < 0)
            return refuseOpenError(path);
        struct stat info {};
        if (::fstat(source.get(), &info) != 0)
            return fail(tr("Could not read \"%1\": %2"), path);
        if (!S_ISREG(info.st_mode))
            return refuse(tr("\"%1\" is not a regular file or folder. A plugin may contain only "
                             "regular files and folders."),
                          path);
        Fd target(::openat(targetDir, name, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC,
                           0600));
        if (target.get() < 0)
            return fail(tr("Could not create \"%1\": %2"), path);

        char buffer[64 * 1024];
        for (;;) {
            const ssize_t got = ::read(source.get(), buffer, sizeof buffer);
            if (got == 0)
                break;
            if (got < 0) {
                if (errno == EINTR)
                    continue;
                return fail(tr("Could not read \"%1\": %2"), path);
            }
            for (ssize_t done = 0; done < got;) {
                const ssize_t put = ::write(target.get(), buffer + done, size_t(got - done));
                if (put < 0) {
                    if (errno == EINTR)
                        continue;
                    return fail(tr("Could not write \"%1\": %2"), path);
                }
                done += put;
            }
        }
        if (::fchmod(target.get(), info.st_mode & 0777) != 0
            || ::close(target.release()) != 0)
            return fail(tr("Could not write \"%1\": %2"), path);
        return true;
    }
};

} // namespace

PluginInstaller::Result PluginInstaller::install(const QString &sourceDir,
                                                 const QString &installRoot)
{
    Result result;
    const auto failed = [&result](const QString &error) {
        result.error = error;
        return result;
    };

    const QString source = QFileInfo(sourceDir).canonicalFilePath();
    if (source.isEmpty() || !QFileInfo(source).isDir())
        return failed(tr("\"%1\" is not a folder.").arg(sourceDir));

    // Read the source manifest only for the id, and only if it is a regular
    // file: a link could point at anything, even an endless device.
    const QString sourceManifestPath = source + QStringLiteral("/plugin.json");
    struct stat manifestInfo {};
    if (::lstat(QFile::encodeName(sourceManifestPath).constData(), &manifestInfo) != 0
        || !S_ISREG(manifestInfo.st_mode))
        return failed(tr("\"%1\" does not contain plugin.json as a regular file.").arg(source));
    const PluginManifest sourceManifest = PluginManifest::fromFile(sourceManifestPath);
    if (!sourceManifest.isValid()) {
        QString error = tr("\"%1\" does not contain a valid plugin.json.").arg(source);
        if (!sourceManifest.error.isEmpty())
            error += QLatin1Char('\n') + sourceManifest.error;
        return failed(error);
    }

    if (!QDir().mkpath(installRoot))
        return failed(tr("Could not create \"%1\".").arg(installRoot));
    const QString root = QFileInfo(installRoot).canonicalFilePath();
    const QString target = root + QLatin1Char('/') + sourceManifest.id;
    const QFileInfo targetInfo(target);
    const QString targetReal = targetInfo.exists() ? targetInfo.canonicalFilePath() : target;
    // A source that holds the install root would also hold the staging copy.
    if (isSameOrInside(source, targetReal) || isSameOrInside(targetReal, source)
        || isSameOrInside(root, source))
        return failed(tr("Cannot install from \"%1\": it overlaps the installed plugin "
                         "folder \"%2\".")
                          .arg(source, target));

    QTemporaryDir staging(root + QStringLiteral("/.") + sourceManifest.id
                          + QStringLiteral(".new-XXXXXX"));
    if (!staging.isValid())
        return failed(tr("Could not create a folder in \"%1\": %2").arg(root, staging.errorString()));
    {
        Fd sourceFd(::open(QFile::encodeName(source).constData(),
                           O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
        const Fd stagingFd(::open(QFile::encodeName(staging.path()).constData(),
                                  O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
        struct stat sourceInfo {};
        if (sourceFd.get() < 0 || stagingFd.get() < 0 || ::fstat(sourceFd.get(), &sourceInfo) != 0)
            return failed(tr("Could not copy \"%1\": %2").arg(source, systemError()));
        Copier copier;
        if (!copier.copyFolder(sourceFd.release(), stagingFd.get(), QString()))
            return failed(copier.error);
        if (::fchmod(stagingFd.get(), (sourceInfo.st_mode & 0777) | S_IRWXU) != 0)
            return failed(tr("Could not copy \"%1\": %2").arg(source, systemError()));
    }

    // The copy is what gets installed, so its manifest decides.
    PluginManifest manifest = PluginManifest::fromFile(staging.path() + QStringLiteral("/plugin.json"));
    if (!manifest.isValid() || manifest.id != sourceManifest.id)
        return failed(tr("plugin.json in \"%1\" changed while it was copied.").arg(source));

    const QByteArray targetPath = QFile::encodeName(target);
    std::optional<QTemporaryDir> old;
    struct stat existing {};
    if (::lstat(targetPath.constData(), &existing) == 0) {
        // rename() replaces an empty folder, so the old version moves aside
        // in one step and comes back if the new one cannot take its place.
        old.emplace(root + QStringLiteral("/.") + sourceManifest.id + QStringLiteral(".old-XXXXXX"));
        if (!old->isValid())
            return failed(tr("Could not create a folder in \"%1\": %2").arg(root, old->errorString()));
        if (::rename(targetPath.constData(), QFile::encodeName(old->path()).constData()) != 0)
            return failed(tr("Could not replace \"%1\": %2").arg(target, systemError()));
    }
    if (::rename(QFile::encodeName(staging.path()).constData(), targetPath.constData()) != 0) {
        QString error = tr("Could not replace \"%1\": %2").arg(target, systemError());
        if (old && ::rename(QFile::encodeName(old->path()).constData(), targetPath.constData()) != 0) {
            old->setAutoRemove(false);
            error += QLatin1Char('\n')
                + tr("The old version is in \"%1\".").arg(old->path());
        }
        return failed(error);
    }
    staging.setAutoRemove(false);

    manifest.directory = target;
    result.ok = true;
    result.manifest = manifest;
    return result; // the old version is removed with its temporary folder
}
