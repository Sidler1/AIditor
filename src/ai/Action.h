#pragma once

#include <QJsonObject>
#include <QList>
#include <QString>

struct ParsedAction;

// One thing to ask the assistant for, as plain data. Formats and limits:
// docs/design/ai-actions-and-memory.md, section 2.
struct Action {
    enum class Needs { Selection, SelectionOrFile, File, Nothing };
    enum class InputMode { None, Optional, Required };
    enum class ContextKind { Selection, Surroundings, File };
    enum class OutputKind { Text, Diff, Any };
    enum class Menu { Editor, Dock, Palette };

    // Rights, weakest first.
    enum class ReadRight { Context, Project };
    enum class EditRight { None, Selection, File, Project };
    enum class MemoryRight { None, Read, Propose };

    QString id;
    QString title;
    QString description;
    QString templateText;
    Needs needs = Needs::Nothing;
    InputMode inputMode = InputMode::None;
    QString inputLabel;
    QList<ContextKind> context;
    int contextTokens = 4000; // the most it may attach, see ContextBuilder
    OutputKind output = OutputKind::Text;
    ReadRight read = ReadRight::Context;
    EditRight edit = EditRight::None;
    MemoryRight memory = MemoryRight::None;
    QList<Menu> menus{Menu::Dock, Menu::Palette};
    int order = 1000;
    bool enabled = true;

    bool operator==(const Action &) const = default;

    // Reads a complete action. Fields with a problem keep their default, so that
    // an action can still be shown while the user is editing it.
    static ParsedAction parse(const QString &id, const QJsonObject &fields);
    // All fields, as parse() reads them.
    QJsonObject toJson() const;

    bool needsMet(bool hasFile, bool hasSelection) const;
};

struct ActionProblem {
    QString field; // such as "title" or "rights.edit"; empty if it is not about one field
    QString message;

    bool operator==(const ActionProblem &) const = default;
};
using ActionProblems = QList<ActionProblem>;

struct ParsedAction {
    Action action;
    ActionProblems problems; // empty: the action is valid
};
