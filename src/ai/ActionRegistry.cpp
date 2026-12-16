#include "ActionRegistry.h"

#include <QDateTime>
#include <QFile>
#include <QJsonDocument>
#include <QSet>

#include <algorithm>
#include <tuple>
#include <utility>

namespace {

const QString kRevision = QStringLiteral("revision");
const QString kBasedOnRevision = QStringLiteral("basedOnRevision");
constexpr qsizetype kMaxIdSize = 40;

QStringList changedFields(const QJsonValue &entry)
{
    QStringList fields = entry.toObject().keys();
    fields.removeOne(kBasedOnRevision);
    return fields;
}

// For results about several actions.
ActionProblems withId(const QString &id, ActionProblems problems)
{
    for (ActionProblem &problem : problems)
        problem.field = problem.field.isEmpty() ? id : id + QLatin1Char('.') + problem.field;
    return problems;
}

} // namespace

ActionRegistry::ActionRegistry(const QString &projectRoot, const QString &configDir)
    : m_store(configDir, projectRoot)
{
    QFile file(QStringLiteral(":/ai/actions.json"));
    if (file.open(QIODevice::ReadOnly)) {
        const QJsonObject actions = QJsonDocument::fromJson(file.readAll())
                                        .object()
                                        .value(QStringLiteral("actions"))
                                        .toObject();
        for (auto it = actions.begin(); it != actions.end(); ++it) {
            QJsonObject fields = it->toObject();
            const int revision = fields.take(kRevision).toInt();
            m_builtIn.insert(it.key(), {fields, revision});
        }
    }
    mergeAll();
}

void ActionRegistry::reload()
{
    m_store.reload();
    mergeAll();
}

QStringList ActionRegistry::warnings() const
{
    QStringList warnings;
    for (const ActionLayer layer : {ActionLayer::Global, ActionLayer::Project}) {
        if (!m_store.error(layer).isEmpty())
            warnings << m_store.path(layer) + QStringLiteral(": ") + m_store.error(layer);
    }
    return warnings;
}

const ActionRegistry::Entry *ActionRegistry::entry(const QString &id) const
{
    const auto it = std::ranges::find(
        m_entries, id, [](const Entry &entry) -> const QString & { return entry.action.id; });
    return it == m_entries.end() ? nullptr : &*it;
}

std::optional<Action> ActionRegistry::action(const QString &id) const
{
    const Entry *found = entry(id);
    return found && found->isUsable() ? std::optional(found->action) : std::nullopt;
}

ActionRegistry::Layers ActionRegistry::layersOf(ActionLayer layer, const QJsonObject &actions) const
{
    if (layer == ActionLayer::Global)
        return {actions, {}};
    return {m_store.actions(ActionLayer::Global), actions};
}

bool ActionRegistry::knows(const Layers &layers, const QString &id) const
{
    return m_builtIn.contains(id) || layers.global.contains(id) || layers.project.contains(id);
}

ParsedAction ActionRegistry::merged(const Layers &layers, const QString &id) const
{
    QJsonObject fields = m_builtIn.value(id).fields;
    bool valid = true;
    for (const QJsonObject &layer : {layers.global, layers.project}) {
        const QJsonValue entry = layer.value(id);
        valid = valid && (entry.isUndefined() || entry.isObject());
        const QJsonObject changes = entry.toObject();
        for (auto it = changes.begin(); it != changes.end(); ++it)
            fields.insert(it.key(), it.value());
    }
    ParsedAction result = Action::parse(id, fields);
    if (!valid)
        result.problems.prepend({QString(), QStringLiteral("must be an object")});
    return result;
}

void ActionRegistry::mergeAll()
{
    const Layers layers{m_store.actions(ActionLayer::Global),
                        m_store.actions(ActionLayer::Project)};
    QSet<QString> ids(m_builtIn.keyBegin(), m_builtIn.keyEnd());
    for (const QJsonObject &layer : {layers.global, layers.project}) {
        for (const QString &id : layer.keys())
            ids.insert(id);
    }

    m_entries.clear();
    for (const QString &id : std::as_const(ids)) {
        const ParsedAction parsed = merged(layers, id);
        m_entries.append({parsed.action, parsed.problems, m_builtIn.contains(id),
                          changedFields(layers.global.value(id)),
                          changedFields(layers.project.value(id))});
    }
    std::ranges::sort(m_entries, {}, [](const Entry &entry) {
        return std::tuple(entry.action.order, entry.action.id);
    });
}

ActionProblems ActionRegistry::update(ActionLayer layer, const TemplateStore::Change &change)
{
    const ActionProblems problems = m_store.update(layer, change);
    mergeAll();
    return problems;
}

// Puts an entry into the actions of a layer and checks the action that results.
ActionProblems ActionRegistry::putEntry(ActionLayer layer, QJsonObject &actions, const QString &id,
                                        QJsonObject entry) const
{
    if (m_builtIn.contains(id) && !entry.contains(kBasedOnRevision))
        entry.insert(kBasedOnRevision, m_builtIn.value(id).revision);
    actions.insert(id, entry);
    return merged(layersOf(layer, actions), id).problems;
}

ActionProblems ActionRegistry::setFields(ActionLayer layer, const QString &id,
                                         const QJsonObject &fields)
{
    return update(layer, [&](QJsonObject &actions) {
        QJsonObject entry = actions.value(id).toObject();
        for (auto it = fields.begin(); it != fields.end(); ++it)
            entry.insert(it.key(), it.value());
        return putEntry(layer, actions, id, entry);
    });
}

ActionProblems ActionRegistry::resetField(ActionLayer layer, const QString &id,
                                          const QString &field)
{
    return update(layer, [&](QJsonObject &actions) {
        QJsonObject entry = actions.value(id).toObject();
        entry.remove(field);
        if (changedFields(entry).isEmpty()) {
            actions.remove(id);
            return ActionProblems();
        }
        return putEntry(layer, actions, id, entry);
    });
}

ActionProblems ActionRegistry::resetAction(ActionLayer layer, const QString &id)
{
    return update(layer, [&](QJsonObject &actions) {
        actions.remove(id);
        return ActionProblems();
    });
}

ActionProblems ActionRegistry::resetBuiltInActions(ActionLayer layer)
{
    return update(layer, [&](QJsonObject &actions) {
        for (auto it = m_builtIn.keyBegin(); it != m_builtIn.keyEnd(); ++it)
            actions.remove(*it);
        return ActionProblems();
    });
}

bool ActionRegistry::isDefaultNewer(ActionLayer layer, const QString &id) const
{
    const QJsonValue base = m_store.actions(layer).value(id).toObject().value(kBasedOnRevision);
    return m_builtIn.contains(id) && base.isDouble() && base.toInt() < m_builtIn.value(id).revision;
}

ActionProblems ActionRegistry::keepChanges(ActionLayer layer, const QString &id)
{
    return update(layer, [&](QJsonObject &actions) {
        if (!m_builtIn.contains(id) || !actions.value(id).isObject())
            return ActionProblems();
        QJsonObject entry = actions.value(id).toObject();
        entry.remove(kBasedOnRevision);
        return putEntry(layer, actions, id, entry);
    });
}

std::expected<QByteArray, ActionProblems>
ActionRegistry::exportActions(ActionLayer layer, const QStringList &ids) const
{
    const Layers layers = layersOf(layer, m_store.actions(layer));
    QJsonObject actions;
    ActionProblems problems;
    for (const QString &id : ids) {
        const ParsedAction parsed = merged(layers, id);
        if (parsed.problems.isEmpty())
            actions.insert(id, parsed.action.toJson());
        else
            problems += withId(id, parsed.problems);
    }
    if (!problems.isEmpty())
        return std::unexpected(problems);

    QJsonObject document = TemplateStore::document(actions);
    document.insert(
        QStringLiteral("exported"),
        QJsonObject{{QStringLiteral("at"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
                    {QStringLiteral("app"), QStringLiteral(AIDITOR_VERSION)}});
    return QJsonDocument(document).toJson();
}

std::expected<QList<ParsedAction>, QString> ActionRegistry::readImport(const QByteArray &bytes)
{
    if (bytes.size() > kMaxImportBytes)
        return std::unexpected(QStringLiteral("is larger than 1 MiB"));
    const std::expected<QJsonObject, QString> document = TemplateStore::parse(bytes);
    if (!document)
        return std::unexpected(document.error());
    const QJsonObject actions = document->value(QStringLiteral("actions")).toObject();
    if (actions.size() > kMaxImportActions)
        return std::unexpected(QStringLiteral("has more than %1 actions").arg(kMaxImportActions));

    QList<ParsedAction> result;
    for (auto it = actions.begin(); it != actions.end(); ++it) {
        result.append(Action::parse(it.key(), it->toObject()));
        if (!it->isObject())
            result.last().problems.prepend({QString(), QStringLiteral("must be an object")});
    }
    return result;
}

// "review-2" or the next number that nothing uses.
QString ActionRegistry::freeId(const QString &id, const QJsonObject &actions) const
{
    const Layers saved{m_store.actions(ActionLayer::Global), m_store.actions(ActionLayer::Project)};
    for (int number = 2;; ++number) {
        const QString suffix = QStringLiteral("-%1").arg(number);
        const QString candidate = id.left(kMaxIdSize - suffix.size()) + suffix;
        if (!actions.contains(candidate) && !knows(saved, candidate))
            return candidate;
    }
}

std::expected<QStringList, ActionProblems>
ActionRegistry::importActions(ActionLayer layer, const QList<ImportChoice> &choices)
{
    QStringList saved;
    const ActionProblems problems = update(layer, [&](QJsonObject &actions) {
        ActionProblems found;
        for (const ImportChoice &choice : choices) {
            QString id = choice.action.id;
            if (knows(layersOf(layer, actions), id)) {
                if (choice.onConflict == OnConflict::Skip)
                    continue;
                if (choice.onConflict == OnConflict::Copy)
                    id = freeId(id, actions);
            }
            found += withId(choice.action.id, putEntry(layer, actions, id, choice.action.toJson()));
            saved.append(id);
        }
        return found;
    });
    if (!problems.isEmpty())
        return std::unexpected(problems);
    return saved;
}
