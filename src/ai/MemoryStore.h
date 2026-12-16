#pragma once

#include <QObject>
#include <QThreadPool>

#include <functional>
#include <memory>
#include <optional>

#include "MemoryLog.h"
#include "MemoryPolicy.h"

// One file as it was last read.
struct MemoryFile {
    QString path;
    QString error; // why the file is ignored, if it is. It is never overwritten then.
    // The project folder is not the one the notes were written for, such as a new
    // clone at the same place. An assistant gets nothing from it until the user agrees.
    bool needsConfirmation = false;
    MemoryDocument document;
};

struct MemorySnapshot {
    MemoryFile user;
    std::optional<MemoryFile> project; // empty without a project
};

// Outcome of something the user did.
struct MemoryResult {
    bool ok = false;
    QString code;    // "saved", "unchanged", or the error
    QString message; // what went wrong. Also set if it worked but is not in the log.
    QString entry;   // the entry it was about; the new one of add() and moveToOtherScope()
};

// The memory of the assistants: docs/design/ai-actions-and-memory.md, section 3.
// The files lie in the data folder of the app, never in the project.
//
// Every function returns at once. Files are only touched by one worker thread,
// which takes the calls in their order. The result comes later, in the thread of
// this object, after snapshot() has been brought up to date.
//
// An assistant has only assistantCall(), which cannot delete, restore, pin or
// unlock. Everything else is for the user.
class MemoryStore : public QObject {
    Q_OBJECT

public:
    // Reads nothing yet.
    explicit MemoryStore(const QString &dataDir, QObject *parent = nullptr);
    // Waits for changes that are still being written.
    ~MemoryStore() override;

    // The data folder of the app.
    static QString defaultDataDir();

    // Empty: no project.
    void openProject(const QString &root);
    // Reads the files again, for changes of other windows.
    void refresh();
    const MemorySnapshot &snapshot() const
    {
        return m_snapshot;
    }

    // A memory tool call. The answer is for the model. run is called in the worker
    // thread right before the decision, so that it sees the modes of that moment.
    using Answer = std::function<void(const ToolResult &result)>;
    using RunSource = std::function<MemoryRun()>;
    void assistantCall(const MemoryProposal &call, const RunSource &run, const Answer &answer);
    // Forgets the counts of the run and logs its refused calls.
    void finishRun(const QString &runId);

    // version is the one the user has seen. If the entry has changed since, nothing
    // happens and the code is "version_conflict".
    // A text that looks like a secret or has hidden characters is refused with
    // "looks_like_secret" or "hidden_characters" until warningSeen is set.
    using Done = std::function<void(const MemoryResult &result)>;
    // file: where the text was selected; empty if it was typed.
    void add(MemoryScope scope, const QString &text, const QString &file, bool warningSeen,
             const Done &done);
    void edit(const QString &id, int version, const QString &text, bool warningSeen,
              const Done &done);
    void archive(const QString &id, int version, const Done &done);
    void restore(const QString &id, int version, bool warningSeen, const Done &done);
    void setPinned(const QString &id, int version, bool pinned, const Done &done);
    // Lets the assistant change an entry again that the user has edited.
    void unlock(const QString &id, int version, const Done &done);
    // Makes the text of an older version the current one. Brings an archived entry back.
    void revert(const QString &id, int version, int toVersion, bool warningSeen, const Done &done);
    // The new entry starts without history; the old one is archived.
    void moveToOtherScope(const QString &id, int version, const Done &done);
    // Marks a change that was saved without a question as seen.
    void keep(const QString &id, int version, const Done &done);
    // Deletes the entry with its history and suggestions for good.
    void remove(const QString &id, const Done &done);
    void removeOlderVersions(const QString &id, const Done &done);

    // shownVersion: of the entry the dialog has shown; 0 for a new one. text
    // replaces the suggested one.
    void acceptSuggestion(const QString &id, int shownVersion, const std::optional<QString> &text,
                          bool warningSeen, const Done &done);
    // The same suggestion is refused from now on, until the app is closed.
    void rejectSuggestion(const QString &id, const Done &done);
    // Uses the saved notes for the folder that is at this place now.
    void confirmProject(const Done &done);

    // The latest lines of the change log, newest first.
    void readLog(qsizetype limit,
                 const std::function<void(const QList<MemoryLogLine> &lines)> &done);

signals:
    // The files have been read again.
    void updated();

private:
    class Worker;

    void post(const std::function<std::function<void()>(Worker &)> &work);
    void postChange(const std::function<MemoryResult(Worker &)> &change, const Done &done);

    MemorySnapshot m_snapshot;
    QThreadPool m_pool;               // one thread, so that calls keep their order
    std::unique_ptr<Worker> m_worker; // used by that thread only
};
