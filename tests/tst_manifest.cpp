// Regression tests for PluginManifest::hasSafeId — the install-time check that
// stops a plugin id like "../../autostart" from escaping the install root.
#include <QtTest>

#include "plugins/PluginManifest.h"

class TstManifest : public QObject
{
    Q_OBJECT

private slots:
    void safeIds_data();
    void safeIds();
};

void TstManifest::safeIds_data()
{
    QTest::addColumn<QString>("id");
    QTest::addColumn<bool>("ok");

    QTest::newRow("simple") << QStringLiteral("codeclaude") << true;
    QTest::newRow("dots-dashes-underscores") << QStringLiteral("a.b-c_1") << true;
    QTest::newRow("traversal") << QStringLiteral("../../autostart") << false;
    QTest::newRow("slash") << QStringLiteral("a/b") << false;
    QTest::newRow("dotdot") << QStringLiteral("..") << false;
    QTest::newRow("dot") << QStringLiteral(".") << false;
    QTest::newRow("empty") << QString() << false;
    QTest::newRow("embedded-newline") << QStringLiteral("a\n..") << false;
    QTest::newRow("space") << QStringLiteral("a b") << false;
    QTest::newRow("unicode-line-sep") << (QStringLiteral("a") + QChar(0x2028)) << false;
}

void TstManifest::safeIds()
{
    QFETCH(QString, id);
    QFETCH(bool, ok);
    PluginManifest m;
    m.id = id;
    QCOMPARE(m.hasSafeId(), ok);
}

QTEST_GUILESS_MAIN(TstManifest)
#include "tst_manifest.moc"
