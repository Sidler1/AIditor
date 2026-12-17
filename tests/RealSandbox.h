#pragma once

#include <QProcess>
#include <QtTest>

// Why bwrap cannot create a sandbox here. Empty if it can.
inline QString sandboxProblem()
{
    QProcess probe;
    probe.start("bwrap", {"--unshare-all", "--ro-bind", "/", "/", "true"});
    if (!probe.waitForFinished())
        return "bubblewrap does not run here: " + probe.errorString();
    if (probe.exitStatus() != QProcess::NormalExit || probe.exitCode() != 0)
        return "bubblewrap may not create a sandbox here: " +
               QString::fromLocal8Bit(probe.readAllStandardError()).trimmed();
    return {};
}

// Skips the test function if there is no real sandbox. With AIDITOR_REQUIRE_SANDBOX,
// as in CI, it fails instead. A macro, because it must leave the test function.
#define NEEDS_REAL_SANDBOX()                                                                       \
    do {                                                                                           \
        const QString problem = sandboxProblem();                                                  \
        if (problem.isEmpty())                                                                     \
            break;                                                                                 \
        if (!qEnvironmentVariableIsEmpty("AIDITOR_REQUIRE_SANDBOX"))                               \
            QFAIL(qPrintable(problem));                                                            \
        QSKIP(qPrintable(problem));                                                                \
    } while (false)
