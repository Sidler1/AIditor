// Regression tests for EditorWidget find/replace semantics: match counting,
// forward/backward navigation with wrap-around, replace-all, case sensitivity.
// Also the find bar of the window across two editor groups.
#include <QtTest>

#include <QLineEdit>
#include <QScrollBar>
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
    void lineAnchorsAgree_data();
    void lineAnchorsAgree();
    void zeroWidthMatchIsDrawn();
    void lineAnchorsInCrlfFile();
    void closingFindBarClearsAllGroups();
    void findBarLeavesLineOneVisible_data();
    void findBarLeavesLineOneVisible();
    void findBarMarginFollowsEditor();
    void topMarginKeepsScrolledText();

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

using Span = QPair<int, int>; // start, length

void TstSearch::lineAnchorsAgree_data()
{
    QTest::addColumn<QString>("text");
    QTest::addColumn<QString>("pattern");
    QTest::addColumn<QList<Span>>("matches");
    QTest::addColumn<QString>("replacement");
    QTest::addColumn<QString>("replaced");

    const QString lines = QStringLiteral("int a;\nint b;\nint c;\n");
    QTest::newRow("^ at every line start")
        << lines << QStringLiteral("^int") << QList<Span>{{0, 3}, {7, 3}, {14, 3}}
        << QStringLiteral("long") << QStringLiteral("long a;\nlong b;\nlong c;\n");
    QTest::newRow("^ not inside a line")
        << QStringLiteral("int a;\n int b;\nint c;") << QStringLiteral("^int")
        << QList<Span>{{0, 3}, {15, 3}} << QStringLiteral("long")
        << QStringLiteral("long a;\n int b;\nlong c;");
    QTest::newRow("$ at every line end")
        << lines << QStringLiteral(";$") << QList<Span>{{5, 1}, {12, 1}, {19, 1}}
        << QStringLiteral(".") << QStringLiteral("int a.\nint b.\nint c.\n");
    QTest::newRow("$ on a last line without a line break")
        << QStringLiteral("int a;\nint b; x\nint c;") << QStringLiteral(";$")
        << QList<Span>{{5, 1}, {21, 1}} << QStringLiteral(".")
        << QStringLiteral("int a.\nint b; x\nint c.");
    QTest::newRow("^$ on empty lines")
        << QStringLiteral("a\n\nb\n\n\nc") << QStringLiteral("^$")
        << QList<Span>{{2, 0}, {5, 0}, {6, 0}} << QStringLiteral("-")
        << QStringLiteral("a\n-\nb\n-\n-\nc");
    // A final line break ends the last line; it does not start an empty one.
    QTest::newRow("^$ after a final line break")
        << QStringLiteral("a\n\nb\n") << QStringLiteral("^$") << QList<Span>{{2, 0}}
        << QStringLiteral("-") << QStringLiteral("a\n-\nb\n");
    // Matches of no characters on lines with text: marked, counted, replaced.
    QTest::newRow("^ alone") << lines << QStringLiteral("^")
                             << QList<Span>{{0, 0}, {7, 0}, {14, 0}} << QStringLiteral("// ")
                             << QStringLiteral("// int a;\n// int b;\n// int c;\n");
    QTest::newRow("$ alone") << lines << QStringLiteral("$")
                             << QList<Span>{{6, 0}, {13, 0}, {20, 0}} << QStringLiteral(";")
                             << QStringLiteral("int a;;\nint b;;\nint c;;\n");
    QTest::newRow("$ alone with an empty line")
        << QStringLiteral("a\n\nb") << QStringLiteral("$") << QList<Span>{{1, 0}, {2, 0}, {4, 0}}
        << QStringLiteral(".") << QStringLiteral("a.\n.\nb.");
}

void TstSearch::lineAnchorsAgree()
{
    QFETCH(QString, text);
    QFETCH(QString, pattern);
    QFETCH(QList<Span>, matches);
    QFETCH(QString, replacement);
    QFETCH(QString, replaced);

    EditorWidget ed;
    ed.resize(600, 400); // every line visible, so every line is highlighted
    ed.show();
    QVERIFY(QTest::qWaitForWindowExposed(&ed));
    ed.setPlainText(text);
    QTextCursor c = ed.textCursor();
    c.setPosition(0);
    ed.setTextCursor(c);
    QSignalSpy spy(&ed, &EditorWidget::searchMatchesChanged);
    ed.setSearchTerm(pattern, true, false, /*regex=*/true);

    // Highlights: every extra selection after the current line (no brackets
    // or diagnostics here).
    QList<Span> highlights;
    const QList<QTextEdit::ExtraSelection> selections = ed.extraSelections();
    for (qsizetype i = 1; i < selections.size(); ++i) {
        const QTextCursor &mark = selections.at(i).cursor;
        highlights.append({mark.selectionStart(), mark.selectionEnd() - mark.selectionStart()});
    }
    QCOMPARE(highlights, matches);

    QVERIFY(spy.wait(2000));
    QCOMPARE(spy.takeLast().at(1).toInt(), matches.size());

    const auto selected = [&ed] {
        const QTextCursor cursor = ed.textCursor();
        return Span{cursor.selectionStart(), cursor.selectionEnd() - cursor.selectionStart()};
    };
    // Find next from the end wraps to the first, visits all and wraps again.
    // (Not from the start: a caret on a zero-width match, such as "^" at 0,
    // counts as found, so Find next moves on from it.)
    QTextCursor end = c;
    end.movePosition(QTextCursor::End);
    ed.setTextCursor(end);
    for (qsizetype i = 0; i <= matches.size(); ++i) {
        QVERIFY(ed.findNextMatch(false));
        QCOMPARE(selected(), matches.at(i % matches.size()));
    }
    // Find previous from the start wraps to the last, then walks back.
    ed.setTextCursor(c);
    for (qsizetype i = 0; i <= matches.size(); ++i) {
        QVERIFY(ed.findNextMatch(true));
        QCOMPARE(selected(), matches.at((2 * matches.size() - 1 - i) % matches.size()));
    }

    // Replace current, match by match, ends where Replace all ends.
    ed.setTextCursor(c);
    QVERIFY(ed.findNextMatch(false));
    for (qsizetype i = 0; i < matches.size(); ++i)
        ed.replaceCurrent(replacement);
    QCOMPARE(ed.exactText(), replaced);

    EditorWidget all;
    all.setPlainText(text); // starts with an empty undo stack
    all.setSearchTerm(pattern, true, false, /*regex=*/true);
    QCOMPARE(all.replaceAll(replacement), int(matches.size()));
    QCOMPARE(all.exactText(), replaced);
    all.document()->undo();
    QCOMPARE(all.exactText(), text);
    QVERIFY(!all.document()->isUndoAvailable());
}

void TstSearch::zeroWidthMatchIsDrawn()
{
    // "^" selects no character; the editor draws a bar in the match color.
    EditorWidget ed;
    ed.resize(600, 400);
    ed.show();
    QVERIFY(QTest::qWaitForWindowExposed(&ed));
    ed.setPlainText(QStringLiteral("int a;\nint b;"));
    QTextCursor caret = ed.textCursor();
    caret.movePosition(QTextCursor::End); // the text cursor stays off the bar
    ed.setTextCursor(caret);
    QTextCursor lineTwo(ed.document());
    lineTwo.setPosition(7);
    const QRect at = ed.cursorRect(lineTwo);
    const QPoint pixel(at.left(), at.center().y());
    const QRgb matchColor = QGuiApplication::palette().color(QPalette::Highlight).rgb();

    QVERIFY(ed.viewport()->grab().toImage().pixel(pixel) != matchColor);
    ed.setSearchTerm(QStringLiteral("^"), true, false, /*regex=*/true);
    QCOMPARE(ed.viewport()->grab().toImage().pixel(pixel), matchColor);
}

void TstSearch::lineAnchorsInCrlfFile()
{
    // A CRLF file is edited with \n lines, so $ matches before each \r\n.
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("crlf.txt"));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("int a;\r\nint b;\r\nint c;\r\n");
    file.close();

    EditorWidget ed;
    QVERIFY(ed.loadFile(path));
    QVERIFY(ed.crlfLineEndings());
    QSignalSpy spy(&ed, &EditorWidget::searchMatchesChanged);
    ed.setSearchTerm(QStringLiteral(";$"), true, false, /*regex=*/true);
    QVERIFY(spy.wait(2000));
    QCOMPARE(spy.takeLast().at(1).toInt(), 3);
    QCOMPARE(ed.replaceAll(QStringLiteral(".")), 3);
    QCOMPARE(ed.exactText(), QStringLiteral("int a.\nint b.\nint c.\n"));
    QVERIFY(ed.crlfLineEndings()); // saved again with \r\n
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

namespace {

QLineEdit *findField(const FindBar *bar)
{
    for (QLineEdit *edit : bar->findChildren<QLineEdit *>()) {
        if (edit->placeholderText() == QStringLiteral("Find"))
            return edit;
    }
    return nullptr;
}

EditorWidget *editorFor(const MainWindow &window, const QString &fileName)
{
    for (EditorWidget *editor : window.findChildren<EditorWidget *>()) {
        if (QFileInfo(editor->filePath()).fileName() == fileName)
            return editor;
    }
    return nullptr;
}

bool writeFile(const QString &path, const QByteArray &bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

} // namespace

void TstSearch::findBarLeavesLineOneVisible_data()
{
    // The actions opened one after the other; the last decides the bar's rows.
    QTest::addColumn<QStringList>("actions");
    QTest::newRow("find") << QStringList{QStringLiteral("&Find…")};
    QTest::newRow("replace") << QStringList{QStringLiteral("&Replace…")};
    QTest::newRow("find then replace")
        << QStringList{QStringLiteral("&Find…"), QStringLiteral("&Replace…")};
    QTest::newRow("replace then find")
        << QStringList{QStringLiteral("&Replace…"), QStringLiteral("&Find…")};
}

void TstSearch::findBarLeavesLineOneVisible()
{
    QFETCH(QStringList, actions);
    QSettings().clear();
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("top.txt"));
    QVERIFY(writeFile(path, "needle in line one\nsecond line\nthird line\n"));

    MainWindow window;
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openFile(path);
    EditorWidget *editor = editorFor(window, QStringLiteral("top.txt"));
    QVERIFY(editor);

    for (const QString &text : actions) {
        QAction *action = windowAction(window, text);
        QVERIFY(action);
        action->trigger();
    }
    auto *bar = window.findChild<FindBar *>();
    QVERIFY(bar && bar->isVisible());
    QLineEdit *field = findField(bar);
    QVERIFY(field);
    field->setText(QStringLiteral("needle"));
    QVERIFY(editor->property("searchActive").toBool());
    QCOMPARE(searchMarks(editor), 1);
    QCoreApplication::processEvents(); // let the layouts settle

    // The match in line 1, in window coordinates, starts at or below the
    // bar's bottom edge and is inside the part of the editor one can see.
    QTextCursor match(editor->document());
    match.setPosition(0);
    const QRect matchStart = editor->cursorRect(match);
    match.setPosition(6); // after "needle"
    const QRect matchEnd = editor->cursorRect(match);
    const QRect matchRect = QRect(matchStart.topLeft(), matchEnd.bottomRight());
    QVERIFY(editor->viewport()->rect().contains(matchRect));
    const QRect onScreen(editor->viewport()->mapTo(&window, matchRect.topLeft()),
                         matchRect.size());
    const QRect barRect(bar->mapTo(&window, QPoint(0, 0)), bar->size());
    QVERIFY2(onScreen.top() >= barRect.bottom() + 1,
             qPrintable(QStringLiteral("match top %1, bar bottom %2")
                            .arg(onScreen.top())
                            .arg(barRect.bottom())));
    // The line number of line 1 sits beside it, below the bar too.
    QWidget *numbers =
        editor->childAt(editor->contentsRect().left() + 1, editor->height() / 2);
    QVERIFY(numbers && numbers != editor->viewport());
    QVERIFY(numbers->mapTo(&window, QPoint(0, 0)).y() >= barRect.bottom() + 1);
}

void TstSearch::findBarMarginFollowsEditor()
{
    QSettings().clear();
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    for (const char *name : {"a.txt", "b.txt", "c.txt"})
        QVERIFY(writeFile(dir.filePath(QString::fromLatin1(name)), "foo\n"));

    MainWindow window;
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openFile(dir.filePath(QStringLiteral("a.txt")));
    window.openFile(dir.filePath(QStringLiteral("b.txt")));
    window.openFile(dir.filePath(QStringLiteral("c.txt")));
    QAction *split = windowAction(window, QStringLiteral("Split editor &right"));
    QVERIFY(split);
    split->trigger(); // c.txt moves to a second group, which is active
    EditorWidget *a = editorFor(window, QStringLiteral("a.txt"));
    EditorWidget *b = editorFor(window, QStringLiteral("b.txt"));
    EditorWidget *c = editorFor(window, QStringLiteral("c.txt"));
    QVERIFY(a && b && c);
    for (EditorWidget *editor : {a, b, c})
        QCOMPARE(editor->topMargin(), 0);

    QAction *find = windowAction(window, QStringLiteral("&Find…"));
    QVERIFY(find);
    find->trigger();
    auto *bar = window.findChild<FindBar *>();
    QVERIFY(bar && bar->isVisible());
    QVERIFY(bar->height() > 0);
    QCOMPARE(c->topMargin(), bar->height());
    QCOMPARE(a->topMargin(), 0);
    QCOMPARE(b->topMargin(), 0);

    // Replace makes the bar taller; the margin grows with it.
    const int findHeight = bar->height();
    QAction *replace = windowAction(window, QStringLiteral("&Replace…"));
    QVERIFY(replace);
    replace->trigger();
    QVERIFY(bar->height() > findHeight);
    QCOMPARE(c->topMargin(), bar->height());

    // Group change: the bar moves to b's group; c, which is left, has no margin.
    window.openFile(dir.filePath(QStringLiteral("b.txt")));
    QCOMPARE(bar->parentWidget(), b->parentWidget()->parentWidget());
    QCOMPARE(b->topMargin(), bar->height());
    QCOMPARE(c->topMargin(), 0);
    QCOMPARE(a->topMargin(), 0);

    // Tab change in the same group: the tab that is left loses its margin.
    window.openFile(dir.filePath(QStringLiteral("a.txt")));
    QCOMPARE(a->topMargin(), bar->height());
    QCOMPARE(b->topMargin(), 0);
    QCOMPARE(c->topMargin(), 0);

    // Closing the bar leaves no margin in any editor of any group.
    QLineEdit *field = findField(bar);
    QVERIFY(field);
    QTest::keyClick(field, Qt::Key_Escape);
    QVERIFY(!bar->isVisible());
    for (EditorWidget *editor : {a, b, c})
        QCOMPARE(editor->topMargin(), 0);
}

void TstSearch::topMarginKeepsScrolledText()
{
    EditorWidget ed;
    QStringList lines;
    for (int i = 1; i <= 200; ++i)
        lines << QStringLiteral("line %1").arg(i);
    ed.setPlainText(lines.join(QLatin1Char('\n')));
    ed.resize(500, 400);
    ed.show();
    QVERIFY(QTest::qWaitForWindowExposed(&ed));
    const auto lineTop = [&ed](int blockNumber) {
        QTextCursor cursor(ed.document()->findBlockByNumber(blockNumber));
        return ed.viewport()->mapTo(&ed, ed.cursorRect(cursor).topLeft()).y();
    };
    const int lineHeight = lineTop(1) - lineTop(0); // as drawn on screen
    QVERIFY(lineHeight > 0);

    // At the top of the file, line 1 moves down below the margin.
    const int margin = 3 * lineHeight;
    const int firstBefore = lineTop(0);
    ed.setTopMargin(margin);
    QCOMPARE(ed.topMargin(), margin);
    QCOMPARE(lineTop(0), firstBefore + margin);
    ed.setTopMargin(0);
    QCOMPARE(lineTop(0), firstBefore);

    // Scrolled: a line in the middle keeps its place on screen.
    ed.verticalScrollBar()->setValue(50);
    const int middleBefore = lineTop(60);
    ed.setTopMargin(margin);
    QCOMPARE(lineTop(60), middleBefore);
    ed.setTopMargin(0);
    QCOMPARE(lineTop(60), middleBefore);

    // The editor scrolls in whole lines: with a margin of a line and a bit,
    // the text moves by less than half a line.
    ed.setTopMargin(lineHeight + 3);
    QVERIFY(qAbs(lineTop(60) - middleBefore) <= lineHeight / 2);
    ed.setTopMargin(0);
    QCOMPARE(lineTop(60), middleBefore);
}

QTEST_MAIN(TstSearch)
#include "tst_search.moc"
