#include "FindInFilesDock.h"

#include "DockTitleBar.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QStringConverter>
#include <QThread>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace {
constexpr int kMaxMatches = 5000;       // cap so a huge tree can't flood the UI
constexpr qint64 kMaxFileBytes = 2 << 20; // skip files over 2 MB
} // namespace

void SearchWorker::cancel()
{
    m_current.fetchAndAddRelaxed(1); // any running search sees a newer generation
}

void SearchWorker::search(const QString &root, const QString &query, bool caseSensitive,
                          quint64 generation)
{
    m_current.storeRelaxed(generation);
    const Qt::CaseSensitivity cs = caseSensitive ? Qt::CaseSensitive : Qt::CaseInsensitive;
    int fileCount = 0;
    int matchCount = 0;
    bool truncated = false;

    QDirIterator it(root, QDir::Files | QDir::NoSymLinks, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        if (m_current.loadRelaxed() != generation)
            return; // superseded by a newer search
        const QString path = it.next();
        if (path.contains(QStringLiteral("/.git/")))
            continue;

        QFile file(path);
        if (!file.open(QIODevice::ReadOnly) || file.size() > kMaxFileBytes)
            continue;
        const QByteArray bytes = file.readAll();
        if (bytes.contains('\0'))
            continue; // binary

        QStringDecoder decoder(QStringConverter::Utf8, QStringConverter::Flag::Stateless);
        const QString text = decoder.decode(bytes);
        if (decoder.hasError())
            continue;

        QList<FileMatch> matches;
        const QList<QStringView> lines = QStringView(text).split(QLatin1Char('\n'));
        for (int i = 0; i < lines.size(); ++i) {
            const int col = lines.at(i).indexOf(query, 0, cs);
            if (col < 0)
                continue;
            matches.append({i + 1, col + 1, lines.at(i).trimmed().toString()});
            if (++matchCount >= kMaxMatches) {
                truncated = true;
                break;
            }
        }
        if (!matches.isEmpty()) {
            ++fileCount;
            emit fileMatched(generation, path, matches);
        }
        if (truncated)
            break;
    }
    if (m_current.loadRelaxed() == generation)
        emit finished(generation, fileCount, matchCount, truncated);
}

FindInFilesDock::FindInFilesDock(QWidget *parent)
    : QDockWidget(tr("Search"), parent)
    , m_query(new QLineEdit(this))
    , m_caseButton(new QToolButton(this))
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

    m_summary->setObjectName(QStringLiteral("searchSummary"));
    m_results->setHeaderHidden(true);
    m_results->setObjectName(QStringLiteral("searchResults"));
    m_results->setUniformRowHeights(true);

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

    connect(m_results, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *item) {
        if (!item || item->data(0, Qt::UserRole).toString().isEmpty())
            return;
        emit openLocation(item->data(0, Qt::UserRole).toString(),
                          item->data(0, Qt::UserRole + 1).toInt(),
                          item->data(0, Qt::UserRole + 2).toInt());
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
    const QString query = m_query->text();
    if (query.isEmpty() || m_root.isEmpty()) {
        m_summary->clear();
        return;
    }
    m_summary->setText(tr("Searching…"));
    ++m_generation;
    QMetaObject::invokeMethod(m_worker, "search", Qt::QueuedConnection, Q_ARG(QString, m_root),
                              Q_ARG(QString, query), Q_ARG(bool, m_caseButton->isChecked()),
                              Q_ARG(quint64, m_generation));
}

void FindInFilesDock::onFileMatched(quint64 generation, const QString &path,
                                    const QList<FileMatch> &matches)
{
    if (generation != m_generation)
        return; // a stale search's results
    auto *fileItem = new QTreeWidgetItem(m_results);
    fileItem->setText(0, QStringLiteral("%1  (%2)")
                             .arg(QDir(m_root).relativeFilePath(path))
                             .arg(matches.size()));
    fileItem->setExpanded(true);
    for (const FileMatch &m : matches) {
        auto *line = new QTreeWidgetItem(fileItem);
        line->setText(0, QStringLiteral("%1: %2").arg(m.line).arg(m.text));
        line->setData(0, Qt::UserRole, path);
        line->setData(0, Qt::UserRole + 1, m.line);
        line->setData(0, Qt::UserRole + 2, m.column);
    }
}

void FindInFilesDock::onFinished(quint64 generation, int fileCount, int matchCount, bool truncated)
{
    if (generation != m_generation)
        return;
    if (matchCount == 0) {
        m_summary->setText(tr("No results"));
    } else {
        QString text = tr("%1 results in %2 files").arg(matchCount).arg(fileCount);
        if (truncated)
            text += tr(" (showing first %1)").arg(matchCount);
        m_summary->setText(text);
    }
}
