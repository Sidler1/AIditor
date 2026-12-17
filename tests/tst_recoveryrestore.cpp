// Recovery copies in the main window: written a few seconds after the last key,
// also for untitled tabs; offered with Restore and Discard after a crash; gone
// after a normal close and after a save. A file changed on disk since is named
// and never written.
#include <QtTest>

#include <QApplication>
#include <QDirIterator>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QStatusBar>

#include <cstdio>
#include <memory>

#include "app/MainWindow.h"
#include "editor/EditorWidget.h"
#include "editor/RecoveryStore.h"

namespace {

constexpr int kWait = 10000; // for the copies, written 3 s after the last key

void writeFile(const QString &path, const QByteArray &content)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(content), content.size());
}

QByteArray readFile(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// The copies in the recovery folder, of all windows.
int copies()
{
    int count = 0;
    QDirIterator it(RecoveryStore::defaultDir(), {"*.json"}, QDir::Files,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        ++count;
    }
    return count;
}

QStringList buttonTexts(const QMessageBox *box)
{
    QStringList texts;
    for (const QAbstractButton *button : box->buttons())
        texts << button->text();
    texts.sort();
    return texts;
}

void clickButton(QMessageBox *box, const QString &text)
{
    for (QAbstractButton *button : box->buttons()) {
        if (button->text() == text) {
            button->click();
            return;
        }
    }
    QFAIL(qPrintable("No button " + text));
}

// Calls use with the next modal message box. A failed check must not leave it open.
template <typename Use>
void withDialog(QObject *context, const Use &use)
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

EditorWidget *editorFor(const MainWindow &window, const QString &path)
{
    for (EditorWidget *editor : window.findChildren<EditorWidget *>()) {
        if (editor->filePath() == path)
            return editor;
    }
    return nullptr;
}

// Types a line at the end, as keys.
void type(EditorWidget *editor, const QString &line)
{
    editor->moveCursor(QTextCursor::End);
    QTest::keyClicks(editor, line);
    QTest::keyClick(editor, Qt::Key_Return);
}

// The child: edits the file and an untitled tab, says how long after the last
// key both copies were there, then waits to be killed.
int child(const QString &file)
{
    auto *window = new MainWindow; // never deleted: the process is killed
    window->show();
    window->openFile(file);
    type(editorFor(*window, file), "kept edit");
    window->newFile();
    type(editorFor(*window, QString()), "untitled text");
    QElapsedTimer sinceKey;
    sinceKey.start();

    auto *poll = new QTimer(window);
    QObject::connect(poll, &QTimer::timeout, window, [poll, &sinceKey] {
        if (copies() < 2)
            return;
        poll->stop();
        std::printf("written %lld\n", static_cast<long long>(sinceKey.elapsed()));
        std::fflush(stdout);
    });
    poll->start(10);
    return QApplication::exec();
}

void setNames(const QString &environment)
{
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, environment);
    QCoreApplication::setOrganizationName("AIditorTest");
    QCoreApplication::setApplicationName("tst_recoveryrestore");
}

} // namespace

class TstRecoveryRestore : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        // Neither read nor change the settings, data and copies of the user.
        // The child processes inherit this.
        QVERIFY(m_environment.isValid());
        qputenv("HOME", QFile::encodeName(m_environment.path()));
        qputenv("XDG_CONFIG_HOME", QFile::encodeName(m_environment.filePath("config")));
        qputenv("XDG_DATA_HOME", QFile::encodeName(m_environment.filePath("data")));
        setNames(m_environment.filePath("config"));
        QCOMPARE(RecoveryStore::defaultDir(),
                 m_environment.filePath("data/AIditorTest/tst_recoveryrestore/recovery"));
    }

    void init()
    {
        QSettings().clear();
        QVERIFY(QDir(RecoveryStore::defaultDir()).removeRecursively());
        m_dir = std::make_unique<QTemporaryDir>();
        QVERIFY(m_dir->isValid());
        m_file = QFileInfo(m_dir->path()).canonicalFilePath() + "/notes.txt";
    }

    void killedWindowIsRestored()
    {
        writeFile(m_file, "on disk\n");
        const qint64 delay = crashAfterCopies();
        QVERIFY2(delay >= 2000, qPrintable(QString("copies after %1 ms").arg(delay)));
        QCOMPARE(readFile(m_file), "on disk\n");

        MainWindow window;
        window.show();
        QString text;
        QStringList buttons;
        withDialog(&window, [&](QMessageBox *box) {
            text = box->text();
            buttons = buttonTexts(box);
            // Only the click on Discard loses the text.
            QCOMPARE(box->defaultButton()->text(), "Restore");
            QCOMPARE(box->escapeButton()->text(), "Restore");
            clickButton(box, "Restore");
        });
        window.offerRecovery();
        QCOMPARE(buttons, QStringList({"Discard", "Restore"}));
        const QStringList parts = text.split("\n\n");
        QCOMPARE(parts.size(), 3);
        QCOMPARE(parts[0], "AIditor did not close normally. Unsaved changes were kept for:");
        QStringList names = parts[1].split('\n');
        names.sort();
        QCOMPARE(names, QStringList({m_file, "Untitled-1"}));
        QCOMPARE(parts[2], "Restore opens them as unsaved changes; nothing is saved until you "
                           "save. Discard deletes them.");

        QCOMPARE(window.tabCount(), 2);
        EditorWidget *file = editorFor(window, m_file);
        QVERIFY(file);
        QCOMPARE(file->toPlainText(), "on disk\nkept edit\n");
        QVERIFY(file->document()->isModified());
        EditorWidget *untitled = editorFor(window, QString());
        QVERIFY(untitled);
        QCOMPARE(untitled->toPlainText(), "untitled text\n");
        QVERIFY(untitled->document()->isModified());
        QCOMPARE(readFile(m_file), "on disk\n"); // restoring saves nothing
        QCOMPARE(window.statusBar()->currentMessage(), "Restored 2 unsaved file(s)");

        // The copies are this window's now: no one else offers them, and a crash
        // now would still find them.
        QCOMPARE(copies(), 2);
        QVERIFY(RecoveryStore().list().isEmpty());

        // One undo step back to the file, which is no unsaved change: its copy goes.
        file->undo();
        QCOMPARE(file->toPlainText(), "on disk\n");
        QVERIFY(!file->document()->isModified());
        QTRY_COMPARE(copies(), 1);
    }

    void changedOnDiskIsNamed()
    {
        writeFile(m_file, "on disk\n");
        crashAfterCopies();
        writeFile(m_file, "changed by another program\n");

        MainWindow window;
        window.show();
        QString text;
        withDialog(&window, [&](QMessageBox *box) {
            text = box->text();
            clickButton(box, "Restore");
        });
        window.offerRecovery();
        QVERIFY2(text.contains("\n" + m_file + " (changed on disk since)\n"), qPrintable(text));
        QVERIFY2(text.endsWith("\n\nA file changed on disk since: it stays as it is until you "
                               "save."),
                 qPrintable(text));

        EditorWidget *file = editorFor(window, m_file);
        QVERIFY(file);
        QCOMPARE(file->toPlainText(), "on disk\nkept edit\n");
        QVERIFY(file->document()->isModified());
        QCOMPARE(readFile(m_file), "changed by another program\n");
        QCOMPARE(window.statusBar()->currentMessage(),
                 "Restored 2 unsaved file(s); changed on disk since: notes.txt");
        // Undo shows what is on disk now.
        file->undo();
        QCOMPARE(file->toPlainText(), "changed by another program\n");
    }

    void discardDeletesCopies()
    {
        writeFile(m_file, "on disk\n");
        crashAfterCopies();
        QCOMPARE(copies(), 2);

        MainWindow window;
        window.show();
        bool asked = false;
        withDialog(&window, [&](QMessageBox *box) {
            asked = true;
            clickButton(box, "Discard");
        });
        window.offerRecovery();
        QVERIFY(asked);
        QCOMPARE(window.tabCount(), 0);
        QCOMPARE(copies(), 0);
        QCOMPARE(QDir(RecoveryStore::defaultDir()).entryList(QDir::AllEntries | QDir::NoDotAndDotDot),
                 QStringList());
        QCOMPARE(readFile(m_file), "on disk\n");
    }

    // Copies of a running window are written, and go with a closed tab and a
    // normal close.
    void nothingLeftAfterClose()
    {
        writeFile(m_file, "on disk\n");
        MainWindow window;
        window.show();
        window.openFile(m_file);
        type(editorFor(window, m_file), "edit");
        window.newFile();
        type(editorFor(window, QString()), "untitled");
        QTRY_COMPARE_WITH_TIMEOUT(copies(), 2, kWait);

        // The untitled tab, current: its changes are discarded.
        withDialog(&window, [](QMessageBox *box) { clickButton(box, "Discard"); });
        QVERIFY(QMetaObject::invokeMethod(&window, "closeTab", 1));
        QCOMPARE(window.tabCount(), 1);
        QTRY_COMPARE(copies(), 1);

        withDialog(&window, [](QMessageBox *box) { clickButton(box, "Discard"); });
        QVERIFY(window.close());
        QCOMPARE(copies(), 0);
        QVERIFY(RecoveryStore().list().isEmpty());
        QCOMPARE(readFile(m_file), "on disk\n");
    }

    void nothingLeftAfterSave()
    {
        writeFile(m_file, "on disk\n");
        MainWindow window;
        window.show();
        window.openFile(m_file);
        type(editorFor(window, m_file), "saved");
        QTRY_COMPARE_WITH_TIMEOUT(copies(), 1, kWait);

        bool saved = false;
        QVERIFY(QMetaObject::invokeMethod(&window, "save", Q_RETURN_ARG(bool, saved)));
        QVERIFY(saved);
        QCOMPARE(readFile(m_file), "on disk\nsaved\n");
        QTRY_COMPARE(copies(), 0);
    }

private:
    // Starts a window in another process that edits m_file and an untitled tab,
    // kills it once both copies are written, and returns how long after the last
    // key that was.
    qint64 crashAfterCopies()
    {
        QProcess other;
        other.setProcessChannelMode(QProcess::ForwardedErrorChannel);
        other.start(QCoreApplication::applicationFilePath(), {"--edit-and-wait", m_file});
        [&] { QVERIFY(other.waitForStarted()); }();
        QByteArray line;
        while (!line.endsWith('\n') && other.waitForReadyRead(kWait))
            line += other.readLine();
        other.kill();
        other.waitForFinished();
        [&] { QVERIFY2(line.startsWith("written "), line.constData()); }();
        [&] { QCOMPARE(copies(), 2); }();
        return line.mid(8).trimmed().toLongLong();
    }

    QTemporaryDir m_environment;
    std::unique_ptr<QTemporaryDir> m_dir;
    QString m_file;
};

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    if (argc == 3 && qstrcmp(argv[1], "--edit-and-wait") == 0) {
        setNames(qEnvironmentVariable("XDG_CONFIG_HOME"));
        return child(QString::fromLocal8Bit(argv[2]));
    }
    TstRecoveryRestore test;
    QTEST_SET_MAIN_SOURCE_PATH
    return QTest::qExec(&test, argc, argv);
}

#include "tst_recoveryrestore.moc"
