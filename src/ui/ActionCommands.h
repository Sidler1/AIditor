#pragma once

#include <QList>
#include <QObject>
#include <QThreadPool>

#include <optional>

#include "ai/ActionRegistry.h"

class QAction;
class QMenu;

// The AI entries of the editor's context menu and of the command palette. All of
// them come from the ActionRegistry. Its files are read on another thread, and
// only while an assistant is available.
class ActionCommands : public QObject {
    Q_OBJECT

public:
    explicit ActionCommands(QObject *parent = nullptr);
    ~ActionCommands() override;

    // Without an assistant there are no entries.
    void setAvailable(bool available);
    void setProjectRoot(const QString &projectRoot);
    // Reads the actions again. Until then the old entries stay.
    void reload();

    // Only if the actions have been read and this one can be used.
    std::optional<Action> action(const QString &id) const;

    // Appends the submenu "Assistant", if there are entries for it.
    void addSubmenu(QMenu *menu, bool hasFile, bool hasSelection);
    // They belong to this object and are valid until the next call.
    QList<QAction *> paletteCommands(bool hasFile, bool hasSelection);

signals:
    void changed();
    void triggered(const Action &action);
    // For the user, such as about a damaged file.
    void message(const QString &text);

private:
    QList<Action> usableActions(Action::Menu menu) const;
    // Named text; disabled if the editor lacks what the action needs.
    QAction *createCommand(const Action &action, const QString &text, bool hasFile,
                           bool hasSelection, QObject *parent);

    bool m_available = false;
    QString m_projectRoot;
    std::optional<ActionRegistry> m_registry; // empty until it is first needed
    int m_generation = 0;                     // of the latest reload, to drop older results
    QList<QAction *> m_paletteCommands;
    QThreadPool m_pool;
};
