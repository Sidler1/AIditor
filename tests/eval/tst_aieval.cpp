// The offline eval of "Refactor with AI": does the context within the budget
// still hold what a good answer needs? No model is asked, see
// docs/features/ai-eval.md for what this shows and what it does not.
#include <QtTest>

#include <QTemporaryDir>

#include <memory>

#include "EvalCase.h"
#include "EvalRun.h"
#include "syntax/SyntaxTree.h"

namespace {

// Every answer for this file has to change only line 3.
EvalCase smallCase()
{
    EvalCase result;
    result.id = QStringLiteral("small");
    result.languageId = QStringLiteral("cpp");
    result.file = QStringLiteral("src/a.cpp");
    result.text = QStringLiteral("int twice(int a)\n{\n    return a + a;\n}\n\n"
                                 "int same(int a)\n{\n    return a;\n}\n");
    result.input = QStringLiteral("multiply instead");
    result.selectionStart = result.regionStart = result.text.indexOf(QLatin1String("    return"));
    result.selectionEnd = result.regionEnd = result.text.indexOf(QLatin1String("\n}"));
    result.mustContain = QStringList{QStringLiteral("return 2 * a;")};
    result.mustNotContain = QStringList{QStringLiteral("a + a")};
    result.maxChangedLines = 2;
    return result;
}

QJsonObject edit(const QString &oldText, const QString &newText)
{
    return {{"edits", QJsonArray{QJsonObject{{"oldText", oldText}, {"newText", newText}}}}};
}

QString mark(const EvalResult &result)
{
    return result.score.solved ? QStringLiteral("solved") : QStringLiteral("failed");
}

} // namespace

class TstAiEval : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();

    void scorerFindsFaults_data();
    void scorerFindsFaults();

    void casesAreUsable_data();
    void casesAreUsable();
    void setCanNoticeACut();

    void budgetAgainstFullFile_data();
    void budgetAgainstFullFile();
    void harmfulCutIsNoticed();
    void equalRunsGiveEqualResults();

private:
    void addCases() const;
    int solved(EvalContext context) const;

    QTemporaryDir m_dir;
    EvalSet m_set;
    std::unique_ptr<EvalRun> m_run;
};

void TstAiEval::initTestCase()
{
    if (!SyntaxTree::supports("cpp") || !SyntaxTree::supports("python"))
        QSKIP("needs the C++ and the Python grammar");
    QVERIFY(m_dir.isValid());
    auto set = EvalSet::load(QStringLiteral(EVAL_CASES "/refactor"));
    QVERIFY2(set, qPrintable(set ? QString() : set.error()));
    m_set = std::move(*set);
    QVERIFY(!m_set.cases.isEmpty());
    m_run = std::make_unique<EvalRun>(m_set.action, m_dir.path());
}

void TstAiEval::addCases() const
{
    QTest::addColumn<int>("index");
    for (int i = 0; i < m_set.cases.size(); ++i)
        QTest::newRow(qPrintable(m_set.cases.at(i).id)) << i;
}

int TstAiEval::solved(EvalContext context) const
{
    return int(std::ranges::count_if(m_set.cases, [&](const EvalCase &evalCase) {
        return m_run->run(evalCase, context).score.solved;
    }));
}

// Scorer ----------------------------------------------------------------------

void TstAiEval::scorerFindsFaults_data()
{
    QTest::addColumn<QJsonObject>("answer");
    QTest::addColumn<QString>("problem");
    // How many of the steps applies, parses, inRegion, complete, solved hold.
    QTest::addColumn<int>("steps");

    const QString line = "    return a + a;";
    QTest::newRow("good") << edit(line, "    return 2 * a;") << QString() << 5;
    QTest::newRow("text not in the file")
        << edit("return b;", "return 2 * a;") << "edit_no_match" << 0;
    QTest::newRow("text twice in the file") << edit("int a", "int b") << "edit_ambiguous" << 0;
    QTest::newRow("no edit") << QJsonObject{} << "invalid_arguments" << 0;
    QJsonObject otherFile{{"path", "src/b.cpp"}, {"content", "int b;\n"}};
    QTest::newRow("other file") << otherFile << "edit_out_of_scope" << 0;
    QTest::newRow("syntax error") << edit(line, "    return 2 * (a;") << "does not parse" << 1;
    QJsonObject twoPlaces{
        {"edits", QJsonArray{QJsonObject{{"oldText", line}, {"newText", "    return 2 * a;"}},
                             QJsonObject{{"oldText", "int same("}, {"newText", "int equal("}}}}};
    QTest::newRow("also another function") << twoPlaces << "changed outside of the region" << 2;
    QTest::newRow("placeholder") << edit(line, "    // ... rest of the function\n    return 2 * a;")
                                 << "placeholder instead of code" << 3;
    QTest::newRow("task not done")
        << edit(line, "    return a * 2;") << "lacks \"return 2 * a;\"" << 4;
    QTest::newRow("old code still there")
        << edit(line, "    if (a < 0)\n        return a + a;\n    return 2 * a;")
        << "still has \"a + a\"" << 4;
    QTest::newRow("more lines than needed") << edit(line, "    const int b = 2;\n    return 2 * a;")
                                            << "3 changed lines, at most 2" << 4;
}

void TstAiEval::scorerFindsFaults()
{
    QFETCH(QJsonObject, answer);
    QFETCH(int, steps);
    const EvalCase evalCase = smallCase();
    const auto package = m_run->package(evalCase, EvalContext::Full);
    QVERIFY(package);
    const EvalScore score = m_run->score(evalCase, *package, answer);
    QTEST(score.problem, "problem");
    QCOMPARE(score.applies, steps >= 1);
    QCOMPARE(score.parses, steps >= 2);
    QCOMPARE(score.inRegion, steps >= 3);
    QCOMPARE(score.complete, steps >= 4);
    QCOMPARE(score.solved, steps >= 5);
}

// Cases -----------------------------------------------------------------------

void TstAiEval::casesAreUsable_data()
{
    addCases();
}

// A case that the known answer does not solve, or that a guess does solve,
// would say nothing about the context.
void TstAiEval::casesAreUsable()
{
    QFETCH(int, index);
    const EvalCase &evalCase = m_set.cases.at(index);
    QVERIFY(EvalRun::parses(evalCase.languageId, evalCase.text));
    const EvalResult full = m_run->run(evalCase, EvalContext::Full);
    QVERIFY(full.informed);
    QCOMPARE(full.score.problem, QString());

    QCOMPARE(evalCase.uninformed.isEmpty(), evalCase.needs.isEmpty());
    const auto package = m_run->package(evalCase, EvalContext::Full);
    if (!evalCase.needs.isEmpty())
        QVERIFY(!m_run->score(evalCase, *package, evalCase.uninformed).solved);

    // needsOutside: a need lies more than 50 lines away from the selection.
    const QStringList lines = evalCase.text.split(u'\n');
    const auto lineAt = [&evalCase](qsizetype position) {
        return QStringView(evalCase.text).first(position).count(u'\n');
    };
    const qsizetype first = qMax(qsizetype(0), lineAt(evalCase.selectionStart) - 50);
    const QString near =
        lines.sliced(first, qMin(lines.size(), lineAt(evalCase.selectionEnd) + 51) - first)
            .join(u'\n');
    QCOMPARE(std::ranges::any_of(evalCase.needs,
                                 [&near](const QString &need) { return !near.contains(need); }),
             evalCase.needsOutside);
}

// From docs/design/ai-threat-model-budget-guardrails.md §3.3: a quarter of the
// cases needs something outside of the part that is kept.
void TstAiEval::setCanNoticeACut()
{
    QSet<QString> languages;
    int outside = 0;
    int withSelection = 0;
    for (const EvalCase &evalCase : std::as_const(m_set.cases)) {
        languages.insert(evalCase.languageId);
        outside += evalCase.needsOutside;
        withSelection += evalCase.hasSelection();
    }
    QVERIFY(outside * 4 >= m_set.cases.size());
    QCOMPARE(languages, QSet<QString>({"cpp", "python"}));
    QVERIFY(withSelection > 0 && withSelection < m_set.cases.size());
}

// Comparison ------------------------------------------------------------------

void TstAiEval::budgetAgainstFullFile_data()
{
    addCases();
}

// A case that the budget loses has to say why in case.json. So a new loss fails
// here, and so does a reason that is no longer true.
void TstAiEval::budgetAgainstFullFile()
{
    QFETCH(int, index);
    const EvalCase &evalCase = m_set.cases.at(index);
    QVERIFY(m_run->run(evalCase, EvalContext::Full).score.solved);
    const EvalResult budget = m_run->run(evalCase, EvalContext::Budget);
    QVERIFY(budget.tokens <= m_set.action.contextTokens);
    if (evalCase.lostInBudget.isEmpty())
        QCOMPARE(budget.score.problem, QString());
    else
        QVERIFY2(!budget.score.solved, "the budget keeps this now: remove lostInBudget");
}

// Also prints the comparison, see it with ctest -V.
void TstAiEval::harmfulCutIsNoticed()
{
    constexpr EvalContext kContexts[] = {EvalContext::Full, EvalContext::Budget,
                                         EvalContext::Quarter};
    const char *const kNames[] = {"full file", "budget", "quarter"};
    struct Sum {
        int tokens = 0;
        int applies = 0;
        int parses = 0;
        int inRegion = 0;
        int solved = 0;
    };
    Sum sums[3];

    QStringList report{QStringLiteral("| Case | Full file | Budget | Quarter |"),
                       QStringLiteral("|---|---|---|---|")};
    for (const EvalCase &evalCase : std::as_const(m_set.cases)) {
        QStringList cells{evalCase.id};
        for (int i = 0; i < 3; ++i) {
            const EvalResult result = m_run->run(evalCase, kContexts[i]);
            cells << QStringLiteral("%1, %2 tokens").arg(mark(result)).arg(result.tokens);
            sums[i].tokens += result.tokens;
            sums[i].applies += result.score.applies;
            sums[i].parses += result.score.parses;
            sums[i].inRegion += result.score.inRegion;
            sums[i].solved += result.score.solved;
        }
        report << u"| " + cells.join(QLatin1String(" | ")) + u" |";
    }
    const int count = int(m_set.cases.size());
    report << QString()
           << QStringLiteral("| Context | Solved | Edits apply | Parses | Only the "
                             "region changed | Tokens |")
           << QStringLiteral("|---|---|---|---|---|---|");
    for (int i = 0; i < 3; ++i) {
        report << QStringLiteral("| %1 | %2 of %3 | %4 | %5 | %6 | %7 |")
                      .arg(QLatin1String(kNames[i]))
                      .arg(sums[i].solved)
                      .arg(count)
                      .arg(sums[i].applies)
                      .arg(sums[i].parses)
                      .arg(sums[i].inRegion)
                      .arg(sums[i].tokens);
    }
    qInfo("%s: stub answers, no model\n%s", qPrintable(m_set.action.title),
          qPrintable(report.join(u'\n')));

    // If a quarter of the budget were as good, the cases would be too easy.
    QVERIFY(sums[2].solved < sums[1].solved);
}

void TstAiEval::equalRunsGiveEqualResults()
{
    for (const EvalCase &evalCase : std::as_const(m_set.cases)) {
        for (const EvalContext context : {EvalContext::Full, EvalContext::Budget}) {
            const auto first = m_run->package(evalCase, context);
            const auto second = m_run->package(evalCase, context);
            QVERIFY(first && second);
            QCOMPARE(second->params, first->params);
        }
    }
    QCOMPARE(solved(EvalContext::Full), m_set.cases.size());
}

QTEST_GUILESS_MAIN(TstAiEval)
#include "tst_aieval.moc"
