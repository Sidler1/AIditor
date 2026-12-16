#include "MemoryStore.h"

#include "PackageBuilder.h"
#include "TemplateStore.h"

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QLockFile>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QTimeZone>

#include <algorithm>
#include <limits>
#include <utility>

#ifdef Q_OS_UNIX
#include <sys/stat.h>
#endif

using Operation = MemoryProposal::Operation;

namespace {

constexpr int kLockTimeoutMs = 1000;
constexpr qsizetype kMaxLabel = 200; // of a name that comes from a plugin
constexpr QFileDevice::Permissions kPrivateFile = QFileDevice::ReadOwner | QFileDevice::WriteOwner;

const QString kUser = QStringLiteral("user");
const QString kSaved = QStringLiteral("saved");
const QString kNotFound = QStringLiteral("not_found");
const QString kConflict = QStringLiteral("version_conflict");
const QString kUnavailable = QStringLiteral("store_unavailable");
const QString kLocked =
    QStringLiteral("The memory folder cannot be written or is in use by another window.");

// Differs if a folder was deleted and created again at the same place.
QString inodeOf(const QString &path)
{
#ifdef Q_OS_UNIX
    struct stat info{};
    if (::stat(QFile::encodeName(path).constData(), &info) == 0)
        return QString::number(quint64(info.st_ino));
#endif
    return {};
}

QDateTime now()
{
    return QDateTime::fromSecsSinceEpoch(QDateTime::currentSecsSinceEpoch(), QTimeZone::UTC);
}

MemoryOp opOf(Operation operation)
{
    switch (operation) {
    case Operation::Add:
        return MemoryOp::Create;
    case Operation::Update:
        return MemoryOp::Update;
    case Operation::Archive:
        break;
    }
    return MemoryOp::Archive;
}

MemoryResult failure(const QString &code, const QString &message)
{
    return {false, code, message, {}};
}

// Why the user cannot save this text, or not without a warning.
std::optional<MemoryResult> problemOf(const QString &text, bool warningSeen)
{
    const QString cleaned = MemoryText::cleaned(text);
    if (cleaned.isEmpty() || MemoryText::length(cleaned) > MemoryText::kMaxLength) {
        return failure(QStringLiteral("invalid_arguments"),
                       QStringLiteral("A note must have 1 to 600 characters."));
    }
    if (warningSeen)
        return std::nullopt;
    if (MemoryText::looksLikeSecret(text)) {
        return failure(QStringLiteral("looks_like_secret"),
                       QStringLiteral("The text looks like a password or key."));
    }
    if (cleaned != MemoryText::normalized(text)) {
        return failure(QStringLiteral("hidden_characters"),
                       QStringLiteral("The text has hidden characters. They are removed."));
    }
    return std::nullopt;
}

// The limits of a scope only stop what makes it larger.
std::optional<MemoryResult> limitReached(const MemoryDocument &before, const MemoryDocument &after)
{
    if (after.activeEntries() >
        std::max<qsizetype>(before.activeEntries(), MemoryPolicy::kMaxActiveEntries)) {
        return failure(
            QStringLiteral("limit_reached"),
            QStringLiteral("There are already 300 notes. Archive or delete some first."));
    }
    if (after.pinnedBytes() > std::max(before.pinnedBytes(), MemoryPolicy::kMaxPinnedBytes)) {
        return failure(QStringLiteral("limit_reached"),
                       QStringLiteral("All pinned notes together can have 2 KiB of text."));
    }
    return std::nullopt;
}

QString messageFor(const QString &error, const MemoryEntry *entry)
{
    if (error == QLatin1String("invalid_arguments"))
        return QStringLiteral("The text must have 1 to 600 characters and the reason at most 200.");
    if (error == QLatin1String("memory_off"))
        return QStringLiteral("The memory is switched off.");
    if (error == QLatin1String("not_allowed"))
        return QStringLiteral("This task may not change the memory.");
    if (error == kNotFound)
        return QStringLiteral("There is no such note.");
    if (error == kConflict && entry) {
        return QStringLiteral("The note has changed. Current version %1: \"%2\" Send your change "
                              "again with version %1.")
            .arg(QString::number(entry->current.version), entry->current.text);
    }
    if (error == QLatin1String("looks_like_secret"))
        return QStringLiteral("The text looks like a password or key. Do not save such texts.");
    if (error == QLatin1String("rejected_before"))
        return QStringLiteral("The user has rejected this suggestion. Do not repeat it.");
    if (error == QLatin1String("limit_reached"))
        return QStringLiteral("No more notes or suggestions are possible at the moment.");
    return QStringLiteral("The memory cannot be changed at the moment.");
}

} // namespace

// Everything that touches files.
class MemoryStore::Worker {
public:
    explicit Worker(const QString &dataDir)
        : m_dataDir(dataDir)
        , m_folder(dataDir + QStringLiteral("/memory"))
    {}

    const MemorySnapshot &snapshot() const
    {
        return m_files;
    }

    void openProject(const QString &root)
    {
        m_root = root.isEmpty() ? QString() : QFileInfo(root).canonicalFilePath();
        read();
    }

    void read()
    {
        m_files = {};
        readFile(m_files.user, MemoryScope::User, m_folder + QStringLiteral("/user.json"));
        if (m_root.isEmpty())
            return;
        MemoryFile &file = m_files.project.emplace();
        readFile(
            file, MemoryScope::Project,
            QStringLiteral("%1/projects/%2.json").arg(m_folder, TemplateStore::projectKey(m_root)));
        const QString inode = inodeOf(m_root);
        MemoryDocument &document = file.document;
        if (document.revision == 0) {
            document.root = m_root;
            document.rootInode = inode;
        } else if (file.error.isEmpty()) {
            file.needsConfirmation =
                document.root != m_root ||
                (!document.rootInode.isEmpty() && !inode.isEmpty() && document.rootInode != inode);
        }
    }

    ToolResult call(const MemoryProposal &call, const MemoryRun &run)
    {
        read();
        MemoryDecision decision = decide(call, run);
        if (!changes(decision))
            return refuse(call, run, decision);

        // Nobody else changes the files from here on, so decide on what is there now.
        const std::unique_ptr<QLockFile> lock = lockFiles();
        if (!lock)
            return refuse(call, run, {MemoryDecision::Kind::Refuse, kUnavailable, {}});
        read();
        decision = decide(call, run);
        if (!changes(decision))
            return refuse(call, run, decision);
        return carryOut(call, run, decision);
    }

    void finishRun(const QString &runId)
    {
        m_unlogged += m_runs.take(runId).refused;
        logRefused();
    }

    void finishAllRuns()
    {
        for (const Run &run : std::exchange(m_runs, {}))
            m_unlogged += run.refused;
        logRefused();
    }

    MemoryResult add(MemoryScope scope, const QString &text, const QString &file, bool warningSeen)
    {
        if (const auto problem = problemOf(text, warningSeen))
            return *problem;
        return underLock([&] {
            MemoryFile *target = fileOf(scope);
            if (!target)
                return failure(kNotFound, QStringLiteral("No project is open."));
            MemoryOrigin origin;
            origin.channel =
                file.isEmpty() ? QStringLiteral("manual") : QStringLiteral("selection");
            origin.file = file;
            MemoryDocument changed = target->document;
            const MemoryEntry &entry = addByUser(changed, text, origin);
            return commit(
                {{target, changed, line(scope, MemoryNames::of(MemoryOp::Create), entry)}},
                entry.id);
        });
    }

    // Starts a new version unless change returns a result, which is then the outcome.
    // before has the full history: the new version may push an old one out.
    using Change =
        std::function<std::optional<MemoryResult>(MemoryEntry &entry, const MemoryEntry &before)>;
    MemoryResult changeEntry(const QString &id, int version, MemoryOp op, const Change &change)
    {
        return underLock([&] {
            MemoryFile *target = fileWith(id);
            if (!target)
                return missing();
            MemoryDocument changed = target->document;
            MemoryEntry &entry = *changed.entry(id);
            if (const auto problem = checkState(entry, version, op))
                return *problem;
            entry.startVersion(op, {}, {}, now());
            entry.reviewed = true; // the user has seen it
            if (const auto result = change(entry, *target->document.entry(id)))
                return *result;
            return commit({{target, changed, line(changed.scope, MemoryNames::of(op), entry)}}, id);
        });
    }

    MemoryResult moveToOtherScope(const QString &id, int version)
    {
        return underLock([&] {
            MemoryFile *from = fileWith(id);
            if (!from)
                return missing();
            MemoryFile *to = fileOf(from->document.scope == MemoryScope::User ? MemoryScope::Project
                                                                              : MemoryScope::User);
            if (!to)
                return failure(kNotFound, QStringLiteral("No project is open."));
            MemoryDocument source = from->document;
            MemoryEntry &old = *source.entry(id);
            if (const auto problem = checkState(old, version, MemoryOp::Archive))
                return *problem;
            MemoryDocument target = to->document;
            MemoryOrigin origin;
            origin.channel = QStringLiteral("manual");
            const MemoryEntry &entry = addByUser(target, old.current.text, origin);
            old.startVersion(MemoryOp::Archive, {}, {}, now());
            old.setArchived(true);
            old.reviewed = true;
            // The new entry first: a failure in between leaves a copy and loses nothing.
            return commit(
                {{to, target, line(target.scope, MemoryNames::of(MemoryOp::Create), entry)},
                 {from, source, line(source.scope, MemoryNames::of(MemoryOp::Archive), old)}},
                entry.id);
        });
    }

    MemoryResult keep(const QString &id, int version)
    {
        return underLock([&] {
            MemoryFile *target = fileWith(id);
            if (!target)
                return missing();
            MemoryDocument changed = target->document;
            MemoryEntry &entry = *changed.entry(id);
            if (entry.current.version != version)
                return conflict();
            if (std::exchange(entry.reviewed, true))
                return unchanged(id);
            return commit({{target, changed, line(changed.scope, QStringLiteral("keep"), entry)}},
                          id);
        });
    }

    MemoryResult remove(const QString &id)
    {
        return underLock([&] {
            MemoryFile *target = fileWith(id);
            if (!target)
                return missing();
            MemoryDocument changed = target->document;
            const MemoryLogLine entryLine =
                line(changed.scope, QStringLiteral("delete"), *changed.entry(id));
            changed.entries.removeIf([&id](const MemoryEntry &entry) { return entry.id == id; });
            changed.suggestions.removeIf(
                [&id](const MemorySuggestion &suggestion) { return suggestion.entry == id; });
            return commit({{target, changed, entryLine}}, id);
        });
    }

    MemoryResult removeOlderVersions(const QString &id)
    {
        return underLock([&] {
            MemoryFile *target = fileWith(id);
            if (!target)
                return missing();
            MemoryDocument changed = target->document;
            MemoryEntry &entry = *changed.entry(id);
            if (entry.history.isEmpty())
                return unchanged(id);
            entry.history.clear();
            return commit(
                {{target, changed, line(changed.scope, QStringLiteral("delete_versions"), entry)}},
                id);
        });
    }

    MemoryResult acceptSuggestion(const QString &id, int shownVersion,
                                  const std::optional<QString> &text, bool warningSeen)
    {
        return underLock([&] {
            const auto [target, suggestion] = findSuggestion(id);
            if (!target)
                return missingSuggestion();
            MemoryDocument changed = target->document;
            if (suggestion.op != MemoryOp::Create) {
                const MemoryEntry *entry = changed.entry(suggestion.entry);
                if (!entry)
                    return missing();
                if (const auto problem = checkState(*entry, shownVersion, suggestion.op))
                    return *problem;
            }
            MemorySuggestion accepted = suggestion;
            bool edited = false;
            if (suggestion.op != MemoryOp::Archive) {
                accepted.text = text.value_or(suggestion.text);
                if (const auto problem = problemOf(accepted.text, warningSeen))
                    return *problem;
                edited = MemoryText::cleaned(accepted.text) != MemoryText::cleaned(suggestion.text);
            }
            MemoryEntry &entry = apply(changed, accepted, QStringLiteral("dialog"));
            entry.userEdited = entry.userEdited || edited;
            changed.suggestions.removeIf(
                [&id](const MemorySuggestion &other) { return other.id == id; });
            MemoryLogLine accept = line(changed.scope, suggestion);
            accept.entry = entry.id;
            accept.version = entry.current.version;
            accept.result = QStringLiteral("accepted");
            return commit({{target, changed, accept}}, entry.id);
        });
    }

    MemoryResult rejectSuggestion(const QString &id)
    {
        return underLock([&] {
            const auto [target, suggestion] = findSuggestion(id);
            if (!target)
                return missingSuggestion();
            MemoryDocument changed = target->document;
            changed.suggestions.removeIf(
                [&id](const MemorySuggestion &other) { return other.id == id; });
            MemoryLogLine reject = line(changed.scope, suggestion);
            reject.result = QStringLiteral("rejected");
            const MemoryResult result = commit({{target, changed, reject}}, suggestion.entry);
            if (result.ok) {
                m_rejected.insert(
                    repeatKey(target->path, suggestion.op, suggestion.entry, suggestion.text));
            }
            return result;
        });
    }

    MemoryResult confirmProject()
    {
        return underLock([&] {
            if (!m_files.project || !m_files.project->needsConfirmation)
                return unchanged({});
            MemoryFile *target = &*m_files.project;
            MemoryDocument changed = target->document;
            changed.root = m_root;
            changed.rootInode = inodeOf(m_root);
            MemoryLogLine confirm = line(MemoryScope::Project);
            confirm.op = QStringLiteral("confirm_project");
            confirm.by = kUser;
            confirm.result = kSaved;
            const MemoryResult result = commit({{target, changed, confirm}}, {});
            target->needsConfirmation = !result.ok;
            return result;
        });
    }

    QList<MemoryLogLine> readLog(qsizetype limit) const
    {
        return MemoryLog::read(logPath(), limit);
    }

private:
    struct Run {
        int saved = 0;
        int suggested = 0;
        QList<MemoryLogLine> refused;
    };
    struct Write {
        MemoryFile *file;
        MemoryDocument changed;
        MemoryLogLine line;
    };

    // Lines that cannot be written are kept for the next time.
    void logRefused()
    {
        if (m_unlogged.isEmpty())
            return;
        const std::unique_ptr<QLockFile> lock = lockFiles();
        if (lock && MemoryLog::append(logPath(), m_unlogged))
            m_unlogged.clear();
    }

    QString logPath() const
    {
        return m_folder + QStringLiteral("/log.jsonl");
    }

    void readFile(MemoryFile &file, MemoryScope scope, const QString &path) const
    {
        file.path = path;
        file.document.scope = scope;
        QFile source(path);
        if (!source.exists())
            return;
        if (!source.open(QIODevice::ReadOnly)) {
            file.error = QStringLiteral("cannot be read: %1").arg(source.errorString());
            return;
        }
        if (auto parsed = MemoryDocument::parse(source.readAll(), scope))
            file.document = *parsed;
        else
            file.error = parsed.error();
    }

    // One lock for all files, so that a change of two and its log belong together.
    std::unique_ptr<QLockFile> lockFiles() const
    {
        const QString projects = m_folder + QStringLiteral("/projects");
        const bool newData = !QFileInfo::exists(m_dataDir);
        if (!QDir().mkpath(projects))
            return nullptr;
        constexpr QFileDevice::Permissions kPrivateFolder = kPrivateFile | QFileDevice::ExeOwner;
        if (newData)
            QFile::setPermissions(m_dataDir, kPrivateFolder);
        if (!QFile::setPermissions(m_folder, kPrivateFolder) ||
            !QFile::setPermissions(projects, kPrivateFolder))
            return nullptr;
        auto lock = std::make_unique<QLockFile>(m_folder + QStringLiteral("/memory.lock"));
        return lock->tryLock(kLockTimeoutMs) ? std::move(lock) : nullptr;
    }

    template <typename Body>
    MemoryResult underLock(Body body)
    {
        const std::unique_ptr<QLockFile> lock = lockFiles();
        if (!lock)
            return failure(kUnavailable, kLocked);
        read();
        return body();
    }

    MemoryFile *fileOf(MemoryScope scope)
    {
        if (scope == MemoryScope::User)
            return &m_files.user;
        return m_files.project ? &*m_files.project : nullptr;
    }

    MemoryFile *fileWith(const QString &id)
    {
        for (MemoryScope scope : {MemoryScope::User, MemoryScope::Project}) {
            MemoryFile *file = fileOf(scope);
            if (file && file->document.entry(id))
                return file;
        }
        return nullptr;
    }

    std::pair<MemoryFile *, MemorySuggestion> findSuggestion(const QString &id)
    {
        for (MemoryScope scope : {MemoryScope::User, MemoryScope::Project}) {
            MemoryFile *file = fileOf(scope);
            if (!file)
                continue;
            for (const MemorySuggestion &suggestion : std::as_const(file->document.suggestions)) {
                if (suggestion.id == id)
                    return {file, suggestion};
            }
        }
        return {};
    }

    // The file whose mode and limits apply to the call; null if there is none.
    MemoryFile *fileFor(const MemoryProposal &call)
    {
        if (call.operation != Operation::Add)
            return fileWith(call.entryId);
        return fileOf(call.scope == QLatin1String("user") ? MemoryScope::User
                                                          : MemoryScope::Project);
    }

    static bool changes(const MemoryDecision &decision)
    {
        return decision.kind == MemoryDecision::Kind::Suggest ||
               decision.kind == MemoryDecision::Kind::Save;
    }

    MemoryDecision decide(const MemoryProposal &call, const MemoryRun &run)
    {
        const Run known = m_runs.value(call.runId);
        MemoryFacts facts;
        facts.mayPropose = run.mayPropose;
        facts.outside = call.outsideContentSeen ? OutsideContent::Yes : run.outside;
        facts.savedInRun = known.saved;
        facts.suggestedInRun = known.suggested;
        const MemoryFile *file = fileFor(call);
        if (!file) {
            // An unknown entry has no scope. A new one has, but no project is open.
            facts.mode = call.operation == Operation::Add ? MemoryMode::Off
                                                          : std::max(run.userMode, run.projectMode);
            return MemoryPolicy::decide(call, {}, facts);
        }
        if (!file->needsConfirmation) {
            facts.mode = file->document.scope == MemoryScope::User ? run.userMode : run.projectMode;
        }
        facts.rejectedBefore = m_rejected.contains(
            repeatKey(file->path, opOf(call.operation), call.entryId, call.text));
        return MemoryPolicy::decide(call, file->document, facts);
    }

    static QString repeatKey(const QString &path, MemoryOp op, const QString &entry,
                             const QString &text)
    {
        return QStringList{path, MemoryNames::of(op), entry, MemoryText::cleaned(text)}.join(
            QChar(0));
    }

    // Nothing is changed. The refusal is logged when the run ends, equal ones once.
    ToolResult refuse(const MemoryProposal &call, const MemoryRun &run,
                      const MemoryDecision &decision)
    {
        const MemoryFile *file = fileFor(call);
        const bool duplicate = decision.kind == MemoryDecision::Kind::Duplicate;
        MemoryLogLine refused =
            line(file ? file->document.scope
                      : (call.scope == QLatin1String("project") ? MemoryScope::Project
                                                                : MemoryScope::User));
        refused.op = MemoryNames::of(opOf(call.operation));
        refused.by = call.pluginId;
        refused.run = call.runId;
        refused.conversation = run.conversation;
        refused.result = duplicate ? QStringLiteral("duplicate") : decision.reason;
        // The id comes from the model, so it could be any text.
        const QString id = duplicate ? decision.entry : call.entryId;
        if (MemoryNames::isEntryId(id))
            refused.entry = id;
        refused.version = int(std::min<qint64>(call.version, std::numeric_limits<int>::max()));

        QList<MemoryLogLine> &lines = m_runs[call.runId].refused;
        const auto same = std::find_if(lines.begin(), lines.end(), [&](const MemoryLogLine &known) {
            return known.isSameAs(refused);
        });
        if (same == lines.end())
            lines.append(refused);
        else
            ++same->count;

        if (duplicate) {
            return ToolResult::success(QStringLiteral("duplicate"),
                                       QStringLiteral("Already saved as %1.").arg(decision.entry));
        }
        return ToolResult::error(
            decision.reason,
            messageFor(decision.reason, file ? file->document.entry(call.entryId) : nullptr));
    }

    ToolResult carryOut(const MemoryProposal &call, const MemoryRun &run,
                        const MemoryDecision &decision)
    {
        MemoryFile *file = fileFor(call);
        MemoryDocument changed = file->document;
        MemorySuggestion suggestion;
        suggestion.id = PackageBuilder::newId(QLatin1Char('p'));
        suggestion.op = opOf(call.operation);
        if (suggestion.op != MemoryOp::Create) {
            suggestion.entry = call.entryId;
            suggestion.baseVersion = int(call.version);
        }
        if (suggestion.op != MemoryOp::Archive)
            suggestion.text = MemoryText::normalized(call.text);
        suggestion.reason = MemoryText::cleaned(call.reason);
        suggestion.because = decision.reason;
        suggestion.createdAt = now();
        suggestion.by = {
            call.pluginId, MemoryText::cleaned(run.model).left(kMaxLabel), call.runId, {}};
        suggestion.conversation = run.conversation;
        suggestion.outside = call.outsideContentSeen ? OutsideContent::Yes : run.outside;
        MemoryOrigin sources;
        sources.addOutside(suggestion.outside, run.outsideSources);
        suggestion.outsideSources = sources.outsideSources;

        MemoryLogLine entryLine = line(changed.scope, suggestion);
        entryLine.by = call.pluginId;
        const bool save = decision.kind == MemoryDecision::Kind::Save;
        QString id;
        if (save) {
            MemoryEntry &entry = apply(changed, suggestion, QStringLiteral("auto"));
            entry.reviewed = false;
            id = entry.id;
            entryLine.entry = id;
            entryLine.version = entry.current.version;
            entryLine.result = kSaved;
        } else {
            changed.suggestions.append(suggestion);
            entryLine.result = QStringLiteral("proposal");
            entryLine.because = decision.reason;
        }
        // Without a log line there is no change by an assistant.
        if (!MemoryLog::append(logPath(), {entryLine}) || !writeFile(*file, changed))
            return refuse(call, run, {MemoryDecision::Kind::Refuse, kUnavailable, {}});

        Run &counts = m_runs[call.runId];
        ++(save ? counts.saved : counts.suggested);
        if (!save) {
            return ToolResult::success(QStringLiteral("suggested"),
                                       QStringLiteral("Suggested, not active yet."));
        }
        return ToolResult::success(kSaved, suggestion.op == MemoryOp::Archive
                                               ? QStringLiteral("Archived.")
                                               : QStringLiteral("Saved as %1.").arg(id));
    }

    // Carries out what an assistant wanted. The entry must exist, except for a new one.
    MemoryEntry &apply(MemoryDocument &document, const MemorySuggestion &change,
                       const QString &approved) const
    {
        MemoryAuthor by = change.by;
        by.approved = approved;
        const QDateTime at = now();
        if (change.op == MemoryOp::Create) {
            MemoryEntry entry;
            entry.id = newEntryId();
            entry.createdAt = at;
            entry.current.at = at;
            entry.current.by = by;
            entry.current.reason = change.reason;
            entry.current.text = MemoryText::cleaned(change.text);
            entry.origin.channel = QStringLiteral("assistant");
            entry.origin.plugin = by.plugin;
            entry.origin.model = by.model;
            entry.origin.run = by.run;
            entry.origin.conversation = change.conversation;
            entry.origin.addOutside(change.outside, change.outsideSources);
            document.entries.append(entry);
            return document.entries.last();
        }
        MemoryEntry &entry = *document.entry(change.entry);
        entry.startVersion(change.op, by, change.reason, at);
        entry.reviewed = true;
        if (change.op == MemoryOp::Archive) {
            entry.setArchived(true);
        } else {
            entry.current.text = MemoryText::cleaned(change.text);
            entry.origin.addOutside(change.outside, change.outsideSources);
        }
        return entry;
    }

    const MemoryEntry &addByUser(MemoryDocument &document, const QString &text,
                                 const MemoryOrigin &origin) const
    {
        MemoryEntry entry;
        entry.id = newEntryId();
        entry.createdAt = now();
        entry.current.at = entry.createdAt;
        entry.current.text = MemoryText::cleaned(text);
        entry.userEdited = true;
        entry.origin = origin;
        document.entries.append(entry);
        return document.entries.constLast();
    }

    QString newEntryId() const
    {
        QString id;
        do {
            id = PackageBuilder::newId(QLatin1Char('m'));
        } while (m_files.user.document.entry(id) ||
                 (m_files.project && m_files.project->document.entry(id)));
        return id;
    }

    // Whether the user can do this with the entry.
    static std::optional<MemoryResult> checkState(const MemoryEntry &entry, int version,
                                                  MemoryOp op)
    {
        if (entry.current.version != version)
            return conflict();
        if (op == MemoryOp::Restore && !entry.current.archived)
            return unchanged(entry.id);
        if (op != MemoryOp::Restore && op != MemoryOp::Revert && entry.current.archived) {
            return failure(QStringLiteral("archived"),
                           QStringLiteral("The note is in the archive. Restore it first."));
        }
        return std::nullopt;
    }

    static MemoryResult unchanged(const QString &id)
    {
        return {true, QStringLiteral("unchanged"), {}, id};
    }
    static MemoryResult conflict()
    {
        return failure(kConflict, QStringLiteral("The note has changed in the meantime."));
    }
    static MemoryResult missingSuggestion()
    {
        return failure(kNotFound, QStringLiteral("The suggestion does not exist any more."));
    }
    MemoryResult missing() const
    {
        for (const MemoryFile *file :
             {&m_files.user, m_files.project ? &*m_files.project : nullptr}) {
            if (file && !file->error.isEmpty())
                return damaged(*file);
        }
        return failure(kNotFound, QStringLiteral("The note does not exist any more."));
    }
    static MemoryResult damaged(const MemoryFile &file)
    {
        return failure(kUnavailable, QStringLiteral("%1 %2").arg(file.path, file.error));
    }

    MemoryLogLine line(MemoryScope scope) const
    {
        MemoryLogLine line;
        line.at = now();
        line.scope = scope;
        if (scope == MemoryScope::Project && !m_root.isEmpty())
            line.project = TemplateStore::projectKey(m_root);
        return line;
    }
    // Something the user has done to an entry.
    MemoryLogLine line(MemoryScope scope, const QString &op, const MemoryEntry &entry) const
    {
        MemoryLogLine result = line(scope);
        result.op = op;
        result.entry = entry.id;
        result.version = entry.current.version;
        result.by = kUser;
        result.result = kSaved;
        return result;
    }
    // What the user has decided about a suggestion.
    MemoryLogLine line(MemoryScope scope, const MemorySuggestion &suggestion) const
    {
        MemoryLogLine result = line(scope);
        result.op = MemoryNames::of(suggestion.op);
        result.entry = suggestion.entry;
        result.version = suggestion.baseVersion;
        result.by = kUser;
        result.run = suggestion.by.run;
        result.conversation = suggestion.conversation;
        return result;
    }

    // Saves changes of the user. They are also made if they cannot be logged:
    // a full disk must not keep anybody from deleting a note.
    MemoryResult commit(const QList<Write> &writes, const QString &entry)
    {
        QList<MemoryLogLine> lines;
        for (const Write &write : writes) {
            if (!write.file->error.isEmpty())
                return damaged(*write.file);
            if (const auto problem = limitReached(write.file->document, write.changed))
                return *problem;
            lines.append(write.line);
        }
        MemoryResult result{true, kSaved, {}, entry};
        if (!MemoryLog::append(logPath(), lines))
            result.message = QStringLiteral("The change could not be written to the log.");
        for (const Write &write : writes) {
            if (!writeFile(*write.file, write.changed)) {
                return failure(kUnavailable,
                               QStringLiteral("%1 cannot be written.").arg(write.file->path));
            }
        }
        return result;
    }

    static bool writeFile(MemoryFile &file, MemoryDocument changed)
    {
        if (!file.error.isEmpty())
            return false;
        ++changed.revision;
        QSaveFile output(file.path);
        const QByteArray bytes = changed.toJson();
        if (!output.open(QIODevice::WriteOnly) || !output.setPermissions(kPrivateFile) ||
            output.write(bytes) != bytes.size() || !output.commit())
            return false;
        file.document = changed;
        return true;
    }

    QString m_dataDir;
    QString m_folder;
    QString m_root; // canonical; empty without a project
    MemorySnapshot m_files;
    QHash<QString, Run> m_runs;
    QList<MemoryLogLine> m_unlogged; // refusals of finished runs
    QSet<QString> m_rejected;        // by repeatKey(); never written to a file
};

MemoryStore::MemoryStore(const QString &dataDir, QObject *parent)
    : QObject(parent)
    , m_worker(std::make_unique<Worker>(dataDir))
{
    m_pool.setMaxThreadCount(1);
}

MemoryStore::~MemoryStore()
{
    m_pool.start([this] { m_worker->finishAllRuns(); });
    m_pool.waitForDone(); // the worker posts its results to this object
}

QString MemoryStore::defaultDataDir()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) +
           QStringLiteral("/AIditor");
}

void MemoryStore::post(const std::function<std::function<void()>(Worker &)> &work)
{
    m_pool.start([this, work] {
        const std::function<void()> finish = work(*m_worker);
        QMetaObject::invokeMethod(
            this,
            [this, finish, snapshot = m_worker->snapshot()] {
                m_snapshot = snapshot;
                emit updated();
                if (finish)
                    finish();
            },
            Qt::QueuedConnection);
    });
}

void MemoryStore::postChange(const std::function<MemoryResult(Worker &)> &change, const Done &done)
{
    post([change, done](Worker &worker) -> std::function<void()> {
        const MemoryResult result = change(worker);
        return [done, result] {
            if (done)
                done(result);
        };
    });
}

void MemoryStore::openProject(const QString &root)
{
    post([root](Worker &worker) -> std::function<void()> {
        worker.openProject(root);
        return {};
    });
}

void MemoryStore::refresh()
{
    post([](Worker &worker) -> std::function<void()> {
        worker.read();
        return {};
    });
}

void MemoryStore::assistantCall(const MemoryProposal &call, const RunSource &run,
                                const Answer &answer)
{
    post([call, run, answer](Worker &worker) -> std::function<void()> {
        const ToolResult result = worker.call(call, run());
        return [answer, result] {
            if (answer)
                answer(result);
        };
    });
}

void MemoryStore::finishRun(const QString &runId)
{
    post([runId](Worker &worker) -> std::function<void()> {
        worker.finishRun(runId);
        return {};
    });
}

void MemoryStore::add(MemoryScope scope, const QString &text, const QString &file, bool warningSeen,
                      const Done &done)
{
    postChange([=](Worker &worker) { return worker.add(scope, text, file, warningSeen); }, done);
}

void MemoryStore::edit(const QString &id, int version, const QString &text, bool warningSeen,
                       const Done &done)
{
    const auto change = [=](MemoryEntry &entry,
                            const MemoryEntry &) -> std::optional<MemoryResult> {
        const QString cleaned = MemoryText::cleaned(text);
        if (const auto problem = problemOf(text, warningSeen))
            return problem;
        if (entry.current.text == cleaned)
            return MemoryResult{true, QStringLiteral("unchanged"), {}, entry.id};
        entry.current.text = cleaned;
        entry.userEdited = true;
        return std::nullopt;
    };
    postChange(
        [=](Worker &worker) { return worker.changeEntry(id, version, MemoryOp::Update, change); },
        done);
}

void MemoryStore::archive(const QString &id, int version, const Done &done)
{
    const auto change = [](MemoryEntry &entry, const MemoryEntry &) -> std::optional<MemoryResult> {
        entry.setArchived(true);
        return std::nullopt;
    };
    postChange(
        [=](Worker &worker) { return worker.changeEntry(id, version, MemoryOp::Archive, change); },
        done);
}

void MemoryStore::restore(const QString &id, int version, bool warningSeen, const Done &done)
{
    const auto change = [=](MemoryEntry &entry,
                            const MemoryEntry &) -> std::optional<MemoryResult> {
        entry.setArchived(false);
        entry.userEdited = true;
        return problemOf(entry.current.text, warningSeen);
    };
    postChange(
        [=](Worker &worker) { return worker.changeEntry(id, version, MemoryOp::Restore, change); },
        done);
}

void MemoryStore::setPinned(const QString &id, int version, bool pinned, const Done &done)
{
    const auto change = [=](MemoryEntry &entry,
                            const MemoryEntry &) -> std::optional<MemoryResult> {
        if (std::exchange(entry.current.pinned, pinned) == pinned)
            return MemoryResult{true, QStringLiteral("unchanged"), {}, entry.id};
        return std::nullopt;
    };
    const MemoryOp op = pinned ? MemoryOp::Pin : MemoryOp::Unpin;
    postChange([=](Worker &worker) { return worker.changeEntry(id, version, op, change); }, done);
}

void MemoryStore::unlock(const QString &id, int version, const Done &done)
{
    const auto change = [](MemoryEntry &entry, const MemoryEntry &) -> std::optional<MemoryResult> {
        if (!std::exchange(entry.userEdited, false))
            return MemoryResult{true, QStringLiteral("unchanged"), {}, entry.id};
        return std::nullopt;
    };
    postChange(
        [=](Worker &worker) { return worker.changeEntry(id, version, MemoryOp::Unlock, change); },
        done);
}

void MemoryStore::revert(const QString &id, int version, int toVersion, bool warningSeen,
                         const Done &done)
{
    const auto change = [=](MemoryEntry &entry,
                            const MemoryEntry &before) -> std::optional<MemoryResult> {
        const auto older = std::find_if(
            before.history.cbegin(), before.history.cend(),
            [toVersion](const MemoryVersion &known) { return known.version == toVersion; });
        if (older == before.history.cend())
            return failure(kNotFound, QStringLiteral("This version does not exist any more."));
        entry.current.text = older->text;
        entry.setArchived(false);
        entry.userEdited = true;
        return problemOf(entry.current.text, warningSeen);
    };
    postChange(
        [=](Worker &worker) { return worker.changeEntry(id, version, MemoryOp::Revert, change); },
        done);
}

void MemoryStore::moveToOtherScope(const QString &id, int version, const Done &done)
{
    postChange([=](Worker &worker) { return worker.moveToOtherScope(id, version); }, done);
}

void MemoryStore::keep(const QString &id, int version, const Done &done)
{
    postChange([=](Worker &worker) { return worker.keep(id, version); }, done);
}

void MemoryStore::remove(const QString &id, const Done &done)
{
    postChange([=](Worker &worker) { return worker.remove(id); }, done);
}

void MemoryStore::removeOlderVersions(const QString &id, const Done &done)
{
    postChange([=](Worker &worker) { return worker.removeOlderVersions(id); }, done);
}

void MemoryStore::acceptSuggestion(const QString &id, int shownVersion,
                                   const std::optional<QString> &text, bool warningSeen,
                                   const Done &done)
{
    postChange(
        [=](Worker &worker) {
            return worker.acceptSuggestion(id, shownVersion, text, warningSeen);
        },
        done);
}

void MemoryStore::rejectSuggestion(const QString &id, const Done &done)
{
    postChange([=](Worker &worker) { return worker.rejectSuggestion(id); }, done);
}

void MemoryStore::confirmProject(const Done &done)
{
    postChange([](Worker &worker) { return worker.confirmProject(); }, done);
}

void MemoryStore::readLog(qsizetype limit,
                          const std::function<void(const QList<MemoryLogLine> &lines)> &done)
{
    post([limit, done](Worker &worker) -> std::function<void()> {
        return [done, lines = worker.readLog(limit)] { done(lines); };
    });
}
