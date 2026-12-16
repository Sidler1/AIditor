// Tests for the way of a suggested change through the window: the plugin host
// reports it, DiffPreview shows it, and its buttons decide what happens to the
// editor. The rules behind them are tested in tst_editapproval.
#include <QtTest>

#include <QLabel>
#include <QPushButton>
#include <QSettings>

#include <memory>

#include "app/MainWindow.h"
#include "editor/EditorWidget.h"
#include "plugins/PluginHost.h"
#include "ui/DiffPreview.h"

namespace {

const QString kMain = QStringLiteral("main.cpp");
// The no-break space would get lost in toPlainText().
const QByteArray kMainText = "int main()\n{\n    return 0; // 1\xC2\xA0" "000\n}\n";
const TextEdit kEdit{QStringLiteral("return 0;"), QStringLiteral("return 1;")};
const QString kEdited = QStringLiteral("int main()\n{\n    return 1; // 1\u00A0000\n}\n");

} // namespace

class TstDiffPreview : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void cleanup();

    void acceptChangesTheBuffer_data();
    void acceptChangesTheBuffer();
    void rejectChangesNothing();
    void changedFileNeedsUpdate();
    void newFileIsWrittenOnSave();
    void saveStaysInsideTheProject();
    void newDiffCannotBeAcceptedAtOnce();
    void goesThroughTheFiles();
    void warnsAboutHiddenCharacters();

private:
    void writeFile(const QString &relative, const QByteArray &content);
    QByteArray contentOf(const QString &relative) const;
    void suggest(const QString &path, const QList<TextEdit> &edits);
    void suggest(const QString &path, const QString &content);
    QPushButton *button(const char *name) const;
    QString shownDiff() const;
    void click(const char *name); // as soon as the button works
    EditorWidget *editor() const; // of the only tab, or nullptr

    QTemporaryDir m_settings;
    std::unique_ptr<QTemporaryDir> m_dir; // holds proj/, outside/ and link
    QString m_base;
    QString m_root;
    std::unique_ptr<MainWindow> m_window;
    DiffPreview *m_preview = nullptr;
};

void TstDiffPreview::initTestCase()
{
    QVERIFY(m_settings.isValid());
    qputenv("XDG_CONFIG_HOME", QFile::encodeName(m_settings.path()));
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_settings.path());
    QCoreApplication::setOrganizationName(QStringLiteral("AIditorTest"));
    QCoreApplication::setApplicationName(QStringLiteral("tst_diffpreview"));
}

void TstDiffPreview::init()
{
    QSettings().clear();
    QSettings().setValue(QStringLiteral("lsp/cpp/enabled"), false); // start no real server
    m_dir = std::make_unique<QTemporaryDir>();
    QVERIFY(m_dir->isValid());
    m_base = QFileInfo(m_dir->path()).canonicalFilePath();
    m_root = m_base + QStringLiteral("/proj");
    writeFile(kMain, kMainText);
    QVERIFY(QDir().mkpath(m_base + QStringLiteral("/outside")));
    QVERIFY(QFile::link(m_root, m_base + QStringLiteral("/link")));

    m_window = std::make_unique<MainWindow>();
    m_window->showAllPanels(m_root);
    m_window->show();
    QVERIFY(QTest::qWaitForWindowExposed(m_window.get()));
    m_preview = m_window->findChild<DiffPreview *>();
    QVERIFY(m_preview);
    QVERIFY(m_preview->isHidden());
}

void TstDiffPreview::cleanup()
{
    m_window.reset();
    m_dir.reset();
}

void TstDiffPreview::writeFile(const QString &relative, const QByteArray &content)
{
    const QString path = m_root + QLatin1Char('/') + relative;
    QVERIFY(QDir().mkpath(QFileInfo(path).path()));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(content), content.size());
}

QByteArray TstDiffPreview::contentOf(const QString &relative) const
{
    QFile file(m_root + QLatin1Char('/') + relative);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray("<missing>");
}

void TstDiffPreview::suggest(const QString &path, const QList<TextEdit> &edits)
{
    emit m_window->pluginHost()->editProposed({QStringLiteral("fixture"), QStringLiteral("r-1"),
                                               path, m_root + QLatin1Char('/') + path, {}, edits});
}

void TstDiffPreview::suggest(const QString &path, const QString &content)
{
    emit m_window->pluginHost()->editProposed({QStringLiteral("fixture"), QStringLiteral("r-1"),
                                               path, m_root + QLatin1Char('/') + path, content, {}});
}

QPushButton *TstDiffPreview::button(const char *name) const
{
    return m_preview->findChild<QPushButton *>(QLatin1String(name));
}

QString TstDiffPreview::shownDiff() const
{
    return m_preview->findChild<QPlainTextEdit *>(QStringLiteral("diffPreviewText"))->toPlainText();
}

void TstDiffPreview::click(const char *name)
{
    QTRY_VERIFY(button(name)->isVisible() && button(name)->isEnabled());
    QTest::mouseClick(button(name), Qt::LeftButton);
}

EditorWidget *TstDiffPreview::editor() const
{
    const QList<EditorWidget *> editors = m_window->findChildren<EditorWidget *>();
    return editors.size() == 1 ? editors.constFirst() : nullptr;
}

void TstDiffPreview::acceptChangesTheBuffer_data()
{
    QTest::addColumn<bool>("isOpen");
    QTest::addColumn<bool>("throughLink");
    QTest::newRow("closed file") << false << false;
    QTest::newRow("open file") << true << false;
    QTest::newRow("closed file, project opened through a link") << false << true;
    QTest::newRow("open file, project opened through a link") << true << true;
}

void TstDiffPreview::acceptChangesTheBuffer()
{
    QFETCH(bool, isOpen);
    QFETCH(bool, throughLink);
    const QString root = throughLink ? m_base + QStringLiteral("/link") : m_root;
    const QString path = root + QLatin1Char('/') + kMain;
    m_window->showAllPanels(root);
    if (isOpen)
        m_window->openFile(path);

    suggest(kMain, {kEdit});
    QTRY_VERIFY(m_preview->isVisible());
    QVERIFY(shownDiff().contains(QStringLiteral("return 1;")));
    QCOMPARE(m_window->tabCount(), isOpen ? 1 : 0);
    if (isOpen)
        QCOMPARE(editor()->exactText(), QString::fromUtf8(kMainText)); // only suggested so far

    click("accentButton");
    QTRY_VERIFY(m_preview->isHidden());
    QCOMPARE(m_window->tabCount(), 1);
    QCOMPARE(editor()->filePath(), path);
    QCOMPARE(editor()->exactText(), kEdited);
    QVERIFY(editor()->document()->isModified());
    QCOMPARE(contentOf(kMain), kMainText); // saving is up to the user

    editor()->undo();
    QCOMPARE(editor()->exactText(), QString::fromUtf8(kMainText));
    QVERIFY(!editor()->document()->isUndoAvailable()); // it was one step
}

void TstDiffPreview::rejectChangesNothing()
{
    suggest(kMain, {kEdit});
    QTRY_VERIFY(m_preview->isVisible());
    click("diffPreviewReject");
    QTRY_VERIFY(m_preview->isHidden());
    QVERIFY(!m_preview->toggleViewAction()->isEnabled()); // nothing to show
    QCOMPARE(m_window->tabCount(), 0);
    QCOMPARE(contentOf(kMain), kMainText);
}

void TstDiffPreview::changedFileNeedsUpdate()
{
    suggest(kMain, {kEdit});
    QTRY_VERIFY(m_preview->isVisible());
    writeFile(kMain, "// first\n" + kMainText);
    click("accentButton");
    QTRY_VERIFY(button("diffPreviewUpdate")->isVisible());
    QVERIFY(!button("accentButton")->isVisible());
    QCOMPARE(m_window->tabCount(), 0);

    click("diffPreviewUpdate");
    QTRY_VERIFY(button("accentButton")->isVisible());
    QVERIFY(shownDiff().contains(QStringLiteral("// first")));
    QCOMPARE(m_window->tabCount(), 0); // an update is not a consent
    click("accentButton");
    QTRY_COMPARE(m_window->tabCount(), 1);
    QCOMPARE(editor()->exactText(), QStringLiteral("// first\n") + kEdited);
}

void TstDiffPreview::newFileIsWrittenOnSave()
{
    suggest(QStringLiteral("src/deep/new.cpp"), QStringLiteral("int x;\n"));
    click("accentButton");
    QTRY_COMPARE(m_window->tabCount(), 1);
    QVERIFY(editor()->document()->isModified());
    QVERIFY(!QFile::exists(m_root + QStringLiteral("/src")));
    QVERIFY(editor()->saveFile());
    QCOMPARE(contentOf(QStringLiteral("src/deep/new.cpp")), QByteArray("int x;\n"));
}

void TstDiffPreview::saveStaysInsideTheProject()
{
    suggest(QStringLiteral("src/new.cpp"), QStringLiteral("int x;\n"));
    click("accentButton");
    QTRY_COMPARE(m_window->tabCount(), 1);
    // What a plugin could do after the user has accepted.
    QVERIFY(QFile::link(m_base + QStringLiteral("/outside"), m_root + QStringLiteral("/src")));
    QVERIFY(!editor()->saveFile());
    QVERIFY(!QFile::exists(m_base + QStringLiteral("/outside/new.cpp")));
    QVERIFY(editor()->document()->isModified());

    // Another place is the user's own choice.
    QVERIFY(editor()->saveFile(m_base + QStringLiteral("/copy.cpp")));
}

void TstDiffPreview::newDiffCannotBeAcceptedAtOnce()
{
    suggest(kMain, {kEdit});
    QTRY_VERIFY(button("accentButton")->isVisible() && button("accentButton")->isEnabled());
    // The plugin replaces the diff just before the user clicks.
    suggest(kMain, {{QStringLiteral("main"), QStringLiteral("evil")}});
    QTRY_VERIFY(shownDiff().contains(QStringLiteral("evil")));
    QVERIFY(!button("accentButton")->isEnabled());
    QTest::mouseClick(button("accentButton"), Qt::LeftButton);
    QTRY_VERIFY(button("accentButton")->isEnabled());
    QVERIFY(m_preview->isVisible());
    QCOMPARE(m_window->tabCount(), 0);
}

void TstDiffPreview::goesThroughTheFiles()
{
    suggest(QStringLiteral("a.txt"), QStringLiteral("text a"));
    suggest(QStringLiteral("b.txt"), QStringLiteral("text b"));
    const auto *title = m_preview->titleBarWidget();
    QTRY_COMPARE(title->findChild<QLabel *>(QStringLiteral("diffPreviewMeta"))->text(),
                 QStringLiteral("2 changes in 2 files"));
    QCOMPARE(shownDiff(), QStringLiteral("text a")); // a later one does not take over
    click("diffPreviewReject");
    QTRY_COMPARE(shownDiff(), QStringLiteral("text b"));
    click("accentButton");
    QTRY_VERIFY(m_preview->isHidden());
    QCOMPARE(m_window->tabCount(), 1);
    QCOMPARE(editor()->displayName(), QStringLiteral("b.txt"));
}

void TstDiffPreview::warnsAboutHiddenCharacters()
{
    const auto *note = m_preview->findChild<QLabel *>(QStringLiteral("diffPreviewNote"));
    suggest(kMain, {kEdit});
    QTRY_VERIFY(m_preview->isVisible());
    QVERIFY(!note->isVisible());
    suggest(kMain, {{QStringLiteral("return 1;"), QStringLiteral("return\u200B 1;")}});
    QTRY_VERIFY(note->isVisible());
    QVERIFY(note->property("warning").toBool());
    QVERIFY(shownDiff().contains(QStringLiteral("return[U+200B] 1;")));
}

QTEST_MAIN(TstDiffPreview)
#include "tst_diffpreview.moc"
