#pragma once

#include <QAtomicInteger>
#include <QDockWidget>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

class QCheckBox;
class QLineEdit;
class QLabel;
class QThread;
class QTimer;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

// One matching line in a file.
struct FileMatch {
    int line;       // 1-based
    int column;     // 1-based, of the first hit on the line
    QString text;   // the full line text (trimmed for display)
};
Q_DECLARE_METATYPE(FileMatch)

// Walks the project tree off the UI thread and reports matches per file. A new
// search supersedes any in-flight one (generation counter); cancellable.
// Folders named .git or in excludedFolders are never entered.
class SearchWorker : public QObject
{
    Q_OBJECT

public:
    void cancel(); // makes the running search return early

public slots:
    void search(const QString &root, const QString &query, bool caseSensitive,
                quint64 generation, const QStringList &excludedFolders = {});

signals:
    void fileMatched(quint64 generation, const QString &path, const QList<FileMatch> &matches);
    // excluded: the sorted names of the folders left out. foldersEntered
    // counts the folders read, the root included.
    void finished(quint64 generation, int fileCount, int matchCount, bool truncated,
                  const QStringList &excluded, int foldersEntered);

private:
    QAtomicInteger<quint64> m_current = 0; // newest requested generation
};

// "Find in Files" panel (Ctrl+Shift+F): a query field + a results tree grouped
// by file; activating a result opens the file at that line/column.
class FindInFilesDock : public QDockWidget
{
    Q_OBJECT

public:
    explicit FindInFilesDock(QWidget *parent = nullptr);
    ~FindInFilesDock() override;

    void setProjectRoot(const QString &root);
    void focusInput(); // called when the dock is shown via the shortcut

    // Folder names the search leaves out unless "Include excluded folders" is
    // checked (setting search/excludeFolders, with defaults). The same list
    // as ProjectFileIndex::excludedFolders(), which keeps it.
    static QStringList excludedFolders();
    static void setExcludedFolders(const QStringList &names);

signals:
    void openLocation(const QString &path, int line, int column);

private:
    void startSearch();
    void onFileMatched(quint64 generation, const QString &path, const QList<FileMatch> &matches);
    void onFinished(quint64 generation, int fileCount, int matchCount, bool truncated,
                    const QStringList &excluded);

    QString m_root;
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
