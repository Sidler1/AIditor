// The places of back and forward navigation, without a window.
#include <QtTest>

#include "app/NavigationHistory.h"

namespace {

NavigationPlace at(const char *path, int line, int column = 0)
{
    return {QString::fromLatin1(path), line, column};
}

} // namespace

namespace QTest {
template<>
char *toString(const NavigationPlace &place)
{
    return qstrdup(QStringLiteral("%1:%2:%3")
                       .arg(place.path)
                       .arg(place.line)
                       .arg(place.column)
                       .toUtf8()
                       .constData());
}
template<>
char *toString(const std::optional<NavigationPlace> &place)
{
    return place ? toString(*place) : qstrdup("nothing");
}
} // namespace QTest

class TstNavigationHistory : public QObject
{
    Q_OBJECT

private slots:
    void emptyHasNowhereToGo();
    void backAndForwardInOrder();
    void nearJumpReplacesLastPlace();
    void farJumpInSameFileAddsPlace();
    void keepsAtMostFiftyPlaces();
    void newRecordDropsForward();
    void deletedFileIsSkipped();
    void deletedFolderIsSkipped();
    void deletingCurrentPlaceKeepsBothWays();
    void deletingCurrentPlaceKeepsNextForward();
    void deletingFirstCurrentPlaceKeepsForward();
    void recordAfterDeletingCurrentPlaceDropsForward();
    void renamedFileIsFollowed();
    void renamedFolderIsFollowed();
    void positionsFollowEdits();
};

void TstNavigationHistory::emptyHasNowhereToGo()
{
    NavigationHistory history;
    QVERIFY(!history.canGoBack());
    QVERIFY(!history.canGoForward());
    QCOMPARE(history.forward(at("/p/a.cpp", 1)), std::nullopt);
    QCOMPARE(history.back(at("/p/a.cpp", 1)), std::nullopt);
}

void TstNavigationHistory::backAndForwardInOrder()
{
    NavigationHistory history;
    history.record(at("/p/a.cpp", 10, 4));
    history.record(at("/p/b.cpp", 20));
    history.record(at("/p/c.cpp", 30));
    QVERIFY(history.canGoBack());
    QVERIFY(!history.canGoForward());

    QCOMPARE(history.back(at("/p/d.cpp", 40)), at("/p/c.cpp", 30));
    QCOMPARE(history.back(at("/p/c.cpp", 30)), at("/p/b.cpp", 20));
    QCOMPARE(history.back(at("/p/b.cpp", 20)), at("/p/a.cpp", 10, 4));
    QVERIFY(!history.canGoBack());
    QVERIFY(history.canGoForward());
    QCOMPARE(history.back(at("/p/a.cpp", 10, 4)), std::nullopt);

    QCOMPARE(history.forward(at("/p/a.cpp", 10, 4)), at("/p/b.cpp", 20));
    QCOMPARE(history.forward(at("/p/b.cpp", 20)), at("/p/c.cpp", 30));
    // Forward returns to where the user was when going back.
    QCOMPARE(history.forward(at("/p/c.cpp", 30)), at("/p/d.cpp", 40));
    QVERIFY(!history.canGoForward());
    QCOMPARE(history.forward(at("/p/d.cpp", 40)), std::nullopt);
}

void TstNavigationHistory::nearJumpReplacesLastPlace()
{
    NavigationHistory history;
    history.record(at("/p/a.cpp", 3));
    history.record(at("/p/a.cpp", 10));
    history.record(at("/p/a.cpp", 12, 7));

    QCOMPARE(history.back(at("/p/b.cpp", 0)), at("/p/a.cpp", 12, 7));
    QCOMPARE(history.back(at("/p/a.cpp", 12, 7)), at("/p/a.cpp", 3));
    QCOMPARE(history.back(at("/p/a.cpp", 3)), std::nullopt);
}

void TstNavigationHistory::farJumpInSameFileAddsPlace()
{
    NavigationHistory history;
    history.record(at("/p/a.cpp", 10));
    history.record(at("/p/a.cpp", 40));

    QCOMPARE(history.back(at("/p/a.cpp", 90)), at("/p/a.cpp", 40));
    QCOMPARE(history.back(at("/p/a.cpp", 40)), at("/p/a.cpp", 10));
}

void TstNavigationHistory::keepsAtMostFiftyPlaces()
{
    NavigationHistory history;
    for (int i = 0; i < 60; ++i)
        history.record(at("/p/a.cpp", i * 100));

    // 50 places: the one the user is at and 49 to go back to, the oldest at line 1100.
    QList<int> lines;
    NavigationPlace current = at("/p/b.cpp", 0);
    while (const auto place = history.back(current)) {
        lines.append(place->line);
        current = *place;
    }
    QCOMPARE(lines.size(), 49);
    QCOMPARE(lines.first(), 5900);
    QCOMPARE(lines.last(), 1100);
}

void TstNavigationHistory::newRecordDropsForward()
{
    NavigationHistory history;
    history.record(at("/p/a.cpp", 10));
    history.record(at("/p/b.cpp", 20));
    history.record(at("/p/c.cpp", 30));
    QCOMPARE(history.back(at("/p/d.cpp", 40)), at("/p/c.cpp", 30));
    QCOMPARE(history.back(at("/p/c.cpp", 30)), at("/p/b.cpp", 20));
    QVERIFY(history.canGoForward());

    // A jump from b to e.
    history.record(at("/p/b.cpp", 20));
    QVERIFY(!history.canGoForward());
    QCOMPARE(history.forward(at("/p/e.cpp", 50)), std::nullopt);

    QCOMPARE(history.back(at("/p/e.cpp", 50)), at("/p/b.cpp", 20));
    QCOMPARE(history.forward(at("/p/b.cpp", 20)), at("/p/e.cpp", 50));
    QCOMPARE(history.forward(at("/p/e.cpp", 50)), std::nullopt);
    QCOMPARE(history.back(at("/p/e.cpp", 50)), at("/p/b.cpp", 20));
    QCOMPARE(history.back(at("/p/b.cpp", 20)), at("/p/a.cpp", 10));
}

void TstNavigationHistory::deletedFileIsSkipped()
{
    NavigationHistory history;
    history.record(at("/p/a.cpp", 10));
    history.record(at("/p/b.cpp", 20));
    history.record(at("/p/a.cpp", 80));
    history.record(at("/p/b.cpp", 30));

    history.removeFile(QStringLiteral("/p/b.cpp"));

    QCOMPARE(history.back(at("/p/c.cpp", 0)), at("/p/a.cpp", 80));
    QCOMPARE(history.back(at("/p/a.cpp", 80)), at("/p/a.cpp", 10));
    QCOMPARE(history.back(at("/p/a.cpp", 10)), std::nullopt);
}

void TstNavigationHistory::deletedFolderIsSkipped()
{
    NavigationHistory history;
    history.record(at("/p/sub.cpp", 1));
    history.record(at("/p/sub/x.cpp", 2));
    history.record(at("/p/sub/deep/y.cpp", 3));
    history.record(at("/p/subway/z.cpp", 4));

    history.removeFile(QStringLiteral("/p/sub/"));

    QCOMPARE(history.back(at("/p/c.cpp", 0)), at("/p/subway/z.cpp", 4));
    QCOMPARE(history.back(at("/p/subway/z.cpp", 4)), at("/p/sub.cpp", 1));
    QCOMPARE(history.back(at("/p/sub.cpp", 1)), std::nullopt);
}

void TstNavigationHistory::deletingCurrentPlaceKeepsBothWays()
{
    NavigationHistory history;
    history.record(at("/p/a.cpp", 10));
    history.record(at("/p/b.cpp", 20));
    history.record(at("/p/c.cpp", 30));
    QCOMPARE(history.back(at("/p/d.cpp", 40)), at("/p/c.cpp", 30));
    QCOMPARE(history.back(at("/p/c.cpp", 30)), at("/p/b.cpp", 20));

    // The user is in b, which is deleted.
    history.removeFile(QStringLiteral("/p/b.cpp"));
    QVERIFY(history.canGoBack());
    QVERIFY(history.canGoForward());

    QCOMPARE(history.back(at("/p/e.cpp", 0)), at("/p/a.cpp", 10));
    QCOMPARE(history.forward(at("/p/a.cpp", 10)), at("/p/c.cpp", 30));
    QCOMPARE(history.forward(at("/p/c.cpp", 30)), at("/p/d.cpp", 40));
}

void TstNavigationHistory::deletingCurrentPlaceKeepsNextForward()
{
    NavigationHistory history;
    history.record(at("/p/a.cpp", 10));
    history.record(at("/p/b.cpp", 20));
    history.record(at("/p/c.cpp", 30));
    QCOMPARE(history.back(at("/p/d.cpp", 40)), at("/p/c.cpp", 30));
    QCOMPARE(history.back(at("/p/c.cpp", 30)), at("/p/b.cpp", 20));

    // The user is in b, which is deleted, and goes forward first.
    history.removeFile(QStringLiteral("/p/b.cpp"));

    QCOMPARE(history.forward(at("/p/e.cpp", 0)), at("/p/c.cpp", 30));
    QCOMPARE(history.forward(at("/p/c.cpp", 30)), at("/p/d.cpp", 40));
    QCOMPARE(history.back(at("/p/d.cpp", 40)), at("/p/c.cpp", 30));
    QCOMPARE(history.back(at("/p/c.cpp", 30)), at("/p/a.cpp", 10));
}

void TstNavigationHistory::deletingFirstCurrentPlaceKeepsForward()
{
    NavigationHistory history;
    history.record(at("/p/a.cpp", 10));
    history.record(at("/p/b.cpp", 20));
    history.record(at("/p/c.cpp", 30));
    QCOMPARE(history.back(at("/p/d.cpp", 40)), at("/p/c.cpp", 30));
    QCOMPARE(history.back(at("/p/c.cpp", 30)), at("/p/b.cpp", 20));
    QCOMPARE(history.back(at("/p/b.cpp", 20)), at("/p/a.cpp", 10));

    // The user is in a, the oldest place, which is deleted.
    history.removeFile(QStringLiteral("/p/a.cpp"));
    QVERIFY(!history.canGoBack());
    QVERIFY(history.canGoForward());
    QCOMPARE(history.back(at("/p/x.cpp", 0)), std::nullopt);

    QCOMPARE(history.forward(at("/p/x.cpp", 0)), at("/p/b.cpp", 20));
    QCOMPARE(history.forward(at("/p/b.cpp", 20)), at("/p/c.cpp", 30));
    QCOMPARE(history.forward(at("/p/c.cpp", 30)), at("/p/d.cpp", 40));
    QCOMPARE(history.back(at("/p/d.cpp", 40)), at("/p/c.cpp", 30));
    QCOMPARE(history.back(at("/p/c.cpp", 30)), at("/p/b.cpp", 20));
}

void TstNavigationHistory::recordAfterDeletingCurrentPlaceDropsForward()
{
    NavigationHistory history;
    history.record(at("/p/a.cpp", 10));
    history.record(at("/p/b.cpp", 20));
    history.record(at("/p/c.cpp", 30));
    QCOMPARE(history.back(at("/p/d.cpp", 40)), at("/p/c.cpp", 30));
    QCOMPARE(history.back(at("/p/c.cpp", 30)), at("/p/b.cpp", 20));
    history.removeFile(QStringLiteral("/p/b.cpp"));

    // A jump from x to y.
    history.record(at("/p/x.cpp", 5));
    QVERIFY(!history.canGoForward());
    QCOMPARE(history.back(at("/p/y.cpp", 0)), at("/p/x.cpp", 5));
    QCOMPARE(history.back(at("/p/x.cpp", 5)), at("/p/a.cpp", 10));
    QCOMPARE(history.back(at("/p/a.cpp", 10)), std::nullopt);
}

void TstNavigationHistory::renamedFileIsFollowed()
{
    NavigationHistory history;
    history.record(at("/p/old.cpp", 10, 2));
    history.record(at("/p/old.cpp.bak", 20));

    history.renameFile(QStringLiteral("/p/old.cpp"), QStringLiteral("/p/new.cpp"));

    QCOMPARE(history.back(at("/p/c.cpp", 0)), at("/p/old.cpp.bak", 20));
    QCOMPARE(history.back(at("/p/old.cpp.bak", 20)), at("/p/new.cpp", 10, 2));
}

void TstNavigationHistory::renamedFolderIsFollowed()
{
    NavigationHistory history;
    history.record(at("/p/dir/x.cpp", 1));
    history.record(at("/p/dirt.cpp", 2));
    history.record(at("/p/dir/deep/y.cpp", 3));

    history.renameFile(QStringLiteral("/p/dir"), QStringLiteral("/p/moved/"));

    QCOMPARE(history.back(at("/p/c.cpp", 0)), at("/p/moved/deep/y.cpp", 3));
    QCOMPARE(history.back(at("/p/moved/deep/y.cpp", 3)), at("/p/dirt.cpp", 2));
    QCOMPARE(history.back(at("/p/dirt.cpp", 2)), at("/p/moved/x.cpp", 1));
}

void TstNavigationHistory::positionsFollowEdits()
{
    NavigationHistory history;
    history.record(at("/p/a.cpp", 5, 3));
    history.record(at("/p/a.cpp", 100, 3));
    history.record(at("/p/a.cpp", 200, 3));
    history.record(at("/p/b.cpp", 100));

    // Five lines inserted at line 50 of a.cpp.
    history.adjustLines(QStringLiteral("/p/a.cpp"), 50, 0, 5);
    // Lines 150 to 210 of a.cpp joined into line 150.
    history.adjustLines(QStringLiteral("/p/a.cpp"), 150, 60, 0);

    QCOMPARE(history.back(at("/p/c.cpp", 0)), at("/p/b.cpp", 100));
    QCOMPARE(history.back(at("/p/b.cpp", 100)), at("/p/a.cpp", 150, 3));
    QCOMPARE(history.back(at("/p/a.cpp", 150, 3)), at("/p/a.cpp", 105, 3));
    QCOMPARE(history.back(at("/p/a.cpp", 105, 3)), at("/p/a.cpp", 5, 3));
}

QTEST_GUILESS_MAIN(TstNavigationHistory)
#include "tst_navigationhistory.moc"
