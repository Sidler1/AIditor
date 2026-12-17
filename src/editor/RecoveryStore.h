#pragma once

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QString>
#include <QThreadPool>

#include <memory>

class QLockFile;

// Recovery copies of unsaved buffers, for a restart after a crash.
//
// Each store owns a folder of its own in the recovery folder, guarded by a lock
// file next to it ("<name>.lock" beside "<name>/"). While the store lives, the lock
// is held, so another window or process never lists or takes these copies. Only
// folders whose lock is stale (its process is gone) are offered by list().
//
// Copies are written with QSaveFile on a worker thread of their own, in the order
// they were asked for. Folders are 0700, files 0600.
class RecoveryStore
{
public:
    // The buffer as it was opened: a file on disk, or an untitled buffer.
    struct Origin {
        QString path;           // empty: untitled
        QDateTime diskModified; // of the file on disk when it was opened
        qint64 diskSize = -1;   // likewise; -1: unknown
        QString untitledName;   // such as "Untitled 2"
    };

    struct Entry {
        QString bufferId;
        QString text;
        Origin origin;
        QDateTime written;
        QString file; // the copy, for discard()
    };

    static constexpr qint64 kDefaultMaxBytes = 5 * 1024 * 1024;

    // "recovery" in the app data folder (QStandardPaths::AppDataLocation).
    static QString defaultDir();

    explicit RecoveryStore(const QString &dir = defaultDir());
    // Waits for pending writes and keeps the copies: they are offered again once
    // the lock is gone. Call clear() first when they are no longer needed.
    ~RecoveryStore();
    RecoveryStore(const RecoveryStore &) = delete;
    RecoveryStore &operator=(const RecoveryStore &) = delete;

    QString dir() const { return m_dir; }

    // A text over this many UTF-8 bytes is not written.
    void setMaxBytes(qint64 bytes) { m_maxBytes = bytes; }
    qint64 maxBytes() const { return m_maxBytes; }

    // Queues a copy that replaces the last one of the buffer. False if the text is
    // too large, or the folder cannot be made; an older copy of it is removed then.
    bool write(const QString &bufferId, const QString &text, const Origin &origin);
    // Queues removing the copy of the buffer.
    void remove(const QString &bufferId);
    // Blocks until all queued writes and removals are done.
    void waitForWrites();

    // The copies left by stores that are gone. Their folders become this store's
    // until it ends, so that no other window offers them as well.
    QList<Entry> list();
    // Removes one entry that list() returned.
    void discard(const Entry &entry);
    // Removes all copies of this store and all that list() took over.
    void clear();

private:
    struct Shared;

    bool ensureOwnFolder();
    void releaseFolder(const QString &folder);

    QString m_dir;
    QString m_ownName;
    qint64 m_maxBytes = kDefaultMaxBytes;
    std::unique_ptr<QLockFile> m_ownLock;
    QHash<QString, std::shared_ptr<QLockFile>> m_taken; // folder -> its lock
    std::shared_ptr<Shared> m_shared;
    QThreadPool m_worker; // one thread: the order of the jobs is kept
};
