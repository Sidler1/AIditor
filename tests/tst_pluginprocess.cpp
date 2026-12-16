// Tests for PluginProcess against a real child process: tests/fixtures/echo_plugin.py
// speaks the line-delimited JSON-RPC protocol over stdio. Skipped without python3.
#include <QtTest>

#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QStandardPaths>

#include <memory>

#include "plugins/PluginProcess.h"

namespace {

struct Reply {
    bool done = false;
    QJsonValue result;
    QJsonObject error;
};

constexpr int kWaitMs = 10000;

} // namespace

class TstPluginProcess : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void cleanup();

    void requestsMatchedById();
    void notificationsFromPlugin();
    void pendingRequestsFailWhenProcessExits();
    void partialLinesAreBuffered();

private:
    PluginProcess::ResponseHandler record(Reply &reply)
    {
        return [&reply](const QJsonValue &result, const QJsonObject &error) {
            reply.done = true;
            reply.result = result;
            reply.error = error;
        };
    }

    QString m_python;
    std::unique_ptr<PluginProcess> m_plugin;
    std::unique_ptr<QSignalSpy> m_notifications;
};

void TstPluginProcess::initTestCase()
{
    m_python = QStandardPaths::findExecutable(QStringLiteral("python3"));
    if (m_python.isEmpty())
        QSKIP("python3 not found");
    QVERIFY2(QFileInfo::exists(QStringLiteral(ECHO_PLUGIN_PATH)), ECHO_PLUGIN_PATH);
}

void TstPluginProcess::init()
{
    PluginManifest manifest;
    manifest.id = QStringLiteral("echo");
    manifest.name = QStringLiteral("Echo");
    manifest.directory = QFileInfo(QStringLiteral(ECHO_PLUGIN_PATH)).absolutePath();
    manifest.command = {m_python, QStringLiteral(ECHO_PLUGIN_PATH)};

    m_plugin = std::make_unique<PluginProcess>(manifest);
    m_notifications = std::make_unique<QSignalSpy>(m_plugin.get(),
                                                   &PluginProcess::notificationReceived);
    m_plugin->start();
    // The fixture announces itself with a "ready" notification once it reads stdin.
    QTRY_COMPARE_WITH_TIMEOUT(m_notifications->count(), 1, kWaitMs);
    QCOMPARE(m_notifications->takeFirst().at(0).toString(), QStringLiteral("ready"));
}

void TstPluginProcess::cleanup()
{
    m_notifications.reset();
    m_plugin.reset();
}

void TstPluginProcess::requestsMatchedById()
{
    // The plugin holds "collect" requests until all three are pending and then
    // answers them in reverse order, so responses only match by id, not by order.
    Reply replies[3];
    qint64 ids[3];
    for (int i = 0; i < 3; ++i) {
        ids[i] = m_plugin->sendRequest(
            QStringLiteral("collect"),
            {{QStringLiteral("count"), 3}, {QStringLiteral("tag"), QStringLiteral("req%1").arg(i)}},
            record(replies[i]));
    }
    QVERIFY(ids[0] != ids[1] && ids[1] != ids[2] && ids[0] != ids[2]);

    QTRY_VERIFY_WITH_TIMEOUT(replies[0].done && replies[1].done && replies[2].done, kWaitMs);
    for (int i = 0; i < 3; ++i) {
        QVERIFY2(replies[i].error.isEmpty(), qPrintable(QString::fromUtf8(
            QJsonDocument(replies[i].error).toJson(QJsonDocument::Compact))));
        QCOMPARE(replies[i].result.toObject().value(QStringLiteral("tag")).toString(),
                 QStringLiteral("req%1").arg(i));
    }

    // A plain echo afterwards still works and carries the params back.
    Reply echo;
    m_plugin->sendRequest(QStringLiteral("echo"), {{QStringLiteral("x"), 42}}, record(echo));
    QTRY_VERIFY_WITH_TIMEOUT(echo.done, kWaitMs);
    QVERIFY(echo.error.isEmpty());
    QCOMPARE(echo.result.toObject()
                 .value(QStringLiteral("echo"))
                 .toObject()
                 .value(QStringLiteral("x"))
                 .toInt(),
             42);

    // Unknown methods come back as an error object, not as a result.
    Reply unknown;
    m_plugin->sendRequest(QStringLiteral("nope"), {}, record(unknown));
    QTRY_VERIFY_WITH_TIMEOUT(unknown.done, kWaitMs);
    QCOMPARE(unknown.error.value(QStringLiteral("code")).toInt(), -32601);
}

void TstPluginProcess::notificationsFromPlugin()
{
    Reply reply;
    m_plugin->sendRequest(QStringLiteral("notify"),
                          {{QStringLiteral("method"), QStringLiteral("progress")},
                           {QStringLiteral("params"),
                            QJsonObject{{QStringLiteral("percent"), 50},
                                        {QStringLiteral("label"), QStringLiteral("half")}}}},
                          record(reply));
    QTRY_VERIFY_WITH_TIMEOUT(reply.done, kWaitMs);
    QCOMPARE(reply.result.toString(), QStringLiteral("ok"));

    // The notification is delivered as a notification (not as a request or a
    // response) with its method and params, ahead of the response.
    QCOMPARE(m_notifications->count(), 1);
    const QList<QVariant> args = m_notifications->takeFirst();
    QCOMPARE(args.at(0).toString(), QStringLiteral("progress"));
    const QJsonObject params = args.at(1).toJsonObject();
    QCOMPARE(params.value(QStringLiteral("percent")).toInt(), 50);
    QCOMPARE(params.value(QStringLiteral("label")).toString(), QStringLiteral("half"));
}

void TstPluginProcess::pendingRequestsFailWhenProcessExits()
{
    QSignalSpy stopped(m_plugin.get(), &PluginProcess::stopped);

    Reply hang1, hang2, die;
    m_plugin->sendRequest(QStringLiteral("hang"), {}, record(hang1));
    m_plugin->sendRequest(QStringLiteral("hang"), {}, record(hang2));
    m_plugin->sendRequest(QStringLiteral("die"), {}, record(die));
    QVERIFY(!hang1.done && !hang2.done && !die.done);

    QTRY_COMPARE_WITH_TIMEOUT(stopped.count(), 1, kWaitMs);
    QVERIFY(!m_plugin->isRunning());

    for (const Reply *r : {&hang1, &hang2, &die}) {
        QVERIFY(r->done);
        QVERIFY(r->result.isNull() || r->result.isUndefined());
        QCOMPARE(r->error.value(QStringLiteral("code")).toInt(), -32099);
        QVERIFY(!r->error.value(QStringLiteral("message")).toString().isEmpty());
    }

    // stopped() is emitted once, not once per failed request.
    QCOMPARE(stopped.count(), 1);
}

void TstPluginProcess::partialLinesAreBuffered()
{
    // A plain-ASCII + multi-byte payload, written in 7 pieces that cut through
    // the JSON text and through UTF-8 sequences; only the last piece has the '\n'.
    QString text;
    for (int i = 0; i < 6; ++i)
        text += QStringLiteral("héllo wörld ✓ ");

    // A torn line would be parsed as invalid JSON and logged as a warning.
    QTest::failOnWarning(QRegularExpression(QStringLiteral("invalid JSON-RPC line")));

    Reply reply;
    m_plugin->sendRequest(QStringLiteral("chunked"),
                          {{QStringLiteral("text"), text}, {QStringLiteral("chunks"), 7}},
                          record(reply));
    QTRY_VERIFY_WITH_TIMEOUT(reply.done, kWaitMs);
    QVERIFY(reply.error.isEmpty());
    QCOMPARE(reply.result.toObject().value(QStringLiteral("text")).toString(), text);

    // The reassembled stream stays in sync: the next message is parsed normally.
    Reply echo;
    m_plugin->sendRequest(QStringLiteral("echo"), {{QStringLiteral("after"), true}}, record(echo));
    QTRY_VERIFY_WITH_TIMEOUT(echo.done, kWaitMs);
    QVERIFY(echo.error.isEmpty());
}

QTEST_GUILESS_MAIN(TstPluginProcess)
#include "tst_pluginprocess.moc"
