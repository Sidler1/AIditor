#include "GitStatus.h"

#include <QDir>
#include <QFileInfo>
#include <QProcess>

namespace {
// "main...origin/main [ahead 1]", "No commits yet on main" or "HEAD (no branch)".
QString branchName(const QString &header)
{
    if (header == QLatin1String("HEAD (no branch)"))
        return QStringLiteral("HEAD (detached)");
    const QLatin1String unborn("No commits yet on ");
    const QString name = header.startsWith(unborn) ? header.mid(unborn.size()) : header;
    return name.left(name.indexOf(QLatin1String("..."))); // not found: the whole name
}

// git resolves links, but the Explorer shows paths below the folder as it was opened.
QHash<QString, int> asOpened(const QHash<QString, int> &states, const QString &folder)
{
    const QString opened = QDir(folder).absolutePath();
    const QString real = QFileInfo(opened).canonicalFilePath();
    if (real == opened)
        return states;
    QHash<QString, int> result;
    for (auto it = states.cbegin(); it != states.cend(); ++it) {
        if (it.key().startsWith(real + QLatin1Char('/')))
            result.insert(opened + it.key().mid(real.size()), it.value());
    }
    return result;
}
} // namespace

GitStatus::GitStatus(QObject *parent)
    : QObject(parent)
    , m_process(new QProcess(this))
{
    connect(m_process, &QProcess::finished, this,
            [this](int code, QProcess::ExitStatus) { handleFinished(code); });
}

void GitStatus::refresh(const QString &folder)
{
    m_folder = folder;
    if (m_process->state() != QProcess::NotRunning) {
        m_pending = true; // coalesce: re-run once the in-flight query finishes
        return;
    }
    start();
}

void GitStatus::start()
{
    m_pending = false;
    if (m_folder.isEmpty())
        return;
    m_queried = m_folder;
    m_repoRoot.clear();
    runGit({QStringLiteral("rev-parse"), QStringLiteral("--show-toplevel")});
}

void GitStatus::runGit(const QStringList &command)
{
    m_process->setProgram(QStringLiteral("git"));
    // Neutralize repo-controlled config that lets `git status` execute arbitrary
    // commands from an untrusted .git/config: core.fsmonitor and any hooks. The
    // -c flags override repo-local config, so a hostile project opened in the
    // editor cannot achieve code execution via the host git invocation.
    m_process->setArguments(QStringList{QStringLiteral("-c"), QStringLiteral("core.fsmonitor="),
                                        QStringLiteral("-c"),
                                        QStringLiteral("core.hooksPath=/dev/null"),
                                        QStringLiteral("--no-optional-locks"),
                                        QStringLiteral("-C"), m_queried}
                            + command);
    m_process->start();
}

void GitStatus::handleFinished(int exitCode)
{
    const QByteArray output = m_process->readAllStandardOutput();
    if (exitCode == 0 && m_repoRoot.isEmpty() && !output.isEmpty()) {
        m_repoRoot = QString::fromUtf8(output.chopped(1)); // without the line break
        runGit({QStringLiteral("status"), QStringLiteral("--porcelain=v1"), QStringLiteral("-z"),
                QStringLiteral("--branch")});
        return;
    }
    Result result;
    if (exitCode == 0)
        result = parse(output, m_repoRoot);
    emit updated(result.branch, asOpened(result.states, m_queried));
    if (m_pending)
        start(); // a refresh arrived while we were running
}

GitStatus::Result GitStatus::parse(const QByteArray &output, const QString &repoRoot)
{
    Result result;
    const QDir root(repoRoot);
    const QList<QByteArray> fields = output.split('\0');
    for (qsizetype i = 0; i < fields.size(); ++i) {
        const QString field = QString::fromUtf8(fields.at(i));
        if (field.isEmpty())
            continue;
        // "XY <path>"; XY is the two-column status code, "##" the branch.
        const QString code = field.left(2);
        const QString value = field.mid(3);
        if (code == QLatin1String("##")) {
            result.branch = branchName(value);
            continue;
        }
        State state = Modified;
        if (code == QLatin1String("??"))
            state = Untracked;
        else if (code.contains(QLatin1Char('A')))
            state = Added;
        result.states.insert(root.absoluteFilePath(value), state);
        // The old path of a rename or copy follows. It is gone or unchanged: no state.
        if (code.contains(QLatin1Char('R')) || code.contains(QLatin1Char('C')))
            ++i;
    }
    return result;
}
