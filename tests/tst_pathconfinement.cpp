// Tests for PathConfinement — the check that keeps a plugin from reaching files
// outside the project through the unsandboxed host.
#include <QtTest>

#include "plugins/PathConfinement.h"

#include <sys/stat.h>
#include <unistd.h>

class TstPathConfinement : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void accepts_data();
    void accepts();
    void refuses_data();
    void refuses();
    void refusesUnusableRoot_data();
    void refusesUnusableRoot();
    void acceptsSymlinkedRoot();
    void acceptsFilesystemRoot();
    void seesSymlinkAddedLater();
    void refusesUndecodableTarget();
    void refusesUnreadableFolder();

private:
    void makeFile(const QString &relative);
    void makeLink(const QByteArray &target, const QString &relative);
    QString inBase(const QString &relative) const
    {
        return m_base + QLatin1Char('/') + relative;
    }

    QTemporaryDir m_dir;
    QString m_base; // canonical; holds proj/, proj-evil/ and outside/
    QString m_proj;
};

void TstPathConfinement::makeFile(const QString &relative)
{
    QVERIFY(QDir().mkpath(QFileInfo(inBase(relative)).path()));
    QFile file(inBase(relative));
    QVERIFY(file.open(QIODevice::WriteOnly));
}

void TstPathConfinement::makeLink(const QByteArray &target, const QString &relative)
{
    QCOMPARE(::symlink(target.constData(), QFile::encodeName(inBase(relative)).constData()), 0);
}

void TstPathConfinement::initTestCase()
{
    QVERIFY(m_dir.isValid());
    m_base = QFileInfo(m_dir.path()).canonicalFilePath();
    m_proj = inBase(QStringLiteral("proj"));

    makeFile(QStringLiteral("proj/main.cpp"));
    makeFile(QStringLiteral("proj/src/util/clamp.cpp"));
    makeFile(QStringLiteral("proj/..hidden"));
    makeFile(QStringLiteral("outside/secret.txt"));
    makeFile(QStringLiteral("outside/deep/file.txt"));
    makeFile(QStringLiteral("proj-evil/secret.txt"));

    const QByteArray outside = QFile::encodeName(inBase(QStringLiteral("outside")));
    const QByteArray proj = QFile::encodeName(m_proj);

    // Harmless links.
    makeLink("src/util", QStringLiteral("proj/in-rel"));
    makeLink(proj + "/src", QStringLiteral("proj/in-abs"));
    makeLink("src/new.cpp", QStringLiteral("proj/in-dangling"));
    makeLink("in-rel", QStringLiteral("proj/in-chain"));

    // Links that lead out.
    makeLink(outside, QStringLiteral("proj/out-abs"));
    makeLink("../outside", QStringLiteral("proj/out-rel"));
    makeLink(outside + "/secret.txt", QStringLiteral("proj/out-file"));
    makeLink(outside + "/new.txt", QStringLiteral("proj/out-dangling"));
    makeLink("../proj-evil", QStringLiteral("proj/out-prefix"));
    makeLink(outside + "/deep", QStringLiteral("proj/out-deep"));
    makeLink("/", QStringLiteral("proj/out-root"));
    makeLink("chain2", QStringLiteral("proj/chain1"));
    makeLink("src/chain3", QStringLiteral("proj/chain2"));
    makeLink("../out-abs", QStringLiteral("proj/src/chain3"));

    makeLink("loop-b", QStringLiteral("proj/loop-a"));
    makeLink("loop-a", QStringLiteral("proj/loop-b"));

    makeLink(proj, QStringLiteral("proj-link"));
}

void TstPathConfinement::accepts_data()
{
    QTest::addColumn<QString>("path");
    QTest::addColumn<QString>("expected"); // relative to the project, empty = the root

    const auto row = [](const char *name, const QString &path, const QString &expected) {
        QTest::newRow(name) << path << expected;
    };
    const QString clamp = QStringLiteral("src/util/clamp.cpp");

    row("file", QStringLiteral("main.cpp"), QStringLiteral("main.cpp"));
    row("nested", clamp, clamp);
    row("folder", QStringLiteral("src/"), QStringLiteral("src"));
    row("root-dot", QStringLiteral("."), QString());
    row("root-absolute", m_proj, QString());
    row("absolute-inside", m_proj + QStringLiteral("/main.cpp"), QStringLiteral("main.cpp"));
    row("absolute-via-linked-root", inBase(QStringLiteral("proj-link/main.cpp")),
        QStringLiteral("main.cpp"));
    row("dotdot-inside", QStringLiteral("src/../main.cpp"), QStringLiteral("main.cpp"));
    row("dots-and-slashes", QStringLiteral("./src//util/./clamp.cpp"), clamp);
    row("name-starts-with-dots", QStringLiteral("..hidden"), QStringLiteral("..hidden"));
    row("new-file", QStringLiteral("src/new.cpp"), QStringLiteral("src/new.cpp"));
    row("new-folders", QStringLiteral("a/b/c.txt"), QStringLiteral("a/b/c.txt"));
    row("non-ascii", QStringLiteral("größe/日本.txt"), QStringLiteral("größe/日本.txt"));
    row("tilde-is-a-name", QStringLiteral("~/x"), QStringLiteral("~/x"));
    row("qt-resource-is-a-name", QStringLiteral(":/x"), QStringLiteral(":/x"));
    row("link-relative", QStringLiteral("in-rel/clamp.cpp"), clamp);
    row("link-absolute", QStringLiteral("in-abs/util/clamp.cpp"), clamp);
    row("link-chain", QStringLiteral("in-chain/clamp.cpp"), clamp);
    row("link-dangling", QStringLiteral("in-dangling"), QStringLiteral("src/new.cpp"));
    // ".." after a link means the parent of the link's target, not of the link.
    row("link-then-dotdot", QStringLiteral("in-rel/../x.cpp"), QStringLiteral("src/x.cpp"));
}

void TstPathConfinement::accepts()
{
    QFETCH(QString, path);
    QFETCH(QString, expected);
    const std::optional<QString> resolved = PathConfinement::resolve(m_proj, path);
    QVERIFY(resolved.has_value());
    QCOMPARE(*resolved, expected.isEmpty() ? m_proj : m_proj + QLatin1Char('/') + expected);
}

void TstPathConfinement::refuses_data()
{
    QTest::addColumn<QString>("path");

    const auto row = [](const char *name, const QString &path) { QTest::newRow(name) << path; };

    row("empty", QString());
    row("nul", QString(QChar(u'\0')));
    row("nul-inside", QStringLiteral("main.cpp") + QChar(u'\0') + QStringLiteral(".txt"));

    row("dotdot", QStringLiteral(".."));
    row("dotdot-file", QStringLiteral("../outside/secret.txt"));
    row("dotdot-nested", QStringLiteral("src/util/../../../outside/secret.txt"));
    row("dotdot-disguised", QStringLiteral("./src/.//..//./../outside/secret.txt"));
    row("dotdot-through-missing", QStringLiteral("no/such/../../../outside/secret.txt"));
    row("dotdot-new-file", QStringLiteral("../outside/new.txt"));
    row("dotdot-past-fs-root", QStringLiteral("../").repeated(64) + QStringLiteral("etc/passwd"));

    row("absolute", QStringLiteral("/etc/passwd"));
    row("absolute-fs-root", QStringLiteral("/"));
    row("absolute-double-slash", QStringLiteral("//etc/passwd"));
    row("absolute-sibling", inBase(QStringLiteral("outside/secret.txt")));
    row("absolute-dotdot", m_proj + QStringLiteral("/../outside/secret.txt"));
    row("absolute-parent", m_base);

    row("prefix-absolute", inBase(QStringLiteral("proj-evil/secret.txt")));
    row("prefix-absolute-folder", inBase(QStringLiteral("proj-evil")));
    row("prefix-relative", QStringLiteral("../proj-evil/secret.txt"));
    row("prefix-missing", m_proj + QStringLiteral("2/new.txt"));
    row("prefix-link", QStringLiteral("out-prefix/secret.txt"));

    row("link-absolute", QStringLiteral("out-abs/secret.txt"));
    row("link-relative", QStringLiteral("out-rel/secret.txt"));
    row("link-itself", QStringLiteral("out-abs"));
    row("link-to-file", QStringLiteral("out-file"));
    row("link-new-file", QStringLiteral("out-abs/new.txt"));
    row("link-new-folders", QStringLiteral("out-abs/a/b/new.txt"));
    row("link-dangling", QStringLiteral("out-dangling"));
    // Looks like proj/main.cpp as text, but is outside/main.cpp on disk.
    row("link-then-dotdot", QStringLiteral("out-deep/../main.cpp"));
    row("link-to-fs-root", QStringLiteral("out-root/etc/passwd"));
    row("link-absolute-path", m_proj + QStringLiteral("/out-abs/secret.txt"));
    row("link-chain", QStringLiteral("chain1/secret.txt"));
    row("link-chain-new-file", QStringLiteral("chain1/new.txt"));
    row("link-loop", QStringLiteral("loop-a"));

    row("below-a-file", QStringLiteral("main.cpp/x"));
    row("too-long", QStringLiteral("./").repeated(4096) + QStringLiteral("main.cpp"));
}

void TstPathConfinement::refuses()
{
    QFETCH(QString, path);
    const std::optional<QString> resolved = PathConfinement::resolve(m_proj, path);
    QVERIFY2(!resolved, qPrintable(resolved.value_or(QString())));
}

void TstPathConfinement::refusesUnusableRoot_data()
{
    QTest::addColumn<QString>("root");
    QTest::newRow("empty") << QString();
    QTest::newRow("relative") << QStringLiteral(".");
    QTest::newRow("missing") << inBase(QStringLiteral("gone"));
    QTest::newRow("file") << inBase(QStringLiteral("proj/main.cpp"));
    QTest::newRow("nul") << m_proj + QChar(u'\0');
}

void TstPathConfinement::refusesUnusableRoot()
{
    QFETCH(QString, root);
    QVERIFY(!PathConfinement::resolve(root, QStringLiteral("main.cpp")));
    QVERIFY(!PathConfinement::resolve(root, QStringLiteral("/etc/passwd")));
}

void TstPathConfinement::acceptsSymlinkedRoot()
{
    // The user may open the project through a link or with a trailing slash.
    for (const QString &root : {inBase(QStringLiteral("proj-link")), m_proj + QLatin1Char('/')}) {
        const std::optional<QString> expected = m_proj + QStringLiteral("/main.cpp");
        QCOMPARE(PathConfinement::resolve(root, QStringLiteral("main.cpp")), expected);
        QCOMPARE(PathConfinement::resolve(root, root + QStringLiteral("/main.cpp")), expected);
        QVERIFY(!PathConfinement::resolve(root, QStringLiteral("../outside/secret.txt")));
        QVERIFY(!PathConfinement::resolve(root, QStringLiteral("out-abs/secret.txt")));
    }
}

void TstPathConfinement::acceptsFilesystemRoot()
{
    const QString fsRoot = QStringLiteral("/");
    QCOMPARE(PathConfinement::resolve(fsRoot, QStringLiteral(".")), std::optional(fsRoot));
    const QString file = m_proj + QStringLiteral("/main.cpp");
    QCOMPARE(PathConfinement::resolve(fsRoot, file), std::optional(file));
}

void TstPathConfinement::seesSymlinkAddedLater()
{
    // No caching: a plugin can plant a link after a path was accepted once.
    const QString path = QStringLiteral("later/secret.txt");
    QVERIFY(PathConfinement::resolve(m_proj, path));
    makeLink("../outside", QStringLiteral("proj/later"));
    QVERIFY(!PathConfinement::resolve(m_proj, path));
}

void TstPathConfinement::refusesUndecodableTarget()
{
    // The link leads to a folder named with the byte 0xFF. As a QString that
    // becomes U+FFFD, and a link of exactly that name leads out.
    const QByteArray folder = QFile::encodeName(m_proj) + "/\xff";
    if (::mkdir(folder.constData(), 0700) != 0)
        QSKIP("file system accepts only valid UTF-8 names");
    makeLink("\xff", QStringLiteral("proj/to-bytes"));
    makeLink("../outside", QStringLiteral("proj/") + QChar(0xFFFD));
    const bool refused = !PathConfinement::resolve(m_proj, QStringLiteral("to-bytes/secret.txt"));
    ::rmdir(folder.constData()); // QTemporaryDir cannot remove this name
    QVERIFY(refused);
}

void TstPathConfinement::refusesUnreadableFolder()
{
    if (::geteuid() == 0)
        QSKIP("root can search every folder");
    const QString folder = inBase(QStringLiteral("proj/locked"));
    QVERIFY(QDir().mkdir(folder));
    QVERIFY(QFile::setPermissions(folder, {}));
    const bool refused = !PathConfinement::resolve(m_proj, QStringLiteral("locked/x"));
    QFile::setPermissions(folder, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    QVERIFY(refused);
}

QTEST_GUILESS_MAIN(TstPathConfinement)
#include "tst_pathconfinement.moc"
