// Performance guardrail: builds a 200k-line document and asserts the editor's
// hot paths stay bounded. Budgets are deliberately generous (best-of-N, ~5x the
// healthy local timing) so they don't flake on slow CI runners but still catch
// the order-of-magnitude regressions the perf review found (search/navigation
// that scanned the whole document, ~140-190ms vs ~30ms now).
#include <QtTest>

#include <QElapsedTimer>

#include <limits>

#include "editor/EditorWidget.h"

namespace {
constexpr int kLines = 200000;

// Best of several runs — noise only ever adds time, so the minimum reflects the
// true algorithmic cost and is far more stable on shared CI than a median.
template <typename F>
qint64 bestMs(int runs, F &&f)
{
    qint64 best = std::numeric_limits<qint64>::max();
    for (int i = 0; i < runs; ++i) {
        QElapsedTimer t;
        t.start();
        f();
        best = qMin(best, t.elapsed());
    }
    return best;
}
} // namespace

class BenchEditor : public QObject
{
    Q_OBJECT

    EditorWidget m_ed;

private slots:
    void initTestCase()
    {
        QString s;
        s.reserve(kLines * 40);
        for (int i = 0; i < kLines; ++i)
            s += QStringLiteral("int value_%1 = 42; // padding text here\n").arg(i);
        m_ed.setPlainText(s);
        m_ed.resize(1000, 800);
        m_ed.show();
        QVERIFY(QTest::qWaitForWindowExposed(&m_ed));
    }

    // A no-match term forces the worst case: Find Next used to scan the whole
    // document twice (forward miss + wrap) via QTextDocument::find (~170ms);
    // it now sweeps toPlainText with indexOf.
    void findNextNoMatchWraps()
    {
        m_ed.setSearchTerm(QStringLiteral("ZZZNOMATCH"), false);
        const qint64 ms = bestMs(5, [this] { m_ed.findNextMatch(false); });
        qInfo() << "findNext (no match, wraps):" << ms << "ms";
        QVERIFY2(ms < 200, qPrintable(QStringLiteral("findNext took %1ms").arg(ms)));
    }

    // Backward find used to iterate every match in the document to locate the
    // one before the cursor (~30ms with 200k matches); it now scans block-by-
    // block backwards from the cursor.
    void findPreviousDenseMatches()
    {
        m_ed.setSearchTerm(QStringLiteral("value"), false);
        QTextCursor c = m_ed.textCursor();
        c.movePosition(QTextCursor::End);
        m_ed.setTextCursor(c);
        const qint64 ms = bestMs(5, [this] { m_ed.findNextMatch(true); });
        qInfo() << "findPrevious (dense matches):" << ms << "ms";
        QVERIFY2(ms < 50, qPrintable(QStringLiteral("findPrevious took %1ms").arg(ms)));
    }

    // Typing while a (dense) search is active must only refresh the viewport,
    // not re-scan/re-highlight the whole document per keystroke.
    void typingWithActiveSearch()
    {
        m_ed.setSearchTerm(QStringLiteral("value"), false);
        QTextCursor c = m_ed.textCursor();
        c.movePosition(QTextCursor::Start);
        m_ed.setTextCursor(c);
        const qint64 ms = bestMs(10, [this] {
            QTextCursor cur = m_ed.textCursor();
            cur.insertText(QStringLiteral("x"));
        });
        qInfo() << "keystroke (active search):" << ms << "ms";
        QVERIFY2(ms < 50, qPrintable(QStringLiteral("keystroke took %1ms").arg(ms)));
    }

    // Cursor next to an unmatched brace forces the full bracket scan to the cap.
    void bracketScanUnmatched()
    {
        QTextCursor c = m_ed.textCursor();
        c.movePosition(QTextCursor::Start);
        c.insertText(QStringLiteral("{"));
        c.movePosition(QTextCursor::Start);
        const QTextCursor onBrace = c;
        c.movePosition(QTextCursor::End);
        const QTextCursor away = c;
        const qint64 ms = bestMs(5, [this, &onBrace, &away] {
            m_ed.setTextCursor(away);
            m_ed.setTextCursor(onBrace); // triggers the bracket-match scan
        });
        qInfo() << "bracket scan (unmatched):" << ms << "ms";
        QVERIFY2(ms < 100, qPrintable(QStringLiteral("bracket scan took %1ms").arg(ms)));
    }
};

QTEST_MAIN(BenchEditor)
#include "bench_editor.moc"
