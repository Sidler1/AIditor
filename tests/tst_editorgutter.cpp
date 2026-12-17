// The line numbers of the editor: on the baseline of their code line, in the editor font at
// every zoom, and never cut. Checked on the painted pixels of the real widget.
#include <QtTest>

#include <QFontDatabase>
#include <QScrollBar>
#include <QSettings>
#include <QTextBlock>

#include "editor/EditorWidget.h"

namespace {

struct Ink {
    int top = -1;
    int bottom = -1;
    int left = -1;
    int right = -1;
    bool found() const
    {
        return top >= 0;
    }
    int height() const
    {
        return bottom - top + 1;
    }
};

// The box of the pixels in area that differ from its top-left pixel by at least half the
// largest difference, so the faint edges of anti-aliasing do not count.
Ink inkIn(const QImage &image, const QRect &area)
{
    const QColor background = image.pixelColor(area.topLeft());
    const auto diff = [&](int x, int y) {
        const QColor c = image.pixelColor(x, y);
        return qMax(qAbs(c.red() - background.red()),
                    qMax(qAbs(c.green() - background.green()),
                         qAbs(c.blue() - background.blue())));
    };
    int strongest = 0;
    for (int y = area.top(); y <= area.bottom(); ++y)
        for (int x = area.left(); x <= area.right(); ++x)
            strongest = qMax(strongest, diff(x, y));
    Ink ink;
    if (strongest < 30)
        return ink;
    for (int y = area.top(); y <= area.bottom(); ++y) {
        for (int x = area.left(); x <= area.right(); ++x) {
            if (diff(x, y) * 2 < strongest)
                continue;
            if (ink.top < 0)
                ink.top = y;
            ink.bottom = y;
            ink.left = ink.left < 0 ? x : qMin(ink.left, x);
            ink.right = qMax(ink.right, x);
        }
    }
    return ink;
}

// The rows of the line of block in editor coordinates.
QRect lineRows(const EditorWidget &editor, int block)
{
    QTextCursor cursor(editor.document()->findBlockByNumber(block));
    const QRect line = editor.cursorRect(cursor);
    const int top = editor.viewport()->mapTo(&editor, line.topLeft()).y();
    return {0, top, editor.width(), line.height()};
}

QRect gutterOf(const EditorWidget &editor)
{
    const int left = editor.contentsRect().left();
    return {left, editor.contentsRect().top(), editor.viewport()->x() - left,
            editor.contentsRect().height()};
}

} // namespace

class TstEditorGutter : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QVERIFY(m_settings.isValid());
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_settings.path());
        QCoreApplication::setOrganizationName(QStringLiteral("AIditorTest"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_editorgutter"));
        QFile theme(AIDITOR_THEME);
        QVERIFY(theme.open(QIODevice::ReadOnly));
        qApp->setStyleSheet(QString::fromUtf8(theme.readAll()));
    }

    void numberSitsOnTheCodeBaseline_data()
    {
        QTest::addColumn<int>("zoom");
        QTest::newRow("zoom 0") << 0;
        QTest::newRow("zoom +14") << 14;
    }

    // Each line holds its own number as text, so number and code are the same glyphs: the
    // same rows mean the same baseline and the same size. Every visible line counts, since
    // an error per line adds up further down.
    void numberSitsOnTheCodeBaseline()
    {
        QFETCH(int, zoom);
        EditorWidget editor;
        QFont font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
        font.setPointSize(11);
        editor.setBaseFont(font);
        QStringList lines;
        for (int i = 1; i <= 200; ++i)
            lines << QString::number(i);
        editor.setPlainText(lines.join(QLatin1Char('\n')));
        editor.resize(500, 700);
        editor.show();
        QVERIFY(QTest::qWaitForWindowExposed(&editor));
        editor.setZoom(zoom);
        // The caret and the current-line color go to a line below the view.
        editor.moveCursor(QTextCursor::End);
        editor.verticalScrollBar()->setValue(0);
        QCOMPARE(editor.font().pointSize(), 11 + zoom);

        const QImage image = editor.grab().toImage();
        const QRect gutter = gutterOf(editor);
        const int codeWidth = QFontMetrics(editor.font()).horizontalAdvance(QStringLiteral("000"));
        int checked = 0;
        for (int block = 0;; ++block) {
            const QRect rows = lineRows(editor, block);
            if (rows.bottom() > editor.viewport()->geometry().bottom())
                break;
            const Ink number = inkIn(image, QRect(gutter.left(), rows.top(), gutter.width(),
                                                  rows.height()));
            const Ink code = inkIn(image, QRect(editor.viewport()->x(), rows.top(), codeWidth,
                                                rows.height()));
            QVERIFY(number.found());
            QVERIFY(code.found());
            const QString where = QStringLiteral("line %1: number rows %2-%3, code rows %4-%5")
                                      .arg(block + 1)
                                      .arg(number.top)
                                      .arg(number.bottom)
                                      .arg(code.top)
                                      .arg(code.bottom);
            QVERIFY2(number.bottom == code.bottom, qPrintable(where));
            QVERIFY2(number.top == code.top, qPrintable(where));
            ++checked;
        }
        QVERIFY2(checked >= 10, qPrintable(QString::number(checked)));
    }

    void fiveDigitsFit_data()
    {
        QTest::addColumn<int>("zoom");
        QTest::newRow("zoom 0") << 0;
        QTest::newRow("zoom +14") << 14;
    }

    // The zoom changes after the text is there, as when the user zooms an open file.
    void fiveDigitsFit()
    {
        QFETCH(int, zoom);
        EditorWidget editor;
        QFont font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
        font.setPointSize(11);
        editor.setBaseFont(font);
        QString text;
        for (int i = 1; i < 99999; ++i)
            text += QStringLiteral("x\n");
        text += QStringLiteral("x");
        editor.setPlainText(text);
        editor.resize(600, 400);
        editor.show();
        QVERIFY(QTest::qWaitForWindowExposed(&editor));
        editor.setZoom(zoom);
        editor.gotoLine(99999);
        QCOMPARE(editor.document()->blockCount(), 99999);

        const QRect gutter = gutterOf(editor);
        QVERIFY(gutter.width() >=
                QFontMetrics(editor.font()).horizontalAdvance(QStringLiteral("99999")));

        const QImage image = editor.grab().toImage();
        const QRect rows = lineRows(editor, 99998);
        const Ink number = inkIn(image, QRect(gutter.left(), rows.top(), gutter.width(),
                                              rows.height()));
        QVERIFY(number.found());
        // A cut number would run into the left edge of the gutter.
        QVERIFY2(number.left > gutter.left(),
                 qPrintable(QStringLiteral("ink from x=%1, gutter from x=%2")
                                .arg(number.left)
                                .arg(gutter.left())));
        QVERIFY(number.right < editor.viewport()->x());
        // All five digits: as wide as "99999" in the code font, give or take its edges.
        const int expected = QFontMetrics(editor.font()).boundingRect(QStringLiteral("99999")).width();
        QVERIFY2(qAbs(number.right - number.left + 1 - expected) <= 2,
                 qPrintable(QStringLiteral("ink %1 px wide, \"99999\" %2 px")
                                .arg(number.right - number.left + 1)
                                .arg(expected)));
    }

private:
    QTemporaryDir m_settings;
};

QTEST_MAIN(TstEditorGutter)
#include "tst_editorgutter.moc"
