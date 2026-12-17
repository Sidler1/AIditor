// How a streamed answer is shown: the same as one that came in one piece, at most
// every 50 ms, without touching finished blocks, and complete when the turn ends.
#include <QtTest>

#include <QEvent>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QTextDocument>

#include <memory>

#include "app/AssistantDock.h"
#include "app/AssistantMessageWidget.h"
#include "plugins/HostServices.h"
#include "plugins/PluginHost.h"
#include "plugins/PluginProcess.h"

namespace {

constexpr int kWidth = 360;
const QString kPlugin = QStringLiteral("stream");

// The prompt says how the turn ends. The deltas and the end come in one go, so that
// the end arrives before the deltas could be shown.
constexpr char kScript[] = R"(import json, sys

def message(**fields):
    return json.dumps({"jsonrpc": "2.0", **fields}) + "\n"

def answer(request, count, **end):
    deltas = [message(method="assistant.delta", params={"for": request, "text": f"{i} "})
              for i in range(1, count + 1)]
    sys.stdout.write("".join(deltas) + (message(id=request, **end) if end else ""))
    sys.stdout.flush()

waiting = None
for line in sys.stdin:
    received = json.loads(line)
    if received.get("method") == "assistant.cancel":
        answer(waiting, 30, error={"code": -32000, "message": "cancelled"})
    if received.get("method") != "assistant.prompt":
        continue
    how = received["params"]["text"]
    if how == "wait":
        waiting = received["id"]
        answer(waiting, 1)
    elif how == "error":
        answer(received["id"], 30, error={"code": -32000, "message": "overloaded"})
    elif how == "exit":
        answer(received["id"], 30)
        sys.exit(1)
    else:
        answer(received["id"], 30, result={})
)";

struct FakeServices : HostServices {
    QString projectRootPath() const override
    {
        return {};
    }
    QString activeFilePath() const override
    {
        return {};
    }
    QString activeFileText() const override
    {
        return {};
    }
    QString selectedText() const override
    {
        return {};
    }
    void insertAtCursor(const QString &) override {}
    void showMessage(const QString &) override {}
};

void writeFile(const QString &path, const QByteArray &content)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(content), content.size());
}

QList<QLabel *> proseLabels(const QWidget *message)
{
    return message->findChildren<QLabel *>(QStringLiteral("assistantMessageBody"));
}

struct Blocks {
    QStringList all;   // as shown, from top to bottom
    QStringList lines; // without formats and empty lines
    int links = 0;
};

void addLines(const QString &text, QStringList &lines)
{
    for (const QString &line : text.split(QLatin1Char('\n'))) {
        if (!line.trimmed().isEmpty())
            lines << line.trimmed();
    }
}

Blocks blocksOf(const AssistantMessageWidget &message)
{
    Blocks blocks;
    for (const QWidget *child :
         message.findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly)) {
        if (child->isHidden())
            continue;
        if (child->objectName() == QLatin1String("assistantMessageBody")) {
            const QString html = static_cast<const QLabel *>(child)->text();
            blocks.all << html;
            blocks.links += int(html.count(QLatin1String("<a href=")));
            QTextDocument document;
            document.setHtml(html);
            addLines(document.toPlainText(), blocks.lines);
        } else if (child->objectName() == QLatin1String("assistantCodeBlock")) {
            const QString code = child->findChild<QPlainTextEdit *>()->toPlainText();
            blocks.all << QStringLiteral("code: ") + code;
            addLines(code, blocks.lines);
        }
    }
    return blocks;
}

QString shownText(const QWidget *message)
{
    QStringList lines;
    for (const QLabel *label : proseLabels(message)) {
        QTextDocument document;
        document.setHtml(label->text());
        addLines(document.toPlainText(), lines);
    }
    return lines.join(QLatin1Char('\n'));
}

QImage imageOf(AssistantMessageWidget &message)
{
    message.resize(kWidth, message.heightForWidth(kWidth));
    return message.grab().toImage();
}

void showNow(AssistantMessageWidget &message, const QString &text)
{
    message.appendText(text);
    message.showPending();
    QCoreApplication::processEvents(); // the layout shows new blocks with an event
}

std::unique_ptr<AssistantMessageWidget> newMessage(const QString &text = {})
{
    auto message =
        std::make_unique<AssistantMessageWidget>(QStringLiteral("Stream"), true, nullptr);
    message->setFixedWidth(kWidth);
    message->show();
    showNow(*message, text);
    return message;
}

// What the panel shows at the moment the input is enabled again, which ends the turn.
class EndOfTurn : public QObject {
public:
    EndOfTurn(const QWidget *input, const QWidget *transcript)
        : m_input(input)
        , m_transcript(transcript)
    {}

    QString shown;

protected:
    bool eventFilter(QObject *, QEvent *event) override
    {
        if (event->type() == QEvent::EnabledChange && m_input->isEnabled())
            shown = shownText(m_transcript);
        return false;
    }

private:
    const QWidget *m_input;
    const QWidget *m_transcript;
};

} // namespace

class TestAssistantStream : public QObject {
    Q_OBJECT

    QTemporaryDir m_environment;

private slots:
    void initTestCase()
    {
        // Neither read nor change the settings and plugins of the user.
        QVERIFY(m_environment.isValid());
        qputenv("XDG_CONFIG_HOME", QFile::encodeName(m_environment.path()));
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_environment.path());
        QCoreApplication::setOrganizationName(QStringLiteral("AIditorTest"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_assistantstream"));
    }

    void piecesLookLikeTheWhole_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<int>("blocks");
        QTest::addColumn<int>("links");

        QTest::newRow("paragraphs")
            << "One **bold** word.\n\nTwo lines\nof text.\n\n\nThree." << 3 << 0;
        QTest::newRow("headings") << "# Title\n\nText\n\n## Part\nMore text\n\n---\n\nEnd" << 5
                                  << 0;
        QTest::newRow("list") << "Points:\n- one\n- two\n\nAfter the list." << 2 << 0;
        QTest::newRow("list with blank lines")
            << "1. one\n\n2. two\n\n   still two\n\n10. ten\n\nAfter.\n\n- new\n\n- list" << 3 << 0;
        QTest::newRow("line like a list item")
            << "- one\n\n-no item\n\n1. one\n\n1.5 is a number\n\n2026" << 5 << 0;
        QTest::newRow("table") << "| a | b |\n|---|---|\n| 1 | 2 |\n\nAfter." << 2 << 0;
        QTest::newRow("fences") << "Before\n\n```cpp\nint a = 1;\n\nint b;\n```\n\nBetween\n"
                                   "```\nplain\n```\n```python\nx = 1\n```\nAfter"
                                << 6 << 0;
        QTest::newRow("open fence") << "Text\n\n```cpp\nint a = 1;\n" << 2 << 0;
        QTest::newRow("backticks in a line") << "Use ``` here\n\nand `b` there" << 2 << 0;
        QTest::newRow("fence in a list")
            << "1. Run:\n\n   ```sh\n   make\n\n   make test\n   ```\n\n2. Done\n\nEnd" << 2 << 0;
        QTest::newRow("fence of tildes") << "~~~\none\n\ntwo\n~~~\n\nAfter" << 2 << 0;
        QTest::newRow("indented code") << "Text\n\n    one\n\n    two\n\nAfter" << 2 << 0;
        QTest::newRow("html") << "Text\n\n<div>one\n\ntwo</div>" << 2 << 0;
        QTest::newRow("link defined later")
            << "See [the docs][1] first.\n\nThen [more][Two].\n\nNo [link][3].\n\n"
               "[1]: https://example.org/1\n[two]: https://example.org/2 \"Two\"\n"
            << 3 << 2;
        QTest::newRow("link defined earlier")
            << "[1]: https://example.org/1\n\n```\ncode\n```\n\nSee [the docs][1]." << 2 << 1;
        QTest::newRow("no link target") << "A note[^1].\n\n[^1]: This is text." << 2 << 0;
    }

    void piecesLookLikeTheWhole()
    {
        QFETCH(const QString, text);
        QFETCH(const int, blocks);
        QFETCH(const int, links);

        const auto whole = newMessage(text);
        const Blocks expected = blocksOf(*whole);
        QCOMPARE(expected.all.size(), blocks);
        QCOMPARE(expected.links, links);

        // Split into blocks, it still says what Qt reads in the undivided text.
        QTextDocument document;
        document.setMarkdown(text, QTextDocument::MarkdownDialectGitHub);
        QStringList lines;
        addLines(document.toPlainText(), lines);
        QCOMPARE(expected.lines, lines);

        for (const int size : {1, 2, 3, 7, 20}) {
            const auto message = newMessage();
            for (int i = 0; i < text.size(); i += size) {
                showNow(*message, text.mid(i, size));
                QCOMPARE(blocksOf(*message).all, blocksOf(*newMessage(text.left(i + size))).all);
            }
            QCOMPARE(imageOf(*message), imageOf(*whole));
        }
    }

    void finishedBlocksAreLeftAlone()
    {
        const auto message = newMessage(QStringLiteral("First paragraph.\n\nSecond"));
        QLabel *first = proseLabels(message.get()).constFirst();
        first->setSelection(0, 5); // new text or a new label would clear it

        showNow(*message, QStringLiteral(" paragraph.\n\nThird.\n\n```cpp\nint a;\n```\n\nEnd"));
        QCOMPARE(blocksOf(*message).all.size(), 5);
        QCOMPARE(proseLabels(message.get()).constFirst(), first);
        QCOMPARE(first->selectedText(), QStringLiteral("First"));
    }

    void showsAtMostEvery50Milliseconds()
    {
        const auto message = newMessage();
        QString expected;
        QString shown;
        int changes = 0;
        const auto look = [&] {
            if (const QString now = shownText(message.get()); now != shown) {
                shown = now;
                ++changes;
            }
        };
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < 400) {
            message->appendText(QStringLiteral("x"));
            expected += QLatin1Char('x');
            QCoreApplication::processEvents();
            look();
        }
        const qint64 elapsed = clock.elapsed();
        QVERIFY(changes >= 2);
        QVERIFY2(changes <= elapsed / 50 + 1,
                 qPrintable(QStringLiteral("%1 in %2 ms").arg(changes).arg(elapsed)));
        // The rest follows without another delta.
        QTRY_COMPARE(shownText(message.get()), expected);
    }

    void everyTurnEndsComplete_data()
    {
        QTest::addColumn<QString>("prompt");
        QTest::addColumn<QString>("end");
        QTest::newRow("end") << "end" << "";
        QTest::newRow("error") << "error" << " [error] overloaded";
        QTest::newRow("stopped") << "wait" << "\nStopped.";
        QTest::newRow("plugin exits") << "exit" << " [error] ";
    }

    void everyTurnEndsComplete()
    {
        QFETCH(const QString, prompt);
        QFETCH(const QString, end);

        const QString python = QStandardPaths::findExecutable(QStringLiteral("python3"));
        if (python.isEmpty())
            QSKIP("python3 is needed to run the plugin");
        // A PATH without bwrap, which cannot start everywhere.
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        const QString bin = folder.filePath(QStringLiteral("bin"));
        QVERIFY(QDir().mkpath(bin));
        QVERIFY(QFile::link(python, bin + QStringLiteral("/python3")));
        const QString plugin = folder.filePath(QStringLiteral("plugins/stream"));
        QVERIFY(QDir().mkpath(plugin));
        writeFile(plugin + QStringLiteral("/plugin.json"),
                  R"({"id": "stream", "name": "Stream", "version": "1.0.0",
                      "command": ["python3", "main.py"], "capabilities": ["assistant"]})");
        writeFile(plugin + QStringLiteral("/main.py"), kScript);
        const QByteArray path = qgetenv("PATH");
        const auto restore = qScopeGuard([&path] {
            qputenv("PATH", path);
            qunsetenv("AIDITOR_PLUGIN_PATH");
        });
        qputenv("PATH", QFile::encodeName(bin));
        PluginHost::storeApproval(PluginManifest::fromFile(plugin + QStringLiteral("/plugin.json")),
                                  false);
        qputenv("AIDITOR_PLUGIN_PATH",
                QFile::encodeName(folder.filePath(QStringLiteral("plugins"))));

        FakeServices services;
        PluginHost host(&services);
        host.discoverPlugins();
        AssistantDock dock(&host);
        dock.show();
        QVERIFY(host.startPlugin(kPlugin, nullptr));
        QTRY_VERIFY(host.runningPlugin(kPlugin)->isRunning());

        auto *input = dock.findChild<QPlainTextEdit *>(QStringLiteral("assistantInput"));
        const auto *transcript = dock.findChild<QWidget *>(QStringLiteral("assistantScrollBody"));
        input->setPlainText(prompt);
        QTest::keyClick(input, Qt::Key_Return);
        QVERIFY(!input->isEnabled());
        EndOfTurn turn(input, transcript);
        input->installEventFilter(&turn);

        QString answer;
        if (prompt == QLatin1String("wait")) {
            QTRY_COMPARE(shownText(transcript), QStringLiteral("wait\n1"));
            answer = QStringLiteral("1 ");
            const QList<QPushButton *> buttons = dock.findChildren<QPushButton *>();
            for (QPushButton *button : buttons) {
                if (button->toolTip() == QLatin1String("Stop"))
                    button->click();
            }
        }
        for (int i = 1; i <= 30; ++i)
            answer += QStringLiteral("%1 ").arg(i);

        QTRY_VERIFY(!turn.shown.isEmpty());
        const QString expected = prompt + QLatin1Char('\n') + answer.trimmed() + end;
        if (prompt == QLatin1String("exit")) // the rest is the reason
            QVERIFY2(turn.shown.startsWith(expected), qPrintable(turn.shown));
        else
            QCOMPARE(turn.shown, expected);
    }
};

QTEST_MAIN(TestAssistantStream)
#include "tst_assistantstream.moc"
