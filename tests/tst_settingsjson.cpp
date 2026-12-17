// The settings page "Advanced": what its JSON may contain, and that the dialog
// saves nothing while the text is not valid.
#include <QtTest>

#include <QDialogButtonBox>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QStackedWidget>

#include "app/SettingsDialog.h"
#include "app/SettingsJson.h"

namespace {

QMap<QString, QVariant> allSettings()
{
    const QSettings settings;
    QMap<QString, QVariant> all;
    for (const QString &key : settings.allKeys())
        all.insert(key, settings.value(key));
    return all;
}

} // namespace

class TstSettingsJson : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        // Neither read nor change the settings of the user.
        QVERIFY(m_environment.isValid());
        qputenv("XDG_CONFIG_HOME", QFile::encodeName(m_environment.path()));
        qputenv("XDG_DATA_HOME", QFile::encodeName(m_environment.path()));
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_environment.path());
        QCoreApplication::setOrganizationName(QStringLiteral("AIditorTest"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_settingsjson"));
        qApp->setStyleSheet(readTheme());
    }

    void init()
    {
        QSettings settings;
        settings.clear();
        settings.setValue("editor/tabWidth", 4);
    }

    void validTextPasses_data()
    {
        QTest::addColumn<QString>("text");
        QTest::newRow("no settings") << "{}";
        QTest::newRow("all known") << R"({ "fontFamily": "Mono", "fontSize": 12, "tabWidth": 8,
                                           "trimTrailingWhitespace": true, "wordWrap": false })";
        QTest::newRow("indent with tabs") << R"({ "indentWithSpaces": false })";
        QTest::newRow("smallest numbers") << R"({ "fontSize": 8, "tabWidth": 2 })";
        QTest::newRow("largest numbers") << R"({ "fontSize": 32, "tabWidth": 8 })";
        QTest::newRow("unknown name") << R"({ "other": [1, { "tabWidth": "x" }] })";
        // No raw string: moc does not get past its quotes.
        QTest::newRow("name inside a text")
            << "{ \"other\": \"\\\"tabWidth\\\": 99\", \"tabWidth\": 4 }";
    }

    void validTextPasses()
    {
        QFETCH(const QString, text);
        const auto problem = SettingsJson::check(text);
        QVERIFY2(!problem, problem ? qPrintable(problem->text) : "");
    }

    void invalidTextNamesItsPlace_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<int>("line");
        QTest::addColumn<int>("column");
        QTest::addColumn<QString>("says");

        // Not JSON
        QTest::newRow("comma at the end") << R"({ "tabWidth": 8, })" << 1 << 18 << "after the comma";
        QTest::newRow("comma at the end, lines") << "{\n  \"tabWidth\": 8,\n}\n" << 3 << 1
                                                 << "after the comma";
        QTest::newRow("comma missing") << "{\n  \"tabWidth\": 8\n  \"fontSize\": 9\n}" << 3 << 3
                                       << "Expected a comma";
        QTest::newRow("colon missing") << "{\n  \"tabWidth\" 8\n}" << 2 << 14 << "colon";
        QTest::newRow("value missing") << "{\n  \"tabWidth\": ,\n  \"fontSize\": 9\n}" << 2 << 15
                                       << "Expected a value";
        QTest::newRow("value missing at the end") << R"({ "tabWidth": })" << 1 << 15
                                                  << "Expected a value";
        QTest::newRow("text ends before the value") << R"({ "tabWidth":)" << 1 << 13
                                                    << "Expected a value";
        QTest::newRow("True instead of true") << R"({ "wordWrap": True })" << 1 << 15
                                              << "Expected a value";
        QTest::newRow("brace missing") << "{\n  \"tabWidth\": 8\n\n" << 2 << 15 << "or }";
        QTest::newRow("quote missing after umlaut") << "{ \"a\": \"ä" << 1 << 9
                                                    << "closing double quote";
        QTest::newRow("text after the end") << "{\n}\n\nx" << 4 << 1 << "closing }";
        QTest::newRow("empty") << "" << 1 << 1 << "between { and }";
        QTest::newRow("blank lines") << " \n\n" << 3 << 1 << "between { and }";
        QTest::newRow("only a brace") << "{" << 1 << 1 << "or }";
        QTest::newRow("a list") << "\n[1]" << 2 << 1 << "between { and }";

        // JSON, but not for these settings
        QTest::newRow("number as text") << "{\n  \"tabWidth\": \"8\"\n}" << 2 << 15
                                        << "\"tabWidth\" must be a whole number from 2 to 8.";
        QTest::newRow("fraction") << R"({ "tabWidth": 4.5 })" << 1 << 15 << "whole number";
        QTest::newRow("null") << R"({ "tabWidth": null })" << 1 << 15 << "whole number";
        QTest::newRow("too small") << R"({ "tabWidth": 1 })" << 1 << 15 << "from 2 to 8";
        QTest::newRow("too large") << R"({ "tabWidth": 9 })" << 1 << 15 << "from 2 to 8";
        QTest::newRow("huge") << R"({ "tabWidth": 1e300 })" << 1 << 15 << "from 2 to 8";
        QTest::newRow("font size") << R"({ "fontSize": 33 })" << 1 << 15
                                   << "\"fontSize\" must be a whole number from 8 to 32.";
        QTest::newRow("font") << R"({ "fontFamily": 1 })" << 1 << 17 << "\"fontFamily\" must be a text";
        QTest::newRow("flag") << R"({ "wordWrap": 1 })" << 1 << 15
                              << "\"wordWrap\" must be true or false.";
        QTest::newRow("indent flag") << R"({ "indentWithSpaces": "no" })" << 1 << 23
                                     << "\"indentWithSpaces\" must be true or false.";
        QTest::newRow("other flag") << R"({ "trimTrailingWhitespace": "true" })" << 1 << 29
                                    << "\"trimTrailingWhitespace\" must be true or false.";
        QTest::newRow("first of two") << "{\n  \"wordWrap\": 1,\n  \"fontFamily\": 1\n}" << 2 << 15
                                      << "wordWrap";
        QTest::newRow("same name deeper")
            << "{\n  \"a\": { \"tabWidth\": 4 },\n  \"tabWidth\": 99\n}" << 3 << 15 << "tabWidth";
        QTest::newRow("escaped name") << R"({ "\u0074abWidth": 99 })" << 1 << 20 << "tabWidth";
        QTest::newRow("after umlauts") << R"({ "ä": "ö", "tabWidth": 99 })" << 1 << 25 << "tabWidth";
    }

    void invalidTextNamesItsPlace()
    {
        QFETCH(const QString, text);
        QFETCH(const int, line);
        QFETCH(const int, column);
        QFETCH(const QString, says);
        const auto problem = SettingsJson::check(text);
        QVERIFY(problem);
        QVERIFY2(problem->text.contains(says), qPrintable(problem->text));
        QCOMPARE(problem->line, line);
        QCOMPARE(problem->column, column);
    }

    // Wherever the text stops, the error lies inside it.
    void everyUnfinishedTextIsRefused()
    {
        const QString text =
            "{\"a\":[1,{\"b\":\"\\\"ä\"}],\"tabWidth\":4,\"wordWrap\":true}";
        QVERIFY(!SettingsJson::check(text));
        for (int length = 0; length < text.size(); ++length) {
            const auto problem = SettingsJson::check(text.first(length));
            QVERIFY2(problem, qPrintable(text.first(length)));
            QCOMPARE(problem->line, 1);
            QVERIFY(problem->column >= 1);
            QVERIFY(problem->column <= std::max(length, 1));
        }
    }

    void dialogStaysOpenAndSavesNothing_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("place");
        QTest::addColumn<QDialogButtonBox::StandardButton>("button");
        const QString broken = "{\n  \"fontSize\": 20,\n  \"tabWidth\": 8,\n}";
        const QString wrongType = "{\n  \"fontSize\": 20,\n  \"tabWidth\": \"8\"\n}";
        QTest::newRow("not JSON, OK") << broken << "Line 4, column 1: " << QDialogButtonBox::Ok;
        QTest::newRow("not JSON, Apply") << broken << "Line 4, column 1: "
                                         << QDialogButtonBox::Apply;
        QTest::newRow("wrong type, OK") << wrongType << "Line 3, column 15: "
                                        << QDialogButtonBox::Ok;
        QTest::newRow("wrong type, Apply") << wrongType << "Line 3, column 15: "
                                           << QDialogButtonBox::Apply;
    }

    void dialogStaysOpenAndSavesNothing()
    {
        QFETCH(const QString, text);
        QFETCH(const QString, place);
        QFETCH(const QDialogButtonBox::StandardButton, button);

        SettingsDialog dialog;
        dialog.show();
        QSignalSpy applied(&dialog, &SettingsDialog::applied);
        auto *edit = dialog.findChild<QPlainTextEdit *>("advancedJson");
        auto *problem = dialog.findChild<QLabel *>("advancedProblem");
        QVERIFY(edit);
        // A valid change on another page must wait, too.
        const QList<QSpinBox *> numbers =
            dialog.findChild<QStackedWidget *>()->widget(0)->findChildren<QSpinBox *>();
        QCOMPARE(numbers.size(), 2);
        for (QSpinBox *number : numbers)
            number->setValue(number->maximum());
        edit->setPlainText(text);
        const auto before = allSettings();

        dialog.findChild<QDialogButtonBox *>()->button(button)->click();

        QCOMPARE(allSettings(), before);
        QCOMPARE(applied.count(), 0);
        QVERIFY(dialog.isVisible());
        QVERIFY(edit->isVisible()); // its page is the current one
        QCOMPARE(edit->toPlainText(), text);
        QVERIFY(problem);
        QVERIFY(problem->isVisible());
        QVERIFY2(problem->text().startsWith(place), qPrintable(problem->text()));
        QVERIFY(problem->wordWrap());
        QCOMPARE(problem->palette().color(problem->foregroundRole()).name(), "#ff5555");

        // Another mistake replaces the message, valid text removes it.
        edit->setPlainText("{ \"fontSize\": 99 }");
        QVERIFY2(problem->text().contains("fontSize"), qPrintable(problem->text()));
        edit->setPlainText("{ \"fontSize\": 20, \"tabWidth\": 6 }");
        QVERIFY(!problem->isVisible());
        QCOMPARE(allSettings(), before);

        dialog.findChild<QDialogButtonBox *>()->button(button)->click();
        QTRY_COMPARE(dialog.isVisible(), button == QDialogButtonBox::Apply);
        QCOMPARE(applied.count(), 1);
        QCOMPARE(QSettings().value("editor/fontSize").toInt(), 20);
        QCOMPARE(QSettings().value("editor/tabWidth").toInt(), 6);
    }

    void typingShowsNoErrorBeforeSaving()
    {
        SettingsDialog dialog;
        dialog.show();
        dialog.setCurrentPage(2);
        auto *problem = dialog.findChild<QLabel *>("advancedProblem");
        QVERIFY(problem);
        dialog.findChild<QPlainTextEdit *>("advancedJson")->setPlainText("{ \"tabWidth\": ");
        QVERIFY(!problem->isVisible());
    }

    // After a restart all values are strings, and older versions took any number.
    void untouchedTextIsValid()
    {
        QSettings settings;
        settings.setValue("editor/fontSize", "40");
        settings.setValue("editor/tabWidth", "6");
        settings.setValue("editor/wordWrap", "true");
        settings.setValue("editor/trimTrailingWhitespace", "false");
        settings.setValue("editor/other", "kept");

        SettingsDialog dialog;
        dialog.show();
        const QString text = dialog.findChild<QPlainTextEdit *>("advancedJson")->toPlainText();
        QCOMPARE(QJsonDocument::fromJson(text.toUtf8()).object(),
                 (QJsonObject{{"fontSize", 32},
                              {"tabWidth", 6},
                              {"wordWrap", true},
                              {"trimTrailingWhitespace", false},
                              {"other", "kept"}}));
        dialog.accept();
        QTRY_VERIFY(!dialog.isVisible());
        QCOMPARE(settings.value("editor/tabWidth").toInt(), 6);
        QCOMPARE(settings.value("editor/wordWrap").toBool(), true);
        QCOMPARE(settings.value("editor/other").toString(), "kept");
    }

private:
    static QString readTheme()
    {
        QFile theme(AIDITOR_THEME);
        return theme.open(QIODevice::ReadOnly) ? QString::fromUtf8(theme.readAll()) : QString();
    }

    QTemporaryDir m_environment;
};

QTEST_MAIN(TstSettingsJson)
#include "tst_settingsjson.moc"
