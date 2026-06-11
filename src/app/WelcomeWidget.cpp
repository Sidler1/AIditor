#include "WelcomeWidget.h"

#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeySequence>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSettings>
#include <QVBoxLayout>

namespace {

QListWidget *recentList(QWidget *parent)
{
    auto *list = new QListWidget(parent);
    list->setObjectName(QStringLiteral("welcomeRecentList"));
    list->setFrameShape(QFrame::NoFrame);
    list->setUniformItemSizes(true);
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    return list;
}

// Returns whether the list holds real history entries; `placeholder` fills
// the empty list (the section keeps its place, layout stays stable).
bool fillRecent(QListWidget *list, const QString &key, const QString &placeholder)
{
    list->clear();
    const QStringList paths = QSettings().value(key).toStringList();
    for (const QString &path : paths) {
        auto *item = new QListWidgetItem(QFileInfo(path).fileName(), list);
        item->setToolTip(path);
        item->setData(Qt::UserRole, path);
    }
    const bool any = list->count() > 0;
    if (!any) {
        auto *item = new QListWidgetItem(placeholder, list);
        item->setFlags(Qt::NoItemFlags);
    }

    // Size the list to its content (capped) so the two sections sit close
    // together instead of each greedily filling half the column.
    const int rows = qBound(1, list->count(), 8);
    const int rowHeight = list->sizeHintForRow(0);
    list->setFixedHeight(rows * (rowHeight > 0 ? rowHeight : 28) + 4);
    return any;
}

} // namespace

WelcomeWidget::WelcomeWidget(QWidget *parent)
    : QWidget(parent)
    , m_recentFiles(recentList(this))
    , m_recentFolders(recentList(this))
{
    setObjectName(QStringLiteral("welcomePage"));
    // Plain QWidget subclasses skip the stylesheet background otherwise — the
    // welcome page is the editor island's empty state (rounded #282a36 plane).
    setAttribute(Qt::WA_StyledBackground, true);

    auto *title = new QLabel(tr("AIditor"), this);
    title->setObjectName(QStringLiteral("welcomeTitle"));
    auto *subtitle = new QLabel(tr("A fast, private, plugin-first code editor"), this);
    subtitle->setObjectName(QStringLiteral("welcomeSubtitle"));

    const auto action = [this](const QString &text, const QKeySequence &shortcut) {
        auto *button = new QPushButton(this);
        button->setObjectName(QStringLiteral("welcomeAction"));
        button->setCursor(Qt::PointingHandCursor);
        button->setMinimumWidth(240);
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

        auto *row = new QHBoxLayout(button);
        row->setContentsMargins(12, 0, 12, 0);
        row->setSpacing(8);

        auto *label = new QLabel(text, button);
        label->setObjectName(QStringLiteral("welcomeActionLabel"));
        label->setAttribute(Qt::WA_TransparentForMouseEvents);
        row->addWidget(label);
        row->addStretch(1);

        if (!shortcut.isEmpty()) {
            auto *hint = new QLabel(shortcut.toString(QKeySequence::NativeText), button);
            hint->setObjectName(QStringLiteral("welcomeActionShortcut"));
            hint->setAttribute(Qt::WA_TransparentForMouseEvents);
            row->addWidget(hint);
            button->setToolTip(text + QStringLiteral("  ") + shortcut.toString(QKeySequence::NativeText));
        }
        return button;
    };
    auto *newButton = action(tr("New file"), QKeySequence::New);
    auto *openButton = action(tr("Open file…"), QKeySequence::Open);
    auto *folderButton = action(tr("Open folder…"), QKeySequence(QStringLiteral("Ctrl+K, Ctrl+O")));
    connect(newButton, &QPushButton::clicked, this, &WelcomeWidget::newFileRequested);
    connect(openButton, &QPushButton::clicked, this, &WelcomeWidget::openFileRequested);
    connect(folderButton, &QPushButton::clicked, this, &WelcomeWidget::openFolderRequested);

    const auto openRecent = [](QListWidgetItem *item, auto &&signal, WelcomeWidget *self) {
        const QString path = item->data(Qt::UserRole).toString();
        if (!path.isEmpty())
            (self->*signal)(path);
    };
    connect(m_recentFiles, &QListWidget::itemActivated, this, [this, openRecent](QListWidgetItem *i) {
        openRecent(i, &WelcomeWidget::recentFileChosen, this);
    });
    connect(m_recentFiles, &QListWidget::itemClicked, this, [this, openRecent](QListWidgetItem *i) {
        openRecent(i, &WelcomeWidget::recentFileChosen, this);
    });
    connect(m_recentFolders, &QListWidget::itemActivated, this,
            [this, openRecent](QListWidgetItem *i) {
                openRecent(i, &WelcomeWidget::recentFolderChosen, this);
            });
    connect(m_recentFolders, &QListWidget::itemClicked, this,
            [this, openRecent](QListWidgetItem *i) {
                openRecent(i, &WelcomeWidget::recentFolderChosen, this);
            });

    // Sentence case: Qt QSS can't letter-space all-caps micro-labels.
    auto *startLabel = new QLabel(tr("Start"), this);
    startLabel->setObjectName(QStringLiteral("welcomeSection"));
    auto *actions = new QVBoxLayout;
    actions->setSpacing(6);
    actions->addWidget(startLabel);
    actions->addWidget(newButton);
    actions->addWidget(openButton);
    actions->addWidget(folderButton);
    actions->addStretch(1);

    // The RECENT column groups its two lists in one widget; it always shows
    // (placeholders when empty) so the page layout never jumps.
    m_recentColumn = new QWidget(this);
    auto *filesLabel = new QLabel(tr("Recent files"), m_recentColumn);
    filesLabel->setObjectName(QStringLiteral("welcomeSection"));
    auto *foldersLabel = new QLabel(tr("Recent folders"), m_recentColumn);
    foldersLabel->setObjectName(QStringLiteral("welcomeSection"));
    auto *recent = new QVBoxLayout(m_recentColumn);
    recent->setContentsMargins(0, 0, 0, 0);
    recent->setSpacing(6);
    recent->addWidget(filesLabel);
    recent->addWidget(m_recentFiles);
    recent->addSpacing(12);
    recent->addWidget(foldersLabel);
    recent->addWidget(m_recentFolders);
    recent->addStretch(1);
    m_recentFiles->setMinimumWidth(260);
    m_recentFolders->setMinimumWidth(260);

    auto *columns = new QHBoxLayout;
    columns->setSpacing(48);
    columns->addLayout(actions, 0);
    columns->addWidget(m_recentColumn, 1);

    auto *content = new QWidget(this);
    content->setObjectName(QStringLiteral("welcomeContent"));
    content->setMaximumWidth(720);
    auto *center = new QVBoxLayout(content);
    center->setContentsMargins(0, 0, 0, 0);
    // 3:5 puts the block's optical center at ~44% of the page height
    // (pixel-measured) — true centering reads too low with a tall title.
    center->addStretch(3);
    center->addWidget(title);
    center->addWidget(subtitle);
    center->addSpacing(28);
    center->addLayout(columns);
    center->addStretch(5);

    auto *outer = new QHBoxLayout(this);
    outer->addStretch(1);
    outer->addWidget(content);
    outer->addStretch(1);
}

void WelcomeWidget::refresh()
{
    // The recent column always shows (muted placeholders on first launch):
    // hiding it re-centered START and the whole page jumped around.
    fillRecent(m_recentFiles, QStringLiteral("recent/files"), tr("No recent files"));
    fillRecent(m_recentFolders, QStringLiteral("recent/folders"), tr("No recent folders"));
}
