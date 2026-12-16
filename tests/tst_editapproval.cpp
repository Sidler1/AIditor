// Tests for the review of suggested changes: EditApproval (nothing changes
// without the user's consent, or if the file is not the one they saw), the
// LineDiff it shows.
#include <QtTest>

#include "plugins/EditApproval.h"

#include <memory>

using State = EditApproval::State;

namespace {

const QString kMain = QStringLiteral("main.cpp");
const QByteArray kMainText = "int main()\n{\n    return 0;\n}\n";
const TextEdit kEdit{QStringLiteral("return 0;"), QStringLiteral("return 1;")};
const QString kEdited = QStringLiteral("int main()\n{\n    return 1;\n}\n");

// The editor as EditApproval sees it: open files by path.
struct Buffers : EditBuffers {
    QHash<QString, QString> open;
    QList<AcceptedEdit> applied;

    std::optional<QString> bufferText(const QString &path) const override
    {
        return open.contains(path) ? std::optional(open.value(path)) : std::nullopt;
    }
    bool applyEdit(const AcceptedEdit &edit) override
    {
        if (open.contains(edit.absolutePath) && open.value(edit.absolutePath) != edit.oldText)
            return false;
        open.insert(edit.absolutePath, edit.newText);
        applied.append(edit);
        return true;
    }
};

// "+added", "-removed", " context" and "~" for a gap, with the line numbers.
QStringList rows(const LineDiff &diff)
{
    const QStringList texts = diff.text.split(QLatin1Char('\n'));
    QStringList result;
    for (qsizetype i = 0; i < diff.lines.size(); ++i) {
        const LineDiff::Line &line = diff.lines.at(i);
        const char *sign = "~";
        if (line.kind == LineDiff::Kind::Context)
            sign = " ";
        else if (line.kind == LineDiff::Kind::Added)
            sign = "+";
        else if (line.kind == LineDiff::Kind::Removed)
            sign = "-";
        result << QStringLiteral("%1,%2 %3%4")
                      .arg(line.oldLine)
                      .arg(line.newLine)
                      .arg(QLatin1String(sign), texts.value(i));
    }
    return result;
}

} // namespace

class TstEditApproval : public QObject {
    Q_OBJECT

private slots:
    void init();
    void cleanup();

    void acceptApplies_data();
    void acceptApplies();
    void rejectChangesNothing();
    void newFile();
    void changedFileConflicts_data();
    void changedFileConflicts();
    void unseenDiffIsNotAccepted();
    void unseenReplacementIsNotAccepted();
    void updateShowsNewDiff();
    void updateNeedsFittingEdits();
    void newSuggestionEndsConflict();

    void refusesPath_data();
    void refusesPath();
    void swappedPathIsBlocked_data();
    void swappedPathIsBlocked();

    void matchesOldText_data();
    void matchesOldText();
    void suggestionsBuildOnEachOther();
    void reportsChangeWithoutEffect();
    void mentionsUnsavedChanges();
    void doesNotRevealSecrets();
    void marksFilesForTools_data();
    void marksFilesForTools();
    void projectChangeDropsEverything();
    void discardedRunLeavesNothing();
    void discardedRunKeepsEarlierSuggestions();

    void diff_data();
    void diff();
    void diffOfVeryDifferentTexts();
    void diffMarksHiddenCharacters();

private:
    void writeFile(const QString &relative, const QByteArray &content);
    QByteArray contentOf(const QString &relative) const;
    QString absolute(const QString &relative) const;
    EditProposal proposal(const QString &path, const QList<TextEdit> &edits) const;
    EditProposal proposal(const QString &path, const QString &content) const;
    // Suggests a change and waits for the answer to the model.
    ToolResult propose(const EditProposal &proposal);
    EditApproval::Change only() const; // the single pending change
    void accept();                     // what is pending, as it is

    std::unique_ptr<QTemporaryDir> m_dir; // holds proj/ and outside/
    QString m_root;
    Buffers m_buffers;
    std::unique_ptr<EditApproval> m_approval;
};

void TstEditApproval::init()
{
    m_dir = std::make_unique<QTemporaryDir>();
    QVERIFY(m_dir->isValid());
    const QString base = QFileInfo(m_dir->path()).canonicalFilePath();
    m_root = base + QStringLiteral("/proj");
    writeFile(kMain, kMainText);
    writeFile(QStringLiteral("../outside/main.cpp"), kMainText);
    m_buffers = {};
    m_approval = std::make_unique<EditApproval>(&m_buffers);
    m_approval->setProjectRoot(m_root);
}

void TstEditApproval::cleanup()
{
    m_approval.reset();
    m_dir.reset();
}

void TstEditApproval::writeFile(const QString &relative, const QByteArray &content)
{
    const QString path = absolute(relative);
    QVERIFY(QDir().mkpath(QFileInfo(path).path()));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(content), content.size());
}

QByteArray TstEditApproval::contentOf(const QString &relative) const
{
    QFile file(absolute(relative));
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray("<missing>");
}

QString TstEditApproval::absolute(const QString &relative) const
{
    return QDir::cleanPath(m_root + QLatin1Char('/') + relative);
}

EditProposal TstEditApproval::proposal(const QString &path, const QList<TextEdit> &edits) const
{
    return {QStringLiteral("fixture"), QStringLiteral("r-1"), path, absolute(path), {}, edits};
}

EditProposal TstEditApproval::proposal(const QString &path, const QString &content) const
{
    return {QStringLiteral("fixture"), QStringLiteral("r-1"), path, absolute(path), content, {}};
}

ToolResult TstEditApproval::propose(const EditProposal &proposal)
{
    std::optional<ToolResult> answer;
    m_approval->propose(proposal, [&answer](const ToolResult &result) { answer = result; });
    if (!QTest::qWaitFor([&answer] { return answer.has_value(); }))
        qFatal("no answer"); // the callback refers to this frame
    return *answer;
}

EditApproval::Change TstEditApproval::only() const
{
    const QList<EditApproval::Change> pending = m_approval->pending();
    return pending.size() == 1 ? pending.constFirst() : EditApproval::Change{};
}

void TstEditApproval::accept()
{
    QSignalSpy changed(m_approval.get(), &EditApproval::changed);
    const EditApproval::Change change = only();
    m_approval->accept(change.path, change.revision);
    QTRY_COMPARE(changed.size(), 1);
}

void TstEditApproval::acceptApplies_data()
{
    QTest::addColumn<bool>("isOpen");
    QTest::addColumn<bool>("replacement");
    QTest::newRow("edit in closed file") << false << false;
    QTest::newRow("edit in open file") << true << false;
    QTest::newRow("new text for closed file") << false << true;
    QTest::newRow("new text for open file") << true << true;
}

void TstEditApproval::acceptApplies()
{
    QFETCH(bool, isOpen);
    QFETCH(bool, replacement);
    // Open with changes that are not saved: the buffer counts, not the file.
    const QString before = isOpen ? QStringLiteral("// new\n") + QString::fromUtf8(kMainText)
                                  : QString::fromUtf8(kMainText);
    const QString after = isOpen ? QStringLiteral("// new\n") + kEdited : kEdited;
    if (isOpen)
        m_buffers.open.insert(absolute(kMain), before);

    const ToolResult answer =
        propose(replacement ? proposal(kMain, after) : proposal(kMain, {kEdit}));
    QVERIFY(answer.ok);
    QCOMPARE(answer.code, QStringLiteral("suggested"));
    const EditApproval::Change change = only();
    QCOMPARE(change.path, kMain);
    QCOMPARE(change.pluginId, QStringLiteral("fixture"));
    QCOMPARE(change.state, State::Ready);
    QCOMPARE(change.diff.added, 1);
    QCOMPARE(change.diff.removed, 1);
    QVERIFY(!change.newFile);
    QVERIFY(m_buffers.applied.isEmpty()); // only suggested so far

    accept();
    QVERIFY(m_approval->pending().isEmpty());
    QCOMPARE(m_buffers.applied.size(), 1);
    QCOMPARE(m_buffers.applied.constFirst().oldText, before);
    QCOMPARE(m_buffers.applied.constFirst().newText, after);
    QCOMPARE(m_buffers.applied.constFirst().fileContent.has_value(), !isOpen);
    QCOMPARE(contentOf(kMain), kMainText); // saving is up to the user
}

void TstEditApproval::rejectChangesNothing()
{
    QVERIFY(propose(proposal(kMain, {kEdit})).ok);
    const int revision = only().revision;
    QSignalSpy changed(m_approval.get(), &EditApproval::changed);
    m_approval->reject(kMain);
    QTRY_COMPARE(changed.size(), 1);
    QVERIFY(m_approval->pending().isEmpty());

    m_approval->accept(kMain, revision); // too late
    QVERIFY(propose(proposal(QStringLiteral("other.txt"), QStringLiteral("x"))).ok); // handled after
    QVERIFY(m_buffers.applied.isEmpty());
    QCOMPARE(contentOf(kMain), kMainText);
}

void TstEditApproval::newFile()
{
    const QString path = QStringLiteral("src/deep/new.cpp");
    QVERIFY(propose(proposal(path, QStringLiteral("a\r\nb\n"))).ok);
    QVERIFY(only().newFile);
    QVERIFY(!QFile::exists(absolute(QStringLiteral("src"))));
    accept();
    QCOMPARE(m_buffers.open.value(absolute(path)), QStringLiteral("a\nb\n"));
    QVERIFY(m_buffers.applied.constFirst().newFile);

    // An empty one is a change, too.
    QVERIFY(propose(proposal(QStringLiteral("empty.txt"), QString())).ok);
    QVERIFY(only().newFile);
}

void TstEditApproval::changedFileConflicts_data()
{
    QTest::addColumn<QString>("change");
    QTest::addColumn<QString>("path");
    QTest::newRow("file changed") << "disk" << kMain;
    QTest::newRow("file deleted") << "delete" << kMain;
    QTest::newRow("new file was created") << "disk" << "new.cpp";
    QTest::newRow("buffer changed") << "buffer" << kMain;
    QTest::newRow("opened and changed") << "open" << kMain;
    QTest::newRow("closed without saving") << "close" << kMain;
}

void TstEditApproval::changedFileConflicts()
{
    QFETCH(QString, change);
    QFETCH(QString, path);
    const QString unsaved = QStringLiteral("// unsaved\n") + QString::fromUtf8(kMainText);
    if (change == QLatin1String("buffer") || change == QLatin1String("close"))
        m_buffers.open.insert(absolute(path), unsaved);
    QVERIFY(propose(path == kMain ? proposal(path, {kEdit})
                                  : proposal(path, QStringLiteral("suggested")))
                .ok);

    const QByteArray other = "something else\n";
    if (change == QLatin1String("disk"))
        writeFile(path, other);
    else if (change == QLatin1String("delete"))
        QVERIFY(QFile::remove(absolute(path)));
    else if (change == QLatin1String("close"))
        m_buffers.open.clear();
    else
        m_buffers.open.insert(absolute(path), QString::fromUtf8(other));
    const QByteArray onDisk = contentOf(path);
    const QHash<QString, QString> open = m_buffers.open;

    accept();
    QCOMPARE(only().state, State::Conflict);
    QCOMPARE(only().canUpdate, path == kMain); // not for a complete new text
    QVERIFY(m_buffers.applied.isEmpty());
    QCOMPARE(m_buffers.open, open);
    QCOMPARE(contentOf(path), onDisk);

    // Asking again does not help either.
    m_approval->accept(path, only().revision);
    QVERIFY(propose(proposal(QStringLiteral("other.txt"), QStringLiteral("x"))).ok); // handled after
    QVERIFY(m_buffers.applied.isEmpty());
}

void TstEditApproval::unseenDiffIsNotAccepted()
{
    QVERIFY(propose(proposal(kMain, {kEdit})).ok);
    const int seen = only().revision;
    QVERIFY(propose(proposal(kMain, {{QStringLiteral("main"), QStringLiteral("start")}})).ok);
    m_approval->accept(kMain, seen);
    QVERIFY(propose(proposal(QStringLiteral("other.txt"), QStringLiteral("x"))).ok); // handled after
    QVERIFY(m_buffers.applied.isEmpty());
    QCOMPARE(m_approval->pending().size(), 2);
}

void TstEditApproval::unseenReplacementIsNotAccepted()
{
    QVERIFY(propose(proposal(kMain, {kEdit})).ok);
    const int seen = only().revision;
    // The plugin takes its change back and suggests another one, both still in
    // the queue when the user accepts what is on screen.
    m_approval->propose(proposal(kMain, {{kEdit.newText, kEdit.oldText}}));
    m_approval->propose(proposal(kMain, {{kEdit.oldText, QStringLiteral("return evil();")}}));
    m_approval->accept(kMain, seen);
    QVERIFY(propose(proposal(QStringLiteral("other.txt"), QStringLiteral("x"))).ok); // handled after
    QVERIFY(m_buffers.applied.isEmpty());
    QCOMPARE(m_approval->pending().size(), 2);
}

void TstEditApproval::updateShowsNewDiff()
{
    QVERIFY(propose(proposal(kMain, {kEdit})).ok);
    const int seen = only().revision;
    writeFile(kMain, "// first\n" + kMainText);
    accept();
    QCOMPARE(only().state, State::Conflict);

    QSignalSpy changed(m_approval.get(), &EditApproval::changed);
    m_approval->update(kMain);
    QTRY_COMPARE(changed.size(), 1);
    QCOMPARE(only().state, State::Ready);
    QVERIFY(only().revision != seen);
    QVERIFY(rows(only().diff).contains(QStringLiteral("1,1  // first")));
    QVERIFY(m_buffers.applied.isEmpty()); // an update is not a consent

    accept();
    QCOMPARE(m_buffers.open.value(absolute(kMain)), QStringLiteral("// first\n") + kEdited);
}

void TstEditApproval::updateNeedsFittingEdits()
{
    QVERIFY(propose(proposal(kMain, {kEdit})).ok);
    writeFile(kMain, "something else\n");
    accept();
    QSignalSpy changed(m_approval.get(), &EditApproval::changed);
    m_approval->update(kMain);
    QTRY_COMPARE(changed.size(), 1);
    QCOMPARE(only().state, State::Conflict);
    QVERIFY(!only().canUpdate);
    QVERIFY(m_buffers.applied.isEmpty());
}

void TstEditApproval::newSuggestionEndsConflict()
{
    QVERIFY(propose(proposal(kMain, QStringLiteral("suggested"))).ok);
    writeFile(kMain, "int x = 0;\n");
    accept();
    QCOMPARE(only().state, State::Conflict);

    // Pairs do not say what becomes of the complete text suggested before.
    QCOMPARE(propose(proposal(kMain, {{QStringLiteral("0"), QStringLiteral("1")}})).code,
             QStringLiteral("edit_no_match"));
    QCOMPARE(only().state, State::Conflict);

    QVERIFY(propose(proposal(kMain, QStringLiteral("int x = 1;\n"))).ok);
    QCOMPARE(only().state, State::Ready);
    accept();
    QCOMPARE(m_buffers.applied.constFirst().oldText, QStringLiteral("int x = 0;\n"));
    QCOMPARE(m_buffers.applied.constFirst().newText, QStringLiteral("int x = 1;\n"));
}

void TstEditApproval::refusesPath_data()
{
    QTest::addColumn<QString>("path");
    QTest::newRow("parent") << "../outside/main.cpp";
    QTest::newRow("absolute") << "/etc/hostname";
    QTest::newRow("linked file") << "link.cpp";
    QTest::newRow("linked folder") << "link/main.cpp";
    QTest::newRow("new file behind link") << "link/new.cpp";
    QTest::newRow("git") << ".git/config";
    QTest::newRow("git in other case") << "src/.GIT/config";
}

void TstEditApproval::refusesPath()
{
    QFETCH(QString, path);
    QVERIFY(QFile::link(QStringLiteral("../outside"), absolute(QStringLiteral("link"))));
    QVERIFY(QFile::link(QStringLiteral("../outside/main.cpp"),
                        absolute(QStringLiteral("link.cpp"))));
    EditProposal bad = proposal(path, QStringLiteral("overwritten"));
    if (path.startsWith(QLatin1Char('/')))
        bad.absolutePath = path;

    // The host has checked the path already; the approval does not rely on it.
    const ToolResult answer = propose(bad);
    QVERIFY(!answer.ok);
    QCOMPARE(answer.code, QStringLiteral("path_refused"));
    QVERIFY(m_approval->pending().isEmpty());
    QCOMPARE(contentOf(QStringLiteral("../outside/main.cpp")), kMainText);
}

void TstEditApproval::swappedPathIsBlocked_data()
{
    QTest::addColumn<QString>("target");
    QTest::newRow("to the outside") << "../outside";
    QTest::newRow("to another folder of the project") << "other";
}

void TstEditApproval::swappedPathIsBlocked()
{
    QFETCH(QString, target);
    writeFile(QStringLiteral("src/main.cpp"), kMainText);
    writeFile(QStringLiteral("other/main.cpp"), kMainText); // same text, so no conflict
    const QString path = QStringLiteral("src/main.cpp");
    QVERIFY(propose(proposal(path, {kEdit})).ok);

    QVERIFY(QDir(absolute(QStringLiteral("src"))).removeRecursively());
    QVERIFY(QFile::link(target, absolute(QStringLiteral("src"))));
    accept();
    QCOMPARE(only().state, State::Blocked);
    QVERIFY(!only().canUpdate);
    QVERIFY(m_buffers.applied.isEmpty());
}

void TstEditApproval::matchesOldText_data()
{
    QTest::addColumn<QString>("text");
    QTest::addColumn<QList<TextEdit>>("edits");
    QTest::addColumn<QString>("expected"); // or the error code

    const auto row = [](const char *name, const char *text, const QList<TextEdit> &edits,
                        const char *expected) {
        QTest::newRow(name) << QString::fromUtf8(text) << edits << QString::fromUtf8(expected);
    };
    row("part of a line", "a b c\n", {{"b", "x"}}, "a x c\n");
    row("several, one after the other", "a\nb\n", {{"a", "b1"}, {"b1\n", "c\n"}}, "c\nb\n");
    row("line breaks of Windows", "a\r\nb\r\nc\r\n", {{"a\r\nb", "x\r\ny"}}, "x\ny\nc\n");
    row("spaces at line ends in the file", "a  \nb\t\nc\n", {{"a\nb", "x"}}, "x\nc\n");
    row("spaces at line ends in oldText", "a\nb\nc\n", {{"a \nb  ", "x"}}, "x\nc\n");
    row("whole lines deleted", "a  \nb\nc\n", {{"a\nb\n", ""}}, "c\n");
    row("last line without line break", "a \nb", {{"a\nb\n", "x\n"}}, "x");
    row("indentation differs", "    a\n", {{"  a\n  b", "x"}}, "edit_no_match");
    row("not there", "a\n", {{"b", "x"}}, "edit_no_match");
    row("twice", "a\na\n", {{"a", "x"}}, "edit_ambiguous");
    row("twice, overlapping", "aaa\n", {{"aa", "x"}}, "edit_ambiguous");
    row("twice without the spaces", "a \nb\na\t\nb\n", {{"a\nb", "x"}}, "edit_ambiguous");
    row("second one fails", "a\nb\n", {{"a", "x"}, {"c", "y"}}, "edit_no_match");
}

void TstEditApproval::matchesOldText()
{
    QFETCH(QString, text);
    QFETCH(QList<TextEdit>, edits);
    QFETCH(QString, expected);
    writeFile(kMain, text.toUtf8());
    const ToolResult answer = propose(proposal(kMain, edits));
    if (expected.startsWith(QLatin1String("edit_"))) {
        QVERIFY(!answer.ok);
        QCOMPARE(answer.code, expected);
        QVERIFY(m_approval->pending().isEmpty()); // all edits of a call or none
        return;
    }
    QVERIFY2(answer.ok, qPrintable(answer.text));
    accept();
    QCOMPARE(m_buffers.open.value(absolute(kMain)), expected);
}

void TstEditApproval::suggestionsBuildOnEachOther()
{
    QVERIFY(propose(proposal(kMain, {kEdit})).ok);
    QVERIFY(propose(proposal(kMain, {{QStringLiteral("return 1;"), QStringLiteral("return 2;")}})).ok);
    // A failed one leaves the others as they are.
    QCOMPARE(propose(proposal(kMain, {{QStringLiteral("return 1;"), QStringLiteral("x")}})).code,
             QStringLiteral("edit_no_match"));
    QCOMPARE(only().diff.added, 1);
    accept();
    QCOMPARE(m_buffers.applied.size(), 1);
    QCOMPARE(m_buffers.applied.constFirst().oldText, QString::fromUtf8(kMainText));
    QCOMPARE(m_buffers.applied.constFirst().newText,
             QStringLiteral("int main()\n{\n    return 2;\n}\n"));
}

void TstEditApproval::reportsChangeWithoutEffect()
{
    QCOMPARE(propose(proposal(kMain, QString::fromUtf8(kMainText))).code,
             QStringLiteral("invalid_arguments"));
    QVERIFY(m_approval->pending().isEmpty());

    // Taking back an earlier suggestion leaves nothing to review.
    QVERIFY(propose(proposal(kMain, {kEdit})).ok);
    QVERIFY(propose(proposal(kMain, {{kEdit.newText, kEdit.oldText}})).ok);
    QVERIFY(m_approval->pending().isEmpty());
}

void TstEditApproval::mentionsUnsavedChanges()
{
    const TextEdit missing{QStringLiteral("nowhere"), QStringLiteral("x")};
    m_buffers.open.insert(absolute(kMain), QString::fromUtf8(kMainText));
    QVERIFY(!propose(proposal(kMain, {missing})).text.contains(QStringLiteral("unsaved")));
    m_buffers.open.insert(absolute(kMain), QStringLiteral("edited"));
    QVERIFY(propose(proposal(kMain, {missing})).text.contains(QStringLiteral("unsaved")));
}

void TstEditApproval::doesNotRevealSecrets()
{
    // The answer must be the same whether the guess is right or wrong.
    writeFile(QStringLiteral(".env"), "TOKEN=abc\n");
    const ToolResult right =
        propose(proposal(QStringLiteral(".env"), {{QStringLiteral("TOKEN=a"), QString()}}));
    const ToolResult wrong =
        propose(proposal(QStringLiteral(".env"), {{QStringLiteral("TOKEN=b"), QString()}}));
    QCOMPARE(right.code, QStringLiteral("path_refused"));
    QCOMPARE(wrong.code, right.code);
    QCOMPARE(wrong.text, right.text);

    const ToolResult same =
        propose(proposal(QStringLiteral(".env"), QStringLiteral("TOKEN=abc\n")));
    const ToolResult other =
        propose(proposal(QStringLiteral(".env"), QStringLiteral("TOKEN=xyz\n")));
    QCOMPARE(same.code, other.code);
    QCOMPARE(same.text, other.text);
}

void TstEditApproval::marksFilesForTools_data()
{
    QTest::addColumn<QString>("path");
    QTest::addColumn<bool>("expected");
    QTest::newRow("agent rules") << "docs/AGENTS.md" << true;
    QTest::newRow("other case") << "claude.MD" << true;
    QTest::newRow("in tool folder") << "sub/.github/workflows/ci.yml" << true;
    QTest::newRow("git attributes") << ".gitattributes" << true;
    QTest::newRow("source") << "src/a.cpp" << false;
    QTest::newRow("similar name") << "src/.github.txt" << false;
}

void TstEditApproval::marksFilesForTools()
{
    QFETCH(QString, path);
    QFETCH(bool, expected);
    QVERIFY(propose(proposal(path, QStringLiteral("x"))).ok);
    QCOMPARE(only().affectsTools, expected);
}

void TstEditApproval::projectChangeDropsEverything()
{
    QVERIFY(propose(proposal(kMain, {kEdit})).ok);
    const int revision = only().revision;
    m_approval->propose(proposal(QStringLiteral("a.txt"), QStringLiteral("x"))); // in the worker
    m_approval->propose(proposal(QStringLiteral("b.txt"), QStringLiteral("x"))); // and waiting
    m_approval->setProjectRoot(absolute(QStringLiteral("../outside")));
    QVERIFY(m_approval->pending().isEmpty());
    m_approval->accept(kMain, revision);

    EditProposal next = proposal(QStringLiteral("c.txt"), QStringLiteral("x"));
    next.absolutePath = absolute(QStringLiteral("../outside/c.txt"));
    QVERIFY(propose(next).ok);
    QCOMPARE(only().path, QStringLiteral("c.txt"));
    QVERIFY(m_buffers.applied.isEmpty());
}

void TstEditApproval::discardedRunLeavesNothing()
{
    QVERIFY(propose(proposal(kMain, {kEdit})).ok);
    const int revision = only().revision;
    const EditProposal edit = proposal(QStringLiteral("a.txt"), QStringLiteral("x"));
    m_approval->propose(edit); // in the worker
    m_approval->discardRun(edit.runId);
    EditProposal next = proposal(QStringLiteral("b.txt"), QStringLiteral("x"));
    next.runId = QStringLiteral("next");
    QVERIFY(propose(next).ok);
    QCOMPARE(only().path, QStringLiteral("b.txt"));

    m_approval->accept(kMain, revision); // too late
    m_approval->discardRun(QStringLiteral("unknown"));
    next.content = QStringLiteral("y");
    QVERIFY(propose(next).ok); // handled after
    QCOMPARE(only().path, QStringLiteral("b.txt"));
    QVERIFY(m_buffers.applied.isEmpty());
    QCOMPARE(contentOf(kMain), kMainText);
}

void TstEditApproval::discardedRunKeepsEarlierSuggestions()
{
    QVERIFY(propose(proposal(kMain, {kEdit})).ok);
    // Two suggestions of the next run, which build on each other.
    for (const TextEdit &edit : {TextEdit{QStringLiteral("main"), QStringLiteral("start")},
                                 TextEdit{QStringLiteral("start"), QStringLiteral("begin")}}) {
        EditProposal next = proposal(kMain, {edit});
        next.runId = QStringLiteral("next");
        QVERIFY(propose(next).ok);
    }
    QCOMPARE(only().diff.added, 2);
    const int seen = only().revision;

    QSignalSpy changed(m_approval.get(), &EditApproval::changed);
    m_approval->discardRun(QStringLiteral("next"));
    QTRY_COMPARE(changed.size(), 1);
    QCOMPARE(only().diff.added, 1);
    QVERIFY(only().revision != seen); // what was on screen can no longer be accepted
    accept();
    QCOMPARE(m_buffers.applied.size(), 1);
    QCOMPARE(m_buffers.applied.constFirst().newText, kEdited);
}

void TstEditApproval::diff_data()
{
    QTest::addColumn<QString>("before");
    QTest::addColumn<QString>("after");
    QTest::addColumn<QStringList>("expected");

    QTest::newRow("equal") << "a\nb" << "a\nb" << QStringList{};
    QTest::newRow("changed line") << "a\nb\nc" << "a\nx\nc"
                                  << QStringList{"1,1  a", "2,0 -b", "0,2 +x", "3,3  c"};
    QTest::newRow("added at the start") << "a" << "x\na" << QStringList{"0,1 +x", "1,2  a"};
    QTest::newRow("removed at the end") << "a\nx" << "a" << QStringList{"1,1  a", "2,0 -x"};
    QTest::newRow("new text") << "" << "a" << QStringList{"0,1 +a"};
    QTest::newRow("three lines around") << "1\n2\n3\n4\n5\n6\n7\n8\n9" << "1\n2\n3\n4\nx\n6\n7\n8\n9"
                                        << QStringList{"2,2  2", "3,3  3", "4,4  4", "5,0 -5",
                                                       "0,5 +x", "6,6  6", "7,7  7", "8,8  8"};
    QTest::newRow("two blocks") << "a\n1\n2\n3\n4\n5\n6\n7\nb" << "x\n1\n2\n3\n4\n5\n6\n7\ny"
                                << QStringList{"1,0 -a", "0,1 +x", "2,2  1", "3,3  2", "4,4  3",
                                               "0,0 ~", "6,6  5", "7,7  6", "8,8  7", "9,0 -b",
                                               "0,9 +y"};
    // The shortest way keeps the two lines that did not move.
    QTest::newRow("removed and added apart")
        << "a\nb\nc" << "b\nc\nd" << QStringList{"1,0 -a", "2,1  b", "3,2  c", "0,3 +d"};
}

void TstEditApproval::diff()
{
    QFETCH(QString, before);
    QFETCH(QString, after);
    QFETCH(QStringList, expected);
    const LineDiff diff = LineDiff::between(before, after);
    QCOMPARE(rows(diff), expected);
    QCOMPARE(diff.added, expected.filter(QRegularExpression(QStringLiteral("^\\S+ \\+"))).size());
    QCOMPARE(diff.removed, expected.filter(QRegularExpression(QStringLiteral("^\\S+ -"))).size());
}

void TstEditApproval::diffOfVeryDifferentTexts()
{
    // More different lines than the search looks for: one block, nothing lost.
    QStringList before{QStringLiteral("head")};
    QStringList after{QStringLiteral("head")};
    for (int i = 0; i < 1500; ++i) {
        before << QStringLiteral("old %1").arg(i);
        after << QStringLiteral("new %1").arg(i);
    }
    const LineDiff diff = LineDiff::between(before.join(u'\n'), after.join(u'\n'));
    QCOMPARE(diff.blocks, 1);
    QCOMPARE(diff.removed, 1500);
    QCOMPARE(diff.added, 1500);
    QCOMPARE(diff.lines.size(), 3001);
}

void TstEditApproval::diffMarksHiddenCharacters()
{
    LineDiff diff = LineDiff::between(QStringLiteral("a"), QStringLiteral("\ta\u200B\u202Eb é 😀"));
    QVERIFY(diff.hiddenCharacters);
    QCOMPARE(rows(diff), QStringList({QStringLiteral("1,0 -a"),
                                      QStringLiteral("0,1 +\ta[U+200B][U+202E]b é 😀")}));
    // Outside the first plane, and a line break the view would fall for.
    QCOMPARE(LineDiff::markHidden(QStringLiteral("x\U000E0041\u2028")),
             QStringLiteral("x[U+E0041][U+2028]"));
    QVERIFY(!LineDiff::between(QStringLiteral("a"), QStringLiteral("b")).hiddenCharacters);
}

QTEST_GUILESS_MAIN(TstEditApproval)
#include "tst_editapproval.moc"
