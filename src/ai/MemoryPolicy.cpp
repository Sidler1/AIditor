#include "MemoryPolicy.h"

#include <algorithm>
#include <tuple>
#include <utility>

using Operation = MemoryProposal::Operation;

namespace {

bool isValid(const MemoryProposal &call)
{
    if (call.pluginId.isEmpty() || call.runId.isEmpty() ||
        MemoryText::length(call.reason) > MemoryText::kMaxReason)
        return false;
    if (call.operation == Operation::Add
            ? call.scope != QLatin1String("project") && call.scope != QLatin1String("user")
            : call.entryId.isEmpty() || call.version < 1)
        return false;
    return call.operation == Operation::Archive ||
           (!MemoryText::cleaned(call.text).isEmpty() &&
            MemoryText::length(MemoryText::normalized(call.text)) <= MemoryText::kMaxLength);
}

// Whether the entry, or what it says now, comes from another plugin.
bool isFromOther(const MemoryEntry &entry, const QString &plugin)
{
    if (!entry.origin.plugin.isEmpty() && entry.origin.plugin != plugin)
        return true;
    if (!entry.current.by.isUser())
        return entry.current.by.plugin != plugin;
    const auto last =
        std::find_if(entry.history.crbegin(), entry.history.crend(),
                     [](const MemoryVersion &version) { return !version.by.isUser(); });
    return last != entry.history.crend() && last->by.plugin != plugin;
}

// Whether the user wrote what the entry says now.
bool isTextByUser(const MemoryEntry &entry)
{
    const auto changesText = [](const MemoryVersion &version) {
        return version.op == MemoryOp::Create || version.op == MemoryOp::Update ||
               version.op == MemoryOp::Revert;
    };
    if (changesText(entry.current))
        return entry.current.by.isUser();
    const auto last = std::find_if(entry.history.crbegin(), entry.history.crend(), changesText);
    return last != entry.history.crend() ? last->by.isUser()
                                         : entry.origin.channel != QLatin1String("assistant");
}

} // namespace

MemoryDecision MemoryPolicy::decide(const MemoryProposal &call, const MemoryDocument &document,
                                    const MemoryFacts &facts)
{
    using Kind = MemoryDecision::Kind;
    const auto refuse = [](const char *error) {
        return MemoryDecision{Kind::Refuse, QString::fromLatin1(error), {}};
    };
    const auto suggest = [](const char *because) {
        return MemoryDecision{Kind::Suggest, QString::fromLatin1(because), {}};
    };
    const bool add = call.operation == Operation::Add;
    const MemoryEntry *entry = add ? nullptr : document.entry(call.entryId);

    // In the order of the design: the first one that applies wins.
    if (!isValid(call))
        return refuse("invalid_arguments");
    if (facts.mode == MemoryMode::Off)
        return refuse("memory_off");
    if (!facts.mayPropose)
        return refuse("not_allowed");
    if (!add && (!entry || entry->current.archived))
        return refuse("not_found");
    if (!add && entry->current.version != call.version)
        return refuse("version_conflict");
    if (add) {
        const QString text = MemoryText::cleaned(call.text);
        for (const MemoryEntry &known : document.entries) {
            if (!known.current.archived && known.current.text == text)
                return {Kind::Duplicate, {}, known.id};
        }
    }
    if (MemoryText::looksLikeSecret(call.text) || MemoryText::looksLikeSecret(call.reason))
        return refuse("looks_like_secret");
    if (facts.rejectedBefore)
        return refuse("rejected_before");
    if ((add && document.activeEntries() >= kMaxActiveEntries) ||
        document.suggestions.size() >= kMaxSuggestions ||
        facts.suggestedInRun >= kMaxSuggestedPerRun)
        return refuse("limit_reached");
    if (entry && entry->isLocked())
        return suggest("locked");
    if (facts.mode == MemoryMode::Ask)
        return suggest("mode");
    if (MemoryText::hasHidden(call.text))
        return suggest("hidden_characters");
    if (facts.outside == OutsideContent::Yes)
        return suggest("outside_content");
    if (entry && isFromOther(*entry, call.pluginId))
        return suggest("other_plugin");
    if (facts.savedInRun >= kMaxSavedPerRun)
        return suggest("too_many");
    return {Kind::Save, {}, {}};
}

MemoryChoice MemoryPolicy::choose(const QList<const MemoryDocument *> &documents)
{
    struct Candidate {
        MemoryScope scope;
        const MemoryEntry *entry;
    };
    QList<Candidate> all;
    for (const MemoryDocument *document : documents) {
        for (const MemoryEntry &entry : document->entries) {
            if (!entry.current.archived)
                all.append({document->scope, &entry});
        }
    }

    std::stable_sort(all.begin(), all.end(), [](const Candidate &a, const Candidate &b) {
        if (a.entry->current.pinned != b.entry->current.pinned)
            return a.entry->current.pinned;
        if (a.scope != b.scope)
            return a.scope == MemoryScope::Project;
        return a.entry->current.at > b.entry->current.at;
    });
    qsizetype bytes = 0;
    const auto firstOmitted = std::find_if(all.cbegin(), all.cend(), [&bytes](const Candidate &c) {
        bytes += c.entry->current.text.toUtf8().size();
        return !c.entry->current.pinned && bytes > kMaxSentBytes;
    });
    MemoryChoice choice;
    choice.omitted = int(all.cend() - firstOmitted);
    all.erase(firstOmitted, all.cend());

    // An order that rarely changes, so that the provider can reuse its cache.
    std::sort(all.begin(), all.end(), [](const Candidate &a, const Candidate &b) {
        const auto key = [](const Candidate &c) {
            return std::tuple(c.scope, !c.entry->current.pinned, c.entry->createdAt, c.entry->id);
        };
        return key(a) < key(b);
    });
    for (const Candidate &chosen : std::as_const(all)) {
        choice.notes.append({chosen.entry->id, chosen.entry->current.version,
                             MemoryNames::of(chosen.scope), isTextByUser(*chosen.entry),
                             chosen.entry->current.text});
    }
    return choice;
}
