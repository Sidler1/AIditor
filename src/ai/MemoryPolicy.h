#pragma once

#include "Memory.h"
#include "PackageBuilder.h"
#include "plugins/AssistantTools.h"

enum class MemoryMode { Off, Ask, Auto };

// What the core knows about the run a memory call belongs to. None of it comes
// from the arguments of the call.
struct MemoryRun {
    QString conversation;
    QString model;
    bool mayPropose = false; // the action has the right "memory: propose"
    // The modes that apply at the time of this call.
    MemoryMode userMode = MemoryMode::Off;
    MemoryMode projectMode = MemoryMode::Off;
    OutsideContent outside = OutsideContent::Unknown;
    QJsonArray outsideSources;
};

// What else the decision depends on.
struct MemoryFacts {
    MemoryMode mode = MemoryMode::Off; // of the scope
    bool mayPropose = false;
    OutsideContent outside = OutsideContent::Unknown;
    int savedInRun = 0;
    int suggestedInRun = 0;
    bool rejectedBefore = false;
};

struct MemoryDecision {
    enum class Kind { Refuse, Duplicate, Suggest, Save };
    Kind kind = Kind::Refuse;
    // Refuse: the error for the model. Suggest: why it is not saved at once.
    QString reason;
    QString entry; // Duplicate: the entry with this text
};

// The notes for one run.
struct MemoryChoice {
    QList<PackageNote> notes;
    int omitted = 0; // active notes that did not fit
};

// Decides about changes by an assistant: docs/design/ai-actions-and-memory.md,
// section 3.5, with the limits of ai-threat-model-budget-guardrails.md, 2.2.
namespace MemoryPolicy {
constexpr int kMaxActiveEntries = 300;
constexpr int kMaxSuggestions = 50;
constexpr qsizetype kMaxPinnedBytes = 2 * 1024;
constexpr qsizetype kMaxSentBytes = 8 * 1024;
constexpr int kMaxSavedPerRun = 10;
constexpr int kMaxSuggestedPerRun = 10;

// No I/O and no state. document is the one of the scope of the call.
MemoryDecision decide(const MemoryProposal &call, const MemoryDocument &document,
                      const MemoryFacts &facts);

// What an assistant gets to see of these documents, section 3.10: all pinned notes,
// then the latest ones, those of a project first. Never an archived one.
MemoryChoice choose(const QList<const MemoryDocument *> &documents);
} // namespace MemoryPolicy
