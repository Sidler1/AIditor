// Performance guardrail: typing in a 200k-line document must stay fast while an
// assistant streams a long answer into its panel. A stall now and then is what a
// stream causes, so unlike bench_editor this judges the p95 and the worst key of
// all, never the best. Limits: docs/design/ai-threat-model-budget-guardrails.md, 4.2.
#include <QtTest>

#include <QDeadlineTimer>
#include <QElapsedTimer>
#include <QInputDevice>
#include <QKeyEvent>
#include <QLabel>
#include <QMainWindow>
#include <QPlainTextEdit>
#include <QSettings>
#include <QStandardPaths>
#include <QThread>
#include <QTimer>

#include <algorithm>
#include <memory>
#include <utility>

#include "app/AssistantDock.h"
#include "editor/EditorWidget.h"
#include "plugins/HostServices.h"
#include "plugins/PluginHost.h"
#include "plugins/PluginProcess.h"

namespace {

constexpr int kLines = 200000;
constexpr int kAnswerSize = 64 * 1024;
constexpr int kKeyIntervalMs = 50;
constexpr int kMinKeys = 100;
constexpr qint64 kP95LimitUs = 50000;
constexpr qint64 kWorstLimitUs = 100000;
constexpr int kTimeoutMs = 120000;

const QString kPlugin = QStringLiteral("stream");
const QString kFirst = QStringLiteral("Beginning of the answer.");
const QString kLast = QStringLiteral("End of the answer.");

// Streams answer.md in deltas of 20 characters, one every 2 ms. The pause makes the
// stream last long enough for many keys; a late delta is sent without one.
constexpr char kScript[] = R"(import json, sys, time

def send(message):
    print(json.dumps({"jsonrpc": "2.0", **message}), flush=True)

with open("answer.md") as file:
    answer = file.read()
for line in sys.stdin:
    message = json.loads(line)
    if message.get("method") != "assistant.prompt":
        continue
    start = time.monotonic()
    for i in range(0, len(answer), 20):
        time.sleep(max(0, start + i / 20 * 0.002 - time.monotonic()))
        send({"method": "assistant.delta",
              "params": {"for": message["id"], "text": answer[i:i + 20]}})
    send({"id": message["id"], "result": {}})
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

// 64 KiB: first only paragraphs, then also a code block after every fourth one. Both
// one long text and many short parts have been slow.
QString longAnswer()
{
    QString text = kFirst + QStringLiteral("\n\n");
    for (int i = 1; text.size() < kAnswerSize; ++i) {
        text +=
            QStringLiteral("Step %1 moves the **check** into `validate()`, so that every caller "
                           "gets the same answer. The old code repeated it in three places, and "
                           "one of them had *forgotten* the empty case. Nothing else changes: "
                           "the result and the order of the calls stay as they are.\n\n")
                .arg(i);
        if (text.size() > kAnswerSize / 2 && i % 4 == 0) {
            text += QStringLiteral("```cpp\n"
                                   "bool validate(const Request &request)\n"
                                   "{\n"
                                   "    return !request.name.isEmpty() && request.size < %1;\n"
                                   "}\n"
                                   "```\n\n")
                        .arg(i);
        }
    }
    return text + kLast;
}

void writeFile(const QString &path, const QByteArray &content)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(content), content.size());
}

// The keys carry the time they were posted. It is taken when they have been painted.
class TimedEditor : public EditorWidget {
public:
    explicit TimedEditor(const QElapsedTimer &clock)
        : m_clock(clock)
    {}

    QList<qint64> latencies; // of each key, in microseconds

protected:
    void keyPressEvent(QKeyEvent *event) override
    {
        EditorWidget::keyPressEvent(event);
        m_unpainted << qint64(event->timestamp());
    }

    void paintEvent(QPaintEvent *event) override
    {
        EditorWidget::paintEvent(event);
        const qint64 now = m_clock.nsecsElapsed() / 1000;
        for (const qint64 posted : std::exchange(m_unpainted, {}))
            latencies << now - posted;
    }

private:
    const QElapsedTimer &m_clock;
    QList<qint64> m_unpainted;
};

// Types from a thread of its own, as a keyboard does: keys also arrive while the
// main thread is blocked, and then count with the whole time they had to wait.
class Typist : public QThread {
public:
    Typist(QWidget *target, const QElapsedTimer &clock)
        : m_target(target)
        , m_clock(clock)
        , m_keyboard(QInputDevice::primaryKeyboard()) // belongs to the main thread
    {}

    ~Typist() override
    {
        stop();
    }

    // Returns the number of keys.
    int stop()
    {
        quit();
        wait();
        return m_keys;
    }

protected:
    void run() override
    {
        QTimer timer;
        timer.setTimerType(Qt::PreciseTimer);
        connect(&timer, &QTimer::timeout, &timer, [this] {
            auto *key = new QKeyEvent(QEvent::KeyPress, Qt::Key_X, Qt::NoModifier, 0, 0, 0, "x",
                                      false, 1, m_keyboard);
            key->setTimestamp(quint64(m_clock.nsecsElapsed() / 1000));
            QCoreApplication::postEvent(m_target, key);
            ++m_keys;
        });
        timer.start(kKeyIntervalMs);
        exec();
    }

private:
    QWidget *m_target;
    const QElapsedTimer &m_clock;
    const QInputDevice *m_keyboard;
    int m_keys = 0;
};

// Unlike QTRY_VERIFY, which sleeps in the main thread between two looks.
template <typename F>
bool runEventsUntil(F &&condition)
{
    const QDeadlineTimer deadline(kTimeoutMs);
    while (!condition() && !deadline.hasExpired())
        QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents);
    return condition();
}

} // namespace

class BenchAssistant : public QObject {
    Q_OBJECT

    QTemporaryDir m_environment;
    QElapsedTimer m_clock;
    FakeServices m_services;
    std::unique_ptr<PluginHost> m_host;
    std::unique_ptr<QMainWindow> m_window; // owns the editor and the dock
    TimedEditor *m_editor = nullptr;
    AssistantDock *m_dock = nullptr;
    QString m_received; // from the plugin

    bool isShown(const QString &text) const
    {
        const auto *body = m_dock->findChild<QWidget *>(QStringLiteral("assistantScrollBody"));
        const QList<QLabel *> labels = body->findChildren<QLabel *>();
        return std::any_of(labels.cbegin(), labels.cend(),
                           [&text](const QLabel *label) { return label->text().contains(text); });
    }

    // Types until the condition holds and checks the limits. Too few keys fail as well.
    template <typename F>
    void typeUntil(const char *what, F &&condition)
    {
        m_editor->latencies.clear();
        Typist typist(m_editor, m_clock);
        typist.start();
        const bool done = runEventsUntil(condition);
        const int keys = typist.stop();
        QVERIFY(done);
        QVERIFY(runEventsUntil([this, keys] { return m_editor->latencies.size() == keys; }));
        QVERIFY2(keys >= kMinKeys, qPrintable(QStringLiteral("only %1 keys").arg(keys)));

        QList<qint64> sorted = m_editor->latencies;
        std::sort(sorted.begin(), sorted.end());
        const qint64 p95 = sorted.at((sorted.size() * 95 + 99) / 100 - 1);
        const qint64 worst = sorted.last();
        qInfo() << what << keys << "keys, best:" << sorted.first()
                << "us, median:" << sorted.at(sorted.size() / 2) << "us, p95:" << p95
                << "us, worst:" << worst << "us";
        QVERIFY2(p95 < kP95LimitUs && worst < kWorstLimitUs,
                 qPrintable(QStringLiteral("p95 %1us, worst %2us").arg(p95).arg(worst)));
    }

private slots:
    void initTestCase()
    {
        const QString python = QStandardPaths::findExecutable(QStringLiteral("python3"));
        if (python.isEmpty())
            QSKIP("python3 is needed to run the plugin");

        // Neither read nor change the settings and plugins of the user.
        QVERIFY(m_environment.isValid());
        qputenv("XDG_CONFIG_HOME", QFile::encodeName(m_environment.path()));
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_environment.path());
        QCoreApplication::setOrganizationName(QStringLiteral("AIditorTest"));
        QCoreApplication::setApplicationName(QStringLiteral("bench_assistant"));

        // A PATH without bwrap, which cannot start everywhere.
        const QString bin = m_environment.filePath(QStringLiteral("bin"));
        QVERIFY(QDir().mkpath(bin));
        QVERIFY(QFile::link(python, bin + QStringLiteral("/python3")));
        qputenv("PATH", QFile::encodeName(bin));

        const QString plugins = m_environment.filePath(QStringLiteral("plugins"));
        const QString folder = plugins + QLatin1Char('/') + kPlugin;
        QVERIFY(QDir().mkpath(folder));
        writeFile(folder + QStringLiteral("/plugin.json"),
                  R"({"id": "stream", "name": "Stream", "version": "1.0.0",
                      "command": ["python3", "main.py"], "capabilities": ["assistant"]})");
        writeFile(folder + QStringLiteral("/main.py"), kScript);
        writeFile(folder + QStringLiteral("/answer.md"), longAnswer().toUtf8());
        PluginHost::storeApproval(PluginManifest::fromFile(folder + QStringLiteral("/plugin.json")),
                                  false);
        qputenv("AIDITOR_PLUGIN_PATH", QFile::encodeName(plugins));

        // New labels and code blocks also cost the time to style them.
        QFile theme(AIDITOR_THEME);
        QVERIFY(theme.open(QIODevice::ReadOnly));
        qApp->setStyleSheet(QString::fromUtf8(theme.readAll()));

        QString text;
        text.reserve(kLines * 40);
        for (int i = 0; i < kLines; ++i)
            text += QStringLiteral("int value_%1 = 42; // padding text here\n").arg(i);

        m_clock.start();
        m_host = std::make_unique<PluginHost>(&m_services);
        m_host->discoverPlugins();
        m_window = std::make_unique<QMainWindow>();
        m_editor = new TimedEditor(m_clock);
        m_window->setCentralWidget(m_editor);
        m_dock = new AssistantDock(m_host.get());
        m_window->addDockWidget(Qt::RightDockWidgetArea, m_dock);
        m_window->resizeDocks({m_dock}, {400}, Qt::Horizontal);
        m_window->resize(1400, 800);
        m_editor->setPlainText(text);
        m_editor->gotoLine(kLines / 2);
        m_window->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_window.get()));
        QVERIFY(m_host->startPlugin(kPlugin, nullptr));
        QTRY_VERIFY(m_host->runningPlugin(kPlugin)->isRunning());
    }

    // Shows that the editor keeps the limits here by itself.
    void typingWithoutAnswer()
    {
        typeUntil("keystroke (no answer):",
                  [this] { return m_editor->latencies.size() >= kMinKeys; });
    }

    void typingDuringAnswer()
    {
        connect(m_host->runningPlugin(kPlugin), &PluginProcess::notificationReceived, this,
                [this](const QString &, const QJsonObject &params) {
                    m_received += params[QStringLiteral("text")].toString();
                });
        auto *input = m_dock->findChild<QPlainTextEdit *>(QStringLiteral("assistantInput"));
        input->setPlainText(QStringLiteral("Explain the change"));
        QTest::keyClick(input, Qt::Key_Return);
        QVERIFY(!input->isEnabled()); // until the answer has ended

        // Text that is shown only after the end of the answer must not cause a stall either.
        typeUntil("keystroke (64 KiB answer):",
                  [this, input] { return input->isEnabled() && isShown(kLast); });
        QCOMPARE(m_received, longAnswer());
        QVERIFY(isShown(kFirst));
    }
};

QTEST_MAIN(BenchAssistant)
#include "bench_assistant.moc"
