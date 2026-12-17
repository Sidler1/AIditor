// Regression tests for EditorWidget find/replace semantics: match counting,
// forward/backward navigation with wrap-around, replace-all, case sensitivity.
// Also the find bar of the window across two editor groups.
#include <QtTest>

#include <QLineEdit>
#include <QSettings>

#include "app/FindBar.h"
#include "app/MainWindow.h"
#include "editor/EditorWidget.h"

class TstSearch : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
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
    void closingFindBarClearsAllGroups();

private:
    QTemporaryDir m_environment;
};

void TstSearch::initTestCase()
{
    // The window test must neither read nor change the settings of the user.
    QVERIFY(m_environment.isValid());
    qputenv("XDG_CONFIG_HOME", QFile::encodeName(m_environment.path()));
    qputenv("XDG_DATA_HOME", QFile::encodeName(m_environment.path()));
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_environment.path());
    QCoreApplication::setOrganizationName(QStringLiteral("AIditorTest"));
    QCoreApplication::setApplicationName(QStringLiteral("tst_search"));
}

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

namespace {

QAction *windowAction(const MainWindow &window, const QString &text)
{
    for (QAction *action : window.findChildren<QAction *>()) {
        if (action->text() == text)
            return action;
    }
    return nullptr;
}

// Search marks are the extra selections that select text (the current-line
// highlight selects none, and these files have no brackets).
int searchMarks(const EditorWidget *editor)
{
    int marks = 0;
    for (const QTextEdit::ExtraSelection &selection : editor->extraSelections()) {
        if (selection.cursor.hasSelection())
            ++marks;
    }
    return marks;
}

} // namespace

void TstSearch::closingFindBarClearsAllGroups()
{
    QSettings().clear();
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString leftPath = dir.filePath(QStringLiteral("left.txt"));
    const QString rightPath = dir.filePath(QStringLiteral("right.txt"));
    for (const QString &path : {leftPath, rightPath}) {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("foo bar foo\n");
    }

    MainWindow window;
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openFile(leftPath);
    window.openFile(rightPath);
    QAction *split = windowAction(window, QStringLiteral("Split editor &right"));
    QVERIFY(split);
    split->trigger(); // right.txt moves to a second group, which is active
    EditorWidget *left = nullptr;
    EditorWidget *right = nullptr;
    for (EditorWidget *editor : window.findChildren<EditorWidget *>()) {
        if (QFileInfo(editor->filePath()).fileName() == QStringLiteral("left.txt"))
            left = editor;
        else if (QFileInfo(editor->filePath()).fileName() == QStringLiteral("right.txt"))
            right = editor;
    }
    QVERIFY(left && right);
    QVERIFY(left->isVisible() && right->isVisible());

    // Search in the right group.
    QAction *find = windowAction(window, QStringLiteral("&Find…"));
    QVERIFY(find);
    find->trigger();
    auto *bar = window.findChild<FindBar *>();
    QVERIFY(bar && bar->isVisible());
    QLineEdit *field = nullptr;
    for (QLineEdit *edit : bar->findChildren<QLineEdit *>()) {
        if (edit->placeholderText() == QStringLiteral("Find"))
            field = edit;
    }
    QVERIFY(field);
    field->setText(QStringLiteral("foo"));
    QVERIFY(right->property("searchActive").toBool());
    QCOMPARE(searchMarks(right), 2);
    QCOMPARE(searchMarks(left), 0);

    // Change to the left group: only the bar's group shows matches.
    window.openFile(leftPath);
    QCOMPARE(bar->parentWidget(), left->parentWidget()->parentWidget());
    QVERIFY(left->property("searchActive").toBool());
    QCOMPARE(searchMarks(left), 2);
    QVERIFY(!right->property("searchActive").toBool());
    QCOMPARE(searchMarks(right), 0);

    // Close the bar: no editor keeps marks or the property.
    QTest::keyClick(field, Qt::Key_Escape);
    QVERIFY(!bar->isVisible());
    for (EditorWidget *editor : {left, right}) {
        QVERIFY(!editor->property("searchActive").toBool());
        QCOMPARE(searchMarks(editor), 0);
    }

    // F3 still finds the remembered term in the current editor.
    QAction *findNext = windowAction(window, QStringLiteral("Find &next"));
    QVERIFY(findNext);
    QTextCursor cursor = left->textCursor();
    cursor.setPosition(0);
    left->setTextCursor(cursor);
    findNext->trigger();
    QVERIFY(left->property("searchActive").toBool());
    QCOMPARE(left->textCursor().selectedText(), QStringLiteral("foo"));
    QCOMPARE(left->textCursor().selectionStart(), 0);
    QVERIFY(!right->property("searchActive").toBool());
}

QTEST_MAIN(TstSearch)
#include "tst_search.moc"
