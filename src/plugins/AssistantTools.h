#pragma once

#include <QJsonObject>
#include <QList>
#include <QString>

#include <atomic>
#include <expected>
#include <optional>

// Answer to one tool call, see docs/design/ai-actions-and-memory.md §4.5. The
// text is written for the model, so it is English and not translated.
struct ToolResult {
    bool ok = false;
    QString code; // e.g. "ok", "suggested", "path_refused"
    QString text;

    static ToolResult success(const QString &code, const QString &text)
    {
        return {true, code, text};
    }
    static ToolResult error(const QString &code, const QString &text)
    {
        return {false, code, text};
    }
    static ToolResult suggested(const QString &path)
    {
        return success(
            QStringLiteral("suggested"),
            QStringLiteral("Suggested. The user will review the change to %1.").arg(path));
    }
};

struct TextEdit {
    QString oldText;
    QString newText;
};

// A change an assistant suggests. Nothing has been written, and the edits have
// not been matched against the file: that needs the editor buffers and is the
// job of whoever shows the review.
struct EditProposal {
    QString pluginId;
    QString runId;
    QString path; // relative to the project root, links resolved
    // Checked when the call arrived. Resolve path again before writing, since
    // a plugin may have swapped a folder for a link in the meantime.
    QString absolutePath;
    // Exactly one of the two is set.
    std::optional<QString> content; // complete new text, also for a new file
    QList<TextEdit> edits;
};

// A change to the memory an assistant suggests. Only the form is checked; mode,
// limits, locks, secrets and hidden characters are for the core to decide.
struct MemoryProposal {
    enum class Operation { Add, Update, Archive };

    QString pluginId;
    QString runId;
    Operation operation = Operation::Add;
    QString scope;      // add: "project" or "user"
    QString entryId;    // update, archive
    qint64 version = 0; // update, archive
    QString text;       // add, update; trimmed
    QString reason;
    // The plugin reported web, MCP or shell output earlier in this run or with
    // this call. Only its own word: false does not prove anything.
    bool outsideContentSeen = false;
};

struct ToolOutcome {
    // Final, unless there is a proposal: then the core has to answer.
    ToolResult result;
    std::optional<EditProposal> edit;
    std::optional<MemoryProposal> memory;
};

// A project file, decoded by the rules of the editor.
struct ProjectText {
    bool exists = false; // false: the file is missing and the rest is empty
    QByteArray bytes;
    QString text; // "\n" at line ends, without a byte order mark
};

// The tools of assistant.toolCall. No UI, no shared state and no writes; reads
// files, so call run() outside the UI thread.
class AssistantTools {
public:
    // Permission the manifest needs for a tool; empty if there is no such tool.
    static QString requiredPermission(const QString &tool);

    // Every path goes through PathConfinement. cancelled ends a long listing
    // early; the outcome is meaningless then.
    static ToolOutcome run(const QString &projectRoot, const QString &tool,
                           const QJsonObject &arguments, const std::atomic_bool &cancelled);

    // The file of an EditProposal. Resolves path again and refuses it unless it
    // still leads to absolutePath. The text is for the user, not for a plugin:
    // unlike read_file this also reads files that may contain secrets.
    static std::expected<ProjectText, ToolResult> readForReview(const QString &projectRoot,
                                                                const QString &path,
                                                                const QString &absolutePath);

    // Files read_file refuses, such as .env (path relative to the project).
    static bool mayContainSecrets(const QString &path);
};
