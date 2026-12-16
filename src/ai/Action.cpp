#include "Action.h"

#include <QJsonArray>
#include <QRegularExpression>

#include <algorithm>
#include <limits>

#include "TemplateRenderer.h"

namespace {

constexpr qsizetype kMaxTemplateBytes = 16384;
constexpr int kMinContextTokens = 200; // a few lines with their frame
constexpr int kMaxContextTokens = 100000;

template <typename Value>
struct Name {
    Value value;
    QLatin1StringView text;
};

constexpr Name<Action::Needs> kNeeds[] = {
    {Action::Needs::Selection, QLatin1StringView("selection")},
    {Action::Needs::SelectionOrFile, QLatin1StringView("selectionOrFile")},
    {Action::Needs::File, QLatin1StringView("file")},
    {Action::Needs::Nothing, QLatin1StringView("nothing")},
};
constexpr Name<Action::InputMode> kInputModes[] = {
    {Action::InputMode::None, QLatin1StringView("none")},
    {Action::InputMode::Optional, QLatin1StringView("optional")},
    {Action::InputMode::Required, QLatin1StringView("required")},
};
constexpr Name<Action::ContextKind> kContextKinds[] = {
    {Action::ContextKind::Selection, QLatin1StringView("selection")},
    {Action::ContextKind::Surroundings, QLatin1StringView("surroundings")},
    {Action::ContextKind::File, QLatin1StringView("file")},
};
constexpr Name<Action::OutputKind> kOutputKinds[] = {
    {Action::OutputKind::Text, QLatin1StringView("text")},
    {Action::OutputKind::Diff, QLatin1StringView("diff")},
    {Action::OutputKind::Any, QLatin1StringView("any")},
};
constexpr Name<Action::Menu> kMenus[] = {
    {Action::Menu::Editor, QLatin1StringView("editor")},
    {Action::Menu::Dock, QLatin1StringView("dock")},
    {Action::Menu::Palette, QLatin1StringView("palette")},
};
constexpr Name<Action::ReadRight> kReadRights[] = {
    {Action::ReadRight::Context, QLatin1StringView("context")},
    {Action::ReadRight::Project, QLatin1StringView("project")},
};
constexpr Name<Action::EditRight> kEditRights[] = {
    {Action::EditRight::None, QLatin1StringView("none")},
    {Action::EditRight::Selection, QLatin1StringView("selection")},
    {Action::EditRight::File, QLatin1StringView("file")},
    {Action::EditRight::Project, QLatin1StringView("project")},
};
constexpr Name<Action::MemoryRight> kMemoryRights[] = {
    {Action::MemoryRight::None, QLatin1StringView("none")},
    {Action::MemoryRight::Read, QLatin1StringView("read")},
    {Action::MemoryRight::Propose, QLatin1StringView("propose")},
};

template <typename Value, size_t N>
QString nameOf(Value value, const Name<Value> (&names)[N])
{
    return std::ranges::find(names, value, &Name<Value>::value)->text;
}

template <typename Value, size_t N>
QJsonArray namesOf(const QList<Value> &values, const Name<Value> (&names)[N])
{
    QJsonArray array;
    for (const Value value : values)
        array.append(nameOf(value, names));
    return array;
}

template <typename Value, size_t N>
QString allNames(const Name<Value> (&names)[N])
{
    QStringList list;
    for (const Name<Value> &name : names)
        list.append(name.text);
    return list.join(QLatin1String(", "));
}

bool isOneLine(const QString &text)
{
    return std::ranges::none_of(text, [](QChar c) {
        return c.category() == QChar::Other_Control || c.category() == QChar::Separator_Line ||
               c.category() == QChar::Separator_Paragraph;
    });
}

// Takes the known fields out of an object. What is left at the end is unknown.
class FieldReader {
public:
    enum Presence { Optional, Required };

    FieldReader(const QJsonObject &fields, const QString &prefix, ActionProblems *problems)
        : m_fields(fields)
        , m_prefix(prefix)
        , m_problems(problems)
    {}

    void addProblem(const QString &field, const QString &message)
    {
        m_problems->append({m_prefix + field, message});
    }

    // Undefined if the field is missing, which is a problem if it is required.
    QJsonValue take(const QString &field, Presence presence)
    {
        const QJsonValue value = m_fields.take(field);
        if (value.isUndefined() && presence == Required)
            addProblem(field, QStringLiteral("is missing"));
        return value;
    }

    void readLine(const QString &field, int maxSize, Presence presence, QString *target)
    {
        const QJsonValue value = take(field, presence);
        if (value.isUndefined())
            return;
        const QString text = value.toString();
        if (!value.isString() || text.size() > maxSize || !isOneLine(text) ||
            (presence == Required && text.trimmed().isEmpty())) {
            addProblem(field, QStringLiteral("must be one line of %1 to %2 characters")
                                  .arg(presence == Required ? 1 : 0)
                                  .arg(maxSize));
            return;
        }
        *target = text;
    }

    void readInteger(const QString &field, int min, int max, int *target)
    {
        const QJsonValue value = take(field, Optional);
        if (value.isUndefined())
            return;
        const qint64 number = value.toInteger(qint64(min) - 1); // the default if it is no integer
        if (number < min || number > max) {
            addProblem(field,
                       QStringLiteral("must be a whole number from %1 to %2").arg(min).arg(max));
            return;
        }
        *target = int(number);
    }

    template <typename Value, size_t N>
    void readName(const QString &field, const Name<Value> (&names)[N], Value *target)
    {
        const QJsonValue value = take(field, Required);
        if (value.isUndefined())
            return;
        const auto name = std::ranges::find(names, value.toString(), &Name<Value>::text);
        if (name == std::end(names))
            addProblem(field, QStringLiteral("must be one of: %1").arg(allNames(names)));
        else
            *target = name->value;
    }

    template <typename Value, size_t N>
    void readNames(const QString &field, Presence presence, const Name<Value> (&names)[N],
                   QList<Value> *target)
    {
        const QJsonValue value = take(field, presence);
        if (value.isUndefined())
            return;
        QList<Value> values;
        bool valid = value.isArray();
        for (const QJsonValue &entry : value.toArray()) {
            const auto name = std::ranges::find(names, entry.toString(), &Name<Value>::text);
            valid = valid && name != std::end(names) && !values.contains(name->value);
            if (!valid)
                break;
            values.append(name->value);
        }
        if (valid)
            *target = values;
        else
            addProblem(field, QStringLiteral("must be a list of these, each at most once: %1")
                                  .arg(allNames(names)));
    }

    // Calls read with a reader for the object in this field.
    template <typename Read>
    void readObject(const QString &field, Presence presence, Read read)
    {
        const QJsonValue value = take(field, presence);
        if (value.isUndefined())
            return;
        if (!value.isObject()) {
            addProblem(field, QStringLiteral("must be an object"));
            return;
        }
        FieldReader reader(value.toObject(), m_prefix + field + QLatin1Char('.'), m_problems);
        read(reader);
        reader.finish();
    }

    void finish()
    {
        const QStringList unknown = m_fields.keys();
        for (const QString &field : unknown)
            addProblem(field, QStringLiteral("is not a known field"));
    }

private:
    QJsonObject m_fields;
    QString m_prefix;
    ActionProblems *m_problems;
};

void checkId(const QString &id, ActionProblems *problems)
{
    static const QRegularExpression re(QStringLiteral("\\A[a-z][a-z0-9-]{0,39}\\z"));
    if (!re.match(id).hasMatch()) {
        problems->append(
            {QStringLiteral("id"), QStringLiteral("must be 1 to 40 characters from a-z, 0-9 and -, "
                                                  "starting with a letter")});
    } else if (id == QLatin1String("remember")) {
        problems->append({QStringLiteral("id"), QStringLiteral("is reserved")});
    }
}

void readTemplate(FieldReader &reader, QString *target)
{
    const QString field = QStringLiteral("template");
    const QJsonValue value = reader.take(field, FieldReader::Required);
    if (value.isUndefined())
        return;
    const QString text = value.toString();
    if (text.trimmed().isEmpty() || text.toUtf8().size() > kMaxTemplateBytes) {
        reader.addProblem(field,
                          QStringLiteral("must be a text of 1 to %1 bytes").arg(kMaxTemplateBytes));
        return;
    }
    *target = text;
    const QList<TemplatePlaceholder> placeholders = TemplateRenderer::placeholders(text);
    for (const TemplatePlaceholder &placeholder : placeholders) {
        if (!TemplateRenderer::isKnown(placeholder.name)) {
            reader.addProblem(field, QStringLiteral("unknown placeholder {{%1}} at character %2")
                                         .arg(placeholder.name)
                                         .arg(placeholder.position + 1));
        }
    }
}

// Rules between the fields of an action whose fields are valid on their own.
void checkRules(const Action &action, ActionProblems *problems)
{
    const QString templateField = QStringLiteral("template");
    const bool isChat = action.id == QLatin1String("chat");
    const bool usesSelection =
        TemplateRenderer::uses(action.templateText, QLatin1String("selection"));
    const bool usesInput = TemplateRenderer::uses(action.templateText, QLatin1String("input"));

    if ((action.output == Action::OutputKind::Text) != (action.edit == Action::EditRight::None)) {
        problems->append({QStringLiteral("rights.edit"),
                          QStringLiteral("must be none if output.kind is text, and only then")});
    }
    if (usesInput && action.inputMode == Action::InputMode::None) {
        problems->append(
            {templateField, QStringLiteral("{{input}} needs an input.mode other than none")});
    }
    if (action.needs == Action::Needs::Nothing) {
        if (usesSelection || TemplateRenderer::uses(action.templateText, QLatin1String("file")) ||
            TemplateRenderer::uses(action.templateText, QLatin1String("language"))) {
            problems->append(
                {templateField, QStringLiteral("{{selection}}, {{file}} and {{language}} "
                                               "cannot be used if needs is nothing")});
        }
        if (!isChat && !action.context.isEmpty()) {
            problems->append(
                {QStringLiteral("context"), QStringLiteral("must be empty if needs is nothing")});
        }
    } else if (usesSelection && action.needs == Action::Needs::File) {
        problems->append({templateField, QStringLiteral("{{selection}} needs selection or "
                                                        "selectionOrFile")});
    }
    if (isChat && !usesInput)
        problems->append({templateField, QStringLiteral("must contain {{input}}")});
    if (isChat && !action.enabled)
        problems->append({QStringLiteral("enabled"), QStringLiteral("cannot be false for chat")});
}

} // namespace

ParsedAction Action::parse(const QString &id, const QJsonObject &fields)
{
    ParsedAction result;
    Action &action = result.action;
    action.id = id;
    checkId(id, &result.problems);

    FieldReader reader(fields, QString(), &result.problems);
    reader.readLine(QStringLiteral("title"), 60, FieldReader::Required, &action.title);
    reader.readLine(QStringLiteral("description"), 200, FieldReader::Optional, &action.description);
    readTemplate(reader, &action.templateText);
    reader.readName(QStringLiteral("needs"), kNeeds, &action.needs);
    reader.readObject(
        QStringLiteral("input"), FieldReader::Optional, [&action](FieldReader &input) {
            input.readName(QStringLiteral("mode"), kInputModes, &action.inputMode);
            input.readLine(QStringLiteral("label"), 60, FieldReader::Optional, &action.inputLabel);
        });
    reader.readNames(QStringLiteral("context"), FieldReader::Required, kContextKinds,
                     &action.context);
    reader.readInteger(QStringLiteral("contextTokens"), kMinContextTokens, kMaxContextTokens,
                       &action.contextTokens);
    reader.readObject(QStringLiteral("output"), FieldReader::Required,
                      [&action](FieldReader &output) {
                          output.readName(QStringLiteral("kind"), kOutputKinds, &action.output);
                      });
    reader.readObject(QStringLiteral("rights"), FieldReader::Required,
                      [&action](FieldReader &rights) {
                          rights.readName(QStringLiteral("read"), kReadRights, &action.read);
                          rights.readName(QStringLiteral("edit"), kEditRights, &action.edit);
                          rights.readName(QStringLiteral("memory"), kMemoryRights, &action.memory);
                      });
    reader.readNames(QStringLiteral("menus"), FieldReader::Optional, kMenus, &action.menus);
    reader.readInteger(QStringLiteral("order"), 0, 9999, &action.order);
    const QJsonValue enabled = reader.take(QStringLiteral("enabled"), FieldReader::Optional);
    if (enabled.isBool())
        action.enabled = enabled.toBool();
    else if (!enabled.isUndefined())
        reader.addProblem(QStringLiteral("enabled"), QStringLiteral("must be true or false"));
    int revision = 0; // only means something in a layer, see ActionRegistry
    reader.readInteger(QStringLiteral("basedOnRevision"), 0, std::numeric_limits<int>::max(),
                       &revision);
    reader.finish();

    if (result.problems.isEmpty())
        checkRules(action, &result.problems);
    return result;
}

QJsonObject Action::toJson() const
{
    QJsonObject input{{QStringLiteral("mode"), nameOf(inputMode, kInputModes)}};
    if (!inputLabel.isEmpty())
        input.insert(QStringLiteral("label"), inputLabel);
    return {
        {QStringLiteral("title"), title},
        {QStringLiteral("description"), description},
        {QStringLiteral("template"), templateText},
        {QStringLiteral("needs"), nameOf(needs, kNeeds)},
        {QStringLiteral("input"), input},
        {QStringLiteral("context"), namesOf(context, kContextKinds)},
        {QStringLiteral("contextTokens"), contextTokens},
        {QStringLiteral("output"),
         QJsonObject{{QStringLiteral("kind"), nameOf(output, kOutputKinds)}}},
        {QStringLiteral("rights"),
         QJsonObject{{QStringLiteral("read"), nameOf(read, kReadRights)},
                     {QStringLiteral("edit"), nameOf(edit, kEditRights)},
                     {QStringLiteral("memory"), nameOf(memory, kMemoryRights)}}},
        {QStringLiteral("menus"), namesOf(menus, kMenus)},
        {QStringLiteral("order"), order},
        {QStringLiteral("enabled"), enabled},
    };
}

bool Action::needsMet(bool hasFile, bool hasSelection) const
{
    switch (needs) {
    case Needs::Selection:
        return hasSelection;
    case Needs::SelectionOrFile:
        return hasSelection || hasFile;
    case Needs::File:
        return hasFile;
    case Needs::Nothing:
        return true;
    }
    return false;
}
