#include "PermissionDialog.h"

#include "PluginManifest.h"
#include "PluginSandbox.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

namespace {

constexpr qsizetype kMaxName = 80;

// Text from a manifest, made safe to show: control, direction and other
// invisible characters could make a name or path look like a different one.
QString shown(const QString &text)
{
    QString result;
    for (const char32_t c : text.toUcs4()) {
        const bool visible = QChar::isPrint(c) && QChar::category(c) != QChar::Separator_Line &&
                             QChar::category(c) != QChar::Separator_Paragraph;
        result += visible ? QString::fromUcs4(&c, 1) : QString(QChar(QChar::ReplacementCharacter));
    }
    return result;
}

QString shownName(const QString &text)
{
    const QString name = shown(text);
    return name.size() > kMaxName ? name.left(kMaxName) + QChar(0x2026) : name;
}

// Lets a long path or host name wrap, so that its end is never cut off.
QString wrappable(const QString &text)
{
    QString result = shown(text);
    for (const char separator : {'/', '.'})
        result.replace(QLatin1Char(separator), QString(QLatin1Char(separator)) + QChar(0x200B));
    return result;
}

QLabel *textLabel(const QString &text, const char *objectName, QWidget *parent)
{
    auto *label = new QLabel(parent);
    label->setObjectName(QLatin1String(objectName));
    label->setTextFormat(Qt::PlainText); // manifest text must not become markup
    label->setText(text);
    label->setWordWrap(true);
    return label;
}

} // namespace

PermissionDialog::PermissionDialog(const PluginManifest &manifest, const QStringList &approved,
                                   bool sandboxed, const QString &reason, QWidget *parent)
    : QDialog(parent)
{
    const QString name = shownName(manifest.name);
    setWindowTitle(tr("Plugin rights"));
    setMinimumWidth(480);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 16, 16, 16);
    layout->setSpacing(12);
    layout->addWidget(textLabel(approved.isEmpty() ? tr("Enable %1?").arg(name)
                                                   : tr("%1 asks for new rights").arg(name),
                                "pageTitle", this));
    if (!reason.isEmpty()) {
        QLabel *label = textLabel(wrappable(reason), "permissionNote", this);
        label->setProperty("warning", true);
        layout->addWidget(label);
    }
    layout->addWidget(textLabel(tr("Version %1 wants to:").arg(shownName(manifest.version)),
                                "permissionNote", this));

    // The rights, on an island of their own.
    auto *island = new QWidget(this);
    island->setObjectName(QStringLiteral("permissionIsland"));
    island->setAttribute(Qt::WA_StyledBackground, true);
    auto *scroll = new QScrollArea(island);
    scroll->setObjectName(QStringLiteral("permissionScroll"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto *rows = new QWidget(scroll);
    rows->setObjectName(QStringLiteral("permissionRows"));
    auto *rowLayout = new QVBoxLayout(rows);
    rowLayout->setContentsMargins(12, 12, 12, 12);
    rowLayout->setSpacing(8);
    const auto addRow = [&](const QString &grant, const QString &text) {
        const bool isNew = !approved.isEmpty() && !approved.contains(grant);
        rowLayout->addWidget(
            textLabel(isNew ? tr("%1 (new)").arg(text) : text, "permissionRow", rows));
    };

    if (manifest.grants().isEmpty()) // asked only because the sandbox is missing
        addRow({}, tr("Start (asks for no rights)"));
    for (const QString &grant : manifest.grants())
        addRow(grant, describeGrant(grant, true));
    rowLayout->addStretch(1);

    scroll->setWidget(rows);
    auto *islandLayout = new QVBoxLayout(island);
    islandLayout->setContentsMargins(0, 0, 0, 0);
    islandLayout->addWidget(scroll);
    layout->addWidget(island, 1);

    if (manifest.usesNetwork()) {
        layout->addWidget(textLabel(tr("These servers can receive everything the plugin can read."),
                                    "permissionNote", this));
    }
    const auto addWarning = [&](const QString &text) {
        QLabel *label = textLabel(text, "permissionNote", this);
        label->setProperty("warning", true);
        layout->addWidget(label);
    };
    if (sandboxed) {
        layout->addWidget(
            textLabel(manifest.assistant
                          ? tr("The plugin runs in a sandbox. Besides the items above it can only "
                               "access a private /tmp.")
                          : tr("The plugin runs in a sandbox. Besides the items above it can only "
                               "access the open project folder and a private /tmp."),
                      "permissionNote", this));
    } else {
        if (!manifest.networkHosts.isEmpty()) {
            addWarning(tr("AIditor cannot enforce this list of servers without a sandbox. The "
                          "plugin could connect to others as well."));
        }
        addWarning(tr("Bubblewrap (bwrap) is not installed. The plugin runs without a sandbox "
                      "and can access all your files and the network."));
    }

    // No default button: a stray Enter must not confirm anything.
    auto *cancel = new QPushButton(tr("Cancel"), this);
    auto *allow = new QPushButton(tr("Allow and start"), this);
    allow->setObjectName(QStringLiteral("accentButton"));
    cancel->setAutoDefault(false);
    allow->setAutoDefault(false);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(allow, &QPushButton::clicked, this, &QDialog::accept);
    auto *buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    buttons->addStretch(1);
    buttons->addWidget(cancel);
    buttons->addWidget(allow);
    layout->addLayout(buttons);
    cancel->setFocus();
}

QString PermissionDialog::describeGrant(const QString &grant, bool wrap)
{
    const auto text = [wrap](const QString &value) { return wrap ? wrappable(value) : shown(value); };
    const QLatin1StringView pathPrefix("path:");
    const QLatin1StringView hostPrefix("network:");
    if (grant == QLatin1String("workspace:read"))
        return tr("Read the open project folder");
    if (grant.startsWith(pathPrefix)) {
        bool readOnly = false;
        const QString path = text(PluginSandbox::expandPath(grant.mid(pathPrefix.size()), &readOnly));
        return readOnly ? tr("Read %1").arg(path) : tr("Read and change %1").arg(path);
    }
    if (grant.startsWith(hostPrefix))
        return tr("Connect to %1").arg(text(grant.mid(hostPrefix.size())));
    if (grant == QLatin1String("network"))
        return tr("Access every server on the network");
    return describePermission(grant);
}

QString PermissionDialog::describePermission(const QString &permission)
{
    if (permission == QLatin1String("editor.read")) {
        return tr("Read the active file, its path, and the selection "
                  "(contents may be sent to external services)");
    }
    if (permission == QLatin1String("editor.write"))
        return tr("Insert and modify text in the active editor");
    if (permission == QLatin1String("ui"))
        return tr("Show messages in the status bar");
    if (permission == QLatin1String("assistant.context")) {
        return tr("Receive your prompt and the attached files, and read project files "
                  "(contents may be sent to external services)");
    }
    if (permission == QLatin1String("assistant.edit"))
        return tr("Suggest changes to project files");
    if (permission == QLatin1String("assistant.memory"))
        return tr("Use notes from the memory, if you switch it on");
    return permission;
}
