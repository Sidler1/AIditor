#pragma once

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QQueue>
#include <QString>
#include <QThreadPool>

#include <functional>
#include <memory>
#include <optional>

#include "AssistantTools.h"
#include "LineDiff.h"

// A change the user has accepted, on its way into the editor.
struct AcceptedEdit {
    QString projectRoot;
    QString absolutePath;
    QString oldText; // what the user saw as the text before
    QString newText;
    bool newFile = false;
    // The file as it was just read and compared with oldText, so that it need
    // not be opened a second time. Empty for a new file, unset if the file was
    // open in the editor.
    std::optional<QByteArray> fileContent;
};

// What the approval needs from the editor. Called in the UI thread only.
class EditBuffers {
public:
    virtual ~EditBuffers() = default;

    // Text of an open file with "\n" at line ends, otherwise nullopt.
    virtual std::optional<QString> bufferText(const QString &absolutePath) const = 0;
    // Puts newText into the buffer as one undo step and leaves it unsaved,
    // opening the file first if needed. Changes nothing and returns false if
    // the buffer does not hold exactly oldText.
    virtual bool applyEdit(const AcceptedEdit &edit) = 0;
};

// Holds the changes assistants suggest until the user decides about them, one
// per file (docs/design/ai-actions-and-memory.md §2.9). accept() is the only
// way from a suggestion into a buffer, and nothing here writes to a file.
//
// Everything works on the text the user saw: if the buffer or the file differs
// from it, accepting changes nothing and the change becomes a Conflict.
//
// No UI. Lives in the UI thread; files are read, and texts matched and
// compared, in a worker. Requests are handled one after the other, so a change
// always builds on the one before it.
class EditApproval : public QObject {
    Q_OBJECT

public:
    enum class State {
        Ready,    // can be accepted
        Conflict, // the file has changed since
        Blocked   // the path cannot be used any more, e.g. it is now a link
    };
    struct Change {
        QString path; // relative to the project
        QString pluginId;
        State state = State::Ready;
        LineDiff diff;
        // Every diff gets a number of its own, also after a change was taken back
        // and suggested anew. The user accepts what they saw, so accept() wants
        // the number that was on screen.
        int revision = 0;
        bool newFile = false;
        bool affectsTools = false; // can change how tools behave, e.g. AGENTS.md
        // For a Conflict: update() can fit the change to the new text. Not
        // possible for a full replacement, or if that has failed already.
        bool canUpdate = false;
    };
    // Told whether the change is up for review, in words for the model.
    using Answer = std::function<void(const ToolResult &result)>;

    explicit EditApproval(EditBuffers *buffers, QObject *parent = nullptr);
    ~EditApproval() override;

    // Drops all changes: they belong to the project they were suggested for.
    // Answers that are still open are not given any more.
    void setProjectRoot(const QString &projectRoot);

    void propose(const EditProposal &proposal, Answer answer = {});
    QList<Change> pending() const;

    // All three do nothing if there is no such change.
    void accept(const QString &path, int revision);
    void reject(const QString &path); // everything suggested for this file
    void update(const QString &path);
    // Takes back what a cancelled or failed run has suggested and the user has not
    // decided yet. Suggestions of earlier runs for the same files come back.
    void discardRun(const QString &runId);

signals:
    void changed(); // pending() differs from before

private:
    struct Entry {
        Change change;
        QString absolutePath;
        QString base;   // text of the file before the changes
        QString result; // and after
        // Suggested since the last full replacement, if there was one.
        bool replaced = false;
        QList<TextEdit> edits;
        QString runId;                       // the last run that changed this entry
        std::shared_ptr<const Entry> before; // the entry before that run, if any
    };
    // A request in three parts: the first runs in the UI thread when its turn
    // comes, the second in the worker, the last in the UI thread again. An
    // empty part ends the request.
    using Finish = std::function<void()>;
    using Work = std::function<Finish()>;
    using Request = std::function<Work()>;

    void enqueue(Request request);
    void startNext();
    Entry *find(const QString &path);
    void remove(const QString &path);
    void setState(const QString &path, State state, bool canUpdate = false);

    EditBuffers *m_buffers;
    QString m_projectRoot;
    QList<Entry> m_entries;
    QQueue<Request> m_requests;
    bool m_busy = false;
    int m_lastRevision = 0; // never starts over, see Change::revision
    int m_generation = 0; // counts projects, to drop work for an old one
    QThreadPool m_pool;
};
