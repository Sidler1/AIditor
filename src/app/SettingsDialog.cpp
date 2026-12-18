#include "SettingsDialog.h"

#include "FindInFilesDock.h"
#include "SettingsJson.h"
#include "editor/Language.h"
#include "lsp/LspServers.h"
#include "plugins/PluginHost.h"
#include "plugins/PluginManifest.h"
#include "plugins/PluginProcess.h"
#include "plugins/PluginSandbox.h"
#include "ui/ActionsPage.h"
#include "ui/MemoryPage.h"
#include "ui/PageWidgets.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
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
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QStackedWidget>
#include <QVBoxLayout>

#include <algorithm>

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

bool SettingsDialog::editorIndentWithSpaces()
{
    return QSettings().value(QStringLiteral("editor/indentWithSpaces"), true).toBool();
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
    , m_memoryPage(new MemoryPage(this))
    , m_fontBox(new QFontComboBox(this))
    , m_fontSize(new QSpinBox(this))
    , m_tabWidth(new QSpinBox(this))
    , m_indentWithSpaces(new QCheckBox(tr("Indent with spaces"), this))
    , m_trimTrailingWs(new QCheckBox(tr("Trim trailing whitespace on save"), this))
    , m_paths(new QListWidget(this))
{
    setWindowTitle(tr("Settings"));
    resize(880, 700); // the pages of the assistants need the room

    m_categories->setObjectName(QStringLiteral("settingsSidebar"));
    m_categories->setFrameShape(QFrame::NoFrame);
    m_categories->ensurePolished(); // rows laid out before the style is known overlap
    m_categories->addItem(tr("Appearance"));
    m_categories->addItem(tr("Keyboard"));
    m_categories->addItem(tr("Advanced"));
    m_categories->addItem(tr("Plugins"));
    m_categories->addItem(tr("Language servers"));
    m_categories->addItem(tr("AI actions"));
    m_categories->addItem(tr("AI memory"));

    m_pages->addWidget(createAppearancePage());
    m_pages->addWidget(createKeyboardPage());
    m_pages->addWidget(createAdvancedPage());
    m_pages->addWidget(createPluginsPage());
    m_pages->addWidget(createLanguageServersPage());
    m_pages->addWidget(m_actionsPage);
    m_pages->addWidget(m_memoryPage);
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
    m_fontSize->setRange(SettingsJson::kFontSize.min, SettingsJson::kFontSize.max);
    m_fontSize->setFixedWidth(90);
    m_tabWidth->setRange(SettingsJson::kTabWidth.min, SettingsJson::kTabWidth.max);
    m_tabWidth->setFixedWidth(90);

    const QFont current = editorFont();
    m_fontBox->setCurrentFont(QFont(current.family()));
    m_fontSize->setValue(current.pointSize());
    m_tabWidth->setValue(editorTabWidth());
    m_indentWithSpaces->setObjectName(QStringLiteral("indentWithSpaces"));
    m_indentWithSpaces->setChecked(editorIndentWithSpaces());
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
    form->addRow(QString(), mutedCaption(tr("Custom and VSCode themes are planned."), page));
    form->addRow(sectionHeader(tr("Editor"), page));
    form->addRow(tr("Font:"), m_fontBox);
    form->addRow(tr("Font size:"), m_fontSize);
    form->addRow(tr("Tab width:"), m_tabWidth);
    form->addRow(QString(), m_indentWithSpaces);
    form->addRow(QString(), mutedCaption(tr("A file that already indents in one way keeps "
                                            "it. Makefiles always use tabs."),
                                         page));
    form->addRow(QString(), m_trimTrailingWs);
    form->addRow(sectionHeader(tr("Search"), page));
    m_excludeFolders =
        new QLineEdit(FindInFilesDock::excludedFolders().join(QStringLiteral(", ")), page);
    m_excludeFolders->setObjectName(QStringLiteral("searchExcludeFolders"));
    m_excludeFolders->setPlaceholderText(QStringLiteral("node_modules, build"));
    form->addRow(tr("Excluded folders:"), m_excludeFolders);
    form->addRow(QString(),
                 mutedCaption(tr("Folder names, separated by commas. Project search does not "
                                 "enter them unless \"Include excluded folders\" is checked."),
                              page));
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

namespace {

// The keys the code set, kept on the action before an override replaces them.
constexpr char kDefaultShortcuts[] = "defaultShortcuts";

void rememberDefaultShortcuts(QAction *action)
{
    if (!action->property(kDefaultShortcuts).isValid())
        action->setProperty(kDefaultShortcuts, QVariant::fromValue(action->shortcuts()));
}

// One setting holds all keys of a command, as "Ctrl+F4; Ctrl+W". An empty
// text (the command has no key) and older single-key values read as well.
QList<QKeySequence> storedShortcuts(const QString &text)
{
    QList<QKeySequence> keys;
    for (const QKeySequence &key : QKeySequence::listFromString(text, QKeySequence::PortableText))
        if (!key.isEmpty())
            keys << key;
    return keys;
}

} // namespace

void SettingsDialog::applyShortcutOverrides(const QList<QAction *> &commands)
{
    const QSettings settings;
    for (QAction *action : commands) {
        rememberDefaultShortcuts(action);
        const QString key = QStringLiteral("shortcuts/") + commandKey(action);
        if (settings.contains(key))
            action->setShortcuts(storedShortcuts(settings.value(key).toString()));
    }
}

QList<QKeySequence> SettingsDialog::defaultShortcuts(QAction *action)
{
    rememberDefaultShortcuts(action);
    return action->property(kDefaultShortcuts).value<QList<QKeySequence>>();
}

bool SettingsDialog::shortcutsCollide(const QKeySequence &a, const QKeySequence &b)
{
    if (a.isEmpty() || b.isEmpty())
        return false;
    const int shared = std::min(a.count(), b.count());
    for (int i = 0; i < shared; ++i)
        if (a[i] != b[i])
            return false;
    return true;
}

void SettingsDialog::setCommands(const QList<QAction *> &commands)
{
    m_commands = commands;
    auto *rows = m_keyboardPage->findChild<QWidget *>(QStringLiteral("keyboardRows"));
    auto *form = qobject_cast<QFormLayout *>(rows->layout());
    if (!form)
        return;
    while (form->rowCount() > 0)
        form->removeRow(0);
    m_shortcutRows.clear();
    for (QAction *action : m_commands) {
        // Transient entries (recent paths, "Clear list") are not commands a
        // shortcut could meaningfully bind to.
        if (action->text().isEmpty() || action->property("transientCommand").toBool())
            continue;
        const int index = m_shortcutRows.size();
        const QString name = commandKey(action);

        // The field shows the first key; a command such as Close tab has more.
        auto *field = new QWidget(rows);
        auto *edit = new QKeySequenceEdit(action->shortcut(), field);
        edit->setObjectName(QStringLiteral("shortcutField"));
        edit->setMaximumSequenceLength(1);
        edit->setAccessibleName(tr("Shortcut for %1").arg(name));
        auto *reset = button("shortcutReset", tr("Reset"), field);
        reset->setAccessibleName(tr("Reset the shortcut of %1").arg(name));
        const QList<QKeySequence> defaults = defaultShortcuts(action);
        reset->setToolTip(defaults.isEmpty()
                              ? tr("No key by default")
                              : tr("Default: %1").arg(QKeySequence::listToString(
                                    defaults, QKeySequence::NativeText)));

        auto *conflictLine = new QWidget(field);
        auto *conflict = textLabel("shortcutConflict", QString(), conflictLine);
        auto *takeOver = button("shortcutTakeOver", tr("Take over"), conflictLine);
        auto *conflictLayout = new QHBoxLayout(conflictLine);
        conflictLayout->setContentsMargins(0, 0, 0, 0);
        conflictLayout->addWidget(conflict, 1);
        conflictLayout->addWidget(takeOver);
        conflictLine->hide();

        auto *keyLine = new QHBoxLayout;
        keyLine->setContentsMargins(0, 0, 0, 0);
        keyLine->addWidget(edit, 1);
        keyLine->addWidget(reset);
        auto *column = new QVBoxLayout(field);
        column->setContentsMargins(0, 0, 0, 0);
        column->setSpacing(4);
        column->addLayout(keyLine);
        column->addWidget(conflictLine);

        auto *label = new QLabel(name, rows);
        label->setBuddy(edit);
        form->addRow(label, field);
        m_shortcutRows.append({action, edit, defaults, action->shortcuts(), action->shortcuts(),
                               conflictLine, conflict, takeOver, reset});

        connect(edit, &QKeySequenceEdit::keySequenceChanged, this,
                [this, index](const QKeySequence &typed) {
                    const ShortcutRow &row = m_shortcutRows.at(index);
                    // The field holds one key: it cuts a chord short, which
                    // must not change the keys setShortcutKeys just set.
                    if (m_settingShortcut || typed == row.keys.value(0))
                        return;
                    // Typing the first key again keeps the others, as Close tab
                    // has Ctrl+F4 and Ctrl+W.
                    if (typed == row.initial.value(0))
                        setShortcutKeys(index, row.initial);
                    else
                        setShortcutKeys(index, typed.isEmpty() ? QList<QKeySequence>()
                                                               : QList<QKeySequence>{typed});
                });
        connect(reset, &QPushButton::clicked, this,
                [this, index] { setShortcutKeys(index, m_shortcutRows.at(index).defaults); });
        connect(takeOver, &QPushButton::clicked, this, [this, index] {
            const int other = shortcutConflict(index);
            if (other < 0)
                return;
            // The other command keeps those of its keys that do not collide.
            QList<QKeySequence> left;
            for (const QKeySequence &theirs : std::as_const(m_shortcutRows.at(other).keys)) {
                bool taken = false;
                for (const QKeySequence &mine : std::as_const(m_shortcutRows.at(index).keys))
                    taken = taken || shortcutsCollide(mine, theirs);
                if (!taken)
                    left << theirs;
            }
            setShortcutKeys(other, left);
            m_shortcutRows.at(index).edit->setFocus(); // the button may have gone
        });
    }
    checkShortcuts();
}

void SettingsDialog::setShortcutKeys(int row, const QList<QKeySequence> &keys)
{
    m_shortcutRows[row].keys = keys;
    m_settingShortcut = true;
    m_shortcutRows[row].edit->setKeySequence(keys.value(0));
    m_settingShortcut = false;
    checkShortcuts();
}

int SettingsDialog::shortcutConflict(int row) const
{
    const ShortcutRow &mine = m_shortcutRows.at(row);
    for (int other = 0; other < m_shortcutRows.size(); ++other) {
        const ShortcutRow &theirs = m_shortcutRows.at(other);
        if (other == row || !theirs.action || theirs.action == mine.action)
            continue;
        for (const QKeySequence &a : mine.keys)
            for (const QKeySequence &b : theirs.keys)
                if (shortcutsCollide(a, b))
                    return other;
    }
    return -1;
}

bool SettingsDialog::checkShortcuts()
{
    bool clear = true;
    for (int i = 0; i < m_shortcutRows.size(); ++i) {
        const ShortcutRow &row = m_shortcutRows.at(i);
        row.reset->setEnabled(row.keys != row.defaults);
        // Only what was changed here: a clash the keys already had must not
        // keep every other setting from being saved.
        const int other = row.action && row.keys != row.initial ? shortcutConflict(i) : -1;
        if (other >= 0) {
            const QString name = commandKey(m_shortcutRows.at(other).action);
            row.conflict->setText(tr("Already used by %1").arg(name));
            row.takeOver->setAccessibleName(tr("Take over the key from %1").arg(name));
            clear = false;
        }
        row.conflictLine->setVisible(other >= 0);
    }
    return clear;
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
    m_keyboardScroll = scroll;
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

    m_jsonEdit = new QPlainTextEdit(page);
    m_jsonEdit->setObjectName(QStringLiteral("advancedJson"));
    layout->addWidget(m_jsonEdit, 1);
    m_jsonProblem = textLabel("advancedProblem", QString(), page);
    m_jsonProblem->hide();
    layout->addWidget(m_jsonProblem);
    showStoredJson();
    // Typing never brings up an error, it only updates the one of a failed save.
    connect(m_jsonEdit, &QPlainTextEdit::textChanged, this, [this] {
        if (!m_jsonProblem->isHidden())
            checkAdvancedJson();
    });
    return page;
}

void SettingsDialog::showStoredJson()
{
    m_jsonOriginal = SettingsJson::stored();
    m_jsonEdit->setPlainText(
        QString::fromUtf8(QJsonDocument(m_jsonOriginal).toJson(QJsonDocument::Indented)));
}

bool SettingsDialog::checkAdvancedJson()
{
    const auto problem = SettingsJson::check(m_jsonEdit->toPlainText());
    if (problem) {
        m_jsonProblem->setText(tr("Line %1, column %2: %3")
                                   .arg(problem->line)
                                   .arg(problem->column)
                                   .arg(problem->text));
    }
    m_jsonProblem->setVisible(problem.has_value());
    return !problem;
}

void SettingsDialog::saveShortcuts()
{
    QSettings settings;
    for (ShortcutRow &row : m_shortcutRows) {
        if (!row.action)
            continue; // the action was deleted (menu rebuild) while we were open
        // Untouched rows stay as they are: Apply writes no override for them.
        if (row.keys == row.initial)
            continue;
        row.action->setShortcuts(row.keys);
        const QString key = QStringLiteral("shortcuts/") + commandKey(row.action);
        if (row.keys == row.defaults)
            settings.remove(key); // the defaults of a later version then apply
        else
            settings.setValue(key, QKeySequence::listToString(row.keys, QKeySequence::PortableText));
        row.initial = row.keys;
    }
    checkShortcuts();
}

void SettingsDialog::saveAdvancedJson()
{
    QSettings settings;
    settings.beginGroup(QStringLiteral("editor"));
    const QJsonObject obj =
        QJsonDocument::fromJson(m_jsonEdit->toPlainText().toUtf8()).object();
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
            // Starting may have asked for rights, and stopping may follow a take-back.
            const auto sync = [this](PluginProcess *plugin, bool running) {
                const QString id = plugin->manifest().id;
                if (const auto row = m_pluginRowWidgets.constFind(id);
                    row != m_pluginRowWidgets.cend()) {
                    const QSignalBlocker blocker(row->check);
                    row->check->setChecked(running);
                    updatePluginRights(id);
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
    m_pluginRowWidgets.clear();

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

        // What the user allowed, in the words of the permission dialog.
        auto *rights = textLabel("pluginRowRights", QString(), row);
        rights->setAccessibleName(tr("Approved rights of %1").arg(manifest.name));
        rights->setTextInteractionFlags(Qt::TextSelectableByMouse);
        text->addSpacing(4);
        text->addWidget(rights);

        auto *buttons = new QHBoxLayout;
        buttons->setContentsMargins(0, 4, 0, 0);
        buttons->setSpacing(8);
        auto *revoke = button("pluginRevoke", tr("Take back rights"), row);
        revoke->setAccessibleName(tr("Take back rights of %1").arg(manifest.name));
        revoke->setToolTip(tr("Stops the plugin. Its next start asks for the rights again."));
        connect(revoke, &QPushButton::clicked, this, [this, id = manifest.id] {
            m_pluginHost->revokeApproval(id);
            updatePluginRights(id);
        });
        buttons->addWidget(revoke);
        // Only what "Install plugin…" put there can be deleted from here.
        if (m_pluginHost->isRemovable(manifest.id)) {
            auto *remove = button("pluginRemove", tr("Remove…"), row);
            remove->setAccessibleName(tr("Remove %1").arg(manifest.name));
            connect(remove, &QPushButton::clicked, this,
                    [this, id = manifest.id] { removePlugin(id); });
            buttons->addWidget(remove);
        }
        buttons->addStretch(1);
        text->addLayout(buttons);

        // Same enable/disable path the Plugins menu uses; a failed start
        // (permissions declined, bad command) snaps the box back off.
        auto *check = new QCheckBox(row);
        check->setAccessibleName(tr("Enable %1").arg(manifest.name));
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
        rowLayout->addWidget(icon, 0, Qt::AlignTop);
        rowLayout->addLayout(text, 1);
        rowLayout->addWidget(check, 0, Qt::AlignTop);

        m_pluginRows->addWidget(row);
        m_pluginRowWidgets.insert(manifest.id, {row, check, rights, revoke});
        updatePluginRights(manifest.id);
    }
}

void SettingsDialog::updatePluginRights(const QString &id)
{
    const auto row = m_pluginRowWidgets.constFind(id);
    if (row == m_pluginRowWidgets.cend())
        return;
    const QStringList rights = PluginHost::approvedRightsText(id);
    QStringList lines;
    for (const QString &right : rights)
        lines << QStringLiteral("\u2022 ") + right;
    row->rights->setText(lines.isEmpty() ? tr("No rights approved") : lines.join(QLatin1Char('\n')));
    row->revoke->setEnabled(PluginHost::hasApproval(id));
}

void SettingsDialog::removePlugin(const QString &id)
{
    const PluginManifest *manifest = m_pluginHost->manifestById(id);
    const auto row = m_pluginRowWidgets.constFind(id);
    if (!manifest || row == m_pluginRowWidgets.cend())
        return;
    const QString name = manifest->name;
    // Cancel stays the default button, so Enter never deletes.
    QMessageBox box(QMessageBox::Warning, tr("Remove plugin"),
                    tr("Remove the plugin \"%1\"?\n\nIts folder is deleted: %2\n\nIts memory "
                       "stays.")
                        .arg(name, QDir::toNativeSeparators(manifest->directory)),
                    QMessageBox::Cancel, this);
    box.setTextFormat(Qt::PlainText); // the name comes from the manifest
    const QPushButton *confirm = box.addButton(tr("Remove"), QMessageBox::AcceptRole);
    box.setDefaultButton(QMessageBox::Cancel);
    box.exec();
    if (box.clickedButton() != confirm)
        return;

    row->row->setEnabled(false); // until the plugin has ended and is gone
    // Queued: the answer may come at once, while the button of the row still emits.
    m_pluginHost->uninstall(id, [dialog = QPointer<SettingsDialog>(this), name](
                                    const QString &error) {
        if (!dialog)
            return;
        QMetaObject::invokeMethod(
            dialog,
            [dialog, name, error] {
                dialog->refreshPluginRows();
                emit dialog->pluginsChanged();
                if (error.isEmpty())
                    return;
                QMessageBox warning(QMessageBox::Warning, tr("Remove plugin"),
                                    tr("\"%1\" was not removed. %2").arg(name, error),
                                    QMessageBox::Ok, dialog);
                warning.setTextFormat(Qt::PlainText);
                warning.exec();
            },
            Qt::QueuedConnection);
    });
}

void SettingsDialog::setActionContext(const TemplateContext &context)
{
    m_actionsPage->setContext(context);
}

void SettingsDialog::setMemory(MemoryService *memory)
{
    m_memoryPage->setService(memory);
}

void SettingsDialog::showMemory()
{
    m_memoryPage->showSuggestions();
    setCurrentPage(m_pages->indexOf(m_memoryPage));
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
    if (!checkAdvancedJson()) {
        setCurrentPage(m_pages->indexOf(m_jsonEdit->parentWidget()));
        return;
    }
    if (!checkShortcuts()) {
        setCurrentPage(m_pages->indexOf(m_keyboardPage));
        for (const ShortcutRow &row : std::as_const(m_shortcutRows)) {
            if (row.conflictLine->isHidden())
                continue;
            m_keyboardScroll->ensureWidgetVisible(row.conflictLine);
            row.takeOver->setFocus();
            break;
        }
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
    settings.setValue(QStringLiteral("editor/indentWithSpaces"), m_indentWithSpaces->isChecked());
    settings.setValue(QStringLiteral("editor/trimTrailingWhitespace"),
                      m_trimTrailingWs->isChecked());
    FindInFilesDock::setExcludedFolders({m_excludeFolders->text()});
    saveAdvancedJson(); // may override the editor/* keys just written above
    saveShortcuts();
    saveLanguageServers();

    // Re-snapshot the JSON pane against the now-applied values so a later
    // Apply/OK only writes keys edited after this point.
    showStoredJson();

    emit applied();

    // If one of them cannot save, it says why.
    m_actionsPage->save([this, close, showActions](bool saved) {
        if (!saved) {
            showActions();
            return;
        }
        m_memoryPage->save([this, close](bool notesSaved) {
            if (!notesSaved)
                setCurrentPage(m_pages->indexOf(m_memoryPage));
            else if (close)
                QDialog::accept();
        });
    });
}

void SettingsDialog::accept()
{
    applySettings(true);
}
