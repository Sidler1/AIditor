#include "ProjectFileIndex.h"

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QSettings>
#include <QThread>

#include <algorithm>
#include <climits>

namespace {
const QString kExcludeKey = QStringLiteral("search/excludeFolders");

// Trimmed names without empty entries or repeats. An entry may hold several
// names separated by commas, as in a hand-edited settings file.
QStringList folderNames(const QStringList &entries)
{
    QStringList names;
    for (const QString &entry : entries) {
        for (const QString &name : entry.split(QLatin1Char(','))) {
            if (!name.trimmed().isEmpty())
                names.append(name.trimmed());
        }
    }
    names.removeDuplicates();
    return names;
}

// Whether the letters of query appear in text in the same order, ignoring case.
bool isSubsequence(QStringView text, QStringView query)
{
    qsizetype at = 0;
    for (const QChar c : query) {
        const QChar folded = c.toCaseFolded();
        while (at < text.size() && text.at(at).toCaseFolded() != folded)
            ++at;
        if (at == text.size())
            return false;
        ++at;
    }
    return true;
}

// Lower is better; -1: no match. Whole-word hits come before scattered letters,
// and a hit in the name before one in the path.
int matchTier(const QString &path, const QString &query)
{
    const QStringView name = QStringView(path).mid(path.lastIndexOf(QLatin1Char('/')) + 1);
    if (name.startsWith(query, Qt::CaseInsensitive))
        return 0;
    if (name.contains(query, Qt::CaseInsensitive))
        return 1;
    if (path.contains(query, Qt::CaseInsensitive))
        return 2;
    if (isSubsequence(name, query))
        return 3;
    if (isSubsequence(path, query))
        return 4;
    return -1;
}
} // namespace

ProjectFileIndex::ProjectFileIndex(QObject *parent)
    : QObject(parent)
{
}

ProjectFileIndex::~ProjectFileIndex()
{
    for (const Running &running : std::as_const(m_running))
        running.job->cancelled = true;
    for (const Running &running : std::as_const(m_running)) {
        running.thread->wait();
        delete running.thread;
    }
}

void ProjectFileIndex::start(const QString &root, const QStringList &excludedFolders, int cap)
{
    cancel();
    m_root = root;
    m_files.clear();
    m_capped = false;
    m_ready = false;

    auto job = std::make_shared<Job>();
    m_job = job;
    QThread *thread = QThread::create([job, root, excludedFolders, cap] {
        job->result = list(root, excludedFolders, cap, &job->cancelled);
    });
    m_running.append({thread, job});
    // Queued to this object's thread: the result is taken over here, never on
    // the worker thread.
    connect(thread, &QThread::finished, this, [this, thread, job] {
        m_running.removeIf([thread](const Running &r) { return r.thread == thread; });
        // finished() is sent just before the thread ends: let it end first.
        thread->wait();
        delete thread;
        if (job != m_job || job->cancelled)
            return; // cancelled or superseded
        m_job.reset();
        m_files = std::move(job->result.files);
        m_capped = job->result.capped;
        m_ready = true;
        emit finished();
    });
    thread->start(QThread::LowPriority);
}

void ProjectFileIndex::cancel()
{
    if (!m_job)
        return;
    m_job->cancelled = true;
    m_job.reset();
}

ProjectFileIndex::Listing ProjectFileIndex::list(const QString &root,
                                                 const QStringList &excludedFolders, int cap,
                                                 const std::atomic_bool *cancelled)
{
    Listing listing;
    const QDir base(root);
    // Depth-first on a stack, each folder's names sorted by UTF-16 code units,
    // so the order is the same on every run and locale.
    QStringList stack{root};
    while (!stack.isEmpty()) {
        if (cancelled && cancelled->load(std::memory_order_relaxed)) {
            listing.cancelled = true;
            return listing;
        }
        const QString folder = stack.takeLast();
        QFileInfoList children =
            QDir(folder).entryInfoList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot | QDir::Hidden,
                                       QDir::Unsorted);
        std::sort(children.begin(), children.end(), [](const QFileInfo &a, const QFileInfo &b) {
            return a.fileName() < b.fileName();
        });
        QStringList folders;
        for (const QFileInfo &child : std::as_const(children)) {
            const QString name = child.fileName();
            if (name == QLatin1String(".git"))
                continue; // the folder, or the file of a worktree or submodule
            if (child.isDir()) {
                if (!child.isSymLink() && !excludedFolders.contains(name))
                    folders.append(child.filePath());
                continue;
            }
            if (listing.files.size() == cap) {
                listing.capped = true;
                return listing;
            }
            listing.files.append(base.relativeFilePath(child.filePath()));
        }
        // Files of a folder come before its subfolders; the subfolders go in
        // sorted order, so they are pushed in reverse.
        for (auto it = folders.crbegin(); it != folders.crend(); ++it)
            stack.append(*it);
    }
    return listing;
}

QStringList ProjectFileIndex::rank(const QStringList &files, const QString &query,
                                   const QStringList &recent, int limit)
{
    QHash<QString, int> recency;
    // Backwards, so a path listed twice keeps its more recent (lower) index.
    for (int i = recent.size() - 1; i >= 0; --i)
        recency.insert(recent.at(i), i);

    struct Candidate {
        int tier;
        int recent;
        const QString *path;
    };
    QList<Candidate> candidates;
    for (const QString &path : files) {
        const int tier = query.isEmpty() ? 0 : matchTier(path, query);
        if (tier >= 0)
            candidates.append({tier, recency.value(path, INT_MAX), &path});
    }
    const auto better = [](const Candidate &a, const Candidate &b) {
        if (a.tier != b.tier)
            return a.tier < b.tier;
        if (a.recent != b.recent)
            return a.recent < b.recent;
        if (a.path->size() != b.path->size())
            return a.path->size() < b.path->size();
        return *a.path < *b.path;
    };
    const qsizetype count =
        limit < 0 ? candidates.size() : std::min<qsizetype>(limit, candidates.size());
    std::partial_sort(candidates.begin(), candidates.begin() + count, candidates.end(), better);

    QStringList ranked;
    ranked.reserve(count);
    for (qsizetype i = 0; i < count; ++i)
        ranked.append(*candidates.at(i).path);
    return ranked;
}

ProjectFileIndex::Query ProjectFileIndex::parseQuery(const QString &text)
{
    const QString trimmed = text.trimmed();
    const qsizetype colon = trimmed.lastIndexOf(QLatin1Char(':'));
    if (colon < 0)
        return {trimmed, 0};
    const QStringView digits = QStringView(trimmed).mid(colon + 1);
    if (!std::all_of(digits.begin(), digits.end(), [](QChar c) { return c.isDigit() && c.unicode() < 128; }))
        return {trimmed, 0};
    // "name:" while the line is still being typed names no line yet. A number
    // too large for an int counts as no line too.
    bool ok = false;
    const int line = digits.toInt(&ok);
    return {trimmed.left(colon).trimmed(), ok ? line : 0};
}

QStringList ProjectFileIndex::excludedFolders()
{
    static const QStringList defaults{
        QStringLiteral("node_modules"), QStringLiteral("build"),       QStringLiteral("dist"),
        QStringLiteral("target"),       QStringLiteral(".venv"),       QStringLiteral("__pycache__"),
    };
    return folderNames(QSettings().value(kExcludeKey, defaults).toStringList());
}

void ProjectFileIndex::setExcludedFolders(const QStringList &names)
{
    QSettings().setValue(kExcludeKey, folderNames(names)); // empty: nothing is left out
}
