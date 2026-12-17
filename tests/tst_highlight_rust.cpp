// Colors of Rust, its files and comment marker, and Toggle line comment in the
// window for Rust, YAML and Markdown.
#include <QtTest>

#include <QComboBox>
#include <QSettings>
#include <QStatusBar>
#include <QTabWidget>
#include <QTextBlock>
#include <QTextLayout>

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

class TstHighlightRust : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void files_data();
    void files();
    void colors_data();
    void colors();
    void toggleComment();
    void windowTogglesComment();

private:
    QTemporaryDir m_environment;
};

void TstHighlightRust::initTestCase()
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
    QCoreApplication::setApplicationName(QStringLiteral("tst_highlight_rust"));
}

void TstHighlightRust::files_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("id");
    QTest::addColumn<QString>("marker");
    QTest::newRow("rs") << "src/main.rs" << "rust" << "//";
    QTest::newRow("RS") << "LIB.RS" << "rust" << "//";
    QTest::newRow("yaml") << "conf.yaml" << "yaml" << "#";
    QTest::newRow("md") << "README.md" << "markdown" << "";
}

void TstHighlightRust::files()
{
    QFETCH(QString, file);
    const Language *language = LanguageRegistry::instance().forFile(file);
    QTEST(language->id, "id");
    QTEST(language->lineComment, "marker");
    if (language->id == QStringLiteral("rust"))
        QCOMPARE(language->name, QStringLiteral("Rust"));
}

void TstHighlightRust::colors_data()
{
    QTest::addColumn<QString>("source");
    QTest::addColumn<Lines>("expected"); // per line

    QTest::newRow("sample")
        << "//! Crate doc\n"
           "#![allow(dead_code)]\n"
           "use std::fmt;\n"
           "#[derive(Debug, Clone)]\n"
           "pub struct Point<'a> {\n"
           "    name: &'a str,\n"
           "}\n"
           "fn f<'a>(v: &'a [u8]) -> char { 'a' }\n"
           "fn main() {\n"
           "    let q = '\\'';\n"
           "    let dq = '\"'; let t = \"x\";\n"
           "    let s = \"it's http://x // no\";\n"
           "    let r = r#\"say \"hi\" // raw\"#;\n"
           "    let h = r##\"a \"# b\"##;\n"
           "    let n = 1_000u32 + 0xff_u8 as u32;\n"
           "    let e = 2.5e-3_f64;\n"
           "    println!(\"{}\", s); // done\n"
           "}"
        << Lines{
               {"comment //! Crate doc"},
               {"preprocessor #![allow(dead_code)]"},
               {"keyword use"},
               {"preprocessor #[derive(Debug, Clone)]"},
               {"keyword pub", "keyword struct", "builtin 'a"},
               {"builtin 'a", "builtin str"},
               {},
               {"keyword fn", "builtin 'a", "builtin 'a", "builtin u8", "builtin char",
                "string 'a'"},
               {"keyword fn", "function main"},
               {"keyword let", "string '\\''"},
               {"keyword let", "string '\"'", "keyword let", "string \"x\""},
               {"keyword let", "string \"it's http://x // no\""},
               {"keyword let", "string r#\"say \"hi\" // raw\"#"},
               {"keyword let", "string r##\"a \"# b\"##"},
               {"keyword let", "number 1_000u32", "number 0xff_u8", "keyword as", "builtin u32"},
               {"keyword let", "number 2.5e-3_f64"},
               {"function println!", "string \"{}\"", "comment // done"},
               {},
           };

    QTest::newRow("block comment over lines")
        << "let a = 1; /* one\n"
           "   'b \"c // d\n"
           "   two */ let y: Option<char> = None; // e\n"
           "let z = 2;"
        << Lines{
               {"keyword let", "number 1", "comment /* one"},
               {"comment    'b \"c // d"},
               {"comment    two */", "keyword let", "builtin Option", "builtin char",
                "builtin None", "comment // e"},
               {"keyword let", "number 2"},
           };

    // Rust nests block comments; here the comment ends at the first "*/".
    QTest::newRow("nested block comment")
        << "/* a /* b */ c */\n"
           "let x = 1;"
        << Lines{
               {"comment /* a /* b */"},
               {"keyword let", "number 1"},
           };

    QTest::newRow("raw string over lines")
        << "let j = r#\"{\n"
           "  \"url\": \"http://x\", 'a /*\n"
           "}\"#; // end\n"
           "let k = 1;"
        << Lines{
               {"keyword let", "string r#\"{"},
               {"string   \"url\": \"http://x\", 'a /*"},
               {"string }\"#", "comment // end"},
               {"keyword let", "number 1"},
           };

    QTest::newRow("comment markers in strings and chars")
        << "let a = \"/* no\"; let b = '/'; // yes\n"
           "let c = 1;"
        << Lines{
               {"keyword let", "string \"/* no\"", "keyword let", "string '/'", "comment // yes"},
               {"keyword let", "number 1"},
           };
}

void TstHighlightRust::colors()
{
    QFETCH(QString, source);
    QFETCH(Lines, expected);
    EditorWidget editor;
    editor.setLanguage(LanguageRegistry::instance().byId(QStringLiteral("rust")));
    editor.setPlainText(source);
    QCOMPARE(editor.blockCount(), expected.size());
    for (int line = 0; line < expected.size(); ++line)
        QCOMPARE(colored(editor, line), expected.at(line));
}

void TstHighlightRust::toggleComment()
{
    EditorWidget editor;
    editor.setLanguage(LanguageRegistry::instance().byId(QStringLiteral("rust")));
    const QString source = QStringLiteral("fn a() {\n    let x = 1;\n}\n");
    editor.setPlainText(source);
    editor.selectAll();
    editor.toggleLineComment();
    QCOMPARE(editor.exactText(), QStringLiteral("// fn a() {\n//     let x = 1;\n// }\n"));
    QCOMPARE(colored(editor, 1), QStringList{"comment //     let x = 1;"});
    editor.selectAll();
    editor.toggleLineComment();
    QCOMPARE(editor.exactText(), source);
}

// The menu entry is enabled for Rust and YAML and disabled for Markdown.
void TstHighlightRust::windowTogglesComment()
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
    QVERIFY(box->findData(QStringLiteral("rust")) >= 0);

    QAction *toggle = nullptr;
    for (QAction *action : window.menuCommands()) {
        if (action->text() == QStringLiteral("Toggle line co&mment"))
            toggle = action;
    }
    QVERIFY(toggle);
    auto *tabs = window.findChild<QTabWidget *>();
    QVERIFY(tabs);

    struct Case {
        const char *file;
        QByteArray content;
        const char *name;
        QString commented; // empty: the entry is disabled
    };
    const QList<Case> cases{
        {"main.rs", "let a = 1;\n", "Rust", QStringLiteral("// let a = 1;\n")},
        {"conf.yaml", "a: 1\n", "YAML", QStringLiteral("# a: 1\n")},
        {"README.md", "# a\n", "Markdown", QString()},
    };
    for (const Case &c : cases) {
        const QString path = m_environment.filePath(QLatin1String(c.file));
        writeFile(path, c.content);
        window.openFile(path);
        QCOMPARE(box->currentText(), QLatin1String(c.name));
        QCOMPARE(toggle->isEnabled(), !c.commented.isEmpty());
        auto *editor = qobject_cast<EditorWidget *>(tabs->currentWidget());
        QVERIFY(editor);
        if (c.commented.isEmpty())
            continue;
        toggle->trigger();
        QCOMPARE(editor->exactText(), c.commented);
    }
}

QTEST_MAIN(TstHighlightRust)
#include "tst_highlight_rust.moc"
