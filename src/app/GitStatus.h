#pragma once

#include <QHash>
#include <QObject>
#include <QString>

class QProcess;

// Runs `git status` for a project root asynchronously (never blocks the UI) and
// reports the current branch plus per-file states. Read-only: it only queries.
class GitStatus : public QObject
{
    Q_OBJECT

public:
    enum State { Modified, Added, Untracked };

    explicit GitStatus(QObject *parent = nullptr);

    // Query the repo at repoRoot. Coalesces rapid calls (e.g. save bursts):
    // a refresh requested while one is running re-runs once on completion.
    void refresh(const QString &repoRoot);

signals:
    // branch is empty when repoRoot is not a git work tree. Absolute paths.
    void updated(const QString &branch, const QHash<QString, int> &fileStates);

private:
    void start();
    void handleFinished(int exitCode);

    QProcess *m_process;
    QString m_root;
    bool m_pending = false;
};
