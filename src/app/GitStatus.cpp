#include "GitStatus.h"

#include <QDir>
#include <QProcess>

GitStatus::GitStatus(QObject *parent)
    : QObject(parent)
    , m_process(new QProcess(this))
{
    connect(m_process, &QProcess::finished, this,
            [this](int code, QProcess::ExitStatus) { handleFinished(code); });
}

void GitStatus::refresh(const QString &repoRoot)
{
    m_root = repoRoot;
    if (m_process->state() != QProcess::NotRunning) {
        m_pending = true; // coalesce: re-run once the in-flight query finishes
        return;
    }
    start();
}

void GitStatus::start()
{
    m_pending = false;
    if (m_root.isEmpty())
        return;
    m_process->setProgram(QStringLiteral("git"));
    // Neutralize repo-controlled config that lets `git status` execute arbitrary
    // commands from an untrusted .git/config: core.fsmonitor and any hooks. The
    // -c flags override repo-local config, so a hostile project opened in the
    // editor cannot achieve code execution via the host git invocation.
    m_process->setArguments({QStringLiteral("-c"), QStringLiteral("core.fsmonitor="),
                             QStringLiteral("-c"), QStringLiteral("core.hooksPath=/dev/null"),
                             QStringLiteral("--no-optional-locks"), QStringLiteral("-C"), m_root,
                             QStringLiteral("status"), QStringLiteral("--porcelain"),
                             QStringLiteral("--branch")});
    m_process->start();
}

void GitStatus::handleFinished(int exitCode)
{
    QString branch;
    QHash<QString, int> states;
    if (exitCode == 0) {
        const QDir root(m_root);
        const QList<QByteArray> lines = m_process->readAllStandardOutput().split('\n');
        for (const QByteArray &raw : lines) {
            const QString line = QString::fromUtf8(raw);
            if (line.isEmpty())
                continue;
            if (line.startsWith(QStringLiteral("## "))) {
                // "## main...origin/main [ahead 1]" or "## HEAD (no branch)".
                QString rest = line.mid(3);
                const int dots = rest.indexOf(QStringLiteral("..."));
                if (dots >= 0)
                    rest = rest.left(dots);
                else if (const int sp = rest.indexOf(QLatin1Char(' ')); sp >= 0)
                    rest = rest.left(sp);
                branch = rest;
                continue;
            }
            // "XY <path>"; XY is the two-column status code.
            const QString code = line.left(2);
            const QString path = line.mid(3);
            const QString abs = root.absoluteFilePath(path);
            if (code == QStringLiteral("??"))
                states.insert(abs, GitStatus::Untracked);
            else if (code.contains(QLatin1Char('A')))
                states.insert(abs, GitStatus::Added);
            else
                states.insert(abs, GitStatus::Modified);
        }
    }
    emit updated(branch, states);
    if (m_pending)
        start(); // a refresh arrived while we were running
}
