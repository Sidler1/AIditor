#include "CompletionPopup.h"

#include <QScrollBar>

#include <algorithm>

namespace {

// The left padding of a row in dark.qss, so that the labels start below the word.
constexpr int kRowPadding = 8;
constexpr int kMinWidth = 120;
constexpr int kMaxWidth = 560;

// 0: typed starts text, 1: the characters of typed are in text in this order,
// -1: neither. Case is ignored.
int matchRank(const QString &text, const QString &typed)
{
    if (text.startsWith(typed, Qt::CaseInsensitive))
        return 0;
    qsizetype at = 0;
    for (const QChar c : typed) {
        at = text.indexOf(c, at, Qt::CaseInsensitive);
        if (at < 0)
            return -1;
        ++at;
    }
    return 1;
}

} // namespace

CompletionPopup::CompletionPopup(QWidget *parent)
    : QListWidget(parent)
{
    setObjectName(QStringLiteral("completionPopup"));
    setFocusPolicy(Qt::NoFocus);
    setUniformItemSizes(true);
    setSelectionMode(QAbstractItemView::SingleSelection);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setTextElideMode(Qt::ElideRight);
    hide();
    connect(this, &QListWidget::itemClicked, this, &CompletionPopup::chosen);
}

void CompletionPopup::setItems(const QList<LspCompletionItem> &items)
{
    m_items = items;
    ensurePolished(); // the row padding comes from the style sheet
    filter({});
    m_rowWidth = sizeHintForColumn(0);
}

int CompletionPopup::filter(const QString &typed)
{
    clear();
    QList<int> later;
    const auto add = [this](int index) {
        // One line each; the label is never read as markup.
        auto *row = new QListWidgetItem(m_items.at(index).label.simplified(), this);
        row->setData(Qt::UserRole, index);
    };
    for (int i = 0; i < m_items.size(); ++i) {
        const int rank = matchRank(m_items.at(i).filterText, typed);
        if (rank == 0)
            add(i);
        else if (rank == 1)
            later.append(i);
    }
    for (const int index : std::as_const(later))
        add(index);
    if (count() == 0)
        return 0;
    setCurrentRow(0);

    const QSize chrome = size() - maximumViewportSize();
    const int rows = std::min(count(), kVisibleRows);
    int width = m_rowWidth + chrome.width();
    if (count() > kVisibleRows)
        width += verticalScrollBar()->sizeHint().width();
    const int room = parentWidget() ? parentWidget()->width() : kMaxWidth;
    resize(std::clamp(width, kMinWidth, std::max(kMinWidth, std::min(kMaxWidth, room))),
           rows * sizeHintForRow(0) + chrome.height());
    return count();
}

const LspCompletionItem *CompletionPopup::currentCompletion() const
{
    const QListWidgetItem *row = currentItem();
    return row ? &m_items.at(row->data(Qt::UserRole).toInt()) : nullptr;
}

void CompletionPopup::moveCurrent(int rows)
{
    const int last = count() - 1;
    if (last < 0)
        return;
    int row = currentRow() + rows;
    if (row < 0)
        row = currentRow() == 0 ? last : 0;
    else if (row > last)
        row = currentRow() == last ? 0 : last;
    setCurrentRow(row);
}

void CompletionPopup::place(const QRect &wordStart)
{
    const QWidget *area = parentWidget();
    if (!area)
        return;
    const int inset = (width() - maximumViewportSize().width()) / 2 + kRowPadding;
    const int x = std::clamp(wordStart.left() - inset, 0, std::max(0, area->width() - width()));
    int y = wordStart.bottom() + 1;
    if (y + height() > area->height() && wordStart.top() - height() >= 0)
        y = wordStart.top() - height();
    move(x, y);
}
