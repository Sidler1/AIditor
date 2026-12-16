#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

#include <expected>
#include <optional>

#include "Action.h"
#include "TemplateRenderer.h"

// What a plugin can do and the user has allowed it to, see
// PluginHost::runRights(). An action can only narrow this.
struct RunRights {
    bool tools = false; // the plugin can carry tool calls
    bool edit = false;
    bool memory = false;
};

// A note of the memory for one run.
struct PackageNote {
    QString id;
    int version = 1;
    QString scope; // "project" or "user"
    bool byUser = false;
    QString text;
};

// Everything one run is made from.
struct PackageInput {
    Action action;
    TemplateContext context;
    // Sent instead of the filled-in template if the user has changed the text.
    std::optional<QString> instruction;

    QString text; // of the open file, with "\n" at line ends
    QString languageId; // of the open file, an id of LanguageRegistry
    // The selection as indexes in text; both are the cursor if there is none.
    qsizetype selectionStart = 0;
    qsizetype selectionEnd = 0;
    // From ContextBuilder. Without it the open file is attached up to a fixed size.
    std::optional<QJsonArray> builtContext;

    QString run; // see PackageBuilder::newId()
    QString conversation;
    int turn = 1;
    QString model; // a name from the plugin; empty: the plugin decides
    RunRights rights;

    // Chosen, limited and sorted by the memory, see MemoryService::fillPackage().
    QList<PackageNote> notes;
    int omittedNotes = 0;
    QStringList memoryScopes; // where the assistant may suggest notes
};

// A text to attach, before it gets its frame.
struct ContextPart {
    int number = 1; // "ctx-1"; the task refers to it
    QString kind;
    qsizetype firstLine = 1;
    qsizetype lastLine = 1;
    bool reduced = false; // there is more of it
    QString text;
};

// One finished request for any assistant plugin.
struct RunPackage {
    static constexpr int kMaxToolCalls = 100;

    QString run;
    QStringList tools; // the names of params.tools, for PluginHost to enforce
    // The only file propose_edit may change, if the run is limited to one.
    std::optional<QString> editFile;
    QJsonObject params; // of "assistant.run"
};

// Builds the request "assistant.run": docs/design/ai-actions-and-memory.md,
// section 4. Plugins only pass its texts on, so all wording, framing and limits
// are here and nothing in here is about a vendor.
class PackageBuilder {
public:
    // Otherwise the reason why the run cannot be sent, for the user.
    static std::expected<RunPackage, QString> build(const PackageInput &input);

    // Why the editor lacks what the action needs, for the user; empty if it does not.
    static QString unmetNeed(const PackageInput &input);

    // One entry of params.context, with the framed and escaped text.
    static QJsonObject contextItem(const ContextPart &part, const TemplateContext &context);

    // A new random id such as "r-5x8b3jtq7w2m".
    static QString newId(QLatin1Char prefix);

    // For text inside of an <aiditor-…> frame: it can neither close the frame nor
    // open a new one. Everything else stays, so that edits match the file.
    static QString escapeText(QString text);
    static QString escapeAttribute(QString text);
};
