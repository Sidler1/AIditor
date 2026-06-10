// Regression tests for EditorWidget find/replace semantics: match counting,
// forward/backward navigation with wrap-around, replace-all, case sensitivity.
#include <QtTest>

#include "editor/EditorWidget.h"

class TstSearch : public QObject
{
    Q_OBJECT

private slots:
    void matchCount();
    void navigationWraps();
    void replaceAllCounts();
    void caseSensitivity();
    void wholeWord();
    void regexMatch();
    void regexReplaceBackref();
    void invalidRegexNoMatches();
    void plainReplaceKeepsBackslashes();
    void zeroWidthRegexNavAdvances();
};

void TstSearch::matchCount()
{
    EditorWidget ed;
    ed.setPlainText(QStringLiteral("foo foo\nbar foo"));
    QSignalSpy spy(&ed, &EditorWidget::searchMatchesChanged);
    ed.setSearchTerm(QStringLiteral("foo"), false);
    // The full-document count is debounced (~200ms) behind a timer.
    QVERIFY(spy.wait(2000));
    const QList<QVariant> args = spy.takeLast();
    QCOMPARE(args.at(1).toInt(), 3); // total
}

void TstSearch::navigationWraps()
{
    EditorWidget ed;
    ed.setPlainText(QStringLiteral("foo\nbar foo\nfoo")); // foo at 0, 8, 12
    ed.setSearchTerm(QStringLiteral("foo"), false);
    QTextCursor c = ed.textCursor();
    c.setPosition(0);
    ed.setTextCursor(c);

    QVERIFY(ed.findNextMatch(false));
    QCOMPARE(ed.textCursor().selectionStart(), 0);
    QVERIFY(ed.findNextMatch(false));
    QCOMPARE(ed.textCursor().selectionStart(), 8);
    QVERIFY(ed.findNextMatch(false));
    QCOMPARE(ed.textCursor().selectionStart(), 12);
    QVERIFY(ed.findNextMatch(false)); // wraps
    QCOMPARE(ed.textCursor().selectionStart(), 0);
    QVERIFY(ed.findNextMatch(true)); // backward wraps to last
    QCOMPARE(ed.textCursor().selectionStart(), 12);
}

void TstSearch::replaceAllCounts()
{
    EditorWidget ed;
    ed.setPlainText(QStringLiteral("foo foo foo"));
    ed.setSearchTerm(QStringLiteral("foo"), false);
    QCOMPARE(ed.replaceAll(QStringLiteral("bar")), 3);
    QCOMPARE(ed.toPlainText(), QStringLiteral("bar bar bar"));
}

void TstSearch::caseSensitivity()
{
    EditorWidget ed;
    ed.setPlainText(QStringLiteral("Foo foo"));
    QSignalSpy spy(&ed, &EditorWidget::searchMatchesChanged);

    ed.setSearchTerm(QStringLiteral("foo"), true); // case-sensitive: 1
    QVERIFY(spy.wait(2000));
    QCOMPARE(spy.takeLast().at(1).toInt(), 1);

    ed.setSearchTerm(QStringLiteral("foo"), false); // case-insensitive: 2
    QVERIFY(spy.wait(2000));
    QCOMPARE(spy.takeLast().at(1).toInt(), 2);
}

void TstSearch::wholeWord()
{
    EditorWidget ed;
    ed.setPlainText(QStringLiteral("value value_2 revalue value"));
    QSignalSpy spy(&ed, &EditorWidget::searchMatchesChanged);
    ed.setSearchTerm(QStringLiteral("value"), false, /*wholeWord=*/true, /*regex=*/false);
    QVERIFY(spy.wait(2000));
    QCOMPARE(spy.takeLast().at(1).toInt(), 2); // only the two standalone "value"
}

void TstSearch::regexMatch()
{
    EditorWidget ed;
    ed.setPlainText(QStringLiteral("a1 b22 c333"));
    QSignalSpy spy(&ed, &EditorWidget::searchMatchesChanged);
    ed.setSearchTerm(QStringLiteral("[a-z][0-9]+"), false, false, /*regex=*/true);
    QVERIFY(spy.wait(2000));
    QCOMPARE(spy.takeLast().at(1).toInt(), 3);
}

void TstSearch::regexReplaceBackref()
{
    EditorWidget ed;
    ed.setPlainText(QStringLiteral("foo=1 bar=2"));
    ed.setSearchTerm(QStringLiteral("(\\w+)=(\\d)"), false, false, true);
    QCOMPARE(ed.replaceAll(QStringLiteral("\\2:\\1")), 2);
    QCOMPARE(ed.toPlainText(), QStringLiteral("1:foo 2:bar"));
}

void TstSearch::invalidRegexNoMatches()
{
    EditorWidget ed;
    ed.setPlainText(QStringLiteral("a(b(c"));
    QSignalSpy spy(&ed, &EditorWidget::searchMatchesChanged);
    ed.setSearchTerm(QStringLiteral("("), false, false, /*regex=*/true); // unbalanced
    QVERIFY(spy.wait(2000));
    QCOMPARE(spy.takeLast().at(1).toInt(), 0); // invalid pattern → no matches
    QCOMPARE(ed.replaceAll(QStringLiteral("x")), 0);
}

void TstSearch::plainReplaceKeepsBackslashes()
{
    // Plain (non-regex) replacement must be inserted verbatim — no backslash
    // doubling and no \1 backreference interpretation.
    EditorWidget ed;
    ed.setPlainText(QStringLiteral("set PATH here"));
    ed.setSearchTerm(QStringLiteral("PATH"), false, false, false);
    QCOMPARE(ed.replaceAll(QStringLiteral("C:\\temp\\f")), 1);
    QCOMPARE(ed.toPlainText(), QStringLiteral("set C:\\temp\\f here"));

    EditorWidget ed2;
    ed2.setPlainText(QStringLiteral("a a"));
    ed2.setSearchTerm(QStringLiteral("a"), false, false, false);
    QCOMPARE(ed2.replaceAll(QStringLiteral("\\1")), 2);
    QCOMPARE(ed2.toPlainText(), QStringLiteral("\\1 \\1"));
}

void TstSearch::zeroWidthRegexNavAdvances()
{
    // A zero-width regex must not trap Find Next at one position.
    EditorWidget ed;
    ed.setPlainText(QStringLiteral("xax"));
    ed.setSearchTerm(QStringLiteral("a*"), false, false, true);
    QTextCursor c = ed.textCursor();
    c.setPosition(0);
    ed.setTextCursor(c);
    QVERIFY(ed.findNextMatch(false));
    const int first = ed.textCursor().position();
    QVERIFY(ed.findNextMatch(false));
    QVERIFY(ed.textCursor().position() != first); // advanced, not stuck
}

QTEST_MAIN(TstSearch)
#include "tst_search.moc"
