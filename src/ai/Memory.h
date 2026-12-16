#pragma once

#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>

#include <expected>
#include <optional>

// The notes an assistant gets to see, as plain data in the file format of
// docs/design/ai-actions-and-memory.md, section 3.3.

enum class MemoryScope { User, Project };
enum class MemoryOp { Create, Update, Archive, Restore, Pin, Unpin, Unlock, Revert };
// Could text from outside the project have influenced the conversation?
enum class OutsideContent { No, Unknown, Yes };

struct MemoryAuthor {
    QString plugin; // empty: the user
    QString model;
    QString run;
    QString approved; // "dialog" or "auto"; empty in a suggestion

    bool isUser() const
    {
        return plugin.isEmpty();
    }
};

// What an entry was after one change.
struct MemoryVersion {
    int version = 1;
    MemoryOp op = MemoryOp::Create;
    QString text;
    bool archived = false;
    bool pinned = false;
    QDateTime at;
    MemoryAuthor by;
    QString reason;
};

struct MemoryOrigin {
    QString channel; // "manual", "selection" or "assistant"
    QString file;    // selection
    QString plugin;  // these four: assistant
    QString model;
    QString conversation;
    QString run;
    OutsideContent outside = OutsideContent::No;
    QJsonArray outsideSources; // {"kind": "web", "label": "example.org"}

    void addOutside(OutsideContent content, const QJsonArray &sources);
};

struct MemoryEntry {
    static constexpr qsizetype kMaxHistory = 20;

    QString id;
    MemoryVersion current;
    QList<MemoryVersion> history; // oldest first
    bool userEdited = false;
    bool reviewed = true; // false: saved without a question, and not yet seen
    MemoryOrigin origin;
    QDateTime createdAt;
    QDateTime archivedAt; // invalid unless archived

    // An assistant can only suggest changes to it.
    bool isLocked() const
    {
        return current.pinned || userEdited;
    }
    // Moves the current state to the history and starts the next version as a copy.
    void startVersion(MemoryOp op, const MemoryAuthor &by, const QString &reason,
                      const QDateTime &at);
    void setArchived(bool archived); // of the version just started
};

// A change that waits for the user.
struct MemorySuggestion {
    QString id;
    MemoryOp op = MemoryOp::Create; // Create, Update or Archive
    QString entry;                  // these two: Update, Archive
    int baseVersion = 0;
    QString text; // Create, Update; may have hidden characters, which the user must see
    QString reason;
    QString because; // why it was not saved at once, such as "locked"
    QDateTime createdAt;
    MemoryAuthor by;
    QString conversation;
    OutsideContent outside = OutsideContent::Unknown;
    QJsonArray outsideSources;
};

// The content of one file.
struct MemoryDocument {
    MemoryScope scope = MemoryScope::User;
    qint64 revision = 0;
    QString root; // these two: project only
    QString rootInode;
    QList<MemoryEntry> entries;
    QList<MemorySuggestion> suggestions;

    // Otherwise what is wrong with it. One bad entry makes the whole file invalid.
    static std::expected<MemoryDocument, QString> parse(const QByteArray &bytes, MemoryScope scope);
    QByteArray toJson() const;

    const MemoryEntry *entry(const QString &id) const;
    MemoryEntry *entry(const QString &id);
    qsizetype activeEntries() const;
    qsizetype pinnedBytes() const; // of the active entries, in UTF-8
};

namespace MemoryNames {
QString of(MemoryScope scope);
QString of(MemoryOp op);
bool isEntryId(const QString &id);
} // namespace MemoryNames

// Checks on the text of an entry, section 3.7.
namespace MemoryText {
constexpr qsizetype kMaxLength = 600; // in characters, not QChars
constexpr qsizetype kMaxReason = 200;

qsizetype length(const QString &text);
// Trimmed, with "\n" at line ends.
QString normalized(const QString &text);
bool hasHidden(const QString &text);
// Without hidden characters, except for the three that some languages and emoji need.
QString cleaned(const QString &text);
// Catches mistakes. It is not a guarantee.
bool looksLikeSecret(const QString &text);
} // namespace MemoryText
