// Tests for PluginProcess: newline-delimited JSON-RPC with a real child
// process, the scriptable plugin in fixtures/echo_plugin.py.
#include <QtTest>

#include <QElapsedTimer>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTimer>

#include <algorithm>
#include <memory>
#include <numeric>

#include <signal.h>

#include "plugins/PluginProcess.h"

namespace {

constexpr int kLineLimit = 64 * 1024;
constexpr int kNumbers = 50; // fit into PIPE_BUF, so they arrive together
constexpr int kKillAfterMs = 200;

struct Reply {
    QString request;
    QJsonValue result;
    QJsonObject error;
};

PluginManifest echoManifest()
{
    PluginManifest m;
    m.id = QStringLiteral("echo");
    m.name = QStringLiteral("Echo");
    m.directory = QStringLiteral(FIXTURES_DIR);
    m.command = {QStringLiteral(PYTHON3_EXECUTABLE), QStringLiteral("echo_plugin.py")};
    return m;
}

// Logs every reply in arrival order under the name of the request it was given
// to. The log must outlive the process: its destructor fails open requests.
PluginProcess::ResponseHandler logTo(QList<Reply> &log, const QString &request)
{
    return [&log, request](const QJsonValue &result, const QJsonObject &error) {
        log.append({request, result, error});
    };
}

bool startAndWait(PluginProcess &plugin)
{
    QSignalSpy started(&plugin, &PluginProcess::started);
    plugin.start();
    return !started.isEmpty() || started.wait();
}

// Sends a request and waits until the plugin has done it.
bool ask(PluginProcess &plugin, const QString &method, const QJsonObject &params = {})
{
    const auto done = std::make_shared<bool>(false);
    plugin.sendRequest(method, params, [done](const QJsonValue &, const QJsonObject &error) {
        *done = error.isEmpty();
    });
    return QTest::qWaitFor([&done] { return *done; });
}

void sendLongLines(PluginProcess &plugin, int bytes, int count)
{
    plugin.sendNotification(QStringLiteral("longLines"),
                            {{QStringLiteral("bytes"), bytes}, {QStringLiteral("count"), count}});
}

void sendNumbers(PluginProcess &plugin)
{
    plugin.sendNotification(QStringLiteral("numbers"), {{QStringLiteral("count"), kNumbers}});
}

QList<int> allNumbers()
{
    QList<int> numbers(kNumbers);
    std::iota(numbers.begin(), numbers.end(), 0);
    return numbers;
}

// Takes the number out of a notification and 1 ms of work, as a slow receiver does.
int handleNumber(const QJsonObject &params)
{
    QElapsedTimer work;
    work.start();
    while (work.nsecsElapsed() < 1000000) {
    }
    return params.value(QStringLiteral("value")).toInt();
}

QStringList methods(const QSignalSpy &notifications)
{
    QStringList names;
    for (const QList<QVariant> &arguments : notifications)
        names.append(arguments.at(0).toString());
    return names;
}

} // namespace

class TstPluginProcess : public QObject {
    Q_OBJECT

private slots:
    void responsesMatchRequestsById();
    void threeOpenRequestsThenMoreRequests();
    void errorResponseReachesItsRequest();
    void responseWithUnknownIdIsIgnored();
    void notificationsBothWays();
    void notificationArrivesBeforeTheResponse();
    void pluginRequestIsNotANotification();
    void pendingRequestsFailOnExit_data();
    void pendingRequestsFailOnExit();
    void requestThatEndsThePluginFailsToo();
    void failedStartReportsStopped();
    void partialLineIsBuffered();
    void lineInManyPiecesKeepsTheStreamInSync();
    void lineLimit_data();
    void lineLimit();
    void oversizedLineKeepsTheBufferBounded();
    void oversizedLinesInARowStopThePlugin();
    void validLineForgivesOversizedLines();
    void eventLoopRunsBetweenManyLines();
    void waitingLinesAreHandledBeforeStopped_data();
    void waitingLinesAreHandledBeforeStopped();
    void stopDoesNotBlockAndKillsLater();
    void stopWithoutProcessDoesNothing();
    void startIsRefusedWhileStopping();
    void destructorLetsThePluginCleanUp();
    void destructorKillsAPluginThatIgnoresStop();
};

void TstPluginProcess::responsesMatchRequestsById()
{
    QList<Reply> log;
    PluginProcess plugin(echoManifest());
    QVERIFY(startAndWait(plugin));

    const QJsonObject first{{QStringLiteral("value"), QStringLiteral("one")}};
    const QJsonObject second{{QStringLiteral("value"), QStringLiteral("two")}};
    const qint64 firstId =
        plugin.sendRequest(QStringLiteral("defer"), first, logTo(log, QStringLiteral("first")));
    const qint64 secondId =
        plugin.sendRequest(QStringLiteral("defer"), second, logTo(log, QStringLiteral("second")));
    QVERIFY(firstId != secondId);
    plugin.sendNotification(QStringLiteral("flush"), {});

    // The plugin answers in reverse order; each handler still gets its own result.
    QTRY_COMPARE(log.size(), 2);
    QCOMPARE(log.at(0).request, QStringLiteral("second"));
    QCOMPARE(log.at(0).result.toObject(), second);
    QVERIFY(log.at(0).error.isEmpty());
    QCOMPARE(log.at(1).request, QStringLiteral("first"));
    QCOMPARE(log.at(1).result.toObject(), first);
    QVERIFY(log.at(1).error.isEmpty());
}

void TstPluginProcess::threeOpenRequestsThenMoreRequests()
{
    QList<Reply> log;
    PluginProcess plugin(echoManifest());
    QVERIFY(startAndWait(plugin));

    QSet<qint64> ids;
    for (int i = 0; i < 3; ++i) {
        const QString tag = QStringLiteral("req%1").arg(i);
        ids.insert(plugin.sendRequest(QStringLiteral("defer"), {{QStringLiteral("tag"), tag}},
                                      logTo(log, tag)));
    }
    QCOMPARE(ids.size(), 3);
    plugin.sendNotification(QStringLiteral("flush"), {});

    QTRY_COMPARE(log.size(), 3);
    for (const Reply &reply : std::as_const(log)) {
        QVERIFY(reply.error.isEmpty());
        QCOMPARE(reply.result.toObject().value(QStringLiteral("tag")).toString(), reply.request);
    }
    log.clear();

    // A plain request afterwards still works and carries the params back.
    const QJsonObject params{{QStringLiteral("x"), 42}};
    plugin.sendRequest(QStringLiteral("echo"), params, logTo(log, QStringLiteral("echo")));
    QTRY_COMPARE(log.size(), 1);
    QVERIFY(log.at(0).error.isEmpty());
    QCOMPARE(log.at(0).result.toObject(), params);

    // Unknown methods come back as an error object, not as a result.
    plugin.sendRequest(QStringLiteral("nope"), {}, logTo(log, QStringLiteral("nope")));
    QTRY_COMPARE(log.size(), 2);
    QCOMPARE(log.at(1).request, QStringLiteral("nope"));
    QCOMPARE(log.at(1).error.value(QStringLiteral("code")).toInt(), -32601);
}

void TstPluginProcess::errorResponseReachesItsRequest()
{
    QList<Reply> log;
    PluginProcess plugin(echoManifest());
    QVERIFY(startAndWait(plugin));

    plugin.sendRequest(QStringLiteral("fail"), {}, logTo(log, QStringLiteral("fail")));

    QTRY_COMPARE(log.size(), 1);
    QCOMPARE(log.at(0).error.value(QStringLiteral("code")).toInt(), -32001);
    QCOMPARE(log.at(0).error.value(QStringLiteral("message")).toString(),
             QStringLiteral("refused"));
}

void TstPluginProcess::responseWithUnknownIdIsIgnored()
{
    QList<Reply> log;
    PluginProcess plugin(echoManifest());
    QVERIFY(startAndWait(plugin));

    const QJsonObject params{{QStringLiteral("value"), 7}};
    plugin.sendRequest(QStringLiteral("defer"), params, logTo(log, QStringLiteral("open")));
    plugin.sendNotification(QStringLiteral("strayResponse"), {});
    plugin.sendNotification(QStringLiteral("flush"), {});

    // The stray response arrives first and must not complete the open request.
    QTRY_COMPARE(log.size(), 1);
    QCOMPARE(log.at(0).result.toObject(), params);
}

void TstPluginProcess::notificationsBothWays()
{
    PluginProcess plugin(echoManifest());
    QSignalSpy notifications(&plugin, &PluginProcess::notificationReceived);
    QSignalSpy requests(&plugin, &PluginProcess::requestReceived);
    QVERIFY(startAndWait(plugin));

    const QJsonObject params{{QStringLiteral("state"), QStringLiteral("idle")}};
    plugin.sendNotification(QStringLiteral("announce"), params);

    QTRY_COMPARE(notifications.size(), 1);
    QCOMPARE(notifications.at(0).at(0).toString(), QStringLiteral("announced"));
    QCOMPARE(notifications.at(0).at(1).toJsonObject(), params);
    QCOMPARE(requests.size(), 0);
}

void TstPluginProcess::notificationArrivesBeforeTheResponse()
{
    QList<Reply> log;
    PluginProcess plugin(echoManifest());
    QSignalSpy notifications(&plugin, &PluginProcess::notificationReceived);
    QVERIFY(startAndWait(plugin));

    const QJsonObject params{{QStringLiteral("percent"), 50},
                             {QStringLiteral("label"), QStringLiteral("half")}};
    qsizetype notificationsAtReply = -1;
    plugin.sendRequest(QStringLiteral("notify"),
                       {{QStringLiteral("method"), QStringLiteral("progress")},
                        {QStringLiteral("params"), params}},
                       [&](const QJsonValue &result, const QJsonObject &error) {
                           notificationsAtReply = notifications.size();
                           log.append({QStringLiteral("notify"), result, error});
                       });

    QTRY_COMPARE(log.size(), 1);
    QVERIFY(log.at(0).error.isEmpty());
    QCOMPARE(log.at(0).result.toString(), QStringLiteral("ok"));
    QCOMPARE(notificationsAtReply, 1);
    QCOMPARE(notifications.size(), 1);
    QCOMPARE(notifications.at(0).at(0).toString(), QStringLiteral("progress"));
    QCOMPARE(notifications.at(0).at(1).toJsonObject(), params);
}

void TstPluginProcess::pluginRequestIsNotANotification()
{
    PluginProcess plugin(echoManifest());
    QSignalSpy notifications(&plugin, &PluginProcess::notificationReceived);
    QSignalSpy requests(&plugin, &PluginProcess::requestReceived);
    QVERIFY(startAndWait(plugin));

    plugin.sendNotification(QStringLiteral("askHost"), {});
    QTRY_COMPARE(requests.size(), 1);
    QCOMPARE(notifications.size(), 0);
    const QJsonObject request = requests.at(0).at(0).toJsonObject();
    QCOMPARE(request.value(QStringLiteral("method")).toString(), QStringLiteral("host.question"));

    plugin.respond(request.value(QStringLiteral("id")), QStringLiteral("yes"));
    QTRY_COMPARE(notifications.size(), 1);
    QCOMPARE(notifications.at(0).at(0).toString(), QStringLiteral("answered"));
    const QJsonObject answer = notifications.at(0).at(1).toJsonObject();
    QCOMPARE(answer.value(QStringLiteral("id")).toString(), QStringLiteral("q-1"));
    QCOMPARE(answer.value(QStringLiteral("result")).toString(), QStringLiteral("yes"));
}

void TstPluginProcess::pendingRequestsFailOnExit_data()
{
    QTest::addColumn<QString>("ending");

    QTest::newRow("normal exit") << QStringLiteral("exit");
    QTest::newRow("crash") << QStringLiteral("crash");
}

void TstPluginProcess::pendingRequestsFailOnExit()
{
    QFETCH(QString, ending);
    QList<Reply> log;
    PluginProcess plugin(echoManifest());
    QSignalSpy stopped(&plugin, &PluginProcess::stopped);
    QVERIFY(startAndWait(plugin));

    plugin.sendRequest(QStringLiteral("echo"), {}, logTo(log, QStringLiteral("answered")));
    QTRY_COMPARE(log.size(), 1);
    log.clear();

    plugin.sendRequest(QStringLiteral("defer"), {}, logTo(log, QStringLiteral("a")));
    plugin.sendRequest(QStringLiteral("defer"), {}, logTo(log, QStringLiteral("b")));
    plugin.sendNotification(ending, {});

    QTRY_COMPARE(stopped.size(), 1);
    QVERIFY(!plugin.isRunning());
    // Both open requests fail exactly once; the answered one is not called again.
    QCOMPARE(log.size(), 2);
    QStringList failed;
    for (const Reply &reply : std::as_const(log)) {
        failed.append(reply.request);
        QVERIFY(reply.result.isNull());
        QCOMPARE(reply.error.value(QStringLiteral("code")).toInt(), -32099);
        QVERIFY(!reply.error.value(QStringLiteral("message")).toString().isEmpty());
    }
    failed.sort();
    QCOMPARE(failed, QStringList({QStringLiteral("a"), QStringLiteral("b")}));
}

void TstPluginProcess::requestThatEndsThePluginFailsToo()
{
    QList<Reply> log;
    PluginProcess plugin(echoManifest());
    QSignalSpy stopped(&plugin, &PluginProcess::stopped);
    QVERIFY(startAndWait(plugin));

    plugin.sendRequest(QStringLiteral("defer"), {}, logTo(log, QStringLiteral("a")));
    plugin.sendRequest(QStringLiteral("defer"), {}, logTo(log, QStringLiteral("b")));
    plugin.sendRequest(QStringLiteral("exit"), {}, logTo(log, QStringLiteral("exit")));
    QCOMPARE(log.size(), 0);

    QTRY_COMPARE(stopped.size(), 1);
    QVERIFY(!plugin.isRunning());
    QCOMPARE(log.size(), 3);
    for (const Reply &reply : std::as_const(log)) {
        QVERIFY(reply.result.isNull());
        QCOMPARE(reply.error.value(QStringLiteral("code")).toInt(), -32099);
        QVERIFY(!reply.error.value(QStringLiteral("message")).toString().isEmpty());
    }
}

void TstPluginProcess::failedStartReportsStopped()
{
    PluginManifest manifest = echoManifest();
    manifest.command = {QStringLiteral(FIXTURES_DIR "/does-not-exist")};
    PluginProcess plugin(manifest);
    QSignalSpy stopped(&plugin, &PluginProcess::stopped);

    plugin.start();

    QTRY_COMPARE(stopped.size(), 1);
    QVERIFY(!plugin.isRunning());
}

void TstPluginProcess::partialLineIsBuffered()
{
    QList<Reply> log;
    PluginProcess plugin(echoManifest());
    QSignalSpy notifications(&plugin, &PluginProcess::notificationReceived);
    QVERIFY(startAndWait(plugin));

    const QJsonObject params{{QStringLiteral("text"), QStringLiteral("grün")}};
    plugin.sendRequest(QStringLiteral("defer"), params, logTo(log, QStringLiteral("split")));
    plugin.sendNotification(QStringLiteral("splitStart"), {});

    // The marker shares a write with the start of the response, so the
    // fragment has been read by now and must wait for the rest of its line.
    QTRY_COMPARE(notifications.size(), 1);
    QCOMPARE(notifications.at(0).at(0).toString(), QStringLiteral("marker"));
    QCOMPARE(log.size(), 0);

    plugin.sendNotification(QStringLiteral("splitEnd"), {});
    QTRY_COMPARE(log.size(), 1);
    QCOMPARE(log.at(0).result.toObject(), params);
    QVERIFY(log.at(0).error.isEmpty());
}

void TstPluginProcess::lineInManyPiecesKeepsTheStreamInSync()
{
    // A torn line would be parsed as invalid JSON and logged as a warning.
    QTest::failOnWarning(QRegularExpression(QStringLiteral("invalid JSON-RPC line")));

    QList<Reply> log;
    PluginProcess plugin(echoManifest());
    QVERIFY(startAndWait(plugin));

    // Seven pieces cut through the JSON text and through multi-byte characters.
    const QString text = QStringLiteral("héllo wörld ✓ ").repeated(6);
    plugin.sendRequest(QStringLiteral("chunked"),
                       {{QStringLiteral("text"), text}, {QStringLiteral("chunks"), 7}},
                       logTo(log, QStringLiteral("chunked")));
    QTRY_COMPARE(log.size(), 1);
    QVERIFY(log.at(0).error.isEmpty());
    QCOMPARE(log.at(0).result.toObject().value(QStringLiteral("text")).toString(), text);

    // The next message is parsed normally.
    const QJsonObject params{{QStringLiteral("after"), true}};
    plugin.sendRequest(QStringLiteral("echo"), params, logTo(log, QStringLiteral("echo")));
    QTRY_COMPARE(log.size(), 2);
    QVERIFY(log.at(1).error.isEmpty());
    QCOMPARE(log.at(1).result.toObject(), params);
}

void TstPluginProcess::lineLimit_data()
{
    QTest::addColumn<int>("bytes");
    QTest::addColumn<QStringList>("received");

    const QString longLine = QStringLiteral("long");
    const QString marker = QStringLiteral("marker");
    QTest::newRow("at the limit") << kLineLimit << QStringList{longLine, marker};
    QTest::newRow("one byte over") << kLineLimit + 1 << QStringList{marker};
    QTest::newRow("twice the limit") << 2 * kLineLimit << QStringList{marker};
}

void TstPluginProcess::lineLimit()
{
    QFETCH(int, bytes);
    QFETCH(QStringList, received);
    PluginProcess plugin(echoManifest());
    QCOMPARE(plugin.m_maxLineLength, 16 * 1024 * 1024);
    plugin.m_maxLineLength = kLineLimit;
    QSignalSpy notifications(&plugin, &PluginProcess::notificationReceived);
    QVERIFY(startAndWait(plugin));

    sendLongLines(plugin, bytes, 1);

    // The marker comes last, in the same write as the end of the long line.
    QTRY_VERIFY(methods(notifications).contains(QStringLiteral("marker")));
    QCOMPARE(methods(notifications), received);
    QVERIFY(plugin.isRunning());
}

void TstPluginProcess::oversizedLineKeepsTheBufferBounded()
{
    QList<Reply> log;
    PluginProcess plugin(echoManifest());
    plugin.m_maxLineLength = kLineLimit;
    QSignalSpy notifications(&plugin, &PluginProcess::notificationReceived);
    qsizetype reads = 0;
    qsizetype largest = 0;
    connect(&plugin.m_process, &QProcess::readyReadStandardOutput, this, [&] {
        ++reads;
        largest = qMax(largest, plugin.m_buffer.size() + plugin.m_process.bytesAvailable());
    });
    QVERIFY(startAndWait(plugin));

    // Far more than a pipe holds, so the line arrives in many reads.
    QTest::ignoreMessage(QtWarningMsg, "[plugin echo] dropped a line of more than 65536 bytes");
    sendLongLines(plugin, 32 * kLineLimit, 1);
    const QJsonObject params{{QStringLiteral("after"), true}};
    plugin.sendRequest(QStringLiteral("echo"), params, logTo(log, QStringLiteral("echo")));

    QTRY_COMPARE(log.size(), 1);
    QVERIFY(reads > 2);
    QVERIFY2(largest <= kLineLimit, qPrintable(QStringLiteral("%1 bytes").arg(largest)));
    QCOMPARE(log.at(0).result.toObject(), params);
    QCOMPARE(methods(notifications), QStringList{QStringLiteral("marker")});
}

void TstPluginProcess::oversizedLinesInARowStopThePlugin()
{
    QList<Reply> log;
    PluginProcess plugin(echoManifest());
    plugin.m_maxLineLength = kLineLimit;
    QSignalSpy notifications(&plugin, &PluginProcess::notificationReceived);
    QSignalSpy stopped(&plugin, &PluginProcess::stopped);
    QVERIFY(startAndWait(plugin));

    plugin.sendRequest(QStringLiteral("defer"), {}, logTo(log, QStringLiteral("open")));
    QTest::ignoreMessage(QtWarningMsg, "[plugin echo] stopped after 3 oversized lines in a row");
    sendLongLines(plugin, 2 * kLineLimit, 3);

    QTRY_COMPARE(stopped.size(), 1);
    QVERIFY(!plugin.isRunning());
    QCOMPARE(notifications.size(), 0);
    QCOMPARE(log.size(), 1);
    QCOMPARE(log.at(0).error.value(QStringLiteral("code")).toInt(), -32099);

    // A new start begins with a clean state.
    QVERIFY(startAndWait(plugin));
    sendLongLines(plugin, 2 * kLineLimit, 2);
    QTRY_COMPARE(methods(notifications), QStringList{QStringLiteral("marker")});
    QVERIFY(plugin.isRunning());
}

void TstPluginProcess::validLineForgivesOversizedLines()
{
    PluginProcess plugin(echoManifest());
    plugin.m_maxLineLength = kLineLimit;
    QSignalSpy notifications(&plugin, &PluginProcess::notificationReceived);
    QVERIFY(startAndWait(plugin));

    // Four in all, but a valid marker follows each pair.
    sendLongLines(plugin, 2 * kLineLimit, 2);
    sendLongLines(plugin, 2 * kLineLimit, 2);

    const QString marker = QStringLiteral("marker");
    QTRY_COMPARE(methods(notifications), QStringList({marker, marker}));
    QVERIFY(plugin.isRunning());
}

void TstPluginProcess::eventLoopRunsBetweenManyLines()
{
    PluginProcess plugin(echoManifest());
    QList<int> received;
    int inARow = 0;
    int mostInARow = 0;
    QTimer eventLoop; // fires each time the event loop runs
    connect(&eventLoop, &QTimer::timeout, this, [&inARow] { inARow = 0; });
    connect(&plugin, &PluginProcess::notificationReceived, this,
            [&](const QString &, const QJsonObject &params) {
                received << handleNumber(params);
                mostInARow = std::max(mostInARow, ++inARow);
                if (received.size() == kNumbers)
                    eventLoop.stop();
            });
    QVERIFY(startAndWait(plugin));
    eventLoop.start(0);

    sendNumbers(plugin);

    QTRY_COMPARE(received.size(), kNumbers);
    QCOMPARE(received, allNumbers());
    // 5 ms are at most 5 lines. Two such slices can follow each other before the timer fires.
    QVERIFY2(mostInARow <= 10, qPrintable(QStringLiteral("%1 lines in a row").arg(mostInARow)));
}

void TstPluginProcess::waitingLinesAreHandledBeforeStopped_data()
{
    QTest::addColumn<QString>("ending");

    QTest::newRow("plugin exits") << QStringLiteral("exit");
    QTest::newRow("plugin crashes") << QStringLiteral("crash");
    QTest::newRow("stop between two slices") << QStringLiteral("stop");
    QTest::newRow("stop in a handler") << QStringLiteral("stopInHandler");
}

void TstPluginProcess::waitingLinesAreHandledBeforeStopped()
{
    QFETCH(QString, ending);
    PluginProcess plugin(echoManifest());
    QList<int> received;
    QList<int> receivedAtStop;
    QSignalSpy stopped(&plugin, &PluginProcess::stopped);
    connect(&plugin, &PluginProcess::stopped, this, [&] { receivedAtStop = received; });
    connect(&plugin, &PluginProcess::notificationReceived, this,
            [&](const QString &, const QJsonObject &params) {
                received << handleNumber(params);
                if (received.size() > 1)
                    return;
                if (ending == QLatin1String("stop"))
                    QTimer::singleShot(0, &plugin, &PluginProcess::stop);
                else if (ending == QLatin1String("stopInHandler"))
                    plugin.stop();
            });
    QVERIFY(startAndWait(plugin));

    sendNumbers(plugin);
    plugin.sendNotification(ending, {}); // the plugin ignores what it does not know

    QTRY_COMPARE(stopped.size(), 1);
    QCOMPARE(receivedAtStop, allNumbers());
    QCoreApplication::processEvents();
    QCOMPARE(received, allNumbers()); // none comes twice or late
}

void TstPluginProcess::stopDoesNotBlockAndKillsLater()
{
    QList<Reply> log;
    PluginProcess plugin(echoManifest());
    QCOMPARE(plugin.m_killTimer.interval(), 2000);
    plugin.m_killTimer.setInterval(kKillAfterMs);
    QSignalSpy stopped(&plugin, &PluginProcess::stopped);
    QVERIFY(startAndWait(plugin));
    QVERIFY(ask(plugin, QStringLiteral("ignoreTerm")));
    plugin.sendRequest(QStringLiteral("defer"), {}, logTo(log, QStringLiteral("open")));

    QElapsedTimer time;
    time.start();
    plugin.stop();
    plugin.stop(); // does not count twice
    const qint64 blocked = time.elapsed();

    QVERIFY2(blocked < 100, qPrintable(QStringLiteral("blocked for %1 ms").arg(blocked)));
    QCOMPARE(stopped.size(), 0);
    QVERIFY(!plugin.isRunning());
    QVERIFY(plugin.isStopping());
    bool ticked = false;
    QTimer::singleShot(0, this, [&] { ticked = stopped.isEmpty(); });

    QTRY_COMPARE(stopped.size(), 1);
    QVERIFY(ticked); // the event loop ran while the process was still there
    QVERIFY(time.elapsed() >= kKillAfterMs);
    QCOMPARE(plugin.m_process.exitStatus(), QProcess::CrashExit); // killed
    QVERIFY(!plugin.isStopping());
    QCOMPARE(log.size(), 1);
    QCOMPARE(log.at(0).error.value(QStringLiteral("code")).toInt(), -32099);
    QCoreApplication::processEvents();
    QCOMPARE(stopped.size(), 1);
}

void TstPluginProcess::stopWithoutProcessDoesNothing()
{
    PluginProcess plugin(echoManifest());
    QSignalSpy stopped(&plugin, &PluginProcess::stopped);
    plugin.stop();
    QVERIFY(!plugin.isStopping());

    QVERIFY(startAndWait(plugin)); // the early stop() has not left anything behind
    QVERIFY(plugin.isRunning());
    plugin.stop();
    QTRY_COMPARE(stopped.size(), 1);
    plugin.stop();
    QVERIFY(!plugin.isStopping());
    QCoreApplication::processEvents();
    QCOMPARE(stopped.size(), 1);
}

void TstPluginProcess::startIsRefusedWhileStopping()
{
    PluginProcess plugin(echoManifest());
    plugin.m_killTimer.setInterval(kKillAfterMs);
    QSignalSpy started(&plugin, &PluginProcess::started);
    QSignalSpy stopped(&plugin, &PluginProcess::stopped);
    QVERIFY(startAndWait(plugin));
    QVERIFY(ask(plugin, QStringLiteral("ignoreTerm")));

    plugin.stop();
    plugin.start();
    QTRY_COMPARE(stopped.size(), 1);
    QCOMPARE(started.size(), 1);
    QVERIFY(!plugin.isRunning());

    // Afterwards it starts as usual, and the old timer does not hit the new process.
    QVERIFY(startAndWait(plugin));
    QVERIFY(!plugin.m_killTimer.isActive());
    QVERIFY(ask(plugin, QStringLiteral("echo")));
}

void TstPluginProcess::destructorLetsThePluginCleanUp()
{
    const QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("cleaned-up"));
    {
        PluginProcess plugin(echoManifest());
        QVERIFY(startAndWait(plugin));
        QVERIFY(ask(plugin, QStringLiteral("cleanUpOnTerm"), {{QStringLiteral("path"), path}}));
    }
    QVERIFY(QFile::exists(path));
}

void TstPluginProcess::destructorKillsAPluginThatIgnoresStop()
{
    QList<Reply> log;
    pid_t pid = 0;
    {
        PluginProcess plugin(echoManifest());
        plugin.m_killTimer.setInterval(kKillAfterMs);
        QVERIFY(startAndWait(plugin));
        QVERIFY(ask(plugin, QStringLiteral("ignoreTerm")));
        pid = static_cast<pid_t>(plugin.m_process.processId());
        plugin.sendRequest(QStringLiteral("defer"), {}, logTo(log, QStringLiteral("open")));
    }
    QCOMPARE(::kill(pid, 0), -1); // gone, and not left as a zombie
    QCOMPARE(log.size(), 1);
    QCOMPARE(log.at(0).error.value(QStringLiteral("code")).toInt(), -32099);
}

QTEST_GUILESS_MAIN(TstPluginProcess)
#include "tst_pluginprocess.moc"
