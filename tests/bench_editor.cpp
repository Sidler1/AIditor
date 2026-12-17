// Performance guardrail: builds a 200k-line document and asserts the editor's
// hot paths stay bounded. Budgets are deliberately generous (best-of-N, ~5x the
// healthy local timing) so they don't flake on slow CI runners but still catch
// the order-of-magnitude regressions the perf review found (search/navigation
// that scanned the whole document, ~140-190ms vs ~30ms now).
#include <QtTest>

#include <QElapsedTimer>
#include <QScrollBar>
#include <QTextBlock>

#include <limits>

#include "editor/CompletionPopup.h"
#include "editor/EditorWidget.h"
#include "editor/Language.h"
#include "lsp/LspClient.h"
#include "syntax/SyntaxService.h"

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

    // The cases above run on plain text. In a language with syntax colors, the UI
    // thread must only color the visible lines, never parse or copy the text.
    void syntaxColors()
    {
        m_ed.setSearchTerm(QString(), false);
        QTextCursor c(m_ed.document()->firstBlock());
        c.movePosition(QTextCursor::NextBlock, QTextCursor::KeepAnchor);
        c.removeSelectedText(); // the open brace of the case above
        m_ed.setLanguage(LanguageRegistry::instance().byId(QStringLiteral("cpp")));
        const auto *syntax = m_ed.findChild<SyntaxService *>(); // none without a grammar
        const auto isColored = [syntax] { return !syntax || !syntax->isPending(); };
        QTRY_VERIFY_WITH_TIMEOUT(isColored(), 30000);

        m_ed.gotoLine(kLines / 2);
        qint64 key = std::numeric_limits<qint64>::max();
        for (int i = 0; i < 10; ++i) {
            QElapsedTimer t;
            t.start();
            m_ed.textCursor().insertText(QStringLiteral("x"));
            key = qMin(key, t.nsecsElapsed() / 1000);
            QTRY_VERIFY_WITH_TIMEOUT(isColored(), 30000); // the next key meets a finished tree
        }
        qInfo() << "keystroke (C++):" << key << "us";
        QVERIFY2(key < 50000, qPrintable(QStringLiteral("keystroke took %1us").arg(key)));

        QScrollBar *bar = m_ed.verticalScrollBar();
        qint64 jump = std::numeric_limits<qint64>::max();
        for (int i = 1; i <= 5; ++i) {
            bar->setValue(bar->minimum());
            QElapsedTimer t;
            t.start();
            bar->setValue(bar->maximum() - i * 1000); // lines without colors so far
            jump = qMin(jump, t.nsecsElapsed() / 1000);
        }
        qInfo() << "jump to other lines (C++):" << jump << "us";
        QVERIFY2(jump < 50000, qPrintable(QStringLiteral("jump took %1us").arg(jump)));
    }

    // Many diagnostics, all close to the cursor, must not slow down typing: they
    // move with the text, and only a limited number in visible lines is drawn.
    void diagnostics()
    {
        const int first = kLines / 2;
        m_ed.gotoLine(first);
        const auto keyAndPaint = [this] {
            qint64 best = std::numeric_limits<qint64>::max();
            for (int i = 0; i < 10; ++i) {
                QElapsedTimer t;
                t.start();
                m_ed.textCursor().insertText(QStringLiteral("x"));
                QCoreApplication::processEvents(); // marks are drawn once, after the key
                best = qMin(best, t.nsecsElapsed() / 1000);
            }
            return best;
        };
        const qint64 without = keyAndPaint();
        QList<LspDiagnostic> list;
        for (int i = 0; i < 2000; ++i)
            list.append({{{first + i / 100, i % 40}, {first + i / 100, i % 40 + 1}},
                         LspDiagnostic::Severity::Warning,
                         QStringLiteral("message"),
                         {},
                         {}});
        m_ed.setDiagnostics(list);
        const qint64 with = keyAndPaint();
        m_ed.setDiagnostics({});
        qInfo() << "keystroke and paint:" << without << "us, with 2000 diagnostics:" << with
                << "us";
        QVERIFY2(with < 50000, qPrintable(QStringLiteral("keystroke took %1us").arg(with)));
    }

    // Typing with the completion list open filters the list of the answer,
    // without a server: each key costs no more than the 200 items it holds.
    void typingWithCompletion()
    {
        m_ed.gotoLine(kLines / 2);
        m_ed.setCodeNavigation(true);
        QSignalSpy asked(&m_ed, &EditorWidget::completionRequested);
        m_ed.requestCompletion();
        QCOMPARE(asked.size(), 1);
        LspCompletion completion;
        for (int i = 0; i < LspClient::kMaxCompletionItems; ++i) {
            const QString label = QString(12, QLatin1Char('v')) + QString::number(i);
            completion.items.append(
                {label, label, label, label, std::nullopt, LspCompletionItem::Kind::Variable});
        }
        m_ed.showCompletion(asked.constFirst().constFirst().toInt(), completion);
        const auto *popup = m_ed.findChild<CompletionPopup *>();
        QVERIFY(popup && popup->isVisible());

        qint64 key = std::numeric_limits<qint64>::max();
        for (int i = 0; i < 10; ++i) {
            QElapsedTimer t;
            t.start();
            QTest::keyClick(&m_ed, 'v');
            QCoreApplication::processEvents(); // the list is drawn once, after the key
            key = qMin(key, t.nsecsElapsed() / 1000);
        }
        QVERIFY(popup->isVisible());
        QCOMPARE(popup->count(), LspClient::kMaxCompletionItems);
        QTest::keyClick(&m_ed, Qt::Key_Escape);
        QVERIFY(!popup->isVisible());
        m_ed.setCodeNavigation(false);
        qInfo() << "keystroke with completion list (200 items):" << key << "us";
        QVERIFY2(key < 50000, qPrintable(QStringLiteral("keystroke took %1us").arg(key)));
    }
};

QTEST_MAIN(BenchEditor)
#include "bench_editor.moc"
