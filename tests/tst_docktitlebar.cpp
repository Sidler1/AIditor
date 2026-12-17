// The title row of a dock: 28 px with its title, and no space at all while it is compact,
// as above the Explorer|Search switcher.
#include <QtTest>

#include <QDockWidget>
#include <QLabel>
#include <QMainWindow>
#include <QSettings>
#include <QTabBar>
#include <QToolButton>

#include "app/DockTitleBar.h"
#include "app/FileTreeDock.h"
#include "app/FindInFilesDock.h"
#include "app/MainWindow.h"

class TstDockTitleBar : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QVERIFY(m_settings.isValid());
        qputenv("XDG_CONFIG_HOME", QFile::encodeName(m_settings.path()));
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_settings.path());
        QCoreApplication::setOrganizationName(QStringLiteral("AIditorTest"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_docktitlebar"));
        QFile theme(AIDITOR_THEME);
        QVERIFY(theme.open(QIODevice::ReadOnly));
        qApp->setStyleSheet(QString::fromUtf8(theme.readAll()));
    }

    void compactTakesNoSpace()
    {
        QMainWindow window;
        auto *dock = new QDockWidget(&window);
        auto *title = new DockTitleBar(dock, QStringLiteral("References"),
                                       QStringLiteral("chevron-down"));
        dock->setTitleBarWidget(title);
        dock->setWidget(new QWidget);
        window.addDockWidget(Qt::BottomDockWidgetArea, dock);
        window.resize(600, 400);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const auto *label = title->findChild<QLabel *>(QStringLiteral("dockTitleLabel"));

        // Both ways and back, as when the Explorer or the Search panel is hidden and shown.
        for (const bool compact : {false, true, false, true}) {
            title->setCompact(compact);
            const int top = compact ? 0 : 28;
            QTRY_COMPARE(dock->widget()->y(), top);
            QCOMPARE(title->height(), top);
            QCOMPARE(label->isVisibleTo(dock) && title->height() > 0, !compact);
        }
        title->setCompact(false);
        QTRY_COMPARE(dock->widget()->y(), 28);
        QCOMPARE(label->text(), "References");
        QVERIFY(title->rect().contains(label->geometry())); // not clipped
    }

    void searchStartsBelowTheSwitcher()
    {
        QSettings().setValue(QStringLiteral("lsp/cpp/enabled"), false); // start no real server
        QTemporaryDir project;
        MainWindow window;
        window.showAllPanels(project.path());
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *explorer = window.findChild<FileTreeDock *>();
        auto *search = window.findChild<FindInFilesDock *>();
        search->show();
        search->raise();

        // Tabbed: the switcher is the only header.
        QTRY_VERIFY(switcher(window));
        QTRY_COMPARE(search->widget()->y(), 0);
        QCOMPARE(search->titleBarWidget()->height(), 0);
        QTRY_COMPARE(search->widget()->mapTo(&window, QPoint()).y(),
                     switcher(window)->geometry().bottom() + 1);

        // Alone: the title row with the hide chevron is back.
        explorer->hide();
        QTRY_COMPARE(search->widget()->y(), 28);
        const auto *hide = search->titleBarWidget()->findChild<QToolButton *>();
        QVERIFY(hide->isVisible());
        QVERIFY(search->titleBarWidget()->rect().contains(hide->geometry())); // not clipped

        explorer->show();
        QTRY_COMPARE(search->widget()->y(), 0);
        QCOMPARE(search->titleBarWidget()->height(), 0);
    }

private:
    QTemporaryDir m_settings;

    // The Explorer|Search tab bar of the window, while it is shown.
    static QTabBar *switcher(const QMainWindow &window)
    {
        const QList<QTabBar *> bars =
            window.findChildren<QTabBar *>(QString(), Qt::FindDirectChildrenOnly);
        for (QTabBar *bar : bars) {
            if (bar->isVisible())
                return bar;
        }
        return nullptr;
    }
};

QTEST_MAIN(TstDockTitleBar)
#include "tst_docktitlebar.moc"
