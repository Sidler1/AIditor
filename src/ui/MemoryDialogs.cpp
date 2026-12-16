#include "MemoryDialogs.h"

#include "ActionImportDialog.h"
#include "PageWidgets.h"
#include "plugins/PluginManifest.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>

#include <algorithm>

namespace {

constexpr int kAutoWidth = 480;

QString tr(const char *text)
{
    return QCoreApplication::translate("MemoryUi", text);
}

QVBoxLayout *dialogLayout(QDialog *dialog)
{
    auto *layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(16, 16, 16, 16);
    layout->setSpacing(12);
    return layout;
}

QPlainTextEdit *readOnlyText(const char *objectName, const QString &text, QWidget *parent)
{
    auto *edit = new QPlainTextEdit(parent);
    edit->setObjectName(QLatin1String(objectName));
    edit->setProperty("memoryText", true);
    edit->setProperty("fixed", true);
    edit->setReadOnly(true);
    edit->setPlainText(text);
    return edit;
}

// Cancel is the button for Enter, so that nothing is confirmed by accident.
QPushButton *addButtons(QDialog *dialog, QVBoxLayout *layout, const QString &confirm)
{
    auto *cancel = new QPushButton(tr("Cancel"), dialog);
    cancel->setObjectName(QStringLiteral("memoryCancel"));
    cancel->setDefault(true);
    auto *ok = button("memoryConfirm", confirm, dialog);
    QObject::connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    QObject::connect(ok, &QPushButton::clicked, dialog, &QDialog::accept);
    auto *row = new QHBoxLayout;
    row->setSpacing(8);
    row->addStretch(1);
    row->addWidget(cancel);
    row->addWidget(ok);
    layout->addLayout(row);
    cancel->setFocus();
    return ok;
}

QString listText(const QList<const MemoryEntry *> &entries)
{
    QStringList lines;
    for (const MemoryEntry *entry : entries) {
        lines << (entry->current.archived ? tr("[archived] ") : QString()) +
                     MemoryUi::visible(entry->current.text);
    }
    return lines.join(QStringLiteral("\n\n"));
}

} // namespace

QString MemoryUi::nameOf(MemoryScope scope)
{
    return scope == MemoryScope::User ? tr("All projects") : tr("This project");
}

QString MemoryUi::timeText(const QDateTime &time)
{
    return time.toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm"));
}

QString MemoryUi::visible(const QString &text)
{
    return ActionImportDialog::markHidden(text);
}

QString MemoryUi::changeText(const MemoryVersion &version, const PluginNames &names)
{
    const QString what = [&version] {
        switch (version.op) {
        case MemoryOp::Create:
            return tr("added");
        case MemoryOp::Update:
            return tr("changed");
        case MemoryOp::Archive:
            return tr("archived");
        case MemoryOp::Restore:
            return tr("restored");
        case MemoryOp::Pin:
            return tr("pinned");
        case MemoryOp::Unpin:
            return tr("unpinned");
        case MemoryOp::Unlock:
            return tr("unlocked");
        case MemoryOp::Revert:
            break;
        }
        return tr("set back to an older version");
    }();
    QString who = tr("you");
    if (!version.by.isUser()) {
        who = names(version.by.plugin);
        if (!version.by.model.isEmpty())
            who += QStringLiteral(" (%1)").arg(version.by.model);
    }
    QString result = tr("%1 by %2 on %3").arg(what, visible(who), timeText(version.at));
    if (version.by.approved == QLatin1String("auto"))
        result += tr(", without asking you");
    else if (version.by.approved == QLatin1String("dialog"))
        result += tr(", accepted by you");
    return result;
}

QString MemoryUi::serversText(const PluginManifest &manifest)
{
    if (manifest.allHosts)
        return tr("any server on the internet");
    return manifest.networkHosts.join(QStringLiteral(", "));
}

QList<const MemoryEntry *> MemoryUi::related(const MemorySnapshot &files, const MemoryEntry &entry)
{
    QList<const MemoryEntry *> result;
    const QString text = entry.current.text;
    for (const MemoryFile *file : {&files.user, files.project ? &*files.project : nullptr}) {
        if (!file)
            continue;
        for (const MemoryEntry &other : file->document.entries) {
            const bool sameText = other.current.text.contains(text, Qt::CaseInsensitive) ||
                                  text.contains(other.current.text, Qt::CaseInsensitive);
            const bool sameConversation = !entry.origin.conversation.isEmpty() &&
                                          other.origin.conversation == entry.origin.conversation;
            if (other.id != entry.id && (sameText || sameConversation))
                result.append(&other);
        }
    }
    return result;
}

bool MemoryUi::confirmAuto(const PluginManifest &manifest, MemoryScope scope,
                           const QString &project, QWidget *parent)
{
    const bool user = scope == MemoryScope::User;
    const QString name = manifest.name.toHtmlEscaped();

    QDialog dialog(parent);
    dialog.setObjectName(QStringLiteral("memoryAutoDialog"));
    dialog.setWindowTitle(user ? tr("Save without asking in all projects?")
                               : tr("Save without asking in this project?"));
    dialog.setMinimumWidth(kAutoWidth);
    auto *layout = dialogLayout(&dialog);
    const auto addText = [&](const char *objectName, const QString &html) {
        QLabel *label = textLabel(objectName, {}, &dialog);
        label->setTextFormat(Qt::RichText);
        label->setText(html);
        layout->addWidget(label);
    };
    addText("memoryAutoText",
            user ? tr("<b>Warning:</b> %1 will add, change and archive notes that are used in "
                      "<b>every project</b>. A false note from one project then affects all "
                      "others. Text in a file or web page can trick an assistant into saving one. "
                      "We recommend \"Ask\".")
                       .arg(name)
                 : tr("%1 will add, change and archive notes about <b>%2</b> without asking. Text "
                      "in a file or web page can trick an assistant into saving a false note, and "
                      "later answers will use it. You can review and undo every change.")
                       .arg(name, project.toHtmlEscaped()));
    if (manifest.usesNetwork()) {
        addText(
            "memoryAutoCloud",
            tr("<b>Cloud plugin:</b> %1 sends your notes to %2. What comes back from there decides "
               "what is saved, and nobody looks at it first.")
                .arg(name, serversText(manifest).toHtmlEscaped()));
    }
    if (manifest.assistant && manifest.assistant->ownMemory) {
        addText("mutedCaption", tr("This assistant also keeps its own memory. These settings do "
                                   "not control it."));
    }
    QCheckBox *understood = nullptr;
    if (user) {
        understood = new QCheckBox(tr("I understand that this affects all my projects"), &dialog);
        understood->setObjectName(QStringLiteral("memoryAutoUnderstood"));
        layout->addWidget(understood);
    }
    QPushButton *confirm = addButtons(&dialog, layout, tr("Save without asking"));
    if (understood) {
        confirm->setEnabled(false);
        QObject::connect(understood, &QCheckBox::toggled, confirm, &QWidget::setEnabled);
    }
    // Wrapped labels only ask for the right height once their width and font are known.
    for (QWidget *child : dialog.findChildren<QWidget *>())
        child->ensurePolished();
    dialog.resize(kAutoWidth, layout->heightForWidth(kAutoWidth));
    return dialog.exec() == QDialog::Accepted;
}

bool MemoryUi::confirmDelete(const MemoryEntry &entry, const QList<const MemoryEntry *> &others,
                             QWidget *parent)
{
    QDialog dialog(parent);
    dialog.setObjectName(QStringLiteral("memoryDeleteDialog"));
    dialog.setWindowTitle(tr("Delete this note for good?"));
    dialog.resize(520, others.isEmpty() ? 260 : 420);
    auto *layout = dialogLayout(&dialog);
    layout->addWidget(textLabel("memoryDialogText",
                                tr("The note and its history are removed. This cannot be undone."),
                                &dialog));
    layout->addWidget(readOnlyText("memoryDeleteText", visible(entry.current.text), &dialog), 1);
    if (!others.isEmpty()) {
        layout->addWidget(textLabel("memoryDialogText",
                                    tr("These notes say the same or come from the same "
                                       "conversation. They stay:"),
                                    &dialog));
        layout->addWidget(readOnlyText("memoryRelated", listText(others), &dialog), 1);
    }
    layout->addWidget(textLabel("mutedCaption",
                                tr("Backups, the servers of an assistant and a running "
                                   "conversation may still have the text."),
                                &dialog));
    addButtons(&dialog, layout, tr("Delete for good"));
    return dialog.exec() == QDialog::Accepted;
}

bool MemoryUi::confirmArchive(const QList<const MemoryEntry *> &others, QWidget *parent)
{
    QDialog dialog(parent);
    dialog.setObjectName(QStringLiteral("memoryArchiveDialog"));
    dialog.setWindowTitle(tr("Archive this note?"));
    dialog.resize(520, 300);
    auto *layout = dialogLayout(&dialog);
    layout->addWidget(textLabel("memoryDialogText",
                                tr("These notes say the same or come from the same conversation. "
                                   "Assistants still get them:"),
                                &dialog));
    layout->addWidget(readOnlyText("memoryRelated", listText(others), &dialog), 1);
    addButtons(&dialog, layout, tr("Archive"));
    return dialog.exec() == QDialog::Accepted;
}

QString MemoryUi::logText(const MemoryLogLine &line, const PluginNames &names)
{
    const QString who = line.by == QLatin1String("user") ? tr("you") : names(line.by);
    QString text = QStringLiteral("%1  %2: %3").arg(timeText(line.at), who, line.op);
    if (!line.entry.isEmpty())
        text += QStringLiteral(" %1, version %2").arg(line.entry, QString::number(line.version));
    // The log is about every project, not only the open one.
    text += line.scope == MemoryScope::User ? tr(" (all projects)") : tr(" (one project)");
    text += QStringLiteral(": ") + line.result;
    if (!line.because.isEmpty())
        text += QStringLiteral(", %1").arg(line.because);
    if (line.count > 1)
        text += tr(", %1 times").arg(line.count);
    return visible(text);
}

void MemoryUi::showLog(const QList<MemoryLogLine> &lines, bool complete, const PluginNames &names,
                       QWidget *parent)
{
    QStringList text;
    for (const MemoryLogLine &line : lines)
        text << logText(line, names);

    QDialog dialog(parent);
    dialog.setObjectName(QStringLiteral("memoryLogDialog"));
    dialog.setWindowTitle(tr("Change log"));
    dialog.resize(720, 480);
    auto *layout = dialogLayout(&dialog);
    layout->addWidget(
        textLabel("mutedCaption",
                  (complete ? tr("Every change and every refused attempt, the latest first.")
                            : tr("The latest %1 changes and refused attempts, the latest first.")
                                  .arg(lines.size())) +
                      QLatin1Char(' ') + tr("The log does not contain the text of notes."),
                  &dialog));
    auto *view = readOnlyText(
        "memoryLog", text.isEmpty() ? tr("Nothing has happened yet.") : text.join(QChar('\n')),
        &dialog);
    layout->addWidget(view, 1);
    auto *close = new QPushButton(tr("Close"), &dialog);
    close->setDefault(true);
    QObject::connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);
    layout->addWidget(close, 0, Qt::AlignRight);
    dialog.exec();
}

MemoryNoteDialog::MemoryNoteDialog(bool hasProject, MemoryScope scope, const QString &text,
                                   QWidget *parent)
    : QDialog(parent)
    , m_scope(new QComboBox(this))
    , m_text(new QPlainTextEdit(text, this))
{
    setObjectName(QStringLiteral("memoryNoteDialog"));
    setWindowTitle(tr("New note"));
    resize(520, 280);
    m_scope->setObjectName(QStringLiteral("memoryNoteScope"));
    if (hasProject)
        m_scope->addItem(MemoryUi::nameOf(MemoryScope::Project), int(MemoryScope::Project));
    m_scope->addItem(MemoryUi::nameOf(MemoryScope::User), int(MemoryScope::User));
    m_scope->setCurrentIndex(std::max(0, m_scope->findData(int(scope))));
    m_text->setObjectName(QStringLiteral("memoryNoteText"));
    m_text->setProperty("memoryText", true);
    m_text->setTabChangesFocus(true);

    auto *target = new QHBoxLayout;
    target->setSpacing(8);
    target->addWidget(new QLabel(tr("Use in:"), this));
    target->addWidget(m_scope);
    target->addStretch(1);
    QLabel *length = textLabel("mutedCaption", {}, this);

    auto *cancel = button("memoryCancel", tr("Cancel"), this);
    auto *save = button("memoryConfirm", tr("Save"), this);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(save, &QPushButton::clicked, this, &QDialog::accept);
    const auto update = [this, length, save] {
        const qsizetype count = MemoryText::length(MemoryText::cleaned(m_text->toPlainText()));
        length->setText(tr("%1 of %2 characters").arg(count).arg(MemoryText::kMaxLength));
        save->setEnabled(count > 0 && count <= MemoryText::kMaxLength);
    };
    connect(m_text, &QPlainTextEdit::textChanged, this, update);
    update();
    auto *buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    buttons->addWidget(length, 1);
    buttons->addWidget(cancel);
    buttons->addWidget(save);

    auto *layout = dialogLayout(this);
    layout->addLayout(target);
    layout->addWidget(m_text, 1);
    layout->addLayout(buttons);
    m_text->setFocus();
}

MemoryScope MemoryNoteDialog::scope() const
{
    return MemoryScope(m_scope->currentData().toInt());
}

QString MemoryNoteDialog::text() const
{
    return m_text->toPlainText();
}

MemoryHistoryDialog::MemoryHistoryDialog(const MemoryEntry &entry,
                                         const MemoryUi::PluginNames &names, QWidget *parent)
    : QDialog(parent)
    , m_versions(entry.history)
    , m_list(new QListWidget(this))
    , m_text(readOnlyText("memoryVersionText", {}, this))
    , m_reason(textLabel("mutedCaption", {}, this))
    , m_use(button("memoryUseVersion", tr("Use this version"), this))
{
    m_versions.append(entry.current);
    std::reverse(m_versions.begin(), m_versions.end());

    setObjectName(QStringLiteral("memoryHistoryDialog"));
    setWindowTitle(tr("History"));
    resize(720, 440);
    m_list->setObjectName(QStringLiteral("memoryVersions"));
    m_list->setFixedWidth(260);
    m_list->setWordWrap(true);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    for (const MemoryVersion &version : std::as_const(m_versions)) {
        m_list->addItem(
            tr("Version %1: %2")
                .arg(QString::number(version.version), MemoryUi::changeText(version, names)));
    }
    connect(m_list, &QListWidget::currentRowChanged, this, &MemoryHistoryDialog::showVersion);

    auto *removeOlder = button("memoryRemoveOlder", tr("Delete older versions…"), this);
    removeOlder->setEnabled(!entry.history.isEmpty());
    auto *close = new QPushButton(tr("Close"), this);
    close->setDefault(true);
    connect(m_use, &QPushButton::clicked, this, [this] {
        m_chosen = m_versions.at(m_list->currentRow()).version;
        accept();
    });
    connect(removeOlder, &QPushButton::clicked, this, &QDialog::accept);
    connect(close, &QPushButton::clicked, this, &QDialog::reject);

    auto *details = new QVBoxLayout;
    details->setSpacing(8);
    details->addWidget(m_text, 1);
    details->addWidget(m_reason);
    auto *content = new QHBoxLayout;
    content->setSpacing(16);
    content->addWidget(m_list);
    content->addLayout(details, 1);
    auto *buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    buttons->addWidget(removeOlder);
    buttons->addStretch(1);
    buttons->addWidget(m_use);
    buttons->addWidget(close);
    auto *layout = dialogLayout(this);
    layout->addLayout(content, 1);
    layout->addLayout(buttons);
    m_list->setCurrentRow(0);
}

void MemoryHistoryDialog::showVersion(int row)
{
    const MemoryVersion &version = m_versions.at(row);
    m_text->setPlainText(MemoryUi::visible(version.text));
    m_reason->setText(version.reason.isEmpty()
                          ? QString()
                          : tr("Reason: %1").arg(MemoryUi::visible(version.reason)));
    m_reason->setVisible(!version.reason.isEmpty());
    m_use->setEnabled(row > 0); // the first one is in use
}
