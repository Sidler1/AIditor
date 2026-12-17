// A file deleted on disk and created again: the tab notices it, reloads when
// the text was not edited, asks when it was, and watches the file again.
// Save does not write over a file that changed on disk unnoticed.
#include <QtTest>

#include <QFileSystemWatcher>
#include <QSaveFile>
#include <QSettings>

#include <memory>

#include "editor/EditorWidget.h"

namespace {

// The file appears with all of its content at once, never empty.
void writeFile(const QString &path, const QByteArray &content)
{
    QSaveFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(content), content.size());
    QVERIFY(file.commit());
}

QByteArray readFile(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// The watcher of the editor: what it watches is what the tab notices.
const QFileSystemWatcher *watcherOf(const EditorWidget &editor)
{
    return editor.findChild<QFileSystemWatcher *>();
}

bool watchesFile(const EditorWidget &editor, const QString &path)
{
    return watcherOf(editor)->files().contains(path);
}

bool watchesFolder(const EditorWidget &editor, const QString &path)
{
    return watcherOf(editor)->directories().contains(path);
}

void typeAtEnd(EditorWidget &editor, const QString &text)
{
    QTextCursor cursor(editor.document());
    cursor.movePosition(QTextCursor::End);
    cursor.insertText(text);
}

} // namespace

class TstEditorExternal : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        // Neither read nor change the settings of the user.
        QVERIFY(m_environment.isValid());
        qputenv("XDG_CONFIG_HOME", QFile::encodeName(m_environment.path()));
        qputenv("XDG_DATA_HOME", QFile::encodeName(m_environment.path()));
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_environment.path());
        QCoreApplication::setOrganizationName(QStringLiteral("AIditorTest"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_editorexternal"));
    }

    void init()
    {
        QSettings().clear();
        m_files = std::make_unique<QTemporaryDir>();
        QVERIFY(m_files->isValid());
        m_path = m_files->filePath("notes.txt");
        writeFile(m_path, "one\ntwo\n");
    }

    // Deleted: the text stays and counts as unsaved, so closing asks to save,
    // and the folder is watched for the file to come back.
    void deletedKeepsTextAndWatchesFolder()
    {
        EditorWidget editor;
        QVERIFY(editor.loadFile(m_path));
        QSignalSpy removed(&editor, &EditorWidget::fileRemovedFromDisk);
        QVERIFY(QFile::remove(m_path));
        QTRY_COMPARE(removed.size(), 1);
        QVERIFY(editor.isMissingOnDisk());
        QVERIFY(editor.document()->isModified());
        QCOMPARE(editor.exactText(), "one\ntwo\n");
        QVERIFY(watchesFolder(editor, m_files->path()));
        QVERIFY(!watchesFile(editor, m_path));
    }

    void recreatedSameContentUnedited()
    {
        EditorWidget editor;
        QVERIFY(editor.loadFile(m_path));
        QSignalSpy conflict(&editor, &EditorWidget::externalChangeConflict);
        QVERIFY(QFile::remove(m_path));
        QTRY_VERIFY(watchesFolder(editor, m_files->path()));

        writeFile(m_path, "one\ntwo\n");
        QTRY_VERIFY(watchesFile(editor, m_path));
        QVERIFY(!editor.isMissingOnDisk());
        QVERIFY(!editor.document()->isModified());
        QCOMPARE(editor.exactText(), "one\ntwo\n");
        QCOMPARE(conflict.size(), 0);
        QVERIFY(!watchesFolder(editor, m_files->path()));
    }

    void recreatedOtherContentUneditedReloads()
    {
        EditorWidget editor;
        QVERIFY(editor.loadFile(m_path));
        QSignalSpy reloaded(&editor, &EditorWidget::reloadedFromDisk);
        QSignalSpy conflict(&editor, &EditorWidget::externalChangeConflict);
        QVERIFY(QFile::remove(m_path));
        QTRY_VERIFY(watchesFolder(editor, m_files->path()));

        writeFile(m_path, "three\n");
        QTRY_COMPARE(reloaded.size(), 1);
        QCOMPARE(editor.exactText(), "three\n");
        QVERIFY(!editor.document()->isModified());
        QCOMPARE(conflict.size(), 0);
        QVERIFY(watchesFile(editor, m_path));

        // The file watch is back: the next change reloads too.
        writeFile(m_path, "four\n");
        QTRY_COMPARE(reloaded.size(), 2);
        QCOMPARE(editor.exactText(), "four\n");
    }

    // Edits made before the file was deleted are kept: the tab asks.
    void recreatedOtherContentEditedBeforeAsks()
    {
        EditorWidget editor;
        QVERIFY(editor.loadFile(m_path));
        typeAtEnd(editor, "mine\n");
        QSignalSpy reloaded(&editor, &EditorWidget::reloadedFromDisk);
        QSignalSpy conflict(&editor, &EditorWidget::externalChangeConflict);
        QVERIFY(QFile::remove(m_path));
        QTRY_VERIFY(watchesFolder(editor, m_files->path()));

        writeFile(m_path, "three\n");
        QTRY_COMPARE(conflict.size(), 1);
        QCOMPARE(reloaded.size(), 0);
        QCOMPARE(editor.exactText(), "one\ntwo\nmine\n");
        QVERIFY(editor.document()->isModified());
        QVERIFY(watchesFile(editor, m_path));
        QVERIFY(!editor.isMissingOnDisk());
    }

    // Edits made while the file was missing count as edits too.
    void recreatedOtherContentEditedWhileMissingAsks()
    {
        EditorWidget editor;
        QVERIFY(editor.loadFile(m_path));
        QSignalSpy reloaded(&editor, &EditorWidget::reloadedFromDisk);
        QSignalSpy conflict(&editor, &EditorWidget::externalChangeConflict);
        QVERIFY(QFile::remove(m_path));
        QTRY_VERIFY(watchesFolder(editor, m_files->path()));
        typeAtEnd(editor, "mine\n");

        writeFile(m_path, "three\n");
        QTRY_COMPARE(conflict.size(), 1);
        QCOMPARE(reloaded.size(), 0);
        QCOMPARE(editor.exactText(), "one\ntwo\nmine\n");
        QVERIFY(editor.document()->isModified());
        QVERIFY(watchesFile(editor, m_path));
    }

    // The same bytes as before: nothing to ask, the edits stay unsaved.
    void recreatedSameContentEditedKeepsEdits()
    {
        EditorWidget editor;
        QVERIFY(editor.loadFile(m_path));
        QSignalSpy reloaded(&editor, &EditorWidget::reloadedFromDisk);
        QSignalSpy conflict(&editor, &EditorWidget::externalChangeConflict);
        QVERIFY(QFile::remove(m_path));
        QTRY_VERIFY(watchesFolder(editor, m_files->path()));
        typeAtEnd(editor, "mine\n");

        writeFile(m_path, "one\ntwo\n");
        QTRY_VERIFY(watchesFile(editor, m_path));
        QCOMPARE(conflict.size(), 0);
        QCOMPARE(reloaded.size(), 0);
        QCOMPARE(editor.exactText(), "one\ntwo\nmine\n");
        QVERIFY(editor.document()->isModified());
        QVERIFY(!editor.isMissingOnDisk());
    }

    // Typing and undoing it while the file is missing leaves the text unedited.
    void undoneEditsCountAsUnedited()
    {
        EditorWidget editor;
        QVERIFY(editor.loadFile(m_path));
        QSignalSpy reloaded(&editor, &EditorWidget::reloadedFromDisk);
        QVERIFY(QFile::remove(m_path));
        QTRY_VERIFY(watchesFolder(editor, m_files->path()));
        typeAtEnd(editor, "mine\n");
        editor.undo();

        writeFile(m_path, "three\n");
        QTRY_COMPARE(reloaded.size(), 1);
        QCOMPARE(editor.exactText(), "three\n");
        QVERIFY(!editor.document()->isModified());
    }

    // The folder is deleted too: the nearest folder that exists is watched,
    // and the watch follows the folders as they come back.
    void recreatedWithItsFolder()
    {
        const QString folder = m_files->filePath("sub/deeper");
        QVERIFY(QDir().mkpath(folder));
        const QString path = folder + "/notes.txt";
        writeFile(path, "one\n");
        EditorWidget editor;
        QVERIFY(editor.loadFile(path));
        QSignalSpy reloaded(&editor, &EditorWidget::reloadedFromDisk);

        QVERIFY(QDir(m_files->filePath("sub")).removeRecursively());
        QTRY_VERIFY(watchesFolder(editor, m_files->path()));

        QVERIFY(QDir().mkpath(folder));
        QTRY_VERIFY(watchesFolder(editor, folder));
        writeFile(path, "two\n");
        QTRY_COMPARE(reloaded.size(), 1);
        QCOMPARE(editor.exactText(), "two\n");
        QVERIFY(!editor.document()->isModified());
        QVERIFY(watchesFile(editor, path));
        QVERIFY(watcherOf(editor)->directories().isEmpty());
    }

    // Saving while the file is missing writes it again and watches the file.
    void saveWhileMissingWatchesFile()
    {
        EditorWidget editor;
        QVERIFY(editor.loadFile(m_path));
        QVERIFY(QFile::remove(m_path));
        QTRY_VERIFY(editor.isMissingOnDisk());

        QVERIFY(editor.saveFile());
        QVERIFY(!editor.isMissingOnDisk());
        QVERIFY(!editor.document()->isModified());
        QVERIFY(watchesFile(editor, m_path));
        QVERIFY(watcherOf(editor)->directories().isEmpty());

        QSignalSpy reloaded(&editor, &EditorWidget::reloadedFromDisk);
        writeFile(m_path, "three\n");
        QTRY_COMPARE(reloaded.size(), 1);
        QCOMPARE(editor.exactText(), "three\n");
    }

    // Another program wrote the file right before Save, so the tab has not
    // noticed it yet: Save refuses until told to overwrite.
    void saveRefusesChangeNobodyNoticed()
    {
        EditorWidget editor;
        QVERIFY(editor.loadFile(m_path));
        QVERIFY(!editor.diskChangedSinceSync());
        typeAtEnd(editor, "mine\n");
        writeFile(m_path, "theirs\n");

        QVERIFY(editor.diskChangedSinceSync());
        QVERIFY(!editor.saveFile());
        QCOMPARE(readFile(m_path), "theirs\n");
        QCOMPARE(editor.exactText(), "one\ntwo\nmine\n");
        QVERIFY(editor.document()->isModified());

        QVERIFY(editor.saveFile({}, EditorWidget::DiskChange::Overwrite));
        QCOMPARE(readFile(m_path), "one\ntwo\nmine\n");
        QVERIFY(!editor.document()->isModified());
        QVERIFY(!editor.diskChangedSinceSync());
        QVERIFY(editor.saveFile());
    }

    // The file is back after it was deleted, even with the same bytes: Save
    // refuses until told to overwrite.
    void saveRefusesFileBackAfterDeletion()
    {
        EditorWidget editor;
        QVERIFY(editor.loadFile(m_path));
        QVERIFY(QFile::remove(m_path));
        QTRY_VERIFY(editor.isMissingOnDisk());
        QVERIFY(!editor.diskChangedSinceSync());
        writeFile(m_path, "one\ntwo\n");

        QVERIFY(editor.diskChangedSinceSync());
        QVERIFY(!editor.saveFile());
        QVERIFY(editor.saveFile({}, EditorWidget::DiskChange::Overwrite));
        QVERIFY(!editor.isMissingOnDisk());
        QVERIFY(!editor.diskChangedSinceSync());
    }

    // Save to the same path through Save As is checked too; another path is not.
    void saveAsChecksOnlyTheOwnPath()
    {
        EditorWidget editor;
        QVERIFY(editor.loadFile(m_path));
        writeFile(m_path, "theirs\n");
        QVERIFY(!editor.saveFile(m_path));
        QCOMPARE(readFile(m_path), "theirs\n");

        const QString copy = m_files->filePath("copy.txt");
        QVERIFY(editor.saveFile(copy));
        QCOMPARE(readFile(copy), "one\ntwo\n");
        QCOMPARE(readFile(m_path), "theirs\n");
    }

private:
    QTemporaryDir m_environment;
    std::unique_ptr<QTemporaryDir> m_files;
    QString m_path;
};

QTEST_MAIN(TstEditorExternal)
#include "tst_editorexternal.moc"
