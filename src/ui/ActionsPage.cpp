#include "ActionsPage.h"

#include "ActionImportDialog.h"
#include "editor/SyntaxHighlighter.h"
#include "plugins/LineDiff.h"

#include <QCheckBox>
#include <QComboBox>
#include <QEvent>
#include <QFileDialog>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScrollArea>
#include <QSpinBox>
#include <QStyle>
#include <QTimer>

#include <algorithm>
#include <memory>
#include <utility>

namespace {

constexpr int kPreviewDelayMs = 200;
constexpr int kOriginWidth = 92;

const QString kDescription = QStringLiteral("description");
const QString kNeeds = QStringLiteral("needs");
const QString kContext = QStringLiteral("context");
const QString kNothing = QStringLiteral("nothing");
const QString kMenus = QStringLiteral("menus");

void setFlag(QWidget *widget, const char *name, bool value)
{
    if (widget->property(name).toBool() == value)
        return;
    widget->setProperty(name, value);
    widget->style()->unpolish(widget);
    widget->style()->polish(widget);
}

QLabel *textLabel(const char *objectName, const QString &text, QWidget *parent)
{
    auto *label = new QLabel(parent);
    label->setObjectName(QLatin1String(objectName));
    label->setTextFormat(Qt::PlainText); // titles and paths must not become markup
    label->setWordWrap(true);
    label->setText(text);
    return label;
}

QWidget *sectionHeader(const QString &text, QWidget *parent)
{
    auto *row = new QWidget(parent);
    auto *label = new QLabel(text, row);
    label->setObjectName(QStringLiteral("settingsSectionTitle"));
    auto *line = new QFrame(row);
    line->setObjectName(QStringLiteral("settingsSectionLine"));
    line->setFixedHeight(1);
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 4, 0, 0);
    layout->setSpacing(10);
    layout->addWidget(label);
    layout->addWidget(line, 1);
    return row;
}

QPushButton *button(const char *objectName, const QString &text, QWidget *parent)
{
    auto *result = new QPushButton(text, parent);
    result->setObjectName(QLatin1String(objectName));
    result->setAutoDefault(false); // Enter belongs to the dialog's OK button
    return result;
}

// Scrolling the form must not change the value under the mouse.
class WheelGuard : public QObject {
public:
    using QObject::QObject;

    void guard(QWidget *widget)
    {
        widget->setFocusPolicy(Qt::StrongFocus);
        widget->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() != QEvent::Wheel || static_cast<QWidget *>(watched)->hasFocus())
            return false;
        event->ignore();
        return true;
    }
};

// Lets a long path wrap.
QString wrappable(QString text)
{
    return text.replace(QLatin1Char('/'), QStringLiteral("/\u200B"));
}

QString describe(const ActionProblems &problems)
{
    QStringList lines;
    for (const ActionProblem &problem : problems)
        lines << (problem.field + QLatin1Char(' ') + problem.message).trimmed();
    return lines.join(QLatin1Char('\n'));
}

QString capitalized(QString text)
{
    if (!text.isEmpty())
        text[0] = text.at(0).toUpper();
    return text;
}

QSet<QString> idsOf(const ActionRegistry &registry)
{
    QSet<QString> ids;
    for (const ActionRegistry::Entry &entry : registry.entries())
        ids.insert(entry.action.id);
    return ids;
}

} // namespace

ActionsPage::ActionsPage(QWidget *parent)
    : QWidget(parent)
    , m_global(new QRadioButton(tr("All projects"), this))
    , m_project(new QRadioButton(tr("This project"), this))
    , m_list(new QListWidget(this))
    , m_state(textLabel("mutedCaption", {}, this))
    , m_reset(button("actionReset", tr("Reset action"), this))
    , m_newDefault(new QWidget(this))
    , m_resetAll(button("actionResetAll", tr("Reset all…"), this))
    , m_export(button("actionExport", tr("Export…"), this))
    , m_notice(textLabel("actionNote", {}, this))
    , m_previewTimer(new QTimer(this))
{
    m_pool.setMaxThreadCount(1);
    m_previewTimer->setSingleShot(true);
    m_previewTimer->setInterval(kPreviewDelayMs);
    connect(m_previewTimer, &QTimer::timeout, this, &ActionsPage::updatePreview);

    auto *title = new QLabel(tr("AI actions"), this);
    title->setObjectName(QStringLiteral("pageTitle"));

    m_global->setObjectName(QStringLiteral("actionsGlobal"));
    m_project->setObjectName(QStringLiteral("actionsProject"));
    m_global->setChecked(true);
    m_project->setEnabled(false);
    connect(m_project, &QRadioButton::toggled, this, [this](bool project) {
        setLayer(project ? ActionLayer::Project : ActionLayer::Global);
    });
    auto *layers = new QHBoxLayout;
    layers->setSpacing(16);
    layers->addWidget(m_global);
    layers->addWidget(m_project);
    layers->addStretch(1);

    m_list->setObjectName(QStringLiteral("actionsList"));
    m_list->setFixedWidth(172);
    m_list->setWordWrap(true);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    connect(m_list, &QListWidget::currentRowChanged, this, &ActionsPage::showAction);

    connect(m_reset, &QPushButton::clicked, this, &ActionsPage::resetAction);
    auto *stateRow = new QHBoxLayout;
    stateRow->setSpacing(8);
    stateRow->addWidget(m_state, 1);
    stateRow->addWidget(m_reset);

    auto *keep = button("actionKeepMine", tr("Keep mine"), m_newDefault);
    auto *useDefault = button("actionUseDefault", tr("Use the default"), m_newDefault);
    connect(keep, &QPushButton::clicked, this, [this] {
        run([layer = m_layer, id = currentId()](Registries &registries) {
            return describe(registries.of(layer).keepChanges(layer, id));
        });
    });
    connect(useDefault, &QPushButton::clicked, this, &ActionsPage::resetAction);
    auto *newDefaultLayout = new QHBoxLayout(m_newDefault);
    newDefaultLayout->setContentsMargins(0, 0, 0, 0);
    newDefaultLayout->setSpacing(8);
    newDefaultLayout->addWidget(
        textLabel("actionNote", tr("The default of this action has changed."), m_newDefault), 1);
    newDefaultLayout->addWidget(keep);
    newDefaultLayout->addWidget(useDefault);

    auto *details = new QVBoxLayout;
    details->setSpacing(8);
    details->addLayout(stateRow);
    details->addWidget(m_newDefault);
    details->addWidget(createForm(), 1);

    auto *content = new QHBoxLayout;
    content->setSpacing(16);
    content->addWidget(m_list);
    content->addLayout(details, 1);

    auto *add = button("actionNew", tr("New"), this);
    connect(add, &QPushButton::clicked, this, [this] {
        Action action;
        action.templateText = QStringLiteral("Describe {{selection}} from {{file}}.");
        action.needs = Action::Needs::SelectionOrFile;
        action.context = {Action::ContextKind::Selection, Action::ContextKind::File};
        action.menus = {Action::Menu::Editor, Action::Menu::Dock, Action::Menu::Palette};
        addAction(tr("New action"), action.toJson());
    });
    auto *duplicate = button("actionDuplicate", tr("Duplicate"), this);
    connect(duplicate, &QPushButton::clicked, this, [this] {
        if (const ActionRegistry::Entry *entry = currentEntry()) {
            // A title has at most 60 characters.
            addAction(tr("%1 copy").arg(entry->action.title.left(50)),
                      shownFields(m_layer, *entry));
        }
    });
    auto *import = button("actionImport", tr("Import…"), this);
    connect(import, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getOpenFileName(
            this, tr("Import actions"), {}, tr("Actions (*.aiditor-actions.json *.json)"));
        if (!path.isEmpty())
            importFrom(path);
    });
    auto *exportMenu = new QMenu(m_export);
    exportMenu->addAction(tr("Selected action…"), this, [this] { chooseExport({currentId()}); });
    exportMenu->addAction(tr("All changed and custom actions…"), this, [this] {
        QStringList ids;
        for (const ActionRegistry::Entry &entry : registry()->entries()) {
            if (!changedHere(entry).isEmpty())
                ids.append(entry.action.id);
        }
        chooseExport(ids);
    });
    m_export->setMenu(exportMenu);
    connect(m_resetAll, &QPushButton::clicked, this, &ActionsPage::resetAll);
    auto *buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    buttons->addWidget(add);
    buttons->addWidget(duplicate);
    buttons->addWidget(import);
    buttons->addWidget(m_export);
    buttons->addStretch(1);
    buttons->addWidget(m_resetAll);

    m_notice->hide();

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 20, 24, 20);
    layout->setSpacing(12);
    layout->addWidget(title);
    layout->addWidget(textLabel("mutedCaption",
                                tr("Instructions for the assistant, shown in the context menu of "
                                   "the editor and in the command palette. Edits are saved with OK "
                                   "or Apply; new, import and reset are saved at once."),
                                this));
    layout->addLayout(layers);
    layout->addLayout(content, 1);
    layout->addWidget(m_notice);
    layout->addLayout(buttons);
    updateState();
}

ActionsPage::~ActionsPage()
{
    m_pool.waitForDone(); // the worker posts its results to this object
}

QWidget *ActionsPage::createForm()
{
    auto *scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("actionsForm"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_formRows = new QWidget(scroll);
    // Columns: label, value, origin.
    auto *form = new QGridLayout(m_formRows);
    form->setContentsMargins(0, 0, 8, 0);
    form->setHorizontalSpacing(12);
    form->setVerticalSpacing(8);
    form->setColumnStretch(1, 1);
    const auto addWide = [form](QWidget *widget) {
        form->addWidget(widget, form->rowCount(), 0, 1, 3);
    };
    auto *wheelGuard = new WheelGuard(this);

    const auto lineEdit = [this, form](const QString &name, const QString &label) {
        auto *edit = new QLineEdit(m_formRows);
        connect(edit, &QLineEdit::textChanged, this, &ActionsPage::fieldEdited);
        addField(
            form, name, label, edit, [edit] { return QJsonValue(edit->text()); },
            [edit](const QJsonValue &value) {
                if (edit->text() == value.toString())
                    return; // keeps the cursor
                edit->setText(value.toString());
                edit->setCursorPosition(0);
            });
    };
    const auto choice = [this, wheelGuard](const QList<std::pair<QString, QString>> &items) {
        auto *box = new QComboBox(m_formRows);
        for (const auto &[text, value] : items)
            box->addItem(text, value);
        wheelGuard->guard(box);
        connect(box, &QComboBox::currentIndexChanged, this, &ActionsPage::fieldEdited);
        return box;
    };
    const auto select = [](QComboBox *box, const QJsonValue &value) {
        box->setCurrentIndex(box->findData(value.toString()));
    };

    lineEdit(QStringLiteral("title"), tr("Title:"));
    lineEdit(kDescription, tr("Description:"));

    m_template = new QPlainTextEdit(m_formRows);
    m_template->setTabChangesFocus(true);
    m_template->setFixedHeight(116);
    connect(m_template, &QPlainTextEdit::textChanged, this, &ActionsPage::fieldEdited);
    addField(
        form, QStringLiteral("template"), tr("Template:"), m_template,
        [this] {
            return QJsonValue(m_template->document()->isModified() ? m_template->toPlainText()
                                                                   : m_writtenTemplate);
        },
        [this](const QJsonValue &value) {
            if (m_template->document()->isModified() &&
                m_template->toPlainText() == value.toString())
                return; // keeps the cursor
            m_writtenTemplate = value.toString();
            m_template->setPlainText(m_writtenTemplate);
        });
    addWide(textLabel("mutedCaption",
                      tr("Placeholders: {{selection}}, {{file}}, {{language}}, {{input}}.\n"
                         "Write \\{{ for a plain {{."),
                      m_formRows));

    addWide(sectionHeader(tr("Preview"), m_formRows));
    m_preview = new QPlainTextEdit(m_formRows);
    m_preview->setObjectName(QStringLiteral("actionPreview"));
    m_preview->setReadOnly(true);
    m_preview->setFixedHeight(116);
    addWide(m_preview);
    m_previewNote = textLabel("mutedCaption", {}, m_formRows);
    addWide(m_previewNote);

    addWide(sectionHeader(tr("Use"), m_formRows));
    auto *needs = choice({{tr("Selection"), QStringLiteral("selection")},
                          {tr("Selection or open file"), QStringLiteral("selectionOrFile")},
                          {tr("Open file"), QStringLiteral("file")},
                          {tr("Nothing"), kNothing}});
    addField(
        form, kNeeds, tr("Needs:"), needs,
        [needs] { return QJsonValue(needs->currentData().toString()); },
        [needs, select](const QJsonValue &value) { select(needs, value); });

    auto *input = new QWidget(m_formRows);
    auto *mode = choice({{tr("No extra input"), QStringLiteral("none")},
                         {tr("Optional input"), QStringLiteral("optional")},
                         {tr("Ask for input"), QStringLiteral("required")}});
    auto *inputLabel = new QLineEdit(input);
    inputLabel->setPlaceholderText(tr("Question to the user"));
    connect(inputLabel, &QLineEdit::textChanged, this, &ActionsPage::fieldEdited);
    const auto updateInputLabel = [mode, inputLabel] {
        inputLabel->setVisible(mode->currentData().toString() != QLatin1String("none"));
    };
    connect(mode, &QComboBox::currentIndexChanged, inputLabel, updateInputLabel);
    updateInputLabel();
    auto *inputLayout = new QVBoxLayout(input);
    inputLayout->setContentsMargins(0, 0, 0, 0);
    inputLayout->setSpacing(4);
    inputLayout->addWidget(mode);
    inputLayout->addWidget(inputLabel);
    const QString kMode = QStringLiteral("mode");
    const QString kLabel = QStringLiteral("label");
    addField(
        form, QStringLiteral("input"), tr("Input:"), input,
        [=] {
            // As Action::toJson() writes it, so that equal values compare equal.
            QJsonObject value{{kMode, mode->currentData().toString()}};
            if (!inputLabel->text().isEmpty())
                value.insert(kLabel, inputLabel->text());
            return QJsonValue(value);
        },
        [=](const QJsonValue &value) {
            select(mode, value.toObject().value(kMode));
            inputLabel->setText(value.toObject().value(kLabel).toString());
        });

    auto *menus = new QWidget(m_formRows);
    auto *menusLayout = new QVBoxLayout(menus);
    menusLayout->setContentsMargins(0, 4, 0, 4);
    menusLayout->setSpacing(4);
    QList<std::pair<QString, QCheckBox *>> menuBoxes;
    for (const auto &[text, value] :
         {std::pair(tr("Editor context menu"), QStringLiteral("editor")),
          std::pair(tr("Command palette"), QStringLiteral("palette"))}) {
        auto *box = new QCheckBox(text, menus);
        box->setObjectName(QStringLiteral("actionMenu_") + value);
        connect(box, &QCheckBox::toggled, this, &ActionsPage::fieldEdited);
        menusLayout->addWidget(box);
        menuBoxes.append({value, box});
    }
    addField(
        form, kMenus, tr("Shown in:"), menus,
        [this, menuBoxes] {
            const ActionRegistry::Entry *entry = currentEntry();
            const QJsonArray saved =
                entry ? entry->action.toJson().value(kMenus).toArray() : QJsonArray();
            QJsonArray values;
            for (const auto &[value, box] : menuBoxes) {
                if (box->isChecked())
                    values.append(value);
            }
            // The assistant panel is not offered here, so it stays as it is.
            if (saved.contains(QStringLiteral("dock")))
                values.append(QStringLiteral("dock"));
            const bool same =
                values.size() == saved.size() &&
                std::ranges::all_of(std::as_const(values),
                                    [&saved](const auto &value) { return saved.contains(value); });
            return QJsonValue(same ? saved : values); // the order has no meaning
        },
        [menuBoxes](const QJsonValue &value) {
            for (const auto &[name, box] : menuBoxes)
                box->setChecked(value.toArray().contains(name));
        });

    auto *order = new QSpinBox(m_formRows);
    order->setRange(0, 9999);
    wheelGuard->guard(order);
    connect(order, &QSpinBox::valueChanged, this, &ActionsPage::fieldEdited);
    addField(
        form, QStringLiteral("order"), tr("Position:"), order,
        [order] { return QJsonValue(order->value()); },
        [order](const QJsonValue &value) { order->setValue(value.toInt()); });

    auto *enabled = new QCheckBox(tr("Show this action"), m_formRows);
    connect(enabled, &QCheckBox::toggled, this, &ActionsPage::fieldEdited);
    addField(
        form, QStringLiteral("enabled"), QString(), enabled,
        [enabled] { return QJsonValue(enabled->isChecked()); },
        [enabled](const QJsonValue &value) { enabled->setChecked(value.toBool()); });

    form->setRowStretch(form->rowCount(), 1);
    scroll->setWidget(m_formRows);
    return scroll;
}

void ActionsPage::addField(QGridLayout *form, const QString &name, const QString &label,
                           QWidget *editor, const std::function<QJsonValue()> &read,
                           const std::function<void(const QJsonValue &)> &write)
{
    editor->setObjectName(QStringLiteral("actionField_") + name);
    auto *origin = button("actionOrigin", {}, m_formRows);
    origin->setFixedWidth(kOriginWidth);
    QLabel *problem = textLabel("actionProblem", {}, m_formRows);
    problem->hide();

    const int row = form->rowCount();
    auto *caption = new QLabel(label, m_formRows);
    caption->setMinimumHeight(origin->sizeHint().height()); // in line with the first text line
    form->addWidget(caption, row, 0, Qt::AlignTop);
    form->addWidget(origin, row, 2, Qt::AlignTop);
    if (editor == m_template || name == kDescription) { // below, in the full width
        form->addWidget(editor, row + 1, 0, 1, 3);
        form->addWidget(problem, row + 2, 0, 1, 3);
    } else {
        form->addWidget(editor, row, 1);
        form->addWidget(problem, row + 1, 1, 1, 2);
    }
    m_fields.append({name, editor, origin, problem, read, write});
    connect(origin, &QPushButton::clicked, this,
            [this, index = m_fields.size() - 1] { resetField(m_fields.at(index)); });
}

void ActionsPage::run(const Work &work, const Done &done)
{
    m_pool.start([this, work, done, registries = m_registries,
                  projectRoot = m_current.projectRoot]() mutable {
        if (!registries) {
            registries = Registries{.global = ActionRegistry(), .project = std::nullopt};
            if (!projectRoot.isEmpty())
                registries->project = ActionRegistry(projectRoot);
        }
        const QString problem = work ? work(*registries) : QString();
        // Each has read only its own change.
        registries->global.reload();
        if (registries->project)
            registries->project->reload();
        QMetaObject::invokeMethod(
            this,
            [this, registries = std::move(registries), problem, done] {
                const QString id = currentId();
                m_registries = registries;
                dropSavedEdits();
                m_project->setEnabled(m_registries->project.has_value());
                fillList(id);
                const ActionRegistry &read =
                    m_registries->project ? *m_registries->project : m_registries->global;
                const QStringList warnings = read.warnings();
                if (!problem.isEmpty())
                    showNotice(problem, true);
                else if (!warnings.isEmpty())
                    showNotice(tr("This file is ignored: %1").arg(warnings.join(QLatin1Char('\n'))),
                               true);
                else
                    showNotice({});
                if (done)
                    done(problem);
            },
            Qt::QueuedConnection);
    });
}

void ActionsPage::setContext(const TemplateContext &current)
{
    m_current = current;
    m_registries.reset();
    run({});
}

const ActionRegistry *ActionsPage::registry() const
{
    if (!m_registries)
        return nullptr;
    return m_layer == ActionLayer::Global ? &m_registries->global : &*m_registries->project;
}

QString ActionsPage::currentId() const
{
    const QListWidgetItem *item = m_list->currentItem();
    return item ? item->data(Qt::UserRole).toString() : QString();
}

const ActionRegistry::Entry *ActionsPage::currentEntry() const
{
    return registry() ? registry()->entry(currentId()) : nullptr;
}

bool ActionsPage::isCustomHere(const ActionRegistry::Entry &entry) const
{
    return !entry.builtIn && (m_layer == ActionLayer::Global || entry.globalFields.isEmpty());
}

QStringList ActionsPage::changedHere(const ActionRegistry::Entry &entry) const
{
    return (m_layer == ActionLayer::Global ? entry.globalFields : entry.projectFields) +
           m_edits.value(m_layer).value(entry.action.id).keys();
}

QJsonObject ActionsPage::shownFields(ActionLayer layer, const ActionRegistry::Entry &entry) const
{
    QJsonObject fields = entry.action.toJson();
    const QJsonObject edits = m_edits.value(layer).value(entry.action.id);
    for (auto it = edits.begin(); it != edits.end(); ++it)
        fields.insert(it.key(), it.value());
    return fields;
}

ActionProblems ActionsPage::problemsOf(const ActionRegistry::Entry &entry) const
{
    const QString &id = entry.action.id;
    return m_edits.value(m_layer).contains(id)
               ? Action::parse(id, shownFields(m_layer, entry)).problems
               : entry.problems;
}

void ActionsPage::setLayer(ActionLayer layer)
{
    const QString id = currentId();
    m_layer = layer;
    fillList(id);
}

void ActionsPage::fillList(const QString &selectedId)
{
    {
        const QSignalBlocker blocker(m_list);
        m_list->clear();
        if (const ActionRegistry *shown = registry()) {
            for (const ActionRegistry::Entry &entry : shown->entries()) {
                auto *item = new QListWidgetItem(m_list);
                item->setData(Qt::UserRole, entry.action.id);
                updateListRow(m_list->row(item));
                if (entry.action.id == selectedId)
                    m_list->setCurrentItem(item);
            }
        }
        if (!m_list->currentItem())
            m_list->setCurrentRow(0);
    }
    showAction();
}

void ActionsPage::updateListRow(int row)
{
    QListWidgetItem *item = m_list->item(row);
    const QString id = item->data(Qt::UserRole).toString();
    const ActionRegistry::Entry *entry = registry()->entry(id);
    const QJsonObject fields = shownFields(m_layer, *entry);
    const QString title = fields.value(QStringLiteral("title")).toString();
    QString text = LineDiff::markHidden(title.trimmed().isEmpty() ? id : title);
    QStringList marks;
    if (!problemsOf(*entry).isEmpty())
        marks << tr("not valid");
    else if (!fields.value(QStringLiteral("enabled")).toBool())
        marks << tr("hidden");
    if (isCustomHere(*entry))
        marks << tr("custom");
    else if (!changedHere(*entry).isEmpty())
        marks << tr("changed here");
    else if (!entry->globalFields.isEmpty())
        marks << (entry->builtIn ? tr("changed globally") : tr("custom, global"));
    if (!marks.isEmpty())
        text += QLatin1Char('\n') + marks.join(QStringLiteral(", "));
    item->setText(text);
}

void ActionsPage::showAction()
{
    const ActionRegistry::Entry *entry = currentEntry();
    m_formRows->setEnabled(entry != nullptr);
    if (entry) {
        m_loading = true;
        const QJsonObject fields = shownFields(m_layer, *entry);
        for (const Field &field : std::as_const(m_fields))
            field.write(fields.value(field.name));
        m_loading = false;
    }
    updateState();
    updatePreview();
}

void ActionsPage::fieldEdited()
{
    const ActionRegistry::Entry *entry = currentEntry();
    if (m_loading || !entry)
        return;
    const QJsonObject saved = entry->action.toJson();
    QJsonObject edits;
    const auto keep = [&](const QString &name, const QJsonValue &value) {
        if (value != saved.value(name))
            edits.insert(name, value);
    };
    for (const Field &field : std::as_const(m_fields))
        keep(field.name, field.read());
    // An action that needs nothing must not attach anything. The context is not
    // in the form, so it follows this field.
    if (edits.value(kNeeds) == kNothing)
        keep(kContext, QJsonArray());

    QHash<QString, QJsonObject> &all = m_edits[m_layer];
    if (edits.isEmpty())
        all.remove(entry->action.id);
    else
        all.insert(entry->action.id, edits);
    updateListRow(m_list->currentRow());
    updateState();
    m_previewTimer->start();
}

// Everything around the values: problems, origins and buttons.
void ActionsPage::updateState()
{
    const ActionRegistry::Entry *entry = currentEntry();
    m_reset->setEnabled(false);
    m_resetAll->setEnabled(false);
    m_export->setEnabled(entry != nullptr);
    m_newDefault->setVisible(entry && registry()->isDefaultNewer(m_layer, entry->action.id));
    if (!entry)
        return;

    const QString &id = entry->action.id;
    const bool custom = isCustomHere(*entry);
    const QStringList changed = changedHere(*entry);
    const Action shown = Action::parse(id, shownFields(m_layer, *entry)).action;
    ActionProblems problems = problemsOf(*entry);

    for (const Field &field : std::as_const(m_fields)) {
        QStringList messages;
        problems.removeIf([&](const ActionProblem &problem) {
            if (problem.field.section(QLatin1Char('.'), 0, 0) != field.name)
                return false;
            messages << capitalized(problem.message);
            return true;
        });
        field.problem->setText(messages.join(QLatin1Char('\n')));
        field.problem->setVisible(!messages.isEmpty());
        setFlag(field.editor, "invalid", !messages.isEmpty());

        const bool changedField = changed.contains(field.name);
        field.origin->setVisible(!custom || m_edits.value(m_layer).value(id).contains(field.name));
        field.origin->setEnabled(changedField);
        field.origin->setText(changedField                               ? tr("Reset")
                              : entry->globalFields.contains(field.name) ? tr("From global")
                                                                         : tr("Default"));
    }

    QString state = LineDiff::markHidden(id) + QStringLiteral(" · ") +
                    (entry->builtIn ? tr("built-in action") : tr("custom action")) +
                    QStringLiteral(". ") + ActionImportDialog::rightsText(shown);
    for (const ActionProblem &problem : std::as_const(problems)) // of fields not in the form
        state += QLatin1Char('\n') +
                 capitalized((problem.field + QLatin1Char(' ') + problem.message).trimmed());
    m_state->setText(state);

    m_reset->setText(custom ? tr("Delete action…") : tr("Reset action"));
    m_reset->setEnabled(!changed.isEmpty());
    m_resetAll->setEnabled(std::ranges::any_of(registry()->entries(), [this](const auto &other) {
        return other.builtIn && !changedHere(other).isEmpty();
    }));
}

void ActionsPage::updatePreview()
{
    m_previewTimer->stop();
    const ActionRegistry::Entry *entry = currentEntry();
    if (!entry) {
        m_preview->clear();
        m_previewNote->clear();
        return;
    }
    Action action = Action::parse(entry->action.id, shownFields(m_layer, *entry)).action;
    // parse() leaves out a template it refuses for its length.
    if (action.templateText.isEmpty())
        action.templateText = m_template->toPlainText();
    const RenderedTemplate rendered = TemplateRenderer::preview(
        action, m_current.hasFile ? std::optional(m_current) : std::nullopt);

    const auto mark = [](QPlainTextEdit *edit, qsizetype start, qsizetype length) {
        QTextEdit::ExtraSelection selection;
        selection.cursor = QTextCursor(edit->document());
        selection.cursor.setPosition(int(start));
        selection.cursor.setPosition(int(start + length), QTextCursor::KeepAnchor);
        return selection;
    };
    m_preview->setPlainText(rendered.text);
    QList<QTextEdit::ExtraSelection> inserted;
    for (const RenderedTemplate::Range &range : rendered.inserted) {
        inserted.append(mark(m_preview, range.start, range.length));
        inserted.last().format.setBackground(palette().highlight());
    }
    m_preview->setExtraSelections(inserted);
    QList<QTextEdit::ExtraSelection> unknown;
    for (const TemplatePlaceholder &placeholder : rendered.unknown) {
        unknown.append(mark(m_template, placeholder.position, placeholder.length));
        unknown.last().format.setForeground(EditorTheme::kError);
    }
    m_template->setExtraSelections(unknown);

    QStringList attached;
    for (const Action::ContextKind kind : rendered.context) {
        attached << (kind == Action::ContextKind::File        ? tr("the open file")
                     : kind == Action::ContextKind::Selection ? tr("the selected text")
                                                              : tr("the lines around the cursor"));
    }
    m_previewNote->setText(
        (rendered.usesSampleData ? tr("Sample data.") : tr("With the values of the open editor.")) +
        QLatin1Char(' ') +
        (attached.isEmpty() ? tr("Nothing is attached.")
                            : tr("Refers to: %1.").arg(attached.join(QStringLiteral(", ")))));
}

void ActionsPage::showNotice(const QString &text, bool warning)
{
    m_notice->setText(wrappable(ActionImportDialog::markHidden(text)));
    m_notice->setVisible(!text.isEmpty());
    setFlag(m_notice, "warning", warning);
}

// Removes the edits that are the saved values by now.
void ActionsPage::dropSavedEdits()
{
    for (auto layer = m_edits.begin(); layer != m_edits.end(); ++layer) {
        if (layer.key() == ActionLayer::Project && !m_registries->project)
            continue;
        const ActionRegistry &registry = m_registries->of(layer.key());
        layer->removeIf([&registry](std::pair<const QString &, QJsonObject &> edit) {
            const ActionRegistry::Entry *entry = registry.entry(edit.first);
            if (!entry)
                return true; // deleted
            const QJsonObject saved = entry->action.toJson();
            for (const QString &name : edit.second.keys()) {
                if (edit.second.value(name) == saved.value(name))
                    edit.second.remove(name);
            }
            return edit.second.isEmpty();
        });
    }
}

bool ActionsPage::checkEdits()
{
    for (const ActionLayer layer : {ActionLayer::Global, ActionLayer::Project}) {
        const QHash<QString, QJsonObject> edits = m_edits.value(layer);
        for (auto it = edits.begin(); it != edits.end(); ++it) {
            const ActionRegistry::Entry *entry = m_registries->of(layer).entry(it.key());
            if (!entry || Action::parse(it.key(), shownFields(layer, *entry)).problems.isEmpty())
                continue;
            (layer == ActionLayer::Global ? m_global : m_project)->setChecked(true);
            fillList(it.key());
            showNotice(tr("This action is not valid yet. Correct it or reset it."), true);
            return false;
        }
    }
    return true;
}

void ActionsPage::save(const std::function<void(bool saved)> &done)
{
    const bool nothing =
        std::ranges::all_of(m_edits, [](const auto &edits) { return edits.isEmpty(); });
    if (nothing) {
        done(true);
        return;
    }
    run(
        [all = m_edits](Registries &registries) {
            QStringList problems;
            for (const ActionLayer layer : {ActionLayer::Global, ActionLayer::Project}) {
                const QHash<QString, QJsonObject> edits = all.value(layer);
                for (auto it = edits.begin(); it != edits.end(); ++it) {
                    const ActionProblems found =
                        registries.of(layer).setFields(layer, it.key(), it.value());
                    if (!found.isEmpty())
                        problems << it.key() + QStringLiteral(": ") + describe(found);
                }
            }
            return problems.join(QLatin1Char('\n'));
        },
        [done](const QString &problem) { done(problem.isEmpty()); });
}

void ActionsPage::resetField(const Field &field)
{
    const ActionRegistry::Entry *entry = currentEntry();
    if (!entry)
        return;
    const QString id = entry->action.id;
    QStringList names{field.name};
    if (field.name == kNeeds)
        names << kContext; // it follows, see fieldEdited()
    QJsonObject &edits = m_edits[m_layer][id];
    for (const QString &name : std::as_const(names))
        edits.remove(name);
    if (edits.isEmpty())
        m_edits[m_layer].remove(id);

    const QStringList saved =
        m_layer == ActionLayer::Global ? entry->globalFields : entry->projectFields;
    names.removeIf([&](const QString &name) {
        // A context that does not come from "needs" stays.
        return !saved.contains(name) ||
               (name == kContext && entry->action.needs != Action::Needs::Nothing);
    });
    if (names.isEmpty()) {
        fillList(id);
        return;
    }
    run([layer = m_layer, id, names](Registries &registries) {
        for (const QString &name : names) {
            const ActionProblems problems = registries.of(layer).resetField(layer, id, name);
            if (!problems.isEmpty())
                return tr("The default does not fit the other changes:") + QLatin1Char('\n') +
                       describe(problems);
        }
        return QString();
    });
}

void ActionsPage::resetAction()
{
    const ActionRegistry::Entry *entry = currentEntry();
    if (!entry)
        return;
    const QString id = entry->action.id;
    if (isCustomHere(*entry)) {
        QMessageBox box(QMessageBox::Question, tr("Delete action"),
                        tr("Delete \"%1\"? This cannot be undone.")
                            .arg(LineDiff::markHidden(entry->action.title)),
                        QMessageBox::Cancel, this);
        box.setTextFormat(Qt::PlainText);
        const QPushButton *confirm = box.addButton(tr("Delete"), QMessageBox::AcceptRole);
        box.exec();
        if (box.clickedButton() != confirm)
            return;
    }
    m_edits[m_layer].remove(id);
    run([layer = m_layer, id](Registries &registries) {
        return describe(registries.of(layer).resetAction(layer, id));
    });
}

void ActionsPage::resetAll()
{
    QMessageBox box(QMessageBox::Question, tr("Reset all actions"),
                    m_layer == ActionLayer::Global
                        ? tr("Reset all built-in actions to their defaults? Custom actions stay.")
                        : tr("Remove the changes of this project from all built-in actions? "
                             "Custom actions stay."),
                    QMessageBox::Cancel, this);
    const QPushButton *confirm = box.addButton(tr("Reset"), QMessageBox::AcceptRole);
    box.exec();
    if (box.clickedButton() != confirm)
        return;
    for (const ActionRegistry::Entry &entry : registry()->entries()) {
        if (entry.builtIn)
            m_edits[m_layer].remove(entry.action.id);
    }
    run([layer = m_layer](Registries &registries) {
        return describe(registries.of(layer).resetBuiltInActions(layer));
    });
}

void ActionsPage::addAction(const QString &title, const QJsonObject &fields)
{
    if (!m_registries)
        return;
    auto newId = std::make_shared<QString>();
    run(
        [layer = m_layer, title, fields, newId](Registries &registries) {
            static const QRegularExpression notInId(QStringLiteral("[^a-z0-9]+"));
            QString base = title.toLower().replace(notInId, QStringLiteral("-")).left(34);
            while (base.startsWith(QLatin1Char('-')))
                base.remove(0, 1);
            while (base.endsWith(QLatin1Char('-')))
                base.chop(1);
            if (base.isEmpty() || !base.at(0).isLetter())
                base = QStringLiteral("action");
            QSet<QString> known = idsOf(registries.global);
            if (registries.project)
                known.unite(idsOf(*registries.project));
            *newId = base;
            for (int number = 2; known.contains(*newId); ++number)
                *newId = base + QStringLiteral("-%1").arg(number);

            QJsonObject action = fields;
            action.insert(QStringLiteral("title"), title);
            return describe(registries.of(layer).setFields(layer, *newId, action));
        },
        [this, newId](const QString &problem) {
            if (!problem.isEmpty())
                return;
            fillList(*newId);
            if (auto *edit = findChild<QLineEdit *>(QStringLiteral("actionField_title"))) {
                edit->setFocus();
                edit->selectAll();
            }
        });
}

void ActionsPage::chooseExport(const QStringList &ids)
{
    const bool unsaved = std::ranges::any_of(
        ids, [this](const QString &id) { return m_edits.value(m_layer).contains(id); });
    if (ids.isEmpty() || unsaved) {
        showNotice(unsaved ? tr("Apply your edits first. An export contains only saved actions.")
                           : tr("There are no changed or custom actions here."),
                   true);
        return;
    }
    const QString name = ids.size() == 1 ? ids.first() : QStringLiteral("actions");
    const QString path = QFileDialog::getSaveFileName(
        this, tr("Export actions"), name + QStringLiteral(".aiditor-actions.json"),
        tr("Actions (*.aiditor-actions.json)"));
    if (!path.isEmpty())
        exportTo(path, ids);
}

void ActionsPage::exportTo(const QString &path, const QStringList &ids)
{
    run(
        [layer = m_layer, path, ids](Registries &registries) {
            const std::expected<QByteArray, ActionProblems> bytes =
                registries.of(layer).exportActions(layer, ids);
            if (!bytes)
                return tr("Nothing was exported:") + QLatin1Char('\n') + describe(bytes.error());
            QSaveFile file(path);
            if (!file.open(QIODevice::WriteOnly) || file.write(*bytes) != bytes->size() ||
                !file.commit())
                return tr("%1 cannot be written: %2").arg(path, file.errorString());
            return QString();
        },
        [this, path](const QString &problem) {
            if (problem.isEmpty())
                showNotice(tr("Exported to %1").arg(path));
        });
}

void ActionsPage::importFrom(const QString &path)
{
    auto actions = std::make_shared<QList<ParsedAction>>();
    run(
        [path, actions](Registries &) {
            QFile file(path);
            if (!file.open(QIODevice::ReadOnly))
                return tr("%1 cannot be read: %2").arg(path, file.errorString());
            // One byte more than allowed is enough to be refused.
            const auto read =
                ActionRegistry::readImport(file.read(ActionRegistry::kMaxImportBytes + 1));
            if (!read)
                return path + QLatin1Char(' ') + read.error();
            if (read->isEmpty())
                return tr("%1 contains no actions.").arg(path);
            *actions = *read;
            return QString();
        },
        [this, actions](const QString &problem) {
            if (!problem.isEmpty())
                return;
            ActionImportDialog dialog(
                *actions, idsOf(m_registries->global),
                m_registries->project ? std::optional(idsOf(*m_registries->project)) : std::nullopt,
                m_layer, this);
            if (dialog.exec() != QDialog::Accepted)
                return;
            auto saved = std::make_shared<QStringList>();
            run(
                [layer = dialog.layer(), choices = dialog.choices(),
                 saved](Registries &registries) {
                    const auto result = registries.of(layer).importActions(layer, choices);
                    if (!result)
                        return tr("Nothing was imported:") + QLatin1Char('\n') +
                               describe(result.error());
                    *saved = *result;
                    return QString();
                },
                [this, saved, layer = dialog.layer()](const QString &importProblem) {
                    if (!importProblem.isEmpty())
                        return;
                    if (saved->isEmpty()) { // another window was faster
                        showNotice(tr("Nothing was imported. The actions exist already."), true);
                        return;
                    }
                    (layer == ActionLayer::Global ? m_global : m_project)->setChecked(true);
                    fillList(saved->first());
                    showNotice(tr("Imported: %1").arg(saved->join(QStringLiteral(", "))));
                });
        });
}
