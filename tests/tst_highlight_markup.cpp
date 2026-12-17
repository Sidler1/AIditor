// Colors of Markdown and YAML, their files, their comment marker, and how the
// window shows them.
#include <QtTest>

#include <QComboBox>
#include <QSettings>
#include <QStatusBar>
#include <QTabWidget>
#include <QTextBlock>
#include <QTextLayout>

#include <memory>

#include "app/MainWindow.h"
#include "editor/EditorWidget.h"
#include "editor/Language.h"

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

void writeFile(const QString &path, const QByteArray &content)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(content), content.size());
}

using Lines = QList<QStringList>;

} // namespace

class TstHighlightMarkup : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void files_data();
    void files();
    void colors_data();
    void colors();
    void fenceFollowsEdits();
    void yamlToggleComment();
    void markdownHasNoLineComment();
    void windowShowsLanguage();

private:
    QTemporaryDir m_environment;
};

void TstHighlightMarkup::initTestCase()
{
    QPalette dark;
    dark.setColor(QPalette::Base, Qt::black);
    QGuiApplication::setPalette(dark);

    // The window must neither read nor change the settings of the user.
    QVERIFY(m_environment.isValid());
    qputenv("XDG_CONFIG_HOME", QFile::encodeName(m_environment.path()));
    qputenv("XDG_DATA_HOME", QFile::encodeName(m_environment.path()));
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_environment.path());
    QCoreApplication::setOrganizationName(QStringLiteral("AIditorTest"));
    QCoreApplication::setApplicationName(QStringLiteral("tst_highlight_markup"));
}

void TstHighlightMarkup::files_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("id");
    QTest::addColumn<QString>("name");
    QTest::addColumn<QString>("marker");
    QTest::newRow("md") << "README.md" << "markdown" << "Markdown" << "";
    QTest::newRow("MD") << "NOTES.MD" << "markdown" << "Markdown" << "";
    QTest::newRow("markdown") << "a/guide.markdown" << "markdown" << "Markdown" << "";
    QTest::newRow("yml") << ".github/workflows/ci.yml" << "yaml" << "YAML" << "#";
    QTest::newRow("yaml") << "conf.yaml" << "yaml" << "YAML" << "#";
    QTest::newRow("txt stays plain") << "notes.txt" << "text" << "Plain Text" << "";
}

void TstHighlightMarkup::files()
{
    QFETCH(QString, file);
    const Language *language = LanguageRegistry::instance().forFile(file);
    QTEST(language->id, "id");
    QTEST(language->name, "name");
    QTEST(language->lineComment, "marker");
}

void TstHighlightMarkup::colors_data()
{
    QTest::addColumn<QString>("id");
    QTest::addColumn<QString>("source");
    QTest::addColumn<Lines>("expected"); // per line

    QTest::newRow("markdown inline")
        << "markdown"
        << "# Title *x*\n"
           "Some *em*, **strong**, `code` and [a link](http://x).\n"
           "a snake_case_name, _em_ and __strong__\n"
           "- item\n"
           "12. item\n"
           "> quote\n"
           "Title\n"
           "===\n"
           "<!-- a\n"
           "b -->\n"
           "plain"
        << Lines{
               {"keyword # Title *x*"},
               {"builtin *em*", "keyword **strong**", "string `code`",
                "function [a link](http://x)"},
               {"builtin _em_", "keyword __strong__"},
               {"preprocessor -"},
               {"preprocessor 12."},
               {"comment > quote"},
               {},
               {"keyword ==="},
               {"comment <!-- a"},
               {"comment b -->"},
               {},
           };

    QTest::newRow("markdown fenced code")
        << "markdown"
        << "Before `x`\n"
           "```cpp\n"
           "int x; // *not em*\n"
           "# not a heading\n"
           "\n"
           "- [not](a link)\n"
           "```\n"
           "After *em*\n"
           "~~~\n"
           "**raw**\n"
           "~~~\n"
           "end"
        << Lines{
               {"string `x`"},
               {"string ```cpp"},
               {"string int x; // *not em*"},
               {"string # not a heading"},
               {},
               {"string - [not](a link)"},
               {"string ```"},
               {"builtin *em*"},
               {"string ~~~"},
               {"string **raw**"},
               {"string ~~~"},
               {},
           };

    QTest::newRow("yaml")
        << "yaml"
        << "%YAML 1.2\n"
           "---\n"
           "# top comment\n"
           "name: \"a # not comment\" # real comment\n"
           "list:\n"
           "  - &base item: 'it''s'\n"
           "  - *base\n"
           "on: true\n"
           "count: 42\n"
           "version: 1.2.3\n"
           "url: http://x#frag\n"
           "note: don't # comment\n"
           "ports: [80, false]\n"
           "..."
        << Lines{
               {"preprocessor %YAML 1.2"},
               {"keyword ---"},
               {"comment # top comment"},
               {"builtin name", "string \"a # not comment\"", "comment # real comment"},
               {"builtin list"},
               {"preprocessor &base", "builtin item", "string 'it''s'"},
               {"preprocessor *base"},
               {"builtin on", "keyword true"},
               {"builtin count", "number 42"},
               {"builtin version"},
               {"builtin url"},
               {"builtin note", "comment # comment"},
               {"builtin ports", "number 80", "keyword false"},
               {"keyword ..."},
           };
}

void TstHighlightMarkup::colors()
{
    QFETCH(QString, id);
    QFETCH(QString, source);
    QFETCH(Lines, expected);
    EditorWidget editor;
    editor.setLanguage(LanguageRegistry::instance().byId(id));
    editor.setPlainText(source);
    QCOMPARE(editor.blockCount(), expected.size());
    for (int line = 0; line < expected.size(); ++line)
        QCOMPARE(colored(editor, line), expected.at(line));
}

// Opening or closing a fence recolors the lines after it.
void TstHighlightMarkup::fenceFollowsEdits()
{
    EditorWidget editor;
    editor.setLanguage(LanguageRegistry::instance().byId(QStringLiteral("markdown")));
    editor.setPlainText(QStringLiteral("text\n*em*\nend"));
    QCOMPARE(colored(editor, 1), QStringList{"builtin *em*"});

    QTextCursor cursor(editor.document());
    cursor.insertText(QStringLiteral("```\n"));
    QCOMPARE(colored(editor, 2), QStringList{"string *em*"});
    QCOMPARE(colored(editor, 3), QStringList{"string end"});

    editor.undo();
    QCOMPARE(colored(editor, 1), QStringList{"builtin *em*"});
    QCOMPARE(colored(editor, 2), QStringList());
}

void TstHighlightMarkup::yamlToggleComment()
{
    EditorWidget editor;
    editor.setLanguage(LanguageRegistry::instance().byId(QStringLiteral("yaml")));
    editor.setPlainText(QStringLiteral("a: 1\n  b: 2\n"));
    QTextCursor cursor(editor.document());
    cursor.setPosition(0);
    cursor.setPosition(9, QTextCursor::KeepAnchor); // into "  b: 2"
    editor.setTextCursor(cursor);
    editor.toggleLineComment();
    QCOMPARE(editor.exactText(), QStringLiteral("# a: 1\n#   b: 2\n"));
    QCOMPARE(colored(editor, 0), QStringList{"comment # a: 1"});
    editor.toggleLineComment();
    QCOMPARE(editor.exactText(), QStringLiteral("a: 1\n  b: 2\n"));
}

void TstHighlightMarkup::markdownHasNoLineComment()
{
    EditorWidget editor;
    editor.setLanguage(LanguageRegistry::instance().byId(QStringLiteral("markdown")));
    editor.setPlainText(QStringLiteral("# a\n"));
    editor.selectAll();
    editor.toggleLineComment();
    QCOMPARE(editor.exactText(), QStringLiteral("# a\n"));
    QVERIFY(!editor.document()->isModified());
}

// The language box lists both, shows the one of the open file, and Toggle line
// comment follows its marker.
void TstHighlightMarkup::windowShowsLanguage()
{
    QSettings().clear();
    MainWindow window;
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    QComboBox *box = nullptr;
    for (auto *candidate : window.statusBar()->findChildren<QComboBox *>()) {
        if (candidate->findData(QStringLiteral("text")) >= 0)
            box = candidate;
    }
    QVERIFY(box);
    QVERIFY(box->findData(QStringLiteral("markdown")) >= 0);
    QVERIFY(box->findData(QStringLiteral("yaml")) >= 0);

    QAction *toggle = nullptr;
    for (QAction *action : window.menuCommands()) {
        if (action->text() == QStringLiteral("Toggle line co&mment"))
            toggle = action;
    }
    QVERIFY(toggle);

    const QString markdown = m_environment.filePath(QStringLiteral("README.md"));
    const QString yaml = m_environment.filePath(QStringLiteral("conf.yml"));
    writeFile(markdown, "# a\n");
    writeFile(yaml, "a: 1\n");

    window.openFile(markdown);
    QCOMPARE(box->currentText(), QStringLiteral("Markdown"));
    QVERIFY(!toggle->isEnabled());

    window.openFile(yaml);
    QCOMPARE(box->currentText(), QStringLiteral("YAML"));
    QVERIFY(toggle->isEnabled());
    toggle->trigger();
    auto *tabs = window.findChild<QTabWidget *>();
    QVERIFY(tabs);
    auto *editor = qobject_cast<EditorWidget *>(tabs->currentWidget());
    QVERIFY(editor);
    QCOMPARE(editor->exactText(), QStringLiteral("# a: 1\n"));
}

QTEST_MAIN(TstHighlightMarkup)
#include "tst_highlight_markup.moc"
