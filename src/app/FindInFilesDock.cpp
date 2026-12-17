#include "FindInFilesDock.h"

#include "DockTitleBar.h"
#include "ProjectFileIndex.h"

#include <QApplication>
#include <QCheckBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPoint>
#include <QSet>
#include <QStringConverter>
#include <QStyledItemDelegate>
#include <QThread>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace {
constexpr int kMaxMatches = 5000;       // cap so a huge tree can't flood the UI
constexpr qint64 kMaxFileBytes = 2 << 20; // skip files over 2 MB

// Paints a result row with its hits in bold on a light highlight. Rows
// without marks (the file rows) paint as usual.
class HitDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override
    {
        const QVariantList marks = index.data(FindInFilesDock::MarksRole).toList();
        if (marks.isEmpty()) {
            QStyledItemDelegate::paint(painter, option, index);
            return;
        }
        QStyleOptionViewItem opt = option;
        initStyleOption(&opt, index);
        const QString text = opt.text;
        opt.text.clear();
        const QWidget *widget = opt.widget;
        QStyle *style = widget ? widget->style() : QApplication::style();
        style->drawControl(QStyle::CE_ItemViewItem, &opt, painter, widget);

        QRect rect = style->subElementRect(QStyle::SE_ItemViewItemText, &opt, widget);
        const int margin = style->pixelMetric(QStyle::PM_FocusFrameHMargin, nullptr, widget) + 1;
        rect.adjust(margin, 0, -margin, 0);
        const bool selected = opt.state & QStyle::State_Selected;
        const QColor color = opt.palette.color(selected ? QPalette::HighlightedText : QPalette::Text);
        QColor mark = opt.palette.color(QPalette::Highlight);
        mark.setAlpha(110);
        QFont bold = opt.font;
        bold.setBold(true);

        painter->save();
        painter->setClipRect(rect);
        painter->setPen(color);
        int x = rect.left();
        const auto draw = [&](int from, int to, const QFont &font, bool hit) {
            if (to <= from || x > rect.right())
                return;
            const QString part = text.mid(from, to - from);
            const int width = QFontMetrics(font).horizontalAdvance(part);
            if (hit && !selected)
                painter->fillRect(QRect(x, rect.top() + 2, width, rect.height() - 4), mark);
            painter->setFont(font);
            painter->drawText(QRect(x, rect.top(), width + 1, rect.height()),
                              Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine, part);
            x += width;
        };
        int done = 0;
        for (const QVariant &entry : marks) {
            const QPoint hit = entry.toPoint(); // x: start, y: length
            draw(done, hit.x(), opt.font, false);
            draw(hit.x(), hit.x() + hit.y(), bold, true);
            done = hit.x() + hit.y();
        }
        draw(done, int(text.size()), opt.font, false);
        painter->restore();
    }
};
} // namespace

void SearchWorker::cancel()
{
    m_current.fetchAndAddRelaxed(1); // any running search sees a newer generation
}

void SearchWorker::search(const QString &root, const QString &query, bool caseSensitive,
                          quint64 generation, const QStringList &excludedFolders,
                          const QHash<QString, QString> &unsaved)
{
    m_current.storeRelaxed(generation);
    const Qt::CaseSensitivity cs = caseSensitive ? Qt::CaseSensitive : Qt::CaseInsensitive;
    int fileCount = 0;
    int matchCount = 0;
    bool truncated = false;
    int foldersEntered = 0;
    QSet<QString> leftOut;

    // Depth-first walk on a stack. The names in a folder are sorted by UTF-16
    // code units (QString::operator<): case-sensitive and the same on every
    // locale and run. Files and folders share that order, so "dir/x.txt" comes
    // before "dir.txt". Hidden entries are searched; symlinks, devices and
    // pipes are not.
    QList<QFileInfo> stack{QFileInfo(root)};
    while (!stack.isEmpty()) {
        if (m_current.loadRelaxed() != generation)
            return; // superseded by a newer search
        const QFileInfo entry = stack.takeLast();
        if (entry.isDir()) {
            ++foldersEntered;
            QFileInfoList children = QDir(entry.filePath())
                                         .entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot |
                                                            QDir::Hidden | QDir::NoSymLinks,
                                                        QDir::Unsorted);
            std::sort(children.begin(), children.end(),
                      [](const QFileInfo &a, const QFileInfo &b) {
                          return a.fileName() < b.fileName();
                      });
            for (auto it = children.crbegin(); it != children.crend(); ++it) {
                const QString name = it->fileName();
                if (name == QLatin1String(".git"))
                    continue; // the folder, or the file of a worktree or submodule
                if (it->isDir() && excludedFolders.contains(name)) {
                    leftOut.insert(name); // pruned without being read
                    continue;
                }
                stack.append(*it);
            }
            continue;
        }
        const QString path = entry.filePath();

        QString text;
        const auto edited = unsaved.isEmpty() ? unsaved.cend()
                                              : unsaved.constFind(entry.absoluteFilePath());
        if (edited != unsaved.cend()) {
            text = *edited; // the text of a modified tab, not the one on disk
        } else {
            QFile file(path);
            if (!file.open(QIODevice::ReadOnly) || file.size() > kMaxFileBytes)
                continue;
            const QByteArray bytes = file.readAll();
            if (bytes.contains('\0'))
                continue; // binary

            QStringDecoder decoder(QStringConverter::Utf8, QStringConverter::Flag::Stateless);
            text = decoder.decode(bytes);
            if (decoder.hasError())
                continue;
        }

        QList<FileMatch> matches;
        const QList<QStringView> lines = QStringView(text).split(QLatin1Char('\n'));
        for (int i = 0; i < lines.size() && !truncated; ++i) {
            const QStringView line = lines.at(i);
            QList<int> hits;
            for (qsizetype col = line.indexOf(query, 0, cs); col >= 0;
                 col = line.indexOf(query, col + query.size(), cs)) {
                hits.append(int(col) + 1);
                if (++matchCount >= kMaxMatches) {
                    truncated = true;
                    break;
                }
            }
            if (hits.isEmpty())
                continue;
            const QStringView shown = line.trimmed();
            const int indent = shown.isEmpty() ? 0 : int(shown.data() - line.data());
            matches.append({i + 1, hits.first(), shown.toString(), hits, int(query.size()), indent});
        }
        if (!matches.isEmpty()) {
            ++fileCount;
            emit fileMatched(generation, path, matches);
        }
        if (truncated)
            break;
    }
    if (m_current.loadRelaxed() == generation) {
        QStringList excluded(leftOut.cbegin(), leftOut.cend());
        excluded.sort();
        emit finished(generation, fileCount, matchCount, truncated, excluded, foldersEntered);
    }
}

QStringList FindInFilesDock::excludedFolders()
{
    return ProjectFileIndex::excludedFolders();
}

void FindInFilesDock::setExcludedFolders(const QStringList &names)
{
    ProjectFileIndex::setExcludedFolders(names);
}

FindInFilesDock::FindInFilesDock(QWidget *parent)
    : QDockWidget(tr("Search"), parent)
    , m_query(new QLineEdit(this))
    , m_caseButton(new QToolButton(this))
    , m_includeExcluded(new QCheckBox(tr("Include excluded folders"), this))
    , m_summary(new QLabel(this))
    , m_results(new QTreeWidget(this))
    , m_debounce(new QTimer(this))
    , m_thread(new QThread(this))
    , m_worker(new SearchWorker)
{
    setObjectName(QStringLiteral("FindInFilesDock"));
    setFeatures(features() & ~QDockWidget::DockWidgetFloatable);
    // The Explorer|Search switcher above is the header; the title row only
    // carries the hide chevron (a "Search" label would repeat the tab).
    setTitleBarWidget(new DockTitleBar(this, QString(), QStringLiteral("chevron-left")));
    qRegisterMetaType<FileMatch>();
    qRegisterMetaType<QList<FileMatch>>();

    m_query->setPlaceholderText(tr("Search across files"));
    m_query->setClearButtonEnabled(true);
    m_caseButton->setObjectName(QStringLiteral("findToggle"));
    QIcon caseIcon(QStringLiteral(":/theme/icons/match-case.svg"));
    caseIcon.addFile(QStringLiteral(":/theme/icons/match-case-on.svg"), QSize(), QIcon::Normal,
                     QIcon::On);
    m_caseButton->setIcon(caseIcon);
    m_caseButton->setIconSize(QSize(16, 16));
    m_caseButton->setCheckable(true);
    m_caseButton->setToolTip(tr("Match case"));

    m_includeExcluded->setObjectName(QStringLiteral("searchIncludeExcluded"));

    m_summary->setObjectName(QStringLiteral("searchSummary"));
    m_summary->setWordWrap(true); // a long list of left-out folders must not widen the panel
    m_results->setHeaderHidden(true);
    m_results->setObjectName(QStringLiteral("searchResults"));
    m_results->setUniformRowHeights(true);
    m_results->setItemDelegate(new HitDelegate(m_results));

    auto *queryRow = new QHBoxLayout;
    queryRow->setContentsMargins(8, 8, 8, 0);
    queryRow->setSpacing(6);
    queryRow->addWidget(m_query, 1);
    queryRow->addWidget(m_caseButton);

    // The island wrapper paints the rounded panel surface; the results tree is
    // transparent so the bottom corners stay rounded.
    auto *body = new QWidget(this);
    body->setObjectName(QStringLiteral("dockIsland"));
    body->setAttribute(Qt::WA_StyledBackground, true);
    auto *layout = new QVBoxLayout(body);
    layout->setContentsMargins(0, 0, 0, 4);
    layout->setSpacing(4);
    layout->addLayout(queryRow);
    auto *optionsRow = new QHBoxLayout;
    optionsRow->setContentsMargins(8, 0, 8, 0);
    optionsRow->addWidget(m_includeExcluded);
    optionsRow->addStretch(1);
    layout->addLayout(optionsRow);
    auto *summaryRow = new QHBoxLayout;
    summaryRow->setContentsMargins(8, 0, 8, 0);
    summaryRow->addWidget(m_summary);
    layout->addLayout(summaryRow);
    layout->addWidget(m_results, 1);
    setWidget(body);

    m_worker->moveToThread(m_thread);
    m_thread->start();
    connect(m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
    connect(m_worker, &SearchWorker::fileMatched, this, &FindInFilesDock::onFileMatched);
    connect(m_worker, &SearchWorker::finished, this, &FindInFilesDock::onFinished);

    // Debounce typing so a full project scan isn't launched on every keystroke;
    // Enter and the case toggle search immediately.
    m_debounce->setSingleShot(true);
    m_debounce->setInterval(250);
    connect(m_debounce, &QTimer::timeout, this, &FindInFilesDock::startSearch);
    connect(m_query, &QLineEdit::textChanged, this, [this] { m_debounce->start(); });
    connect(m_query, &QLineEdit::returnPressed, this, [this] {
        m_debounce->stop();
        startSearch();
    });
    connect(m_caseButton, &QToolButton::toggled, this, [this] {
        m_debounce->stop();
        startSearch();
    });
    connect(m_includeExcluded, &QCheckBox::toggled, this, [this] {
        m_debounce->stop();
        startSearch();
    });

    connect(m_results, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *item) {
        if (!item || item->data(0, PathRole).toString().isEmpty())
            return;
        emit openLocation(item->data(0, PathRole).toString(), item->data(0, LineRole).toInt(),
                          item->data(0, ColumnRole).toInt(), item->data(0, LengthRole).toInt());
    });
}

FindInFilesDock::~FindInFilesDock()
{
    m_worker->cancel();
    m_thread->quit();
    m_thread->wait();
}

void FindInFilesDock::setProjectRoot(const QString &root)
{
    m_root = root;
    if (!m_query->text().isEmpty())
        startSearch();
}

void FindInFilesDock::focusInput()
{
    m_query->setFocus();
    m_query->selectAll();
}

void FindInFilesDock::startSearch()
{
    m_worker->cancel(); // supersede any in-flight search
    m_results->clear();
    // Read on each search, so a change in the settings applies at once.
    const QStringList excluded = excludedFolders();
    m_includeExcluded->setToolTip(excluded.isEmpty()
                                      ? tr("No folders are excluded in the settings")
                                      : tr("Also search %1").arg(excluded.join(QStringLiteral(", "))));
    const QString query = m_query->text();
    if (query.isEmpty() || m_root.isEmpty()) {
        m_summary->clear();
        return;
    }
    m_summary->setText(tr("Searching…"));
    ++m_generation;
    // A copy of the unsaved texts, taken once per search; the worker owns it.
    const QHash<QString, QString> unsaved = m_unsavedTexts ? m_unsavedTexts()
                                                           : QHash<QString, QString>();
    const QString root = m_root;
    const bool caseSensitive = m_caseButton->isChecked();
    const quint64 generation = m_generation;
    const QStringList left = m_includeExcluded->isChecked() ? QStringList() : excluded;
    SearchWorker *worker = m_worker;
    QMetaObject::invokeMethod(
        worker,
        [=] { worker->search(root, query, caseSensitive, generation, left, unsaved); },
        Qt::QueuedConnection);
}

void FindInFilesDock::onFileMatched(quint64 generation, const QString &path,
                                    const QList<FileMatch> &matches)
{
    if (generation != m_generation)
        return; // a stale search's results
    int hits = 0;
    for (const FileMatch &m : matches)
        hits += int(m.hits.size());
    auto *fileItem = new QTreeWidgetItem(m_results);
    fileItem->setText(0, QStringLiteral("%1  (%2)")
                             .arg(QDir(m_root).relativeFilePath(path))
                             .arg(hits));
    fileItem->setExpanded(true);
    for (const FileMatch &m : matches) {
        auto *line = new QTreeWidgetItem(fileItem);
        const QString prefix = QStringLiteral("%1: ").arg(m.line);
        line->setText(0, prefix + m.text);
        line->setData(0, PathRole, path);
        line->setData(0, LineRole, m.line);
        line->setData(0, ColumnRole, m.column);
        line->setData(0, LengthRole, m.length);
        // Each hit as (start, length) in the row text; parts trimmed away are cut off.
        QVariantList marks;
        for (int column : m.hits) {
            const int start = column - 1 - m.indent;
            const int from = qMax(0, start);
            const int to = qMin(start + m.length, int(m.text.size()));
            if (to > from)
                marks.append(QPoint(int(prefix.size()) + from, to - from));
        }
        line->setData(0, MarksRole, marks);
    }
}

void FindInFilesDock::onFinished(quint64 generation, int fileCount, int matchCount, bool truncated,
                                 const QStringList &excluded)
{
    if (generation != m_generation)
        return;
    const QString results =
        matchCount == 1 ? tr("1 result") : tr("%1 results").arg(matchCount);
    const QString files = fileCount == 1 ? tr("1 file") : tr("%1 files").arg(fileCount);
    QString text = matchCount == 0 ? tr("No results") : tr("%1 in %2").arg(results, files);
    if (truncated)
        text += tr(" (showing first %1)").arg(matchCount);
    if (!excluded.isEmpty())
        text += tr(" (excluded: %1)").arg(excluded.join(QStringLiteral(", ")));
    m_summary->setText(text);
}
