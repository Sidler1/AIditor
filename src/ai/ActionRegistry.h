#pragma once

#include <QHash>
#include <QStringList>

#include <expected>
#include <optional>

#include "TemplateStore.h"

// All actions: the built-in ones, changed and extended by the global layer and
// then by the project layer. A layer replaces single fields.
//
// Changes are saved at once. They return what is wrong; empty means saved, and
// otherwise nothing has changed. Reads files when created, so create it when
// actions are first needed, and again for another project.
class ActionRegistry {
public:
    struct Entry {
        Action action;
        ActionProblems problems;
        bool builtIn = false;
        // The fields that each layer sets itself.
        QStringList globalFields;
        QStringList projectFields;

        bool isUsable() const
        {
            return problems.isEmpty() && action.enabled;
        }
    };

    explicit ActionRegistry(const QString &projectRoot = {},
                            const QString &configDir = TemplateStore::defaultConfigDir());

    void reload();
    // Files that are ignored as a whole, with the reason.
    QStringList warnings() const;

    // In the order of the menus, with disabled and invalid actions.
    const QList<Entry> &entries() const
    {
        return m_entries;
    }
    const Entry *entry(const QString &id) const;
    // Only if it can be used now.
    std::optional<Action> action(const QString &id) const;

    // Puts these fields into the layer. An id that no lower layer knows becomes a
    // custom action and needs all required fields.
    ActionProblems setFields(ActionLayer layer, const QString &id, const QJsonObject &fields);
    // Back to the value of the layer below.
    ActionProblems resetField(ActionLayer layer, const QString &id, const QString &field);
    // The same for all fields. Deletes a custom action of this layer.
    ActionProblems resetAction(ActionLayer layer, const QString &id);
    // Resets all built-in actions and leaves custom ones alone.
    ActionProblems resetBuiltInActions(ActionLayer layer);

    // Whether the built-in action is newer than the one this layer has changed.
    bool isDefaultNewer(ActionLayer layer, const QString &id) const;
    // Keeps the changes of the layer and ends isDefaultNewer().
    ActionProblems keepChanges(ActionLayer layer, const QString &id);

    // A file with complete actions, as they are in this layer.
    std::expected<QByteArray, ActionProblems> exportActions(ActionLayer layer,
                                                            const QStringList &ids) const;

    static constexpr qsizetype kMaxImportBytes = 1024 * 1024;
    static constexpr qsizetype kMaxImportActions = 200;
    // The actions of a foreign file, to be shown to the user, or why the file is
    // refused. Saves nothing.
    static std::expected<QList<ParsedAction>, QString> readImport(const QByteArray &bytes);

    // For an id that the layer or one below it already knows.
    enum class OnConflict { Skip, Replace, Copy };
    struct ImportChoice {
        Action action;
        OnConflict onConflict = OnConflict::Skip;
    };
    // Saves all chosen actions or none. Returns the ids that were saved.
    std::expected<QStringList, ActionProblems> importActions(ActionLayer layer,
                                                             const QList<ImportChoice> &choices);

private:
    struct BuiltIn {
        QJsonObject fields;
        int revision = 0;
    };
    // The actions of both layers.
    struct Layers {
        QJsonObject global;
        QJsonObject project;
    };

    // What a layer sees, with these actions in place of its saved ones.
    Layers layersOf(ActionLayer layer, const QJsonObject &actions) const;
    bool knows(const Layers &layers, const QString &id) const;
    ParsedAction merged(const Layers &layers, const QString &id) const;
    QString freeId(const QString &id, const QJsonObject &actions) const;
    ActionProblems putEntry(ActionLayer layer, QJsonObject &actions, const QString &id,
                            QJsonObject entry) const;
    ActionProblems update(ActionLayer layer, const TemplateStore::Change &change);
    void mergeAll();

    QHash<QString, BuiltIn> m_builtIn;
    TemplateStore m_store;
    QList<Entry> m_entries;
};
