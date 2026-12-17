// Tests for the way of a plugin to the network: the arguments for bwrap, the relay
// aiditor-netbridge, and the proxy that a plugin process brings along. Also for the
// paths that would lead around the proxy. Only realSandboxReachesOnlyListedHosts uses
// the real bwrap.
#include "GrantedFolder.h"
#include "UnixSockets.h"
#include "plugins/HostServices.h"
#include "plugins/NetworkProxy.h"
#include "plugins/PermissionDialog.h"
#include "plugins/PluginHost.h"
#include "plugins/PluginManifest.h"
#include "plugins/PluginProcess.h"
#include "plugins/PluginSandbox.h"

#include <QtTest>

#include <QLabel>
#include <QLocalServer>
#include <QLocalSocket>
#include <QTcpServer>
#include <QTcpSocket>

namespace {

const QString kPlugin = QStringLiteral("demo");

void writeFile(const QString &path, const QByteArray &content)
{
    QFile file(path);
    QVERIFY2(file.open(QIODevice::WriteOnly | QIODevice::Truncate), qPrintable(path));
    file.write(content);
}

// The position right behind these arguments, which follow each other, or -1.
qsizetype endOf(const QStringList &arguments, const QStringList &part)
{
    for (qsizetype i = 0; i + part.size() <= arguments.size(); ++i) {
        if (arguments.mid(i, part.size()) == part)
            return i + part.size();
    }
    return -1;
}

QString freePort()
{
    QTcpServer server;
    server.listen(QHostAddress::LocalHost);
    return QString::number(server.serverPort());
}

struct FakeServices : HostServices {
    QStringList messages;

    QString projectRootPath() const override
    {
        return {};
    }
    QString activeFilePath() const override
    {
        return {};
    }
    QString activeFileText() const override
    {
        return {};
    }
    QString selectedText() const override
    {
        return {};
    }
    void insertAtCursor(const QString &) override {}
    void showMessage(const QString &text) override
    {
        messages << text;
    }
};

// Connects through a proxy and prints the first line of each answer. %1 is how to
// connect to the proxy, %2 the list of targets.
const char kAskProxy[] = R"(
import os, socket, sys
def ask(target):
    %1
    s.sendall(("CONNECT %s HTTP/1.1\r\n\r\n" % target).encode())
    return s.makefile().readline().strip()
)";

} // namespace

class TstPluginSandbox : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void cleanup();

    void networkedPluginGetsTheProxy_data();
    void networkedPluginGetsTheProxy();
    void noProxyWithoutTheRight();
    void dialogWarnsOnlyWithoutSandbox();
    void socketFoldersAreNotMounted();
    void languageServerKeepsItsFolders();

    void pathToSocketsKeepsThePluginFromStarting_data();
    void pathToSocketsKeepsThePluginFromStarting();
    void harmlessPathsReachTheSandbox();

    void bridgeRunsTheCommand();
    void bridgeNeedsItsPort();
    void bridgeConnectsToTheSocket();

    void processBringsItsProxy();
    void failedProxyKeepsThePluginFromStarting();
    void realSandboxReachesOnlyListedHosts();

private:
    // Writes the plugin and returns its manifest.
    PluginManifest writePlugin(const QJsonValue &network, const QJsonArray &command,
                               const QJsonArray &paths = {});
    // Puts this script in the place of bwrap.
    void replaceBwrap(const QByteArray &script);

    const QString m_bridge = QCoreApplication::applicationDirPath() + "/aiditor-netbridge";
    QByteArray m_realPath;
    std::unique_ptr<QTemporaryDir> m_dir;
};

void TstPluginSandbox::initTestCase()
{
    m_realPath = qgetenv("PATH");
    QCoreApplication::setOrganizationName("AIditorTest");
    QCoreApplication::setApplicationName("tst_pluginsandbox");
}

void TstPluginSandbox::init()
{
    // Neither read nor change the settings, notes and plugins of the user.
    m_dir = std::make_unique<QTemporaryDir>();
    QVERIFY(m_dir->isValid());
    const QByteArray path = QFile::encodeName(m_dir->path());
    for (const char *name : {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_RUNTIME_DIR"})
        qputenv(name, path);
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_dir->path());
    qputenv("AIDITOR_PLUGIN_PATH", path + "/plugins");
    QVERIFY(QDir(m_dir->path()).mkpath("plugins/demo"));
}

void TstPluginSandbox::cleanup()
{
    qputenv("PATH", m_realPath);
    m_dir.reset();
}

PluginManifest TstPluginSandbox::writePlugin(const QJsonValue &network, const QJsonArray &command,
                                             const QJsonArray &paths)
{
    const QString path = m_dir->filePath("plugins/demo/plugin.json");
    writeFile(path, QJsonDocument(QJsonObject{{"id", kPlugin},
                                              {"name", "Demo"},
                                              {"command", command},
                                              {"paths", paths},
                                              {"network", network}})
                        .toJson());
    return PluginManifest::fromFile(path);
}

void TstPluginSandbox::replaceBwrap(const QByteArray &script)
{
    const QString path = m_dir->filePath("bin/bwrap");
    QVERIFY(QDir(m_dir->path()).mkpath("bin"));
    writeFile(path, script);
    QVERIFY(QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
    qputenv("PATH", QFile::encodeName(m_dir->filePath("bin")) + ':' + m_realPath);
}

// Arguments for bwrap ---------------------------------------------------------

void TstPluginSandbox::networkedPluginGetsTheProxy_data()
{
    QTest::addColumn<QJsonValue>("network");
    QTest::newRow("hosts") << QJsonValue(QJsonObject{{"hosts", QJsonArray{"api.example.org"}}});
    QTest::newRow("all hosts") << QJsonValue(true);
}

void TstPluginSandbox::networkedPluginGetsTheProxy()
{
    QFETCH(QJsonValue, network);
    const PluginManifest manifest = writePlugin(network, {"run", "me"});
    QVERIFY(manifest.isValid());
    const QString folder = "/srv/project";
    const QString socket = folder + "/proxy";
    // The folder around the socket is granted, so a later mount could hide it.
    const QStringList args = PluginSandbox::wrap(manifest, folder, {folder}, socket);

    QVERIFY(!args.contains("--share-net"));
    QVERIFY(args.contains("--unshare-net"));
    const qsizetype socketMount = endOf(args, {"--ro-bind", socket, socket});
    QVERIFY(socketMount > args.lastIndexOf("--bind-try"));
    QVERIFY(socketMount > args.lastIndexOf("--tmpfs"));
    QVERIFY(endOf(args, {"--ro-bind", m_bridge, m_bridge}) > args.lastIndexOf("--tmpfs"));
    for (const char *name : {"HTTPS_PROXY", "https_proxy", "HTTP_PROXY", "http_proxy"})
        QVERIFY2(endOf(args, {"--setenv", name, "http://127.0.0.1:3128"}) > 0, name);
    for (const char *name : {"NO_PROXY", "no_proxy"})
        QVERIFY2(endOf(args, {"--setenv", name, ""}) > 0, name);
    // The relay listens where the variables point to, and starts the plugin.
    QCOMPARE(endOf(args, {"--chdir", manifest.directory, m_bridge, "3128", socket, "run", "me"}),
             args.size());
}

void TstPluginSandbox::noProxyWithoutTheRight()
{
    const QString socket = m_dir->filePath("proxy");
    const PluginManifest manifest = writePlugin(false, {"run", "me"});
    QVERIFY(manifest.isValid());
    const QStringList args = PluginSandbox::wrap(manifest, QString(), {}, socket);
    QVERIFY(args.contains("--unshare-all"));
    QVERIFY(!args.contains(socket));
    QVERIFY(!args.contains(m_bridge));
    QVERIFY(!args.contains("--setenv"));
    QCOMPARE(endOf(args, {"--chdir", manifest.directory, "run", "me"}), args.size());
}

void TstPluginSandbox::dialogWarnsOnlyWithoutSandbox()
{
    const PluginManifest manifest =
        writePlugin(QJsonObject{{"hosts", QJsonArray{"api.example.org"}}}, {"run"});
    for (const bool sandboxed : {true, false}) {
        const PermissionDialog dialog(manifest, {}, sandboxed);
        QStringList texts;
        for (const QLabel *label : dialog.findChildren<QLabel *>())
            texts << label->text();
        QCOMPARE(texts.filter("cannot enforce this list of servers").size(), sandboxed ? 0 : 1);
    }
}

// Paths to sockets of the host --------------------------------------------------

void TstPluginSandbox::socketFoldersAreNotMounted()
{
    qputenv("XDG_RUNTIME_DIR", "/srv/runtime");
    const QTemporaryDir dir(grantedFolderTemplate());
    QVERIFY(dir.isValid());
    const QString link = dir.filePath("link");
    // It becomes a link after the manifest was read.
    const PluginManifest manifest = writePlugin(true, {"run"}, {"/opt/a:ro", link});
    QCOMPARE(manifest.error, QString());
    QVERIFY(QFile::link("/run", link));

    const QStringList refused{"/run", "/var/run", "/run/dbus", "/", "/srv/runtime", "/srv"};
    for (const QString &path : QStringList{link} + refused) {
        QTest::ignoreMessage(QtWarningMsg,
                             QRegularExpression("^\\[plugin demo\\] not mounted: path '" +
                                                QRegularExpression::escape(path) + "' "));
    }
    const QString socket = "/srv/runtime/aiditor-x/proxy";
    const QStringList args =
        PluginSandbox::wrap(manifest, QString(), refused + QStringList{"/opt/b"}, socket);
    for (const QString &path : QStringList{link} + refused)
        QVERIFY2(!args.contains(path), qPrintable(path));
    QVERIFY(endOf(args, {"--ro-bind-try", "/opt/a", "/opt/a"}) > 0);
    QVERIFY(endOf(args, {"--bind-try", "/opt/b", "/opt/b"}) > 0);
    // The socket of its own proxy does not come from a granted path.
    QVERIFY(endOf(args, {"--ro-bind", socket, socket}) > 0);
}

void TstPluginSandbox::languageServerKeepsItsFolders()
{
    PluginManifest server; // as LspClient makes it, without an id
    server.directory = "/srv/project";
    server.command = QStringList{"server"};
    server.sandboxPaths = QStringList{"/run/current-system/sw:ro"};
    const QString folder = "/run/current-system/sw";
    QVERIFY(endOf(PluginSandbox::wrap(server, QString(), {}), {"--ro-bind-try", folder, folder}) >
            0);
}

void TstPluginSandbox::pathToSocketsKeepsThePluginFromStarting_data()
{
    QTest::addColumn<QString>("declared"); // in the manifest
    QTest::addColumn<QString>("added");    // in the settings
    QTest::addColumn<QString>("target");   // of "link", which appears after the manifest was read

    QTest::newRow("manifest: link to /run") << "link" << "" << "/run";
    QTest::newRow("manifest: link to XDG_RUNTIME_DIR") << "link" << "" << "/usr/share";
    QTest::newRow("settings: /run") << "" << "/run" << "";
    QTest::newRow("settings: /var/run") << "" << "/var/run" << "";
    QTest::newRow("settings: inside /run") << "" << "/run/dbus:ro" << "";
    QTest::newRow("settings: root") << "" << "/" << "";
    QTest::newRow("settings: XDG_RUNTIME_DIR") << "" << "/usr/share" << "";
    QTest::newRow("settings: link to /run") << "" << "link" << "/run";
}

void TstPluginSandbox::pathToSocketsKeepsThePluginFromStarting()
{
    QFETCH(QString, declared);
    QFETCH(QString, added);
    QFETCH(QString, target);
    const QTemporaryDir dir(grantedFolderTemplate());
    QVERIFY(dir.isValid());
    const QString link = dir.filePath("link");
    for (QString *path : {&declared, &added}) {
        if (*path == "link")
            *path = link;
    }
    qputenv("XDG_RUNTIME_DIR", "/usr/share"); // a folder that exists and is not in /run
    const QString marker = m_dir->filePath("started");
    replaceBwrap("#!/bin/sh\necho > '" + QFile::encodeName(marker) + "'\n");
    const PluginManifest manifest =
        writePlugin(false, {"true"}, declared.isEmpty() ? QJsonArray{} : QJsonArray{declared});
    QCOMPARE(manifest.error, QString());
    QSettings().setValue("plugins/demo/approvedPermissions", manifest.grants());
    if (!added.isEmpty())
        PluginSandbox::setUserExtraPaths({"/opt/harmless", added});

    FakeServices services;
    PluginHost host(&services);
    host.discoverPlugins();
    if (!target.isEmpty())
        QVERIFY(QFile::link(target, link));
    const QString refused = "path '" + (declared.isEmpty() ? added : declared) + "' ";
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("^\\[plugin demo\\] " +
                                                          QRegularExpression::escape(refused)));
    QVERIFY(!host.startPlugin(kPlugin, nullptr));
    QVERIFY(!host.runningPlugin(kPlugin));
    QVERIFY(!QFile::exists(marker));
    QCOMPARE(services.messages.size(), 1);
    const QString message = services.messages.first();
    QVERIFY2(message.startsWith("Demo cannot start: " + refused), qPrintable(message));
    // Where to remove it.
    QCOMPARE(message.contains("Additional allowed paths"), declared.isEmpty());
}

void TstPluginSandbox::harmlessPathsReachTheSandbox()
{
    const QString file = m_dir->filePath("arguments");
    replaceBwrap("#!/bin/sh\nprintf '%s\\n' \"$@\" > '" + QFile::encodeName(file) + "'\n");
    const PluginManifest manifest = writePlugin(false, {"true"}, {"/opt/a:ro"});
    QSettings().setValue("plugins/demo/approvedPermissions", manifest.grants());
    PluginSandbox::setUserExtraPaths({"/opt/b"});

    FakeServices services;
    PluginHost host(&services);
    host.discoverPlugins();
    QVERIFY(host.startPlugin(kPlugin, nullptr));
    QTRY_VERIFY(!host.runningPlugin(kPlugin)); // it ended, so the file is complete
    QCOMPARE(services.messages, QStringList());
    QFile written(file);
    QVERIFY(written.open(QIODevice::ReadOnly));
    const QStringList args = QString::fromUtf8(written.readAll()).split('\n');
    QVERIFY(endOf(args, {"--ro-bind-try", "/opt/a", "/opt/a"}) > 0);
    QVERIFY(endOf(args, {"--bind-try", "/opt/b", "/opt/b"}) > 0);
}

// The relay -------------------------------------------------------------------

void TstPluginSandbox::bridgeRunsTheCommand()
{
    QProcess bridge;
    bridge.start(m_bridge, {freePort(), m_dir->filePath("proxy"), "/bin/sh", "-c",
                            "read line; echo \"got $line\"; exit 3"});
    bridge.write("hello\n");
    QVERIFY(bridge.waitForFinished());
    QCOMPARE(bridge.readAllStandardOutput(), "got hello\n");
    QCOMPARE(bridge.exitStatus(), QProcess::NormalExit);
    QCOMPARE(bridge.exitCode(), 3);
}

void TstPluginSandbox::bridgeNeedsItsPort()
{
    QTcpServer other;
    QVERIFY(other.listen(QHostAddress::LocalHost));
    QProcess bridge;
    bridge.start(m_bridge, {QString::number(other.serverPort()), m_dir->filePath("proxy"),
                            "/bin/sh", "-c", "echo started"});
    QVERIFY(bridge.waitForFinished());
    QCOMPARE(bridge.exitCode(), 1);
    QCOMPARE(bridge.readAllStandardOutput(), "");
    QVERIFY(bridge.readAllStandardError().startsWith("aiditor-netbridge: listen: "));
}

void TstPluginSandbox::bridgeConnectsToTheSocket()
{
    if (!mayCreateUnixSockets())
        QSKIP("Unix sockets are not allowed here");
    QLocalServer proxy;
    QVERIFY(proxy.listen(m_dir->filePath("proxy")));
    const QString port = freePort();
    QProcess bridge;
    bridge.start(m_bridge, {port, proxy.fullServerName(), "/bin/sh", "-c", "echo ready; read x"});
    QTRY_COMPARE(bridge.bytesAvailable(), 6); // and so is the port

    // More than all buffers hold.
    const QByteArray data = QByteArray("0123456789abcde\n").repeated(256 * 1024);
    std::vector<std::unique_ptr<QTcpSocket>> clients;
    QList<QLocalSocket *> ends;
    for (int i = 0; i < 2; ++i) {
        clients.push_back(std::make_unique<QTcpSocket>());
        clients.back()->connectToHost(QHostAddress::LocalHost, port.toUShort());
        QTRY_VERIFY(proxy.hasPendingConnections());
        ends << proxy.nextPendingConnection();
    }
    clients[0]->write(data);
    ends[1]->write(data);
    QTRY_COMPARE(ends[0]->bytesAvailable(), data.size());
    QTRY_COMPARE(clients[1]->bytesAvailable(), data.size());
    QVERIFY(ends[0]->readAll() == data);
    QVERIFY(clients[1]->readAll() == data);

    // The end of one side reaches the other.
    clients[0]->disconnectFromHost();
    QTRY_COMPARE(ends[0]->state(), QLocalSocket::UnconnectedState);
    ends[1]->disconnectFromServer();
    QTRY_COMPARE(clients[1]->state(), QAbstractSocket::UnconnectedState);

    bridge.write("\n");
    QVERIFY(bridge.waitForFinished());
}

// The whole way ---------------------------------------------------------------

void TstPluginSandbox::processBringsItsProxy()
{
    if (!mayCreateUnixSockets())
        QSKIP("Unix sockets are not allowed here");
    // In place of bwrap: asks at the socket that should be mounted, then stays.
    replaceBwrap("#!" PYTHON3_EXECUTABLE +
                 QByteArray(kAskProxy).replace("%1", "s = socket.socket(socket.AF_UNIX); "
                                                     "s.connect(path)") +
                 R"(
import json
path = sys.argv[sys.argv.index("3128") + 1]
print(json.dumps({"method": "answer", "params": {"path": path, "line": ask("b.example.org:443")}}))
sys.stdout.flush()
sys.stdin.read()
)");
    const PluginManifest manifest =
        writePlugin(QJsonObject{{"hosts", QJsonArray{"a.example.org"}}}, {"true"});
    QSettings().setValue("plugins/demo/approvedPermissions", manifest.grants());
    PluginHost host(nullptr);
    host.discoverPlugins();
    QTest::ignoreMessage(QtWarningMsg, "[plugin demo] network: refused, b.example.org:443 is not "
                                       "in the host list of the plugin");
    QVERIFY(host.startPlugin(kPlugin, nullptr));
    QSignalSpy answers(host.runningPlugin(kPlugin), &PluginProcess::notificationReceived);
    QTRY_COMPARE(answers.size(), 1);
    const QJsonObject answer = answers.at(0).at(1).toJsonObject();
    QCOMPARE(answer["line"].toString(), "HTTP/1.1 403 Forbidden");

    // It ends with the plugin.
    const QString path = answer["path"].toString();
    QVERIFY(path.startsWith(m_dir->path()));
    QVERIFY(QFile::exists(path));
    host.stopPlugin(kPlugin);
    QTRY_VERIFY(!QFile::exists(QFileInfo(path).path()));
}

void TstPluginSandbox::failedProxyKeepsThePluginFromStarting()
{
    const QString marker = m_dir->filePath("started");
    replaceBwrap("#!/bin/sh\necho > '" + QFile::encodeName(marker) + "'\n");
    // Too long for the path of a socket.
    const QString runtime = m_dir->filePath(QString(120, 'x'));
    QVERIFY(QDir().mkpath(runtime));
    QVERIFY(QFile::setPermissions(runtime, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
    qputenv("XDG_RUNTIME_DIR", QFile::encodeName(runtime));
    const PluginManifest manifest =
        writePlugin(QJsonObject{{"hosts", QJsonArray{"a.example.org"}}}, {"true"});
    QSettings().setValue("plugins/demo/approvedPermissions", manifest.grants());

    PluginHost host(nullptr);
    host.discoverPlugins();
    QTest::ignoreMessage(QtWarningMsg,
                         QRegularExpression("^\\[plugin demo\\] no network proxy: ."));
    QVERIFY(!host.startPlugin(kPlugin, nullptr));
    QVERIFY(!host.runningPlugin(kPlugin));
    QVERIFY(!QFile::exists(marker));
    QCOMPARE(QDir(runtime).entryList(QDir::AllEntries | QDir::NoDotAndDotDot), QStringList());
}

// Needs a system where bwrap may create a sandbox with a network of its own.
void TstPluginSandbox::realSandboxReachesOnlyListedHosts()
{
    QProcess probe;
    probe.start("bwrap", {"--unshare-all", "--ro-bind", "/", "/", "true"});
    if (!probe.waitForFinished() || probe.exitStatus() != QProcess::NormalExit ||
        probe.exitCode() != 0)
        QSKIP("bubblewrap is missing or may not create a sandbox here");
    if (!mayCreateUnixSockets())
        QSKIP("Unix sockets are not allowed here");

    QTcpServer server; // the listed host, and a service of this machine
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const quint16 port = server.serverPort();
    const QByteArray script =
        QByteArray(kAskProxy).replace(
            "%1", "host, port = os.environ['HTTPS_PROXY'].removeprefix('http://').split(':'); "
                  "s = socket.create_connection((host, int(port)))") +
        "print(ask('a.example.org:443'))\n"
        "print(ask('b.example.org:443'))\n"
        "try:\n"
        "    socket.create_connection(('127.0.0.1', " +
        QByteArray::number(port) +
        "))\n"
        "    print('direct connection')\n"
        "except OSError:\n"
        "    print('no direct connection')\n";
    const PluginManifest manifest = writePlugin(QJsonObject{{"hosts", QJsonArray{"a.example.org"}}},
                                                {"python3", "-c", QString::fromUtf8(script)});
    QVERIFY(manifest.isValid());

    NetworkProxy proxy(manifest, {.resolve =
                                      [](const QString &, QObject *, const auto &done) {
                                          done({QHostAddress("203.0.113.7")}); // any public one
                                      },
                                  .connect =
                                      [port](QTcpSocket *socket, const QHostAddress &, quint16) {
                                          socket->connectToHost(QHostAddress::LocalHost, port);
                                      }});
    const QString socket = m_dir->filePath("proxy");
    QCOMPARE(proxy.listen(socket), QString());
    QTest::ignoreMessage(QtWarningMsg, "[plugin demo] network: refused, b.example.org:443 is not "
                                       "in the host list of the plugin");

    QStringList args = PluginSandbox::wrap(manifest, QString(), {}, socket);
    QProcess plugin;
    plugin.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    plugin.start(args.takeFirst(), args);
    QVERIFY(plugin.waitForFinished());
    QCOMPARE(plugin.readAllStandardOutput(), "HTTP/1.1 200 Connection established\n"
                                             "HTTP/1.1 403 Forbidden\n"
                                             "no direct connection\n");
    QCOMPARE(plugin.exitCode(), 0);
}

QTEST_MAIN(TstPluginSandbox)
#include "tst_pluginsandbox.moc"
