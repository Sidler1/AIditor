#pragma once

#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>

class QProcess;

// Runs `git status` for the opened folder asynchronously (never blocks the UI) and
// reports the current branch plus per-file states. Read-only: it only queries.
class GitStatus : public QObject
{
    Q_OBJECT

public:
    enum State { Modified, Added, Untracked };

    struct Result {
        QString branch; // "HEAD (detached)" without a branch
        QHash<QString, int> states; // absolute path -> State
    };

    explicit GitStatus(QObject *parent = nullptr);

    // Query the repo that contains folder. Coalesces rapid calls (e.g. save bursts):
    // a refresh requested while one is running re-runs once on completion.
    void refresh(const QString &folder);

    // Reads the output of `git status --porcelain=v1 -z --branch`. Its paths are
    // relative to repoRoot, also when git ran in a subfolder.
    static Result parse(const QByteArray &output, const QString &repoRoot);

signals:
    // branch is empty when folder is not in a git work tree. Absolute paths.
    void updated(const QString &branch, const QHash<QString, int> &fileStates);

private:
    void start();
    void runGit(const QStringList &command);
    void handleFinished(int exitCode);

    QProcess *m_process;
    QString m_folder;
    QString m_queried;  // folder of the running query
    QString m_repoRoot; // empty until git has named it
    bool m_pending = false;
};
