#include "SettingsDialog.h"

#include "editor/Language.h"
#include "lsp/LspServers.h"
#include "plugins/PluginHost.h"
#include "plugins/PluginManifest.h"
#include "plugins/PluginProcess.h"
#include "plugins/PluginSandbox.h"
#include "ui/ActionsPage.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QIcon>
#include <QDialogButtonBox>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeySequenceEdit>
#include <QPlainTextEdit>
#include <QScrollArea>
#include <QFileDialog>
#include <QFontComboBox>
#include <QFontDatabase>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QStackedWidget>
#include <QVBoxLayout>

namespace {

QString defaultEditorFontFamily()
{
    const QString preferred = QStringLiteral("JetBrains Mono");
    if (QFontDatabase::hasFamily(preferred))
        return preferred;
    return QFontDatabase::systemFont(QFontDatabase::FixedFont).family();
}

QLabel *pageTitle(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setObjectName(QStringLiteral("pageTitle"));
    return label;
}

// Titled separator between settings groups (IntelliJ style): a 13px title
// with a 1px hairline filling the rest of the row.
QWidget *sectionHeader(const QString &text, QWidget *parent)
{
    auto *row = new QWidget(parent);
    auto *label = new QLabel(text, row);
    label->setObjectName(QStringLiteral("settingsSectionTitle"));
    auto *line = new QFrame(row);
    line->setObjectName(QStringLiteral("settingsSectionLine"));
    line->setFrameShape(QFrame::NoFrame);
    line->setFixedHeight(1);
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 4, 0, 0);
    layout->setSpacing(10);
    layout->addWidget(label);
    layout->addWidget(line, 1);
    return row;
}

QLabel *mutedCaption(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setObjectName(QStringLiteral("mutedCaption"));
    label->setWordWrap(true);
    return label;
}

} // namespace

QFont SettingsDialog::editorFont()
{
    const QSettings settings;
    QString family = settings.value(QStringLiteral("editor/fontFamily")).toString();
    if (family.isEmpty())
        family = defaultEditorFontFamily();
    QFont font(family);
    font.setPointSize(settings.value(QStringLiteral("editor/fontSize"), 11).toInt());
    return font;
}

int SettingsDialog::editorTabWidth()
{
    return QSettings().value(QStringLiteral("editor/tabWidth"), 4).toInt();
}

bool SettingsDialog::trimTrailingWhitespaceOnSave()
{
    return QSettings().value(QStringLiteral("editor/trimTrailingWhitespace"), false).toBool();
}

SettingsDialog::SettingsDialog(QWidget *parent)
    : QDialog(parent)
    , m_categories(new QListWidget(this))
    , m_pages(new QStackedWidget(this))
    , m_actionsPage(new ActionsPage(this))
    , m_fontBox(new QFontComboBox(this))
    , m_fontSize(new QSpinBox(this))
    , m_tabWidth(new QSpinBox(this))
    , m_trimTrailingWs(new QCheckBox(tr("Trim trailing whitespace on save"), this))
    , m_paths(new QListWidget(this))
{
    setWindowTitle(tr("Settings"));
    resize(880, 660); // the page "AI actions" needs the room

    m_categories->setObjectName(QStringLiteral("settingsSidebar"));
    m_categories->setFrameShape(QFrame::NoFrame);
    m_categories->ensurePolished(); // rows laid out before the style is known overlap
    m_categories->addItem(tr("Appearance"));
    m_categories->addItem(tr("Keyboard"));
    m_categories->addItem(tr("Advanced"));
    m_categories->addItem(tr("Plugins"));
    m_categories->addItem(tr("Language servers"));
    m_categories->addItem(tr("AI actions"));

    m_pages->addWidget(createAppearancePage());
    m_pages->addWidget(createKeyboardPage());
    m_pages->addWidget(createAdvancedPage());
    m_pages->addWidget(createPluginsPage());
    m_pages->addWidget(createLanguageServersPage());
    m_pages->addWidget(m_actionsPage);
    connect(m_categories, &QListWidget::currentRowChanged, m_pages,
            &QStackedWidget::setCurrentIndex);
    m_categories->setCurrentRow(0);

    // Search above the category list (IntelliJ settings): filters the sidebar.
    auto *search = new QLineEdit(this);
    search->setObjectName(QStringLiteral("settingsSearch"));
    search->setPlaceholderText(tr("Search"));
    search->setClearButtonEnabled(true);
    search->setFixedHeight(28);
    connect(search, &QLineEdit::textChanged, this, [this](const QString &text) {
        int firstVisible = -1;
        for (int i = 0; i < m_categories->count(); ++i) {
            QListWidgetItem *item = m_categories->item(i);
            const bool match = item->text().contains(text, Qt::CaseInsensitive);
            item->setHidden(!match);
            if (match && firstVisible < 0)
                firstVisible = i;
        }
        // Keep a visible category selected so the page tracks the filter.
        if (const QListWidgetItem *current = m_categories->currentItem();
            (!current || current->isHidden()) && firstVisible >= 0)
            m_categories->setCurrentRow(firstVisible);
    });

    auto *sidebar = new QWidget(this);
    sidebar->setObjectName(QStringLiteral("settingsSidebarPane"));
    sidebar->setAttribute(Qt::WA_StyledBackground, true);
    sidebar->setFixedWidth(180);
    auto *sidebarLayout = new QVBoxLayout(sidebar);
    sidebarLayout->setContentsMargins(8, 8, 8, 8);
    sidebarLayout->setSpacing(8);
    sidebarLayout->addWidget(search);
    sidebarLayout->addWidget(m_categories, 1);

    auto *content = new QHBoxLayout;
    content->setContentsMargins(0, 0, 0, 0);
    content->setSpacing(0);
    content->addWidget(sidebar);
    content->addWidget(m_pages, 1);

    auto *footer = new QFrame(this);
    footer->setObjectName(QStringLiteral("settingsFooter"));
    auto *footerLayout = new QHBoxLayout(footer);
    footerLayout->setContentsMargins(20, 12, 20, 12);
    auto *buttons = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::Apply, footer);
    connect(buttons, &QDialogButtonBox::accepted, this, &SettingsDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &SettingsDialog::reject);
    connect(buttons->button(QDialogButtonBox::Apply), &QPushButton::clicked, this,
            [this] { applySettings(false); });
    footerLayout->addWidget(buttons);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(content, 1);
    layout->addWidget(footer);
}

QWidget *SettingsDialog::createAppearancePage()
{
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(24, 20, 24, 20);
    layout->setSpacing(12);

    layout->addWidget(pageTitle(tr("Appearance"), page));
    layout->addSpacing(4);

    auto *themeBox = new QComboBox(page);
    themeBox->addItem(tr("Dracula (Dark)"));
    themeBox->setFixedWidth(280);
    m_fontBox->setFontFilters(QFontComboBox::MonospacedFonts);
    m_fontBox->setFixedWidth(280);
    m_fontSize->setRange(8, 32);
    m_fontSize->setFixedWidth(90);
    m_tabWidth->setRange(2, 8);
    m_tabWidth->setFixedWidth(90);

    const QFont current = editorFont();
    m_fontBox->setCurrentFont(QFont(current.family()));
    m_fontSize->setValue(current.pointSize());
    m_tabWidth->setValue(editorTabWidth());
    m_trimTrailingWs->setChecked(trimTrailingWhitespaceOnSave());

    // One QFormLayout for the whole page — section headers span both columns,
    // so the field column lines up across sections (two stacked forms each
    // measured their own label column and the field edges drifted apart).
    auto *form = new QFormLayout;
    form->setHorizontalSpacing(16);
    form->setVerticalSpacing(8);
    form->addRow(sectionHeader(tr("Theme"), page));
    form->addRow(tr("Theme:"), themeBox);
    // Empty label: the caption belongs under the field column, aligned with
    // the control it annotates, not under the label column.
    form->addRow(QString(),
                 mutedCaption(tr("Custom and VSCode themes are planned — see ROADMAP.md"), page));
    form->addRow(sectionHeader(tr("Editor"), page));
    form->addRow(tr("Font:"), m_fontBox);
    form->addRow(tr("Font size:"), m_fontSize);
    form->addRow(tr("Tab width:"), m_tabWidth);
    form->addRow(QString(), m_trimTrailingWs);
    layout->addLayout(form);

    layout->addStretch(1);
    return page;
}

QString SettingsDialog::commandKey(const QAction *action)
{
    QString text = action->text();
    text.remove(QLatin1Char('&'));
    text.remove(QChar(0x2026)); // '…' (not a Latin-1 char)
    return text.trimmed();
}

void SettingsDialog::applyShortcutOverrides(const QList<QAction *> &commands)
{
    const QSettings settings;
    for (QAction *action : commands) {
        const QString key = QStringLiteral("shortcuts/") + commandKey(action);
        if (settings.contains(key))
            action->setShortcut(QKeySequence(settings.value(key).toString()));
    }
}

void SettingsDialog::setCommands(const QList<QAction *> &commands)
{
    m_commands = commands;
    auto *form = qobject_cast<QFormLayout *>(
        m_keyboardPage->findChild<QWidget *>(QStringLiteral("keyboardRows"))->layout());
    if (!form)
        return;
    while (form->rowCount() > 0)
        form->removeRow(0);
    m_shortcutEdits.clear();
    for (QAction *action : m_commands) {
        // Transient entries (recent paths, "Clear list") are not commands a
        // shortcut could meaningfully bind to.
        if (action->text().isEmpty() || action->property("transientCommand").toBool())
            continue;
        auto *edit = new QKeySequenceEdit(action->shortcut(), this);
        edit->setMaximumSequenceLength(1);
        form->addRow(commandKey(action), edit);
        m_shortcutEdits.append({action, edit});
    }
}

QWidget *SettingsDialog::createKeyboardPage()
{
    m_keyboardPage = new QWidget(this);
    auto *layout = new QVBoxLayout(m_keyboardPage);
    layout->setContentsMargins(24, 20, 24, 20);
    layout->setSpacing(12);
    layout->addWidget(pageTitle(tr("Keyboard shortcuts"), m_keyboardPage));
    layout->addWidget(mutedCaption(
        tr("Click a field and press the new key combination. Empty clears the binding."),
        m_keyboardPage));

    auto *scroll = new QScrollArea(m_keyboardPage);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto *rows = new QWidget(scroll);
    rows->setObjectName(QStringLiteral("keyboardRows"));
    auto *form = new QFormLayout(rows);
    form->setHorizontalSpacing(16);
    form->setVerticalSpacing(8);
    scroll->setWidget(rows);
    layout->addWidget(scroll, 1);
    return m_keyboardPage;
}

QWidget *SettingsDialog::createAdvancedPage()
{
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(24, 20, 24, 20);
    layout->setSpacing(12);
    layout->addWidget(pageTitle(tr("Advanced"), page));
    layout->addWidget(
        mutedCaption(tr("Editor settings as JSON. Edited values apply on OK."), page));

    // Show the editor/* settings as a JSON object.
    QSettings settings;
    QJsonObject obj;
    settings.beginGroup(QStringLiteral("editor"));
    for (const QString &key : settings.childKeys())
        obj.insert(key, QJsonValue::fromVariant(settings.value(key)));
    settings.endGroup();
    m_jsonOriginal = obj; // remember the snapshot so save can write only edits

    m_jsonEdit = new QPlainTextEdit(page);
    m_jsonEdit->setObjectName(QStringLiteral("advancedJson"));
    m_jsonEdit->setPlainText(
        QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Indented)));
    layout->addWidget(m_jsonEdit, 1);
    return page;
}

void SettingsDialog::saveShortcuts()
{
    QSettings settings;
    for (const auto &[action, edit] : std::as_const(m_shortcutEdits)) {
        if (!action)
            continue; // the action was deleted (menu rebuild) while we were open
        const QKeySequence seq = edit->keySequence();
        // The field was seeded with action->shortcut() (the primary binding). If
        // it's unchanged, leave the action alone: overriding here would collapse
        // a multi-binding action (e.g. Close = Ctrl+W and Ctrl+F4) down to one.
        if (seq == action->shortcut())
            continue;
        action->setShortcut(seq);
        settings.setValue(QStringLiteral("shortcuts/") + commandKey(action), seq.toString());
    }
}

void SettingsDialog::saveAdvancedJson()
{
    if (!m_jsonEdit)
        return;
    const QJsonDocument doc = QJsonDocument::fromJson(m_jsonEdit->toPlainText().toUtf8());
    if (!doc.isObject())
        return; // invalid JSON: leave settings untouched
    QSettings settings;
    settings.beginGroup(QStringLiteral("editor"));
    const QJsonObject obj = doc.object();
    // Only write keys the user actually changed in the JSON pane. The snapshot
    // is captured at dialog construction, so the unedited keys still hold the
    // pre-dialog values; writing them back would clobber edits made on the
    // Appearance page (which accept() persists just before calling this).
    for (auto it = obj.constBegin(); it != obj.constEnd(); ++it)
        if (it.value() != m_jsonOriginal.value(it.key()))
            settings.setValue(it.key(), it.value().toVariant());
    settings.endGroup();
}

QWidget *SettingsDialog::createPluginsPage()
{
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(24, 20, 24, 20);
    layout->setSpacing(12);

    layout->addWidget(pageTitle(tr("Plugins"), page));
    layout->addSpacing(4);

    // "Installed" section header with the install action on the right.
    auto *installedHeader = new QWidget(page);
    auto *installedLabel = new QLabel(tr("Installed"), installedHeader);
    installedLabel->setObjectName(QStringLiteral("settingsSectionTitle"));
    auto *installedLine = new QFrame(installedHeader);
    installedLine->setObjectName(QStringLiteral("settingsSectionLine"));
    installedLine->setFrameShape(QFrame::NoFrame);
    installedLine->setFixedHeight(1);
    auto *installButton = new QPushButton(tr("Install plugin…"), installedHeader);
    connect(installButton, &QPushButton::clicked, this,
            &SettingsDialog::installPluginRequested);
    auto *installedLayout = new QHBoxLayout(installedHeader);
    installedLayout->setContentsMargins(0, 4, 0, 0);
    installedLayout->setSpacing(10);
    installedLayout->addWidget(installedLabel);
    installedLayout->addWidget(installedLine, 1);
    installedLayout->addWidget(installButton);
    layout->addWidget(installedHeader);

    // One row per discovered plugin, filled by refreshPluginRows().
    auto *pluginList = new QWidget(page);
    m_pluginRows = new QVBoxLayout(pluginList);
    m_pluginRows->setContentsMargins(0, 0, 0, 0);
    m_pluginRows->setSpacing(2);
    refreshPluginRows(); // empty state until a host is set
    layout->addWidget(pluginList);
    layout->addSpacing(8);

    layout->addWidget(sectionHeader(tr("Sandbox"), page));
    layout->addWidget(mutedCaption(
        PluginSandbox::available()
            ? tr("Plugins run in a bubblewrap sandbox. By default they can only access "
                 "the open project folder, a private /tmp, and paths declared in their "
                 "manifest (approved when the plugin is enabled).")
            : tr("WARNING: bubblewrap (bwrap) is not installed. Plugins currently run "
                 "without filesystem sandboxing."),
        page));
    layout->addSpacing(8);

    layout->addWidget(sectionHeader(tr("Additional allowed paths"), page));
    layout->addWidget(mutedCaption(tr("Granted to all plugins, applied at plugin start."), page));
    m_paths->addItems(PluginSandbox::userExtraPaths());
    m_paths->setMaximumHeight(130); // a handful of rows, not half the page
    layout->addWidget(m_paths, 1);

    // Centered placeholder inside the (usually empty) list.
    auto *noPaths = new QLabel(tr("No additional paths"), m_paths->viewport());
    noPaths->setObjectName(QStringLiteral("emptyListHint"));
    noPaths->setAlignment(Qt::AlignCenter);
    noPaths->setAttribute(Qt::WA_TransparentForMouseEvents);
    auto *noPathsLayout = new QVBoxLayout(m_paths->viewport());
    noPathsLayout->setContentsMargins(0, 0, 0, 0);
    noPathsLayout->addWidget(noPaths);
    const auto updatePathsHint = [this, noPaths] {
        noPaths->setVisible(m_paths->count() == 0);
    };
    connect(m_paths->model(), &QAbstractItemModel::rowsInserted, noPaths, updatePathsHint);
    connect(m_paths->model(), &QAbstractItemModel::rowsRemoved, noPaths, updatePathsHint);
    updatePathsHint();

    auto *buttonRow = new QHBoxLayout;
    buttonRow->setSpacing(8);
    auto *addButton = new QPushButton(tr("Add folder…"), page);
    auto *removeButton = new QPushButton(tr("Remove"), page);
    // Nothing selected = nothing to remove.
    removeButton->setEnabled(false);
    connect(m_paths, &QListWidget::itemSelectionChanged, removeButton,
            [this, removeButton] {
                removeButton->setEnabled(!m_paths->selectedItems().isEmpty());
            });
    buttonRow->addWidget(addButton);
    buttonRow->addWidget(removeButton);
    buttonRow->addStretch(1);
    layout->addLayout(buttonRow);
    layout->addStretch(1); // the capped list must not float mid-page
    connect(addButton, &QPushButton::clicked, this, &SettingsDialog::addPath);
    connect(removeButton, &QPushButton::clicked, this, &SettingsDialog::removeSelectedPaths);

    return page;
}

QWidget *SettingsDialog::createLanguageServersPage()
{
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(24, 20, 24, 20);
    layout->setSpacing(12);
    layout->addWidget(pageTitle(tr("Language servers"), page));
    layout->addWidget(mutedCaption(
        tr("They find problems, definitions and references in the open project. An empty field "
           "uses the server shown in it."),
        page));

    auto *form = new QFormLayout;
    form->setHorizontalSpacing(16);
    form->setVerticalSpacing(8);
    form->addRow(sectionHeader(tr("Commands"), page));
    for (const Language &language : LanguageRegistry::instance().all()) {
        if (&language == LanguageRegistry::instance().plainText())
            continue;
        const LspServers::Choice choice = LspServers::choice(language.id);
        const QString known = LspServers::knownCommand(language.id);
        auto *enabled = new QCheckBox(language.name, page);
        enabled->setChecked(choice.enabled);
        auto *command = new QLineEdit(choice.command, page);
        command->setObjectName(QStringLiteral("languageServerCommand_") + language.id);
        command->setAccessibleName(tr("Server command for %1").arg(language.name));
        command->setPlaceholderText(known.isEmpty() ? tr("No server installed") : known);
        command->setEnabled(choice.enabled);
        connect(enabled, &QCheckBox::toggled, command, &QWidget::setEnabled);
        form->addRow(enabled, command);
        m_serverRows.append({language.id, enabled, command});
    }

    form->addRow(sectionHeader(tr("Sandbox"), page));
    m_serverPaths = new QLineEdit(LspServers::readOnlyPaths().join(QStringLiteral("; ")), page);
    m_serverPaths->setObjectName(QStringLiteral("languageServerPaths"));
    m_serverPaths->setPlaceholderText(QStringLiteral("~/.nvm; ~/toolchain"));
    form->addRow(tr("Readable folders:"), m_serverPaths);
    form->addRow(QString(),
                 mutedCaption(tr("Servers have no network and can only read the project and the "
                                 "system folders. Add the folder of a server or toolchain in "
                                 "your home folder here."),
                              page));
    layout->addLayout(form);
    layout->addStretch(1);
    return page;
}

void SettingsDialog::saveLanguageServers()
{
    for (const ServerRow &row : std::as_const(m_serverRows))
        LspServers::setChoice(row.languageId,
                              {row.enabled->isChecked(), row.command->text().trimmed()});
    QStringList paths;
    for (const QString &path : m_serverPaths->text().split(QLatin1Char(';'))) {
        if (!path.trimmed().isEmpty())
            paths.append(path.trimmed());
    }
    LspServers::setReadOnlyPaths(paths);
}

void SettingsDialog::setPluginHost(PluginHost *host)
{
    if (m_pluginHost != host) {
        m_pluginHost = host;
        if (host) {
            // External state changes (Plugins menu, plugin crash) while the
            // dialog is open: keep the row checkboxes truthful.
            const auto sync = [this](PluginProcess *plugin, bool running) {
                if (QCheckBox *check = m_pluginChecks.value(plugin->manifest().id)) {
                    const QSignalBlocker blocker(check);
                    check->setChecked(running);
                }
            };
            connect(host, &PluginHost::pluginStarted, this,
                    [sync](PluginProcess *plugin) { sync(plugin, true); });
            connect(host, &PluginHost::pluginStopped, this,
                    [sync](PluginProcess *plugin) { sync(plugin, false); });
        }
    }
    refreshPluginRows();
}

void SettingsDialog::refreshPluginRows()
{
    while (QLayoutItem *item = m_pluginRows->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    m_pluginChecks.clear();

    const QList<PluginManifest> manifests =
        m_pluginHost ? m_pluginHost->available() : QList<PluginManifest>{};
    if (manifests.isEmpty()) {
        auto *none = mutedCaption(tr("No plugins found."), nullptr);
        none->setContentsMargins(12, 4, 12, 4);
        m_pluginRows->addWidget(none);
        return;
    }

    for (const PluginManifest &manifest : manifests) {
        auto *row = new QWidget;
        row->setObjectName(QStringLiteral("pluginRow"));
        row->setAttribute(Qt::WA_StyledBackground, true); // hover surface

        // 20px reads balanced against the two-line name+meta block (24px
        // dominated it); the row layout centers it on that block.
        auto *icon = new QLabel(row);
        icon->setFixedSize(20, 20);
        icon->setPixmap(QIcon(QStringLiteral(":/theme/icons/plugin.svg")).pixmap(20, 20));
        icon->setAlignment(Qt::AlignCenter);

        auto *name = new QLabel(manifest.name, row);
        name->setObjectName(QStringLiteral("pluginRowName"));
        QString metaText = manifest.id;
        if (!manifest.capabilities.isEmpty())
            metaText += QStringLiteral("  ·  ") + manifest.capabilities.join(QStringLiteral(", "));
        auto *meta = new QLabel(metaText, row);
        meta->setObjectName(QStringLiteral("pluginRowMeta"));
        auto *text = new QVBoxLayout;
        text->setContentsMargins(0, 0, 0, 0);
        text->setSpacing(1);
        text->addWidget(name);
        text->addWidget(meta);

        // Same enable/disable path the Plugins menu uses; a failed start
        // (permissions declined, bad command) snaps the box back off.
        auto *check = new QCheckBox(row);
        check->setToolTip(manifest.description.isEmpty() ? tr("Enable plugin")
                                                         : manifest.description);
        check->setChecked(m_pluginHost->runningPlugin(manifest.id) != nullptr);
        connect(check, &QCheckBox::toggled, this, [this, id = manifest.id, check](bool on) {
            if (on) {
                if (!m_pluginHost->startPlugin(id, this)) {
                    const QSignalBlocker blocker(check);
                    check->setChecked(false);
                }
            } else {
                m_pluginHost->stopPlugin(id);
            }
        });

        auto *rowLayout = new QHBoxLayout(row);
        rowLayout->setContentsMargins(12, 8, 12, 8);
        rowLayout->setSpacing(10);
        rowLayout->addWidget(icon);
        rowLayout->addLayout(text, 1);
        rowLayout->addWidget(check);

        m_pluginRows->addWidget(row);
        m_pluginChecks.insert(manifest.id, check);
    }
}

void SettingsDialog::setActionContext(const TemplateContext &context)
{
    m_actionsPage->setContext(context);
}

void SettingsDialog::setCurrentPage(int index)
{
    m_categories->setCurrentRow(index);
}

void SettingsDialog::addPath()
{
    const QString path = QFileDialog::getExistingDirectory(this, tr("Allow folder"));
    if (path.isEmpty())
        return;
    if (m_paths->findItems(path, Qt::MatchExactly).isEmpty())
        m_paths->addItem(path);
}

void SettingsDialog::removeSelectedPaths()
{
    qDeleteAll(m_paths->selectedItems());
}

void SettingsDialog::applySettings(bool close)
{
    const auto showActions = [this] { setCurrentPage(m_pages->indexOf(m_actionsPage)); };
    if (!m_actionsPage->checkEdits()) {
        showActions();
        return;
    }

    QStringList paths;
    for (int i = 0; i < m_paths->count(); ++i)
        paths << m_paths->item(i)->text();
    PluginSandbox::setUserExtraPaths(paths);

    QSettings settings;
    settings.setValue(QStringLiteral("editor/fontFamily"), m_fontBox->currentFont().family());
    settings.setValue(QStringLiteral("editor/fontSize"), m_fontSize->value());
    settings.setValue(QStringLiteral("editor/tabWidth"), m_tabWidth->value());
    settings.setValue(QStringLiteral("editor/trimTrailingWhitespace"),
                      m_trimTrailingWs->isChecked());
    saveAdvancedJson(); // may override the editor/* keys just written above
    saveShortcuts();
    saveLanguageServers();

    // Re-snapshot the JSON pane against the now-applied values so a later
    // Apply/OK only writes keys edited after this point.
    if (m_jsonEdit) {
        QJsonObject obj;
        settings.beginGroup(QStringLiteral("editor"));
        for (const QString &key : settings.childKeys())
            obj.insert(key, QJsonValue::fromVariant(settings.value(key)));
        settings.endGroup();
        m_jsonOriginal = obj;
        m_jsonEdit->setPlainText(
            QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Indented)));
    }

    emit applied();

    m_actionsPage->save([this, close, showActions](bool saved) {
        if (!saved)
            showActions(); // the page says why
        else if (close)
            QDialog::accept();
    });
}

void SettingsDialog::accept()
{
    applySettings(true);
}
