#include "ActionImportDialog.h"

#include "plugins/LineDiff.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStyle>
#include <QVBoxLayout>

#include <algorithm>

namespace {

QLabel *textLabel(const char *objectName, QWidget *parent)
{
    auto *label = new QLabel(parent);
    label->setObjectName(QLatin1String(objectName));
    label->setTextFormat(Qt::PlainText); // text of a foreign file must not become markup
    label->setWordWrap(true);
    return label;
}

void setWarning(QLabel *label, bool warning)
{
    if (label->property("warning").toBool() == warning)
        return;
    label->setProperty("warning", warning);
    label->style()->unpolish(label);
    label->style()->polish(label);
}

} // namespace

QString ActionImportDialog::markHidden(const QString &text, bool *hidden)
{
    QStringList lines = text.split(QLatin1Char('\n'));
    for (QString &line : lines)
        line = LineDiff::markHidden(line, hidden);
    return lines.join(QLatin1Char('\n'));
}

QString ActionImportDialog::rightsText(const Action &action)
{
    QStringList rights;
    rights << (action.read == Action::ReadRight::Project ? tr("Reads files of the project.")
                                                         : tr("Reads only what is attached."));
    switch (action.edit) {
    case Action::EditRight::None:
        rights << tr("Changes nothing.");
        break;
    case Action::EditRight::Selection:
        rights << tr("Suggests changes to the selected lines.");
        break;
    case Action::EditRight::File:
        rights << tr("Suggests changes to the open file.");
        break;
    case Action::EditRight::Project:
        rights << tr("Suggests changes to all files of the project.");
        break;
    }
    switch (action.memory) {
    case Action::MemoryRight::None:
        rights << tr("Does not use the memory.");
        break;
    case Action::MemoryRight::Read:
        rights << tr("Reads the memory.");
        break;
    case Action::MemoryRight::Propose:
        rights << tr("Reads the memory and suggests notes.");
        break;
    }
    return rights.join(QLatin1Char(' '));
}

ActionImportDialog::ActionImportDialog(const QList<ParsedAction> &actions,
                                       const QSet<QString> &globalIds,
                                       const std::optional<QSet<QString>> &projectIds,
                                       ActionLayer layer, QWidget *parent)
    : QDialog(parent)
    , m_actions(actions)
    , m_choices(actions.size(), Choice::None)
    , m_globalIds(globalIds)
    , m_projectIds(projectIds.value_or(QSet<QString>()))
    , m_layer(new QComboBox(this))
    , m_list(new QListWidget(this))
    , m_title(textLabel("actionImportTitle", this))
    , m_id(textLabel("mutedCaption", this))
    , m_note(textLabel("actionNote", this))
    , m_template(new QPlainTextEdit(this))
    , m_rights(textLabel("actionNote", this))
    , m_choice(new QComboBox(this))
    , m_import(new QPushButton(this))
{
    setWindowTitle(tr("Import actions"));
    resize(720, 480);

    m_layer->setObjectName(QStringLiteral("actionImportLayer"));
    m_layer->addItem(tr("All projects"), int(ActionLayer::Global));
    if (projectIds)
        m_layer->addItem(tr("This project"), int(ActionLayer::Project));
    m_layer->setCurrentIndex(qMax(0, m_layer->findData(int(layer))));
    connect(m_layer, &QComboBox::currentIndexChanged, this, &ActionImportDialog::forgetChoices);

    m_list->setObjectName(QStringLiteral("actionImportList"));
    m_list->setFixedWidth(200);
    m_list->setWordWrap(true);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    for (qsizetype i = 0; i < m_actions.size(); ++i) {
        m_list->addItem(QString());
        updateRow(int(i));
    }
    connect(m_list, &QListWidget::currentRowChanged, this, &ActionImportDialog::showAction);

    m_template->setObjectName(QStringLiteral("actionPreview"));
    m_template->setReadOnly(true);
    m_choice->setObjectName(QStringLiteral("actionImportChoice"));
    m_choice->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    connect(m_choice, &QComboBox::activated, this, [this](int index) {
        setChoice(m_list->currentRow(), Choice(m_choice->itemData(index).toInt()));
    });

    auto *target = new QHBoxLayout;
    target->setSpacing(8);
    target->addWidget(new QLabel(tr("Import for:"), this));
    target->addWidget(m_layer);
    target->addStretch(1);

    auto *details = new QVBoxLayout;
    details->setSpacing(8);
    details->addWidget(m_title);
    details->addWidget(m_id);
    details->addWidget(m_note);
    details->addWidget(m_template, 1);
    details->addWidget(m_rights);
    details->addWidget(m_choice, 0, Qt::AlignLeft);

    auto *content = new QHBoxLayout;
    content->setSpacing(16);
    content->addWidget(m_list);
    content->addLayout(details, 1);

    // No default button: a stray Enter must not import anything.
    auto *cancel = new QPushButton(tr("Cancel"), this);
    cancel->setAutoDefault(false);
    m_import->setObjectName(QStringLiteral("accentButton"));
    m_import->setAutoDefault(false);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(m_import, &QPushButton::clicked, this, &QDialog::accept);
    auto *buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    buttons->addStretch(1);
    buttons->addWidget(cancel);
    buttons->addWidget(m_import);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 16, 16, 16);
    layout->setSpacing(12);
    layout->addLayout(target);
    layout->addLayout(content, 1);
    layout->addLayout(buttons);

    forgetChoices();
    m_list->setCurrentRow(0);
}

ActionLayer ActionImportDialog::layer() const
{
    return ActionLayer(m_layer->currentData().toInt());
}

QList<ActionRegistry::ImportChoice> ActionImportDialog::choices() const
{
    using OnConflict = ActionRegistry::OnConflict;
    QList<ActionRegistry::ImportChoice> result;
    for (qsizetype i = 0; i < m_actions.size(); ++i) {
        const Action &action = m_actions.at(i).action;
        switch (m_choices.at(i)) {
        case Choice::None:
            break;
        case Choice::Import:
            result.append({action, OnConflict::Skip});
            break;
        case Choice::Replace:
            result.append({action, OnConflict::Replace});
            break;
        case Choice::Copy:
            result.append({action, OnConflict::Copy});
            break;
        }
    }
    return result;
}

bool ActionImportDialog::isKnown(const QString &id) const
{
    return (layer() == ActionLayer::Global ? m_globalIds : m_projectIds).contains(id);
}

void ActionImportDialog::forgetChoices()
{
    for (int i = 0; i < m_actions.size(); ++i)
        setChoice(i, Choice::None);
    showAction(m_list->currentRow());
}

void ActionImportDialog::showAction(int index)
{
    if (index < 0)
        return;
    const auto &[action, problems] = m_actions.at(index);
    const bool valid = problems.isEmpty();
    bool hidden = false;
    m_title->setText(LineDiff::markHidden(action.title, &hidden));
    m_title->setVisible(!action.title.isEmpty());
    QString about = LineDiff::markHidden(action.id, &hidden);
    for (const QString &text : {action.description, action.inputLabel}) {
        if (!text.isEmpty())
            about += QStringLiteral(" · ") + LineDiff::markHidden(text, &hidden);
    }
    m_id->setText(about);
    m_template->setPlainText(markHidden(action.templateText, &hidden));

    QStringList notes;
    for (const ActionProblem &problem : problems)
        notes << (problem.field + QLatin1Char(' ') + problem.message).trimmed();
    if (!valid)
        notes.prepend(tr("This action is not valid and cannot be imported:"));
    if (hidden)
        notes << tr("Contains hidden characters. They are shown as [U+…].");
    if (valid && isKnown(action.id))
        notes << tr("An action with this id already exists.");
    m_note->setText(markHidden(notes.join(QLatin1Char('\n'))));
    m_note->setVisible(!notes.isEmpty());
    setWarning(m_note, !valid || hidden);

    m_rights->setText(rightsText(action));
    m_rights->setVisible(valid);
    setWarning(m_rights, action.edit != Action::EditRight::None ||
                             action.memory == Action::MemoryRight::Propose);

    m_choice->clear();
    m_choice->addItem(tr("Do not import"), int(Choice::None));
    if (isKnown(action.id)) {
        m_choice->addItem(tr("Replace the existing action"), int(Choice::Replace));
        m_choice->addItem(tr("Import as a copy"), int(Choice::Copy));
    } else {
        m_choice->addItem(tr("Import"), int(Choice::Import));
    }
    m_choice->setCurrentIndex(m_choice->findData(int(m_choices.at(index))));
    m_choice->setEnabled(valid);
}

void ActionImportDialog::setChoice(int index, Choice choice)
{
    m_choices[index] = choice;
    updateRow(index);
    const qsizetype count = m_choices.size() - m_choices.count(Choice::None);
    m_import->setText(count == 0   ? tr("Import")
                      : count == 1 ? tr("Import 1 action")
                                   : tr("Import %1 actions").arg(count));
    m_import->setEnabled(count > 0);
}

void ActionImportDialog::updateRow(int index)
{
    const auto &[action, problems] = m_actions.at(index);
    QString state;
    if (!problems.isEmpty())
        state = tr("not valid");
    else if (m_choices.at(index) == Choice::Import)
        state = tr("import");
    else if (m_choices.at(index) == Choice::Replace)
        state = tr("replace");
    else if (m_choices.at(index) == Choice::Copy)
        state = tr("copy");
    else
        state = tr("do not import");
    const QString name = action.title.isEmpty() ? action.id : action.title;
    m_list->item(index)->setText(LineDiff::markHidden(name) + QLatin1Char('\n') + state);
}
