// Tests for code completion in the real window. The server is a child process,
// the small language server in fixtures/fake_lsp_server.py; what it answers is
// described there.
#include <QtTest>

#include <QAction>
#include <QHelpEvent>
#include <QSettings>
#include <QToolTip>

#include <memory>

#include "app/MainWindow.h"
#include "editor/CompletionPopup.h"
#include "editor/EditorWidget.h"
#include "editor/LanguageFeatures.h"

class TstCompletion : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void cleanup();

    void triggerCharactersOpenTheList();
    void ctrlSpaceAndKeys();
    void typingFiltersWithoutAsking();
    void answerForAnOlderTextIsDropped();
    void insertIsOneUndoStep();

    void serverWithoutCompletion();
    void withoutServerNothingChanges();

private:
    LspServerConfig config(const QStringList &arguments = {}) const;
    EditorWidget *open(const QString &text); // a.cpp, caret at the end of the last line
    CompletionPopup *popup(const EditorWidget *editor) const;
    QStringList rows(const EditorWidget *editor) const; // empty while hidden
    QString current(const EditorWidget *editor) const;
    QString line(const EditorWidget *editor, int number) const;
    void hover(EditorWidget *editor, const QString &word);
    QAction *action(const QString &text) const;
    int requests() const; // completion requests the server has read

    QTemporaryDir m_settings;
    std::unique_ptr<QTemporaryDir> m_dir;
    QString m_root;
    QString m_log;
    std::unique_ptr<MainWindow> m_window;
    LanguageFeatures *m_features = nullptr;
};

void TstCompletion::initTestCase()
{
    QVERIFY(m_settings.isValid());
    qputenv("XDG_CONFIG_HOME", QFile::encodeName(m_settings.path()));
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_settings.path());
    QCoreApplication::setOrganizationName(QStringLiteral("AIditorTest"));
    QCoreApplication::setApplicationName(QStringLiteral("tst_completion"));
}

void TstCompletion::init()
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
        [this](const QString &, const QString &) -> std::optional<LspServerConfig> {
            return config();
        });
    m_window->resize(1000, 700);
    m_window->showAllPanels(m_root);
    m_window->show();
    QVERIFY(QTest::qWaitForWindowExposed(m_window.get()));
}

void TstCompletion::cleanup()
{
    QToolTip::hideText();
    m_window.reset();
    m_dir.reset();
}

LspServerConfig TstCompletion::config(const QStringList &arguments) const
{
    LspServerConfig config;
    config.command = QStringList{QStringLiteral(PYTHON3_EXECUTABLE),
                                 QStringLiteral(FIXTURES_DIR "/fake_lsp_server.py"),
                                 QStringLiteral("--log"), m_log} +
                     arguments;
    config.projectRoot = m_root;
    config.sandboxed = false; // it cannot start where user namespaces are switched off
    return config;
}

EditorWidget *TstCompletion::open(const QString &text)
{
    const QString path = m_root + QStringLiteral("/a.cpp");
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(text.toUtf8()) < 0)
        qFatal("cannot write %s", qPrintable(path));
    file.close();
    m_window->openFile(path);
    auto *editor = m_window->findChild<EditorWidget *>();
    if (!editor || !QTest::qWaitFor([&] { return m_features->isAvailable(editor); }))
        qFatal("no server for %s", qPrintable(path));
    QTextCursor cursor = editor->textCursor();
    cursor.movePosition(QTextCursor::End);
    if (cursor.atBlockStart())
        cursor.movePosition(QTextCursor::PreviousCharacter);
    editor->setTextCursor(cursor);
    return editor;
}

CompletionPopup *TstCompletion::popup(const EditorWidget *editor) const
{
    return editor->findChild<CompletionPopup *>();
}

QStringList TstCompletion::rows(const EditorWidget *editor) const
{
    QStringList texts;
    const CompletionPopup *list = popup(editor);
    if (!list || !list->isVisible())
        return texts;
    for (int i = 0; i < list->count(); ++i)
        texts.append(list->item(i)->text());
    return texts;
}

QString TstCompletion::current(const EditorWidget *editor) const
{
    const CompletionPopup *list = popup(editor);
    return list && list->currentItem() ? list->currentItem()->text() : QString();
}

QString TstCompletion::line(const EditorWidget *editor, int number) const
{
    return editor->document()->findBlockByNumber(number).text();
}

void TstCompletion::hover(EditorWidget *editor, const QString &word)
{
    QTextCursor cursor(editor->document());
    cursor.setPosition(int(editor->toPlainText().indexOf(word)) + 1);
    const QPoint point = editor->cursorRect(cursor).center();
    QHelpEvent event(QEvent::ToolTip, point, editor->viewport()->mapToGlobal(point));
    QCoreApplication::sendEvent(editor->viewport(), &event);
}

QAction *TstCompletion::action(const QString &text) const
{
    for (QAction *action : m_window->menuCommands()) {
        if (action->text().remove(QLatin1Char('&')) == text)
            return action;
    }
    qFatal("no action %s", qPrintable(text));
}

int TstCompletion::requests() const
{
    QFile file(m_log);
    int count = 0;
    if (file.open(QIODevice::ReadOnly)) {
        for (const QByteArray &entry : file.readAll().split('\n')) {
            if (QJsonDocument::fromJson(entry)[QStringLiteral("method")].toString() ==
                QLatin1String("textDocument/completion"))
                ++count;
        }
    }
    return count;
}

// --- With a server -----------------------------------------------------------

void TstCompletion::triggerCharactersOpenTheList()
{
    EditorWidget *editor = open(QStringLiteral("alpha alpine beta\n!words obj\n"));
    QTest::keyClicks(editor, QStringLiteral("."));
    QTRY_COMPARE(rows(editor), QStringList({QStringLiteral("alpha"), QStringLiteral("alpine"),
                                            QStringLiteral("beta"), QStringLiteral("obj")}));
    QCOMPARE(current(editor), QStringLiteral("alpha"));
    QVERIFY(!popup(editor)->hasFocus()); // the editor keeps the keys
    QCOMPARE(popup(editor)->focusPolicy(), Qt::NoFocus);

    // Escape closes only the list.
    QTest::keyClick(editor, Qt::Key_Escape);
    QCOMPARE(rows(editor), QStringList{});
    QCOMPARE(line(editor, 1), QStringLiteral("!words obj."));

    // A trigger of two characters asks after the second one.
    QTest::keyClicks(editor, QStringLiteral("-"));
    QCOMPARE(rows(editor), QStringList{});
    QTest::keyClicks(editor, QStringLiteral(">"));
    QTRY_COMPARE(rows(editor).size(), 4);
    QCOMPARE(requests(), 2);
}

void TstCompletion::ctrlSpaceAndKeys()
{
    EditorWidget *editor = open(QStringLiteral("alpha alpine beta\n!words al\n"));
    QVERIFY(action(QStringLiteral("Show completions"))->isEnabled());
    QTest::keyClick(editor, Qt::Key_Space, Qt::ControlModifier);
    QTRY_COMPARE(rows(editor), QStringList({QStringLiteral("al"), QStringLiteral("alpha"),
                                            QStringLiteral("alpine")}));
    QCOMPARE(line(editor, 1), QStringLiteral("!words al")); // the key typed nothing

    QTest::keyClick(editor, Qt::Key_Up); // past the top to the end
    QCOMPARE(current(editor), QStringLiteral("alpine"));
    QTest::keyClick(editor, Qt::Key_Down);
    QCOMPARE(current(editor), QStringLiteral("al"));
    QTest::keyClick(editor, Qt::Key_Down);
    QCOMPARE(current(editor), QStringLiteral("alpha"));
    QTest::keyClick(editor, Qt::Key_Return);
    QCOMPARE(line(editor, 1), QStringLiteral("!words alpha"));
    QCOMPARE(rows(editor), QStringList{});
    QCOMPARE(editor->document()->blockCount(), 3); // Enter only chose

    // Tab chooses too, and the caret stays behind the word.
    QTest::keyClicks(editor, QStringLiteral(" b"));
    QTest::keyClick(editor, Qt::Key_Space, Qt::ControlModifier);
    QTRY_COMPARE(rows(editor), QStringList({QStringLiteral("b"), QStringLiteral("beta")}));
    QTest::keyClick(editor, Qt::Key_Down);
    QTest::keyClick(editor, Qt::Key_Tab);
    QCOMPARE(line(editor, 1), QStringLiteral("!words alpha beta"));
    QCOMPARE(editor->textCursor().positionInBlock(), 17);
    QCOMPARE(requests(), 2);
}

void TstCompletion::typingFiltersWithoutAsking()
{
    EditorWidget *editor = open(QStringLiteral("alpha alpine beta gamma\n!words \n"));
    QTest::keyClick(editor, Qt::Key_Space, Qt::ControlModifier);
    QTRY_COMPARE(rows(editor).size(), 4);

    QTest::keyClicks(editor, QStringLiteral("AL"));
    QCOMPARE(rows(editor), QStringList({QStringLiteral("alpha"), QStringLiteral("alpine")}));
    QTest::keyClicks(editor, QStringLiteral("x")); // no item has it: hidden, still on
    QCOMPARE(rows(editor), QStringList{});
    QTest::keyClick(editor, Qt::Key_Backspace);
    QCOMPARE(rows(editor), QStringList({QStringLiteral("alpha"), QStringLiteral("alpine")}));

    // Letters in this order, not at the start, come after those that start so.
    QTest::keyClick(editor, Qt::Key_Backspace);
    QTest::keyClick(editor, Qt::Key_Backspace);
    QTest::keyClicks(editor, QStringLiteral("a"));
    QCOMPARE(rows(editor), QStringList({QStringLiteral("alpha"), QStringLiteral("alpine"),
                                        QStringLiteral("beta"), QStringLiteral("gamma")}));
    QTest::keyClicks(editor, QStringLiteral("m"));
    QCOMPARE(rows(editor), QStringList{QStringLiteral("gamma")});

    // Leaving the word ends it.
    QTest::keyClicks(editor, QStringLiteral(" "));
    QCOMPARE(rows(editor), QStringList{});
    QTest::keyClick(editor, Qt::Key_Backspace);
    QCOMPARE(rows(editor), QStringList{});
    QCOMPARE(requests(), 1);
}

void TstCompletion::answerForAnOlderTextIsDropped()
{
    EditorWidget *editor = open(QStringLiteral("!flush\n!defer\n"));
    QTest::keyClick(editor, Qt::Key_Space, Qt::ControlModifier); // the server keeps this one
    QTRY_COMPARE(requests(), 1);
    QTest::keyClicks(editor, QStringLiteral("x"));

    // The server answers the hover, then the completion for "!defer". It is
    // dropped, and the editor asks again about "!deferx", which has nothing.
    hover(editor, QStringLiteral("flush"));
    QTRY_COMPARE(requests(), 2);
    // The server answers in order, so this text comes after the second answer.
    hover(editor, QStringLiteral("deferx"));
    QTRY_VERIFY(QToolTip::text().contains(QStringLiteral("!deferx")));
    QCOMPARE(rows(editor), QStringList{});
    QCOMPARE(line(editor, 1), QStringLiteral("!deferx"));
}

void TstCompletion::insertIsOneUndoStep()
{
    EditorWidget *editor = open(QStringLiteral("int a;\n!edit e\n"));
    QTest::keyClick(editor, Qt::Key_Space, Qt::ControlModifier);
    QTRY_COMPARE(rows(editor), QStringList{QStringLiteral("<b>edited</b>")}); // as plain text
    QTest::keyClicks(editor, QStringLiteral("d"));
    QCOMPARE(rows(editor).size(), 1);

    // The server's range ended at the caret of the request; the typed "d" counts too.
    QTest::keyClick(editor, Qt::Key_Return);
    QCOMPARE(editor->exactText(), QStringLiteral("int a;\ndone\n"));
    editor->undo();
    QCOMPARE(editor->exactText(), QStringLiteral("int a;\n!edit ed\n"));
    editor->redo();
    QCOMPARE(editor->exactText(), QStringLiteral("int a;\ndone\n"));
}

// --- Without completion ------------------------------------------------------

void TstCompletion::serverWithoutCompletion()
{
    m_features->setServerConfig([this](const QString &, const QString &) {
        return std::optional(config({QStringLiteral("--completion"), QStringLiteral("null")}));
    });
    EditorWidget *editor = open(QStringLiteral("!words obj\n"));
    QTest::keyClicks(editor, QStringLiteral("."));
    QTest::keyClick(editor, Qt::Key_Space, Qt::ControlModifier);
    // A request after them shows that the server has read everything before.
    hover(editor, QStringLiteral("words"));
    QTRY_VERIFY(QToolTip::text().contains(QStringLiteral("!words obj.")));
    QCOMPARE(requests(), 0);
    QCOMPARE(rows(editor), QStringList{});
}

void TstCompletion::withoutServerNothingChanges()
{
    m_features->setServerConfig([](const QString &, const QString &) { return std::nullopt; });
    const QString path = m_root + QStringLiteral("/a.cpp");
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("obj\n");
    file.close();
    m_window->openFile(path);
    auto *editor = m_window->findChild<EditorWidget *>();
    editor->moveCursor(QTextCursor::Start);
    editor->moveCursor(QTextCursor::EndOfLine);
    QVERIFY(!action(QStringLiteral("Show completions"))->isEnabled());

    QSignalSpy asked(editor, &EditorWidget::completionRequested);
    QTest::keyClicks(editor, QStringLiteral(".x"));
    QTest::keyClick(editor, Qt::Key_Space, Qt::ControlModifier);
    editor->requestCompletion();
    QCOMPARE(asked.size(), 0);
    QVERIFY(!popup(editor));
    QTest::keyClick(editor, Qt::Key_Return);
    QCOMPARE(editor->exactText(), QStringLiteral("obj.x\n\n"));
}

QTEST_MAIN(TstCompletion)
#include "tst_completion.moc"
