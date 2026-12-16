#include "LocationsPanel.h"

#include "app/DockTitleBar.h"
#include "app/FileIconProvider.h"

#include <QAction>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <tuple>

namespace {

constexpr qsizetype kMaxRows = 5000;
constexpr qint64 kMaxFileBytes = 5 * 1024 * 1024;
constexpr int kMaxLineLength = 200;

QString textOf(const QString &path)
{
    QFile file(path);
    // Only regular files: reading a pipe would never end.
    if (!QFileInfo(path).isFile() || !file.open(QIODevice::ReadOnly) || file.size() > kMaxFileBytes)
        return {};
    return QString::fromUtf8(file.readAll());
}

} // namespace

LocationsPanel::LocationsPanel(QWidget *parent)
    : QDockWidget(tr("References"), parent)
    , m_titleBar(new DockTitleBar(this, tr("References"), QStringLiteral("chevron-down")))
    , m_summary(new QLabel(this))
    , m_tree(new QTreeWidget(this))
{
    setObjectName(QStringLiteral("LocationsPanel"));
    setFeatures(features() & ~QDockWidget::DockWidgetFloatable);
    m_titleBar->setProperty("roundedTop", true); // no switcher above it
    setTitleBarWidget(m_titleBar);
    // The look of the Search panel: both list lines grouped by file.
    m_summary->setObjectName(QStringLiteral("searchSummary"));
    m_titleBar->addWidget(m_summary);
    m_tree->setObjectName(QStringLiteral("searchResults"));
    m_tree->setHeaderHidden(true);
    m_tree->setUniformRowHeights(true);
    m_tree->setIconSize(QSize(16, 16));

    auto *body = new QWidget(this);
    body->setObjectName(QStringLiteral("dockIsland"));
    body->setAttribute(Qt::WA_StyledBackground, true);
    auto *layout = new QVBoxLayout(body);
    layout->setContentsMargins(0, 4, 0, 4);
    layout->addWidget(m_tree);
    setWidget(body);

    m_readers.setMaxThreadCount(1);
    toggleViewAction()->setEnabled(false); // nothing to show yet
    connect(m_tree, &QTreeWidget::itemActivated, this, [this](const QTreeWidgetItem *item) {
        if (const QVariant row = item->data(0, Qt::UserRole); row.isValid())
            emit activated(m_rows.at(row.toInt()).location);
    });
}

LocationsPanel::~LocationsPanel()
{
    ++m_generation; // stops a running reader
}

void LocationsPanel::setProjectRoot(const QString &root)
{
    ++m_generation;
    m_root = root.isEmpty() ? QString() : QDir::cleanPath(root);
    m_tree->clear();
    m_rows.clear();
    toggleViewAction()->setEnabled(false);
    hide();
}

void LocationsPanel::showLocations(const QString &title, const QList<LspLocation> &locations,
                                   const QHash<QString, QString> &openTexts)
{
    const quint64 generation = ++m_generation;
    m_readers.start([this, title, locations, openTexts, generation] {
        const auto isCanceled = [this, generation] { return m_generation != generation; };
        const QList<Row> rows = readRows(locations, openTexts, isCanceled);
        QMetaObject::invokeMethod(this, [this, title, rows, isCanceled] {
            if (!isCanceled())
                fill(title, rows);
        });
    });
}

QList<LocationsPanel::Row> LocationsPanel::readRows(QList<LspLocation> locations,
                                                    const QHash<QString, QString> &openTexts,
                                                    const std::function<bool()> &isCanceled)
{
    std::ranges::sort(locations, {}, [](const LspLocation &location) {
        const LspPosition start = location.range.start;
        return std::tuple(location.path, start.line, start.character);
    });
    locations.resize(std::min(locations.size(), kMaxRows));

    QList<Row> rows;
    QString path;
    QString text;
    QList<QStringView> lines;
    for (const LspLocation &location : std::as_const(locations)) {
        if (isCanceled())
            return {};
        if (path != location.path) {
            path = location.path;
            const auto open = openTexts.constFind(path);
            text = open != openTexts.cend() ? *open : textOf(path);
            lines = QStringView(text).split(QLatin1Char('\n'));
        }
        const QStringView line = lines.value(location.range.start.line);
        rows.append({location, line.trimmed().left(kMaxLineLength).toString()});
    }
    return rows;
}

void LocationsPanel::fill(const QString &title, const QList<Row> &rows)
{
    m_rows = rows;
    m_tree->clear();
    QTreeWidgetItem *file = nullptr;
    int files = 0;
    for (int i = 0; i < rows.size(); ++i) {
        const LspLocation &location = rows.at(i).location;
        if (!file || rows.at(i - 1).location.path != location.path) {
            file = new QTreeWidgetItem(m_tree);
            const bool inProject =
                !m_root.isEmpty() && location.path.startsWith(m_root + QLatin1Char('/'));
            file->setText(0,
                          inProject ? QDir(m_root).relativeFilePath(location.path) : location.path);
            file->setToolTip(0, location.path.toHtmlEscaped());
            file->setIcon(0, FileIconProvider::fileIcon(location.path));
            file->setExpanded(true);
            ++files;
        }
        auto *item = new QTreeWidgetItem(file);
        item->setText(0, QStringLiteral("%1: %2").arg(
                             QString::number(location.range.start.line + 1), rows.at(i).line));
        item->setData(0, Qt::UserRole, i);
    }
    m_titleBar->setText(title);
    const QString places = rows.size() == 1 ? tr("1 place") : tr("%1 places").arg(rows.size());
    m_summary->setText(files == 1 ? tr("%1 in 1 file").arg(places)
                                  : tr("%1 in %2 files").arg(places).arg(files));
    toggleViewAction()->setEnabled(true);
    show();
    if (file)
        m_tree->setCurrentItem(m_tree->topLevelItem(0)->child(0));
    m_tree->setFocus(); // the user has asked for it; the arrow keys and Enter work at once
}
