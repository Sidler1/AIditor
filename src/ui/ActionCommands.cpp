#include "ActionCommands.h"

#include "plugins/LineDiff.h"

#include <QAction>
#include <QMenu>

#include <utility>

ActionCommands::ActionCommands(QObject *parent)
    : QObject(parent)
{
    m_pool.setMaxThreadCount(1);
}

ActionCommands::~ActionCommands()
{
    m_pool.waitForDone(); // the worker posts its result to this object
}

void ActionCommands::setAvailable(bool available)
{
    if (std::exchange(m_available, available) == available)
        return;
    if (available)
        reload();
    emit changed();
}

void ActionCommands::setProjectRoot(const QString &projectRoot)
{
    if (std::exchange(m_projectRoot, projectRoot) == projectRoot)
        return;
    m_registry.reset(); // never offer the actions of another project
    reload();
}

void ActionCommands::reload()
{
    ++m_generation;
    if (!m_available)
        return; // read when there is an assistant
    m_pool.start([this, projectRoot = m_projectRoot, generation = m_generation] {
        ActionRegistry registry(projectRoot);
        QMetaObject::invokeMethod(
            this,
            [this, registry = std::move(registry), generation] {
                if (generation != m_generation)
                    return;
                m_registry = registry;
                const QStringList warnings = registry.warnings();
                if (!warnings.isEmpty())
                    emit message(tr("Changed AI actions are ignored: %1")
                                     .arg(warnings.join(QStringLiteral("; "))));
                emit changed();
            },
            Qt::QueuedConnection);
    });
}

std::optional<Action> ActionCommands::action(const QString &id) const
{
    return m_registry ? m_registry->action(id) : std::nullopt;
}

QList<Action> ActionCommands::usableActions(Action::Menu menu) const
{
    QList<Action> actions;
    if (!m_available || !m_registry)
        return actions;
    for (const ActionRegistry::Entry &entry : m_registry->entries()) {
        if (entry.isUsable() && entry.action.menus.contains(menu))
            actions.append(entry.action);
    }
    return actions;
}

QAction *ActionCommands::createCommand(const Action &action, const QString &text, bool hasFile,
                                       bool hasSelection, QObject *parent)
{
    // Titles can come from a file somebody else wrote.
    QString shown = LineDiff::markHidden(text);
    shown.replace(QLatin1Char('&'), QLatin1String("&&"));
    auto *command = new QAction(shown, parent);
    command->setObjectName(QStringLiteral("aiAction_") + action.id);
    command->setEnabled(action.needsMet(hasFile, hasSelection));
    connect(command, &QAction::triggered, this, [this, action] { emit triggered(action); });
    return command;
}

void ActionCommands::addSubmenu(QMenu *menu, bool hasFile, bool hasSelection)
{
    const QList<Action> actions = usableActions(Action::Menu::Editor);
    if (actions.isEmpty())
        return;
    menu->addSeparator();
    QMenu *submenu = menu->addMenu(tr("Assistant"));
    for (const Action &action : actions)
        submenu->addAction(createCommand(action, action.title, hasFile, hasSelection, submenu));
}

QList<QAction *> ActionCommands::paletteCommands(bool hasFile, bool hasSelection)
{
    for (QAction *old : std::as_const(m_paletteCommands))
        old->deleteLater(); // the palette may be running one of them
    m_paletteCommands.clear();
    const QList<Action> actions = usableActions(Action::Menu::Palette);
    for (const Action &action : actions) {
        m_paletteCommands.append(createCommand(action, tr("Assistant: %1").arg(action.title),
                                               hasFile, hasSelection, this));
    }
    return m_paletteCommands;
}
