#include "PathConfinement.h"

#include <QByteArray>
#include <QFile>
#include <QList>

#ifdef Q_OS_UNIX
#include <cerrno>
#include <climits>
#include <sys/stat.h>
#include <unistd.h>

namespace {

// Same limit as the Linux kernel.
constexpr int kMaxSymlinks = 40;

// Puts the components of path on the stack, the first one on top.
void pushComponents(QList<QByteArray> &stack, const QByteArray &path)
{
    const QList<QByteArray> parts = path.split('/');
    for (auto it = parts.crbegin(); it != parts.crend(); ++it)
        stack.append(*it);
}

// Canonical form of an absolute path, without a trailing slash ("/" becomes "").
// Not std::filesystem::weakly_canonical: that takes a dangling symlink for a
// missing file and keeps its name, although creating it writes to the target.
std::optional<QByteArray> canonicalize(const QByteArray &path)
{
    QByteArray current; // always canonical, so ".." is simply its parent
    QList<QByteArray> pending;
    pushComponents(pending, path);
    int symlinks = 0;

    while (!pending.isEmpty()) {
        const QByteArray part = pending.takeLast();
        if (part.isEmpty() || part == ".")
            continue;
        if (part == "..") {
            current.truncate(qMax(qsizetype(0), current.lastIndexOf('/')));
            continue;
        }

        const QByteArray next = current + '/' + part;
        struct stat info;
        if (lstat(next.constData(), &info) != 0) {
            if (errno != ENOENT)
                return std::nullopt;
            current = next;
            continue;
        }
        if (!S_ISLNK(info.st_mode)) {
            current = next;
            continue;
        }

        if (++symlinks > kMaxSymlinks)
            return std::nullopt;
        QByteArray target(PATH_MAX, Qt::Uninitialized);
        const ssize_t length = readlink(next.constData(), target.data(), size_t(target.size()));
        if (length <= 0 || length >= target.size()) // failed or possibly cut off
            return std::nullopt;
        target.truncate(length);
        if (target.startsWith('/'))
            current.clear();
        pushComponents(pending, target);
    }
    return current;
}

bool isUsable(const QString &path)
{
    return !path.isEmpty() && !path.contains(QChar(u'\0'));
}

} // namespace

std::optional<QString> PathConfinement::resolve(const QString &projectRoot, const QString &path)
{
    if (!isUsable(projectRoot) || !isUsable(path))
        return std::nullopt;

    const QByteArray rawRoot = QFile::encodeName(projectRoot);
    const QByteArray rawPath = QFile::encodeName(path);
    // The length limit also bounds the work a single call can cause.
    if (!rawRoot.startsWith('/') || rawPath.size() >= PATH_MAX)
        return std::nullopt;

    const std::optional<QByteArray> root = canonicalize(rawRoot);
    if (!root)
        return std::nullopt;
    struct stat info;
    if (stat((*root + '/').constData(), &info) != 0 || !S_ISDIR(info.st_mode))
        return std::nullopt;

    const std::optional<QByteArray> target =
        canonicalize(rawPath.startsWith('/') ? rawPath : *root + '/' + rawPath);
    // The slash keeps /proj-evil from passing as a child of /proj.
    if (!target || (*target != *root && !target->startsWith(*root + '/')))
        return std::nullopt;

    // A symlink can lead to a name that is not valid UTF-8. As a QString it
    // would turn into a different name, which nobody has checked.
    const QString result = target->isEmpty() ? QStringLiteral("/") : QFile::decodeName(*target);
    if (!target->isEmpty() && QFile::encodeName(result) != *target)
        return std::nullopt;
    return result;
}

#else

std::optional<QString> PathConfinement::resolve(const QString &, const QString &)
{
    return std::nullopt;
}

#endif
