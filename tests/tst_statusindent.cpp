// The indent item in the status bar of the real window: it shows the style of
// the current editor ("Spaces: 4" / "Tabs"), follows tab changes and the
// editor's indentStyleChanged(), and its menu sets the style for that file.
#include <QtTest>

#include <QMenu>
#include <QSettings>
#include <QTabWidget>
#include <QToolButton>

#include <memory>

#include "app/MainWindow.h"
#include "editor/EditorWidget.h"

namespace {

void writeFile(const QString &path, const QByteArray &content)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(content), content.size());
}

EditorWidget *editorAt(const MainWindow &window, const QString &path)
{
    for (EditorWidget *editor : window.findChildren<EditorWidget *>()) {
        if (editor->filePath() == path)
            return editor;
    }
    return nullptr;
}

QAction *choice(const QToolButton *button, const QString &text)
{
    for (QAction *action : button->menu()->actions()) {
        if (action->text() == text)
            return action;
    }
    return nullptr;
}

QStringList checkedChoices(const QToolButton *button)
{
    QStringList checked;
    for (const QAction *action : button->menu()->actions()) {
        if (action->isChecked())
            checked << action->text();
    }
    return checked;
}

} // namespace

class TstStatusIndent : public QObject {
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
        QCoreApplication::setApplicationName(QStringLiteral("tst_statusindent"));
    }

    void init()
    {
        QSettings().clear(); // tab width 4, indent with spaces on
        m_dir = std::make_unique<QTemporaryDir>();
        QVERIFY(m_dir->isValid());
        m_root = QFileInfo(m_dir->path()).canonicalFilePath();
    }

    void cleanup()
    {
        m_window.reset();
        m_dir.reset();
    }

    void hiddenWithoutAnEditor()
    {
        startWindow();
        QToolButton *button = indentButton();
        QVERIFY(button);
        QVERIFY(!button->isVisible());
    }

    void showsTheStyleOfTheCurrentTab()
    {
        const QString python = m_root + "/app.py";
        const QString makefile = m_root + "/Makefile";
        writeFile(python, "def f():\n    return 1\n");
        writeFile(makefile, "all:\n\techo a\n");
        startWindow();
        QToolButton *button = indentButton();
        QVERIFY(button);

        m_window->openFile(python);
        QVERIFY(button->isVisible());
        QCOMPARE(button->text(), "Spaces: 4");
        QCOMPARE(checkedChoices(button), QStringList{"Spaces: 4"});

        m_window->openFile(makefile);
        QCOMPARE(button->text(), "Tabs");
        QCOMPARE(checkedChoices(button), QStringList{"Tabs"});

        auto *tabs = m_window->findChild<QTabWidget *>();
        QVERIFY(tabs);
        tabs->setCurrentWidget(editorAt(*m_window, python));
        QCOMPARE(button->text(), "Spaces: 4");
        QCOMPARE(checkedChoices(button), QStringList{"Spaces: 4"});
    }

    void clickOpensTheMenuAndItSetsTheStyleOfTheFile()
    {
        const QString notes = m_root + "/notes.txt";
        const QString other = m_root + "/other.txt";
        writeFile(notes, "ab\n");
        writeFile(other, "cd\n");
        startWindow();
        m_window->openFile(other);
        m_window->openFile(notes);
        EditorWidget *editor = editorAt(*m_window, notes);
        QVERIFY(editor);
        QToolButton *button = indentButton();
        QVERIFY(button);
        QCOMPARE(button->text(), "Spaces: 4");

        QTest::mouseClick(button, Qt::LeftButton);
        QTRY_VERIFY(qobject_cast<QMenu *>(QApplication::activePopupWidget()));
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        QStringList offered;
        for (const QAction *action : menu->actions())
            offered << action->text();
        QCOMPARE(offered, QStringList({"Tabs", "Spaces: 2", "Spaces: 4", "Spaces: 8"}));
        QAction *spaces2 = choice(button, "Spaces: 2");
        QVERIFY(spaces2);
        menu->close();
        spaces2->trigger();

        QVERIFY(editor->indentsWithSpaces());
        QCOMPARE(editor->indentWidth(), 2);
        QCOMPARE(button->text(), "Spaces: 2");
        QCOMPARE(checkedChoices(button), QStringList{"Spaces: 2"});
        editor->moveCursor(QTextCursor::Start);
        QTest::keyClick(editor, Qt::Key_Tab);
        QCOMPARE(editor->exactText(), "  ab\n");

        choice(button, "Tabs")->trigger();
        QVERIFY(!editor->indentsWithSpaces());
        QCOMPARE(button->text(), "Tabs");
        QCOMPARE(checkedChoices(button), QStringList{"Tabs"});
        editor->moveCursor(QTextCursor::Start);
        QTest::keyClick(editor, Qt::Key_Tab);
        QCOMPARE(editor->exactText(), "\t  ab\n");

        choice(button, "Spaces: 8")->trigger();
        QCOMPARE(button->text(), "Spaces: 8");
        QCOMPARE(editor->indentWidth(), 8);

        // The choice is for that file only.
        EditorWidget *untouched = editorAt(*m_window, other);
        QVERIFY(untouched);
        QVERIFY(untouched->indentsWithSpaces());
        QCOMPARE(untouched->indentWidth(), 4);
        m_window->findChild<QTabWidget *>()->setCurrentWidget(untouched);
        QCOMPARE(button->text(), "Spaces: 4");
    }

    void followsTheSettingThroughTheSignal()
    {
        const QString notes = m_root + "/notes.txt";
        writeFile(notes, "ab\n"); // no indentation: the setting decides
        startWindow();
        m_window->openFile(notes);
        QToolButton *button = indentButton();
        QVERIFY(button);
        QCOMPARE(button->text(), "Spaces: 4");

        QSettings().setValue("editor/indentWithSpaces", false);
        m_window->applyEditorSettings();
        QCOMPARE(button->text(), "Tabs");

        QSettings().setValue("editor/indentWithSpaces", true);
        QSettings().setValue("editor/tabWidth", 3);
        m_window->applyEditorSettings();
        QCOMPARE(button->text(), "Spaces: 3");
        QCOMPARE(checkedChoices(button), QStringList()); // the menu offers no 3
    }

private:
    QToolButton *indentButton() const
    {
        return m_window->findChild<QToolButton *>(QStringLiteral("statusIndentButton"));
    }

    void startWindow()
    {
        QSettings settings;
        for (const char *language : {"c", "cpp", "python"}) // start no installed server
            settings.setValue(QStringLiteral("lsp/%1/enabled").arg(language), false);
        m_window = std::make_unique<MainWindow>();
        m_window->resize(1000, 700);
        m_window->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_window.get()));
    }

    QTemporaryDir m_environment;
    std::unique_ptr<QTemporaryDir> m_dir;
    QString m_root;
    std::unique_ptr<MainWindow> m_window;
};

QTEST_MAIN(TstStatusIndent)
#include "tst_statusindent.moc"
