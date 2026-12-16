#include "UnixSockets.h"
#include "plugins/NetworkProxy.h"
#include "plugins/PluginManifest.h"

#include <QtTest>

#include <QFile>
#include <QLocalSocket>
#include <QMutex>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>

namespace {

// Addresses from the ranges for documentation stand for servers on the internet.
const QString kPublic = QStringLiteral("203.0.113.7");
const QString kOtherPublic = QStringLiteral("203.0.113.8");

const QByteArray kEstablished = "HTTP/1.1 200 Connection established\r\n\r\n";

QByteArray connectTo(const QByteArray &target)
{
    return "CONNECT " + target + " HTTP/1.1\r\nHost: " + target + "\r\n\r\n";
}

} // namespace

// The sockets and the proxy are real. Only the outside is not: names resolve to what
// a test says, and a connection to a public address ends at a server on loopback.
// Most tests hand the proxy one end of a connected pair, which works everywhere.
class TstNetworkProxy : public QObject {
    Q_OBJECT

private slots:
    void init();
    void cleanup();

    void listedHostIsTunnelled_data();
    void listedHostIsTunnelled();
    void unlistedHostIsRefused_data();
    void unlistedHostIsRefused();
    void allHostsRight_data();
    void allHostsRight();
    void localAddressIsRefused_data();
    void localAddressIsRefused();
    void realLookupOfLocalhostIsRefused();
    void localAddressIsSkipped();
    void malformedRequestIsRejected_data();
    void malformedRequestIsRejected();
    void unknownNameFails();
    void nextAddressIsTried();
    void unreachableHostFails();
    void largeDataArrivesWhole_data();
    void largeDataArrivesWhole();
    void endOfPluginEndsConnection();
    void connectionsAreLimited();
    void endOfProxyEndsConnection();
    void listeningSocketServes();
    void failedListenIsReported();

private:
    // Starts the proxy for a manifest with these hosts.
    void startProxy(const QStringList &hosts);
    // Starts it for a manifest with this value of "network".
    void startProxyFor(const QJsonValue &network);
    NetworkProxy::Network fakeNetwork();
    // Connects the client to the proxy.
    void open(QLocalSocket *client);
    // Sends this and returns all that comes until the proxy closes the connection.
    QByteArray answerTo(const QByteArray &request);
    // Asks an open client's proxy for api.example.org and reads the answer.
    void requestTunnel(QLocalSocket *client);
    QStringList dialled()
    {
        const QMutexLocker lock(&m_mutex);
        return m_dialled;
    }

    std::unique_ptr<QTemporaryDir> m_dir;
    std::unique_ptr<QTcpServer> m_server;
    std::unique_ptr<NetworkProxy> m_proxy;
    QHash<QString, QStringList> m_names; // not changed while a proxy runs

    QMutex m_mutex; // for what the thread of the proxy writes
    QStringList m_resolved;
    QStringList m_dialled; // "address:port"
    QThread *m_thread = nullptr;
};

void TstNetworkProxy::init()
{
    m_dir = std::make_unique<QTemporaryDir>();
    QVERIFY(m_dir->isValid());
    m_server = std::make_unique<QTcpServer>();
    QVERIFY(m_server->listen(QHostAddress::LocalHost));
    m_names = {{QStringLiteral("api.example.org"), {kPublic}}};
    m_resolved.clear();
    m_dialled.clear();
}

void TstNetworkProxy::cleanup()
{
    m_proxy.reset();
    m_server.reset();
}

NetworkProxy::Network TstNetworkProxy::fakeNetwork()
{
    const quint16 serverPort = m_server->serverPort();
    return {.resolve =
                [this](const QString &name, QObject *, const auto &done) {
                    {
                        const QMutexLocker lock(&m_mutex);
                        m_resolved << name;
                        m_thread = QThread::currentThread();
                    }
                    QList<QHostAddress> addresses;
                    for (const QString &address : m_names.value(name))
                        addresses << QHostAddress(address);
                    done(addresses);
                },
            .connect =
                [this, serverPort](QTcpSocket *socket, const QHostAddress &address, quint16 port) {
                    {
                        const QMutexLocker lock(&m_mutex);
                        m_dialled << address.toString() + QLatin1Char(':') + QString::number(port);
                    }
                    // Nothing listens on port 1.
                    const bool reachable = address == QHostAddress(kPublic);
                    NetworkProxy::Network::direct().connect(socket, QHostAddress::LocalHost,
                                                            reachable ? serverPort : 1);
                }};
}

void TstNetworkProxy::startProxy(const QStringList &hosts)
{
    startProxyFor(QJsonObject{{"hosts", QJsonArray::fromStringList(hosts)}});
}

void TstNetworkProxy::startProxyFor(const QJsonValue &network)
{
    const QString path = m_dir->filePath(QStringLiteral("plugin.json"));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(QJsonDocument(QJsonObject{{"id", "demo"},
                                         {"name", "Demo"},
                                         {"command", QJsonArray{"true"}},
                                         {"network", network}})
                   .toJson());
    file.close();
    const PluginManifest manifest = PluginManifest::fromFile(path);
    QVERIFY2(manifest.isValid(), qPrintable(manifest.error));

    m_proxy = std::make_unique<NetworkProxy>(manifest, fakeNetwork());
}

void TstNetworkProxy::open(QLocalSocket *client)
{
    int pair[2];
    QCOMPARE(::socketpair(AF_UNIX, SOCK_STREAM, 0, pair), 0);
    m_proxy->serve(pair[0]);
    QVERIFY(client->setSocketDescriptor(pair[1]));
}

QByteArray TstNetworkProxy::answerTo(const QByteArray &request)
{
    QLocalSocket client;
    open(&client);
    client.write(request);
    if (!QTest::qWaitFor([&client] { return client.state() == QLocalSocket::UnconnectedState; }))
        return "the connection stayed open: " + client.readAll();
    return client.readAll();
}

void TstNetworkProxy::requestTunnel(QLocalSocket *client)
{
    client->write(connectTo("api.example.org:443"));
    QTRY_COMPARE(client->bytesAvailable(), kEstablished.size());
    QCOMPARE(client->readAll(), kEstablished);
}

void TstNetworkProxy::listedHostIsTunnelled_data()
{
    QTest::addColumn<QByteArray>("request");
    QTest::addColumn<QString>("address");

    QTest::newRow("default port")
        << connectTo("api.example.org:443") << QStringLiteral("203.0.113.7:443");
    QTest::newRow("own port") << connectTo("example.org:8443")
                              << QStringLiteral("203.0.113.7:8443");
    QTest::newRow("upper case") << connectTo("API.Example.ORG:443")
                                << QStringLiteral("203.0.113.7:443");
    QTest::newRow("no headers") << QByteArray("CONNECT api.example.org:443 HTTP/1.0\r\n\r\n")
                                << QStringLiteral("203.0.113.7:443");
}

void TstNetworkProxy::listedHostIsTunnelled()
{
    QFETCH(QByteArray, request);
    QFETCH(QString, address);
    m_names.insert(QStringLiteral("example.org"), {kPublic});
    startProxy({QStringLiteral("api.example.org"), QStringLiteral("example.org:8443")});

    QLocalSocket client;
    open(&client);
    client.write(request + "early"); // a client need not wait for the answer
    QTRY_VERIFY(m_server->hasPendingConnections());
    QTcpSocket *remote = m_server->nextPendingConnection();
    QTRY_COMPARE(remote->bytesAvailable(), 5);
    QCOMPARE(remote->readAll(), QByteArray("early"));
    QTRY_COMPARE(client.bytesAvailable(), kEstablished.size());
    QCOMPARE(client.readAll(), kEstablished);

    remote->write("from the server");
    QTRY_COMPARE(client.bytesAvailable(), 15);
    QCOMPARE(client.readAll(), QByteArray("from the server"));
    client.write("from the plugin");
    QTRY_COMPARE(remote->bytesAvailable(), 15);
    QCOMPARE(remote->readAll(), QByteArray("from the plugin"));

    QCOMPARE(dialled(), QStringList{address});
    const QMutexLocker lock(&m_mutex);
    QVERIFY(m_thread != thread());
}

void TstNetworkProxy::unlistedHostIsRefused_data()
{
    QTest::addColumn<QByteArray>("target");

    QTest::newRow("other host") << QByteArray("other.example.net:443");
    QTest::newRow("other port") << QByteArray("api.example.org:80");
    QTest::newRow("port of another entry") << QByteArray("api.example.org:8443");
    QTest::newRow("port with a zero") << QByteArray("api.example.org:0443");
    QTest::newRow("subdomain") << QByteArray("a.api.example.org:443");
    QTest::newRow("parent domain") << QByteArray("example.org:443");
    QTest::newRow("listed name as prefix") << QByteArray("api.example.org.example.net:443");
    QTest::newRow("listed name as suffix") << QByteArray("notapi.example.org:443");
    QTest::newRow("dot at the end") << QByteArray("api.example.org.:443");
    QTest::newRow("wildcard") << QByteArray("*.example.org:443");
    QTest::newRow("only a wildcard") << QByteArray("*:443");
    QTest::newRow("user part") << QByteArray("api.example.org:443@example.net:443");
    QTest::newRow("URL") << QByteArray("https://api.example.org:443");
    QTest::newRow("encoded dot") << QByteArray("api%2eexample.org:443");
    QTest::newRow("localhost") << QByteArray("localhost:443");
    QTest::newRow("IPv4 address of a listed host") << QByteArray("203.0.113.7:443");
    QTest::newRow("IPv4 loopback") << QByteArray("127.0.0.1:443");
    QTest::newRow("short IPv4") << QByteArray("127.1:443");
    QTest::newRow("decimal IPv4") << QByteArray("2130706433:443");
    QTest::newRow("hexadecimal IPv4") << QByteArray("0x7f000001:443");
    QTest::newRow("IPv6") << QByteArray("[2606:4700::1]:443");
    QTest::newRow("IPv6 loopback") << QByteArray("[::1]:443");
    QTest::newRow("IPv4 in IPv6") << QByteArray("[::ffff:127.0.0.1]:443");
}

void TstNetworkProxy::unlistedHostIsRefused()
{
    QFETCH(QByteArray, target);
    startProxy({QStringLiteral("api.example.org"), QStringLiteral("b.example.org:8443")});

    const QByteArray reason = target + " is not in the host list of the plugin";
    QTest::ignoreMessage(QtWarningMsg, "[plugin demo] network: refused, " + reason);
    const QByteArray answer = answerTo(connectTo(target));
    QVERIFY2(answer.startsWith("HTTP/1.1 403 Forbidden\r\n"), answer);
    QVERIFY2(answer.endsWith("\r\n\r\n" + reason + '\n'), answer);

    const QMutexLocker lock(&m_mutex);
    QCOMPARE(m_resolved, QStringList());
    QCOMPARE(m_dialled, QStringList());
}

void TstNetworkProxy::allHostsRight_data()
{
    QTest::addColumn<QByteArray>("target");
    QTest::addColumn<QString>("resolved"); // the name the proxy looks up
    QTest::addColumn<QString>("dialled");  // empty if refused

    QTest::newRow("name") << QByteArray("other.example.net:8443") << "other.example.net"
                          << "203.0.113.7:8443";
    QTest::newRow("IPv4") << QByteArray("203.0.113.7:443") << "203.0.113.7" << "203.0.113.7:443";
    QTest::newRow("IPv6") << QByteArray("[2606:4700::1]:443") << "2606:4700::1"
                          << "203.0.113.7:443";
    QTest::newRow("localhost") << QByteArray("localhost:443") << "localhost" << "";
    QTest::newRow("IPv4 loopback") << QByteArray("127.0.0.1:443") << "127.0.0.1" << "";
    QTest::newRow("IPv6 loopback") << QByteArray("[::1]:443") << "::1" << "";
}

// "network": true opens the internet, but not this machine and its network.
void TstNetworkProxy::allHostsRight()
{
    QFETCH(QByteArray, target);
    QFETCH(QString, resolved);
    QFETCH(QString, dialled);
    m_names = {{resolved, {dialled.isEmpty() ? QStringLiteral("127.0.0.1") : kPublic}}};
    startProxyFor(true);

    if (dialled.isEmpty()) {
        QTest::ignoreMessage(QtWarningMsg, "[plugin demo] network: refused, " + target +
                                               " leads to a local address");
        const QByteArray answer = answerTo(connectTo(target));
        QVERIFY2(answer.startsWith("HTTP/1.1 403 Forbidden\r\n"), answer);
        QCOMPARE(this->dialled(), QStringList());
    } else {
        QLocalSocket client;
        open(&client);
        client.write(connectTo(target));
        QTRY_COMPARE(client.bytesAvailable(), kEstablished.size());
        QCOMPARE(client.readAll(), kEstablished);
        QCOMPARE(this->dialled(), QStringList{dialled});
    }
}

void TstNetworkProxy::localAddressIsRefused_data()
{
    QTest::addColumn<QStringList>("addresses");

    for (const char *address :
         {"127.0.0.1", "127.8.8.8", "0.0.0.0", "10.1.2.3", "100.64.0.1", "169.254.169.254",
          "172.31.0.1", "192.168.1.1", "224.0.0.1", "255.255.255.255", "::", "::1",
          "::ffff:127.0.0.1", "::ffff:10.0.0.1", "64:ff9b::7f00:1", "2002:7f00:1::", "fc00::1",
          "fe80::1", "ff02::1"})
        QTest::newRow(address) << QStringList{QString::fromLatin1(address)};
    QTest::newRow("several") << QStringList{QStringLiteral("127.0.0.1"), QStringLiteral("::1")};
}

// A name in the list must not lead to services on this machine or in its network.
void TstNetworkProxy::localAddressIsRefused()
{
    QFETCH(QStringList, addresses);
    m_names.insert(QStringLiteral("api.example.org"), addresses);
    startProxy({QStringLiteral("api.example.org")});

    QTest::ignoreMessage(
        QtWarningMsg,
        "[plugin demo] network: refused, api.example.org:443 leads to a local address");
    const QByteArray answer = answerTo(connectTo("api.example.org:443"));
    QVERIFY2(answer.startsWith("HTTP/1.1 403 Forbidden\r\n"), answer);
    QCOMPARE(dialled(), QStringList());
}

// The same with the lookup of the system. No manifest can name localhost.
void TstNetworkProxy::realLookupOfLocalhostIsRefused()
{
    const QString target = QStringLiteral("localhost:%1").arg(m_server->serverPort());
    PluginManifest manifest;
    manifest.id = QStringLiteral("demo");
    manifest.networkHosts = {target};
    m_proxy = std::make_unique<NetworkProxy>(manifest);

    QTest::ignoreMessage(QtWarningMsg,
                         qPrintable(QStringLiteral("[plugin demo] network: refused, %1 leads to "
                                                   "a local address")
                                        .arg(target)));
    const QByteArray answer = answerTo(connectTo(target.toLatin1()));
    QVERIFY2(answer.startsWith("HTTP/1.1 403 Forbidden\r\n"), answer);
    QVERIFY(!m_server->hasPendingConnections());
}

void TstNetworkProxy::localAddressIsSkipped()
{
    m_names.insert(QStringLiteral("api.example.org"), {QStringLiteral("127.0.0.1"), kPublic});
    startProxy({QStringLiteral("api.example.org")});

    QLocalSocket client;
    open(&client);
    requestTunnel(&client);
    QCOMPARE(dialled(), QStringList{QStringLiteral("203.0.113.7:443")});
}

void TstNetworkProxy::malformedRequestIsRejected_data()
{
    QTest::addColumn<QByteArray>("request");
    QTest::addColumn<QByteArray>("status");

    const QByteArray bad = "400 Bad Request";
    QTest::newRow("no HTTP") << QByteArray("\x16\x03\x01 hello\r\n\r\n") << bad;
    QTest::newRow("empty lines") << QByteArray("\r\n\r\n") << bad;
    QTest::newRow("no version") << QByteArray("CONNECT api.example.org:443\r\n\r\n") << bad;
    QTest::newRow("other version")
        << QByteArray("CONNECT api.example.org:443 HTTP/2\r\n\r\n") << bad;
    QTest::newRow("no target") << QByteArray("CONNECT  HTTP/1.1\r\n\r\n") << bad;
    QTest::newRow("two targets")
        << QByteArray("CONNECT api.example.org:443 example.net:443 HTTP/1.1\r\n\r\n") << bad;
    QTest::newRow("no port") << connectTo("api.example.org") << bad;
    QTest::newRow("empty port") << connectTo("api.example.org:") << bad;
    QTest::newRow("port is a name") << connectTo("api.example.org:https") << bad;
    QTest::newRow("no host") << connectTo(":443") << bad;
    QTest::newRow("NUL in the host")
        << connectTo(QByteArray("api.example.org\0.example.net:443", 33)) << bad;
    QTest::newRow("CR in the host") << connectTo("api.example.org\r:443") << bad;
    QTest::newRow("header without a colon")
        << QByteArray("CONNECT api.example.org:443 HTTP/1.1\r\nHost\r\n\r\n") << bad;
    QTest::newRow("lines without CR")
        << QByteArray("CONNECT api.example.org:443 HTTP/1.1\nHost: a\n\n") << bad;

    const QByteArray method = "405 Method Not Allowed";
    QTest::newRow("plain HTTP request")
        << QByteArray("GET http://api.example.org/ HTTP/1.1\r\n\r\n") << method;
    QTest::newRow("method in lower case")
        << QByteArray("connect api.example.org:443 HTTP/1.1\r\n\r\n") << bad;

    const QByteArray tooLong = "431 Request Header Fields Too Large";
    QTest::newRow("endless line") << QByteArray(9000, 'a') << tooLong;
    QTest::newRow("endless headers")
        << "CONNECT api.example.org:443 HTTP/1.1\r\n" + QByteArray("A: b\r\n").repeated(1500)
        << tooLong;
}

void TstNetworkProxy::malformedRequestIsRejected()
{
    QFETCH(QByteArray, request);
    QFETCH(QByteArray, status);
    startProxy({QStringLiteral("api.example.org")});

    QTest::ignoreMessage(
        QtWarningMsg,
        QRegularExpression(QStringLiteral("^\\[plugin demo\\] network: refused, [a-zA-Z: ]+$")));
    const QByteArray answer = answerTo(request);
    QVERIFY2(answer.startsWith("HTTP/1.1 " + status + "\r\n"), answer);
    QCOMPARE(dialled(), QStringList());
}

void TstNetworkProxy::unknownNameFails()
{
    m_names.clear();
    startProxy({QStringLiteral("api.example.org")});
    QTest::ignoreMessage(QtWarningMsg,
                         "[plugin demo] network: refused, api.example.org:443 was not found");
    QVERIFY(answerTo(connectTo("api.example.org:443")).startsWith("HTTP/1.1 502 Bad Gateway\r\n"));
}

void TstNetworkProxy::nextAddressIsTried()
{
    m_names.insert(QStringLiteral("api.example.org"), {kOtherPublic, kPublic});
    startProxy({QStringLiteral("api.example.org")});

    QLocalSocket client;
    open(&client);
    requestTunnel(&client);
    QCOMPARE(dialled(), (QStringList{QStringLiteral("203.0.113.8:443"),
                                     QStringLiteral("203.0.113.7:443")}));
}

void TstNetworkProxy::unreachableHostFails()
{
    m_names.insert(QStringLiteral("api.example.org"), {kOtherPublic});
    startProxy({QStringLiteral("api.example.org")});
    QTest::ignoreMessage(QtWarningMsg,
                         "[plugin demo] network: refused, api.example.org:443 cannot be reached");
    QVERIFY(answerTo(connectTo("api.example.org:443")).startsWith("HTTP/1.1 502 Bad Gateway\r\n"));
}

void TstNetworkProxy::largeDataArrivesWhole_data()
{
    QTest::addColumn<bool>("fromPlugin");
    QTest::newRow("to the server") << true;
    QTest::newRow("to the plugin") << false;
}

// More than all buffers hold, and the sender closes at once.
void TstNetworkProxy::largeDataArrivesWhole()
{
    QFETCH(bool, fromPlugin);
    QByteArray data;
    for (int i = 0; data.size() < 4 * 1024 * 1024; ++i)
        data += QByteArray::number(i) + ' ';
    startProxy({QStringLiteral("api.example.org")});

    QLocalSocket client;
    open(&client);
    requestTunnel(&client);
    QTRY_VERIFY(m_server->hasPendingConnections());
    QTcpSocket *remote = m_server->nextPendingConnection();

    if (fromPlugin) {
        client.write(data);
        client.disconnectFromServer();
        QTRY_COMPARE(remote->state(), QAbstractSocket::UnconnectedState);
        QVERIFY(remote->readAll() == data);
    } else {
        remote->write(data);
        remote->disconnectFromHost();
        QTRY_COMPARE(client.state(), QLocalSocket::UnconnectedState);
        QVERIFY(client.readAll() == data);
    }
}

void TstNetworkProxy::endOfPluginEndsConnection()
{
    startProxy({QStringLiteral("api.example.org")});
    QLocalSocket client;
    open(&client);
    requestTunnel(&client);
    QTRY_VERIFY(m_server->hasPendingConnections());
    QTcpSocket *remote = m_server->nextPendingConnection();

    client.abort();
    QTRY_COMPARE(remote->state(), QAbstractSocket::UnconnectedState);
}

void TstNetworkProxy::connectionsAreLimited()
{
    startProxy({QStringLiteral("api.example.org")});
    std::vector<std::unique_ptr<QLocalSocket>> clients;
    for (int i = 0; i < 64; ++i) {
        clients.push_back(std::make_unique<QLocalSocket>());
        open(clients.back().get());
        requestTunnel(clients.back().get());
    }

    // Refused before any request, so that waiting connections cannot pile up.
    QTest::ignoreMessage(QtWarningMsg, "[plugin demo] network: refused, too many connections");
    const QByteArray answer = answerTo({});
    QVERIFY2(answer.startsWith("HTTP/1.1 503 Service Unavailable\r\n"), answer);

    clients.clear();
    const auto isServed = [this] {
        QLocalSocket client;
        open(&client);
        client.write(connectTo("api.example.org:443"));
        return client.waitForReadyRead() && client.readAll() == kEstablished;
    };
    QTRY_VERIFY(isServed());
}

void TstNetworkProxy::endOfProxyEndsConnection()
{
    startProxy({QStringLiteral("api.example.org")});
    QLocalSocket client;
    open(&client);
    requestTunnel(&client);
    QTRY_VERIFY(m_server->hasPendingConnections());
    QTcpSocket *remote = m_server->nextPendingConnection();

    m_proxy.reset();
    QTRY_COMPARE(client.state(), QLocalSocket::UnconnectedState);
    QTRY_COMPARE(remote->state(), QAbstractSocket::UnconnectedState);
}

void TstNetworkProxy::listeningSocketServes()
{
    if (!mayCreateUnixSockets())
        QSKIP("Unix sockets are not allowed here");
    const QString path = m_dir->filePath(QStringLiteral("proxy"));
    startProxy({QStringLiteral("api.example.org")});
    QCOMPARE(m_proxy->listen(path), QString());
    const QFileDevice::Permissions others =
        QFileDevice::ReadGroup | QFileDevice::WriteGroup | QFileDevice::ExeGroup |
        QFileDevice::ReadOther | QFileDevice::WriteOther | QFileDevice::ExeOther;
    QVERIFY(!(QFile::permissions(path) & others));

    QLocalSocket refused;
    refused.connectToServer(path);
    QTest::ignoreMessage(QtWarningMsg, "[plugin demo] network: refused, other.example.net:443 is "
                                       "not in the host list of the plugin");
    refused.write(connectTo("other.example.net:443"));
    QTRY_COMPARE(refused.state(), QLocalSocket::UnconnectedState);
    QVERIFY(refused.readAll().startsWith("HTTP/1.1 403 Forbidden\r\n"));

    QLocalSocket client;
    client.connectToServer(path);
    requestTunnel(&client);
    client.write("from the plugin");
    QTRY_VERIFY(m_server->hasPendingConnections());
    QTcpSocket *remote = m_server->nextPendingConnection();
    QTRY_COMPARE(remote->bytesAvailable(), 15);
    QCOMPARE(remote->readAll(), QByteArray("from the plugin"));

    m_proxy.reset();
    QVERIFY(!QFile::exists(path));
}

void TstNetworkProxy::failedListenIsReported()
{
    if (!mayCreateUnixSockets())
        QSKIP("Unix sockets are not allowed here");
    startProxy({QStringLiteral("api.example.org")});
    QVERIFY(!m_proxy->listen(m_dir->filePath(QStringLiteral("missing/proxy"))).isEmpty());
}

QTEST_GUILESS_MAIN(TstNetworkProxy)
#include "tst_networkproxy.moc"
