// Actions of the assistant: layers, reset, checks, preview, export and import.
// Expected values come from docs/design/ai-actions-and-memory.md, section 2.
#include <QtTest>

#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryDir>

#include <memory>

#include "ai/ActionRegistry.h"
#include "ai/TemplateRenderer.h"

namespace {

using Kind = Action::ContextKind;

QJsonObject object(const char *json)
{
    QJsonParseError error;
    const QJsonObject result = QJsonDocument::fromJson(json, &error).object();
    if (error.error != QJsonParseError::NoError)
        qFatal("Invalid JSON in the test: %s", json);
    return result;
}

QByteArray actionFile(const QByteArray &actions)
{
    return R"({"format": "aiditor-actions", "formatVersion": 1, "actions": )" + actions + "}";
}

// The custom action of the design.
const char *const kReview = R"({
    "title": "Review",
    "template": "Review {{selection}} from {{file}}. List real defects only.",
    "needs": "selectionOrFile",
    "context": ["selection", "file"],
    "output": { "kind": "text" },
    "rights": { "read": "project", "edit": "none", "memory": "read" },
    "order": 50
})";

Action actionWith(const QString &templateText, Action::InputMode input = Action::InputMode::None)
{
    Action action;
    action.needs = Action::Needs::SelectionOrFile;
    action.context = {Kind::Selection, Kind::File};
    action.templateText = templateText;
    action.inputMode = input;
    return action;
}

QStringList fieldsOf(const ActionProblems &problems)
{
    QStringList fields;
    for (const ActionProblem &problem : problems)
        fields << problem.field;
    return fields;
}

void writeFile(const QString &path, const QByteArray &content)
{
    QVERIFY(QDir().mkpath(QFileInfo(path).path()));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(content), content.size());
}

QByteArray readFile(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

} // namespace

class TstActions : public QObject {
    Q_OBJECT

    std::unique_ptr<QTemporaryDir> m_config;
    std::unique_ptr<QTemporaryDir> m_project;

    ActionRegistry registry() const
    {
        return ActionRegistry(m_project->path(), m_config->path());
    }
    QString globalFile() const
    {
        return m_config->filePath(QStringLiteral("actions.json"));
    }

private slots:
    void init()
    {
        m_config = std::make_unique<QTemporaryDir>();
        m_project = std::make_unique<QTemporaryDir>();
        QVERIFY(m_config->isValid() && m_project->isValid());
    }

    void builtInActions()
    {
        const ActionRegistry actions = registry();
        QStringList ids;
        for (const ActionRegistry::Entry &entry : actions.entries()) {
            QVERIFY2(entry.isUsable(), qPrintable(entry.action.id));
            QVERIFY(entry.builtIn);
            ids << entry.action.id;
        }
        QCOMPARE(ids, QStringList({"chat", "explain", "fix", "refactor", "tests", "document"}));

        const Action fix = actions.action("fix").value();
        QCOMPARE(fix.title, "Fix");
        QCOMPARE(fix.needs, Action::Needs::SelectionOrFile);
        QCOMPARE(fix.inputMode, Action::InputMode::Optional);
        QCOMPARE(fix.inputLabel, "What is wrong?");
        QCOMPARE(fix.context, QList({Kind::Selection, Kind::File}));
        QCOMPARE(fix.contextTokens, 6000);
        QCOMPARE(fix.output, Action::OutputKind::Diff);
        QCOMPARE(fix.read, Action::ReadRight::Project);
        QCOMPARE(fix.edit, Action::EditRight::File);
        QCOMPARE(fix.memory, Action::MemoryRight::Propose);
        QCOMPARE(fix.menus,
                 QList({Action::Menu::Editor, Action::Menu::Dock, Action::Menu::Palette}));

        const Action refactor = actions.action("refactor").value();
        QCOMPARE(refactor.title, "Refactor with AI");
        QCOMPARE(refactor.needs, Action::Needs::SelectionOrFile);
        QCOMPARE(refactor.context, QList({Kind::Selection, Kind::Surroundings}));
        QCOMPARE(refactor.output, Action::OutputKind::Diff);
        QCOMPARE(refactor.edit, Action::EditRight::File);
        QCOMPARE(refactor.memory, Action::MemoryRight::Read);
        QCOMPARE(refactor.menus,
                 QList({Action::Menu::Editor, Action::Menu::Dock, Action::Menu::Palette}));
        QVERIFY(actions.warnings().isEmpty());
    }

    // The example of section 2.6, with the result that is stated there.
    void layersOfTheDesign()
    {
        ActionRegistry actions = registry();
        const QString shortText = "Explain {{selection}} from {{file}} in at most five sentences.";
        QVERIFY(
            actions.setFields(ActionLayer::Global, "explain", {{"template", shortText}}).isEmpty());
        QVERIFY(actions.setFields(ActionLayer::Global, "review", object(kReview)).isEmpty());
        QVERIFY(actions
                    .setFields(ActionLayer::Project, "fix", object(R"({"rights":
                        {"read": "project", "edit": "selection", "memory": "none"}})"))
                    .isEmpty());
        QVERIFY(
            actions.setFields(ActionLayer::Project, "document", {{"enabled", false}}).isEmpty());

        const Action builtInFix = ActionRegistry({}, m_project->path()).action("fix").value();
        const ActionRegistry reopened = registry();
        QCOMPARE(reopened.action("explain")->templateText, shortText);
        QCOMPARE(reopened.action("explain")->title, "Explain");
        QCOMPARE(reopened.action("fix")->templateText, builtInFix.templateText);
        QCOMPARE(reopened.action("fix")->edit, Action::EditRight::Selection);
        QCOMPARE(reopened.action("fix")->memory, Action::MemoryRight::None);
        QVERIFY(!reopened.action("document"));
        QVERIFY(reopened.entry("document")->problems.isEmpty());
        QVERIFY(reopened.action("review"));
        QVERIFY(!reopened.entry("review")->builtIn);
        QVERIFY(reopened.action("tests"));
        QVERIFY(reopened.action("chat"));
        QCOMPARE(reopened.entry("explain")->globalFields, QStringList("template"));
        QCOMPARE(reopened.entry("fix")->projectFields, QStringList("rights"));
        QCOMPARE(reopened.entry("fix")->globalFields, QStringList());
    }

    void projectWinsOverGlobal()
    {
        ActionRegistry actions = registry();
        QVERIFY(actions.setFields(ActionLayer::Project, "fix", {{"title", "Project"}}).isEmpty());
        QVERIFY(actions.setFields(ActionLayer::Global, "fix", {{"title", "Global"}, {"order", 7}})
                    .isEmpty());
        QCOMPARE(actions.action("fix")->title, "Project");
        QCOMPARE(actions.action("fix")->order, 7);

        const QTemporaryDir otherProject;
        QCOMPARE(ActionRegistry(otherProject.path(), m_config->path()).action("fix")->title,
                 "Global");
        QCOMPARE(ActionRegistry({}, m_config->path()).action("fix")->title, "Global");
        // A repository neither gets nor brings a file with actions.
        QVERIFY(QDir(m_project->path())
                    .isEmpty(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot));
    }

    void projectLayerNeedsAProject()
    {
        ActionRegistry actions({}, m_config->path());
        QVERIFY(!actions.setFields(ActionLayer::Project, "fix", {{"title", "X"}}).isEmpty());
        QCOMPARE(actions.action("fix")->title, "Fix");
    }

    void reset()
    {
        ActionRegistry actions = registry();
        QVERIFY(actions.setFields(ActionLayer::Global, "fix", {{"title", "Global"}, {"order", 7}})
                    .isEmpty());
        QVERIFY(actions.setFields(ActionLayer::Project, "fix", {{"title", "Project"}, {"order", 8}})
                    .isEmpty());
        QVERIFY(actions.setFields(ActionLayer::Project, "tests", {{"title", "T"}}).isEmpty());

        // A project goes back to the global value, not to the built-in one.
        QVERIFY(actions.resetField(ActionLayer::Project, "fix", "title").isEmpty());
        QCOMPARE(actions.action("fix")->title, "Global");
        QCOMPARE(actions.action("fix")->order, 8);
        QVERIFY(actions.resetAction(ActionLayer::Project, "fix").isEmpty());
        QCOMPARE(actions.action("fix")->order, 7);
        QCOMPARE(actions.action("tests")->title, "T");
        QVERIFY(actions.resetAction(ActionLayer::Global, "fix").isEmpty());

        const ActionRegistry reopened = registry();
        QCOMPARE(reopened.action("fix")->title, "Fix");
        QCOMPARE(reopened.action("fix")->order, 20);
        QCOMPARE(reopened.entry("fix")->globalFields, QStringList());
    }

    void resetOfTheLastFieldEndsTheOverride()
    {
        ActionRegistry actions = registry();
        QVERIFY(actions.setFields(ActionLayer::Global, "fix", {{"title", "X"}}).isEmpty());
        QVERIFY(actions.resetField(ActionLayer::Global, "fix", "title").isEmpty());
        QCOMPARE(object(readFile(globalFile())).value("actions").toObject(), QJsonObject());
    }

    void resetBuiltInActionsKeepsCustomOnes()
    {
        ActionRegistry actions = registry();
        QVERIFY(actions.setFields(ActionLayer::Global, "fix", {{"title", "X"}}).isEmpty());
        QVERIFY(actions.setFields(ActionLayer::Global, "explain", {{"order", 3}}).isEmpty());
        QVERIFY(actions.setFields(ActionLayer::Global, "review", object(kReview)).isEmpty());
        QVERIFY(actions.resetBuiltInActions(ActionLayer::Global).isEmpty());
        QCOMPARE(actions.action("fix")->title, "Fix");
        QCOMPARE(actions.action("explain")->order, 10);
        QVERIFY(actions.action("review"));

        QVERIFY(actions.resetAction(ActionLayer::Global, "review").isEmpty());
        QVERIFY(!actions.entry("review"));
    }

    void resetIsRefusedIfTheResultIsInvalid()
    {
        ActionRegistry actions = registry();
        QVERIFY(
            actions
                .setFields(ActionLayer::Global, "explain", object(R"({"output": {"kind": "diff"},
                        "rights": {"read": "project", "edit": "file", "memory": "read"}})"))
                .isEmpty());
        QCOMPARE(fieldsOf(actions.resetField(ActionLayer::Global, "explain", "output")),
                 QStringList("rights.edit"));
        QCOMPARE(actions.action("explain")->output, Action::OutputKind::Diff);
        QVERIFY(actions.resetAction(ActionLayer::Global, "explain").isEmpty());
        QCOMPARE(actions.action("explain")->output, Action::OutputKind::Text);
    }

    void newerDefault()
    {
        writeFile(globalFile(), actionFile(R"({"fix": {"basedOnRevision": 0, "title": "Mine"}})"));
        ActionRegistry actions = registry();
        QVERIFY(actions.isDefaultNewer(ActionLayer::Global, "fix"));
        QCOMPARE(actions.action("fix")->title, "Mine");

        // Another change does not answer the question.
        QVERIFY(actions.setFields(ActionLayer::Global, "fix", {{"order", 5}}).isEmpty());
        QVERIFY(actions.isDefaultNewer(ActionLayer::Global, "fix"));
        QVERIFY(actions.keepChanges(ActionLayer::Global, "fix").isEmpty());
        QVERIFY(!actions.isDefaultNewer(ActionLayer::Global, "fix"));
        QCOMPARE(actions.action("fix")->title, "Mine");

        QVERIFY(actions.setFields(ActionLayer::Global, "tests", {{"order", 5}}).isEmpty());
        QVERIFY(!actions.isDefaultNewer(ActionLayer::Global, "tests"));
    }

    void invalidActions_data()
    {
        QTest::addColumn<QString>("id");
        QTest::addColumn<QByteArray>("changes"); // to the custom action of the design
        QTest::addColumn<QString>("field");

        const auto row = [](const char *name, const char *changes, const char *field,
                            const char *id = "review") {
            QTest::newRow(name) << QString(id) << QByteArray(changes) << QString(field);
        };
        row("id with upper case", "{}", "id", "Review");
        row("id with 41 characters", "{}", "id", "a1234567890123456789012345678901234567890");
        row("reserved id", "{}", "id", "remember");
        row("title missing", R"({"title": null})", "title");
        row("title empty", R"({"title": " "})", "title");
        row("title with two lines", R"({"title": "a\nb"})", "title");
        row("title no text", R"({"title": 1})", "title");
        row("template empty", R"({"template": ""})", "template");
        row("unknown placeholder", R"({"template": "Fix {{selction}}"})", "template");
        row("unknown field", R"({"revision": 1})", "revision");
        row("unknown field inside", R"({"output": {"kind": "text", "x": 1}})", "output.x");
        row("unknown name", R"({"needs": "everything"})", "needs");
        row("context twice", R"({"context": ["file", "file"]})", "context");
        row("context no list", R"({"context": "file"})", "context");
        row("right missing", R"({"rights": {"read": "project", "edit": "none"}})", "rights.memory");
        row("rights no object", R"({"rights": true})", "rights");
        row("order too large", R"({"order": 10000})", "order");
        row("order no integer", R"({"order": 1.5})", "order");
        row("context budget too small", R"({"contextTokens": 199})", "contextTokens");
        row("context budget too large", R"({"contextTokens": 100001})", "contextTokens");
        row("context budget no integer", R"({"contextTokens": "4000"})", "contextTokens");
        row("enabled no boolean", R"({"enabled": "yes"})", "enabled");
        row("text with edits",
            R"({"rights": {"read": "project", "edit": "file", "memory": "read"}})", "rights.edit");
        row("diff without edits", R"({"output": {"kind": "diff"}})", "rights.edit");
        row("input without field", R"({"template": "{{input}}"})", "template");
        row("file without need", R"({"needs": "nothing", "context": [], "template": "{{file}}"})",
            "template");
        row("context without need", R"({"needs": "nothing", "template": "Hi"})", "context");
        row("selection needs only file", R"({"needs": "file"})", "template");
        row("chat disabled", R"({"enabled": false, "template": "{{input}}",
            "input": {"mode": "required"}})",
            "enabled", "chat");
        row("chat without input", R"({"template": "Hi"})", "template", "chat");
    }

    void invalidActions()
    {
        QFETCH(QString, id);
        QFETCH(QByteArray, changes);
        QFETCH(QString, field);

        QJsonObject fields = object(kReview);
        const QJsonObject changed = object(changes);
        for (auto it = changed.begin(); it != changed.end(); ++it)
            fields.insert(it.key(), it.value());

        ActionRegistry actions = registry();
        QCOMPARE(fieldsOf(actions.setFields(ActionLayer::Global, id, fields)), QStringList(field));
        QVERIFY(!QFile::exists(globalFile()));
    }

    void contextBudgetIsActionData()
    {
        ActionRegistry actions = registry();
        QVERIFY(actions.setFields(ActionLayer::Global, "review", object(kReview)).isEmpty());
        QCOMPARE(actions.action("review")->contextTokens, 4000); // the default
        QVERIFY(
            actions.setFields(ActionLayer::Project, "fix", {{"contextTokens", 1500}}).isEmpty());
        QCOMPARE(registry().action("fix")->contextTokens, 1500);
        QCOMPARE(ActionRegistry({}, m_config->path()).action("fix")->contextTokens, 6000);
    }

    void templateLimitIsInBytes()
    {
        QJsonObject fields = object(kReview);
        fields.insert("template", QString(8192, QChar(0xE9))); // two bytes each
        QVERIFY(Action::parse("review", fields).problems.isEmpty());
        fields.insert("template", QString(8192, QChar(0xE9)) + "a");
        QCOMPARE(fieldsOf(Action::parse("review", fields).problems), QStringList("template"));
    }

    void oneInvalidActionLeavesTheOthersUsable()
    {
        writeFile(globalFile(), actionFile(R"({"fix": {"colour": "red"}, "tests": 5,
                                              "explain": {"title": "Mine"}})"));
        ActionRegistry actions = registry();
        QVERIFY(!actions.action("fix"));
        QCOMPARE(fieldsOf(actions.entry("fix")->problems), QStringList("colour"));
        QVERIFY(!actions.action("tests"));
        QCOMPARE(actions.action("explain")->title, "Mine");
        QVERIFY(actions.warnings().isEmpty());

        QVERIFY(actions.resetAction(ActionLayer::Global, "tests").isEmpty());
        QVERIFY(actions.action("tests"));
    }

    void ignoredFileIsNeverOverwritten_data()
    {
        QTest::addColumn<QByteArray>("content");
        QTest::newRow("damaged") << QByteArray(R"({"format": "aiditor-actions",)");
        QTest::newRow("empty") << QByteArray();
        QTest::newRow("newer") << QByteArray(
            R"({"format": "aiditor-actions", "formatVersion": 2, "actions": {}})");
    }

    void ignoredFileIsNeverOverwritten()
    {
        QFETCH(QByteArray, content);
        writeFile(globalFile(), content);
        ActionRegistry actions = registry();
        QCOMPARE(actions.warnings().size(), 1);
        QVERIFY(actions.warnings().first().startsWith(globalFile()));
        QCOMPARE(actions.action("fix")->title, "Fix");

        QVERIFY(!actions.setFields(ActionLayer::Global, "fix", {{"title", "X"}}).isEmpty());
        QCOMPARE(readFile(globalFile()), content);
        QCOMPARE(actions.action("fix")->title, "Fix");
    }

    void twoWindowsKeepEachOthersChanges()
    {
        ActionRegistry first = registry();
        ActionRegistry second = registry();
        QVERIFY(first.setFields(ActionLayer::Global, "fix", {{"title", "First"}}).isEmpty());
        QVERIFY(second.setFields(ActionLayer::Global, "tests", {{"title", "Second"}}).isEmpty());
        first.reload();
        QCOMPARE(first.action("fix")->title, "First");
        QCOMPARE(first.action("tests")->title, "Second");
    }

    void fileIsPrivate()
    {
        ActionRegistry actions = registry();
        QVERIFY(actions.setFields(ActionLayer::Global, "fix", {{"title", "X"}}).isEmpty());
        const QFile::Permissions others = QFile::ReadGroup | QFile::WriteGroup | QFile::ExeGroup |
                                          QFile::ReadOther | QFile::WriteOther | QFile::ExeOther;
        QCOMPARE(QFile::permissions(globalFile()) & others, QFile::Permissions());
    }

    void rendering_data()
    {
        QTest::addColumn<QString>("source");
        QTest::addColumn<TemplateContext>("context");
        QTest::addColumn<Action::InputMode>("input");
        QTest::addColumn<QString>("text");
        QTest::addColumn<QList<Kind>>("attached");

        const TemplateContext selected{true,
                                       true,
                                       "/home/me/demo/src/util/clamp.cpp",
                                       "/home/me/demo",
                                       "C++",
                                       "  it returns 250 for 250 "};
        TemplateContext noSelection = selected;
        noSelection.hasSelection = false;
        TemplateContext outside = selected;
        outside.filePath = "/home/me/secret/other.cpp";
        TemplateContext sibling = selected;
        sibling.filePath = "/home/me/demo2/a\"b.cpp";
        TemplateContext unsaved = selected;
        unsaved.filePath.clear();
        TemplateContext tricky = selected;
        tricky.input = "{{file}} \\{{";

        const auto none = Action::InputMode::None;
        const auto optional = Action::InputMode::Optional;
        const QList<Kind> both{Kind::File, Kind::Selection};
        QTest::newRow("selection")
            << "Fix {{selection}} from {{file}}." << selected << none
            << "Fix the selected text (context ctx-2) from \"src/util/clamp.cpp\"." << both;
        QTest::newRow("open file") << "Fix {{selection}}." << noSelection << none
                                   << "Fix the open file (context ctx-1)." << QList{Kind::File};
        QTest::newRow("outside the project")
            << "{{file}}" << outside << none << "\"other.cpp\"" << both;
        QTest::newRow("folder with the same start")
            << "{{file}}" << sibling << none << "\"a\\\"b.cpp\"" << both;
        QTest::newRow("unsaved") << "{{file}}" << unsaved << none << "\"untitled\"" << both;
        QTest::newRow("language, spaces inside")
            << "Use {{ language }}" << selected << none << "Use C++" << both;
        QTest::newRow("input in place")
            << "A {{input}} B" << selected << optional << "A it returns 250 for 250 B" << both;
        QTest::newRow("input appended")
            << "Fix it. \n"
            << selected << optional
            << "Fix it.\n\nAdditional request from the user: it returns 250 for 250" << both;
        QTest::newRow("no input field") << "Fix it. \n" << selected << none << "Fix it." << both;
        QTest::newRow("input is not searched again")
            << "{{input}} {{language}}" << tricky << optional << "{{file}} \\{{ C++" << both;
        QTest::newRow("literal braces")
            << "\\{{file}} {{ {{1}} {x}" << selected << none << "{{file}} {{ {{1}} {x}" << both;
    }

    void rendering()
    {
        QFETCH(QString, source);
        QFETCH(TemplateContext, context);
        QFETCH(Action::InputMode, input);
        const RenderedTemplate result =
            TemplateRenderer::render(actionWith(source, input), context);
        QTEST(result.text, "text");
        QTEST(result.context, "attached");
        QVERIFY(result.unknown.isEmpty());
    }

    // The task of the package printed in section 4.3.
    void renderingOfTheDesignExample()
    {
        const RenderedTemplate result =
            TemplateRenderer::render(registry().action("fix").value(),
                                     {true, true, "/home/me/src/demo/src/util/clamp.cpp",
                                      "/home/me/src/demo", "C++", "it returns 250 for 250"});
        QCOMPARE(result.text,
                 "Find and fix the problem in the selected text (context ctx-2) from "
                 "\"src/util/clamp.cpp\".\nChange only what the fix needs. Keep the style of the "
                 "file. Then say in two or three sentences what was wrong.\n\nAdditional request "
                 "from the user: it returns 250 for 250");
    }

    void attachedContext()
    {
        Action action = actionWith("Improve {{selection}}");
        const TemplateContext context{true, true, "/p/a.cpp", "/p", "C++", {}};
        action.context = {};
        QCOMPARE(TemplateRenderer::render(action, context).context, QList{Kind::Selection});
        QCOMPARE(TemplateRenderer::render(action, context).text,
                 "Improve the selected text (context ctx-1)");
        action.context = {Kind::Surroundings};
        QCOMPARE(TemplateRenderer::render(action, context).context,
                 QList({Kind::Surroundings, Kind::Selection}));
        action.context = {Kind::Surroundings, Kind::File};
        QCOMPARE(TemplateRenderer::render(action, context).context,
                 QList({Kind::File, Kind::Selection}));
    }

    void previewWithSampleData()
    {
        const Action document = registry().action("document").value();
        const QString expected =
            "Add documentation comments to the selected text (context ctx-2) from "
            "\"src/sample.cpp\".\nUse the usual comment style for C++ and for this file. Describe "
            "purpose, parameters, return value and errors where they are not obvious. Do not "
            "change "
            "code.";
        const RenderedTemplate sample = TemplateRenderer::preview(document);
        QVERIFY(sample.usesSampleData);
        QCOMPARE(sample.text, expected);
        QStringList inserted;
        for (const RenderedTemplate::Range &range : sample.inserted)
            inserted << sample.text.sliced(range.start, range.length);
        QCOMPARE(inserted,
                 QStringList({"the selected text (context ctx-2)", "\"src/sample.cpp\"", "C++"}));

        // An editor that does not meet the needs of the action is not enough.
        QCOMPARE(TemplateRenderer::preview(document, TemplateContext()).text, expected);
    }

    void previewWithCurrentEditor()
    {
        const TemplateContext current{true, false, "/p/main.py", "/p", "Python", {}};
        const ActionRegistry actions = registry();
        const RenderedTemplate preview =
            TemplateRenderer::preview(actions.action("explain").value(), current);
        QVERIFY(!preview.usesSampleData);
        QVERIFY(
            preview.text.startsWith("Explain the open file (context ctx-1) from \"main.py\".\n"));

        const RenderedTemplate chat =
            TemplateRenderer::preview(actions.action("chat").value(), current);
        QVERIFY(chat.usesSampleData);
        QCOMPARE(chat.text, "sample input");
    }

    void previewReportsUnknownPlaceholders()
    {
        QJsonObject fields = object(kReview);
        fields.insert("template", "Fix {{selction}} in {{language}}, {{Foo}}");
        const ParsedAction draft = Action::parse("review", fields);
        QCOMPARE(draft.problems,
                 ActionProblems({{"template", "unknown placeholder {{selction}} at character 5"},
                                 {"template", "unknown placeholder {{Foo}} at character 35"}}));

        const RenderedTemplate preview = TemplateRenderer::preview(draft.action);
        QCOMPARE(preview.text, "Fix {{selction}} in C++, {{Foo}}");
        QCOMPARE(preview.unknown,
                 QList<TemplatePlaceholder>({{"selction", 4, 12}, {"Foo", 34, 7}}));
    }

    void exportAndImport()
    {
        ActionRegistry source = registry();
        QVERIFY(source.setFields(ActionLayer::Global, "review", object(kReview)).isEmpty());
        QVERIFY(source.setFields(ActionLayer::Global, "fix", {{"title", "My fix"}}).isEmpty());
        QVERIFY(source.setFields(ActionLayer::Project, "review", {{"title", "Project"}}).isEmpty());
        const auto file = source.exportActions(ActionLayer::Global, {"review", "fix"});
        QVERIFY(file);

        const QJsonObject document = object(*file);
        QCOMPARE(document.keys(), QStringList({"actions", "exported", "format", "formatVersion"}));
        const QJsonObject review = document.value("actions").toObject().value("review").toObject();
        QCOMPARE(review.value("title").toString(), "Review"); // not the one of the project
        QCOMPARE(review.value("menus").toArray(), QJsonArray({"dock", "palette"})); // a default
        QVERIFY(!file->contains(m_project->path().toUtf8()));
        QVERIFY(!file->contains("evision"));

        const auto imported = ActionRegistry::readImport(*file);
        QVERIFY(imported);
        QList<ActionRegistry::ImportChoice> choices;
        for (const ParsedAction &parsed : *imported) {
            QCOMPARE(parsed.problems, ActionProblems());
            choices.append({parsed.action, ActionRegistry::OnConflict::Replace});
        }
        const QTemporaryDir otherConfig;
        ActionRegistry target({}, otherConfig.path());
        QCOMPARE(target.importActions(ActionLayer::Global, choices).value(),
                 QStringList({"fix", "review"}));

        const ActionRegistry globalOnly({}, m_config->path());
        const ActionRegistry reopened({}, otherConfig.path());
        for (const QString id : {"review", "fix"})
            QCOMPARE(reopened.action(id).value(), globalOnly.action(id).value());
        QVERIFY(!reopened.isDefaultNewer(ActionLayer::Global, "fix"));
    }

    void exportRefusesInvalidActions()
    {
        writeFile(globalFile(), actionFile(R"({"fix": {"colour": "red"}})"));
        const auto file = registry().exportActions(ActionLayer::Global, {"tests", "fix"});
        QVERIFY(!file);
        QCOMPARE(fieldsOf(file.error()), QStringList("fix.colour"));
    }

    void importConflicts()
    {
        ActionRegistry actions = registry();
        QVERIFY(actions.setFields(ActionLayer::Global, "review", object(kReview)).isEmpty());
        QVERIFY(actions.setFields(ActionLayer::Project, "review-2", object(kReview)).isEmpty());
        Action foreign = actions.action("review").value();
        foreign.title = "Foreign";
        using OnConflict = ActionRegistry::OnConflict;

        QCOMPARE(actions.importActions(ActionLayer::Global, {{foreign}}).value(), QStringList());
        QCOMPARE(actions.action("review")->title, "Review");
        // The project already uses review-2, so a global one would change there.
        QCOMPARE(actions.importActions(ActionLayer::Global, {{foreign, OnConflict::Copy}}).value(),
                 QStringList("review-3"));
        QCOMPARE(actions.action("review-3")->title, "Foreign");
        QCOMPARE(actions.action("review")->title, "Review");
        QCOMPARE(
            actions.importActions(ActionLayer::Global, {{foreign, OnConflict::Replace}}).value(),
            QStringList("review"));
        QCOMPARE(actions.action("review")->title, "Foreign");

        // A built-in action is a conflict too, also without changes of the user.
        Action fix = actions.action("fix").value();
        fix.title = "Foreign";
        QCOMPARE(actions.importActions(ActionLayer::Global, {{fix}}).value(), QStringList());
        QCOMPARE(actions.action("fix")->title, "Fix");
    }

    void importSavesAllOrNothing()
    {
        ActionRegistry actions = registry();
        Action good = Action::parse("review", object(kReview)).action;
        Action bad = good;
        bad.id = "bad";
        bad.title.clear();
        const auto result = actions.importActions(ActionLayer::Global, {{good}, {bad}});
        QVERIFY(!result);
        QCOMPARE(fieldsOf(result.error()), QStringList("bad.title"));
        QVERIFY(!actions.entry("review"));
        QVERIFY(!QFile::exists(globalFile()));
    }

    void refusedImport_data()
    {
        QTest::addColumn<QByteArray>("file");
        QTest::newRow("no JSON") << QByteArray("hello");
        QTest::newRow("no object") << QByteArray("[]");
        QTest::newRow("other format")
            << QByteArray(R"({"format": "aiditor-memory", "formatVersion": 1, "actions": {}})");
        QTest::newRow("no version")
            << QByteArray(R"({"format": "aiditor-actions", "actions": {}})");
        QTest::newRow("newer version")
            << QByteArray(R"({"format": "aiditor-actions", "formatVersion": 2, "actions": {}})");
        QTest::newRow("actions no object") << actionFile("[]");
        QTest::newRow("201 actions") << manyActions(201);
        QTest::newRow("too large") << actionFile("{}") + QByteArray(1024 * 1024, ' ');
    }

    void refusedImport()
    {
        QFETCH(QByteArray, file);
        const auto result = ActionRegistry::readImport(file);
        QVERIFY(!result);
        QVERIFY(!result.error().isEmpty());
    }

    void importListsInvalidActions()
    {
        QCOMPARE(ActionRegistry::readImport(manyActions(200))->size(), 200);

        // An import has no lower layer, so a part of an action is not enough.
        const auto result = ActionRegistry::readImport(actionFile(
            QByteArray(R"({"fix": {"title": "X"}, "number": 1, "review": )") + kReview + "}"));
        QVERIFY(result);
        QCOMPARE(result->size(), 3);
        QCOMPARE(result->at(0).action.id, "fix");
        QCOMPARE(fieldsOf(result->at(0).problems),
                 QStringList({"template", "needs", "context", "output", "rights"}));
        QVERIFY(!result->at(1).problems.isEmpty());
        QCOMPARE(result->at(2).problems, ActionProblems());
    }

private:
    static QByteArray manyActions(int count)
    {
        QByteArrayList actions;
        for (int i = 0; i < count; ++i)
            actions << "\"a" + QByteArray::number(i) + "\": {}";
        return actionFile("{" + actions.join(',') + "}");
    }
};

QTEST_GUILESS_MAIN(TstActions)
#include "tst_actions.moc"
