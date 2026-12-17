// Cursor, first visible line and editor group of each file: kept with the
// session and with closed tabs, clamped when the file got shorter. Sessions
// saved before places open as before.
#include <QtTest>

#include <QAction>
#include <QScrollBar>
#include <QSettings>
#include <QTabWidget>
#include <QTemporaryDir>

#include <algorithm>
#include <memory>

#include "app/MainWindow.h"
#include "editor/EditorWidget.h"

namespace {

void writeLines(const QString &path, int count)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    for (int i = 1; i <= count; ++i)
        file.write(QByteArray("line ") + QByteArray::number(i) + " of the file\n");
}

QAction *command(const MainWindow &window, const QString &text)
{
    for (QAction *action : window.menuCommands()) {
        if (action->text() == text)
            return action;
    }
    return nullptr;
}

// The editor groups that hold tabs, from left to right.
QList<QTabWidget *> groups(const MainWindow &window)
{
    QList<QTabWidget *> found;
    for (QTabWidget *group : window.findChildren<QTabWidget *>()) {
        if (group->count() > 0 && qobject_cast<EditorWidget *>(group->widget(0)))
            found << group;
    }
    std::sort(found.begin(), found.end(), [](const QTabWidget *a, const QTabWidget *b) {
        return a->mapToGlobal(QPoint()).x() < b->mapToGlobal(QPoint()).x();
    });
    return found;
}

QStringList tabPaths(const QTabWidget *group)
{
    QStringList paths;
    for (int i = 0; i < group->count(); ++i)
        paths << qobject_cast<EditorWidget *>(group->widget(i))->filePath();
    return paths;
}

EditorWidget *editorFor(const MainWindow &window, const QString &path)
{
    for (const QTabWidget *group : groups(window)) {
        for (int i = 0; i < group->count(); ++i) {
            auto *editor = qobject_cast<EditorWidget *>(group->widget(i));
            if (editor->filePath() == path)
                return editor;
        }
    }
    return nullptr;
}

void moveCursor(EditorWidget *editor, int line, int column)
{
    const QTextBlock block = editor->document()->findBlockByNumber(line);
    QTextCursor cursor(block);
    cursor.setPosition(block.position() + column);
    editor->setTextCursor(cursor);
}

int firstVisibleLine(EditorWidget *editor)
{
    return editor->cursorForPosition(QPoint(1, 1)).blockNumber();
}

} // namespace

class TstSessionPlaces : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QVERIFY(m_home.isValid());
        QVERIFY(m_project.isValid());
        qputenv("HOME", QFile::encodeName(m_home.path()));
        for (const char *name : {"config", "data", "cache", "state"}) {
            const QString folder = m_home.filePath(QLatin1String(name));
            QVERIFY(QDir().mkpath(folder));
            qputenv(QByteArray("XDG_") + QByteArray(name).toUpper() + "_HOME",
                    QFile::encodeName(folder));
        }
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope,
                           m_home.filePath(QStringLiteral("config")));
        QCoreApplication::setOrganizationName(QStringLiteral("AIditorTest"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_sessionplaces"));
        QSettings settings; // start no real language server
        for (const char *language : {"c", "cpp", "python"})
            settings.setValue(QStringLiteral("lsp/%1/enabled").arg(QLatin1String(language)), false);
    }

    void init()
    {
        QSettings().remove(QStringLiteral("session"));
        writeLines(path("a.txt"), 200);
        writeLines(path("b.txt"), 100);
    }

    void cursorKeptAcrossCloseAndReopen()
    {
        auto window = shownWindow();
        window->openFile(path("a.txt"));
        EditorWidget *editor = editorFor(*window, path("a.txt"));
        QVERIFY(editor);
        moveCursor(editor, 29, 3);
        editor->verticalScrollBar()->setValue(20);
        QCOMPARE(firstVisibleLine(editor), 20);

        command(*window, QStringLiteral("&Close tab"))->trigger();
        QVERIFY(groups(*window).isEmpty());
        command(*window, QStringLiteral("Reopen closed tab"))->trigger();

        editor = editorFor(*window, path("a.txt"));
        QVERIFY(editor);
        QCOMPARE(editor->textCursor().blockNumber(), 29);
        QCOMPARE(editor->textCursor().positionInBlock(), 3);
        QCOMPARE(firstVisibleLine(editor), 20);
    }

    void shortenedFileClamps()
    {
        auto window = shownWindow();
        window->openFile(path("a.txt"));
        EditorWidget *editor = editorFor(*window, path("a.txt"));
        QVERIFY(editor);
        moveCursor(editor, 150, 12);
        command(*window, QStringLiteral("&Close tab"))->trigger();

        writeLines(path("a.txt"), 10); // "line 10 of the file" is 19 characters
        command(*window, QStringLiteral("Reopen closed tab"))->trigger();
        editor = editorFor(*window, path("a.txt"));
        QVERIFY(editor);
        // The last line is the empty one after the final line break.
        QCOMPARE(editor->textCursor().blockNumber(), 10);
        QCOMPARE(editor->textCursor().positionInBlock(), 0);
        QCOMPARE(firstVisibleLine(editor), 0);

        // The same through the session: line 2 is shorter than column 50, the
        // file shorter than the first visible line.
        writeLines(path("b.txt"), 3);
        {
            QSettings settings;
            settings.setValue(QStringLiteral("session/openFiles"), QStringList{path("b.txt")});
            settings.setValue(QStringLiteral("session/currentFile"), path("b.txt"));
            settings.setValue(QStringLiteral("session/places"),
                              QVariantList{QVariantMap{{QStringLiteral("line"), 1},
                                                       {QStringLiteral("column"), 50},
                                                       {QStringLiteral("firstVisibleLine"), 80},
                                                       {QStringLiteral("group"), 0}}});
        }
        MainWindow restored;
        restored.restoreSession();
        showWindow(restored);
        editor = editorFor(restored, path("b.txt"));
        QVERIFY(editor);
        QCOMPARE(editor->textCursor().blockNumber(), 1);
        QCOMPARE(editor->textCursor().positionInBlock(), 18); // "line 2 of the file"
        QCOMPARE(firstVisibleLine(editor), 0);
    }

    void splitRestoredIntoTwoGroups()
    {
        {
            MainWindow window;
            window.restoreSession(); // nothing saved yet; starts the session
            showWindow(window);
            window.openFile(path("a.txt"));
            window.openFile(path("b.txt"));
            command(window, QStringLiteral("Split editor &right"))->trigger(); // b goes right
            QCOMPARE(groups(window).size(), 2);
            moveCursor(editorFor(window, path("b.txt")), 3, 2);
            EditorWidget *a = editorFor(window, path("a.txt"));
            moveCursor(a, 125, 0);
            a->verticalScrollBar()->setValue(120);
            QCOMPARE(firstVisibleLine(a), 120);
            editorFor(window, path("b.txt"))->setFocus();
            QVERIFY(window.close());
        }

        MainWindow window;
        window.restoreSession(); // before the window is shown, as at start
        showWindow(window);
        const QList<QTabWidget *> restored = groups(window);
        QCOMPARE(restored.size(), 2);
        QCOMPARE(tabPaths(restored[0]), QStringList{path("a.txt")});
        QCOMPARE(tabPaths(restored[1]), QStringList{path("b.txt")});
        QCOMPARE(window.activeFilePath(), path("b.txt")); // the current file stays current

        EditorWidget *b = editorFor(window, path("b.txt"));
        QCOMPARE(b->textCursor().blockNumber(), 3); // line 4
        QCOMPARE(b->textCursor().positionInBlock(), 2);
        EditorWidget *a = editorFor(window, path("a.txt"));
        QCOMPARE(a->textCursor().blockNumber(), 125);
        QCOMPARE(firstVisibleLine(a), 120);
    }

    void reopenedTabGoesBackToItsGroup()
    {
        MainWindow window;
        showWindow(window);
        window.openFile(path("a.txt"));
        window.openFile(path("b.txt"));
        command(window, QStringLiteral("Split editor &right"))->trigger();
        moveCursor(editorFor(window, path("b.txt")), 7, 0);
        command(window, QStringLiteral("&Close tab"))->trigger(); // the right group goes too
        QTRY_COMPARE(groups(window).size(), 1);

        command(window, QStringLiteral("Reopen closed tab"))->trigger();
        const QList<QTabWidget *> after = groups(window);
        QCOMPARE(after.size(), 2);
        QCOMPARE(tabPaths(after[1]), QStringList{path("b.txt")});
        QCOMPARE(editorFor(window, path("b.txt"))->textCursor().blockNumber(), 7);
    }

    void oldSessionOpensAsBefore()
    {
        {
            QSettings settings;
            settings.setValue(QStringLiteral("session/openFiles"),
                              QStringList{path("a.txt"), path("b.txt")});
            settings.setValue(QStringLiteral("session/currentFile"), path("a.txt"));
        }
        MainWindow window;
        window.restoreSession();
        showWindow(window);
        const QList<QTabWidget *> restored = groups(window);
        QCOMPARE(restored.size(), 1);
        QCOMPARE(tabPaths(restored[0]), (QStringList{path("a.txt"), path("b.txt")}));
        QCOMPARE(window.activeFilePath(), path("a.txt"));
        for (const char *name : {"a.txt", "b.txt"}) {
            EditorWidget *editor = editorFor(window, path(name));
            QCOMPARE(editor->textCursor().blockNumber(), 0);
            QCOMPARE(editor->textCursor().positionInBlock(), 0);
        }
        QCOMPARE(firstVisibleLine(editorFor(window, path("a.txt"))), 0);
    }

private:
    QString path(const char *name) const
    {
        return m_project.filePath(QLatin1String(name));
    }

    static void showWindow(MainWindow &window)
    {
        window.resize(1000, 700);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
    }

    std::unique_ptr<MainWindow> shownWindow()
    {
        auto window = std::make_unique<MainWindow>();
        showWindow(*window);
        return window;
    }

    QTemporaryDir m_home;
    QTemporaryDir m_project;
};

QTEST_MAIN(TstSessionPlaces)
#include "tst_sessionplaces.moc"
