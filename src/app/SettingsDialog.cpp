#include "SettingsDialog.h"

#include "plugins/PluginSandbox.h"

#include <QDialogButtonBox>
#include <QFileDialog>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

SettingsDialog::SettingsDialog(QWidget *parent)
    : QDialog(parent)
    , m_paths(new QListWidget(this))
{
    setWindowTitle(tr("Settings"));
    resize(520, 400);

    auto *layout = new QVBoxLayout(this);

    auto *group = new QGroupBox(tr("Plugin Sandbox"), this);
    auto *groupLayout = new QVBoxLayout(group);

    auto *info = new QLabel(
        PluginSandbox::available()
            ? tr("Plugins run in a bubblewrap sandbox. By default they can only access "
                 "the open project folder, a private /tmp, and paths declared in their "
                 "manifest (approved when the plugin is enabled).")
            : tr("WARNING: bubblewrap (bwrap) is not installed. Plugins currently run "
                 "without filesystem sandboxing."),
        group);
    info->setWordWrap(true);
    groupLayout->addWidget(info);

    groupLayout->addWidget(new QLabel(tr("Additional allowed paths (for all plugins, "
                                         "applied at plugin start):"),
                                      group));
    m_paths->addItems(PluginSandbox::userExtraPaths());
    groupLayout->addWidget(m_paths, 1);

    auto *buttonRow = new QHBoxLayout;
    auto *addButton = new QPushButton(tr("Add Folder…"), group);
    auto *removeButton = new QPushButton(tr("Remove"), group);
    buttonRow->addWidget(addButton);
    buttonRow->addWidget(removeButton);
    buttonRow->addStretch(1);
    groupLayout->addLayout(buttonRow);
    connect(addButton, &QPushButton::clicked, this, &SettingsDialog::addPath);
    connect(removeButton, &QPushButton::clicked, this, &SettingsDialog::removeSelectedPaths);

    layout->addWidget(group, 1);

    auto *buttons =
        new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &SettingsDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &SettingsDialog::reject);
    layout->addWidget(buttons);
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
    QDialog::accept();
}
