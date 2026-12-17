// Tests for PluginManifest: hasSafeId, the install-time check that stops a
// plugin id like "../../autostart" from escaping the install root, and the
// rights a manifest may ask for (docs/features/plugin-permissions.md).
#include <QtTest>

#include "GrantedFolder.h"
#include "plugins/PluginManifest.h"
#include "plugins/PluginSandbox.h"

namespace {

// A manifest file whose rights are `members`, e.g. R"("network": true)".
PluginManifest parse(const QString &members)
{
    QTemporaryDir dir;
    QFile file(dir.filePath(QStringLiteral("plugin.json")));
    if (!file.open(QIODevice::WriteOnly))
        return {};
    file.write(R"({"id": "p", "name": "P", "command": ["true"])");
    if (!members.isEmpty())
        file.write(", " + members.toUtf8());
    file.write("}");
    file.close();
    return PluginManifest::fromFile(file.fileName());
}

QString hosts(int count)
{
    QStringList list;
    for (int i = 0; i < count; ++i)
        list << QStringLiteral("\"h%1.example.org\"").arg(i);
    return QStringLiteral(R"("network": {"hosts": [%1]})").arg(list.join(QLatin1Char(',')));
}

} // namespace

class TstManifest : public QObject {
    Q_OBJECT

private slots:
    void safeIds_data();
    void safeIds();
    void acceptsRights_data();
    void acceptsRights();
    void refusesRights_data();
    void refusesRights();
    void refusesPathsToSockets_data();
    void refusesPathsToSockets();
    void refusesLinksToSockets();
    void refusesUnreadableFile();
    void noRightSharesTheNetwork_data();
    void noRightSharesTheNetwork();
    void assistantOnlyReadsTheProject();
    void grantedPathsDoNotOpenTheProject();
    void codeclaudeManifest();
};

void TstManifest::safeIds_data()
{
    QTest::addColumn<QString>("id");
    QTest::addColumn<bool>("ok");

    QTest::newRow("simple") << QStringLiteral("codeclaude") << true;
    QTest::newRow("dots-dashes-underscores") << QStringLiteral("a.b-c_1") << true;
    QTest::newRow("traversal") << QStringLiteral("../../autostart") << false;
    QTest::newRow("slash") << QStringLiteral("a/b") << false;
    QTest::newRow("dotdot") << QStringLiteral("..") << false;
    QTest::newRow("dot") << QStringLiteral(".") << false;
    QTest::newRow("empty") << QString() << false;
    QTest::newRow("embedded-newline") << QStringLiteral("a\n..") << false;
    QTest::newRow("space") << QStringLiteral("a b") << false;
    QTest::newRow("unicode-line-sep") << (QStringLiteral("a") + QChar(0x2028)) << false;
}

void TstManifest::safeIds()
{
    QFETCH(QString, id);
    QFETCH(bool, ok);
    PluginManifest m;
    m.id = id;
    QCOMPARE(m.hasSafeId(), ok);
}

void TstManifest::acceptsRights_data()
{
    QTest::addColumn<QString>("members");
    QTest::addColumn<QStringList>("grants"); // what the user has to confirm

    QTest::newRow("none") << "" << QStringList{};
    QTest::newRow("empty lists") << R"("permissions": [], "paths": [])" << QStringList{};
    QTest::newRow("assistant")
        << R"("permissions": ["assistant.context", "assistant.edit", "assistant.memory"])"
        << QStringList{"assistant.context", "assistant.edit", "assistant.memory"};
    QTest::newRow("assistant without project")
        << R"("assistant": {"protocol": 1, "tools": true, "conversations": true})" << QStringList{};
    QTest::newRow("assistant that reads the project")
        << R"("assistant": {"protocol": 1, "workspace": "read"})" << QStringList{"workspace:read"};
    QTest::newRow("editor") << R"("permissions": ["editor.read", "editor.write", "ui"])"
                            << QStringList{"editor.read", "editor.write", "ui"};
    QTest::newRow("repeated") << R"("permissions": ["ui", "ui"])" << QStringList{"ui"};
    QTest::newRow("paths") << R"("paths": ["~/.x", "/opt/y:ro"])"
                           << QStringList{"path:~/.x", "path:/opt/y:ro"};
    QTest::newRow("no network") << R"("network": false)" << QStringList{};
    QTest::newRow("all hosts") << R"("network": true)" << QStringList{"network"};
    QTest::newRow("hosts") << R"("network": {"hosts": ["api.anthropic.com", "example.org:8443"]})"
                           << QStringList{"network:api.anthropic.com:443",
                                          "network:example.org:8443"};
    QTest::newRow("same host twice")
        << R"("network": {"hosts": ["example.org", "example.org:443"]})"
        << QStringList{"network:example.org:443"};
    QTest::newRow("digits and punycode")
        << R"("network": {"hosts": ["1.2.3.4.nip.io", "xn--bcher-kva.example"]})"
        << QStringList{"network:1.2.3.4.nip.io:443", "network:xn--bcher-kva.example:443"};
    QTest::newRow("highest port") << R"("network": {"hosts": ["example.org:65535"]})"
                                  << QStringList{"network:example.org:65535"};
    QTest::newRow("only hosts of the user")
        << R"("network": {"hosts": [], "userHosts": true})" << QStringList{};
    QTest::newRow("assistant protocol with hosts")
        << R"("assistant": {"protocol": 1}, "network": {"hosts": ["example.org"]})"
        << QStringList{"network:example.org:443"};
}

void TstManifest::acceptsRights()
{
    QFETCH(QString, members);
    QFETCH(QStringList, grants);
    const PluginManifest manifest = parse(members);
    QCOMPARE(manifest.error, QString());
    QVERIFY(manifest.isValid());
    QCOMPARE(manifest.grants(), grants);
}

void TstManifest::refusesRights_data()
{
    QTest::addColumn<QString>("members");

    QTest::newRow("unknown permission") << R"("permissions": ["ui", "editor.admin"])";
    QTest::newRow("permission in other case") << R"("permissions": ["Editor.read"])";
    QTest::newRow("permission wildcard") << R"("permissions": ["*"])";
    QTest::newRow("network as permission") << R"("permissions": ["network"])";
    QTest::newRow("permission is a number") << R"("permissions": ["ui", 1])";
    QTest::newRow("permissions is a string") << R"("permissions": "ui")";
    QTest::newRow("path is an object") << R"("paths": [{}])";
    QTest::newRow("paths is a string") << R"("paths": "~")";

    QTest::newRow("network is a string") << R"("network": "example.org")";
    QTest::newRow("network is a list") << R"("network": ["example.org"])";
    QTest::newRow("network is null") << R"("network": null)";
    QTest::newRow("no hosts") << R"("network": {})";
    QTest::newRow("empty hosts") << R"("network": {"hosts": []})";
    QTest::newRow("hosts is true") << R"("network": {"hosts": true})";
    QTest::newRow("host is a number") << R"("network": {"hosts": [1]})";
    QTest::newRow("unknown key") << R"("network": {"hosts": ["example.org"], "all": true})";
    QTest::newRow("userHosts is a string")
        << R"("network": {"hosts": ["example.org"], "userHosts": "yes"})";
    QTest::newRow("21 hosts") << hosts(21);

    const QString longLabel(64, QLatin1Char('a'));
    const QString longName = QStringLiteral("abcdefghi.").repeated(26) + QStringLiteral("org");
    for (const QString &host : {QStringLiteral("*"),
                                QStringLiteral("*.example.org"),
                                QStringLiteral("127.0.0.1"),
                                QStringLiteral("127.1"),
                                QStringLiteral("0x7f.0x1"),
                                QStringLiteral("[::1]"),
                                QStringLiteral("::1"),
                                QStringLiteral("localhost"),
                                QStringLiteral("localhost:11434"),
                                QStringLiteral("Example.org"),
                                QStringLiteral("example.org."),
                                QStringLiteral(".example.org"),
                                QStringLiteral("a..example.org"),
                                QStringLiteral("-a.example.org"),
                                QStringLiteral("a_b.example.org"),
                                QStringLiteral("https://example.org"),
                                QStringLiteral("example.org/path"),
                                QStringLiteral("user@example.org"),
                                QStringLiteral(" example.org"),
                                QStringLiteral("example.org\\n"),
                                QStringLiteral("b\u00fccher.example"),
                                QStringLiteral("example.org:"),
                                QStringLiteral("example.org:0"),
                                QStringLiteral("example.org:065"),
                                QStringLiteral("example.org:65536"),
                                QStringLiteral("example.org:*"),
                                QString(),
                                longLabel + QStringLiteral(".org"),
                                longName}) {
        QTest::addRow("host '%s'", qPrintable(host.left(40)))
            << QStringLiteral(R"("network": {"hosts": ["example.org", "%1"]})").arg(host);
    }

    for (const char *assistant :
         {"true", "{}", R"({"protocol": 2})", R"({"protocol": "1"})",
          R"({"protocol": 1, "workspace": "write"})", R"({"protocol": 1, "workspace": true})",
          R"({"protocol": 1, "tools": "yes"})"}) {
        QTest::addRow("assistant %s", assistant)
            << QStringLiteral(R"("assistant": %1)").arg(QLatin1String(assistant));
    }
    QTest::newRow("assistant protocol: all hosts")
        << R"("assistant": {"protocol": 1}, "network": true)";
    QTest::newRow("assistant protocol: editor.read")
        << R"("assistant": {"protocol": 1}, "permissions": ["editor.read"])";
    QTest::newRow("assistant protocol: editor.write")
        << R"("assistant": {"protocol": 1}, "permissions": ["editor.write"])";
}

void TstManifest::refusesRights()
{
    QFETCH(QString, members);
    const PluginManifest manifest = parse(members);
    QCOMPARE(manifest.id, QStringLiteral("p")); // the file itself was read
    QVERIFY(!manifest.isValid());
    QVERIFY(!manifest.error.isEmpty());
}

void TstManifest::refusesPathsToSockets_data()
{
    QTest::addColumn<QString>("path");
    QTest::addColumn<QString>("reason"); // what the error names besides the path

    QTest::newRow("/run") << "/run" << "reaches /run,";
    QTest::newRow("/run read-only") << "/run:ro" << "reaches /run,";
    QTest::newRow("/run in other words") << "/opt/..//run/" << "reaches /run,";
    QTest::newRow("inside /run") << "/run/docker.sock" << "reaches /run,";
    QTest::newRow("/var/run") << "/var/run" << "reaches /";
    QTest::newRow("inside /var/run") << "/var/run/dbus" << "reaches /";
    QTest::newRow("parent of /var/run") << "/var" << "reaches /var/run,";
    QTest::newRow("root") << "/" << "reaches /run,";
    QTest::newRow("XDG_RUNTIME_DIR") << "/srv/runtime/1000" << "reaches /srv/runtime/1000,";
    QTest::newRow("inside XDG_RUNTIME_DIR")
        << "/srv/runtime/1000/bus" << "reaches /srv/runtime/1000,";
    QTest::newRow("parent of XDG_RUNTIME_DIR") << "/srv:ro" << "reaches /srv/runtime/1000,";
    // bwrap would look for these in the root folder.
    QTest::newRow("relative") << "run" << "must be absolute";
    QTest::newRow("home of another user") << "~x/y" << "must be absolute";
    QTest::newRow("only a suffix") << ":ro" << "must be absolute";
}

void TstManifest::refusesPathsToSockets()
{
    QFETCH(QString, path);
    QFETCH(QString, reason);
    const QByteArray before = qgetenv("XDG_RUNTIME_DIR");
    const auto restore = qScopeGuard([&before] { qputenv("XDG_RUNTIME_DIR", before); });
    qputenv("XDG_RUNTIME_DIR", "/srv/runtime/1000");

    const PluginManifest manifest =
        parse(QStringLiteral(R"("paths": ["/opt/harmless", "%1"])").arg(path));
    QVERIFY(!manifest.isValid());
    QVERIFY2(manifest.error.contains(QLatin1Char('\'') + path + QLatin1Char('\'')),
             qPrintable(manifest.error));
    QVERIFY2(manifest.error.contains(reason), qPrintable(manifest.error));

    // Only the names are alike.
    const PluginManifest harmless = parse(
        R"("paths": ["/runner", "/var/runner", "/var/lib", "/srv/runtime/10000", "/opt/run"])");
    QCOMPARE(harmless.error, QString());
}

void TstManifest::refusesLinksToSockets()
{
    const QTemporaryDir dir(grantedFolderTemplate());
    QVERIFY(dir.isValid());
    const auto link = [&dir](const QString &target, const QString &name) {
        return QFile::link(target, dir.filePath(name));
    };
    QVERIFY(link(QStringLiteral("/run"), QStringLiteral("run")));
    QVERIFY(link(QStringLiteral("/"), QStringLiteral("root")));
    QVERIFY(link(QStringLiteral("/usr"), QStringLiteral("harmless")));
    const auto error = [&dir](const QString &name) {
        return parse(QStringLiteral(R"("paths": ["%1"])").arg(dir.filePath(name))).error;
    };
    QVERIFY(error(QStringLiteral("run")).contains(QStringLiteral("reaches /run,")));
    QVERIFY(error(QStringLiteral("root")).contains(QStringLiteral("reaches /run,")));
    QVERIFY(error(QStringLiteral("root/run")).contains(QStringLiteral("reaches /run,")));
    QCOMPARE(error(QStringLiteral("harmless")), QString());
}

void TstManifest::refusesUnreadableFile()
{
    QVERIFY(!PluginManifest::fromFile(QStringLiteral("/nonexistent/plugin.json")).isValid());
    QVERIFY(!parse(QStringLiteral("\"permissions\": [")).isValid()); // broken JSON
    QVERIFY(parse(hosts(20)).isValid());                             // the most allowed
}

void TstManifest::noRightSharesTheNetwork_data()
{
    QTest::addColumn<QString>("members");
    QTest::newRow("no network") << QString();
    QTest::newRow("only hosts of the user") << R"("network": {"hosts": [], "userHosts": true})";
    QTest::newRow("hosts") << R"("network": {"hosts": ["example.org"]})";
    QTest::newRow("all hosts") << R"("network": true)";
}

void TstManifest::noRightSharesTheNetwork()
{
    QFETCH(QString, members);
    const PluginManifest manifest = parse(members);
    QVERIFY(manifest.isValid());
    for (const QString &socket : {QString(), QStringLiteral("/run/user/1/proxy")}) {
        const QStringList arguments = PluginSandbox::wrap(manifest, QString(), {}, socket);
        QVERIFY(arguments.contains(QStringLiteral("--unshare-all")));
        QVERIFY(!arguments.contains(QStringLiteral("--share-net")));
    }
}

namespace {

// The way bwrap mounts this path, e.g. "--ro-bind"; the last mount wins.
QString mountOf(const QStringList &arguments, const QString &path)
{
    const qsizetype last = arguments.lastIndexOf(path);
    for (qsizetype i = last; i >= 0; --i) {
        if (arguments.at(i).startsWith(QLatin1String("--")))
            return arguments.at(i);
    }
    return {};
}

} // namespace

void TstManifest::assistantOnlyReadsTheProject()
{
    const QString root = QStringLiteral("/home/x/project");
    const auto mount = [&root](const QString &members) {
        return mountOf(PluginSandbox::wrap(parse(members), root, {}), root);
    };
    QCOMPARE(mount(R"("assistant": {"protocol": 1, "workspace": "read"})"), "--ro-bind");
    QCOMPARE(mount(R"("assistant": {"protocol": 1})"), "--tmpfs"); // hidden
    QCOMPARE(mount(QString()), "--bind"); // a plugin without the object works as before
}

void TstManifest::grantedPathsDoNotOpenTheProject()
{
    const QString parent = QStringLiteral("/home/x");
    const QString root = QStringLiteral("/home/x/project");
    const QString inside = QStringLiteral("/home/x/project/src");
    const QString elsewhere = QStringLiteral("/home/xy");
    const auto wrap = [&](const QString &workspace) {
        return PluginSandbox::wrap(
            parse(QStringLiteral(R"("assistant": {"protocol": 1, "workspace": "%1"})")
                      .arg(workspace)),
            root, {parent, root, inside, elsewhere});
    };

    QStringList arguments = wrap(QStringLiteral("read"));
    QCOMPARE(mountOf(arguments, parent), "--bind-try");
    QVERIFY(arguments.lastIndexOf(parent) < arguments.lastIndexOf(root)); // the project wins
    QCOMPARE(mountOf(arguments, root), "--ro-bind");
    QCOMPARE(mountOf(arguments, inside), "--ro-bind-try");
    QCOMPARE(mountOf(arguments, elsewhere), "--bind-try");

    arguments = wrap(QStringLiteral("none"));
    QVERIFY(arguments.lastIndexOf(parent) < arguments.lastIndexOf(root));
    QCOMPARE(mountOf(arguments, root), "--tmpfs");
    QVERIFY(!arguments.contains(inside));
    QCOMPARE(mountOf(arguments, elsewhere), "--bind-try");
}

void TstManifest::codeclaudeManifest()
{
    const PluginManifest manifest =
        PluginManifest::fromFile(QStringLiteral(AIDITOR_PLUGINS "/codeclaude/plugin.json"));
    QCOMPARE(manifest.error, QString());
    QVERIFY(manifest.isValid());
    QVERIFY(!manifest.allHosts);
    QCOMPARE(manifest.networkHosts, QStringList{QStringLiteral("api.anthropic.com:443")});
    QCOMPARE(manifest.permissions,
             QStringList({"assistant.context", "assistant.edit", "assistant.memory"}));
    QVERIFY(manifest.assistant && manifest.assistant->readsProject && manifest.assistant->tools);
}

QTEST_GUILESS_MAIN(TstManifest)
#include "tst_manifest.moc"
