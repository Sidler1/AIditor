// The AI actions in the window: entries in the editor's context menu and in the
// command palette, the settings page, and the import dialog. The rules behind
// them are tested in tst_actions.
#include <QtTest>

#include <QCheckBox>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDir>
#include <QInputDialog>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QSettings>
#include <QStandardPaths>
#include <QStatusBar>

#include <algorithm>
#include <functional>
#include <memory>

#include "ai/ActionRegistry.h"
#include "app/CommandPalette.h"
#include "app/MainWindow.h"
#include "app/SettingsDialog.h"
#include "editor/EditorWidget.h"
#include "plugins/PluginHost.h"
#include "plugins/PluginProcess.h"
#include "ui/ActionImportDialog.h"
#include "ui/ActionsPage.h"

namespace {

const QString kPlugin = QStringLiteral("hostapi"); // has the capability "assistant"
const QString kExplainStart = QStringLiteral("Explain the selected text (context ctx-2) from "
                                             "\"main.cpp\".\n");
const QStringList kBuiltInEntries{"Explain", "Fix", "Refactor with AI", "Write tests", "Document"};

QJsonObject review(const QString &title = QStringLiteral("Review"))
{
    QJsonObject fields = QJsonDocument::fromJson(R"({
        "template": "Review {{selection}} from {{file}}.",
        "needs": "selectionOrFile",
        "context": ["selection", "file"],
        "output": { "kind": "text" },
        "rights": { "read": "project", "edit": "none", "memory": "read" },
        "menus": ["editor", "palette"],
        "order": 50
    })")
                             .object();
    fields.insert("title", title);
    return fields;
}

void writeFile(const QString &path, const QByteArray &content)
{
    QVERIFY(QDir().mkpath(QFileInfo(path).path()));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(content), content.size());
}

// Calls use with the next modal dialog of this type, which must close it.
template <typename Dialog, typename Use>
void withDialog(QObject *context, const Use &use)
{
    auto *timer = new QTimer(context);
    QObject::connect(timer, &QTimer::timeout, context, [timer, use] {
        auto *dialog = qobject_cast<Dialog *>(QApplication::activeModalWidget());
        if (!dialog)
            return;
        timer->stop();
        timer->deleteLater();
        use(dialog);
    });
    timer->start(5);
}

void clickButton(QWidget *parent, const QString &text)
{
    for (QPushButton *button : parent->findChildren<QPushButton *>()) {
        if (button->text() == text) {
            button->click();
            return;
        }
    }
    QFAIL(qPrintable(QStringLiteral("No button ") + text));
}

} // namespace

class TstActionsUi : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        const QString python = QStandardPaths::findExecutable(QStringLiteral("python3"));
        if (python.isEmpty())
            QSKIP("python3 is needed to run the fixture plugin");

        // Neither read nor change the settings and actions of the user.
        QVERIFY(m_environment.isValid());
        qputenv("XDG_CONFIG_HOME", QFile::encodeName(m_environment.path()));
        qputenv("XDG_DATA_HOME", QFile::encodeName(m_environment.path()));
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_environment.path());
        QCoreApplication::setOrganizationName(QStringLiteral("AIditorTest"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_actionsui"));

        // A PATH without bwrap, which cannot start everywhere.
        const QString bin = m_environment.filePath(QStringLiteral("bin"));
        QVERIFY(QDir().mkpath(bin));
        QVERIFY(QFile::link(python, bin + QStringLiteral("/python3")));
        qputenv("PATH", QFile::encodeName(bin));
        qputenv("AIDITOR_PLUGIN_PATH", AIDITOR_FIXTURES);
    }

    void init()
    {
        QDir(TemplateStore::defaultConfigDir()).removeRecursively();
        QSettings settings;
        settings.clear();
        settings.setValue(QStringLiteral("lsp/cpp/enabled"), false); // start no real server
        settings.setValue(QStringLiteral("plugins/hostapi/approvedPermissions"),
                          QStringList{"assistant.context", "assistant.edit", "assistant.memory"});
        settings.setValue(QStringLiteral("plugins/hostapi/approvedWithoutSandbox"), true);
        m_dir = std::make_unique<QTemporaryDir>();
        QVERIFY(m_dir->isValid());
        m_root = QFileInfo(m_dir->path()).canonicalFilePath() + QStringLiteral("/proj");
        writeFile(m_root + QStringLiteral("/main.cpp"), "int main() {}\n");
    }

    void cleanup()
    {
        m_dialog.reset();
        m_window.reset();
        m_dir.reset();
    }

    // Entries ---------------------------------------------------------------

    void noEntriesWithoutAnAssistant()
    {
        openWindow();
        QCOMPARE(menuEntries(), QStringList());
        QCOMPARE(paletteEntries(), QStringList());

        startAssistant();
        QCOMPARE(menuEntries(), kBuiltInEntries);
        m_window->findChild<PluginHost *>()->stopPlugin(kPlugin);
        QTRY_COMPARE(paletteEntries(), QStringList());
        QCOMPARE(menuEntries(), QStringList());
    }

    void entriesComeFromTheRegistry()
    {
        ActionRegistry global;
        QVERIFY(global.setFields(ActionLayer::Global, "review", review("Read & check")).isEmpty());
        QVERIFY(global.setFields(ActionLayer::Global, "fix", {{"title", "Repair"}}).isEmpty());
        QVERIFY(global.setFields(ActionLayer::Global, "tests", {{"enabled", false}}).isEmpty());
        QVERIFY(global.setFields(ActionLayer::Global, "document", {{"order", 5}}).isEmpty());
        ActionRegistry project(m_root);
        QVERIFY(project
                    .setFields(ActionLayer::Project, "explain",
                               {{"title", "Project"}, {"menus", QJsonArray{"editor"}}})
                    .isEmpty());

        openWindow();
        startAssistant();
        QCOMPARE(menuEntries(), QStringList({"Document", "Project", "Repair", "Refactor with AI",
                                             "Read & check"}));
        QCOMPARE(paletteEntries(),
                 QStringList({"Document", "Repair", "Refactor with AI", "Read & check"}));

        // Another project has its own changes.
        const QString other = m_dir->filePath(QStringLiteral("other"));
        QVERIFY(QDir().mkpath(other));
        m_window->showAllPanels(other);
        QTRY_COMPARE(paletteEntries(),
                     QStringList({"Document", "Explain", "Repair", "Refactor with AI",
                                  "Read & check"}));
    }

    void entriesFollowTheSelection()
    {
        ActionRegistry global;
        QVERIFY(global.setFields(ActionLayer::Global, "fix", {{"needs", "selection"}}).isEmpty());
        openWindow();
        startAssistant();

        const auto isFixEnabled = [this] {
            bool enabled = false;
            withMenu([&](QMenu *menu) {
                enabled = menu->findChild<QAction *>(QStringLiteral("aiAction_fix"))->isEnabled();
            });
            return enabled;
        };
        QVERIFY(!isFixEnabled());
        QVERIFY(!paletteEntries().contains("Fix"));
        editor()->selectAll();
        QVERIFY(isFixEnabled());
        QVERIFY(paletteEntries().contains("Fix"));
    }

    void entryFillsTheAssistantInput()
    {
        openWindow();
        startAssistant();
        auto *input = m_window->findChild<QPlainTextEdit *>(QStringLiteral("assistantInput"));
        QVERIFY(input);
        input->setPlainText(QStringLiteral("a draft"));

        editor()->selectAll();
        withMenu([](QMenu *menu) {
            menu->findChild<QAction *>(QStringLiteral("aiAction_explain"))->trigger();
        });
        QVERIFY2(input->toPlainText().startsWith(kExplainStart), qPrintable(input->toPlainText()));
        input->undo();
        QCOMPARE(input->toPlainText(), QStringLiteral("a draft"));

        showPalette();
        QTest::keyClicks(QApplication::focusWidget(), QStringLiteral("assistantexplain"));
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Return);
        QVERIFY2(input->toPlainText().startsWith(kExplainStart), qPrintable(input->toPlainText()));
    }

    void entryAsksForRequiredInput()
    {
        QJsonObject fields = review();
        fields.insert("template", "Rename to {{input}}.");
        fields.insert("input", QJsonObject{{"mode", "required"}, {"label", "<b>New</b> name"}});
        ActionRegistry global;
        QVERIFY(global.setFields(ActionLayer::Global, "review", fields).isEmpty());
        openWindow();
        startAssistant();

        const auto answer = [this](const QString &text, int result) {
            withDialog<QInputDialog>(m_window.get(), [=](QInputDialog *dialog) {
                QCOMPARE(dialog->labelText(), "<b>New</b> name");
                QCOMPARE(dialog->findChild<QLabel *>()->textFormat(), Qt::PlainText);
                dialog->setTextValue(text);
                dialog->done(result);
            });
            withMenu([](QMenu *menu) {
                menu->findChild<QAction *>(QStringLiteral("aiAction_review"))->trigger();
            });
        };
        auto *input = m_window->findChild<QPlainTextEdit *>(QStringLiteral("assistantInput"));
        answer("total", QDialog::Rejected);
        QCOMPARE(input->toPlainText(), QString());
        answer("total", QDialog::Accepted);
        QVERIFY2(input->toPlainText().startsWith("Rename to total."),
                 qPrintable(input->toPlainText()));
    }

    void damagedFileIsReported()
    {
        const QString path = TemplateStore::defaultConfigDir() + QStringLiteral("/actions.json");
        writeFile(path, "{ damaged");
        openWindow();
        QSignalSpy messages(m_window->statusBar(), &QStatusBar::messageChanged);
        startAssistant();
        QCOMPARE(menuEntries(), kBuiltInEntries);
        QVERIFY(std::ranges::any_of(messages, [&](const QList<QVariant> &message) {
            return message.first().toString().contains(path);
        }));

        openSettings();
        QVERIFY(notice()->text().remove(QChar(0x200B)).contains(path));
    }

    void settingsChangeTheEntries()
    {
        openWindow();
        startAssistant();
        QAction *settings = nullptr;
        for (QAction *action : m_window->findChildren<QAction *>()) {
            if (action->text().remove(QLatin1Char('&')).startsWith("Settings"))
                settings = action;
        }
        QVERIFY(settings);
        withDialog<SettingsDialog>(m_window.get(), [this](SettingsDialog *dialog) {
            auto *title = dialog->findChild<QLineEdit *>(QStringLiteral("actionField_title"));
            auto *list = dialog->findChild<QListWidget *>(QStringLiteral("actionsList"));
            QTRY_VERIFY(list->count() > 0);
            selectIn(list, "Explain");
            title->setText("Tell me");
            dialog->accept();
        });
        settings->trigger();
        QTRY_VERIFY(menuEntries().contains("Tell me"));
        QVERIFY(paletteEntries().contains("Tell me"));
    }

    // Settings page ---------------------------------------------------------

    void editsAreSavedWithApply()
    {
        openSettings();
        select("Fix");
        title()->setText("Repair");
        templateText()->setPlainText("Repair {{selection}}.");
        QCOMPARE(ActionRegistry().action("fix")->title, "Fix"); // only a draft

        select("Explain"); // and back: the draft stays
        select("Repair");
        QCOMPARE(templateText()->toPlainText(), "Repair {{selection}}.");
        clickButton(m_dialog.get(), "Apply");
        QTRY_COMPARE(ActionRegistry().action("fix")->title, "Repair");
        const ActionRegistry saved;
        QCOMPARE(saved.action("fix")->templateText, "Repair {{selection}}.");
        QCOMPARE(saved.entry("fix")->globalFields, QStringList({"template", "title"}));
        QVERIFY(m_dialog->isVisible());
    }

    void projectEditsStayInTheProject()
    {
        openSettings();
        child<QRadioButton>("actionsProject")->setChecked(true);
        select("Fix");
        title()->setText("Repair here");
        child<QCheckBox>("actionMenu_palette")->setChecked(false);
        m_dialog->accept();
        QTRY_VERIFY(!m_dialog->isVisible());

        QCOMPARE(ActionRegistry().action("fix")->title, "Fix");
        const Action fix = ActionRegistry(m_root).action("fix").value();
        QCOMPARE(fix.title, "Repair here");
        QVERIFY(!fix.menus.contains(Action::Menu::Palette));
        QVERIFY(fix.menus.contains(Action::Menu::Editor));
        QVERIFY(fix.menus.contains(Action::Menu::Dock)); // not shown, so not changed
    }

    void projectNeedsAFolder()
    {
        openSettings({});
        QVERIFY(!child<QRadioButton>("actionsProject")->isEnabled());
    }

    void invalidEditIsNotSaved()
    {
        openSettings();
        select("Fix");
        templateText()->setPlainText("Fix {{selction}}.");
        QCOMPARE(problemOf("actionField_template"),
                 "Unknown placeholder {{selction}} at character 5");
        select("Explain");
        m_dialog->accept();
        QVERIFY(m_dialog->isVisible());
        QCOMPARE(templateText()->toPlainText(), "Fix {{selction}}."); // leads to the problem
        QVERIFY(notice()->isVisible());

        origin("actionField_template")->click(); // "Reset"
        QCOMPARE(problemOf("actionField_template"), QString());
        m_dialog->accept();
        QTRY_VERIFY(!m_dialog->isVisible());
        QVERIFY(ActionRegistry().entry("fix")->globalFields.isEmpty());
    }

    void resetOfFieldActionAndAll()
    {
        ActionRegistry global;
        QVERIFY(global
                    .setFields(ActionLayer::Global, "fix",
                               {{"title", "Repair"}, {"order", 99}, {"template", "Fix it."}})
                    .isEmpty());
        QVERIFY(global.setFields(ActionLayer::Global, "explain", {{"title", "Tell"}}).isEmpty());
        QVERIFY(global.setFields(ActionLayer::Global, "review", review()).isEmpty());
        openSettings();

        select("Repair");
        QVERIFY(origin("actionField_title")->isEnabled());
        QVERIFY(!origin("actionField_needs")->isEnabled()); // "Default"
        origin("actionField_title")->click();
        QTRY_COMPARE(title()->text(), "Fix");
        QCOMPARE(ActionRegistry().entry("fix")->globalFields, QStringList({"order", "template"}));

        child<QPushButton>("actionReset")->click();
        QTRY_VERIFY(templateText()->toPlainText().startsWith("Find and fix the problem in "));
        QVERIFY(ActionRegistry().entry("fix")->globalFields.isEmpty());

        withDialog<QMessageBox>(m_dialog.get(),
                                [](QMessageBox *box) { clickButton(box, "Reset"); });
        child<QPushButton>("actionResetAll")->click();
        QTRY_VERIFY(!titles().contains("Tell"));
        QCOMPARE(titles().filter("Explain").size(), 1);
        QCOMPARE(titles().filter("Review").size(), 1); // a custom action stays
    }

    void resetInTheProjectKeepsTheGlobalChange()
    {
        ActionRegistry project(m_root);
        QVERIFY(project.setFields(ActionLayer::Global, "fix", {{"title", "Global"}}).isEmpty());
        QVERIFY(project.setFields(ActionLayer::Project, "fix", {{"title", "Here"}}).isEmpty());
        openSettings();
        child<QRadioButton>("actionsProject")->setChecked(true);
        select("Here");
        child<QPushButton>("actionReset")->click();
        QTRY_COMPARE(title()->text(), "Global");
        QCOMPARE(origin("actionField_title")->text(), "From global");
        QCOMPARE(ActionRegistry().action("fix")->title, "Global");
    }

    void changedDefaultLeavesTheChoice()
    {
        const QString path = TemplateStore::defaultConfigDir() + QStringLiteral("/actions.json");
        const QByteArray old = R"({"format": "aiditor-actions", "formatVersion": 1, "actions":
            {"fix": {"basedOnRevision": 0, "title": "Mine"}}})";
        writeFile(path, old);
        openSettings();
        select("Explain");
        QVERIFY(!child<QPushButton>("actionKeepMine")->isVisible());
        select("Mine");
        QVERIFY(child<QPushButton>("actionKeepMine")->isVisible());
        child<QPushButton>("actionKeepMine")->click();
        QTRY_VERIFY(!child<QPushButton>("actionKeepMine")->isVisible());
        QCOMPARE(ActionRegistry().action("fix")->title, "Mine");

        writeFile(path, old);
        openSettings();
        select("Mine");
        child<QPushButton>("actionUseDefault")->click();
        QTRY_COMPARE(title()->text(), "Fix");
        QVERIFY(ActionRegistry().entry("fix")->globalFields.isEmpty());
    }

    void newDuplicateAndDelete()
    {
        openSettings();
        child<QPushButton>("actionNew")->click();
        QTRY_COMPARE(title()->text(), "New action");
        QVERIFY(ActionRegistry().action("new-action"));

        select("Fix");
        child<QPushButton>("actionDuplicate")->click();
        QTRY_COMPARE(title()->text(), "Fix copy");
        const Action copy = ActionRegistry().action("fix-copy").value();
        QCOMPARE(copy.templateText, ActionRegistry().action("fix")->templateText);

        withDialog<QMessageBox>(m_dialog.get(),
                                [](QMessageBox *box) { clickButton(box, "Cancel"); });
        child<QPushButton>("actionReset")->click(); // "Delete action…"
        QVERIFY(ActionRegistry().action("fix-copy"));
        withDialog<QMessageBox>(m_dialog.get(),
                                [](QMessageBox *box) { clickButton(box, "Delete"); });
        child<QPushButton>("actionReset")->click();
        QTRY_COMPARE(titles().filter("Fix copy").size(), 0);
        QVERIFY(!ActionRegistry().entry("fix-copy"));
    }

    void previewFollowsTheTemplate()
    {
        openSettings();
        select("Explain");
        auto *preview = child<QPlainTextEdit>("actionPreview");
        QVERIFY2(preview->toPlainText().startsWith(
                     "Explain the selected text (context ctx-2) from \"src/sample.cpp\"."),
                 qPrintable(preview->toPlainText()));
        templateText()->setPlainText("Fix {{selction}} in {{language}}");
        QTRY_COMPARE(preview->toPlainText(), "Fix {{selction}} in C++");
        QCOMPARE(preview->extraSelections().size(), 1); // the inserted value
        const QList<QTextEdit::ExtraSelection> unknown = templateText()->extraSelections();
        QCOMPARE(unknown.size(), 1);
        QCOMPARE(unknown.first().cursor.selectedText(), "{{selction}}");
    }

    void previewUsesTheOpenEditor()
    {
        TemplateContext context;
        context.projectRoot = m_root;
        context.hasFile = true;
        context.filePath = m_root + "/main.py";
        context.language = "Python";
        openSettings(context);
        select("Explain");
        QVERIFY(child<QPlainTextEdit>("actionPreview")
                    ->toPlainText()
                    .startsWith("Explain the open file (context ctx-1) from \"main.py\"."));
    }

    // The descriptions of the built-in actions are too long for a field beside its label.
    void descriptionHasTheFullWidth()
    {
        openSettings();
        select("Document");
        const auto *description = child<QLineEdit>("actionField_description");
        QCOMPARE(description->text(),
                 "Add documentation comments to the selection or the open file.");
        QCOMPARE(description->width(), templateText()->width());
    }

    // Export and import -----------------------------------------------------

    void exportAndImport()
    {
        ActionRegistry global;
        QVERIFY(global.setFields(ActionLayer::Global, "review", review()).isEmpty());
        openSettings();
        auto *page = m_dialog->findChild<ActionsPage *>();
        const QString path = m_dir->filePath("review.aiditor-actions.json");
        page->exportTo(path, {"review"});
        QTRY_VERIFY(notice()->isVisible());
        QVERIFY(QFileInfo::exists(path));

        select("Review");
        withDialog<QMessageBox>(m_dialog.get(),
                                [](QMessageBox *box) { clickButton(box, "Delete"); });
        child<QPushButton>("actionReset")->click();
        QTRY_COMPARE(titles().filter("Review").size(), 0);

        withDialog<ActionImportDialog>(m_dialog.get(), [](ActionImportDialog *dialog) {
            auto *import = dialog->findChild<QPushButton *>("accentButton");
            QVERIFY(!import->isEnabled()); // nothing is chosen for the user
            choose(dialog, "Import");
            import->click();
        });
        page->importFrom(path);
        QTRY_COMPARE(titles().filter("Review").size(), 1);
        QCOMPARE(ActionRegistry().action("review")->toJson(),
                 Action::parse("review", review()).action.toJson());
    }

    void importOfAKnownId()
    {
        const QList<ParsedAction> actions{Action::parse("review", review())};
        ActionImportDialog dialog(actions, {"review"}, QSet<QString>(), ActionLayer::Global);
        QVERIFY(dialog.choices().isEmpty());
        choose(&dialog, "Replace the existing action");
        QCOMPARE(dialog.choices().first().onConflict, ActionRegistry::OnConflict::Replace);
        choose(&dialog, "Import as a copy");
        QCOMPARE(dialog.choices().first().onConflict, ActionRegistry::OnConflict::Copy);

        // The other layer may not know the id, so the question is a new one.
        auto *layer = dialog.findChild<QComboBox *>("actionImportLayer");
        layer->setCurrentIndex(layer->findText("This project"));
        QCOMPARE(dialog.layer(), ActionLayer::Project);
        QVERIFY(dialog.choices().isEmpty());
        choose(&dialog, "Import");
        QCOMPARE(dialog.choices().size(), 1);
    }

    void importShowsForeignText()
    {
        QJsonObject hidden = review("Re\u200Bview");
        hidden.insert("template", "Review\n{{selection}}\u202E");
        QJsonObject invalid = review();
        invalid.remove("needs");
        ActionImportDialog dialog({Action::parse("a", hidden), Action::parse("b", invalid)}, {}, {},
                                  ActionLayer::Global);
        dialog.show();
        QCOMPARE(dialog.findChild<QLabel *>("actionImportTitle")->text(), "Re[U+200B]view");
        QCOMPARE(dialog.findChild<QPlainTextEdit *>("actionPreview")->toPlainText(),
                 "Review\n{{selection}}[U+202E]");
        QVERIFY(dialog.findChild<QLabel *>("actionNote")->property("warning").toBool());

        dialog.findChild<QListWidget *>("actionImportList")->setCurrentRow(1);
        QVERIFY(!dialog.findChild<QComboBox *>("actionImportChoice")->isEnabled());
    }

    void refusedImportSaysWhy()
    {
        const QString path = m_dir->filePath("other.json");
        writeFile(path, "{}");
        openSettings();
        m_dialog->findChild<ActionsPage *>()->importFrom(path);
        QTRY_VERIFY(notice()->isVisible());
        QVERIFY(notice()->text().remove(QChar(0x200B)).startsWith(path));
    }

private:
    void openWindow()
    {
        m_window = std::make_unique<MainWindow>();
        m_window->showAllPanels(m_root);
        m_window->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_window.get()));
        m_window->openFile(m_root + QStringLiteral("/main.cpp"));
        QVERIFY(editor());
    }

    void startAssistant()
    {
        auto *host = m_window->findChild<PluginHost *>();
        QVERIFY(host->startPlugin(kPlugin, nullptr));
        QTRY_VERIFY(!menuEntries().isEmpty());
    }

    EditorWidget *editor() const
    {
        return m_window->findChild<EditorWidget *>();
    }

    // Opens the context menu of the editor as the keyboard does.
    void withMenu(const std::function<void(QMenu *)> &use) const
    {
        QContextMenuEvent event(QContextMenuEvent::Keyboard, QPoint(5, 5),
                                editor()->viewport()->mapToGlobal(QPoint(5, 5)));
        QApplication::sendEvent(editor()->viewport(), &event);
        QPointer<QMenu> menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        QVERIFY(menu);
        use(menu);
        if (menu)
            menu->close();
    }

    QStringList menuEntries() const
    {
        QStringList entries;
        withMenu([&entries](QMenu *menu) {
            for (QAction *action : menu->actions()) {
                if (!action->menu() || action->menu()->title() != "Assistant")
                    continue;
                for (QAction *entry : action->menu()->actions())
                    entries << entry->text().replace("&&", "&");
            }
        });
        return entries;
    }

    CommandPalette *showPalette() const
    {
        auto *palette = m_window->findChild<CommandPalette *>();
        for (QAction *action : m_window->actions()) {
            if (action->shortcut() == QKeySequence(QStringLiteral("Ctrl+Shift+P")))
                action->trigger();
        }
        return palette;
    }

    QStringList paletteEntries() const
    {
        CommandPalette *palette = showPalette();
        const auto *list = palette->findChild<QListWidget *>();
        const QString prefix = QStringLiteral("Assistant: ");
        QStringList entries;
        for (int i = 0; i < list->count(); ++i) {
            if (list->item(i)->text().startsWith(prefix))
                entries << list->item(i)->text().sliced(prefix.size());
        }
        palette->hide();
        return entries;
    }

    void openSettings()
    {
        TemplateContext context;
        context.projectRoot = m_root;
        openSettings(context);
    }

    void openSettings(const TemplateContext &context)
    {
        m_dialog = std::make_unique<SettingsDialog>();
        m_dialog->setActionContext(context);
        m_dialog->setCurrentPage(5);
        m_dialog->show();
        QTRY_VERIFY(child<QListWidget>("actionsList")->count() > 0);
    }

    template <typename Widget>
    Widget *child(const char *name) const
    {
        return m_dialog->findChild<Widget *>(QLatin1String(name));
    }
    QLineEdit *title() const
    {
        return child<QLineEdit>("actionField_title");
    }
    QPlainTextEdit *templateText() const
    {
        return child<QPlainTextEdit>("actionField_template");
    }
    // The last one below the form; the others belong to parts of the page.
    QLabel *notice() const
    {
        return m_dialog->findChild<ActionsPage *>()->findChild<QLabel *>(
            "actionNote", Qt::FindDirectChildrenOnly);
    }

    // Each field has one origin and one problem, in the order of the form.
    template <typename Widget>
    Widget *ofField(const char *name, const char *field) const
    {
        static const QStringList fields{"title", "description", "template", "needs",
                                        "input", "menus",       "order",    "enabled"};
        return m_dialog->findChildren<Widget *>(QLatin1String(name))
            .at(fields.indexOf(QString(field).remove("actionField_")));
    }
    QPushButton *origin(const char *field) const
    {
        return ofField<QPushButton>("actionOrigin", field);
    }
    QString problemOf(const char *field) const
    {
        return ofField<QLabel>("actionProblem", field)->text();
    }

    static void selectIn(QListWidget *list, const QString &title)
    {
        for (int i = 0; i < list->count(); ++i) {
            if (list->item(i)->text().section(QLatin1Char('\n'), 0, 0) == title) {
                list->setCurrentRow(i);
                return;
            }
        }
        QFAIL(qPrintable("No action " + title));
    }
    void select(const QString &title) const
    {
        selectIn(child<QListWidget>("actionsList"), title);
    }
    QStringList titles() const
    {
        QStringList titles;
        const auto *list = child<QListWidget>("actionsList");
        for (int i = 0; i < list->count(); ++i)
            titles << list->item(i)->text().section(QLatin1Char('\n'), 0, 0);
        return titles;
    }

    static void choose(ActionImportDialog *dialog, const QString &text)
    {
        auto *choice = dialog->findChild<QComboBox *>("actionImportChoice");
        const int index = choice->findText(text);
        QVERIFY2(index >= 0, qPrintable(text));
        choice->setCurrentIndex(index);
        emit choice->activated(index); // as a click does
    }

    QTemporaryDir m_environment;
    std::unique_ptr<QTemporaryDir> m_dir;
    QString m_root;
    std::unique_ptr<MainWindow> m_window;
    std::unique_ptr<SettingsDialog> m_dialog;
};

QTEST_MAIN(TstActionsUi)
#include "tst_actionsui.moc"
