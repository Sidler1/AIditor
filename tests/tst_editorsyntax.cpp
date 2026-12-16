// Syntax colors in the editor: regex rules, and tree-sitter on top of them.
#include <QtTest>

#include <QScrollBar>
#include <QTextBlock>
#include <QTextLayout>

#include "editor/EditorWidget.h"
#include "editor/Language.h"
#include "syntax/SyntaxService.h"

namespace {

// The colored parts of a line as "kind text", from the dark scheme.
QStringList colored(const EditorWidget &editor, int line)
{
    static const QHash<QString, QString> kKinds{
        {"#ff79c6 bold", "keyword"}, {"#8be9fd", "builtin"}, {"#6272a4", "comment"},
        {"#f1fa8c", "string"},       {"#bd93f9", "number"},  {"#ff79c6", "preprocessor"},
        {"#50fa7b", "function"},
    };
    const QTextBlock block = editor.document()->findBlockByNumber(line);
    QStringList result;
    for (const QTextLayout::FormatRange &range : block.layout()->formats()) {
        if (!range.format.hasProperty(QTextFormat::ForegroundBrush))
            continue;
        QString color = range.format.foreground().color().name();
        if (range.format.fontWeight() == QFont::Bold)
            color += QStringLiteral(" bold");
        result += kKinds.value(color, color) + u' ' + block.text().mid(range.start, range.length);
    }
    return result;
}

const Language *language(const char *id)
{
    return LanguageRegistry::instance().byId(QLatin1String(id));
}

bool isParsed(const EditorWidget &editor)
{
    const auto *syntax = editor.findChild<SyntaxService *>();
    return !syntax || !syntax->isPending();
}

void insertAt(EditorWidget &editor, int line, int column, const QString &text)
{
    QTextCursor cursor(editor.document()->findBlockByNumber(line));
    cursor.setPosition(cursor.position() + column);
    cursor.insertText(text);
}

} // namespace

class TstEditorSyntax : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void colors_data();
    void colors();
    void switchesLanguage();
#ifdef AIDITOR_TREE_SITTER_CPP
    void onlyVisibleLines();
    void changedPartUsesRulesWhilePending();
    void changeAffectsOtherLines();
    void followsEveryEdit();
#endif
};

void TstEditorSyntax::initTestCase()
{
    QPalette dark;
    dark.setColor(QPalette::Base, Qt::black);
    QGuiApplication::setPalette(dark);
}

void TstEditorSyntax::colors_data()
{
    QTest::addColumn<QString>("id");
    QTest::addColumn<QString>("source");
    QTest::addColumn<QStringList>("rules");  // before the first parse
    QTest::addColumn<QStringList>("parsed"); // after it

    const QStringList cppRules{"function a", "string \"", "comment // no\"); // yes"};
    const QStringList pythonRules{"keyword match", "string '", "comment # no'"};
#ifdef AIDITOR_TREE_SITTER_CPP
    const QStringList cppParsed{"builtin Foo", "string \"// no\"", "comment // yes"};
#else
    const QStringList cppParsed = cppRules;
#endif
#ifdef AIDITOR_TREE_SITTER_PYTHON
    const QStringList pythonParsed{"string '# no'"};
#else
    const QStringList pythonParsed = pythonRules;
#endif
    QTest::newRow("cpp") << "cpp" << "Foo a(\"// no\"); // yes" << cppRules << cppParsed;
    QTest::newRow("python") << "python" << "match = '# no'" << pythonRules << pythonParsed;

    const QStringList js{"keyword let", "function f", "string \"", "comment // b\")"};
    QTest::newRow("no grammar: javascript") << "javascript" << "let x = f(\"// b\")" << js << js;
    const QStringList json{"builtin \"a\"", "number 1", "comment /* b */"};
    QTest::newRow("no grammar: json") << "json" << "{\"a\": 1} /* b */" << json << json;
    QTest::newRow("no grammar: text") << "text" << "int x; // y" << QStringList() << QStringList();
}

void TstEditorSyntax::colors()
{
    QFETCH(QString, id);
    QFETCH(QString, source);
    EditorWidget editor;
    editor.setLanguage(LanguageRegistry::instance().byId(id));
    editor.setPlainText(source);
    QTEST(colored(editor, 0), "rules");
    QCOMPARE(editor.findChild<SyntaxService *>() != nullptr, SyntaxTree::supports(id));
    QTRY_VERIFY(isParsed(editor));
    QTEST(colored(editor, 0), "parsed");
}

void TstEditorSyntax::switchesLanguage()
{
    EditorWidget editor;
    editor.setLanguage(language("cpp"));
    editor.setPlainText(QStringLiteral("Foo x = None; // y"));
    QTRY_VERIFY(isParsed(editor));

    editor.setLanguage(language("text"));
    QCOMPARE(colored(editor, 0), QStringList());
    insertAt(editor, 0, 0, QStringLiteral("a"));
    QVERIFY(isParsed(editor));
    QCOMPARE(colored(editor, 0), QStringList());

    editor.setLanguage(language("python"));
    QTRY_VERIFY(isParsed(editor));
    QCOMPARE(colored(editor, 0), QStringList{"keyword None"});
}

#ifdef AIDITOR_TREE_SITTER_CPP
void TstEditorSyntax::onlyVisibleLines()
{
    EditorWidget editor;
    editor.resize(400, 200);
    editor.show();
    editor.setLanguage(language("cpp"));
    editor.setPlainText(QStringLiteral("Foo x;\n").repeated(500));
    QTRY_VERIFY(isParsed(editor));
    const QStringList fromTree{"builtin Foo"};
    QCOMPARE(colored(editor, 0), fromTree);
    QCOMPARE(colored(editor, 25), QStringList());
    QCOMPARE(colored(editor, 400), QStringList());

    editor.resize(400, 2000);
    QCOMPARE(colored(editor, 25), fromTree);
    QCOMPARE(colored(editor, 400), QStringList());

    editor.verticalScrollBar()->setValue(395);
    QCOMPARE(colored(editor, 400), fromTree);
}

void TstEditorSyntax::changedPartUsesRulesWhilePending()
{
    EditorWidget editor;
    editor.setLanguage(language("cpp"));
    editor.setPlainText(QStringLiteral("Foo a; Foo b;\nFoo c;"));
    QTRY_VERIFY(isParsed(editor));

    insertAt(editor, 0, 7, QStringLiteral("Bar x = 1; "));
    QVERIFY(!isParsed(editor));
    QCOMPARE(colored(editor, 0), (QStringList{"builtin Foo", "number 1", "builtin Foo"}));
    QCOMPARE(colored(editor, 1), QStringList{"builtin Foo"});
    QTRY_VERIFY(isParsed(editor));
    QCOMPARE(colored(editor, 0),
             (QStringList{"builtin Foo", "builtin Bar", "number 1", "builtin Foo"}));
}

void TstEditorSyntax::changeAffectsOtherLines()
{
    EditorWidget editor;
    editor.setLanguage(language("cpp"));
    editor.setPlainText(QStringLiteral("int a;\nFoo b;\n*/ int c;"));
    QTRY_VERIFY(isParsed(editor));
    QCOMPARE(colored(editor, 1), QStringList{"builtin Foo"});

    insertAt(editor, 0, 0, QStringLiteral("/*"));
    QTRY_VERIFY(isParsed(editor));
    QCOMPARE(colored(editor, 0), QStringList{"comment /*int a;"});
    QCOMPARE(colored(editor, 1), QStringList{"comment Foo b;"});
    QCOMPARE(colored(editor, 2), (QStringList{"comment */", "keyword int"}));
}

// The service gets each change of the document, not its text. If one was passed
// on wrongly, the colors would differ from those of the reopened text.
void TstEditorSyntax::followsEveryEdit()
{
    EditorWidget editor;
    editor.setLanguage(language("cpp"));
    editor.setPlainText(QStringLiteral("Foo a;\n\nFoo b; // c\nFoo d;"));
    const auto lastLine = [&editor] { return colored(editor, editor.blockCount() - 1); };
    const QStringList expected{"builtin Foo"};
    QTRY_VERIFY(isParsed(editor));
    QCOMPARE(lastLine(), expected);

    const auto selected = [&editor](int from, int to) {
        QTextCursor cursor(editor.document());
        cursor.setPosition(from);
        cursor.setPosition(to, QTextCursor::KeepAnchor);
        return cursor;
    };
    const QList<std::pair<const char *, std::function<void()>>> edits{
        {"insert lines", [&] { insertAt(editor, 1, 0, QStringLiteral("int x;\n\nint y;")); }},
        {"no-break space and emoji",
         [&] { insertAt(editor, 0, 0, QStringLiteral("// \u00a0😀\n")); }},
        {"remove over lines", [&] { selected(2, 14).removeSelectedText(); }},
        {"undo", [&] { editor.undo(); }},
        {"redo", [&] { editor.redo(); }},
        {"two edits at once",
         [&] {
             QTextCursor cursor(editor.document());
             cursor.beginEditBlock();
             cursor.insertText(QStringLiteral("/**/\n"));
             cursor.movePosition(QTextCursor::End);
             cursor.insertText(QStringLiteral("\nFoo e;"));
             cursor.endEditBlock();
         }},
        {"remove the first character", [&] { selected(0, 1).removeSelectedText(); }},
        {"put it back", [&] { editor.undo(); }},
        {"two edits before a parse",
         [&] {
             insertAt(editor, 0, 0, QStringLiteral("int z;"));
             insertAt(editor, 0, 4, QStringLiteral("long_"));
         }},
        {"replace all",
         [&] {
             editor.setSearchTerm(QStringLiteral("int"), true);
             QVERIFY(editor.replaceAll(QStringLiteral("unsigned")) > 0);
         }},
        {"undo replace all", [&] { editor.undo(); }},
        {"replace the text", [&] { editor.replaceText(QStringLiteral("int q;\nFoo r;")); }},
        {"new document", [&] { editor.setPlainText(QStringLiteral("\n\nFoo s;")); }},
    };
    for (const auto &[name, edit] : edits) {
        edit();
        QVERIFY2(!isParsed(editor), name);
        QTRY_VERIFY2(isParsed(editor), name);
        QVERIFY2(lastLine() == expected, name);

        EditorWidget reopened;
        reopened.setLanguage(language("cpp"));
        reopened.setPlainText(editor.exactText());
        QTRY_VERIFY2(isParsed(reopened), name);
        for (int line = 0; line < editor.blockCount(); ++line)
            QCOMPARE(colored(editor, line), colored(reopened, line));
    }
}
#endif

QTEST_MAIN(TstEditorSyntax)
#include "tst_editorsyntax.moc"
