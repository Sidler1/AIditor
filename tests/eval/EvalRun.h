#pragma once

#include <QJsonObject>
#include <QString>

#include <expected>
#include <optional>

#include "EvalCase.h"
#include "ai/PackageBuilder.h"

// How much of the file is sent.
enum class EvalContext {
    Full,    // the whole file up to 64 KiB
    Budget,  // as the assistant panel does: ContextBuilder with the budget of the action
    Quarter, // and with a quarter of it, to see whether the cases notice a harmful cut
};

struct EvalScore {
    // Each one only if those before hold.
    bool applies = false;  // the tool and the review take all edits
    bool parses = false;   // tree-sitter finds no error in the result
    bool inRegion = false; // nothing else has changed
    bool complete = false; // no "rest unchanged" instead of code
    bool solved = false;   // and the checks of the case hold
    QString problem;       // the first one; empty if solved
};

struct EvalResult {
    int tokens = 0; // of the context, estimated as bytes / 4
    bool informed = false;
    EvalScore score;
};

// Runs the cases without a model. Everything between the open file and the
// model, and between its answer and the changed text, is the code of the app.
class EvalRun {
public:
    // projectRoot: an empty folder to write the files of the cases into.
    EvalRun(const Action &action, const QString &projectRoot);

    EvalResult run(const EvalCase &evalCase, EvalContext context) const;

    std::expected<RunPackage, QString> package(const EvalCase &evalCase, EvalContext context) const;
    // Takes the place of the model and sees only the package: the informed answer
    // if every need and every line it quotes is in there, otherwise the other one.
    static QJsonObject stubAnswer(const EvalCase &evalCase, const RunPackage &package);
    // answer: arguments of propose_edit; a missing path is that of the case.
    EvalScore score(const EvalCase &evalCase, const RunPackage &package, QJsonObject answer) const;

    // Needs a grammar for the language.
    static bool parses(const QString &languageId, const QString &text);

private:
    bool writeFile(const EvalCase &evalCase) const;

    Action m_action;
    QString m_root;
};
