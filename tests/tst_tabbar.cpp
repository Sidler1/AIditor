// Editor tabs: the whole name up to about 200 px, longer names elided in the
// middle, tabs that never shrink (the strip scrolls), the active tab always in
// view, scroll arrows that can be hit, and the full path in the tooltip.
#include <QtTest>

#include <QAction>
#include <QSettings>
#include <QStyleOptionTab>
#include <QTabBar>
#include <QTabWidget>
#include <QToolButton>

#include <memory>

#include "app/MainWindow.h"
#include "editor/EditorWidget.h"

namespace {

const QStringList kNames = {
    QStringLiteral("app.cpp"),   QStringLiteral("README.md"), QStringLiteral("conf.yaml"),
    QStringLiteral("index.html"), QStringLiteral("notes.txt"), QStringLiteral("data.json"),
};
// More than fit next to each other at 760 px.
const QStringList kMoreNames = {
    QStringLiteral("style.css"), QStringLiteral("Makefile"), QStringLiteral("todo.md"),
    QStringLiteral("build.gradle"),
};
const QString kLongName =
    QStringLiteral("a_rather_long_component_name_for_the_session_controller.cpp");

// QTabBar::initStyleOption is protected; it gives the text the tab paints.
struct TabBarAccess : QTabBar {
    using QTabBar::initStyleOption;
};

QString paintedText(const QTabBar *bar, int index)
{
    QStyleOptionTab option;
    (bar->*(&TabBarAccess::initStyleOption))(&option, index);
    return option.text;
}

QList<QToolButton *> scrollButtons(const QTabBar *bar)
{
    QList<QToolButton *> buttons;
    for (QToolButton *button : bar->findChildren<QToolButton *>()) {
        if (button->objectName().startsWith(QLatin1String("Scroll")))
            buttons << button;
    }
    return buttons;
}

// The tab is inside the bar and not under a scroll arrow.
bool tabInView(const QTabBar *bar, int index)
{
    const QRect tab = bar->tabRect(index);
    if (!bar->rect().contains(tab))
        return false;
    for (const QToolButton *button : scrollButtons(bar)) {
        if (button->isVisible() && button->geometry().intersects(tab))
            return false;
    }
    return true;
}

QAction *command(const MainWindow &window, const QString &text)
{
    for (QAction *action : window.menuCommands()) {
        if (action->text() == text)
            return action;
    }
    return nullptr;
}

} // namespace

class TstTabBar : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QVERIFY(m_settings.isValid());
        qputenv("XDG_CONFIG_HOME", QFile::encodeName(m_settings.path()));
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_settings.path());
        QCoreApplication::setOrganizationName(QStringLiteral("AIditorTest"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_tabbar"));
        QFile theme(AIDITOR_THEME);
        QVERIFY(theme.open(QIODevice::ReadOnly));
        qApp->setStyleSheet(QString::fromUtf8(theme.readAll()));
        QSettings settings; // start no real language server
        for (const char *language : {"c", "cpp", "python"})
            settings.setValue(QStringLiteral("lsp/%1/enabled").arg(QLatin1String(language)), false);
        for (const QString &name : kNames + kMoreNames + QStringList{kLongName}) {
            QFile file(m_project.filePath(name));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("x\n");
        }
    }

    void init()
    {
        QSettings().remove(QStringLiteral("session"));
    }

    void shortNamesAreWhole()
    {
        auto window = openWindow(1200, 800, kNames);
        const QTabBar *bar = editorTabBar(*window);
        QCOMPARE(bar->count(), kNames.size());
        for (int i = 0; i < bar->count(); ++i) {
            QCOMPARE(bar->tabText(i), kNames[i]);
            QCOMPARE(paintedText(bar, i), kNames[i]);
            QCOMPARE(bar->tabToolTip(i), QDir::toNativeSeparators(m_project.filePath(kNames[i])));
        }
    }

    void longNameKeepsItsEnding()
    {
        auto window = openWindow(1200, 800, {kLongName});
        const QTabBar *bar = editorTabBar(*window);
        QCOMPARE(bar->tabText(0), kLongName);
        QVERIFY2(bar->tabRect(0).width() <= 210, qPrintable(QString::number(bar->tabRect(0).width())));
        const QString painted = paintedText(bar, 0);
        QVERIFY2(painted.contains(QChar(0x2026)), qPrintable(painted)); // elided
        QVERIFY2(painted.endsWith(QLatin1String("roller.cpp")), qPrintable(painted));
        QVERIFY2(painted.startsWith(QLatin1String("a_rather")), qPrintable(painted));
        QCOMPARE(bar->tabToolTip(0), QDir::toNativeSeparators(m_project.filePath(kLongName)));
    }

    void untitledTabHasItsNameAsTooltip()
    {
        auto window = openWindow(1200, 800, {});
        window->newFile();
        const QTabBar *bar = editorTabBar(*window);
        QCOMPARE(bar->count(), 1);
        QVERIFY(!bar->tabText(0).isEmpty());
        QCOMPARE(bar->tabToolTip(0), bar->tabText(0));
    }

    void activeTabStaysInViewWhenNarrow()
    {
        // Panels hidden: at 760 px with both open the editor is narrower than one tab.
        const QStringList names = kNames + kMoreNames;
        auto window = openWindow(760, 520, names, false);
        QTabBar *bar = editorTabBar(*window);
        auto *group = qobject_cast<QTabWidget *>(bar->parentWidget());
        QVERIFY(group);

        // The tabs do not fit: they keep their names and the strip scrolls.
        const QList<QToolButton *> arrows = scrollButtons(bar);
        QCOMPARE(arrows.size(), 2);
        for (const QToolButton *arrow : arrows) {
            QTRY_VERIFY(arrow->isVisible());
            QVERIFY2(arrow->width() >= 20, qPrintable(QString::number(arrow->width())));
        }
        for (int i = 0; i < bar->count(); ++i)
            QCOMPARE(paintedText(bar, i), names[i]);

        // Opened last, so selected: in view.
        const int last = names.size() - 1;
        QCOMPARE(group->currentIndex(), last);
        QTRY_VERIFY(tabInView(bar, last));

        group->setCurrentIndex(0);
        QTRY_VERIFY(tabInView(bar, 0));
        QVERIFY(!tabInView(bar, last));
        group->setCurrentIndex(last);
        QTRY_VERIFY(tabInView(bar, last));
        QVERIFY(!tabInView(bar, 0));

        // Reopened after closing: last and selected, in view.
        command(*window, QStringLiteral("&Close tab"))->trigger();
        QCOMPARE(bar->count(), last);
        group->setCurrentIndex(0);
        QTRY_VERIFY(tabInView(bar, 0));
        command(*window, QStringLiteral("Reopen closed tab"))->trigger();
        QCOMPARE(bar->count(), names.size());
        QCOMPARE(group->currentIndex(), last);
        QCOMPARE(bar->tabText(last), names.last());
        QTRY_VERIFY(tabInView(bar, last));

        // An open file selected again, as from the palette or the Explorer.
        window->openFile(m_project.filePath(names[1]));
        QCOMPARE(group->currentIndex(), 1);
        QTRY_VERIFY(tabInView(bar, 1));
        window->openFile(m_project.filePath(names[last - 1]));
        QCOMPARE(group->currentIndex(), last - 1);
        QTRY_VERIFY(tabInView(bar, last - 1));
    }

    void restoredActiveTabIsInView()
    {
        const QStringList names = kNames + kMoreNames;
        QStringList files;
        for (const QString &name : names)
            files << m_project.filePath(name);
        {
            QSettings settings;
            settings.setValue(QStringLiteral("session/openFiles"), files);
            settings.setValue(QStringLiteral("session/currentFile"), files.last());
        }
        MainWindow window;
        window.restoreSession(); // before the window is shown, as at start
        window.resize(760, 520);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QTabBar *bar = editorTabBar(window);
        QCOMPARE(bar->count(), names.size());
        QCOMPARE(bar->currentIndex(), names.size() - 1);
        QTRY_VERIFY(tabInView(bar, bar->currentIndex()));
        QVERIFY(!tabInView(bar, 0));
    }

private:
    std::unique_ptr<MainWindow> openWindow(int width, int height, const QStringList &names,
                                           bool panels = true)
    {
        auto window = std::make_unique<MainWindow>();
        if (panels) // Explorer and Assistant
            window->showAllPanels(m_project.path());
        window->resize(width, height);
        window->show();
        [&] { QVERIFY(QTest::qWaitForWindowExposed(window.get())); }();
        [&] { QCOMPARE(window->width(), width); }();
        for (const QString &name : names)
            window->openFile(m_project.filePath(name));
        return window;
    }

    // The tab bar of the group that holds the editors.
    static QTabBar *editorTabBar(const MainWindow &window)
    {
        for (QTabWidget *group : window.findChildren<QTabWidget *>()) {
            if (group->count() > 0 && qobject_cast<EditorWidget *>(group->widget(0)))
                return group->tabBar();
        }
        return nullptr;
    }

    QTemporaryDir m_settings;
    QTemporaryDir m_project;
};

QTEST_MAIN(TstTabBar)
#include "tst_tabbar.moc"
