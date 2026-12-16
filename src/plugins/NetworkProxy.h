#pragma once

#include <QHostAddress>
#include <QList>
#include <QString>
#include <QThread>

#include <functional>

class QObject;
class QTcpSocket;
struct PluginManifest;

// The only way out for a plugin in the sandbox: an HTTP proxy on a Unix socket that
// accepts CONNECT to exactly the "name:port" entries of its manifest, or to every
// host with "network": true. It resolves the name itself, refuses local addresses
// and connects to the address it checked. Everything else gets an HTTP error and a line in the log.
// The work runs on a thread of its own.
class NetworkProxy {
public:
    // The way to the outside, called on the thread of the proxy. Tests replace it.
    struct Network {
        using Resolved = std::function<void(const QList<QHostAddress> &addresses)>;
        // Calls done later or at once, but not after the context is gone.
        std::function<void(const QString &name, QObject *context, const Resolved &done)> resolve;
        std::function<void(QTcpSocket *socket, const QHostAddress &address, quint16 port)> connect;

        static Network direct();
    };

    explicit NetworkProxy(const PluginManifest &manifest, Network network = Network::direct());
    // Ends all connections and removes the socket.
    ~NetworkProxy();
    Q_DISABLE_COPY_MOVE(NetworkProxy)

    // Creates the socket, which only this user can open. Call it once. Returns what
    // went wrong, or an empty string.
    QString listen(const QString &socketPath);
    // Serves a Unix socket that is connected already, and takes it over.
    void serve(qintptr socketDescriptor);

private:
    class Server;
    class Connection;

    QThread m_thread;
    Server *m_server; // lives on m_thread
};
