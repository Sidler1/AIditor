#pragma once

#include "Memory.h"

// One decision about the memory. Never contains the text of a note.
struct MemoryLogLine {
    QDateTime at;
    MemoryScope scope = MemoryScope::User;
    QString project; // the key of the project; project scope only
    QString op;
    QString entry;   // empty if there is none
    int version = 0; // 0 if there is none
    QString by;      // the plugin, or "user"
    QString run;
    QString conversation;
    QString result;
    QString because; // of a suggestion
    int count = 1;   // of equal refusals in one run

    bool isSameAs(const MemoryLogLine &other) const; // apart from time and count
    QByteArray toJson() const;
    static std::optional<MemoryLogLine> fromJson(const QByteArray &line);
};

// The change log, docs/design/ai-actions-and-memory.md, section 3.9. Lines are
// only ever added. The full file becomes log.1.jsonl and replaces the one before.
namespace MemoryLog {
constexpr qint64 kMaxBytes = 1024 * 1024;

// The caller holds the lock of the memory. Writes all lines or none.
bool append(const QString &path, const QList<MemoryLogLine> &lines);

// The latest lines, newest first. Leaves out what is no valid line.
QList<MemoryLogLine> read(const QString &path, qsizetype limit);
} // namespace MemoryLog
