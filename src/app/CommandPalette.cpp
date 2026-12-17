#include "CommandPalette.h"

#include "ProjectFileIndex.h"

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

namespace {

// Item data: Qt::UserRole holds the QAction* (commands) or the absolute path
// (files). ShortcutRole holds a command's shortcut string, rendered as a muted,
// right-aligned hint; FolderRole a file's folder, muted beside its name.
constexpr int ShortcutRole = Qt::UserRole + 1;
constexpr int FolderRole = Qt::UserRole + 2;

// Rows shown in file mode at most: the ranking orders all files, the list
// widget only holds the best of them.
constexpr int kMaxFileRows = 200;

// The palette's list. hintColor, the color of a file's folder beside its name,
// comes from the stylesheet ("Hint text" in dark.qss), as the colors of labels do.
class PaletteList : public QListWidget
{
    Q_OBJECT
    Q_PROPERTY(QColor hintColor MEMBER m_hintColor)

public:
    explicit PaletteList(QWidget *parent)
        : QListWidget(parent)
        , m_hintColor(palette().color(QPalette::Text))
    {
    }
    QColor hintColor() const { return m_hintColor; }

private:
    QColor m_hintColor;
};

// Paints each row as "name" left-aligned in the normal foreground, then a
// file's folder in a muted color beside it, and a command's shortcut
// right-aligned in a muted color, honouring the Dracula selection highlight.
class CommandDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override
    {
        QStyleOptionViewItem opt = option;
        initStyleOption(&opt, index);

        // Let the style draw the background (hover / selection) but not the
        // text — we paint the columns ourselves.
        const QString name = opt.text;
        opt.text.clear();
        const QWidget *widget = opt.widget;
        QStyle *style = widget ? widget->style() : QApplication::style();
        style->drawControl(QStyle::CE_ItemViewItem, &opt, painter, widget);

        const bool selected = opt.state & QStyle::State_Selected;
        QRect text = style->subElementRect(QStyle::SE_ItemViewItemText, &opt, widget);
        text.adjust(4, 0, -4, 0);

        const QString shortcut = index.data(ShortcutRole).toString();
        const QString folder = index.data(FolderRole).toString();

        painter->save();
        painter->setFont(opt.font);

        // Shortcut: right-aligned, muted; reserve its width on the right.
        QRect nameRect = text;
        if (!shortcut.isEmpty()) {
            const int sw = opt.fontMetrics.horizontalAdvance(shortcut);
            const QRect scRect(text.right() - sw, text.top(), sw, text.height());
            painter->setPen(QColor(selected ? 0xb4b4b4 : 0x545771));
            painter->drawText(scRect, Qt::AlignRight | Qt::AlignVCenter, shortcut);
            nameRect.setRight(scRect.left() - 12);
        }

        // Name: normal foreground, elided if needed.
        const QColor fg = selected ? opt.palette.color(QPalette::HighlightedText)
                                   : opt.palette.color(QPalette::Text);
        painter->setPen(fg);
        const QString elided =
            opt.fontMetrics.elidedText(name, Qt::ElideRight, nameRect.width());
        painter->drawText(nameRect, Qt::AlignLeft | Qt::AlignVCenter, elided);

        // Folder: muted, right after the name, its start elided if needed.
        if (!folder.isEmpty()) {
            QRect folderRect = nameRect;
            folderRect.setLeft(nameRect.left() + opt.fontMetrics.horizontalAdvance(elided) + 10);
            const auto *list = qobject_cast<const PaletteList *>(widget);
            if (folderRect.width() > 0 && list) {
                painter->setPen(list->hintColor());
                painter->drawText(folderRect, Qt::AlignLeft | Qt::AlignVCenter,
                                  opt.fontMetrics.elidedText(folder, Qt::ElideLeft,
                                                             folderRect.width()));
            }
        }

        painter->restore();
    }
};

// An action's text for display: without '&' mnemonics, and "&&" as '&'.
QString cleanLabel(const QAction *action)
{
    QString text = action->text();
    for (qsizetype i = text.indexOf(QLatin1Char('&')); i >= 0;
         i = text.indexOf(QLatin1Char('&'), i + 1))
        text.remove(i, 1);
    return text;
}

// Whether the key event is one of the action's shortcuts.
bool isShortcutOf(const QKeyEvent *key, const QAction *action)
{
    if (!action)
        return false;
    const QKeySequence pressed(key->keyCombination());
    const QList<QKeySequence> shortcuts = action->shortcuts();
    return std::any_of(shortcuts.cbegin(), shortcuts.cend(),
                       [&pressed](const QKeySequence &s) { return s == pressed; });
}

// Case-insensitive subsequence match: every query char appears in order.
// Returns the index of the first matched char (earlier = better), or -1.
int fuzzyScore(const QString &haystack, const QString &needle)
{
    if (needle.isEmpty())
        return 1000; // everything matches; keep menu order via stable sort
    int h = 0, first = -1;
    for (int n = 0; n < needle.size(); ++n) {
        const QChar c = needle.at(n).toLower();
        while (h < haystack.size() && haystack.at(h).toLower() != c)
            ++h;
        if (h == haystack.size())
            return -1;
        if (first < 0)
            first = h;
        ++h;
    }
    return first;
}

} // namespace

CommandPalette::CommandPalette(QWidget *parent)
    : QWidget(parent, Qt::Popup)
    , m_input(new QLineEdit(this))
    , m_list(new PaletteList(this))
    , m_index(new ProjectFileIndex(this))
{
    setObjectName(QStringLiteral("commandPalette"));
    m_input->setPlaceholderText(tr("Go to file by name, add :line for a line, > for commands"));
    m_list->setObjectName(QStringLiteral("commandPaletteList"));
    m_list->setUniformItemSizes(true);
    m_list->setItemDelegate(new CommandDelegate(m_list));

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(m_input);
    layout->addWidget(m_list);

    setFixedWidth(560);
    m_list->setMaximumHeight(360);

    connect(m_input, &QLineEdit::textChanged, this, &CommandPalette::refilter);
    connect(m_list, &QListWidget::itemActivated, this, [this] { accept(); });
    m_input->installEventFilter(this); // route Up/Down/Enter to the list

    // A listing that ends while the palette is open updates the list in place.
    connect(m_index, &ProjectFileIndex::finished, this, [this] {
        if (m_index->root() != m_root)
            return;
        m_listed = m_index->files();
        updateCandidates();
        if (isVisible() && mode() == Mode::Files)
            refilter();
    });
}

void CommandPalette::showPalette(Mode mode, const QList<QAction *> &commands,
                                 const QString &projectRoot, const QStringList &recentFiles)
{
    m_actions.clear();
    for (QAction *action : commands) {
        if (action->isSeparator() || action->text().isEmpty() || !action->isEnabled())
            continue;
        m_actions.append(action);
    }

    if (projectRoot != m_root) {
        m_root = projectRoot;
        m_listed.clear(); // another project's files
    }
    const QDir root(m_root);
    m_recent.clear();
    for (const QString &path : recentFiles) {
        if (!QFileInfo(path).isFile())
            continue;
        const QString relative = root.relativeFilePath(path);
        const bool inProject = !m_root.isEmpty() && !QDir::isAbsolutePath(relative) &&
                               !relative.startsWith(QLatin1String("../"));
        m_recent.append(inProject ? relative : QDir::cleanPath(path));
    }
    updateCandidates();
    // Typing never waits for this: the list shows what is known and is
    // filled again when the listing ends.
    if (m_root.isEmpty())
        m_index->cancel();
    else
        m_index->start(m_root, ProjectFileIndex::excludedFolders());

    const QString text = mode == Mode::Commands ? QStringLiteral(">") : QString();
    if (m_input->text() == text)
        refilter();
    else
        m_input->setText(text); // refilters
    m_input->end(false);
    reposition();
    show();
    m_input->setFocus();
}

CommandPalette::Mode CommandPalette::mode() const
{
    return m_input->text().startsWith(QLatin1Char('>')) ? Mode::Commands : Mode::Files;
}

void CommandPalette::setModeActions(QAction *files, QAction *commands)
{
    m_filesAction = files;
    m_commandsAction = commands;
}

void CommandPalette::refilter()
{
    m_list->clear();
    m_line = 0;
    const QString text = m_input->text();
    if (mode() == Mode::Commands)
        listCommands(text.mid(1).trimmed());
    else
        listFiles(text);
    if (m_list->count() > 0)
        m_list->setCurrentRow(0);
}

void CommandPalette::listFiles(const QString &text)
{
    const ProjectFileIndex::Query query = ProjectFileIndex::parseQuery(text);
    m_line = query.line;
    const QStringList ranked =
        ProjectFileIndex::rank(m_candidates, query.name, m_recent, kMaxFileRows);
    const QDir root(m_root);
    for (const QString &path : ranked) {
        const qsizetype slash = path.lastIndexOf(QLatin1Char('/'));
        auto *item = new QListWidgetItem(path.mid(slash + 1), m_list);
        item->setData(Qt::UserRole, QDir::isAbsolutePath(path) ? path : root.filePath(path));
        item->setData(FolderRole, slash < 0 ? QString() : path.left(slash == 0 ? 1 : slash));
        item->setToolTip(path);
    }
}

void CommandPalette::listCommands(const QString &query)
{
    QList<QPair<int, QAction *>> scored;
    for (QAction *action : std::as_const(m_actions)) {
        const int score = fuzzyScore(cleanLabel(action), query);
        if (score >= 0)
            scored.append({score, action});
    }
    std::stable_sort(scored.begin(), scored.end(),
                     [](const auto &a, const auto &b) { return a.first < b.first; });
    for (const auto &[score, action] : scored) {
        auto *item = new QListWidgetItem(cleanLabel(action), m_list);
        item->setData(Qt::UserRole, QVariant::fromValue(static_cast<QObject *>(action)));
        item->setData(ShortcutRole,
                      action->shortcut().toString(QKeySequence::NativeText));
    }
}

void CommandPalette::updateCandidates()
{
    m_candidates = m_recent + m_listed;
    m_candidates.removeDuplicates();
}

void CommandPalette::accept()
{
    auto *item = m_list->currentItem();
    if (!item)
        return;
    if (mode() == Mode::Files) {
        const QString path = item->data(Qt::UserRole).toString();
        const int line = m_line;
        hide();
        emit fileChosen(path, line);
        return;
    }
    auto *action = qobject_cast<QAction *>(item->data(Qt::UserRole).value<QObject *>());
    hide();
    if (action)
        action->trigger();
}

bool CommandPalette::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_input && event->type() == QEvent::KeyPress) {
        auto *key = static_cast<QKeyEvent *>(event);
        // The window's shortcuts do not reach an open popup: switch modes here.
        if (isShortcutOf(key, m_filesAction)) {
            if (mode() == Mode::Commands)
                m_input->clear();
            return true;
        }
        if (isShortcutOf(key, m_commandsAction)) {
            if (mode() == Mode::Files) {
                m_input->setText(QStringLiteral(">"));
                m_input->end(false);
            }
            return true;
        }
        switch (key->key()) {
        case Qt::Key_Down:
            m_list->setCurrentRow(qMin(m_list->currentRow() + 1, m_list->count() - 1));
            return true;
        case Qt::Key_Up:
            m_list->setCurrentRow(qMax(m_list->currentRow() - 1, 0));
            return true;
        case Qt::Key_Return:
        case Qt::Key_Enter:
            accept();
            return true;
        default:
            break;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void CommandPalette::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape) {
        hide();
        return;
    }
    QWidget::keyPressEvent(event);
}

void CommandPalette::reposition()
{
    if (!parentWidget())
        return;
    const QRect pr = parentWidget()->geometry();
    const QPoint topCenter = parentWidget()->mapToGlobal(QPoint(pr.width() / 2, 0));
    move(topCenter.x() - width() / 2, topCenter.y() + 60);
}

#include "CommandPalette.moc"
