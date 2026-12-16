// Tests for what the language features need besides a server: UTF-16 positions,
// diagnostics that follow the text, tooltips, and which server a language has.
#include <QtTest>

#include <QLineEdit>
#include <QSettings>
#include <QTextDocument>

#include "app/SettingsDialog.h"
#include "editor/CodeTooltip.h"
#include "editor/DiagnosticMarks.h"
#include "editor/EditorWidget.h"
#include "editor/TextPositions.h"
#include "lsp/LspServers.h"

using Severity = LspDiagnostic::Severity;
using Range = TextPositions::Range;

namespace {

const QString kCpp = QStringLiteral("cpp");
const QString kPython = QStringLiteral("python");

LspDiagnostic diagnostic(LspRange range, const QString &message,
                         Severity severity = Severity::Error)
{
    return {range, severity, message, {}, {}};
}

// The marked parts of the text, each as "text of the mark: marked text".
QStringList marked(const DiagnosticMarks &marks, const QTextDocument &document)
{
    const QString text = document.toPlainText();
    QStringList result;
    for (const DiagnosticMarks::Mark &mark : marks.all())
        result.append(
            QStringLiteral("%1: %2").arg(mark.text, text.mid(mark.start, mark.end - mark.start)));
    return result;
}

} // namespace

class TstCodeMarks : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void init();

    void positionsCountUtf16Units_data();
    void positionsCountUtf16Units();
    void positionsOutsideTheText_data();
    void positionsOutsideTheText();
    void wordsAndCaret_data();
    void wordsAndCaret();

    void emptyRangesGetACharacter_data();
    void emptyRangesGetACharacter();
    void marksFollowChanges_data();
    void marksFollowChanges();
    void marksFindTheirPlace();
    void editorUnderlinesVisibleLinesOnly();

    void tooltipShowsTextAsText_data();
    void tooltipShowsTextAsText();

    void knownServerOnlyIfInstalled();
    void userChoiceWins();
    void serverInHomeIsReadable();
    void settingsPageStoresChoices();

private:
    void install(const QString &folder, const QString &program);

    QTemporaryDir m_settings;
    std::unique_ptr<QTemporaryDir> m_dir;
};

void TstCodeMarks::initTestCase()
{
    QVERIFY(m_settings.isValid());
    qputenv("XDG_CONFIG_HOME", QFile::encodeName(m_settings.path()));
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_settings.path());
    QCoreApplication::setOrganizationName(QStringLiteral("AIditorTest"));
    QCoreApplication::setApplicationName(QStringLiteral("tst_codemarks"));
}

void TstCodeMarks::init()
{
    QSettings().clear();
    m_dir = std::make_unique<QTemporaryDir>();
    QVERIFY(m_dir->isValid());
    // Only what a test installs is in the PATH and in the home folder.
    qputenv("HOME", QFile::encodeName(m_dir->path()));
    qputenv("PATH", QFile::encodeName(m_dir->filePath(QStringLiteral("bin"))));
}

void TstCodeMarks::install(const QString &folder, const QString &program)
{
    QVERIFY(QDir().mkpath(m_dir->filePath(folder)));
    QFile file(m_dir->filePath(folder + QLatin1Char('/') + program));
    QVERIFY(file.open(QIODevice::WriteOnly));
    QVERIFY(file.setPermissions(QFile::ReadOwner | QFile::ExeOwner));
}

// --- Positions ---------------------------------------------------------------

void TstCodeMarks::positionsCountUtf16Units_data()
{
    QTest::addColumn<QString>("text");
    QTest::addColumn<int>("offset");
    QTest::addColumn<int>("line");
    QTest::addColumn<int>("character");

    const QString twoLines = QStringLiteral("ab\ncd");
    QTest::newRow("start") << twoLines << 0 << 0 << 0;
    QTest::newRow("end of a line") << twoLines << 2 << 0 << 2;
    QTest::newRow("start of the next line") << twoLines << 3 << 1 << 0;
    QTest::newRow("end of the text") << twoLines << 5 << 1 << 2;
    QTest::newRow("behind an empty line") << QStringLiteral("a\n\nb") << 3 << 2 << 0;
    QTest::newRow("empty text") << QString() << 0 << 0 << 0;
    // Two UTF-8 bytes, one UTF-16 unit.
    QTest::newRow("behind an umlaut") << QStringLiteral("x\nü=1") << 3 << 1 << 1;
    // Four UTF-8 bytes, two UTF-16 units, one character.
    QTest::newRow("behind an emoji") << QStringLiteral("x\n\U0001F600=1") << 4 << 1 << 2;
    QTest::newRow("behind a combining mark") << QStringLiteral("é=1") << 2 << 0 << 2;
    QTest::newRow("behind a tab") << QStringLiteral("\tx") << 1 << 0 << 1;
}

void TstCodeMarks::positionsCountUtf16Units()
{
    QFETCH(QString, text);
    QFETCH(int, offset);
    QFETCH(int, line);
    QFETCH(int, character);
    const QTextDocument document(text);
    const LspPosition position{line, character};
    QCOMPARE(TextPositions::fromOffset(&document, offset), position);
    QCOMPARE(TextPositions::toOffset(&document, position), offset);
}

void TstCodeMarks::positionsOutsideTheText_data()
{
    QTest::addColumn<int>("line");
    QTest::addColumn<int>("character");
    QTest::addColumn<int>("offset");

    QTest::newRow("behind the line") << 0 << 99 << 2;
    QTest::newRow("behind the last line") << 1 << 99 << 5;
    QTest::newRow("line behind the text") << 7 << 0 << 5;
    QTest::newRow("largest numbers") << INT_MAX << INT_MAX << 5;
    QTest::newRow("inside of an emoji") << 1 << 1 << 3;
}

void TstCodeMarks::positionsOutsideTheText()
{
    QFETCH(int, line);
    QFETCH(int, character);
    QFETCH(int, offset);
    const QTextDocument document(QStringLiteral("ab\n\U0001F600"));
    QCOMPARE(TextPositions::toOffset(&document, {line, character}), offset);
}

void TstCodeMarks::wordsAndCaret_data()
{
    QTest::addColumn<int>("caret");
    QTest::addColumn<int>("symbol"); // what a server is asked about
    QTest::addColumn<Range>("word"); // around that

    // Text: "a_1 = größe;\n\nx"
    QTest::newRow("start of a word") << 0 << 0 << Range{0, 3};
    QTest::newRow("right behind a word") << 3 << 2 << Range{0, 3};
    QTest::newRow("on a sign") << 4 << 4 << Range{4, 5};
    QTest::newRow("letters that are not ASCII") << 8 << 8 << Range{6, 11};
    QTest::newRow("between word and sign") << 11 << 10 << Range{6, 11};
    QTest::newRow("behind a sign") << 12 << 12 << Range{12, 12};
    QTest::newRow("empty line") << 13 << 13 << Range{13, 13};
    QTest::newRow("end of the text") << 15 << 14 << Range{14, 15};
}

void TstCodeMarks::wordsAndCaret()
{
    QFETCH(int, caret);
    QFETCH(int, symbol);
    QFETCH(Range, word);
    const QTextDocument document(QStringLiteral("a_1 = größe;\n\nx"));
    QCOMPARE(TextPositions::symbolOffset(&document, caret), symbol);
    QCOMPARE(TextPositions::wordAt(&document, symbol), word);
}

// --- Diagnostics -------------------------------------------------------------

void TstCodeMarks::emptyRangesGetACharacter_data()
{
    QTest::addColumn<LspPosition>("position");
    QTest::addColumn<QString>("expected");

    QTest::newRow("before a character") << LspPosition{0, 1} << QStringLiteral("b");
    QTest::newRow("end of a line") << LspPosition{0, 2} << QStringLiteral("b");
    QTest::newRow("empty line") << LspPosition{1, 0} << QStringLiteral("\n");
    QTest::newRow("end of the text") << LspPosition{2, 1} << QStringLiteral("c");
}

void TstCodeMarks::emptyRangesGetACharacter()
{
    QFETCH(LspPosition, position);
    QFETCH(QString, expected);
    const QTextDocument document(QStringLiteral("ab\n\nc"));
    DiagnosticMarks marks;
    marks.set(&document, {diagnostic({position, position}, QStringLiteral("m"))});
    QCOMPARE(marked(marks, document), QStringList{QStringLiteral("m: ") + expected});
}

void TstCodeMarks::marksFollowChanges_data()
{
    QTest::addColumn<int>("position");
    QTest::addColumn<int>("removed");
    QTest::addColumn<QString>("added");
    QTest::addColumn<QStringList>("expected");

    // Text: "int foo;\nbar();" with marks on foo and bar.
    const QString foo = QStringLiteral("1: foo");
    const QString bar = QStringLiteral("2: bar");
    QTest::newRow("typing before") << 0 << 0 << QStringLiteral("//\n") << QStringList{foo, bar};
    QTest::newRow("typing between") << 8 << 0 << QStringLiteral(" x") << QStringList{foo, bar};
    QTest::newRow("typing right before") << 4 << 0 << QStringLiteral("x") << QStringList{foo, bar};
    QTest::newRow("typing right behind") << 7 << 0 << QStringLiteral("x") << QStringList{foo, bar};
    QTest::newRow("typing inside")
        << 5 << 0 << QStringLiteral("xx") << QStringList{QStringLiteral("1: fxxoo"), bar};
    QTest::newRow("deleting before") << 0 << 4 << QString() << QStringList{foo, bar};
    QTest::newRow("deleting the first part")
        << 3 << 2 << QString() << QStringList{QStringLiteral("1: oo"), bar};
    QTest::newRow("deleting the last part")
        << 6 << 2 << QString() << QStringList{QStringLiteral("1: fo"), bar};
    QTest::newRow("deleting a mark") << 4 << 3 << QString() << QStringList{bar};
    QTest::newRow("replacing a mark") << 3 << 5 << QStringLiteral("yyy") << QStringList{bar};
    QTest::newRow("replacing everything") << 0 << 15 << QStringLiteral("z") << QStringList{};
}

void TstCodeMarks::marksFollowChanges()
{
    QFETCH(int, position);
    QFETCH(int, removed);
    QFETCH(QString, added);
    QFETCH(QStringList, expected);
    QTextDocument document(QStringLiteral("int foo;\nbar();"));
    DiagnosticMarks marks;
    marks.set(&document, {diagnostic({{1, 0}, {1, 3}}, QStringLiteral("2")),
                          diagnostic({{0, 4}, {0, 7}}, QStringLiteral("1"))});
    QCOMPARE(marked(marks, document),
             QStringList({QStringLiteral("1: foo"), QStringLiteral("2: bar")}));

    QTextCursor cursor(&document);
    cursor.setPosition(position);
    cursor.setPosition(position + removed, QTextCursor::KeepAnchor);
    cursor.insertText(added);
    marks.move(position, removed, int(added.size()));
    QCOMPARE(marked(marks, document), expected);
}

void TstCodeMarks::marksFindTheirPlace()
{
    const QTextDocument document(QStringLiteral("one two three"));
    DiagnosticMarks marks;
    QCOMPARE(marks.next(0), nullptr);
    LspDiagnostic detailed = diagnostic({{0, 4}, {0, 7}}, QStringLiteral("inner"));
    detailed.source = QStringLiteral("clang");
    detailed.code = QStringLiteral("42");
    detailed.message += QStringLiteral("\nnote: more");
    marks.set(&document, {detailed, diagnostic({{0, 0}, {0, 13}}, QStringLiteral("outer"))});

    QCOMPARE(marks.textsAt(0), QStringList{QStringLiteral("outer")});
    QCOMPARE(marks.textsAt(5), QStringList({QStringLiteral("outer"),
                                            QStringLiteral("inner (clang 42)\nnote: more")}));
    QCOMPARE(marks.textsAt(7), QStringList{QStringLiteral("outer")});
    QCOMPARE(marks.textsAt(13), QStringList{});

    QCOMPARE(marks.next(0)->start, 4);
    QCOMPARE(marks.next(4)->start, 0); // from the last one on to the first
}

void TstCodeMarks::editorUnderlinesVisibleLinesOnly()
{
    EditorWidget editor;
    editor.resize(400, 200);
    editor.setPlainText(QStringLiteral("word\n").repeated(500));
    editor.show();
    QVERIFY(QTest::qWaitForWindowExposed(&editor));
    const auto underlined = [&editor] {
        QList<int> lines;
        for (const QTextEdit::ExtraSelection &selection : editor.extraSelections()) {
            if (selection.format.underlineStyle() == QTextCharFormat::WaveUnderline)
                lines.append(selection.cursor.blockNumber());
        }
        return lines;
    };
    QCOMPARE(underlined(), QList<int>{});

    editor.setDiagnostics({diagnostic({{1, 0}, {1, 4}}, QStringLiteral("a")),
                           diagnostic({{400, 0}, {400, 4}}, QStringLiteral("b"))});
    QCOMPARE(underlined(), QList<int>{1});
    QCOMPARE(editor.gotoNextDiagnostic(), QStringLiteral("a"));
    QCOMPARE(editor.gotoNextDiagnostic(), QStringLiteral("b"));
    QCOMPARE(editor.textCursor().blockNumber(), 400);
    QCOMPARE(underlined(), QList<int>{400});

    editor.setDiagnostics({});
    QCOMPARE(underlined(), QList<int>{});
    QCOMPARE(editor.gotoNextDiagnostic(), QString());
}

// --- Tooltip -----------------------------------------------------------------

void TstCodeMarks::tooltipShowsTextAsText_data()
{
    QTest::addColumn<QStringList>("problems");
    QTest::addColumn<LspHover>("hover");
    QTest::addColumn<QString>("shown");

    const QString html = QStringLiteral("a<b> &amp; <img src='/x.png'>");
    QTest::newRow("nothing") << QStringList{} << LspHover{} << QString();
    QTest::newRow("only space") << QStringList{} << LspHover{QStringLiteral(" \n"), true}
                                << QString();
    QTest::newRow("problem with HTML") << QStringList{html} << LspHover{} << html;
    QTest::newRow("problem with lines")
        << QStringList{QStringLiteral("a\n  b")} << LspHover{} << QStringLiteral("a\n  b");
    QTest::newRow("plain text with HTML") << QStringList{} << LspHover{html, false} << html;
    QTest::newRow("plain text with Markdown")
        << QStringList{} << LspHover{QStringLiteral("*a*"), false} << QStringLiteral("*a*");
    QTest::newRow("Markdown") << QStringList{} << LspHover{QStringLiteral("*a* `b`"), true}
                              << QStringLiteral("a b");
    QTest::newRow("Markdown with an image")
        << QStringList{} << LspHover{QStringLiteral("a ![b](/dev/zero) c"), true}
        << QStringLiteral("a  c");
}

void TstCodeMarks::tooltipShowsTextAsText()
{
    QFETCH(QStringList, problems);
    QFETCH(LspHover, hover);
    QFETCH(QString, shown);
    const QString html = CodeTooltip::html(problems, hover, QStringLiteral("Mono"));
    QCOMPARE(html.isEmpty(), shown.isEmpty());
    QVERIFY2(!html.contains(QLatin1String("<img")), qPrintable(html));
    QTextDocument document;
    document.setHtml(html);
    QCOMPARE(document.toPlainText().trimmed(), shown);
}

// --- Servers -----------------------------------------------------------------

void TstCodeMarks::knownServerOnlyIfInstalled()
{
    const QString root = QStringLiteral("/project");
    QVERIFY(!LspServers::config(kCpp, root));
    QVERIFY(!LspServers::config(kPython, root));

    install(QStringLiteral("bin"), QStringLiteral("clangd"));
    install(QStringLiteral("bin"), QStringLiteral("pylsp"));
    const auto cpp = LspServers::config(kCpp, root);
    QVERIFY(cpp);
    QCOMPARE(cpp->command, QStringList({QStringLiteral("clangd"), QStringLiteral("--log=error")}));
    QCOMPARE(cpp->projectRoot, root);
    QVERIFY(cpp->sandboxed);
    QCOMPARE(LspServers::config(QStringLiteral("c"), root)->command, cpp->command);
    QCOMPARE(LspServers::config(kPython, root)->command, QStringList{QStringLiteral("pylsp")});

    install(QStringLiteral("bin"), QStringLiteral("pyright-langserver"));
    QCOMPARE(LspServers::config(kPython, root)->command,
             QStringList({QStringLiteral("pyright-langserver"), QStringLiteral("--stdio")}));
    QVERIFY(!LspServers::config(QStringLiteral("json"), root));
}

void TstCodeMarks::userChoiceWins()
{
    install(QStringLiteral("bin"), QStringLiteral("clangd"));
    const QVariantMap before = LspServers::storedSettings();

    LspServers::setChoice(kCpp, {true, QStringLiteral("my-server \"two words\" -x")});
    QCOMPARE(LspServers::config(kCpp, {})->command,
             QStringList(
                 {QStringLiteral("my-server"), QStringLiteral("two words"), QStringLiteral("-x")}));
    QVERIFY(LspServers::config(QStringLiteral("c"), {})->command.contains("--log=error"));
    QVERIFY(LspServers::storedSettings() != before);

    LspServers::setChoice(kCpp, {false, QStringLiteral("my-server")});
    QVERIFY(!LspServers::config(kCpp, {}));
    LspServers::setChoice(kCpp, {});
    QCOMPARE(LspServers::storedSettings(), before);
    QCOMPARE(LspServers::config(kCpp, {})->command.first(), QStringLiteral("clangd"));
}

void TstCodeMarks::serverInHomeIsReadable()
{
    // As pipx does it: a link in ~/bin to a program in a virtual environment.
    install(QStringLiteral("venvs/pylsp/bin"), QStringLiteral("pylsp"));
    install(QStringLiteral("venvs/pylsp"), QStringLiteral("pyvenv.cfg"));
    QVERIFY(QDir().mkpath(m_dir->filePath(QStringLiteral("bin"))));
    QVERIFY(QFile::link(m_dir->filePath(QStringLiteral("venvs/pylsp/bin/pylsp")),
                        m_dir->filePath(QStringLiteral("bin/pylsp"))));
    LspServers::setReadOnlyPaths({QStringLiteral("~/stubs")});
    QCOMPARE(
        LspServers::config(kPython, {})->readOnlyPaths,
        QStringList({m_dir->filePath(QStringLiteral("bin/pylsp")),
                     m_dir->filePath(QStringLiteral("venvs/pylsp")), QStringLiteral("~/stubs")}));
}

void TstCodeMarks::settingsPageStoresChoices()
{
    install(QStringLiteral("bin"), QStringLiteral("clangd"));
    const auto field = [](const SettingsDialog &dialog, const char *name) {
        return dialog.findChild<QLineEdit *>(QLatin1String(name));
    };
    {
        SettingsDialog dialog;
        auto *cpp = field(dialog, "languageServerCommand_cpp");
        QVERIFY(cpp);
        QCOMPARE(cpp->text(), QString());
        QCOMPARE(cpp->placeholderText(), QStringLiteral("clangd --log=error"));
        dialog.accept();
        QCOMPARE(LspServers::storedSettings(), QVariantMap{}); // nothing was chosen
    }
    SettingsDialog dialog;
    field(dialog, "languageServerCommand_cpp")->setText(QStringLiteral("ccls"));
    field(dialog, "languageServerPaths")->setText(QStringLiteral(" ~/a;; /b c "));
    dialog.accept();
    QCOMPARE(LspServers::choice(kCpp), (LspServers::Choice{true, QStringLiteral("ccls")}));
    QCOMPARE(LspServers::readOnlyPaths(),
             QStringList({QStringLiteral("~/a"), QStringLiteral("/b c")}));
    QCOMPARE(field(SettingsDialog(), "languageServerCommand_cpp")->text(), QStringLiteral("ccls"));
}

QTEST_MAIN(TstCodeMarks)
#include "tst_codemarks.moc"
