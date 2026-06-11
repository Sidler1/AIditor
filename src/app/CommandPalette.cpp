#include "CommandPalette.h"

#include <QAction>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QVBoxLayout>

namespace {

// Clean an action's text for display: drop '&' mnemonics and trailing '…'.
QString cleanLabel(const QAction *action)
{
    QString text = action->text();
    text.remove(QLatin1Char('&'));
    return text;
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
    , m_list(new QListWidget(this))
{
    setObjectName(QStringLiteral("commandPalette"));
    m_input->setPlaceholderText(tr("Type a command…"));
    m_list->setObjectName(QStringLiteral("commandPaletteList"));
    m_list->setUniformItemSizes(true);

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
}

void CommandPalette::showWithCommands(const QList<QAction *> &actions)
{
    m_actions.clear();
    for (QAction *action : actions) {
        if (action->isSeparator() || action->text().isEmpty() || !action->isEnabled())
            continue;
        m_actions.append(action);
    }
    m_input->clear();
    refilter(QString());
    reposition();
    show();
    m_input->setFocus();
}

void CommandPalette::refilter(const QString &query)
{
    m_list->clear();
    QList<QPair<int, QAction *>> scored;
    for (QAction *action : std::as_const(m_actions)) {
        const int score = fuzzyScore(cleanLabel(action), query);
        if (score >= 0)
            scored.append({score, action});
    }
    std::stable_sort(scored.begin(), scored.end(),
                     [](const auto &a, const auto &b) { return a.first < b.first; });
    for (const auto &[score, action] : scored) {
        QString label = cleanLabel(action);
        const QString shortcut = action->shortcut().toString(QKeySequence::NativeText);
        if (!shortcut.isEmpty())
            label += QStringLiteral("\t") + shortcut;
        auto *item = new QListWidgetItem(label, m_list);
        item->setData(Qt::UserRole, QVariant::fromValue(static_cast<QObject *>(action)));
    }
    if (m_list->count() > 0)
        m_list->setCurrentRow(0);
}

void CommandPalette::accept()
{
    auto *item = m_list->currentItem();
    if (!item)
        return;
    auto *action = qobject_cast<QAction *>(item->data(Qt::UserRole).value<QObject *>());
    hide();
    if (action)
        action->trigger();
}

bool CommandPalette::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_input && event->type() == QEvent::KeyPress) {
        auto *key = static_cast<QKeyEvent *>(event);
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
