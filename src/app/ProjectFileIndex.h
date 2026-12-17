#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

#include <atomic>
#include <memory>

class QThread;

// The files of a project, listed on a worker thread, and the ranking used to
// pick one by a typed name. Has no widgets: a file-open palette sits on top.
//
// The listing skips folders named .git and the excluded folders (the same
// names the project search leaves out), enters no symlinked folder and stops
// at a cap. Hidden files are listed. Paths are relative to the root, with '/'.
class ProjectFileIndex : public QObject
{
    Q_OBJECT

public:
    static constexpr int kDefaultCap = 50000;

    // What one listing found. capped: there were more files than the cap, and
    // files holds the first cap of them. cancelled: stopped early on request.
    struct Listing {
        QStringList files;
        bool capped = false;
        bool cancelled = false;
    };

    // A typed query split into the name and a line, as in "main.cpp:42".
    // line is 0 when the text names no line.
    struct Query {
        QString name;
        int line = 0;
    };

    explicit ProjectFileIndex(QObject *parent = nullptr);
    ~ProjectFileIndex() override; // cancels a running listing and waits for it

    // Lists root on a worker thread; finished() follows unless it is cancelled
    // or superseded by a later start(). The previous result is dropped.
    void start(const QString &root, const QStringList &excludedFolders, int cap = kDefaultCap);
    // Drops the running listing; its thread stops at the next entry it reads.
    void cancel();

    bool isRunning() const { return m_job != nullptr; }
    bool isReady() const { return m_ready; }
    QString root() const { return m_root; }
    QStringList files() const { return m_files; }
    bool isCapped() const { return m_capped; }

    // The listing itself, on the calling thread. Stops when *cancelled turns
    // true (cancelled may be null). Names are sorted by UTF-16 code units; the
    // files of a folder come before those of its subfolders.
    static Listing list(const QString &root, const QStringList &excludedFolders, int cap,
                        const std::atomic_bool *cancelled = nullptr);

    // Orders the files that match query, best first, at most limit of them
    // (limit < 0: all). Matching ignores case. The order of kinds: the name
    // starts with query, the name contains it, the relative path contains it,
    // the name holds its letters in order (fuzzy), the path does. Ties go to
    // the files in recent (most recent first), then to the shorter path, then
    // by path. An empty query matches every file, so the recent ones come
    // first. Paths in recent are relative, like those in files.
    static QStringList rank(const QStringList &files, const QString &query,
                            const QStringList &recent = {}, int limit = -1);

    // "name:42" gives name "name" and line 42. Text without a ":<digits>" end,
    // or with line 0, gives line 0. Spaces around the text are dropped.
    static Query parseQuery(const QString &text);

    // Folder names the project search and the file index leave out (setting
    // search/excludeFolders, with defaults). Empty means none.
    static QStringList excludedFolders();
    static void setExcludedFolders(const QStringList &names);

signals:
    void finished();

private:
    struct Job {
        std::atomic_bool cancelled{false};
        Listing result;
    };
    struct Running {
        QThread *thread;
        std::shared_ptr<Job> job;
    };

    QString m_root;
    QStringList m_files;
    bool m_capped = false;
    bool m_ready = false;
    std::shared_ptr<Job> m_job; // the listing whose result is wanted
    QList<Running> m_running;   // threads not yet finished, cancelled ones included
};
