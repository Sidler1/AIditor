// Tests for PluginInstaller: no links or special files, no overlap with the
// installed folder, and the installed version survives every failure.
#include <QtTest>

#include "plugins/PluginInstaller.h"

#include <memory>
#include <sys/stat.h>
#include <unistd.h>

class TstPluginInstaller : public QObject {
    Q_OBJECT

private slots:
    void init();
    void installsPlugin();
    void replacesPlugin();
    void refusesLink_data();
    void refusesLink();
    void refusesLinkedManifest();
    void refusesSpecialFile_data();
    void refusesSpecialFile();
    void refusesOverlap_data();
    void refusesOverlap();
    void failedCopyKeepsOldVersion();

private:
    QString base(const QString &relative) const
    {
        return m_base + QLatin1Char('/') + relative;
    }
    QString installed() const
    {
        return m_root + QStringLiteral("/demo");
    }
    static void writeFile(const QString &path, const QByteArray &content);
    static void writePlugin(const QString &dir, const QString &version);
    static void makeLink(const QString &target, const QString &path);
    // Every entry below dir (hidden ones too) with its content.
    static QMap<QString, QByteArray> tree(const QString &dir);
    QStringList rootEntries() const;
    void installVersionOne();

    std::unique_ptr<QTemporaryDir> m_dir;
    QString m_base; // canonical; holds installed/, the sources and outside/
    QString m_root; // the install root
};

void TstPluginInstaller::writeFile(const QString &path, const QByteArray &content)
{
    QVERIFY(QDir().mkpath(QFileInfo(path).path()));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(content), content.size());
}

void TstPluginInstaller::writePlugin(const QString &dir, const QString &version)
{
    writeFile(dir + QStringLiteral("/plugin.json"),
              "{\"id\": \"demo\", \"name\": \"Demo\", \"version\": \"" + version.toUtf8()
                  + "\", \"command\": [\"sh\", \"run.sh\"]}");
    writeFile(dir + QStringLiteral("/run.sh"), "echo " + version.toUtf8() + '\n');
    QVERIFY(QFile::setPermissions(dir + QStringLiteral("/run.sh"),
                                  QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
    writeFile(dir + QStringLiteral("/lib/deep/data.txt"), "data " + version.toUtf8());
}

void TstPluginInstaller::makeLink(const QString &target, const QString &path)
{
    QCOMPARE(::symlink(QFile::encodeName(target).constData(), QFile::encodeName(path).constData()),
             0);
}

QMap<QString, QByteArray> TstPluginInstaller::tree(const QString &dir)
{
    QMap<QString, QByteArray> entries;
    QDirIterator it(dir, QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QFileInfo info(it.next());
        QByteArray content = "<dir>";
        if (info.isFile()) {
            QFile file(info.filePath());
            content = file.open(QIODevice::ReadOnly) ? file.readAll() : "<unreadable>";
        }
        entries.insert(QDir(dir).relativeFilePath(info.filePath()), content);
    }
    return entries;
}

QStringList TstPluginInstaller::rootEntries() const
{
    return QDir(m_root).entryList(QDir::AllEntries | QDir::Hidden | QDir::System
                                  | QDir::NoDotAndDotDot);
}

void TstPluginInstaller::installVersionOne()
{
    writePlugin(base(QStringLiteral("v1")), QStringLiteral("1.0"));
    const PluginInstaller::Result result =
        PluginInstaller::install(base(QStringLiteral("v1")), m_root);
    QVERIFY2(result.ok, qPrintable(result.error));
}

void TstPluginInstaller::init()
{
    m_dir = std::make_unique<QTemporaryDir>();
    QVERIFY(m_dir->isValid());
    m_base = QFileInfo(m_dir->path()).canonicalFilePath();
    m_root = base(QStringLiteral("installed"));
    writeFile(base(QStringLiteral("outside/secret.txt")), "secret");
}

void TstPluginInstaller::installsPlugin()
{
    const QString source = base(QStringLiteral("src"));
    writePlugin(source, QStringLiteral("1.0"));
    writeFile(source + QStringLiteral("/.git/HEAD"), "ref"); // hidden entries stay behind

    const PluginInstaller::Result result = PluginInstaller::install(source, m_root);
    QVERIFY2(result.ok, qPrintable(result.error));
    QVERIFY(result.error.isEmpty());
    QCOMPARE(result.manifest.id, QStringLiteral("demo"));
    QCOMPARE(result.manifest.version, QStringLiteral("1.0"));
    QCOMPARE(result.manifest.directory, installed());

    const QMap<QString, QByteArray> expected{
        {QStringLiteral("plugin.json"),
         "{\"id\": \"demo\", \"name\": \"Demo\", \"version\": \"1.0\", "
         "\"command\": [\"sh\", \"run.sh\"]}"},
        {QStringLiteral("run.sh"), "echo 1.0\n"},
        {QStringLiteral("lib"), "<dir>"},
        {QStringLiteral("lib/deep"), "<dir>"},
        {QStringLiteral("lib/deep/data.txt"), "data 1.0"},
    };
    QCOMPARE(tree(installed()), expected);
    QVERIFY(QFileInfo(installed() + QStringLiteral("/run.sh")).isExecutable());
    QCOMPARE(rootEntries(), QStringList{QStringLiteral("demo")});
}

void TstPluginInstaller::replacesPlugin()
{
    installVersionOne();
    writeFile(installed() + QStringLiteral("/old-only.txt"), "old");

    const QString source = base(QStringLiteral("v2"));
    writePlugin(source, QStringLiteral("2.0"));
    const PluginInstaller::Result result = PluginInstaller::install(source, m_root);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.manifest.version, QStringLiteral("2.0"));
    QCOMPARE(tree(installed()), tree(source));
    QVERIFY(!QFileInfo::exists(installed() + QStringLiteral("/old-only.txt")));
    QCOMPARE(rootEntries(), QStringList{QStringLiteral("demo")});
}

void TstPluginInstaller::refusesLink_data()
{
    QTest::addColumn<QString>("target"); // "@" stands for the temporary folder
    QTest::addColumn<QString>("entry");  // the link, relative to the source

    QTest::newRow("relative-to-file") << QStringLiteral("../run.sh") << QStringLiteral("lib/alias.sh");
    QTest::newRow("absolute-to-file") << QStringLiteral("@/outside/secret.txt")
                                      << QStringLiteral("secret.txt");
    QTest::newRow("relative-to-folder") << QStringLiteral("deep") << QStringLiteral("lib/alias");
    QTest::newRow("absolute-to-folder") << QStringLiteral("@/outside")
                                        << QStringLiteral("lib/deep/outside");
    QTest::newRow("broken") << QStringLiteral("missing.txt") << QStringLiteral("broken");
    // Hidden entries are not copied, but they are still checked.
    QTest::newRow("hidden-to-file") << QStringLiteral("@/outside/secret.txt")
                                    << QStringLiteral(".hidden-link");
    QTest::newRow("hidden-to-folder") << QStringLiteral("deep") << QStringLiteral("lib/.hidden-link");
    QTest::newRow("inside-hidden-folder") << QStringLiteral("@/outside")
                                          << QStringLiteral(".git/hooks-link");
}

void TstPluginInstaller::refusesLink()
{
    QFETCH(QString, target);
    QFETCH(QString, entry);
    installVersionOne();
    const QMap<QString, QByteArray> before = tree(installed());

    const QString source = base(QStringLiteral("v2"));
    writePlugin(source, QStringLiteral("2.0"));
    QVERIFY(QDir().mkpath(QFileInfo(source + QLatin1Char('/') + entry).path()));
    makeLink(target.replace(QLatin1Char('@'), m_base), source + QLatin1Char('/') + entry);

    const PluginInstaller::Result result = PluginInstaller::install(source, m_root);
    QVERIFY(!result.ok);
    QVERIFY2(result.error.contains(QLatin1Char('"') + entry + QLatin1Char('"')),
             qPrintable(result.error));
    QVERIFY2(result.error.contains(QStringLiteral("symbolic link")), qPrintable(result.error));
    QCOMPARE(tree(installed()), before);
    QCOMPARE(rootEntries(), QStringList{QStringLiteral("demo")});
}

void TstPluginInstaller::refusesLinkedManifest()
{
    const QString source = base(QStringLiteral("src"));
    writePlugin(base(QStringLiteral("outside/real")), QStringLiteral("1.0"));
    QVERIFY(QDir().mkpath(source));
    makeLink(base(QStringLiteral("outside/real/plugin.json")),
             source + QStringLiteral("/plugin.json"));

    const PluginInstaller::Result result = PluginInstaller::install(source, m_root);
    QVERIFY(!result.ok);
    QVERIFY2(result.error.contains(QStringLiteral("plugin.json")), qPrintable(result.error));
    QVERIFY(rootEntries().isEmpty());
}

void TstPluginInstaller::refusesSpecialFile_data()
{
    QTest::addColumn<QString>("entry"); // a FIFO, relative to the source
    QTest::newRow("visible") << QStringLiteral("lib/pipe");
    QTest::newRow("hidden") << QStringLiteral("lib/.pipe");
    QTest::newRow("inside-hidden-folder") << QStringLiteral(".cache/pipe");
}

void TstPluginInstaller::refusesSpecialFile()
{
    QFETCH(QString, entry);
    installVersionOne();
    const QMap<QString, QByteArray> before = tree(installed());

    const QString source = base(QStringLiteral("v2"));
    writePlugin(source, QStringLiteral("2.0"));
    const QString fifo = source + QLatin1Char('/') + entry;
    QVERIFY(QDir().mkpath(QFileInfo(fifo).path()));
    QCOMPARE(::mkfifo(QFile::encodeName(fifo).constData(), 0600), 0);

    const PluginInstaller::Result result = PluginInstaller::install(source, m_root);
    QVERIFY(!result.ok);
    QVERIFY2(result.error.contains(QLatin1Char('"') + entry
                                   + QStringLiteral("\" is not a regular file or folder")),
             qPrintable(result.error));
    QCOMPARE(tree(installed()), before);
    QCOMPARE(rootEntries(), QStringList{QStringLiteral("demo")});
}

void TstPluginInstaller::refusesOverlap_data()
{
    QTest::addColumn<QString>("kind");
    QTest::newRow("installed-folder") << QStringLiteral("installed-folder");
    QTest::newRow("link-to-installed-folder") << QStringLiteral("link-to-installed-folder");
    QTest::newRow("inside-installed-folder") << QStringLiteral("inside-installed-folder");
    QTest::newRow("contains-installed-folder") << QStringLiteral("contains-installed-folder");
}

void TstPluginInstaller::refusesOverlap()
{
    QFETCH(QString, kind);
    installVersionOne();

    QString source = installed();
    if (kind == QLatin1String("link-to-installed-folder")) {
        source = base(QStringLiteral("alias"));
        makeLink(installed(), source);
    } else if (kind == QLatin1String("inside-installed-folder")) {
        source = installed() + QStringLiteral("/lib/deep");
        writePlugin(source, QStringLiteral("2.0"));
    } else if (kind == QLatin1String("contains-installed-folder")) {
        source = m_base;
        writePlugin(source, QStringLiteral("2.0"));
    }
    const QMap<QString, QByteArray> before = tree(installed());

    const PluginInstaller::Result result = PluginInstaller::install(source, m_root);
    QVERIFY(!result.ok);
    QVERIFY2(result.error.contains(QStringLiteral("overlaps the installed plugin folder")),
             qPrintable(result.error));
    QCOMPARE(tree(installed()), before);
    QVERIFY(!before.isEmpty());
    QCOMPARE(rootEntries(), QStringList{QStringLiteral("demo")});
}

void TstPluginInstaller::failedCopyKeepsOldVersion()
{
    if (::geteuid() == 0)
        QSKIP("root can read every file");
    installVersionOne();
    const QMap<QString, QByteArray> before = tree(installed());

    // Some entries are copied before the unreadable one stops the copy.
    const QString source = base(QStringLiteral("v2"));
    writePlugin(source, QStringLiteral("2.0"));
    const QString locked = source + QStringLiteral("/lib/deep/locked.txt");
    writeFile(locked, "locked");
    QVERIFY(QFile::setPermissions(locked, {}));

    const PluginInstaller::Result result = PluginInstaller::install(source, m_root);
    QFile::setPermissions(locked, QFile::ReadOwner | QFile::WriteOwner);
    QVERIFY(!result.ok);
    QVERIFY2(result.error.contains(QStringLiteral("\"lib/deep/locked.txt\"")),
             qPrintable(result.error));
    QCOMPARE(tree(installed()), before);
    QCOMPARE(rootEntries(), QStringList{QStringLiteral("demo")});
}

QTEST_GUILESS_MAIN(TstPluginInstaller)
#include "tst_plugininstaller.moc"
