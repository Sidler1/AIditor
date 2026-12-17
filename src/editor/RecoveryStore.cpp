#include "RecoveryStore.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QMutex>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>

namespace {

constexpr QFileDevice::Permissions kFolderMode =
    QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner;
constexpr QFileDevice::Permissions kFileMode = QFileDevice::ReadOwner | QFileDevice::WriteOwner;
const QString kLockSuffix = QStringLiteral(".lock");
const QString kCopySuffix = QStringLiteral(".json");
constexpr int kFormat = 1;

// Made with 0700 from the start, so that it is never open to others.
bool makePrivateFolder(const QString &path)
{
    const QFileInfo info(path);
    if (!info.exists()) {
        if (!QDir().mkpath(info.path()))
            return false;
        if (!QDir().mkdir(path, kFolderMode) && !QFileInfo(path).isDir())
            return false;
    }
    return QFile::setPermissions(path, kFolderMode);
}

// Buffer ids may hold any character; the name of the copy must not.
QString copyName(const QString &bufferId)
{
    return QString::fromLatin1(
               QCryptographicHash::hash(bufferId.toUtf8(), QCryptographicHash::Sha1).toHex()) +
           kCopySuffix;
}

std::unique_ptr<QLockFile> lockFor(const QString &folder)
{
    auto lock = std::make_unique<QLockFile>(folder + kLockSuffix);
    // Only a lock whose process is gone is stale, never one that is merely old.
    lock->setStaleLockTime(0);
    return lock;
}

qint64 msecs(const QDateTime &time)
{
    return time.isValid() ? time.toMSecsSinceEpoch() : -1;
}

QDateTime fromMsecs(qint64 value)
{
    return value < 0 ? QDateTime() : QDateTime::fromMSecsSinceEpoch(value);
}

bool readEntry(const QString &file, RecoveryStore::Entry *entry)
{
    QFile in(file);
    if (!in.open(QIODevice::ReadOnly))
        return false;
    const QJsonObject json = QJsonDocument::fromJson(in.readAll()).object();
    if (json.value(QStringLiteral("format")).toInt() != kFormat ||
        !json.value(QStringLiteral("text")).isString())
        return false;
    entry->bufferId = json.value(QStringLiteral("buffer")).toString();
    entry->text = json.value(QStringLiteral("text")).toString();
    entry->origin.path = json.value(QStringLiteral("path")).toString();
    entry->origin.diskModified =
        fromMsecs(json.value(QStringLiteral("diskModified")).toInteger(-1));
    entry->origin.diskSize = json.value(QStringLiteral("diskSize")).toInteger(-1);
    entry->origin.untitledName = json.value(QStringLiteral("untitled")).toString();
    entry->written = fromMsecs(json.value(QStringLiteral("written")).toInteger(-1));
    entry->file = file;
    return true;
}

} // namespace

// What the worker thread reads: the newest job of each buffer.
struct RecoveryStore::Shared {
    QMutex mutex;
    QHash<QString, quint64> latest;
    quint64 next = 0;

    quint64 bump(const QString &bufferId)
    {
        QMutexLocker locker(&mutex);
        latest.insert(bufferId, ++next);
        return next;
    }

    bool isLatest(const QString &bufferId, quint64 job)
    {
        QMutexLocker locker(&mutex);
        return latest.value(bufferId) == job;
    }
};

QString RecoveryStore::defaultDir()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
           QStringLiteral("/recovery");
}

RecoveryStore::RecoveryStore(const QString &dir)
    : m_dir(QDir::cleanPath(dir)),
      m_ownName(QStringLiteral("%1-%2").arg(QCoreApplication::applicationPid())
                    .arg(QUuid::createUuid().toString(QUuid::Id128).left(12))),
      m_shared(std::make_shared<Shared>())
{
    m_worker.setMaxThreadCount(1);
}

RecoveryStore::~RecoveryStore()
{
    waitForWrites();
}

bool RecoveryStore::ensureOwnFolder()
{
    const QString folder = m_dir + QLatin1Char('/') + m_ownName;
    if (m_ownLock && QFileInfo(folder).isDir())
        return true;
    if (!makePrivateFolder(m_dir))
        return false;
    // The lock comes first: a folder without a live lock is free to take.
    if (!m_ownLock) {
        auto lock = lockFor(folder);
        if (!lock->tryLock(0))
            return false;
        QFile::setPermissions(folder + kLockSuffix, kFileMode);
        m_ownLock = std::move(lock);
    }
    return makePrivateFolder(folder);
}

bool RecoveryStore::write(const QString &bufferId, const QString &text, const Origin &origin)
{
    const quint64 job = m_shared->bump(bufferId);
    const QString file = m_dir + QLatin1Char('/') + m_ownName + QLatin1Char('/') + copyName(bufferId);
    if (text.toUtf8().size() > m_maxBytes || !ensureOwnFolder()) {
        // An older copy would bring back a text the user has changed since.
        m_worker.start([file] { QFile::remove(file); });
        return false;
    }

    QJsonObject json{{QStringLiteral("format"), kFormat},
                     {QStringLiteral("buffer"), bufferId},
                     {QStringLiteral("path"), origin.path},
                     {QStringLiteral("diskModified"), msecs(origin.diskModified)},
                     {QStringLiteral("diskSize"), origin.diskSize},
                     {QStringLiteral("untitled"), origin.untitledName},
                     {QStringLiteral("written"), msecs(QDateTime::currentDateTimeUtc())},
                     {QStringLiteral("text"), text}};
    std::shared_ptr<Shared> shared = m_shared;
    m_worker.start([shared, bufferId, job, file, json = std::move(json)] {
        if (!shared->isLatest(bufferId, job))
            return; // a newer copy or a removal follows
        QSaveFile out(file);
        if (!out.open(QIODevice::WriteOnly))
            return;
        out.setPermissions(kFileMode);
        out.write(QJsonDocument(json).toJson(QJsonDocument::Compact));
        if (out.commit())
            QFile::setPermissions(file, kFileMode);
    });
    return true;
}

void RecoveryStore::remove(const QString &bufferId)
{
    m_shared->bump(bufferId);
    const QString file = m_dir + QLatin1Char('/') + m_ownName + QLatin1Char('/') + copyName(bufferId);
    m_worker.start([file] { QFile::remove(file); });
}

void RecoveryStore::waitForWrites()
{
    m_worker.waitForDone();
}

QList<RecoveryStore::Entry> RecoveryStore::list()
{
    const QDir root(m_dir);
    const QStringList folders = root.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    QList<Entry> entries;
    for (const QString &name : folders) {
        if (name == m_ownName)
            continue;
        const QString folder = root.filePath(name);
        if (!m_taken.contains(folder)) {
            std::shared_ptr<QLockFile> lock = lockFor(folder);
            if (!lock->tryLock(0))
                continue; // a live window owns it
            m_taken.insert(folder, lock);
        }
        const QStringList files =
            QDir(folder).entryList({QLatin1Char('*') + kCopySuffix}, QDir::Files, QDir::Name);
        qsizetype found = 0;
        for (const QString &file : files) {
            Entry entry;
            if (readEntry(QDir(folder).filePath(file), &entry)) {
                entries << entry;
                ++found;
            }
        }
        if (found == 0)
            releaseFolder(folder);
    }
    return entries;
}

void RecoveryStore::discard(const Entry &entry)
{
    const QString folder = QFileInfo(entry.file).path();
    if (!m_taken.contains(folder))
        return; // not one that list() took over
    QFile::remove(entry.file);
    if (QDir(folder).isEmpty(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot))
        releaseFolder(folder);
}

void RecoveryStore::releaseFolder(const QString &folder)
{
    QDir(folder).removeRecursively();
    m_taken.remove(folder); // unlocks, which removes the lock file
}

void RecoveryStore::clear()
{
    waitForWrites();
    {
        QMutexLocker locker(&m_shared->mutex);
        m_shared->latest.clear();
    }
    QDir(m_dir + QLatin1Char('/') + m_ownName).removeRecursively();
    m_ownLock.reset();
    const QStringList taken = m_taken.keys();
    for (const QString &folder : taken)
        releaseFolder(folder);
}
