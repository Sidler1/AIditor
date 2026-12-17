#pragma once

#include <QHash>
#include <QJsonObject>
#include <QJsonValue>
#include <QObject>
#include <QProcess>
#include <QTimer>

#include <functional>
#include <memory>

#include "PluginManifest.h"

class NetworkProxy;
class QDeadlineTimer;
class QTemporaryDir;

// One running plugin: a child process speaking newline-delimited JSON-RPC 2.0
// on stdin/stdout. stderr is passed through to the application log.
class PluginProcess : public QObject {
    Q_OBJECT
    friend class TstPluginProcess; // lowers the limits and watches the buffer

public:
    // Longest line from a plugin, with its newline. Longer ones are dropped.
    static constexpr qsizetype kMaxLineLength = 16 * 1024 * 1024;

    // error is empty on success
    using ResponseHandler = std::function<void(const QJsonValue &result, const QJsonObject &error)>;

    explicit PluginProcess(const PluginManifest &manifest, QObject *parent = nullptr);
    ~PluginProcess() override;

    const PluginManifest &manifest() const
    {
        return m_manifest;
    }
    // False from stop() on, although the process may take a moment to end.
    bool isRunning() const
    {
        return m_process.state() == QProcess::Running && !m_stopping;
    }
    bool isStopping() const
    {
        return m_stopping;
    }

    // Runs the command in the sandbox, which shows the project root set before. A
    // plugin with a network right gets a proxy that lives as long as this object.
    // Returns why that is not possible, or an empty string.
    QString useSandbox(const QStringList &extraPaths);
    void setProjectRoot(const QString &path)
    {
        m_projectRoot = path;
    }
    QString projectRoot() const
    {
        return m_projectRoot;
    }

    // Does nothing until the process has ended, also while it is stopping. To
    // start it again, wait for stopped().
    void start();
    // Asks the process to end and returns at once; stopped() follows. If it does
    // not end in time, it is killed. Only the destructor waits for it.
    void stop();

    qint64 sendRequest(const QString &method, const QJsonObject &params,
                       ResponseHandler onResponse);
    void sendNotification(const QString &method, const QJsonObject &params);
    void respond(const QJsonValue &id, const QJsonValue &result);
    void respondError(const QJsonValue &id, int code, const QString &message);

signals:
    void started();
    void stopped();
    // Request from the plugin that needs a host-side answer (has an id).
    void requestReceived(const QJsonObject &message);
    void notificationReceived(const QString &method, const QJsonObject &params);

private:
    void handleLines(QDeadlineTimer deadline);
    void dropOversizedLine();
    void handleLine(const QByteArray &line);
    void writeMessage(QJsonObject message);
    void failPendingRequests(const QString &reason);
    void notifyStopped();

    PluginManifest m_manifest;
    QStringList m_launchCommand;
    QString m_projectRoot;
    std::unique_ptr<QTemporaryDir> m_proxyFolder; // has only the socket
    std::unique_ptr<NetworkProxy> m_proxy;
    QProcess m_process;
    QTimer m_killTimer; // active while the process may still end by itself
    bool m_stopping = false;
    QTimer m_nextSlice; // active while lines wait for the event loop
    QByteArray m_buffer;
    qsizetype m_maxLineLength = kMaxLineLength;
    bool m_discarding = false; // until the end of an oversized line
    int m_oversizedLines = 0;  // in a row
    qint64 m_nextId = 1;
    QHash<qint64, ResponseHandler> m_pending;
    bool m_stopNotified = true;
};
