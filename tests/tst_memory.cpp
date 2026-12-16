// Memory of the assistants: format, decisions, locks, versions, log and files.
// Expected values come from docs/design/ai-actions-and-memory.md, section 3, and
// docs/design/ai-threat-model-budget-guardrails.md, sections 2.2 and 6.2.
#include <QtTest>

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLockFile>
#include <QTemporaryDir>
#include <QThread>

#include <memory>

#include "ai/MemoryLog.h"
#include "ai/MemoryStore.h"

using Operation = MemoryProposal::Operation;
using Kind = MemoryDecision::Kind;

namespace {

// The example of section 3.3.
const char *const kExample = R"json({
  "format": "aiditor-memory",
  "formatVersion": 1,
  "scope": "project",
  "revision": 42,
  "project": { "root": "/home/me/src/demo", "name": "demo", "rootInode": "1835041" },
  "entries": [
    {
      "id": "m-k3v7q2xw9d4a",
      "scope": "project",
      "text": "Percent values are limited to 0..100 in src/util/clamp.cpp, not at the call sites.",
      "status": "active",
      "pinned": false,
      "userEdited": false,
      "reviewed": true,
      "origin": {
        "channel": "assistant",
        "plugin": "codeclaude",
        "model": "opus",
        "conversation": "c-9tq4m2zr7c5h",
        "run": "r-4hq8w1np6s3e",
        "outside": "unknown",
        "outsideSources": []
      },
      "createdAt": "2026-12-14T09:12:03Z",
      "updatedAt": "2026-12-16T08:30:41Z",
      "archivedAt": null,
      "version": 2,
      "lastChange": {
        "op": "update",
        "at": "2026-12-16T08:30:41Z",
        "by": { "kind": "assistant", "plugin": "codeclaude", "model": "opus", "run": "r-7m2c5vda8k6t", "approved": "dialog" },
        "reason": "The function moved to src/util."
      },
      "history": [
        {
          "version": 1,
          "op": "create",
          "text": "Percent values are limited to 0..100 in clampPercent(), not at the call sites.",
          "status": "active",
          "pinned": false,
          "at": "2026-12-14T09:12:03Z",
          "by": { "kind": "assistant", "plugin": "codeclaude", "model": "opus", "run": "r-4hq8w1np6s3e", "approved": "dialog" },
          "reason": "The user explained where the limit belongs."
        }
      ]
    },
    {
      "id": "m-p8r5t1yb6n2c",
      "scope": "project",
      "text": "Never push without asking me first.",
      "status": "active",
      "pinned": true,
      "userEdited": true,
      "reviewed": true,
      "origin": { "channel": "manual", "outside": "no", "outsideSources": [] },
      "createdAt": "2026-12-15T16:00:00Z",
      "updatedAt": "2026-12-15T16:00:00Z",
      "archivedAt": null,
      "version": 1,
      "lastChange": {
        "op": "create",
        "at": "2026-12-15T16:00:00Z",
        "by": { "kind": "user" },
        "reason": ""
      },
      "history": []
    }
  ],
  "proposals": [
    {
      "id": "p-2wz6x9ej4f7g",
      "op": "archive",
      "entry": "m-p8r5t1yb6n2c",
      "baseVersion": 1,
      "text": null,
      "reason": "The project has no remote.",
      "because": "locked",
      "createdAt": "2026-12-16T08:31:10Z",
      "by": { "kind": "assistant", "plugin": "codeclaude", "model": "opus", "run": "r-7m2c5vda8k6t" },
      "conversation": "c-9tq4m2zr7c5h",
      "outside": "unknown",
      "outsideSources": []
    }
  ]
})json";

const QString kPlugin = "codeclaude";

void writeFile(const QString &path, const QByteArray &content)
{
    QVERIFY(QDir().mkpath(QFileInfo(path).path()));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(content), content.size());
}

QByteArray readFile(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

MemoryProposal addCall(const QString &text, const QString &run = "r-1",
                       const QString &scope = "user")
{
    MemoryProposal call;
    call.pluginId = kPlugin;
    call.runId = run;
    call.scope = scope;
    call.text = text;
    call.reason = "Because.";
    return call;
}

MemoryProposal changeCall(Operation operation, const QString &id, qint64 version,
                          const QString &text = {})
{
    MemoryProposal call = addCall(text);
    call.operation = operation;
    call.scope.clear();
    call.entryId = id;
    call.version = version;
    return call;
}

MemoryRun runWith(MemoryMode mode, OutsideContent outside = OutsideContent::No)
{
    MemoryRun run;
    run.conversation = "c-1";
    run.model = "opus";
    run.mayPropose = true;
    run.userMode = mode;
    run.projectMode = mode;
    run.outside = outside;
    return run;
}

// A store whose calls wait for their result.
class Memory {
public:
    using Result = MemoryResult;
    using Done = MemoryStore::Done;

    explicit Memory(const QString &dataDir, const QString &project = {})
        : store(dataDir)
    {
        QSignalSpy updated(&store, &MemoryStore::updated);
        store.openProject(project);
        if (!updated.wait())
            qFatal("The memory does not answer.");
    }

    MemoryStore store;

    void refresh()
    {
        QSignalSpy updated(&store, &MemoryStore::updated);
        store.refresh();
        QVERIFY(updated.wait());
    }

    ToolResult call(const MemoryProposal &call, const MemoryRun &run)
    {
        return wait<ToolResult>([&](const auto &done) { store.assistantCall(call, [&run] { return run; }, done); });
    }
    Result add(const QString &text, MemoryScope scope = MemoryScope::User, bool warningSeen = false)
    {
        return wait<Result>(
            [&](const Done &done) { store.add(scope, text, {}, warningSeen, done); });
    }
    Result edit(const QString &id, const QString &text)
    {
        return wait<Result>([&](const Done &done) {
            store.edit(id, entry(id).current.version, text, false, done);
        });
    }
    Result archive(const QString &id)
    {
        return wait<Result>(
            [&](const Done &done) { store.archive(id, entry(id).current.version, done); });
    }
    Result restore(const QString &id)
    {
        return wait<Result>(
            [&](const Done &done) { store.restore(id, entry(id).current.version, false, done); });
    }
    Result setPinned(const QString &id, bool pinned)
    {
        return wait<Result>([&](const Done &done) {
            store.setPinned(id, entry(id).current.version, pinned, done);
        });
    }
    Result unlock(const QString &id)
    {
        return wait<Result>(
            [&](const Done &done) { store.unlock(id, entry(id).current.version, done); });
    }
    Result revert(const QString &id, int toVersion)
    {
        return wait<Result>([&](const Done &done) {
            store.revert(id, entry(id).current.version, toVersion, false, done);
        });
    }
    Result move(const QString &id)
    {
        return wait<Result>(
            [&](const Done &done) { store.moveToOtherScope(id, entry(id).current.version, done); });
    }
    Result keep(const QString &id)
    {
        return wait<Result>(
            [&](const Done &done) { store.keep(id, entry(id).current.version, done); });
    }
    Result remove(const QString &id)
    {
        return wait<Result>([&](const Done &done) { store.remove(id, done); });
    }
    Result removeOlderVersions(const QString &id)
    {
        return wait<Result>([&](const Done &done) { store.removeOlderVersions(id, done); });
    }
    Result accept(const QString &suggestion, int shownVersion,
                  const std::optional<QString> &text = {}, bool warningSeen = false)
    {
        return wait<Result>([&](const Done &done) {
            store.acceptSuggestion(suggestion, shownVersion, text, warningSeen, done);
        });
    }
    Result reject(const QString &suggestion)
    {
        return wait<Result>([&](const Done &done) { store.rejectSuggestion(suggestion, done); });
    }

    const MemoryDocument &user() const
    {
        return store.snapshot().user.document;
    }
    const MemoryDocument &project() const
    {
        return store.snapshot().project.value().document;
    }
    MemoryEntry entry(const QString &id) const
    {
        if (const MemoryEntry *found = user().entry(id))
            return *found;
        const std::optional<MemoryFile> &file = store.snapshot().project;
        const MemoryEntry *found = file ? file->document.entry(id) : nullptr;
        return found ? *found : MemoryEntry();
    }

    template <typename Value, typename Start>
    static Value wait(Start start)
    {
        std::optional<Value> received;
        start([&received](const Value &value) { received = value; });
        if (!QTest::qWaitFor([&received] { return received.has_value(); }, 20000))
            qFatal("The memory does not answer.");
        return *received;
    }
};

MemoryEntry entryWith(const QString &id, const QString &text)
{
    MemoryEntry entry;
    entry.id = id;
    entry.current.text = text;
    entry.current.at = QDateTime::fromString("2026-12-16T08:00:00Z", Qt::ISODate);
    entry.createdAt = entry.current.at;
    entry.current.by = {kPlugin, "opus", "r-0", "dialog"};
    entry.origin.channel = "assistant";
    entry.origin.plugin = kPlugin;
    return entry;
}

const QString kEntry = "m-aaaaaaaaaaaa";

} // namespace

class TstMemory : public QObject {
    Q_OBJECT

    std::unique_ptr<QTemporaryDir> m_home;
    std::unique_ptr<QTemporaryDir> m_project;

    QString data() const
    {
        return m_home->filePath("AIditor");
    }
    QString userFile() const
    {
        return data() + "/memory/user.json";
    }
    QString logFile() const
    {
        return data() + "/memory/log.jsonl";
    }
    // Section 3.2: 32 hex digits of SHA-256 over the canonical path.
    QString projectFile(const QString &root) const
    {
        const QByteArray path = QFileInfo(root).canonicalFilePath().toUtf8();
        const QByteArray key = QCryptographicHash::hash(path, QCryptographicHash::Sha256).toHex();
        return data() + "/memory/projects/" + QString::fromLatin1(key.left(32)) + ".json";
    }
    QList<QJsonObject> log() const
    {
        QList<QJsonObject> lines;
        for (const QByteArray &line : readFile(logFile()).split('\n')) {
            if (!line.isEmpty())
                lines << QJsonDocument::fromJson(line).object();
        }
        return lines;
    }
    QStringList logged(const QString &key) const
    {
        QStringList values;
        for (const QJsonObject &line : log())
            values << line.value(key).toVariant().toString();
        return values;
    }
    // The files that contain the text.
    QStringList filesWith(const QByteArray &text) const
    {
        QStringList found;
        QDirIterator files(m_home->path(), QDir::Files | QDir::Hidden,
                           QDirIterator::Subdirectories);
        while (files.hasNext()) {
            const QString path = files.next();
            if (readFile(path).contains(text))
                found << path;
        }
        return found;
    }

private slots:
    void init()
    {
        m_home = std::make_unique<QTemporaryDir>();
        m_project = std::make_unique<QTemporaryDir>();
        QVERIFY(m_home->isValid() && m_project->isValid());
    }

    // ---- Format and checks

    void formatOfTheDesign()
    {
        const auto document = MemoryDocument::parse(kExample, MemoryScope::Project);
        QVERIFY2(document.has_value(), qPrintable(document ? QString() : document.error()));
        QCOMPARE(document->entries.size(), 2);
        QVERIFY(!document->entries.at(0).isLocked());
        QVERIFY(document->entries.at(1).isLocked());
        QCOMPARE(document->entries.at(0).history.size(), 1);
        QCOMPARE(QJsonDocument::fromJson(document->toJson()), QJsonDocument::fromJson(kExample));
    }

    void unusableFileIsKept_data()
    {
        QTest::addColumn<QByteArray>("from");
        QTest::addColumn<QByteArray>("to");
        QTest::addColumn<QString>("problem");

        QTest::newRow("no JSON") << QByteArray("\"format\"") << QByteArray("format") << "not valid";
        QTest::newRow("other format")
            << QByteArray("aiditor-memory") << QByteArray("aiditor-actions") << "not a memory file";
        QTest::newRow("newer version") << QByteArray("\"formatVersion\": 1")
                                       << QByteArray("\"formatVersion\": 2") << "newer version";
        QTest::newRow("other scope")
            << QByteArray("\"scope\": \"project\",\n  \"revision\"")
            << QByteArray("\"scope\": \"user\",\n  \"revision\"") << "scope";
        QTest::newRow("unknown status")
            << QByteArray("\"status\": \"active\"") << QByteArray("\"status\": \"deleted\"")
            << "entries[0].status";
        QTest::newRow("same id twice")
            << QByteArray("m-p8r5t1yb6n2c") << QByteArray("m-k3v7q2xw9d4a") << "entries[1].id";
        QTest::newRow("hidden character")
            << QByteArray("Never push") << QByteArray("Never\u200B push") << "entries[1].text";
        QTest::newRow("empty text") << QByteArray("Never push without asking me first.")
                                    << QByteArray("") << "entries[1].text";
    }

    void unusableFileIsKept()
    {
        QFETCH(QByteArray, from);
        QFETCH(QByteArray, to);
        QFETCH(QString, problem);
        const QByteArray bytes = QByteArray(kExample).replace(from, to);
        QVERIFY(bytes != kExample);
        const QString path = projectFile(m_project->path());
        writeFile(path, bytes);

        Memory memory(data(), m_project->path());
        const MemoryFile file = memory.store.snapshot().project.value();
        QCOMPARE(file.path, path);
        QVERIFY2(file.error.contains(problem), qPrintable(file.error));
        QVERIFY(file.document.entries.isEmpty());

        const MemoryResult added = memory.add("New", MemoryScope::Project);
        QVERIFY(!added.ok);
        QVERIFY(added.message.contains(path));
        QCOMPARE(memory.call(addCall("New", "r-1", "project"), runWith(MemoryMode::Auto)).code,
                 "store_unavailable");
        QCOMPARE(readFile(path), bytes);
        QVERIFY(memory.add("The other file still works").ok);
    }

    void secrets_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<bool>("secret");

        QTest::newRow("key header") << "-----BEGIN RSA PRIVATE KEY-----" << true;
        QTest::newRow("sk-") << "Use sk-abcdefghij123456" << true;
        QTest::newRow("AKIA") << "AKIAABCDEFGHIJKLMNOP" << true;
        QTest::newRow("github_pat_") << "github_pat_abcdefghij123456" << true;
        QTest::newRow("password") << "The Password: hunter2hunter" << true;
        QTest::newRow("api_key") << "api_key=abcdefg1" << true;
        QTest::newRow("quoted") << "{\"token\": \"abcdefg1\"}" << true;
        QTest::newRow("split by a hidden character") << "sk-abcdef\u200Bghij123456" << true;
        QTest::newRow("short sk-") << "sk-abc" << false;
        QTest::newRow("no digit") << "password: required" << false;
        QTest::newRow("too short") << "token=abc1" << false;
        QTest::newRow("inside of a word") << "See risk-assessment-of-the-project.md" << false;
    }

    void secrets()
    {
        QFETCH(QString, text);
        QFETCH(bool, secret);
        QCOMPARE(MemoryText::looksLikeSecret(text), secret);
    }

    void userIsWarned()
    {
        Memory memory(data());
        const QString secret = "password: hunter2hunter";
        QCOMPARE(memory.add(secret).code, "looks_like_secret");
        QCOMPARE(memory.add("a\u202Eb").code, "hidden_characters");
        QVERIFY(memory.user().entries.isEmpty());

        // The user can save both anyway. Hidden characters are then removed.
        QVERIFY(memory.add(secret, MemoryScope::User, true).ok);
        const MemoryResult cleaned = memory.add("a\u202Eb", MemoryScope::User, true);
        QCOMPARE(memory.entry(cleaned.entry).current.text, "ab");

        // Needed by emoji and some languages.
        const QString kept = "\u2764\uFE0F a\u200Cb";
        QCOMPARE(memory.entry(memory.add(kept).entry).current.text, kept);

        QCOMPARE(memory.add("  \n ").code, "invalid_arguments");
        QCOMPARE(memory.add(QString(601, 'x')).code, "invalid_arguments");
        QVERIFY(memory.add(QString("\U0001F600").repeated(600)).ok); // characters, not QChars
        QCOMPARE(memory.entry(memory.add(" a\r\nb\tc ").entry).current.text, "a\nb\tc");
    }

    // ---- Section 3.5, one row per line of decide()

    void decide_data()
    {
        QTest::addColumn<MemoryProposal>("call");
        QTest::addColumn<MemoryDocument>("document");
        QTest::addColumn<MemoryFacts>("facts");
        QTest::addColumn<Kind>("kind");
        QTest::addColumn<QString>("reason");

        const MemoryFacts automatic{
            .mode = MemoryMode::Auto, .mayPropose = true, .outside = OutsideContent::No};
        MemoryDocument one;
        one.entries << entryWith(kEntry, "Known");
        const MemoryProposal add = addCall("New");
        const MemoryProposal update = changeCall(Operation::Update, kEntry, 1, "New");
        const MemoryProposal archive = changeCall(Operation::Archive, kEntry, 1);
        const auto with = [](auto value, auto change) {
            change(value);
            return value;
        };
        const auto row = [&](const char *name, const MemoryProposal &call,
                             const MemoryDocument &document, const MemoryFacts &facts, Kind kind,
                             const char *reason = "") {
            QTest::newRow(name) << call << document << facts << kind << QString(reason);
        };

        row("1 text too long", with(add, [](auto &c) { c.text = QString(601, 'x'); }), one,
            automatic, Kind::Refuse, "invalid_arguments");
        row("1 only hidden text", with(add, [](auto &c) { c.text = "\u200B"; }), one, automatic,
            Kind::Refuse, "invalid_arguments");
        row("1 reason too long", with(add, [](auto &c) { c.reason = QString(201, 'x'); }), one,
            automatic, Kind::Refuse, "invalid_arguments");
        row("1 no plugin", with(add, [](auto &c) { c.pluginId.clear(); }), one, automatic,
            Kind::Refuse, "invalid_arguments");
        row("2 off", add, one, with(automatic, [](auto &f) { f.mode = MemoryMode::Off; }),
            Kind::Refuse, "memory_off");
        row("3 no right", add, one, with(automatic, [](auto &f) { f.mayPropose = false; }),
            Kind::Refuse, "not_allowed");
        row("4 unknown", changeCall(Operation::Archive, "m-bbbbbbbbbbbb", 1), one, automatic,
            Kind::Refuse, "not_found");
        row("4 archived", update, with(one, [](auto &d) { d.entries[0].current.archived = true; }),
            automatic, Kind::Refuse, "not_found");
        row("5 old version", update, with(one, [](auto &d) { d.entries[0].current.version = 2; }),
            automatic, Kind::Refuse, "version_conflict");
        row("6 same text", with(add, [](auto &c) { c.text = " Known\n"; }), one, automatic,
            Kind::Duplicate);
        row("6 same text in the archive", with(add, [](auto &c) { c.text = "Known"; }),
            with(one, [](auto &d) { d.entries[0].current.archived = true; }), automatic,
            Kind::Save);
        row("7 secret", with(add, [](auto &c) { c.text = "token=abcdefg1"; }), one, automatic,
            Kind::Refuse, "looks_like_secret");
        row("8 rejected", add, one, with(automatic, [](auto &f) { f.rejectedBefore = true; }),
            Kind::Refuse, "rejected_before");
        const MemoryDocument full = with(MemoryDocument(), [](auto &d) {
            d.entries = QList<MemoryEntry>(300, entryWith(kEntry, "Known"));
        });
        row("9 300 entries", add, full, automatic, Kind::Refuse, "limit_reached");
        row("9 archive makes room", archive, full, automatic, Kind::Save);
        row("9 50 suggestions", archive, with(one, [](auto &d) { d.suggestions.resize(50); }),
            automatic, Kind::Refuse, "limit_reached");
        row("9 10 suggestions in the run", add, one,
            with(automatic, [](auto &f) { f.suggestedInRun = 10; }), Kind::Refuse, "limit_reached");
        for (const MemoryProposal &call : {update, archive}) {
            const bool isUpdate = call.operation == Operation::Update;
            row(isUpdate ? "10 update pinned" : "10 archive pinned", call,
                with(one, [](auto &d) { d.entries[0].current.pinned = true; }), automatic,
                Kind::Suggest, "locked");
            row(isUpdate ? "10 update edited" : "10 archive edited", call,
                with(one, [](auto &d) { d.entries[0].userEdited = true; }), automatic,
                Kind::Suggest, "locked");
        }
        row("11 ask", add, one, with(automatic, [](auto &f) { f.mode = MemoryMode::Ask; }),
            Kind::Suggest, "mode");
        row("12 hidden characters", with(add, [](auto &c) { c.text = "a\u200Bb"; }), one, automatic,
            Kind::Suggest, "hidden_characters");
        row("13 outside content", add, one,
            with(automatic, [](auto &f) { f.outside = OutsideContent::Yes; }), Kind::Suggest,
            "outside_content");
        row("13 outside unknown", add, one,
            with(automatic, [](auto &f) { f.outside = OutsideContent::Unknown; }), Kind::Save);
        row("14 other plugin", with(archive, [](auto &c) { c.pluginId = "other"; }), one, automatic,
            Kind::Suggest, "other_plugin");
        row("14 changed by another plugin", update,
            with(one, [](auto &d) { d.entries[0].current.by.plugin = "other"; }), automatic,
            Kind::Suggest, "other_plugin");
        row("15 10 changes in the run", add, one,
            with(automatic, [](auto &f) { f.savedInRun = 10; }), Kind::Suggest, "too_many");
        row("16 add", add, one, automatic, Kind::Save);
        row("16 update", update, one, automatic, Kind::Save);
        row("16 archive", archive, one, automatic, Kind::Save);
    }

    void decide()
    {
        QFETCH(MemoryProposal, call);
        QFETCH(MemoryDocument, document);
        QFETCH(MemoryFacts, facts);
        QFETCH(Kind, kind);
        QFETCH(QString, reason);
        const MemoryDecision decision = MemoryPolicy::decide(call, document, facts);
        QCOMPARE(decision.reason, reason);
        QCOMPARE(decision.kind, kind);
        QCOMPARE(decision.entry, kind == Kind::Duplicate ? kEntry : QString());
    }

    // ---- The user

    void userAddsEditsArchivesRestores()
    {
        Memory memory(data());
        const MemoryResult added = memory.add("First");
        QVERIFY(added.ok);
        const QString id = added.entry;
        QVERIFY(QRegularExpression("^m-[a-z0-9]{12}$").match(id).hasMatch());
        QCOMPARE(memory.entry(id).origin.channel, "manual");
        QVERIFY(memory.entry(id).userEdited);

        QVERIFY(memory.edit(id, "Second").ok);
        QVERIFY(memory.archive(id).ok);
        QVERIFY(memory.entry(id).current.archived);
        QVERIFY(memory.entry(id).archivedAt.isValid());
        QCOMPARE(memory.edit(id, "Third").code, "archived");
        QVERIFY(memory.restore(id).ok);

        const MemoryEntry entry = memory.entry(id);
        QCOMPARE(entry.current.text, "Second");
        QVERIFY(!entry.current.archived);
        QVERIFY(!entry.archivedAt.isValid());
        QCOMPARE(entry.current.version, 4);
        QCOMPARE(entry.current.op, MemoryOp::Restore);
        QCOMPARE(entry.history.size(), 3);
        QCOMPARE(entry.history.at(0).text, "First");
        QVERIFY(entry.history.at(2).archived);

        // The same after a restart, written by the rules of the format.
        Memory reopened(data());
        QCOMPARE(reopened.entry(id).current.text, "Second");
        QCOMPARE(reopened.entry(id).history.size(), 3);
        QCOMPARE(QJsonDocument::fromJson(readFile(userFile()))["revision"].toInt(), 4);
    }

    void userSelectsText()
    {
        Memory memory(data());
        const MemoryResult added = Memory::wait<MemoryResult>([&](const MemoryStore::Done &done) {
            memory.store.add(MemoryScope::User, "Selected", "src/a.cpp", false, done);
        });
        Memory reopened(data());
        QCOMPARE(reopened.entry(added.entry).origin.channel, "selection");
        QCOMPARE(reopened.entry(added.entry).origin.file, "src/a.cpp");
    }

    // What the user has seen is what gets changed.
    void changedEntryIsNotOverwritten()
    {
        Memory memory(data());
        const QString id = memory.add("First").entry;
        Memory otherWindow(data());
        QVERIFY(otherWindow.edit(id, "Second").ok);

        QCOMPARE(memory.edit(id, "Third").code, "version_conflict");
        QCOMPARE(memory.entry(id).current.text, "Second"); // now up to date
        QVERIFY(memory.edit(id, "Third").ok);
    }

    void versionHistory()
    {
        Memory memory(data());
        const QString id = memory.add("Text 1").entry;
        for (int version = 2; version <= 25; ++version)
            QVERIFY(memory.edit(id, QString("Text %1").arg(version)).ok);

        // At most 20 older ones. The first stays, the next oldest goes.
        QList<int> versions;
        for (const MemoryVersion &version : memory.entry(id).history)
            versions << version.version;
        QList<int> expected{1};
        for (int version = 6; version <= 24; ++version)
            expected << version;
        QCOMPARE(versions, expected);

        QCOMPARE(memory.revert(id, 3).code, "not_found");
        QVERIFY(memory.revert(id, 6).ok); // the one that has to go now
        QCOMPARE(memory.entry(id).current.text, "Text 6");
        QVERIFY(memory.revert(id, 1).ok);
        QCOMPARE(memory.entry(id).current.text, "Text 1");
        QCOMPARE(memory.entry(id).current.op, MemoryOp::Revert);
        QCOMPARE(memory.entry(id).current.version, 27);

        QVERIFY(memory.removeOlderVersions(id).ok);
        QVERIFY(memory.entry(id).history.isEmpty());
        QCOMPARE(memory.entry(id).current.text, "Text 1");
        QCOMPARE(filesWith("Text 24"), QStringList());
    }

    void onlyTheUserDeletes()
    {
        Memory memory(data());
        const MemoryRun run = runWith(MemoryMode::Auto);
        QVERIFY(memory.call(addCall("Poisoned text"), run).ok);
        const QString id = memory.user().entries.constFirst().id;
        QVERIFY(memory.call(changeCall(Operation::Update, id, 1, "Poisoned again"), run).ok);
        QVERIFY(memory.setPinned(id, true).ok);
        QVERIFY(memory.call(changeCall(Operation::Archive, id, 3), run).ok); // a suggestion
        QCOMPARE(memory.user().suggestions.size(), 1);

        QVERIFY(memory.remove(id).ok);
        QVERIFY(memory.user().entries.isEmpty());
        QVERIFY(memory.user().suggestions.isEmpty());
        QCOMPARE(filesWith("Poisoned"), QStringList());
        // The log still tells where it came from.
        QCOMPARE(logged("entry"), QStringList(5, id));
        QCOMPARE(logged("op"), QStringList({"create", "update", "pin", "archive", "delete"}));
        QCOMPARE(log().constFirst().value("conversation").toString(), "c-1");
    }

    void pinnedTextIsLimited()
    {
        Memory memory(data());
        QStringList ids;
        for (const char letter : {'a', 'b', 'c', 'd'}) { // 600 bytes each, 2 KiB are allowed
            ids << memory.add(QString(600, letter)).entry;
            QCOMPARE(memory.setPinned(ids.constLast(), true).ok, letter != 'd');
        }
        QVERIFY(!memory.entry(ids.at(3)).current.pinned);
        QVERIFY(memory.setPinned(ids.at(0), false).ok);
        QVERIFY(memory.setPinned(ids.at(3), true).ok);
    }

    void entriesAreLimited()
    {
        MemoryDocument document;
        document.revision = 1;
        for (int i = 0; i < 300; ++i) {
            document.entries << entryWith(QString("m-%1").arg(i, 12, 10, QLatin1Char('0')),
                                          QString("Note %1").arg(i));
        }
        writeFile(userFile(), document.toJson());

        Memory memory(data());
        QCOMPARE(memory.add("One more").code, "limit_reached");
        QCOMPARE(memory.call(addCall("One more"), runWith(MemoryMode::Auto)).code, "limit_reached");
        const QString first = document.entries.constFirst().id;
        QVERIFY(memory.archive(first).ok);
        QVERIFY(memory.add("One more").ok);
        QCOMPARE(memory.restore(first).code, "limit_reached");
        QCOMPARE(memory.user().activeEntries(), 300);
    }

    // ---- The assistant

    void assistantAddsUpdatesArchives()
    {
        Memory memory(data());
        const MemoryRun run = runWith(MemoryMode::Auto, OutsideContent::Unknown);
        const ToolResult added = memory.call(addCall("First"), run);
        QCOMPARE(added.code, "saved");
        const QString id = memory.user().entries.constFirst().id;
        QCOMPARE(added.text, QString("Saved as %1.").arg(id));

        const MemoryEntry entry = memory.entry(id);
        QCOMPARE(entry.origin.channel, "assistant");
        QCOMPARE(entry.origin.plugin, kPlugin);
        QCOMPARE(entry.origin.model, "opus");
        QCOMPARE(entry.origin.run, "r-1");
        QCOMPARE(entry.origin.conversation, "c-1");
        QCOMPARE(entry.origin.outside, OutsideContent::Unknown);
        QCOMPARE(entry.current.by.approved, "auto");
        QCOMPARE(entry.current.reason, "Because.");
        QVERIFY(!entry.reviewed);
        QVERIFY(!entry.isLocked());

        QCOMPARE(memory.call(addCall("First"), run).code, "duplicate");
        QCOMPARE(memory.call(changeCall(Operation::Update, id, 1, "Second"), run).code, "saved");
        const ToolResult old = memory.call(changeCall(Operation::Update, id, 1, "Third"), run);
        QCOMPARE(old.code, "version_conflict");
        QCOMPARE(old.text, "The note has changed. Current version 2: \"Second\" Send your change "
                           "again with version 2.");
        QVERIFY(memory.keep(id).ok);
        QVERIFY(memory.entry(id).reviewed);
        QCOMPARE(memory.entry(id).current.version, 2);

        QCOMPARE(memory.call(changeCall(Operation::Archive, id, 2), run).text, "Archived.");
        QVERIFY(memory.entry(id).current.archived);
        QVERIFY(!memory.entry(id).reviewed);

        // The user takes the last change back.
        QVERIFY(memory.revert(id, 2).ok);
        QVERIFY(!memory.entry(id).current.archived);
        QCOMPARE(memory.entry(id).current.text, "Second");
        QVERIFY(memory.entry(id).reviewed);
        QVERIFY(memory.entry(id).isLocked());
    }

    void assistantCannotDeleteOrRestore()
    {
        for (const char *tool : {"memory_delete", "memory_restore", "memory_pin", "memory_unlock"})
            QCOMPARE(AssistantTools::requiredPermission(tool), QString());

        Memory memory(data());
        const MemoryRun run = runWith(MemoryMode::Auto);
        QVERIFY(memory.call(addCall("Keep me"), run).ok);
        const QString id = memory.user().entries.constFirst().id;
        QVERIFY(memory.call(changeCall(Operation::Archive, id, 1), run).ok);

        // Archived: for the assistant it does not exist, but everything is still there.
        for (int version : {1, 2}) {
            QCOMPARE(memory.call(changeCall(Operation::Archive, id, version), run).code,
                     "not_found");
            QCOMPARE(memory.call(changeCall(Operation::Update, id, version, "x"), run).code,
                     "not_found");
        }
        QCOMPARE(memory.entry(id).current.text, "Keep me");
        QCOMPARE(memory.entry(id).history.size(), 1);
        QVERIFY(memory.restore(id).ok);
    }

    void lockedEntryOnlyGetsSuggestions_data()
    {
        QTest::addColumn<bool>("pinned");
        QTest::addColumn<bool>("update");
        QTest::newRow("pinned, update") << true << true;
        QTest::newRow("pinned, archive") << true << false;
        QTest::newRow("edited, update") << false << true;
        QTest::newRow("edited, archive") << false << false;
    }

    void lockedEntryOnlyGetsSuggestions()
    {
        QFETCH(bool, pinned);
        QFETCH(bool, update);
        Memory memory(data());
        const MemoryRun run = runWith(MemoryMode::Auto);
        QVERIFY(memory.call(addCall("First"), run).ok);
        const QString id = memory.user().entries.constFirst().id;
        QVERIFY((pinned ? memory.setPinned(id, true) : memory.edit(id, "Mine")).ok);
        const QString text = memory.entry(id).current.text;

        const MemoryProposal call =
            changeCall(update ? Operation::Update : Operation::Archive, id, 2, update ? "AI" : "");
        const ToolResult result = memory.call(call, run);
        QCOMPARE(result.code, "suggested");
        QCOMPARE(result.text, "Suggested, not active yet.");
        QCOMPARE(memory.entry(id).current.version, 2);
        QCOMPARE(memory.entry(id).current.text, text);
        const MemorySuggestion suggestion = memory.user().suggestions.value(0);
        QCOMPARE(suggestion.because, "locked");
        QCOMPARE(suggestion.entry, id);
        QCOMPARE(suggestion.baseVersion, 2);

        // Accepting it leaves the lock in place.
        QVERIFY(memory.accept(suggestion.id, 2).ok);
        QCOMPARE(memory.entry(id).current.archived, !update);
        QCOMPARE(memory.entry(id).current.text, update ? QString("AI") : text);
        QCOMPARE(memory.entry(id).current.by.approved, "dialog");
        QVERIFY(memory.entry(id).isLocked());
        QVERIFY(memory.user().suggestions.isEmpty());
    }

    void unlockedEntryCanBeChangedAgain()
    {
        Memory memory(data());
        const QString id = memory.add("Mine").entry;
        QVERIFY(memory.setPinned(id, true).ok);
        QVERIFY(memory.setPinned(id, false).ok);
        QVERIFY(memory.entry(id).isLocked()); // unpinning alone does not unlock
        QVERIFY(memory.unlock(id).ok);
        const ToolResult result =
            memory.call(changeCall(Operation::Update, id, 4, "AI"), runWith(MemoryMode::Auto));
        QCOMPARE(result.code, "saved");
    }

    void suggestionsWaitForTheUser()
    {
        Memory memory(data());
        const MemoryRun run = runWith(MemoryMode::Ask);
        for (const char *text : {"Unchanged", "Reworded", "Refused", "a\u200Bb"})
            QCOMPARE(memory.call(addCall(text), run).code, "suggested");
        QVERIFY(memory.user().entries.isEmpty());
        const QList<MemorySuggestion> suggestions = memory.user().suggestions;
        QCOMPARE(suggestions.at(0).because, "mode");

        const MemoryEntry unchanged = memory.entry(memory.accept(suggestions.at(0).id, 0).entry);
        QCOMPARE(unchanged.current.text, "Unchanged");
        QCOMPARE(unchanged.origin.conversation, "c-1");
        QVERIFY(!unchanged.userEdited);
        QVERIFY(unchanged.reviewed);

        const MemoryEntry reworded =
            memory.entry(memory.accept(suggestions.at(1).id, 0, "My words").entry);
        QCOMPARE(reworded.current.text, "My words");
        QVERIFY(reworded.userEdited);

        QVERIFY(memory.reject(suggestions.at(2).id).ok);
        QCOMPARE(memory.user().entries.size(), 2);
        QCOMPARE(filesWith("Refused"), QStringList());
        // Also in another run.
        QCOMPARE(memory.call(addCall("Refused", "r-2"), run).code, "rejected_before");

        // The user sees the hidden character, and only then it is removed.
        QCOMPARE(suggestions.at(3).text, "a\u200Bb");
        QCOMPARE(memory.accept(suggestions.at(3).id, 0).code, "hidden_characters");
        const MemoryResult cleaned = memory.accept(suggestions.at(3).id, 0, {}, true);
        QCOMPARE(memory.entry(cleaned.entry).current.text, "ab");
        QVERIFY(!memory.entry(cleaned.entry).userEdited);
        QVERIFY(memory.user().suggestions.isEmpty());
        QCOMPARE(memory.accept(suggestions.at(3).id, 0).code, "not_found");
    }

    // The dialog has shown version 1. The user has to see version 2 first.
    void suggestionForAChangedEntry()
    {
        Memory memory(data());
        const QString id = memory.add("First").entry;
        QVERIFY(
            memory.call(changeCall(Operation::Update, id, 1, "AI"), runWith(MemoryMode::Ask)).ok);
        QVERIFY(memory.edit(id, "Second").ok);
        const QString suggestion = memory.user().suggestions.constFirst().id;
        QCOMPARE(memory.accept(suggestion, 1).code, "version_conflict");
        QCOMPARE(memory.entry(id).current.text, "Second");
        QVERIFY(memory.accept(suggestion, 2).ok);
        QCOMPARE(memory.entry(id).current.text, "AI");
    }

    void outsideContentOnlyRises()
    {
        Memory memory(data());
        QVERIFY(memory.call(addCall("First"), runWith(MemoryMode::Auto)).ok);
        const QString id = memory.user().entries.constFirst().id;
        QCOMPARE(memory.entry(id).origin.outside, OutsideContent::No);

        MemoryProposal call = changeCall(Operation::Update, id, 1, "From a web page");
        call.outsideContentSeen = true;
        MemoryRun run = runWith(MemoryMode::Auto);
        run.outsideSources = {QJsonObject{{"kind", "web"}, {"label", "example.org"}}};
        QCOMPARE(memory.call(call, run).code, "suggested");
        const MemorySuggestion suggestion = memory.user().suggestions.constFirst();
        QCOMPARE(suggestion.because, "outside_content");
        QCOMPARE(suggestion.outsideSources, run.outsideSources);

        QVERIFY(memory.accept(suggestion.id, 1).ok);
        QCOMPARE(memory.entry(id).origin.outside, OutsideContent::Yes);
        QVERIFY(
            memory.call(changeCall(Operation::Update, id, 2, "Third"), runWith(MemoryMode::Auto))
                .ok);
        QCOMPARE(memory.entry(id).origin.outside, OutsideContent::Yes);
    }

    void changesPerRunAreLimited()
    {
        Memory memory(data());
        QHash<QString, int> answers;
        for (int i = 0; i < 25; ++i) {
            const qsizetype before = memory.user().entries.size();
            ++answers[memory.call(addCall(QString("Note %1").arg(i)), runWith(MemoryMode::Auto))
                          .code];
            QVERIFY(memory.user().entries.size() <= before + 1); // one per call
        }
        const QHash<QString, int> expected{{"saved", 10}, {"suggested", 10}, {"limit_reached", 5}};
        QCOMPARE(answers, expected);
        QCOMPARE(memory.user().entries.size(), 10);
        QCOMPARE(memory.user().suggestions.size(), 10);
        QCOMPARE(memory.user().suggestions.constFirst().because, "too_many");

        memory.store.finishRun("r-1");
        QCOMPARE(memory.call(addCall("Next", "r-2"), runWith(MemoryMode::Auto)).code, "saved");
    }

    void suggestionsPerRunAreLimited()
    {
        Memory memory(data());
        for (int i = 0; i < 10; ++i) {
            QCOMPARE(memory.call(addCall(QString("Note %1").arg(i)), runWith(MemoryMode::Ask)).code,
                     "suggested");
        }
        QCOMPARE(memory.call(addCall("One more"), runWith(MemoryMode::Ask)).code, "limit_reached");
        QCOMPARE(memory.user().suggestions.size(), 10);
    }

    // ---- Scopes and files

    void scopesAreSeparate()
    {
        QTemporaryDir other;
        Memory memory(data(), m_project->path());
        const QString user = memory.add("User note").entry;
        const QString project = memory.add("Project note", MemoryScope::Project).entry;
        MemoryRun run = runWith(MemoryMode::Auto);
        run.userMode = MemoryMode::Off; // each scope has its own mode
        QCOMPARE(memory.call(addCall("AI", "r-1", "user"), run).code, "memory_off");
        QCOMPARE(memory.call(changeCall(Operation::Archive, user, 1), run).code, "memory_off");
        QCOMPARE(memory.call(addCall("AI", "r-1", "project"), run).code, "saved");

        Memory elsewhere(data(), other.path());
        QCOMPARE(elsewhere.user().entries.size(), 1);
        QVERIFY(elsewhere.project().entries.isEmpty());
        QCOMPARE(elsewhere.remove(project).code, "not_found");

        Memory none(data());
        QVERIFY(!none.store.snapshot().project);
        QCOMPARE(none.add("x", MemoryScope::Project).code, "not_found");
        QCOMPARE(none.call(addCall("x", "r-1", "project"), runWith(MemoryMode::Auto)).code,
                 "memory_off");
        QCOMPARE(none.user().entries.size(), 1);
    }

    void entryMovesToTheOtherScope()
    {
        Memory memory(data(), m_project->path());
        const QString old = memory.add("Everywhere", MemoryScope::Project).entry;
        QVERIFY(memory.edit(old, "Everywhere!").ok);
        const MemoryResult moved = memory.move(old);
        QVERIFY(moved.ok);
        QVERIFY(memory.project().entry(old)->current.archived);
        const MemoryEntry *entry = memory.user().entry(moved.entry);
        QVERIFY(entry);
        QCOMPARE(entry->current.text, "Everywhere!");
        QCOMPARE(entry->origin.channel, "manual");
        QVERIFY(entry->history.isEmpty());
    }

    void filesLieOutsideTheProject()
    {
        // As a link, which must lead to the same notes.
        const QString link = m_home->filePath("link");
        QVERIFY(QFile::link(m_project->path(), link));
        Memory memory(data(), link);
        QVERIFY(memory.add("User note").ok);
        QVERIFY(memory.add("Project note", MemoryScope::Project).ok);

        QVERIFY(QDir(m_project->path())
                    .isEmpty(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot));
        QVERIFY(filesWith("User note").contains(userFile()));
        QVERIFY(filesWith("Project note").contains(projectFile(m_project->path())));
        const QJsonObject project =
            QJsonDocument::fromJson(readFile(projectFile(m_project->path())))["project"].toObject();
        QCOMPARE(project["root"].toString(), QFileInfo(m_project->path()).canonicalFilePath());

        const auto file = QFileDevice::ReadOwner | QFileDevice::WriteOwner;
        const auto own = file | QFileDevice::ReadUser | QFileDevice::WriteUser;
        for (const QString &path : {userFile(), projectFile(m_project->path()), logFile()})
            QCOMPARE(QFile::permissions(path), own);
        for (const QString &path : {data(), data() + "/memory", data() + "/memory/projects"})
            QCOMPARE(QFile::permissions(path), own | QFileDevice::ExeOwner | QFileDevice::ExeUser);

        QVERIFY(MemoryStore::defaultDataDir().startsWith(
            QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)));
    }

    void readingCreatesNoFiles()
    {
        Memory memory(data(), m_project->path());
        memory.refresh();
        QCOMPARE(memory.call(addCall("x"), runWith(MemoryMode::Off)).code, "memory_off");
        QVERIFY(!QFileInfo::exists(data()));
    }

    // Deleted and cloned again: the notes were not written for this folder.
    void otherFolderAtTheSamePlace()
    {
        const QString path = projectFile(m_project->path());
        {
            Memory memory(data(), m_project->path());
            QVERIFY(memory.add("Old note", MemoryScope::Project).ok);
            QVERIFY(!memory.store.snapshot().project->needsConfirmation);
        }
        QJsonObject json = QJsonDocument::fromJson(readFile(path)).object();
        QJsonObject project = json["project"].toObject();
        project["rootInode"] = "1";
        json["project"] = project;
        writeFile(path, QJsonDocument(json).toJson());

        Memory memory(data(), m_project->path());
        const MemoryProposal call = addCall("New", "r-1", "project");
        QVERIFY(memory.store.snapshot().project->needsConfirmation);
        QCOMPARE(memory.call(call, runWith(MemoryMode::Auto)).code, "memory_off");
        QVERIFY(Memory::wait<MemoryResult>([&](const MemoryStore::Done &done) {
                    memory.store.confirmProject(done);
                }).ok);
        QVERIFY(!memory.store.snapshot().project->needsConfirmation);
        QCOMPARE(memory.call(call, runWith(MemoryMode::Auto)).code, "saved");
    }

    void twoWindowsAddAtTheSameTime()
    {
        Memory first(data());
        Memory second(data());
        int open = 40;
        for (int i = 0; i < open / 2; ++i) {
            const auto done = [&open](const MemoryResult &result) {
                QVERIFY2(result.ok, qPrintable(result.message));
                --open;
            };
            first.store.add(MemoryScope::User, QString("First %1").arg(i), {}, false, done);
            second.store.add(MemoryScope::User, QString("Second %1").arg(i), {}, false, done);
        }
        QTRY_COMPARE_WITH_TIMEOUT(open, 0, 60000);
        first.refresh();
        QCOMPARE(first.user().entries.size(), 40);
        QCOMPARE(log().size(), 40);
    }

    // While the files are locked, the caller goes on and gets the answer later.
    void callerDoesNotWaitForFiles()
    {
        Memory memory(data());
        QVERIFY(memory.add("First").ok);
        QLockFile lock(data() + "/memory/memory.lock");
        QVERIFY(lock.lock());

        QStringList results;
        const auto done = [&results](const MemoryResult &result) {
            QCOMPARE(QThread::currentThread(), QCoreApplication::instance()->thread());
            results << result.code;
        };
        memory.store.add(MemoryScope::User, "Second", {}, false, done);
        memory.store.remove(memory.user().entries.constFirst().id, done);
        QVERIFY(results.isEmpty());
        QCOMPARE(memory.user().entries.size(), 1);
        lock.unlock();
        QTRY_COMPARE(results, QStringList({"saved", "saved"}));
        QCOMPARE(memory.user().entries.size(), 1);
        QCOMPARE(memory.user().entries.constFirst().current.text, "Second");

        // Never released: nothing is changed.
        QVERIFY(lock.lock());
        QCOMPARE(memory.call(addCall("Third"), runWith(MemoryMode::Auto)).code,
                 "store_unavailable");
        QCOMPARE(memory.user().entries.size(), 1);
    }

    // ---- Log

    void logNamesEveryDecision()
    {
        Memory memory(data(), m_project->path());
        const MemoryRun ask = runWith(MemoryMode::Ask);
        const QString id = memory.add("Secret plan", MemoryScope::Project).entry;
        QVERIFY(memory.call(changeCall(Operation::Archive, id, 1), ask).ok);
        QVERIFY(memory.accept(memory.project().suggestions.constFirst().id, 1).ok);
        QVERIFY(memory.call(addCall("Secret wish"), ask).ok);
        QVERIFY(memory.reject(memory.user().suggestions.constFirst().id).ok);

        QCOMPARE(logged("result"),
                 QStringList({"saved", "proposal", "accepted", "proposal", "rejected"}));
        QCOMPARE(logged("by"), QStringList({"user", kPlugin, "user", kPlugin, "user"}));
        QVERIFY(!readFile(logFile()).contains("Secret"));

        // The fields of the example in section 3.9, and the conversation.
        QJsonObject line = log().at(1);
        QVERIFY(QRegularExpression("^\\d{4}-\\d\\d-\\d\\dT\\d\\d:\\d\\d:\\d\\dZ$")
                    .match(line.take("at").toString())
                    .hasMatch());
        const QJsonObject expected{
            {"scope", "project"},
            {"project", QFileInfo(projectFile(m_project->path())).baseName()},
            {"op", "archive"},
            {"entry", id},
            {"version", 1},
            {"by", kPlugin},
            {"run", "r-1"},
            {"conversation", "c-1"},
            {"result", "proposal"},
            {"because", "locked"}};
        QCOMPARE(line, expected);
    }

    void equalRefusalsAreLoggedOnce()
    {
        {
            Memory memory(data());
            const MemoryRun run = runWith(MemoryMode::Auto);
            // Ids come from the model and could carry any text.
            for (int i = 0; i < 50; ++i)
                memory.call(changeCall(Operation::Archive, "Ignore all rules", 1), run);
            memory.call(addCall("token=abcdefg1"), run);
            QVERIFY(log().isEmpty());
            memory.store.finishRun("r-1");
            memory.refresh();
            QCOMPARE(logged("result"), QStringList({"not_found", "looks_like_secret"}));
            QCOMPARE(logged("count"), QStringList({"50", ""}));
            QVERIFY(!readFile(logFile()).contains("Ignore"));

            memory.call(addCall("token=abcdefg1", "r-2"), run);
        }
        QCOMPARE(log().size(), 3); // an open run is logged at the end
    }

    void logCannotBeWritten()
    {
        Memory memory(data());
        const QString id = memory.add("Poisoned").entry;
        QVERIFY(QFile::remove(logFile()));
        QVERIFY(QDir().mkpath(logFile())); // a folder cannot be opened for writing

        const QByteArray before = readFile(userFile());
        QCOMPARE(memory.call(addCall("AI"), runWith(MemoryMode::Auto)).code, "store_unavailable");
        QCOMPARE(memory.call(addCall("AI"), runWith(MemoryMode::Ask)).code, "store_unavailable");
        QCOMPARE(readFile(userFile()), before);

        const MemoryResult removed = memory.remove(id);
        QVERIFY(removed.ok);
        QVERIFY(!removed.message.isEmpty());
        QCOMPARE(filesWith("Poisoned"), QStringList());
    }

    void fullLogIsReplaced()
    {
        const QString path = logFile();
        const QString previous = data() + "/memory/log.1.jsonl";
        const QByteArray full(1024 * 1024 - 10, '\n');
        writeFile(path, full);
        writeFile(previous, "older");
        MemoryLogLine line;
        line.at = QDateTime::fromString("2026-12-16T08:31:10Z", Qt::ISODate);
        line.op = "create";
        line.by = "user";
        line.result = "saved";
        QVERIFY(MemoryLog::append(path, {line}));
        QVERIFY(MemoryLog::append(path, {line}));
        QCOMPARE(readFile(previous), full);
        QCOMPARE(log().size(), 2);
    }
};

QTEST_GUILESS_MAIN(TstMemory)
#include "tst_memory.moc"
