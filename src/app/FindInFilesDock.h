#pragma once

#include <QAtomicInteger>
#include <QDockWidget>
#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>

class QCheckBox;
class QLineEdit;
class QLabel;
class QThread;
class QTimer;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

// One matching line in a file, with all hits on it.
struct FileMatch {
    int line;       // 1-based
    int column;     // 1-based, of the first hit on the line
    QString text;   // the full line text (trimmed for display)
    QList<int> hits = {}; // 1-based columns of every hit, in the untrimmed line
    int length = 0;       // length of each hit
    int indent = 0;       // characters trimmed from the start of the line
};
Q_DECLARE_METATYPE(FileMatch)

// Walks the project tree off the UI thread and reports matches per file. A new
// search supersedes any in-flight one (generation counter); cancellable.
// Folders named .git or in excludedFolders are never entered. A file whose
// absolute path is a key of unsaved is searched in that text, not on disk.
class SearchWorker : public QObject
{
    Q_OBJECT

public:
    void cancel(); // makes the running search return early

public slots:
    void search(const QString &root, const QString &query, bool caseSensitive,
                quint64 generation, const QStringList &excludedFolders = {},
                const QHash<QString, QString> &unsaved = {});

signals:
    void fileMatched(quint64 generation, const QString &path, const QList<FileMatch> &matches);
    // matchCount counts every hit, also several on one line. excluded: the
    // sorted names of the folders left out. foldersEntered counts the
    // folders read, the root included.
    void finished(quint64 generation, int fileCount, int matchCount, bool truncated,
                  const QStringList &excluded, int foldersEntered);

private:
    QAtomicInteger<quint64> m_current = 0; // newest requested generation
};

// "Find in Files" panel (Ctrl+Shift+F): a query field + a results tree grouped
// by file, one row per line with its hits marked; activating a row opens the
// file and selects the first hit.
class FindInFilesDock : public QDockWidget
{
    Q_OBJECT

public:
    // Item data of a result row.
    enum Role {
        PathRole = Qt::UserRole,
        LineRole,   // 1-based
        ColumnRole, // 1-based, of the first hit
        LengthRole,
        MarksRole, // QVariantList of QPoint(start, length) in the row text
    };

    explicit FindInFilesDock(QWidget *parent = nullptr);
    ~FindInFilesDock() override;

    void setProjectRoot(const QString &root);
    void focusInput(); // called when the dock is shown via the shortcut

    // Asked once when a search starts: the texts of modified tabs by
    // absolute path. They are searched instead of the files on disk.
    using TextsProvider = std::function<QHash<QString, QString>()>;
    void setUnsavedTexts(TextsProvider provider) { m_unsavedTexts = std::move(provider); }

    // Folder names the search leaves out unless "Include excluded folders" is
    // checked (setting search/excludeFolders, with defaults). The same list
    // as ProjectFileIndex::excludedFolders(), which keeps it.
    static QStringList excludedFolders();
    static void setExcludedFolders(const QStringList &names);

signals:
    // line and column are 1-based; length 0 selects nothing.
    void openLocation(const QString &path, int line, int column, int length = 0);

private:
    void startSearch();
    void onFileMatched(quint64 generation, const QString &path, const QList<FileMatch> &matches);
    void onFinished(quint64 generation, int fileCount, int matchCount, bool truncated,
                    const QStringList &excluded);

    QString m_root;
    TextsProvider m_unsavedTexts;
    quint64 m_generation = 0;
    QTimer *m_debounce;
    QLineEdit *m_query;
    QToolButton *m_caseButton;
    QCheckBox *m_includeExcluded;
    QLabel *m_summary;
    QTreeWidget *m_results;
    QThread *m_thread;
    SearchWorker *m_worker;
};
