#pragma once

#include <QList>
#include <QString>

#include <optional>

#include "Action.h"

// What the placeholders of a template refer to.
struct TemplateContext {
    bool hasFile = false; // an editor is open
    bool hasSelection = false;
    QString filePath; // absolute; empty for an unsaved document
    QString projectRoot;
    QString language; // as shown to the user, such as "C++"
    QString input;    // typed by the user
};

struct TemplatePlaceholder {
    QString name;
    qsizetype position = 0; // in the template, as a QString index
    qsizetype length = 0;

    bool operator==(const TemplatePlaceholder &) const = default;
};

struct RenderedTemplate {
    struct Range {
        qsizetype start = 0;
        qsizetype length = 0;

        bool operator==(const Range &) const = default;
    };

    QString text;
    QList<Range> inserted;              // the values in text
    QList<TemplatePlaceholder> unknown; // these stay in text as they are
    // What has to be attached, in this order: the first item is "ctx-1".
    QList<Action::ContextKind> context;
    bool usesSampleData = false; // only in a preview
};

// Turns the template of an action into the instruction for the assistant. File
// content is never inserted, only a reference to the attached context, so that a
// file cannot write instructions.
class TemplateRenderer {
public:
    static RenderedTemplate render(const Action &action, const TemplateContext &context);

    // The same, but with sample data in place of what the context lacks. Also
    // works for an action that is not valid yet.
    static RenderedTemplate preview(const Action &action,
                                    const std::optional<TemplateContext> &current = std::nullopt);

    // The path relative to the project; empty for a file elsewhere or an unsaved
    // document. Links are not resolved.
    static QString pathInProject(const TemplateContext &context);
    // For the assistant. Only the name for a file elsewhere, so that no path of
    // the user is sent, and "untitled" for an unsaved document.
    static QString shownPath(const TemplateContext &context);

    static QList<TemplatePlaceholder> placeholders(const QString &templateText);
    static bool isKnown(const QString &placeholder);
    static bool uses(const QString &templateText, QLatin1StringView placeholder);
};
