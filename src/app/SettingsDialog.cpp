#include "SettingsDialog.h"

#include "plugins/PluginSandbox.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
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

QLabel *sectionLabel(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setObjectName(QStringLiteral("sectionLabel"));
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

bool SettingsDialog::trimTrailingWhitespaceOnSave()
{
    return QSettings().value(QStringLiteral("editor/trimTrailingWhitespace"), false).toBool();
}

SettingsDialog::SettingsDialog(QWidget *parent)
    : QDialog(parent)
    , m_categories(new QListWidget(this))
    , m_pages(new QStackedWidget(this))
    , m_fontBox(new QFontComboBox(this))
    , m_fontSize(new QSpinBox(this))
    , m_tabWidth(new QSpinBox(this))
    , m_trimTrailingWs(new QCheckBox(tr("Trim trailing whitespace on save"), this))
    , m_paths(new QListWidget(this))
{
    setWindowTitle(tr("Settings"));
    resize(700, 480);

    m_categories->setObjectName(QStringLiteral("settingsSidebar"));
    m_categories->setFrameShape(QFrame::NoFrame);
    m_categories->setFixedWidth(160);
    m_categories->addItem(tr("Appearance"));
    m_categories->addItem(tr("Keyboard"));
    m_categories->addItem(tr("Advanced"));
    m_categories->addItem(tr("Plugins"));

    m_pages->addWidget(createAppearancePage());
    m_pages->addWidget(createKeyboardPage());
    m_pages->addWidget(createAdvancedPage());
    m_pages->addWidget(createPluginsPage());
    connect(m_categories, &QListWidget::currentRowChanged, m_pages,
            &QStackedWidget::setCurrentIndex);
    m_categories->setCurrentRow(0);

    auto *content = new QHBoxLayout;
    content->setContentsMargins(0, 0, 0, 0);
    content->setSpacing(0);
    content->addWidget(m_categories);
    content->addWidget(m_pages, 1);

    auto *footer = new QFrame(this);
    footer->setObjectName(QStringLiteral("settingsFooter"));
    auto *footerLayout = new QHBoxLayout(footer);
    footerLayout->setContentsMargins(20, 12, 20, 12);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, footer);
    connect(buttons, &QDialogButtonBox::accepted, this, &SettingsDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &SettingsDialog::reject);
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

    layout->addWidget(sectionLabel(tr("THEME"), page));
    auto *themeBox = new QComboBox(page);
    themeBox->addItem(tr("Dracula (Dark)"));
    themeBox->setFixedWidth(280);
    auto *themeForm = new QFormLayout;
    themeForm->setHorizontalSpacing(16);
    themeForm->setVerticalSpacing(8);
    themeForm->addRow(tr("Theme:"), themeBox);
    layout->addLayout(themeForm);
    layout->addWidget(
        mutedCaption(tr("Custom and VSCode themes are planned — see ROADMAP.md"), page));
    layout->addSpacing(8);

    layout->addWidget(sectionLabel(tr("EDITOR"), page));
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

    auto *editorForm = new QFormLayout;
    editorForm->setHorizontalSpacing(16);
    editorForm->setVerticalSpacing(8);
    editorForm->addRow(tr("Font:"), m_fontBox);
    editorForm->addRow(tr("Font size:"), m_fontSize);
    editorForm->addRow(tr("Tab width:"), m_tabWidth);
    layout->addLayout(editorForm);

    m_trimTrailingWs->setChecked(trimTrailingWhitespaceOnSave());
    layout->addWidget(m_trimTrailingWs);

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
        if (action->text().isEmpty())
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
    layout->addWidget(pageTitle(tr("Keyboard Shortcuts"), m_keyboardPage));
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
        const QKeySequence seq = edit->keySequence();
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
    for (auto it = obj.constBegin(); it != obj.constEnd(); ++it)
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

    layout->addWidget(sectionLabel(tr("SANDBOX"), page));
    layout->addWidget(mutedCaption(
        PluginSandbox::available()
            ? tr("Plugins run in a bubblewrap sandbox. By default they can only access "
                 "the open project folder, a private /tmp, and paths declared in their "
                 "manifest (approved when the plugin is enabled).")
            : tr("WARNING: bubblewrap (bwrap) is not installed. Plugins currently run "
                 "without filesystem sandboxing."),
        page));
    layout->addSpacing(8);

    layout->addWidget(sectionLabel(tr("ADDITIONAL ALLOWED PATHS"), page));
    layout->addWidget(mutedCaption(tr("Granted to all plugins, applied at plugin start."), page));
    m_paths->addItems(PluginSandbox::userExtraPaths());
    layout->addWidget(m_paths, 1);

    auto *buttonRow = new QHBoxLayout;
    buttonRow->setSpacing(8);
    auto *addButton = new QPushButton(tr("Add Folder…"), page);
    auto *removeButton = new QPushButton(tr("Remove"), page);
    buttonRow->addWidget(addButton);
    buttonRow->addWidget(removeButton);
    buttonRow->addStretch(1);
    layout->addLayout(buttonRow);
    connect(addButton, &QPushButton::clicked, this, &SettingsDialog::addPath);
    connect(removeButton, &QPushButton::clicked, this, &SettingsDialog::removeSelectedPaths);

    return page;
}

void SettingsDialog::addPath()
{
    const QString path = QFileDialog::getExistingDirectory(this, tr("Allow Folder"));
    if (path.isEmpty())
        return;
    if (m_paths->findItems(path, Qt::MatchExactly).isEmpty())
        m_paths->addItem(path);
}

void SettingsDialog::removeSelectedPaths()
{
    qDeleteAll(m_paths->selectedItems());
}

void SettingsDialog::accept()
{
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

    QDialog::accept();
}
