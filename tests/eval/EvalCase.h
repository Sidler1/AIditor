#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>

#include <expected>

#include "ai/Action.h"

// One task with a file, and what a good answer looks like. The format of
// case.json and of the source file: docs/features/ai-eval.md.
struct EvalCase {
    QString id; // the name of its folder
    QString languageId;
    QString file; // path in the project
    QString text; // without marks, with padding
    QString input;

    // Indexes in text; both are the cursor if nothing is selected.
    qsizetype selectionStart = 0;
    qsizetype selectionEnd = 0;
    // All that may change.
    qsizetype regionStart = 0;
    qsizetype regionEnd = 0;

    QStringList needs; // texts without which the task cannot be solved
    bool needsOutside = false;
    QString lostInBudget; // why the budget removes a need; empty if it does not

    // Arguments of propose_edit without the path.
    QJsonObject informed;   // the answer of somebody who knows all needs
    QJsonObject uninformed; // and of somebody who has to guess

    // Checks of the region after the change.
    QStringList mustContain;
    QStringList mustNotContain;
    int maxChangedLines = 0;

    bool hasSelection() const
    {
        return selectionEnd > selectionStart;
    }

    static std::expected<EvalCase, QString> load(const QString &folder);
};

// All cases of one action: action.json and one folder per case.
struct EvalSet {
    Action action;
    QList<EvalCase> cases; // sorted by id

    // A built-in action with this id goes before action.json.
    static std::expected<EvalSet, QString> load(const QString &folder);
};
