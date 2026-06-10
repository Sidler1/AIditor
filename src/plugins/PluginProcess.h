#pragma once

#include <QHash>
#include <QJsonObject>
#include <QJsonValue>
#include <QObject>
#include <QProcess>

#include <functional>

#include "PluginManifest.h"

// One running plugin: a child process speaking newline-delimited JSON-RPC 2.0
// on stdin/stdout. stderr is passed through to the application log.
class PluginProcess : public QObject {
    Q_OBJECT

public:
    // error is empty on success
    using ResponseHandler = std::function<void(const QJsonValue &result, const QJsonObject &error)>;

    explicit PluginProcess(const PluginManifest &manifest, QObject *parent = nullptr);
    ~PluginProcess() override;

    const PluginManifest &manifest() const
    {
        return m_manifest;
    }
    bool isRunning() const
    {
        return m_process.state() == QProcess::Running;
    }

    // Overrides the manifest command (e.g. with a sandbox-wrapped argv).
    void setLaunchCommand(const QStringList &argv)
    {
        m_launchCommand = argv;
    }
    void setProjectRoot(const QString &path)
    {
        m_projectRoot = path;
    }
    QString projectRoot() const
    {
        return m_projectRoot;
    }

    void start();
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
    void onReadyRead();
    void handleLine(const QByteArray &line);
    void writeMessage(QJsonObject message);
    void failPendingRequests(const QString &reason);
    void notifyStopped();

    PluginManifest m_manifest;
    QStringList m_launchCommand;
    QString m_projectRoot;
    QProcess m_process;
    QByteArray m_buffer;
    qint64 m_nextId = 1;
    QHash<qint64, ResponseHandler> m_pending;
    bool m_stopNotified = true;
};
