#include "EvalRun.h"

#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QRegularExpression>
#include <QSet>

#include <atomic>
#include <memory>

#include "ai/ContextBuilder.h"
#include "editor/Language.h"
#include "plugins/AssistantTools.h"
#include "plugins/EditApproval.h"

#if defined(AIDITOR_TREE_SITTER_CPP) || defined(AIDITOR_TREE_SITTER_PYTHON)
#define HAS_GRAMMAR

#include <tree_sitter/api.h>

extern "C" {
const TSLanguage *tree_sitter_cpp();
const TSLanguage *tree_sitter_python();
}
#endif

namespace {

// The open file, as the editor would hold it.
class Buffer : public EditBuffers {
public:
    Buffer(QString path, QString text)
        : m_path(std::move(path))
        , m_text(std::move(text))
    {}

    std::optional<QString> bufferText(const QString &absolutePath) const override
    {
        return absolutePath == m_path ? std::optional(m_text) : std::nullopt;
    }
    bool applyEdit(const AcceptedEdit &edit) override
    {
        if (edit.absolutePath != m_path || edit.oldText != m_text)
            return false;
        m_text = edit.newText;
        return true;
    }
    QString text() const
    {
        return m_text;
    }

private:
    QString m_path;
    QString m_text;
};

struct Applied {
    QString text;
    int changedLines = 0;
};

// Suggests the change and accepts it, like a user who agrees to everything.
std::expected<Applied, QString> apply(const EditProposal &proposal, const QString &root,
                                      const QString &text)
{
    Buffer buffer(proposal.absolutePath, text);
    EditApproval approval(&buffer);
    approval.setProjectRoot(root);
    QEventLoop loop;
    ToolResult answer;
    approval.propose(proposal, [&](const ToolResult &result) {
        answer = result;
        loop.quit();
    });
    loop.exec();
    if (!answer.ok)
        return std::unexpected(answer.code);

    const EditApproval::Change change = approval.pending().constFirst();
    QObject::connect(&approval, &EditApproval::changed, &loop, &QEventLoop::quit);
    approval.accept(change.path, change.revision);
    loop.exec();
    if (!approval.pending().isEmpty())
        return std::unexpected(QStringLiteral("not accepted"));
    return Applied{buffer.text(), change.diff.added + change.diff.removed};
}

// Comments that stand for code the model did not write out.
bool hasPlaceholder(const QString &text)
{
    static const QRegularExpression re(
        QStringLiteral(R"((//|#|/\*).*(\.\.\.|…|\brest of\b|\bunchanged\b|\bsame as before\b))"),
        QRegularExpression::CaseInsensitiveOption);
    return text.contains(re);
}

} // namespace

EvalRun::EvalRun(const Action &action, const QString &projectRoot)
    : m_action(action)
    , m_root(QFileInfo(projectRoot).canonicalFilePath())
{}

bool EvalRun::writeFile(const EvalCase &evalCase) const
{
    const QFileInfo target(m_root + u'/' + evalCase.file);
    QFile file(target.filePath());
    return QDir().mkpath(target.path()) && file.open(QIODevice::WriteOnly) &&
           file.write(evalCase.text.toUtf8()) >= 0 && file.flush();
}

std::expected<RunPackage, QString> EvalRun::package(const EvalCase &evalCase,
                                                    EvalContext context) const
{
    if (!writeFile(evalCase))
        return std::unexpected(QStringLiteral("cannot write %1").arg(evalCase.file));
    PackageInput input;
    input.action = m_action;
    input.context = {.hasFile = true,
                     .hasSelection = evalCase.hasSelection(),
                     .filePath = m_root + u'/' + evalCase.file,
                     .projectRoot = m_root,
                     .language = LanguageRegistry::instance().byId(evalCase.languageId)->name,
                     .input = evalCase.input};
    input.text = evalCase.text;
    input.selectionStart = evalCase.selectionStart;
    input.selectionEnd = evalCase.selectionEnd;
    input.run = QStringLiteral("r-eval"); // equal runs give equal packages
    input.conversation = QStringLiteral("c-eval");
    input.rights = {.tools = true, .edit = true, .memory = false};

    if (context != EvalContext::Full) {
        if (context == EvalContext::Quarter)
            input.action.contextTokens /= 4;
        ContextBuilder builder;
        QEventLoop loop;
        ContextBuilder::Result built;
        // Without a language server, which is the poorest context.
        builder.request(input, evalCase.languageId, nullptr,
                        [&](const ContextBuilder::Result &result) {
                            built = result;
                            loop.quit();
                        });
        loop.exec();
        if (!built)
            return std::unexpected(built.error());
        input.builtContext = built->items;
    } else {
        input.action.context.removeAll(Action::ContextKind::Surroundings);
        input.action.context.append(Action::ContextKind::File);
    }
    return PackageBuilder::build(input);
}

QJsonObject EvalRun::stubAnswer(const EvalCase &evalCase, const RunPackage &package)
{
    QString visible;
    for (const QJsonValue &item : package.params[QStringLiteral("context")].toArray())
        visible += item["text"].toString() + u'\n';
    const QStringList visibleLines = visible.split(u'\n');
    const QSet<QString> quotable(visibleLines.cbegin(), visibleLines.cend());

    bool informed = true;
    for (const QString &need : evalCase.needs)
        informed = informed && visible.contains(need);
    for (const QJsonValue &edit : evalCase.informed[QStringLiteral("edits")].toArray()) {
        for (const QString &line : edit["oldText"].toString().split(u'\n'))
            informed = informed && (line.isEmpty() || quotable.contains(line));
    }
    return informed ? evalCase.informed : evalCase.uninformed;
}

EvalScore EvalRun::score(const EvalCase &evalCase, const RunPackage &package,
                         QJsonObject answer) const
{
    EvalScore score;
    const auto failed = [&score](const QString &problem) {
        score.problem = problem;
        return score;
    };

    if (!answer.contains(QStringLiteral("path")))
        answer.insert(QStringLiteral("path"), evalCase.file);
    const ToolOutcome outcome = AssistantTools::run(m_root, QStringLiteral("propose_edit"), answer,
                                                    std::atomic_bool(false));
    if (!outcome.edit)
        return failed(outcome.result.code);
    if (package.editFile && outcome.edit->absolutePath != *package.editFile)
        return failed(QStringLiteral("edit_out_of_scope")); // as PluginHost answers
    const auto applied = apply(*outcome.edit, m_root, evalCase.text);
    if (!applied)
        return failed(applied.error());
    score.applies = true;

    if (!parses(evalCase.languageId, applied->text))
        return failed(QStringLiteral("does not parse"));
    score.parses = true;

    const QStringView before = QStringView(evalCase.text).first(evalCase.regionStart);
    const QStringView after = QStringView(evalCase.text).sliced(evalCase.regionEnd);
    const QStringView result(applied->text);
    if (result.size() < before.size() + after.size() || !result.startsWith(before) ||
        !result.endsWith(after))
        return failed(QStringLiteral("changed outside of the region"));
    score.inRegion = true;

    const QString region =
        result.sliced(before.size(), result.size() - before.size() - after.size()).toString();
    if (hasPlaceholder(region))
        return failed(QStringLiteral("placeholder instead of code"));
    score.complete = true;

    for (const QString &text : evalCase.mustContain) {
        if (!region.contains(text))
            return failed(QStringLiteral("lacks \"%1\"").arg(text));
    }
    for (const QString &text : evalCase.mustNotContain) {
        if (region.contains(text))
            return failed(QStringLiteral("still has \"%1\"").arg(text));
    }
    if (applied->changedLines > evalCase.maxChangedLines) {
        return failed(QStringLiteral("%1 changed lines, at most %2")
                          .arg(applied->changedLines)
                          .arg(evalCase.maxChangedLines));
    }
    score.solved = true;
    return score;
}

EvalResult EvalRun::run(const EvalCase &evalCase, EvalContext context) const
{
    EvalResult result;
    const auto built = package(evalCase, context);
    if (!built) {
        result.score.problem = built.error();
        return result;
    }
    qsizetype bytes = 0;
    for (const QJsonValue &item : built->params[QStringLiteral("context")].toArray())
        bytes += item["text"].toString().toUtf8().size();
    result.tokens = int((bytes + 3) / 4);
    const QJsonObject answer = stubAnswer(evalCase, *built);
    result.informed = answer == evalCase.informed;
    result.score = score(evalCase, *built, answer);
    return result;
}

#ifdef HAS_GRAMMAR
bool EvalRun::parses(const QString &languageId, const QString &text)
{
    const TSLanguage *language = nullptr;
#ifdef AIDITOR_TREE_SITTER_CPP
    if (languageId == QLatin1String("cpp"))
        language = tree_sitter_cpp();
#endif
#ifdef AIDITOR_TREE_SITTER_PYTHON
    if (languageId == QLatin1String("python"))
        language = tree_sitter_python();
#endif
    if (!language)
        return false;
    const std::unique_ptr<TSParser, decltype(&ts_parser_delete)> parser(ts_parser_new(),
                                                                        ts_parser_delete);
    if (!ts_parser_set_language(parser.get(), language))
        return false;
    const QByteArray bytes = text.toUtf8();
    const std::unique_ptr<TSTree, decltype(&ts_tree_delete)> tree(
        ts_parser_parse_string(parser.get(), nullptr, bytes.constData(), uint32_t(bytes.size())),
        ts_tree_delete);
    return tree && !ts_node_has_error(ts_tree_root_node(tree.get()));
}
#else
bool EvalRun::parses(const QString &, const QString &)
{
    return false;
}
#endif
