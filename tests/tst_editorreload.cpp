// Reloading a file from disk: one undo step gives the text before back, the
// cursor stays on its line, large and non-UTF-8 files are loaded anew, and line
// endings, BOM, indent style and colors follow the new text.
#include <QtTest>

#include <QAbstractButton>
#include <QDialogButtonBox>
#include <QMessageBox>
#include <QScrollBar>
#include <QSettings>
#include <QTextBlock>
#include <QTextLayout>

#include <memory>

#include "app/MainWindow.h"
#include "editor/EditorWidget.h"
#include "syntax/SyntaxService.h"

namespace {

void writeFile(const QString &path, const QByteArray &content)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(content), content.size());
}

// Lines "line 1" to "line n".
QByteArray numberedLines(int first, int last)
{
    QByteArray text;
    for (int i = first; i <= last; ++i)
        text += "line " + QByteArray::number(i) + '\n';
    return text;
}

void placeCursor(EditorWidget &editor, int line, int column)
{
    QTextCursor cursor(editor.document()->findBlockByNumber(line));
    cursor.setPosition(cursor.position() + column);
    editor.setTextCursor(cursor);
}

// The colored parts of a line as "color text".
QStringList colored(const EditorWidget &editor, int line)
{
    const QTextBlock block = editor.document()->findBlockByNumber(line);
    QStringList result;
    for (const QTextLayout::FormatRange &range : block.layout()->formats()) {
        if (range.format.hasProperty(QTextFormat::ForegroundBrush))
            result += range.format.foreground().color().name() + u' ' +
                      block.text().mid(range.start, range.length);
    }
    return result;
}

bool isParsed(const EditorWidget &editor)
{
    const auto *syntax = editor.findChild<SyntaxService *>();
    return !syntax || !syntax->isPending();
}

void clickButton(const QWidget *dialog, const QString &text)
{
    for (QAbstractButton *button : dialog->findChild<QDialogButtonBox *>()->buttons()) {
        if (button->text() == text) {
            button->click();
            return;
        }
    }
    QFAIL(qPrintable(QStringLiteral("No button ") + text));
}

// Calls use with the next modal message box. A failed check in use must not
// leave it open.
template <typename Use>
void withMessageBox(QObject *context, const Use &use)
{
    auto *timer = new QTimer(context);
    QObject::connect(timer, &QTimer::timeout, context, [timer, use] {
        auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
        if (!box)
            return;
        timer->stop();
        timer->deleteLater();
        use(box);
        if (box->isVisible())
            box->reject();
    });
    timer->start(5);
}

} // namespace

class TstEditorReload : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        // Neither read nor change the settings and plugins of the user.
        QVERIFY(m_environment.isValid());
        qputenv("XDG_CONFIG_HOME", QFile::encodeName(m_environment.path()));
        qputenv("XDG_DATA_HOME", QFile::encodeName(m_environment.path()));
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_environment.path());
        QCoreApplication::setOrganizationName(QStringLiteral("AIditorTest"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_editorreload"));
        QPalette dark;
        dark.setColor(QPalette::Base, Qt::black);
        QGuiApplication::setPalette(dark);
    }

    void init()
    {
        QSettings().clear();
        m_files = std::make_unique<QTemporaryDir>();
        QVERIFY(m_files->isValid());
    }

    void undoAfterReloadGivesOldText()
    {
        const QString path = m_files->filePath("notes.txt");
        writeFile(path, "one\ntwo\nthree\n");
        EditorWidget editor;
        QVERIFY(editor.loadFile(path));
        QVERIFY(!editor.document()->isUndoAvailable());

        writeFile(path, "one\n2\nthree\nfour\n");
        editor.reloadFromDisk();
        QCOMPARE(editor.exactText(), "one\n2\nthree\nfour\n");
        QVERIFY(!editor.document()->isModified());

        // One step back to the old text, which is now an unsaved change.
        QVERIFY(editor.document()->isUndoAvailable());
        editor.undo();
        QCOMPARE(editor.exactText(), "one\ntwo\nthree\n");
        QVERIFY(editor.document()->isModified());
        QVERIFY(!editor.document()->isUndoAvailable());

        editor.redo();
        QCOMPARE(editor.exactText(), "one\n2\nthree\nfour\n");
        QVERIFY(!editor.document()->isModified());
    }

    // A clean file changed by another program reloads by itself.
    void changeOnDiskCanBeUndone()
    {
        const QString path = m_files->filePath("notes.txt");
        writeFile(path, "before\n");
        EditorWidget editor;
        QVERIFY(editor.loadFile(path));
        writeFile(path, "after\n");
        QTRY_COMPARE(editor.exactText(), "after\n");
        QVERIFY(!editor.document()->isModified());
        editor.undo();
        QCOMPARE(editor.exactText(), "before\n");
        QVERIFY(editor.document()->isModified());
    }

    void undoAfterConflictReloadGivesEditsBack()
    {
        const QString path = m_files->filePath("notes.txt");
        writeFile(path, "line 1\nline 2\n");
        MainWindow window;
        window.show();
        window.openFile(path);
        auto *editor = window.findChild<EditorWidget *>();
        QVERIFY(editor);
        QTextCursor cursor(editor->document());
        cursor.movePosition(QTextCursor::End);
        cursor.insertText("my edit\n");
        QVERIFY(editor->document()->isModified());

        bool asked = false;
        QString question;
        withMessageBox(&window, [&](QMessageBox *box) {
            asked = true;
            question = box->text();
            clickButton(box, "Reload");
        });
        writeFile(path, "line 1\nline 2 changed\n");
        QTRY_VERIFY(asked);
        // The question promises what undo below shows: the edits come back.
        QVERIFY2(question.endsWith("Reload from disk? Undo brings your edits back."),
                 qPrintable(question));
        QVERIFY2(!question.contains("lose"), qPrintable(question));
        QTRY_COMPARE(editor->exactText(), "line 1\nline 2 changed\n");
        QVERIFY(!editor->document()->isModified());

        editor->undo();
        QCOMPARE(editor->exactText(), "line 1\nline 2\nmy edit\n");
        QVERIFY(editor->document()->isModified());
        editor->undo();
        QCOMPARE(editor->exactText(), "line 1\nline 2\n");
    }

    void cursorStaysOnItsLine()
    {
        const QString path = m_files->filePath("lines.txt");
        writeFile(path, numberedLines(1, 30));
        EditorWidget editor;
        editor.resize(400, 200);
        editor.show();
        QVERIFY(QTest::qWaitForWindowExposed(&editor));
        QVERIFY(editor.loadFile(path));
        editor.verticalScrollBar()->setValue(10);
        placeCursor(editor, 19, 3); // "lin|e 20"
        const int top = editor.cursorRect().top();

        // Two lines more above it, and one of them changed.
        QByteArray content = "new a\nnew b\n" + numberedLines(1, 30);
        content.replace("line 5\n", "line five\n");
        writeFile(path, content);
        editor.reloadFromDisk();
        QCOMPARE(editor.textCursor().block().text(), "line 20");
        QCOMPARE(editor.textCursor().blockNumber(), 21);
        QCOMPARE(editor.textCursor().positionInBlock(), 3);
        QCOMPARE(editor.cursorRect().top(), top); // the view moved with it

        // Four lines fewer above it.
        writeFile(path, numberedLines(3, 30));
        editor.reloadFromDisk();
        QCOMPARE(editor.textCursor().block().text(), "line 20");
        QCOMPARE(editor.textCursor().blockNumber(), 17);
        QCOMPARE(editor.textCursor().positionInBlock(), 3);
        QCOMPARE(editor.cursorRect().top(), top);

        // A line changed below it.
        writeFile(path, numberedLines(3, 30).replace("line 25\n", "line 25 changed\n"));
        editor.reloadFromDisk();
        QCOMPARE(editor.textCursor().block().text(), "line 20");
        QCOMPARE(editor.textCursor().blockNumber(), 17);
        QCOMPARE(editor.textCursor().positionInBlock(), 3);
        QCOMPARE(editor.cursorRect().top(), top);
    }

    // Large-file mode loads the text anew: no undo step holds a copy of it.
    void largeFileLoadsAnew()
    {
        const QByteArray longLine = QByteArray(100001, 'x') + '\n';
        const QString path = m_files->filePath("min.js");
        writeFile(path, "small\n");
        EditorWidget editor;
        QVERIFY(editor.loadFile(path));
        QVERIFY(!editor.isLargeFileMode());

        writeFile(path, "first\n" + longLine);
        editor.reloadFromDisk();
        QVERIFY(editor.isLargeFileMode());
        QCOMPARE(editor.exactText(), QString::fromLatin1("first\n" + longLine));
        QVERIFY(!editor.document()->isUndoAvailable());
        QVERIFY(!editor.document()->isModified());

        placeCursor(editor, 0, 3);
        writeFile(path, "second\n" + longLine);
        editor.reloadFromDisk();
        QVERIFY(editor.isLargeFileMode());
        QCOMPARE(editor.exactText(), QString::fromLatin1("second\n" + longLine));
        QVERIFY(!editor.document()->isUndoAvailable());
        QCOMPARE(editor.textCursor().position(), 3);
    }

    // Text that is not valid UTF-8 is loaded anew and read-only; leaving it
    // also loads anew, so undo never brings the replacement characters back.
    void invalidUtf8LoadsAnew()
    {
        const QString path = m_files->filePath("data.txt");
        writeFile(path, "valid\n");
        EditorWidget editor;
        QVERIFY(editor.loadFile(path));

        writeFile(path, "bad \xff\n");
        editor.reloadFromDisk();
        QVERIFY(editor.hasDecodeError());
        QVERIFY(editor.isReadOnly());
        QCOMPARE(editor.exactText(), QStringLiteral(u"bad �\n"));
        QVERIFY(!editor.document()->isUndoAvailable());

        writeFile(path, "valid again\n");
        editor.reloadFromDisk();
        QVERIFY(!editor.hasDecodeError());
        QVERIFY(!editor.isReadOnly());
        QCOMPARE(editor.exactText(), "valid again\n");
        QVERIFY(!editor.document()->isUndoAvailable());
        QVERIFY(!editor.document()->isModified());
    }

    void lineEndingsBomAndIndentFollow()
    {
        const QString path = m_files->filePath("notes.txt");
        writeFile(path, "a\n  b\n");
        EditorWidget editor;
        QVERIFY(editor.loadFile(path));
        QVERIFY(!editor.crlfLineEndings());
        QVERIFY(!editor.utf8Bom());
        QVERIFY(editor.indentsWithSpaces());
        QSignalSpy lineEnding(&editor, &EditorWidget::lineEndingChanged);
        QSignalSpy encoding(&editor, &EditorWidget::encodingChanged);
        QSignalSpy indent(&editor, &EditorWidget::indentStyleChanged);

        writeFile(path, "\xEF\xBB\xBF" "a\r\n\tb\r\n");
        editor.reloadFromDisk();
        QCOMPARE(editor.exactText(), "a\n\tb\n");
        QVERIFY(editor.crlfLineEndings());
        QVERIFY(editor.utf8Bom());
        QVERIFY(!editor.indentsWithSpaces());
        QCOMPARE(lineEnding.size(), 1);
        QCOMPARE(encoding.size(), 1);
        QCOMPARE(indent.size(), 1);
        QVERIFY(editor.document()->isUndoAvailable());
    }

    void colorsFollow()
    {
        const QString path = m_files->filePath("script.py");
        writeFile(path, "x = 1\n");
        EditorWidget editor;
        QVERIFY(editor.loadFile(path));
        QTRY_VERIFY(isParsed(editor));

        const QByteArray changed = "x = 1\ndef f():\n    return 'a'  # done\n";
        writeFile(path, changed);
        editor.reloadFromDisk();
        QTRY_VERIFY(isParsed(editor));
        const QStringList second = colored(editor, 1);
        const QStringList third = colored(editor, 2);
        QVERIFY2(second.contains("#ff79c6 def"), qPrintable(second.join(", ")));
        QVERIFY2(third.contains("#f1fa8c 'a'"), qPrintable(third.join(", ")));
        QVERIFY2(third.contains("#6272a4 # done"), qPrintable(third.join(", ")));

        // The same colors as for the file opened anew.
        EditorWidget fresh;
        QVERIFY(fresh.loadFile(path));
        QTRY_VERIFY(isParsed(fresh));
        for (int line = 0; line < 3; ++line)
            QCOMPARE(colored(editor, line), colored(fresh, line));
    }

private:
    QTemporaryDir m_environment;
    std::unique_ptr<QTemporaryDir> m_files;
};

QTEST_MAIN(TstEditorReload)
#include "tst_editorreload.moc"
