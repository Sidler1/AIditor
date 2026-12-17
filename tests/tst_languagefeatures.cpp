// Tests for the language features in the real window. The server is a child
// process, the small language server in fixtures/fake_lsp_server.py; what it
// answers is described there.
#include <QtTest>

#include <QAction>
#include <QHelpEvent>
#include <QLabel>
#include <QSettings>
#include <QStatusBar>
#include <QToolTip>
#include <QTreeWidget>

#include <algorithm>
#include <memory>

#include "app/FileTreeDock.h"
#include "app/MainWindow.h"
#include "editor/EditorWidget.h"
#include "editor/LanguageFeatures.h"
#include "ui/LocationsPanel.h"

using Search = LanguageFeatures::Search;

class TstLanguageFeatures : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void cleanup();

    void diagnosticsAreUnderlined();
    void changesAreSentOnceAndBeforeQuestions();
    void reloadSendsTheNewText();
    void positionsOnTheWireAreUtf16();
    void hoverShowsProblemsAndAnswer();
    void hoverAnswerForAnotherPlaceIsIgnored();
    void definitionOpensThePlace_data();
    void definitionOpensThePlace();
    void answerForAnOlderTextIsIgnored();
    void referencesAreListed();
    void placesInClosedFiles();

    void withoutServerNothingChanges();
    void onlyFilesOfTheProjectHaveAServer();
    void renamedAndClosedFiles();
    void explorerRenameMovesTheDocument();
    void languagesShareAServer();
    void failedServerLeavesAPlainEditor();
    void newSettingsStartServersAgain();

private:
    LspServerConfig config() const;
    QString write(const QString &name, const QString &text);
    EditorWidget *open(const QString &name, const QString &text); // and waits for the server
    QStringList underlined(const EditorWidget *editor) const;
    QPoint pointOn(const EditorWidget *editor, const QString &word) const;
    void hover(EditorWidget *editor, const QString &word);
    QAction *action(const QString &text) const;
    QList<QJsonObject> received(const QString &method) const;
    QList<LspClient *> clients() const;

    QTemporaryDir m_settings;
    std::unique_ptr<QTemporaryDir> m_dir;
    QString m_root;
    QString m_log;
    std::unique_ptr<MainWindow> m_window;
    LanguageFeatures *m_features = nullptr;
};

void TstLanguageFeatures::initTestCase()
{
    QVERIFY(m_settings.isValid());
    qputenv("XDG_CONFIG_HOME", QFile::encodeName(m_settings.path()));
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_settings.path());
    QCoreApplication::setOrganizationName(QStringLiteral("AIditorTest"));
    QCoreApplication::setApplicationName(QStringLiteral("tst_languagefeatures"));
}

void TstLanguageFeatures::init()
{
    QSettings().clear();
    m_dir = std::make_unique<QTemporaryDir>();
    QVERIFY(m_dir->isValid());
    m_root = m_dir->filePath(QStringLiteral("proj"));
    m_log = m_dir->filePath(QStringLiteral("log"));
    QVERIFY(QDir().mkpath(m_root));

    m_window = std::make_unique<MainWindow>();
    m_features = m_window->findChild<LanguageFeatures *>();
    QVERIFY(m_features);
    m_features->setServerConfig(
        [this](const QString &languageId, const QString &) -> std::optional<LspServerConfig> {
            if (languageId == QLatin1String("text"))
                return std::nullopt;
            return config();
        });
    m_window->resize(1000, 700);
    m_window->showAllPanels(m_root);
    m_window->show();
    QVERIFY(QTest::qWaitForWindowExposed(m_window.get()));
}

void TstLanguageFeatures::cleanup()
{
    QToolTip::hideText();
    m_window.reset();
    m_dir.reset();
}

LspServerConfig TstLanguageFeatures::config() const
{
    LspServerConfig config;
    config.command = {QStringLiteral(PYTHON3_EXECUTABLE),
                      QStringLiteral(FIXTURES_DIR "/fake_lsp_server.py"), QStringLiteral("--log"),
                      m_log};
    config.projectRoot = m_root;
    config.sandboxed = false; // it cannot start where user namespaces are switched off
    return config;
}

QString TstLanguageFeatures::write(const QString &name, const QString &text)
{
    const QString path = QDir::cleanPath(m_root + QLatin1Char('/') + name);
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(text.toUtf8()) < 0)
        qFatal("cannot write %s", qPrintable(path));
    return path;
}

EditorWidget *TstLanguageFeatures::open(const QString &name, const QString &text)
{
    const QString path = write(name, text);
    m_window->openFile(path);
    for (EditorWidget *editor : m_window->findChildren<EditorWidget *>()) {
        if (editor->filePath() == path &&
            QTest::qWaitFor([&] { return m_features->isAvailable(editor); }))
            return editor;
    }
    qFatal("no server for %s", qPrintable(path));
}

QStringList TstLanguageFeatures::underlined(const EditorWidget *editor) const
{
    QStringList texts;
    for (const QTextEdit::ExtraSelection &selection : editor->extraSelections()) {
        if (selection.format.underlineStyle() == QTextCharFormat::WaveUnderline)
            texts.append(selection.cursor.selectedText());
    }
    return texts;
}

// The middle of the first character of word.
QPoint TstLanguageFeatures::pointOn(const EditorWidget *editor, const QString &word) const
{
    QTextCursor cursor(editor->document());
    cursor.setPosition(int(editor->toPlainText().indexOf(word)));
    const QPoint left = editor->cursorRect(cursor).center();
    cursor.movePosition(QTextCursor::Right);
    return (left + editor->cursorRect(cursor).center()) / 2;
}

void TstLanguageFeatures::hover(EditorWidget *editor, const QString &word)
{
    const QPoint point = pointOn(editor, word);
    QHelpEvent event(QEvent::ToolTip, point, editor->viewport()->mapToGlobal(point));
    QCoreApplication::sendEvent(editor->viewport(), &event);
}

QAction *TstLanguageFeatures::action(const QString &text) const
{
    for (QAction *action : m_window->menuCommands()) {
        if (action->text().remove(QLatin1Char('&')) == text)
            return action;
    }
    qFatal("no action %s", qPrintable(text));
}

// The params of all messages of this kind the server has read so far.
QList<QJsonObject> TstLanguageFeatures::received(const QString &method) const
{
    QFile file(m_log);
    QList<QJsonObject> params;
    if (file.open(QIODevice::ReadOnly)) {
        for (const QByteArray &line : file.readAll().split('\n')) {
            const QJsonObject message = QJsonDocument::fromJson(line).object();
            if (message.value(QStringLiteral("method")).toString() == method)
                params.append(message.value(QStringLiteral("params")).toObject());
        }
    }
    return params;
}

QList<LspClient *> TstLanguageFeatures::clients() const
{
    return m_features->findChildren<LspClient *>();
}

// --- With a server -----------------------------------------------------------

void TstLanguageFeatures::diagnosticsAreUnderlined()
{
    EditorWidget *editor = open(QStringLiteral("a.cpp"), QStringLiteral("int a;\nerror one;\n"));
    QTRY_COMPARE(underlined(editor), QStringList{QStringLiteral("error")});

    // The mark moves with its text at once, long before the server answers.
    QTextCursor cursor(editor->document());
    cursor.insertText(QStringLiteral("// new\n"));
    QCOMPARE(underlined(editor), QStringList{QStringLiteral("error")});

    cursor.movePosition(QTextCursor::End);
    cursor.insertText(QStringLiteral("error two;\n"));
    QTRY_COMPARE(underlined(editor),
                 QStringList({QStringLiteral("error"), QStringLiteral("error")}));

    action(QStringLiteral("Go to next problem"))->trigger();
    QCOMPARE(editor->textCursor().blockNumber(), 2);
    QCOMPARE(m_window->statusBar()->currentMessage(), QStringLiteral("error one; (fake 7)"));

    editor->selectAll();
    editor->insertPlainText(QStringLiteral("fine"));
    QTRY_COMPARE(underlined(editor), QStringList{});
}

void TstLanguageFeatures::changesAreSentOnceAndBeforeQuestions()
{
    const QString didChange = QStringLiteral("textDocument/didChange");
    EditorWidget *editor = open(QStringLiteral("a.cpp"), QStringLiteral("x\n"));
    QTest::keyClicks(editor, QStringLiteral("abc"));
    QTRY_COMPARE(received(didChange).size(), 1);
    const auto sentText = [](const QJsonObject &params) {
        return params[QStringLiteral("contentChanges")][0][QStringLiteral("text")].toString();
    };
    QCOMPARE(sentText(received(didChange).constFirst()), QStringLiteral("abcx\n"));

    // A question is about the text on the screen: no waiting for the next change.
    QTest::keyClicks(editor, QStringLiteral("d"));
    hover(editor, QStringLiteral("abcdx"));
    QTRY_VERIFY(QToolTip::text().contains(QStringLiteral("abcdx")));
    QCOMPARE(received(didChange).size(), 2);
}

void TstLanguageFeatures::reloadSendsTheNewText()
{
    const QString didChange = QStringLiteral("textDocument/didChange");
    EditorWidget *editor = open(QStringLiteral("a.cpp"), QStringLiteral("x\ny\n"));
    write(QStringLiteral("a.cpp"), QStringLiteral("x\nchanged on disk\n"));
    QTRY_COMPARE(editor->exactText(), QStringLiteral("x\nchanged on disk\n"));
    QTRY_COMPARE(received(didChange).size(), 1);
    const QJsonObject params = received(didChange).constFirst();
    QCOMPARE(params[QStringLiteral("contentChanges")][0][QStringLiteral("text")].toString(),
             QStringLiteral("x\nchanged on disk\n"));
}

void TstLanguageFeatures::positionsOnTheWireAreUtf16()
{
    EditorWidget *editor = open(QStringLiteral("a.cpp"), QStringLiteral("\n\"ü\U0001F600\" foo\n"));
    hover(editor, QStringLiteral("foo"));
    const QString hoverMethod = QStringLiteral("textDocument/hover");
    QTRY_COMPARE(received(hoverMethod).size(), 1);
    // Quotes, ü and the space are one unit each, the emoji is two.
    QCOMPARE(received(hoverMethod).constFirst().value(QStringLiteral("position")).toObject(),
             (QJsonObject{{QStringLiteral("line"), 1}, {QStringLiteral("character"), 6}}));
}

void TstLanguageFeatures::hoverShowsProblemsAndAnswer()
{
    EditorWidget *editor = open(QStringLiteral("a.cpp"), QStringLiteral("int a;\nan error <b>\n"));
    QTRY_COMPARE(underlined(editor).size(), 1);
    hover(editor, QStringLiteral("error"));
    QVERIFY(QToolTip::text().contains(QStringLiteral("(fake 7)"))); // known without asking
    const auto shown = [] {
        QTextDocument document;
        document.setHtml(QToolTip::text());
        return document.toPlainText().count(QStringLiteral("an error <b>"));
    };
    QTRY_COMPARE(shown(), 2); // the message of the problem and the hover text

    hover(editor, QStringLiteral("int"));
    QTRY_VERIFY(QToolTip::text().contains(QStringLiteral("int a;")));
    QVERIFY(!QToolTip::text().contains(QStringLiteral("(fake 7)")));
}

void TstLanguageFeatures::hoverAnswerForAnotherPlaceIsIgnored()
{
    EditorWidget *editor = open(QStringLiteral("a.cpp"), QStringLiteral("!defer\n!flush\nend\n"));
    hover(editor, QStringLiteral("defer"));
    hover(editor, QStringLiteral("flush")); // answers this one, then the first one
    // The server answers in order, so this one comes after both.
    QSignalSpy found(m_features, &LanguageFeatures::found);
    m_features->search(Search::Definition, editor, 14); // keeps the focus
    QTRY_COMPARE(found.size(), 1);
    QVERIFY(QToolTip::text().contains(QStringLiteral("flush")));
    QVERIFY(!QToolTip::text().contains(QStringLiteral("defer")));
}

void TstLanguageFeatures::definitionOpensThePlace_data()
{
    QTest::addColumn<bool>("byMouse");
    QTest::newRow("Ctrl+click") << true;
    QTest::newRow("shortcut, caret behind the name") << false;
}

void TstLanguageFeatures::definitionOpensThePlace()
{
    QFETCH(bool, byMouse);
    const EditorWidget *first = open(QStringLiteral("a.cpp"), QStringLiteral("\n  int foo;\n"));
    EditorWidget *second = open(QStringLiteral("b.cpp"), QStringLiteral("bar(foo);\n"));
    QCOMPARE(m_window->activeFilePath(), second->filePath());
    if (byMouse) {
        QTest::mouseClick(second->viewport(), Qt::LeftButton, Qt::NoModifier,
                          pointOn(second, QStringLiteral("foo")));
        QTest::mouseClick(second->viewport(), Qt::LeftButton, Qt::ControlModifier,
                          pointOn(second, QStringLiteral("foo")));
    } else {
        second->gotoPosition({0, 7});
        QTest::keyClick(second, Qt::Key_F12);
    }
    QTRY_COMPARE(m_window->activeFilePath(), first->filePath());
    QCOMPARE(first->textCursor().blockNumber(), 1);
    QCOMPARE(first->textCursor().positionInBlock(), 6);
    QCOMPARE(m_window->tabCount(), 2);
    QCOMPARE(received(QStringLiteral("textDocument/definition")).size(), 1);
}

void TstLanguageFeatures::answerForAnOlderTextIsIgnored()
{
    EditorWidget *editor = open(QStringLiteral("a.cpp"), QStringLiteral("foo\nbar foo\n"));
    QSignalSpy found(m_features, &LanguageFeatures::found);
    m_features->search(Search::Definition, editor, 8);
    editor->textCursor().insertText(QStringLiteral("x"));
    // The server answers in order, so this text comes after the definition.
    hover(editor, QStringLiteral("bar"));
    QTRY_VERIFY(QToolTip::text().contains(QStringLiteral("bar")));
    QCOMPARE(found.size(), 0);
}

void TstLanguageFeatures::referencesAreListed()
{
    const EditorWidget *first =
        open(QStringLiteral("a.cpp"), QStringLiteral("int foo;\n\n  foo = 1;\n"));
    EditorWidget *second = open(QStringLiteral("b.cpp"), QStringLiteral("bar(foo);\n"));
    auto *panel = m_window->findChild<LocationsPanel *>();
    QVERIFY(panel->isHidden());
    second->gotoPosition({0, 4});
    action(QStringLiteral("Find references"))->trigger();
    QTRY_VERIFY(panel->isVisible());

    const auto *tree = panel->findChild<QTreeWidget *>();
    QStringList rows;
    for (QTreeWidgetItemIterator it(const_cast<QTreeWidget *>(tree)); *it; ++it)
        rows.append((*it)->text(0));
    QCOMPARE(rows, QStringList({QStringLiteral("a.cpp"), QStringLiteral("1: int foo;"),
                                QStringLiteral("3: foo = 1;"), QStringLiteral("b.cpp"),
                                QStringLiteral("1: bar(foo);")}));
    QCOMPARE(panel->titleBarWidget()->findChild<QLabel *>(QStringLiteral("dockTitleLabel"))->text(),
             QStringLiteral("References to “foo”"));
    QCOMPARE(panel->titleBarWidget()->findChild<QLabel *>(QStringLiteral("searchSummary"))->text(),
             QStringLiteral("3 places in 2 files"));

    // Arrow keys and Enter work at once.
    QTRY_VERIFY(tree->hasFocus());
    QTest::keyClick(const_cast<QTreeWidget *>(tree), Qt::Key_Down);
    QTest::keyClick(const_cast<QTreeWidget *>(tree), Qt::Key_Return);
    QCOMPARE(m_window->activeFilePath(), first->filePath());
    QCOMPARE(first->textCursor().blockNumber(), 2);
    QCOMPARE(first->textCursor().positionInBlock(), 2);
}

void TstLanguageFeatures::placesInClosedFiles()
{
    // The fake server only knows open files, so the answer comes from here.
    EditorWidget *editor = open(QStringLiteral("a.cpp"), QStringLiteral("foo\n"));
    const QString closed = write(QStringLiteral("b.cpp"), QStringLiteral("\r\n  foo();\r\n"));
    QVERIFY(QFile::link(m_root, m_dir->filePath(QStringLiteral("link"))));
    const QString linked = m_dir->filePath(QStringLiteral("link/b.cpp"));
    const LspLocation place{closed, {{1, 2}, {1, 5}}};
    const LspLocation missing{m_root + QStringLiteral("/c.cpp"), {{4, 0}, {4, 1}}};

    emit m_features->found(Search::References, editor, QStringLiteral("foo"), {missing, place});
    auto *panel = m_window->findChild<LocationsPanel *>();
    QTRY_VERIFY(panel->isVisible());
    const auto *tree = panel->findChild<QTreeWidget *>();
    QCOMPARE(tree->topLevelItem(0)->child(0)->text(0), QStringLiteral("2: foo();"));
    QCOMPARE(tree->topLevelItem(1)->child(0)->text(0), QStringLiteral("5: "));
    QCOMPARE(m_window->tabCount(), 1);

    emit m_features->found(Search::Definition, editor, QStringLiteral("foo"), {place});
    QCOMPARE(m_window->activeFilePath(), closed);
    QCOMPARE(m_window->tabCount(), 2);
    // The same file by another path does not get a second tab.
    emit panel->activated({linked, place.range});
    QCOMPARE(m_window->tabCount(), 2);
    QCOMPARE(m_window->activeFilePath(), closed);
}

// --- Without a server --------------------------------------------------------

void TstLanguageFeatures::withoutServerNothingChanges()
{
    m_features->setServerConfig([](const QString &, const QString &) { return std::nullopt; });
    QSignalSpy messages(m_features, &LanguageFeatures::message);
    m_window->openFile(write(QStringLiteral("a.cpp"), QStringLiteral("int foo;\nerror foo;\n")));
    auto *editor = m_window->findChild<EditorWidget *>();
    QVERIFY(clients().isEmpty());
    for (const char *name : {"Go to definition", "Find references", "Go to next problem"})
        QVERIFY2(!action(QLatin1String(name))->isEnabled(), name);

    QSignalSpy hovers(editor, &EditorWidget::hoverRequested);
    QSignalSpy definitions(editor, &EditorWidget::definitionRequested);
    hover(editor, QStringLiteral("error"));
    QTest::mouseClick(editor->viewport(), Qt::LeftButton, Qt::ControlModifier,
                      pointOn(editor, QStringLiteral("error")));
    QCOMPARE(hovers.size(), 0);
    QCOMPARE(definitions.size(), 0);
    QCOMPARE(underlined(editor), QStringList{});
    QVERIFY(QToolTip::text().isEmpty());

    editor->moveCursor(QTextCursor::Start);
    QTest::keyClicks(editor, QStringLiteral("xy"));
    QCOMPARE(editor->exactText(), QStringLiteral("xyint foo;\nerror foo;\n"));
    QVERIFY(editor->saveFile());
    QCOMPARE(messages.size(), 0); // silently off
}

void TstLanguageFeatures::onlyFilesOfTheProjectHaveAServer()
{
    m_window->newFile();
    m_window->openFile(write(QStringLiteral("notes.txt"), QStringLiteral("foo")));
    m_window->openFile(write(QStringLiteral("../outside.cpp"), QStringLiteral("foo")));
    QVERIFY(clients().isEmpty());
    open(QStringLiteral("a.cpp"), QStringLiteral("foo"));
    QCOMPARE(clients().size(), 1);

    m_features->setProjectRoot({});
    for (const EditorWidget *editor : m_window->findChildren<EditorWidget *>())
        QVERIFY(!m_features->isAvailable(editor));
    QTRY_VERIFY(clients().isEmpty());
}

void TstLanguageFeatures::renamedAndClosedFiles()
{
    const QString didOpen = QStringLiteral("textDocument/didOpen");
    const QString didClose = QStringLiteral("textDocument/didClose");
    const auto uris = [this](const QString &method) {
        QStringList names;
        for (const QJsonObject &params : received(method)) {
            const QJsonValue document = params[QStringLiteral("textDocument")];
            names.append(QUrl(document[QStringLiteral("uri")].toString()).fileName());
        }
        return names;
    };
    EditorWidget *editor = open(QStringLiteral("a.cpp"), QStringLiteral("foo"));
    QVERIFY(editor->saveFile(m_root + QStringLiteral("/b.cpp")));
    QTRY_COMPARE(uris(didOpen), QStringList({QStringLiteral("a.cpp"), QStringLiteral("b.cpp")}));
    QCOMPARE(uris(didClose), QStringList{QStringLiteral("a.cpp")});
    action(QStringLiteral("Close tab"))->trigger();
    QTRY_COMPARE(uris(didClose), QStringList({QStringLiteral("a.cpp"), QStringLiteral("b.cpp")}));
}

// The Explorer renamed the file: the server closes the old name and opens the
// new one with the text of the editor, unsaved edits included.
void TstLanguageFeatures::explorerRenameMovesTheDocument()
{
    EditorWidget *editor = open(QStringLiteral("a.cpp"), QStringLiteral("foo"));
    editor->moveCursor(QTextCursor::End);
    QTest::keyClicks(editor, QStringLiteral(" bar"));
    const QString oldPath = m_root + QStringLiteral("/a.cpp");
    const QString newPath = m_root + QStringLiteral("/b.cpp");
    QVERIFY(QFile::rename(oldPath, newPath));
    emit m_window->findChild<FileTreeDock *>()->renamed(oldPath, newPath);

    QCOMPARE(editor->filePath(), newPath);
    QTRY_COMPARE(received(QStringLiteral("textDocument/didOpen")).size(), 2);
    const QJsonObject opened =
        received(QStringLiteral("textDocument/didOpen")).constLast()[QStringLiteral("textDocument")]
            .toObject();
    QCOMPARE(QUrl(opened[QStringLiteral("uri")].toString()).toLocalFile(), newPath);
    QCOMPARE(opened[QStringLiteral("text")].toString(), QStringLiteral("foo bar"));
    const QList<QJsonObject> closed = received(QStringLiteral("textDocument/didClose"));
    QCOMPARE(closed.size(), 1);
    QCOMPARE(QUrl(closed.constFirst()[QStringLiteral("textDocument")][QStringLiteral("uri")]
                      .toString())
                 .toLocalFile(),
             oldPath);
    QVERIFY(m_features->isAvailable(editor));
}

void TstLanguageFeatures::languagesShareAServer()
{
    open(QStringLiteral("a.c"), QStringLiteral("foo"));
    open(QStringLiteral("a.cpp"), QStringLiteral("foo"));
    QCOMPARE(clients().size(), 1);
}

void TstLanguageFeatures::failedServerLeavesAPlainEditor()
{
    EditorWidget *editor = open(QStringLiteral("a.cpp"), QStringLiteral("error\n!exit\n"));
    QTRY_COMPARE(underlined(editor).size(), 1);
    hover(editor, QStringLiteral("exit"));
    QTRY_VERIFY(!m_features->isAvailable(editor));
    QCOMPARE(underlined(editor), QStringList{});
    QVERIFY(!action(QStringLiteral("Go to definition"))->isEnabled());
    const QString message = m_window->statusBar()->currentMessage();
    QVERIFY2(message.endsWith(QStringLiteral("exit code 3. out of order")), qPrintable(message));

    editor->moveCursor(QTextCursor::Start);
    QTest::keyClicks(editor, QStringLiteral("new "));
    QCOMPARE(editor->exactText(), QStringLiteral("new error\n!exit\n"));

    action(QStringLiteral("Restart language servers"))->trigger();
    QTRY_VERIFY(m_features->isAvailable(editor));
    QTRY_COMPARE(underlined(editor), QStringList{QStringLiteral("error")});
}

void TstLanguageFeatures::newSettingsStartServersAgain()
{
    const EditorWidget *editor = open(QStringLiteral("a.cpp"), QStringLiteral("foo"));
    const QPointer<LspClient> old = clients().constFirst();
    QSettings().setValue(QStringLiteral("editor/tabWidth"), 2);
    m_window->applyEditorSettings();
    QCOMPARE(clients(), QList<LspClient *>{old});

    QSettings().setValue(QStringLiteral("lsp/cpp/command"), QStringLiteral("other"));
    m_window->applyEditorSettings();
    QVERIFY(!m_features->isAvailable(editor));
    QTRY_VERIFY(!old);
    QTRY_VERIFY(m_features->isAvailable(editor));
}

QTEST_MAIN(TstLanguageFeatures)
#include "tst_languagefeatures.moc"
