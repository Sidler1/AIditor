// Recovery copies: written on a worker thread, a size limit, private permissions,
// and per-process ownership: the copies of a live window are never offered, the
// ones of a window that is gone are.
#include <QtTest>

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <cstdio>
#include <cstdlib>

#include "editor/RecoveryStore.h"

namespace {

constexpr QFileDevice::Permissions kModeBits =
    QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner |
    QFileDevice::ReadGroup | QFileDevice::WriteGroup | QFileDevice::ExeGroup |
    QFileDevice::ReadOther | QFileDevice::WriteOther | QFileDevice::ExeOther;

QFileDevice::Permissions modeOf(const QString &path)
{
    return QFile::permissions(path) & kModeBits;
}

QStringList folders(const QString &dir)
{
    return QDir(dir).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
}

QStringList copiesIn(const QString &folder)
{
    return QDir(folder).entryList({"*.json"}, QDir::Files, QDir::Name);
}

RecoveryStore::Origin untitled(const QString &name)
{
    RecoveryStore::Origin origin;
    origin.untitledName = name;
    return origin;
}

// The child process: writes one copy, then crashes or waits for its stdin to close.
int child(const char *mode, const char *dir)
{
    RecoveryStore store(QString::fromLocal8Bit(dir));
    store.write("child", "unsaved in the child", untitled("Untitled 9"));
    store.waitForWrites();
    if (qstrcmp(mode, "--crash") == 0)
        std::_Exit(3); // no destructor runs, the lock file stays
    std::fputs("ready\n", stdout);
    std::fflush(stdout);
    while (std::fgetc(stdin) != EOF) {
    }
    return 0;
}

} // namespace

class TstRecoveryStore : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QVERIFY(m_environment.isValid());
        qputenv("XDG_DATA_HOME", QFile::encodeName(m_environment.filePath("data")));
        QCoreApplication::setOrganizationName("AIditorTest");
        QCoreApplication::setApplicationName("tst_recoverystore");
    }

    void init()
    {
        m_dir = std::make_unique<QTemporaryDir>();
        QVERIFY(m_dir->isValid());
        m_root = m_dir->filePath("recovery");
    }

    void cleanup() { m_dir.reset(); }

    void defaultFolderIsInTheAppData()
    {
        QCOMPARE(RecoveryStore::defaultDir(),
                 m_environment.filePath("data/AIditorTest/tst_recoverystore/recovery"));
        QCOMPARE(RecoveryStore().dir(), RecoveryStore::defaultDir());
    }

    // Another window lists the copies only once the one that wrote them is gone.
    void writeListRemove()
    {
        auto writer = std::make_unique<RecoveryStore>(m_root);
        RecoveryStore::Origin file;
        file.path = "/projects/demo/main.cpp";
        file.diskModified = QDateTime::fromMSecsSinceEpoch(1765000000123);
        file.diskSize = 4711;
        QVERIFY(writer->write("buffer-1", "first", file));
        QVERIFY(writer->write("buffer-1", "int main()\n{\n    return 0; // ä€\n}\n", file));
        QVERIFY(writer->write("buffer-2", "notes", untitled("Untitled 2")));
        QVERIFY(writer->write("buffer-3", "saved later", untitled("Untitled 3")));
        writer->remove("buffer-3");
        writer->waitForWrites();

        RecoveryStore other(m_root);
        QVERIFY(other.list().isEmpty()); // the writer still runs

        writer.reset(); // ends without clear(), as at a crash
        QList<RecoveryStore::Entry> entries = other.list();
        QCOMPARE(entries.size(), 2);
        std::sort(entries.begin(), entries.end(),
                  [](const auto &a, const auto &b) { return a.bufferId < b.bufferId; });
        QCOMPARE(entries[0].bufferId, "buffer-1");
        QCOMPARE(entries[0].text, "int main()\n{\n    return 0; // ä€\n}\n");
        QCOMPARE(entries[0].origin.path, "/projects/demo/main.cpp");
        QCOMPARE(entries[0].origin.diskModified, QDateTime::fromMSecsSinceEpoch(1765000000123));
        QCOMPARE(entries[0].origin.diskSize, 4711);
        QVERIFY(entries[0].origin.untitledName.isEmpty());
        QVERIFY(entries[0].written.isValid());
        QCOMPARE(entries[1].bufferId, "buffer-2");
        QCOMPARE(entries[1].text, "notes");
        QVERIFY(entries[1].origin.path.isEmpty());
        QVERIFY(!entries[1].origin.diskModified.isValid());
        QCOMPARE(entries[1].origin.diskSize, -1);
        QCOMPARE(entries[1].origin.untitledName, "Untitled 2");

        // Taken over: a third window does not offer them as well.
        QVERIFY(RecoveryStore(m_root).list().isEmpty());

        other.discard(entries[0]);
        QVERIFY(!QFile::exists(entries[0].file));
        QCOMPARE(other.list().size(), 1);
        other.discard(entries[1]);
        QVERIFY(other.list().isEmpty());
        QCOMPARE(QDir(m_root).entryList(QDir::AllEntries | QDir::NoDotAndDotDot), QStringList());
    }

    void clearRemovesOwnAndTakenCopies()
    {
        RecoveryStore({m_root}).write("left", "from before", untitled("Untitled 1"));
        RecoveryStore store(m_root);
        QCOMPARE(store.list().size(), 1);
        QVERIFY(store.write("mine", "text", untitled("Untitled 2")));
        store.clear();
        QCOMPARE(QDir(m_root).entryList(QDir::AllEntries | QDir::NoDotAndDotDot), QStringList());
        QVERIFY(RecoveryStore(m_root).list().isEmpty());
    }

    void sizeLimitSkips()
    {
        QCOMPARE(RecoveryStore::kDefaultMaxBytes, 5 * 1024 * 1024);
        RecoveryStore store(m_root);
        QCOMPARE(store.maxBytes(), 5 * 1024 * 1024);
        store.setMaxBytes(10);
        QVERIFY(store.write("small", "0123456789", untitled("Untitled 1")));
        // Counted in UTF-8 bytes: six characters, twelve bytes.
        QVERIFY(!store.write("umlauts", "ääääää", untitled("Untitled 2")));
        store.waitForWrites();
        const QString own = m_root + "/" + folders(m_root).value(0);
        QCOMPARE(copiesIn(own).size(), 1);

        // Grown over the limit: the old copy would be wrong, so it goes too.
        QVERIFY(!store.write("small", "0123456789A", untitled("Untitled 1")));
        store.waitForWrites();
        QVERIFY(copiesIn(own).isEmpty());
    }

    void permissions()
    {
        RecoveryStore store(m_root);
        QVERIFY(store.write("buffer", "secret", untitled("Untitled 1")));
        store.waitForWrites();
        const QStringList own = folders(m_root);
        QCOMPARE(own.size(), 1);
        const QString folder = m_root + "/" + own.first();
        const QStringList copies = copiesIn(folder);
        QCOMPARE(copies.size(), 1);

        const auto folderMode =
            QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner;
        const auto fileMode = QFileDevice::ReadOwner | QFileDevice::WriteOwner;
        QCOMPARE(modeOf(m_root), folderMode);
        QCOMPARE(modeOf(folder), folderMode);
        QCOMPARE(modeOf(folder + "/" + copies.first()), fileMode);
    }

    // A recovery folder from an older run with wider rights is narrowed.
    void existingFolderIsMadePrivate()
    {
        QVERIFY(QDir().mkpath(m_root));
        QVERIFY(QFile::setPermissions(m_root, QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                                  QFileDevice::ExeOwner | QFileDevice::ReadOther |
                                                  QFileDevice::ExeOther));
        RecoveryStore store(m_root);
        QVERIFY(store.write("buffer", "secret", untitled("Untitled 1")));
        store.waitForWrites();
        QCOMPARE(modeOf(m_root),
                 QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    }

    // A window in another process holds its lock: its copies are not listed.
    void liveProcessKeepsItsCopies()
    {
        QProcess other;
        other.start(QCoreApplication::applicationFilePath(), {"--hold", m_root});
        QVERIFY(other.waitForStarted());
        QVERIFY(other.waitForReadyRead());
        QCOMPARE(other.readLine(), "ready\n");

        RecoveryStore store(m_root);
        QVERIFY(store.list().isEmpty());
        const QStringList theirs = folders(m_root);
        QCOMPARE(theirs.size(), 1);
        QCOMPARE(copiesIn(m_root + "/" + theirs.first()).size(), 1); // still there

        other.closeWriteChannel();
        QVERIFY(other.waitForFinished());
        QCOMPARE(other.exitCode(), 0);
        const QList<RecoveryStore::Entry> entries = store.list();
        QCOMPARE(entries.size(), 1);
        QCOMPARE(entries.first().text, "unsaved in the child");
    }

    // A crashed process leaves its lock file behind; the lock is stale and the
    // copies are offered.
    void staleLockIsListed()
    {
        QProcess crashed;
        crashed.start(QCoreApplication::applicationFilePath(), {"--crash", m_root});
        QVERIFY(crashed.waitForStarted());
        const qint64 pid = crashed.processId();
        QVERIFY(crashed.waitForFinished());
        QCOMPARE(crashed.exitCode(), 3);
        const QStringList theirs = folders(m_root);
        QCOMPARE(theirs.size(), 1);
        const QString lock = m_root + "/" + theirs.first() + ".lock";
        QVERIFY2(QFile::exists(lock), "the crash must leave the lock file");
        QFile lockFile(lock);
        QVERIFY(lockFile.open(QIODevice::ReadOnly));
        QCOMPARE(lockFile.readLine().trimmed().toLongLong(), pid);
        lockFile.close();

        RecoveryStore store(m_root);
        const QList<RecoveryStore::Entry> entries = store.list();
        QCOMPARE(entries.size(), 1);
        QCOMPARE(entries.first().bufferId, "child");
        QCOMPARE(entries.first().origin.untitledName, "Untitled 9");
        QVERIFY(RecoveryStore(m_root).list().isEmpty()); // now this store's
    }

private:
    QTemporaryDir m_environment;
    std::unique_ptr<QTemporaryDir> m_dir;
    QString m_root;
};

int main(int argc, char **argv)
{
    if (argc == 3 && (qstrcmp(argv[1], "--crash") == 0 || qstrcmp(argv[1], "--hold") == 0)) {
        QCoreApplication app(argc, argv);
        return child(argv[1], argv[2]);
    }
    QCoreApplication app(argc, argv);
    TstRecoveryStore test;
    QTEST_SET_MAIN_SOURCE_PATH
    return QTest::qExec(&test, argc, argv);
}

#include "tst_recoverystore.moc"
