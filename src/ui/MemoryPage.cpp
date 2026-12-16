#include "MemoryPage.h"

#include "PageWidgets.h"
#include "plugins/PluginHost.h"
#include "plugins/PluginManifest.h"
#include "plugins/PluginSandbox.h"

#include <QAbstractTextDocumentLayout>
#include <QComboBox>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>

#include <algorithm>
#include <utility>

namespace {

constexpr qsizetype kMaxLogLines = 500;
constexpr qsizetype kMaxRowText = 60;
constexpr int kListWidth = 204;
constexpr int kRowTextWidth = kListWidth - 50; // without paddings and scroll bar
constexpr int kRowPadding = 12;
constexpr int kMinTextLines = 2;
constexpr int kMaxTextLines = 6;

// The beginning of a note for the list. The details show all of it.
QString excerpt(const QString &text)
{
    const QString line = MemoryUi::visible(text).simplified();
    if (line.size() <= kMaxRowText)
        return line;
    const qsizetype space = line.lastIndexOf(QLatin1Char(' '), kMaxRowText);
    return line.left(space > kMaxRowText / 2 ? space : kMaxRowText) + QStringLiteral(" …");
}

QString reasonText(const QString &because)
{
    if (because == QLatin1String("locked"))
        return MemoryPage::tr("You pinned or edited this note.");
    if (because == QLatin1String("hidden_characters"))
        return MemoryPage::tr("The text has hidden characters. They are shown as [U+…].");
    if (because == QLatin1String("other_plugin"))
        return MemoryPage::tr("Another assistant wrote this note.");
    if (because == QLatin1String("too_many"))
        return MemoryPage::tr("The assistant has already saved 10 notes in this run.");
    return {};
}

QString outsideText(OutsideContent outside)
{
    switch (outside) {
    case OutsideContent::No:
        break;
    case OutsideContent::Unknown:
        return MemoryPage::tr("This assistant can read web pages and run commands. AIditor cannot "
                              "see whether outside text played a role.");
    case OutsideContent::Yes:
        return MemoryPage::tr("Text from outside this project was part of the conversation.");
    }
    return {};
}

// As high as its text, within limits.
class NoteEdit : public QPlainTextEdit {
public:
    explicit NoteEdit(QWidget *parent)
        : QPlainTextEdit(parent)
    {
        connect(document()->documentLayout(), &QAbstractTextDocumentLayout::documentSizeChanged,
                this, &NoteEdit::fitHeight);
        fitHeight();
    }

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QPlainTextEdit::resizeEvent(event);
        fitHeight(); // the layout does not report lines that wrap in another way now
    }

private:
    void fitHeight()
    {
        // The size of this kind of document counts lines.
        const int lines =
            std::clamp(int(document()->size().height()), kMinTextLines, kMaxTextLines);
        setFixedHeight(lines * fontMetrics().lineSpacing() + 18);
    }
};
} // namespace

MemoryPage::MemoryPage(QWidget *parent)
    : QWidget(parent)
    , m_filter(new QComboBox(this))
    , m_list(new QListWidget(this))
    , m_empty(textLabel("emptyListHint", {}, m_list->viewport()))
    , m_confirmProject(new QWidget(this))
    , m_notice(textLabel("memoryNotice", {}, this))
{
    auto *title = new QLabel(tr("AI memory"), this);
    title->setObjectName(QStringLiteral("pageTitle"));

    m_filter->setObjectName(QStringLiteral("memoryFilter"));
    m_filter->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    for (const Filter filter :
         {Filter::Notes, Filter::Suggestions, Filter::NotReviewed, Filter::Archive})
        m_filter->addItem(QString(), int(filter));
    (new WheelGuard(this))->guard(m_filter);
    connect(m_filter, &QComboBox::currentIndexChanged, this, [this] {
        showNotice({});
        updateList();
    });
    auto *add = button("memoryNew", tr("New note…"), this);
    connect(add, &QPushButton::clicked, this, &MemoryPage::addNote);
    auto *log = button("memoryShowLog", tr("Change log…"), this);
    connect(log, &QPushButton::clicked, this, &MemoryPage::showLog);
    auto *toolbar = new QHBoxLayout;
    toolbar->setSpacing(8);
    toolbar->addWidget(m_filter);
    toolbar->addStretch(1);
    toolbar->addWidget(add);
    toolbar->addWidget(log);

    m_list->setObjectName(QStringLiteral("memoryList"));
    m_list->setFixedWidth(kListWidth);
    m_list->setWordWrap(true);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    connect(m_list, &QListWidget::currentRowChanged, this, &MemoryPage::updateDetails);
    m_empty->setAlignment(Qt::AlignCenter);
    m_empty->setAttribute(Qt::WA_TransparentForMouseEvents);
    auto *emptyLayout = new QVBoxLayout(m_list->viewport());
    emptyLayout->addWidget(m_empty);

    auto *content = new QHBoxLayout;
    content->setSpacing(16);
    content->addWidget(m_list);
    content->addWidget(createDetails(), 1);

    auto *useHere = button("memoryConfirmProject", tr("Use them here"), m_confirmProject);
    connect(useHere, &QPushButton::clicked, this, [this] {
        perform([store = &m_service->store()](bool, const MemoryStore::Done &done) {
            store->confirmProject(done);
        });
    });
    auto *confirmLayout = new QHBoxLayout(m_confirmProject);
    confirmLayout->setContentsMargins(0, 0, 0, 0);
    confirmLayout->setSpacing(8);
    QLabel *confirmText = textLabel("memoryNotice",
                                    tr("The notes of this project were written for another folder "
                                       "at the same place. Assistants do not get them yet."),
                                    m_confirmProject);
    setFlag(confirmText, "warning", true);
    confirmLayout->addWidget(confirmText, 1);
    confirmLayout->addWidget(useHere);
    m_confirmProject->hide();
    m_notice->hide();

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 20, 24, 20);
    layout->setSpacing(10);
    layout->addWidget(title);
    layout->addWidget(createModes());
    layout->addWidget(sectionHeader(tr("Notes"), this));
    layout->addLayout(toolbar);
    layout->addWidget(m_confirmProject);
    layout->addLayout(content, 1);
    layout->addWidget(m_notice);
    layout->addWidget(textLabel(
        "mutedCaption", tr("Notes inform the assistant. They do not enforce anything."), this));
    setEnabled(false);
    updateAll();
}

QWidget *MemoryPage::createModes()
{
    auto *modes = new QWidget(this);
    m_modeRow = new QWidget(modes);
    auto *guard = new WheelGuard(this);
    m_plugin = new QComboBox(m_modeRow);
    m_plugin->setObjectName(QStringLiteral("memoryPlugin"));
    m_plugin->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    guard->guard(m_plugin);
    connect(m_plugin, &QComboBox::activated, this, &MemoryPage::updateModes);
    const auto modeBox = [&](const char *name, MemoryScope scope) {
        auto *box = new QComboBox(m_modeRow);
        box->setObjectName(QLatin1String(name));
        box->addItem(tr("Off"), int(MemoryMode::Off));
        box->addItem(tr("Ask"), int(MemoryMode::Ask));
        box->addItem(tr("Auto"), int(MemoryMode::Auto));
        guard->guard(box);
        connect(box, &QComboBox::activated, this, [this, box, scope] { chooseMode(box, scope); });
        return box;
    };
    m_projectMode = modeBox("memoryProjectMode", MemoryScope::Project);
    m_userMode = modeBox("memoryUserMode", MemoryScope::User);

    auto *row = new QHBoxLayout(m_modeRow);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(8);
    row->addWidget(m_plugin);
    row->addStretch(1);
    row->addWidget(new QLabel(MemoryUi::nameOf(MemoryScope::Project) + QLatin1Char(':'), modes));
    row->addWidget(m_projectMode);
    row->addSpacing(8);
    row->addWidget(new QLabel(MemoryUi::nameOf(MemoryScope::User) + QLatin1Char(':'), modes));
    row->addWidget(m_userMode);

    m_modeNote = textLabel("mutedCaption", {}, modes);
    m_modeWarning = textLabel("memoryModeWarning", {}, modes);

    auto *layout = new QVBoxLayout(modes);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(8);
    layout->addWidget(sectionHeader(tr("What an assistant may do"), modes));
    layout->addWidget(m_modeRow);
    layout->addWidget(m_modeNote);
    layout->addWidget(m_modeWarning);
    return modes;
}

QWidget *MemoryPage::createDetails()
{
    auto *details = new QWidget(this);
    auto *scroll = new QScrollArea(details);
    scroll->setObjectName(QStringLiteral("memoryDetails"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_details = new QWidget(scroll);
    m_details->setObjectName(QStringLiteral("memoryDetailsBody"));
    m_state = textLabel("memoryState", {}, m_details);
    m_before = textLabel("memoryBefore", {}, m_details);
    m_text = new NoteEdit(m_details);
    m_text->setObjectName(QStringLiteral("memoryNote"));
    m_text->setProperty("memoryText", true);
    m_text->setTabChangesFocus(true);
    connect(m_text, &QPlainTextEdit::textChanged, this, &MemoryPage::textEdited);
    m_problem = textLabel("memoryProblem", {}, m_details);
    m_info = textLabel("mutedCaption", {}, m_details);
    m_info->setObjectName(QStringLiteral("memoryInfo"));
    m_outside = textLabel("memoryOutside", {}, m_details);

    m_buttons = new QWidget(details);
    auto *grid = new QGridLayout(m_buttons);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setSpacing(8);
    // One row per group; hidden buttons take no room.
    const auto addRow = [this, grid](const QList<QPushButton *> &buttons) {
        auto *row = new QHBoxLayout;
        row->setSpacing(8);
        for (QPushButton *button : buttons)
            row->addWidget(button);
        row->addStretch(1);
        grid->addLayout(row, grid->rowCount(), 0);
    };
    addRow({addButton("memorySave", tr("Save"), &MemoryPage::saveText),
            addButton("memoryDiscard", tr("Discard edits"), &MemoryPage::discardText),
            addButton("memoryKeep", tr("Keep"), &MemoryPage::keep),
            addButton("memoryUndo", tr("Undo this change"), &MemoryPage::undo),
            addButton("memoryAccept", {}, &MemoryPage::acceptSuggestion),
            addButton("memoryEditSuggestion", tr("Edit"), &MemoryPage::editSuggestion),
            addButton("memoryReject", tr("Reject"), &MemoryPage::rejectSuggestion)});
    addRow({addButton("memoryPin", {}, &MemoryPage::togglePinned),
            addButton("memoryArchive", {}, &MemoryPage::archiveOrRestore),
            addButton("memoryHistory", tr("History…"), &MemoryPage::showHistory),
            addButton("memoryDelete", tr("Delete…"), &MemoryPage::deleteEntry)});
    addRow({addButton("memoryMove", {}, &MemoryPage::moveToOtherScope),
            addButton("memoryUnlock", tr("Let assistants change it"), &MemoryPage::unlock)});

    auto *layout = new QVBoxLayout(m_details);
    layout->setContentsMargins(0, 0, 8, 0);
    layout->setSpacing(8);
    layout->addWidget(m_state);
    layout->addWidget(m_before);
    layout->addWidget(m_text);
    layout->addWidget(m_problem);
    layout->addWidget(m_outside);
    layout->addWidget(m_info);
    layout->addStretch(1);
    scroll->setWidget(m_details);

    // Always in view, however long the note is.
    auto *all = new QVBoxLayout(details);
    all->setContentsMargins(0, 0, 0, 0);
    all->setSpacing(8);
    all->addWidget(scroll, 1);
    all->addWidget(m_buttons);
    return details;
}

QPushButton *MemoryPage::addButton(const char *name, const QString &text,
                                   void (MemoryPage::*slot)())
{
    QPushButton *result = button(name, text, m_buttons);
    connect(result, &QPushButton::clicked, this, slot);
    m_button.insert(QLatin1String(name), result);
    return result;
}

void MemoryPage::setService(MemoryService *service)
{
    m_service = service;
    m_host = service->host();
    setEnabled(true);
    connect(service, &MemoryService::changed, this, &MemoryPage::updateAll);
    service->load();
    service->store().refresh(); // another window may have changed the notes
    updateAll();
}

void MemoryPage::showSuggestions()
{
    if (m_service && m_service->suggestionCount() > 0)
        setFilter(Filter::Suggestions);
}

// ---------------------------------------------------------------------------
// Modes
// ---------------------------------------------------------------------------

void MemoryPage::updateAll()
{
    updatePlugins();
    updateModes();
    updateList();
    const MemoryFile *project = m_service && m_service->store().snapshot().project
                                    ? &*m_service->store().snapshot().project
                                    : nullptr;
    m_confirmProject->setVisible(project && project->needsConfirmation);
}

void MemoryPage::updatePlugins()
{
    QString selected = m_plugin->currentData().toString();
    m_plugin->clear();
    if (m_host) {
        for (const PluginManifest &known : m_host->available()) {
            if (known.assistant && known.permissions.contains(QLatin1String("assistant.memory")))
                m_plugin->addItem(known.name, known.id);
        }
    }
    for (int i = 0; i < m_plugin->count() && selected.isEmpty(); ++i) {
        const QString id = m_plugin->itemData(i).toString();
        if (m_host->runningPlugin(id))
            selected = id; // the one in use is the likely one
    }
    m_plugin->setCurrentIndex(std::max(0, m_plugin->findData(selected)));
    m_modeRow->setVisible(m_plugin->count() > 0);
}

const PluginManifest *MemoryPage::manifest() const
{
    return m_host ? m_host->manifestById(m_plugin->currentData().toString()) : nullptr;
}

MemoryUi::PluginNames MemoryPage::pluginNames() const
{
    return [host = m_host](const QString &id) {
        const PluginManifest *known = host ? host->manifestById(id) : nullptr;
        return known ? known->name : id;
    };
}

void MemoryPage::updateModes()
{
    const PluginManifest *plugin = manifest();
    if (!plugin) {
        m_modeNote->setText(tr("No installed assistant asks for the right to use notes."));
        m_modeWarning->hide();
        return;
    }
    const QString root = m_service->projectRoot();
    const MemoryMode user = m_service->mode(plugin->id, MemoryScope::User);
    const MemoryMode project = m_service->mode(plugin->id, MemoryScope::Project);
    m_userMode->setCurrentIndex(m_userMode->findData(int(user)));
    m_projectMode->setCurrentIndex(m_projectMode->findData(int(project)));
    m_projectMode->setEnabled(!root.isEmpty());
    m_projectMode->setToolTip(root.isEmpty() ? tr("No project is open.") : QString());

    // The files are read again only if something else is shown than before.
    const bool isAuto = user == MemoryMode::Auto || project == MemoryMode::Auto;
    const QString shown =
        QStringList{plugin->id, root, QString::number(int(user)), QString::number(int(project))}
            .join(QChar(0));
    if (std::exchange(m_checked, shown) != shown) {
        m_autoChanged = false;
        for (const MemoryScope scope : {MemoryScope::User, MemoryScope::Project}) {
            if (m_service->mode(plugin->id, scope) != MemoryMode::Auto)
                continue;
            m_service->checkAuto(plugin->id, scope, [self = QPointer(this), shown](bool changed) {
                if (!self || self->m_checked != shown || !changed)
                    return;
                self->m_autoChanged = true;
                self->updateModes();
            });
        }
    }

    const bool off = user == MemoryMode::Off && project == MemoryMode::Off;
    QStringList notes{tr("Off: the assistant gets no notes. Ask: it gets the notes, and its "
                         "changes wait for you as suggestions. Auto: it changes notes without "
                         "asking.")};
    if (!off && !m_host->runningPlugin(plugin->id))
        notes << tr("%1 is not enabled.").arg(plugin->name);
    if (plugin->assistant->ownMemory)
        notes << tr("This assistant also keeps its own memory. These settings do not control it.");
    m_modeNote->setText(notes.join(QLatin1Char('\n')));

    QStringList warnings;
    if (!PluginSandbox::available()) {
        warnings << tr("bubblewrap (bwrap) is not installed. Without its sandbox an assistant "
                       "could change the files of the memory, so every mode counts as Off.");
    }
    if (isAuto && m_autoChanged) {
        warnings << tr("The files of %1 have changed since you chose Auto. It asks until you "
                       "choose Auto again.")
                        .arg(plugin->name);
    }
    if (!off && plugin->usesNetwork()) {
        warnings
            << tr("%1 sends the notes to %2.").arg(plugin->name, MemoryUi::serversText(*plugin));
    }
    m_modeWarning->setText(warnings.join(QLatin1Char('\n')));
    m_modeWarning->setVisible(!warnings.isEmpty());
}

void MemoryPage::chooseMode(QComboBox *box, MemoryScope scope)
{
    const PluginManifest *found = manifest();
    if (!found)
        return;
    const PluginManifest plugin = *found; // the dialog lets other things happen
    const auto mode = MemoryMode(box->currentData().toInt());
    if (mode == MemoryMode::Auto &&
        !MemoryUi::confirmAuto(plugin, scope, QFileInfo(m_service->projectRoot()).fileName(),
                               this)) {
        updateModes(); // back to the stored one
        return;
    }
    m_checked.clear(); // Auto may have been chosen again
    m_service->setMode(plugin.id, scope, mode, [self = QPointer(this), plugin](bool ok) {
        if (!self)
            return;
        self->updateModes();
        self->showNotice(ok ? QString()
                            : tr("The mode could not be set. Auto needs a plugin whose files can "
                                 "all be checked, and %1 may have a link that leads out of its "
                                 "folder.")
                                  .arg(plugin.name),
                         !ok);
    });
}

// ---------------------------------------------------------------------------
// List
// ---------------------------------------------------------------------------

void MemoryPage::eachDocument(const std::function<void(const MemoryDocument &)> &visit) const
{
    if (!m_service)
        return;
    const MemorySnapshot &files = m_service->store().snapshot();
    if (files.project && files.project->error.isEmpty())
        visit(files.project->document);
    if (files.user.error.isEmpty())
        visit(files.user.document);
}

const MemoryEntry *MemoryPage::entry(const QString &id) const
{
    const MemoryEntry *result = nullptr;
    eachDocument([&](const MemoryDocument &document) {
        if (!result)
            result = document.entry(id);
    });
    return result;
}

const MemorySuggestion *MemoryPage::suggestion(const QString &id) const
{
    const MemorySuggestion *result = nullptr;
    eachDocument([&](const MemoryDocument &document) {
        for (const MemorySuggestion &known : document.suggestions) {
            if (known.id == id)
                result = &known;
        }
    });
    return result;
}

MemoryPage::Filter MemoryPage::filter() const
{
    return Filter(m_filter->currentData().toInt());
}

void MemoryPage::setFilter(Filter filter)
{
    m_filter->setCurrentIndex(m_filter->findData(int(filter)));
}

QString MemoryPage::currentId() const
{
    const QListWidgetItem *item = m_list->currentItem();
    return item ? item->data(Qt::UserRole).toString() : QString();
}

void MemoryPage::updateList()
{
    QHash<Filter, int> counts;
    {
        const QSignalBlocker blocker(m_list);
        const QString selected = currentId();
        const int selectedRow = m_list->currentRow();
        m_list->clear();
        const auto addRow = [&](const QString &id, const QString &text, const QStringList &marks) {
            auto *item = new QListWidgetItem(
                excerpt(text) + QLatin1Char('\n') + marks.join(QStringLiteral(", ")), m_list);
            item->setData(Qt::UserRole, id);
            // Qt leaves out lines of a tall row unless it gets its height.
            const QRect needed = m_list->fontMetrics().boundingRect(
                QRect(0, 0, kRowTextWidth, 1000), Qt::TextWordWrap, item->text());
            item->setSizeHint({0, needed.height() + kRowPadding});
            if (id == selected)
                m_list->setCurrentItem(item);
        };
        const auto shows = [&](Filter kind) {
            ++counts[kind];
            return kind == filter();
        };
        eachDocument([&](const MemoryDocument &document) {
            const QString scope = MemoryUi::nameOf(document.scope);
            QList<const MemoryEntry *> entries;
            for (const MemoryEntry &known : document.entries)
                entries.append(&known);
            std::stable_sort(entries.begin(), entries.end(), [](const auto *a, const auto *b) {
                return std::pair(a->current.pinned, a->current.at) >
                       std::pair(b->current.pinned, b->current.at);
            });
            for (const MemoryEntry *known : std::as_const(entries)) {
                bool shown = shows(known->current.archived ? Filter::Archive : Filter::Notes);
                if (!known->reviewed && shows(Filter::NotReviewed))
                    shown = true;
                if (!shown)
                    continue;
                QStringList marks{scope};
                if (known->current.pinned)
                    marks << tr("pinned");
                if (!known->reviewed)
                    marks << tr("not reviewed");
                if (known->current.archived && filter() != Filter::Archive)
                    marks << tr("archived");
                if (m_drafts.contains(known->id))
                    marks << tr("not saved");
                addRow(known->id, known->current.text, marks);
            }
            for (const MemorySuggestion &waiting : document.suggestions) {
                if (!shows(Filter::Suggestions))
                    continue;
                const MemoryEntry *target = document.entry(waiting.entry);
                addRow(waiting.id,
                       waiting.op == MemoryOp::Archive && target ? target->current.text
                                                                 : waiting.text,
                       {scope, waiting.op == MemoryOp::Create   ? tr("new note")
                               : waiting.op == MemoryOp::Update ? tr("change")
                                                                : tr("archive")});
            }
        });
        // After a deletion or a decision the next one is shown.
        if (!m_list->currentItem() && m_list->count() > 0)
            m_list->setCurrentRow(std::clamp(selectedRow, 0, m_list->count() - 1));
    }

    const QSignalBlocker blocker(m_filter);
    for (int i = 0; i < m_filter->count(); ++i) {
        const auto kind = Filter(m_filter->itemData(i).toInt());
        const QString name = kind == Filter::Notes         ? tr("Notes (%1)")
                             : kind == Filter::Suggestions ? tr("Suggestions (%1)")
                             : kind == Filter::NotReviewed ? tr("Not reviewed (%1)")
                                                           : tr("Archive (%1)");
        m_filter->setItemText(i, name.arg(counts.value(kind)));
    }
    switch (filter()) {
    case Filter::Notes:
        m_empty->setText(tr("No notes yet. Write one, or let an assistant suggest some."));
        break;
    case Filter::Suggestions:
        m_empty->setText(tr("No suggestions are waiting."));
        break;
    case Filter::NotReviewed:
        m_empty->setText(tr("You have seen every change that was saved without asking."));
        break;
    case Filter::Archive:
        m_empty->setText(tr("The archive is empty."));
        break;
    }
    m_empty->setVisible(m_list->count() == 0);

    // A note that is gone or in the archive has no text to save.
    m_drafts.removeIf([this](std::pair<const QString &, Draft &> draft) {
        const MemoryEntry *known = entry(draft.first);
        return !known || known->current.archived;
    });
    updateDetails();

    if (m_service) {
        const MemorySnapshot &files = m_service->store().snapshot();
        for (const MemoryFile *file : {&files.user, files.project ? &*files.project : nullptr}) {
            if (file && !file->error.isEmpty()) {
                showNotice(tr("This file is ignored and never overwritten: %1 %2")
                               .arg(file->path, file->error),
                           true);
            }
        }
    }
}

// ---------------------------------------------------------------------------
// Details
// ---------------------------------------------------------------------------

void MemoryPage::updateDetails()
{
    const QString id = currentId();
    if (std::exchange(m_shown, id) != id)
        m_editsSuggestion = false;
    for (QPushButton *button : std::as_const(m_button))
        button->hide();
    m_before->hide();
    m_problem->hide();
    m_details->setVisible(!id.isEmpty());

    const MemoryEntry *shownEntry = entry(id);
    const MemorySuggestion *shownSuggestion = shownEntry ? nullptr : suggestion(id);
    eachDocument([&](const MemoryDocument &document) {
        if (shownEntry && document.entry(id))
            showEntry(*shownEntry, document.scope);
        else if (shownSuggestion &&
                 std::ranges::any_of(document.suggestions,
                                     [&id](const auto &known) { return known.id == id; }))
            showSuggestion(*shownSuggestion, document.scope);
    });
}

void MemoryPage::showText(const QString &text, bool editable)
{
    m_text->setReadOnly(!editable);
    setFlag(m_text, "fixed", !editable);
    if (m_text->toPlainText() == text)
        return; // keeps the cursor
    m_loading = true;
    m_text->setPlainText(text);
    m_loading = false;
}

void MemoryPage::showEntry(const MemoryEntry &entry, MemoryScope scope)
{
    const auto draft = m_drafts.constFind(entry.id);
    const bool edited = draft != m_drafts.cend();
    const bool archived = entry.current.archived;
    // Without codes for the few invisible characters a saved note can have: they
    // would become part of the text with the next edit.
    showText(edited     ? draft->text
             : archived ? MemoryUi::visible(entry.current.text)
                        : entry.current.text,
             !archived);

    QStringList state{MemoryUi::nameOf(scope), tr("version %1").arg(entry.current.version)};
    if (archived)
        state << tr("archived");
    if (entry.current.pinned)
        state << tr("pinned");
    if (!entry.reviewed)
        state << tr("saved without asking, not reviewed");
    m_state->setText(state.join(QStringLiteral(" · ")));

    if (edited) {
        const qsizetype length = MemoryText::length(MemoryText::cleaned(draft->text));
        const bool valid = length > 0 && length <= MemoryText::kMaxLength;
        m_problem->setText(tr("A note has 1 to %1 characters. This one has %2.")
                               .arg(MemoryText::kMaxLength)
                               .arg(length));
        m_problem->setVisible(!valid);
        m_button[QStringLiteral("memorySave")]->setEnabled(valid);
        m_button[QStringLiteral("memorySave")]->show();
        m_button[QStringLiteral("memoryDiscard")]->show();
    } else {
        // All of these work on the saved text, so not while there is another one.
        const auto show = [this](const char *name, const QString &text = {}) {
            QPushButton *button = m_button[QLatin1String(name)];
            if (!text.isEmpty())
                button->setText(text);
            button->show();
        };
        if (!entry.reviewed) {
            show("memoryKeep");
            show("memoryUndo");
        }
        if (!archived) {
            show("memoryPin", entry.current.pinned ? tr("Unpin") : tr("Pin"));
            if (scope == MemoryScope::Project || m_service->store().snapshot().project) {
                show("memoryMove", scope == MemoryScope::Project ? tr("Move to all projects")
                                                                 : tr("Move to this project"));
            }
            if (entry.userEdited)
                show("memoryUnlock");
        }
        show("memoryArchive", archived ? tr("Restore") : tr("Archive"));
        show("memoryHistory");
        show("memoryDelete");
    }

    const MemoryVersion &first = entry.history.isEmpty() ? entry.current : entry.history.first();
    const MemoryUi::PluginNames names = pluginNames();
    const auto sentence = [](QString text) {
        text[0] = text.at(0).toUpper();
        return text + QLatin1Char('.');
    };
    QStringList info{sentence(MemoryUi::changeText(entry.current, names))};
    if (!entry.current.reason.isEmpty())
        info << tr("Reason: %1").arg(MemoryUi::visible(entry.current.reason));
    if (first.version != entry.current.version)
        info << sentence(MemoryUi::changeText(first, names));
    if (!entry.origin.file.isEmpty())
        info << tr("Selected in %1.").arg(MemoryUi::visible(entry.origin.file));
    if (entry.isLocked() && !archived)
        info << tr("Assistants can only suggest changes, because you pinned or edited it.");
    m_info->setText(info.join(QLatin1Char('\n')));
    const QString outside = outsideText(entry.origin.outside);
    m_outside->setText(outside);
    m_outside->setVisible(!outside.isEmpty());
}

void MemoryPage::showSuggestion(const MemorySuggestion &suggestion, MemoryScope scope)
{
    const QString name = MemoryUi::visible(pluginNames()(suggestion.by.plugin));
    const MemoryEntry *target = entry(suggestion.entry);
    switch (suggestion.op) {
    case MemoryOp::Create:
        m_state->setText(tr("%1 wants to remember:").arg(name));
        break;
    case MemoryOp::Update:
        m_state->setText(tr("%1 wants to change this note:").arg(name));
        break;
    default:
        m_state->setText(tr("%1 wants to archive this note:").arg(name));
        break;
    }
    if (suggestion.op == MemoryOp::Update) {
        m_before->setText(tr("Now: %1").arg(target ? MemoryUi::visible(target->current.text)
                                                   : tr("The note does not exist any more.")));
        m_before->show();
    }
    const bool archives = suggestion.op == MemoryOp::Archive;
    if (archives)
        showText(target ? MemoryUi::visible(target->current.text) : QString(), false);
    else if (!m_editsSuggestion)
        showText(MemoryUi::visible(suggestion.text), false);

    QPushButton *accept = m_button[QStringLiteral("memoryAccept")];
    accept->setText(archives ? tr("Archive") : tr("Save"));
    accept->show();
    m_button[QStringLiteral("memoryEditSuggestion")]->setVisible(!archives && !m_editsSuggestion);
    m_button[QStringLiteral("memoryReject")]->show();

    QString model = MemoryUi::visible(suggestion.by.model);
    if (!model.isEmpty())
        model = tr(", model %1").arg(model);
    QStringList info{
        tr("For: %1. Suggested on %2%3.")
            .arg(MemoryUi::nameOf(scope), MemoryUi::timeText(suggestion.createdAt), model)};
    if (!suggestion.reason.isEmpty())
        info << tr("Reason: %1").arg(MemoryUi::visible(suggestion.reason));
    if (const QString because = reasonText(suggestion.because); !because.isEmpty())
        info << because;
    if (target && target->current.version != suggestion.baseVersion)
        info << tr("The note has changed since then.");
    m_info->setText(info.join(QLatin1Char('\n')));
    const QString outside = outsideText(suggestion.outside);
    m_outside->setText(outside);
    m_outside->setVisible(!outside.isEmpty());
}

void MemoryPage::textEdited()
{
    const MemoryEntry *edited = entry(m_shown);
    if (m_loading || !edited)
        return;
    const QString text = m_text->toPlainText();
    if (text == edited->current.text)
        m_drafts.remove(m_shown);
    else if (const auto draft = m_drafts.find(m_shown); draft != m_drafts.end())
        draft->text = text;
    else
        m_drafts.insert(m_shown, {edited->current.version, text});
    updateList();
}

void MemoryPage::showNotice(const QString &text, bool warning)
{
    m_notice->setText(MemoryUi::visible(text).replace(QLatin1Char('/'), QStringLiteral("/​")));
    m_notice->setVisible(!text.isEmpty());
    setFlag(m_notice, "warning", warning);
}

// ---------------------------------------------------------------------------
// Changes
// ---------------------------------------------------------------------------

void MemoryPage::perform(const Change &change, const std::function<void(bool ok)> &done)
{
    // The result may come after the dialog was closed.
    const auto finish = [self = QPointer(this), done](const MemoryResult &result) {
        if (!self)
            return;
        self->showNotice(result.message, true);
        if (done)
            done(result.ok);
    };
    change(false, [self = QPointer(this), change, finish](const MemoryResult &result) {
        const bool secret = result.code == QLatin1String("looks_like_secret");
        if (!self || (!secret && result.code != QLatin1String("hidden_characters"))) {
            finish(result);
            return;
        }
        QMessageBox box(QMessageBox::Warning, tr("Check this note"),
                        secret ? tr("The text looks like a password or key. Every assistant that "
                                    "gets this note can read it. Save it anyway?")
                               : tr("The text has hidden characters. They are removed. Save the "
                                    "visible text?"),
                        QMessageBox::Cancel, self);
        box.setObjectName(QStringLiteral("memoryTextWarning"));
        box.setTextFormat(Qt::PlainText);
        const QPushButton *confirm = box.addButton(tr("Save"), QMessageBox::AcceptRole);
        box.setDefaultButton(QMessageBox::Cancel);
        box.exec();
        if (box.clickedButton() == confirm)
            change(true, finish);
        else
            finish(result);
    });
}

void MemoryPage::saveText()
{
    const QString id = m_shown;
    const auto draft = m_drafts.constFind(id);
    if (draft == m_drafts.cend())
        return;
    perform(
        [store = &m_service->store(), id, saved = *draft](bool seen,
                                                          const MemoryStore::Done &done) {
            store->edit(id, saved.version, saved.text, seen, done);
        },
        [this, id](bool ok) {
            if (ok)
                m_drafts.remove(id);
            updateList();
        });
}

void MemoryPage::save(const std::function<void(bool saved)> &done)
{
    if (m_drafts.isEmpty()) {
        done(true);
        return;
    }
    const QString id = m_drafts.constBegin().key();
    const Draft draft = m_drafts.constBegin().value();
    perform(
        [store = &m_service->store(), id, draft](bool seen, const MemoryStore::Done &saved) {
            store->edit(id, draft.version, draft.text, seen, saved);
        },
        [this, id, done](bool ok) {
            if (ok) {
                m_drafts.remove(id);
                updateList();
                save(done);
                return;
            }
            const QString problem = m_notice->text();
            setFilter(Filter::Notes);
            for (int i = 0; i < m_list->count(); ++i) {
                if (m_list->item(i)->data(Qt::UserRole).toString() == id)
                    m_list->setCurrentRow(i);
            }
            showNotice(problem, true);
            done(false);
        });
}

void MemoryPage::discardText()
{
    m_drafts.remove(m_shown);
    showNotice({});
    updateList();
}

void MemoryPage::togglePinned()
{
    const MemoryEntry *shown = entry(m_shown);
    if (!shown)
        return;
    perform([store = &m_service->store(), id = shown->id, version = shown->current.version,
             pinned = !shown->current.pinned](bool, const MemoryStore::Done &done) {
        store->setPinned(id, version, pinned, done);
    });
}

void MemoryPage::archiveOrRestore()
{
    const MemoryEntry *shown = entry(m_shown);
    if (!shown)
        return;
    const QString id = shown->id;
    const int version = shown->current.version;
    MemoryStore *store = &m_service->store();
    if (shown->current.archived) {
        perform([=](bool seen, const MemoryStore::Done &done) {
            store->restore(id, version, seen, done);
        });
        return;
    }
    // A copy: the dialog lets other things happen.
    const MemorySnapshot files = store->snapshot();
    QList<const MemoryEntry *> others = MemoryUi::related(files, *shown);
    others.removeIf([](const MemoryEntry *other) { return other->current.archived; });
    if (!others.isEmpty() && !MemoryUi::confirmArchive(others, this))
        return;
    perform([=](bool, const MemoryStore::Done &done) { store->archive(id, version, done); });
}

void MemoryPage::showHistory()
{
    const MemoryEntry *shown = entry(m_shown);
    if (!shown)
        return;
    MemoryHistoryDialog dialog(*shown, pluginNames(), this);
    const QString id = shown->id;
    const int version = shown->current.version;
    MemoryStore *store = &m_service->store();
    if (dialog.exec() != QDialog::Accepted)
        return;
    if (const std::optional<int> chosen = dialog.chosenVersion()) {
        perform([=](bool seen, const MemoryStore::Done &done) {
            store->revert(id, version, *chosen, seen, done);
        });
        return;
    }
    QMessageBox box(QMessageBox::Question, tr("Delete older versions?"),
                    tr("All older versions of this note are removed. This cannot be undone."),
                    QMessageBox::Cancel, this);
    const QPushButton *confirm = box.addButton(tr("Delete for good"), QMessageBox::AcceptRole);
    box.setDefaultButton(QMessageBox::Cancel);
    box.exec();
    if (box.clickedButton() == confirm) {
        perform([=](bool, const MemoryStore::Done &done) { store->removeOlderVersions(id, done); });
    }
}

void MemoryPage::deleteEntry()
{
    const MemoryEntry *found = entry(m_shown);
    if (!found)
        return;
    const MemorySnapshot files = m_service->store().snapshot();
    const MemoryEntry shown = *found;
    if (!MemoryUi::confirmDelete(shown, MemoryUi::related(files, shown), this))
        return;
    perform([store = &m_service->store(), id = shown.id](bool, const MemoryStore::Done &done) {
        store->remove(id, done);
    });
}

void MemoryPage::unlock()
{
    const MemoryEntry *shown = entry(m_shown);
    if (!shown)
        return;
    perform([store = &m_service->store(), id = shown->id, version = shown->current.version](
                bool, const MemoryStore::Done &done) { store->unlock(id, version, done); });
}

void MemoryPage::moveToOtherScope()
{
    const MemoryEntry *shown = entry(m_shown);
    if (!shown)
        return;
    perform([store = &m_service->store(), id = shown->id,
             version = shown->current.version](bool, const MemoryStore::Done &done) {
        store->moveToOtherScope(id, version, done);
    });
}

void MemoryPage::keep()
{
    const MemoryEntry *shown = entry(m_shown);
    if (!shown)
        return;
    perform([store = &m_service->store(), id = shown->id, version = shown->current.version](
                bool, const MemoryStore::Done &done) { store->keep(id, version, done); });
}

void MemoryPage::undo()
{
    const MemoryEntry *shown = entry(m_shown);
    if (!shown)
        return;
    MemoryStore *store = &m_service->store();
    const QString id = shown->id;
    const int version = shown->current.version;
    if (shown->current.op == MemoryOp::Archive) {
        perform([=](bool seen, const MemoryStore::Done &done) {
            store->restore(id, version, seen, done);
        });
    } else if (shown->history.isEmpty()) { // it was new
        perform([=](bool, const MemoryStore::Done &done) { store->archive(id, version, done); });
    } else {
        perform(
            [=, before = shown->history.last().version](bool seen, const MemoryStore::Done &done) {
                store->revert(id, version, before, seen, done);
            });
    }
}

void MemoryPage::acceptSuggestion()
{
    const MemorySuggestion *shown = suggestion(m_shown);
    if (!shown)
        return;
    const MemoryEntry *target = entry(shown->entry);
    const std::optional<QString> text =
        m_editsSuggestion ? std::optional(m_text->toPlainText()) : std::nullopt;
    perform([store = &m_service->store(), id = shown->id,
             version = target ? target->current.version : 0,
             text](bool seen, const MemoryStore::Done &done) {
        store->acceptSuggestion(id, version, text, seen, done);
    });
}

void MemoryPage::editSuggestion()
{
    const MemorySuggestion *shown = suggestion(m_shown);
    if (!shown)
        return;
    m_editsSuggestion = true;
    showText(MemoryText::cleaned(shown->text), true);
    updateDetails();
    m_text->setFocus();
}

void MemoryPage::rejectSuggestion()
{
    if (!suggestion(m_shown))
        return;
    perform([store = &m_service->store(), id = m_shown](bool, const MemoryStore::Done &done) {
        store->rejectSuggestion(id, done);
    });
}

void MemoryPage::addNote()
{
    askForNote(MemoryScope::Project, {});
}

void MemoryPage::askForNote(MemoryScope scope, const QString &text)
{
    const bool hasProject = m_service->store().snapshot().project.has_value();
    auto *dialog = new MemoryNoteDialog(hasProject, scope, text, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(dialog, &QDialog::accepted, this, [this, dialog] {
        const MemoryScope chosen = dialog->scope();
        const QString note = dialog->text();
        perform(
            [store = &m_service->store(), chosen, note](bool seen, const MemoryStore::Done &done) {
                store->add(chosen, note, {}, seen, done);
            },
            [this, chosen, note](bool ok) {
                if (ok)
                    setFilter(Filter::Notes);
                else
                    askForNote(chosen, note); // so that the text is not lost
            });
    });
    dialog->open();
}

void MemoryPage::showLog()
{
    m_service->store().readLog(kMaxLogLines + 1,
                               [self = QPointer(this)](QList<MemoryLogLine> lines) {
                                   if (!self)
                                       return;
                                   const bool complete = lines.size() <= kMaxLogLines;
                                   if (!complete)
                                       lines.removeLast();
                                   MemoryUi::showLog(lines, complete, self->pluginNames(), self);
                               });
}
