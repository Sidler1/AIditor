#include "NetworkProxy.h"

#include "PluginManifest.h"

#include <QHostInfo>
#include <QLocalServer>
#include <QLocalSocket>
#include <QRegularExpression>
#include <QTcpSocket>

#include <algorithm>
#include <iterator>
#include <utility>

namespace {

constexpr int kMaxConnections = 64;       // each one takes two file descriptors of the editor
constexpr qint64 kMaxHead = 8 * 1024;     // request line and headers
constexpr qint64 kBufferSize = 64 * 1024; // per direction

bool isInAny(const QHostAddress &address, const QStringList &subnets)
{
    return std::any_of(subnets.cbegin(), subnets.cend(), [&address](const QString &subnet) {
        return address.isInSubnet(QHostAddress::parseSubnet(subnet));
    });
}

// Whether the address is on the internet, not on this machine or in its network.
bool isPublic(const QHostAddress &address)
{
    static const QStringList localV4{
        QStringLiteral("0.0.0.0/8"),      QStringLiteral("10.0.0.0/8"),
        QStringLiteral("100.64.0.0/10"),  QStringLiteral("127.0.0.0/8"),
        QStringLiteral("169.254.0.0/16"), QStringLiteral("172.16.0.0/12"),
        QStringLiteral("192.0.0.0/24"),   QStringLiteral("192.168.0.0/16"),
        QStringLiteral("198.18.0.0/15"),  QStringLiteral("224.0.0.0/3")};
    // Parts of 2000::/3 that can carry a local IPv4 address.
    static const QStringList tunnelsV6{QStringLiteral("2001::/32"), QStringLiteral("2002::/16")};

    bool isV4 = false; // also true for ::ffff:127.0.0.1
    const quint32 v4 = address.toIPv4Address(&isV4);
    if (isV4)
        return !isInAny(QHostAddress(v4), localV4);
    return isInAny(address, {QStringLiteral("2000::/3")}) && !isInAny(address, tunnelsV6);
}

// Moves what is there, but never lets more than one buffer wait for a slow reader.
void pump(QIODevice *from, QIODevice *to)
{
    const qint64 room = kBufferSize - to->bytesToWrite();
    if (room > 0 && from->bytesAvailable() > 0)
        to->write(from->read(room));
}

} // namespace

// One connection of the plugin: reads the request, then tunnels.
class NetworkProxy::Connection : public QObject {
public:
    Connection(const Server *server, QLocalSocket *client, QObject *parent);

    void reject(const char *status, const QString &reason);

private:
    void readHead();
    void handleRequest();
    void connectUpstream();
    void startTunnel();

    const Server *m_server;
    QLocalSocket *m_client;
    QTcpSocket *m_upstream = nullptr;
    QByteArray m_requestLine;
    qint64 m_headSize = 0;
    QString m_target; // "name:port"
    QList<QHostAddress> m_addresses; // checked, not tried yet
    enum class State { Head, Connecting, Tunnel, Rejected } m_state = State::Head;
};

class NetworkProxy::Server : public QObject {
public:
    Server(const PluginManifest &manifest, Network network)
        : pluginId(manifest.id)
        , hosts(manifest.networkHosts)
        , allHosts(manifest.allHosts)
        , network(std::move(network))
    {
    }

    QString listen(const QString &socketPath)
    {
        auto *server = new QLocalServer(this);
        server->setSocketOptions(QLocalServer::UserAccessOption);
        connect(server, &QLocalServer::newConnection, this, [this, server] {
            while (QLocalSocket *client = server->nextPendingConnection())
                accept(client);
        });
        return server->listen(socketPath) ? QString() : server->errorString();
    }

    void accept(QLocalSocket *client)
    {
        auto *connection = new Connection(this, client, this);
        connect(connection, &QObject::destroyed, this, [this] { --m_open; });
        if (++m_open > kMaxConnections)
            connection->reject("503 Service Unavailable", QStringLiteral("too many connections"));
    }

    const QString pluginId;
    const QStringList hosts;
    const bool allHosts;
    const Network network;

private:
    int m_open = 0;
};

NetworkProxy::Connection::Connection(const Server *server, QLocalSocket *client, QObject *parent)
    : QObject(parent)
    , m_server(server)
    , m_client(client)
{
    m_client->setParent(this);
    m_client->setReadBufferSize(kBufferSize);
    connect(m_client, &QLocalSocket::disconnected, this, [this] {
        if (m_state != State::Tunnel || m_upstream->state() == QAbstractSocket::UnconnectedState) {
            deleteLater();
            return;
        }
        disconnect(m_upstream, &QIODevice::readyRead, this, nullptr);
        m_upstream->write(m_client->readAll());
        m_upstream->disconnectFromHost(); // sends the rest first
    });
    connect(m_client, &QIODevice::readyRead, this, &Connection::readHead);
    // Data may have come before the connection was accepted.
    QMetaObject::invokeMethod(this, &Connection::readHead, Qt::QueuedConnection);
}

void NetworkProxy::Connection::reject(const char *status, const QString &reason)
{
    m_state = State::Rejected;
    qWarning("[plugin %s] network: refused, %s", qPrintable(m_server->pluginId),
             qPrintable(reason));
    const QByteArray body = reason.toUtf8() + '\n';
    m_client->write(QByteArray("HTTP/1.1 ") + status +
                    "\r\nContent-Type: text/plain; charset=utf-8\r\nContent-Length: " +
                    QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
    m_client->disconnectFromServer();
}

// Line by line, so that what follows the head stays in the socket for the tunnel.
void NetworkProxy::Connection::readHead()
{
    while (m_state == State::Head && m_client->canReadLine()) {
        const QByteArray line = m_client->readLine();
        m_headSize += line.size();
        if (m_headSize > kMaxHead)
            break;
        if (m_requestLine.isEmpty())
            m_requestLine = line;
        else if (line == "\r\n")
            handleRequest();
        else if (!line.endsWith("\r\n") || line.indexOf(':') < 1)
            reject("400 Bad Request", QStringLiteral("malformed request"));
    }
    if (m_state == State::Head && m_headSize + m_client->bytesAvailable() > kMaxHead)
        reject("431 Request Header Fields Too Large", QStringLiteral("the request is too long"));
}

void NetworkProxy::Connection::handleRequest()
{
    static const QRegularExpression re(
        QStringLiteral("\\A([A-Z]+) ([!-~]+) HTTP/1\\.[01]\\r\\n\\z"));
    static const QRegularExpression endsWithPort(QStringLiteral("[^:]:[0-9]{1,5}\\z"));
    const QRegularExpressionMatch match = re.match(QString::fromLatin1(m_requestLine));
    if (!match.hasMatch()) {
        reject("400 Bad Request", QStringLiteral("malformed request"));
        return;
    }
    if (match.captured(1) != QLatin1String("CONNECT")) {
        reject("405 Method Not Allowed", QStringLiteral("only CONNECT is supported"));
        return;
    }
    m_target = match.captured(2).toLower();
    if (!endsWithPort.match(m_target).hasMatch()) {
        reject("400 Bad Request", QStringLiteral("CONNECT needs host:port"));
        return;
    }
    // Apart from upper case, only the exact text of an entry counts. So no other
    // notation of a host and no IP address can match.
    if (!m_server->allHosts && !m_server->hosts.contains(m_target)) {
        reject("403 Forbidden",
               QStringLiteral("%1 is not in the host list of the plugin").arg(m_target));
        return;
    }

    m_state = State::Connecting;
    QString name = m_target.section(QLatin1Char(':'), 0, -2);
    if (name.startsWith(QLatin1Char('[')) && name.endsWith(QLatin1Char(']')))
        name = name.sliced(1, name.size() - 2); // IPv6, only with the right to all hosts
    m_server->network.resolve(name, this, [this](const QList<QHostAddress> &addresses) {
        if (addresses.isEmpty()) {
            reject("502 Bad Gateway", QStringLiteral("%1 was not found").arg(m_target));
            return;
        }
        std::copy_if(addresses.cbegin(), addresses.cend(), std::back_inserter(m_addresses),
                     isPublic);
        if (m_addresses.isEmpty())
            reject("403 Forbidden", QStringLiteral("%1 leads to a local address").arg(m_target));
        else
            connectUpstream();
    });
}

// Tries the next address.
void NetworkProxy::Connection::connectUpstream()
{
    if (m_upstream)
        m_upstream->deleteLater();
    if (m_addresses.isEmpty()) {
        reject("502 Bad Gateway", QStringLiteral("%1 cannot be reached").arg(m_target));
        return;
    }
    m_upstream = new QTcpSocket(this);
    m_upstream->setReadBufferSize(kBufferSize);
    connect(m_upstream, &QAbstractSocket::connected, this, &Connection::startTunnel);
    connect(m_upstream, &QAbstractSocket::errorOccurred, this, [this] {
        if (m_state == State::Connecting)
            connectUpstream();
    });
    const quint16 port = m_target.section(QLatin1Char(':'), -1).toUShort();
    m_server->network.connect(m_upstream, m_addresses.takeFirst(), port);
}

void NetworkProxy::Connection::startTunnel()
{
    m_state = State::Tunnel;
    m_client->write("HTTP/1.1 200 Connection established\r\n\r\n");

    const auto send = [this] {
        if (m_upstream->state() == QAbstractSocket::ConnectedState)
            pump(m_client, m_upstream);
    };
    const auto receive = [this] {
        if (m_client->state() == QLocalSocket::ConnectedState)
            pump(m_upstream, m_client);
    };
    connect(m_client, &QIODevice::readyRead, this, send);
    connect(m_upstream, &QIODevice::bytesWritten, this, send);
    connect(m_upstream, &QIODevice::readyRead, this, receive);
    connect(m_client, &QIODevice::bytesWritten, this, receive);
    connect(m_upstream, &QAbstractSocket::disconnected, this, [this] {
        if (m_client->state() == QLocalSocket::UnconnectedState) {
            deleteLater();
            return;
        }
        m_client->write(m_upstream->readAll());
        m_client->disconnectFromServer(); // sends the rest first
    });
    send();
}

NetworkProxy::Network NetworkProxy::Network::direct()
{
    return {.resolve =
                [](const QString &name, QObject *context, const Resolved &done) {
                    QHostInfo::lookupHost(name, context, [done](const QHostInfo &info) {
                        done(info.addresses());
                    });
                },
            .connect =
                [](QTcpSocket *socket, const QHostAddress &address, quint16 port) {
                    socket->connectToHost(address, port);
                }};
}

NetworkProxy::NetworkProxy(const PluginManifest &manifest, Network network)
    : m_server(new Server(manifest, std::move(network)))
{
    m_server->moveToThread(&m_thread);
    QObject::connect(&m_thread, &QThread::finished, m_server, &QObject::deleteLater);
    m_thread.start();
}

NetworkProxy::~NetworkProxy()
{
    m_thread.quit();
    m_thread.wait();
}

QString NetworkProxy::listen(const QString &socketPath)
{
    QString error;
    QMetaObject::invokeMethod(
        m_server, [this, &socketPath] { return m_server->listen(socketPath); },
        Qt::BlockingQueuedConnection, &error);
    return error;
}

void NetworkProxy::serve(qintptr socketDescriptor)
{
    QMetaObject::invokeMethod(
        m_server,
        [this, socketDescriptor] {
            auto *client = new QLocalSocket(m_server);
            client->setSocketDescriptor(socketDescriptor);
            m_server->accept(client);
        },
        Qt::BlockingQueuedConnection);
}
