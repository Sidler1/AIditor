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
    void replaceAllKeepsNoBreakSpace();
    void countAndReplaceAllAgreeOnNoBreakSpace();
    void replaceAllIsOneUndoStep();
    void replaceCurrentLookbehind();
    void replaceCurrentLookbehindBackrefs();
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

static const QChar kNbsp(0x00A0);

void TstSearch::replaceAllKeepsNoBreakSpace()
{
    // Line 1 has a match and a no-break space, line 2 only a no-break space.
    // Both must keep U+00A0 (toPlainText() would turn them into spaces).
    const QString original = QStringLiteral("foo") + kNbsp + QStringLiteral("bar\nx") + kNbsp +
                             QStringLiteral("y");
    EditorWidget ed;
    ed.setPlainText(original);
    QCOMPARE(ed.exactText(), original); // the fixture really holds U+00A0
    ed.setSearchTerm(QStringLiteral("foo"), false);
    QCOMPARE(ed.replaceAll(QStringLiteral("baz")), 1);
    QCOMPARE(ed.exactText(), QStringLiteral("baz") + kNbsp + QStringLiteral("bar\nx") + kNbsp +
                                 QStringLiteral("y"));
}

void TstSearch::countAndReplaceAllAgreeOnNoBreakSpace()
{
    // A plain space term matches the one real space, not the no-break space:
    // the count and Replace all must see the same text.
    EditorWidget ed;
    ed.setPlainText(QStringLiteral("a") + kNbsp + QStringLiteral("b c"));
    QSignalSpy spy(&ed, &EditorWidget::searchMatchesChanged);
    ed.setSearchTerm(QStringLiteral(" "), false);
    QVERIFY(spy.wait(2000));
    QCOMPARE(spy.takeLast().at(1).toInt(), 1);
    QCOMPARE(ed.replaceAll(QStringLiteral("_")), 1);
    QCOMPARE(ed.exactText(), QStringLiteral("a") + kNbsp + QStringLiteral("b_c"));
}

void TstSearch::replaceAllIsOneUndoStep()
{
    const QString original = QStringLiteral("foo 1\nfoo 2\nbar foo");
    EditorWidget ed;
    ed.setPlainText(original); // starts with an empty undo stack
    ed.setSearchTerm(QStringLiteral("foo"), false);
    QCOMPARE(ed.replaceAll(QStringLiteral("x")), 3);
    QCOMPARE(ed.exactText(), QStringLiteral("x 1\nx 2\nbar x"));
    ed.document()->undo();
    QCOMPARE(ed.exactText(), original);
    QVERIFY(!ed.document()->isUndoAvailable());
}

void TstSearch::replaceCurrentLookbehind()
{
    // The selection "foo" alone has no "x" before it; the match must be made
    // in the document text at the selection.
    EditorWidget ed;
    ed.setPlainText(QStringLiteral("xfoo"));
    ed.setSearchTerm(QStringLiteral("(?<=x)foo"), false, false, /*regex=*/true);
    QTextCursor c = ed.textCursor();
    c.setPosition(0);
    ed.setTextCursor(c);
    QVERIFY(ed.findNextMatch(false));
    QCOMPARE(ed.textCursor().selectionStart(), 1);
    QCOMPARE(ed.textCursor().selectionEnd(), 4);
    ed.replaceCurrent(QStringLiteral("bar"));
    QCOMPARE(ed.exactText(), QStringLiteral("xbar"));
}

void TstSearch::replaceCurrentLookbehindBackrefs()
{
    EditorWidget ed;
    ed.setPlainText(QStringLiteral("xfoo yfoo"));
    ed.setSearchTerm(QStringLiteral("(?<=x)(f)(oo)"), false, false, /*regex=*/true);
    QTextCursor c = ed.textCursor();
    c.setPosition(0);
    ed.setTextCursor(c);
    QVERIFY(ed.findNextMatch(false));
    ed.replaceCurrent(QStringLiteral("\\2-\\1"));
    QCOMPARE(ed.exactText(), QStringLiteral("xoo-f yfoo"));
}

QTEST_MAIN(TstSearch)
#include "tst_search.moc"
