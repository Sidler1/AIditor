#include "TemplateRenderer.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>

#include <algorithm>

namespace {

using ContextKind = Action::ContextKind;

// Either "\{{", which stands for a literal "{{", or a placeholder with its name
// in group 1.
const QRegularExpression &tokenPattern()
{
    static const QRegularExpression re(
        QStringLiteral("\\\\\\{\\{|\\{\\{\\s*([A-Za-z][A-Za-z0-9_]*)\\s*\\}\\}"));
    return re;
}

QString trimmedEnd(QString text)
{
    while (!text.isEmpty() && text.back().isSpace())
        text.chop(1);
    return text;
}

QString jsonString(const QString &text)
{
    const QByteArray array = QJsonDocument(QJsonArray{text}).toJson(QJsonDocument::Compact);
    return QString::fromUtf8(array.sliced(1, array.size() - 2)); // without the brackets
}

QList<ContextKind> attachedContext(const Action &action, const TemplateContext &context)
{
    const bool refers = TemplateRenderer::uses(action.templateText, QLatin1String("selection"));
    const bool refersToFile =
        refers && !context.hasSelection && action.needs == Action::Needs::SelectionOrFile;

    QList<ContextKind> kinds;
    if (context.hasFile && (action.context.contains(ContextKind::File) || refersToFile))
        kinds.append(ContextKind::File);
    else if (context.hasFile && action.context.contains(ContextKind::Surroundings))
        kinds.append(ContextKind::Surroundings);
    if (context.hasSelection && (action.context.contains(ContextKind::Selection) || refers))
        kinds.append(ContextKind::Selection);
    return kinds;
}

QString selectionReference(const TemplateContext &context, const QList<ContextKind> &attached)
{
    const auto kind = context.hasSelection ? ContextKind::Selection : ContextKind::File;
    const QString what = context.hasSelection ? QStringLiteral("the selected text")
                                              : QStringLiteral("the open file");
    const qsizetype index = attached.indexOf(kind);
    return index < 0 ? what : QStringLiteral("%1 (context ctx-%2)").arg(what).arg(index + 1);
}

} // namespace

RenderedTemplate TemplateRenderer::render(const Action &action, const TemplateContext &context)
{
    RenderedTemplate result;
    result.context = attachedContext(action, context);
    const auto insert = [&result](const QString &value) {
        if (value.isEmpty())
            return;
        result.inserted.append({result.text.size(), value.size()});
        result.text += value;
    };

    // Inserted values are not searched again, so nobody can smuggle in a
    // placeholder.
    const QString &source = action.templateText;
    const QString input = context.input.trimmed();
    bool inputUsed = false;
    qsizetype end = 0; // of the previous token
    QRegularExpressionMatchIterator tokens = tokenPattern().globalMatch(source);
    while (tokens.hasNext()) {
        const QRegularExpressionMatch token = tokens.next();
        result.text += QStringView(source).sliced(end, token.capturedStart() - end);
        end = token.capturedEnd();
        const QString name = token.captured(1);
        if (name.isEmpty()) {
            result.text += QLatin1String("{{");
        } else if (name == QLatin1String("selection")) {
            insert(selectionReference(context, result.context));
        } else if (name == QLatin1String("file")) {
            insert(jsonString(TemplateRenderer::shownPath(context)));
        } else if (name == QLatin1String("language")) {
            insert(context.language);
        } else if (name == QLatin1String("input")) {
            insert(input);
            inputUsed = true;
        } else {
            result.unknown.append({name, token.capturedStart(), token.capturedLength()});
            result.text += token.capturedView();
        }
    }
    result.text = trimmedEnd(result.text + QStringView(source).sliced(end));

    if (action.inputMode != Action::InputMode::None && !inputUsed && !input.isEmpty()) {
        result.text += QLatin1String("\n\nAdditional request from the user: ");
        insert(input);
    }
    return result;
}

RenderedTemplate TemplateRenderer::preview(const Action &action,
                                           const std::optional<TemplateContext> &current)
{
    static const TemplateContext sample{.hasFile = true,
                                        .hasSelection = true,
                                        .filePath = QStringLiteral("/sample/src/sample.cpp"),
                                        .projectRoot = QStringLiteral("/sample"),
                                        .language = QStringLiteral("C++"),
                                        .input = {}};

    const bool useCurrent = current && action.needsMet(current->hasFile, current->hasSelection);
    TemplateContext context = useCurrent ? *current : sample;
    if (current)
        context.input = current->input;
    const bool sampleInput =
        action.inputMode == Action::InputMode::Required && context.input.trimmed().isEmpty();
    if (sampleInput)
        context.input = QStringLiteral("sample input");

    RenderedTemplate result = render(action, context);
    result.usesSampleData = !useCurrent || sampleInput;
    return result;
}

QString TemplateRenderer::pathInProject(const TemplateContext &context)
{
    if (context.filePath.isEmpty() || context.projectRoot.isEmpty())
        return {};
    const QString relative = QDir(QDir::cleanPath(context.projectRoot))
                                 .relativeFilePath(QDir::cleanPath(context.filePath));
    const bool outside =
        relative == QLatin1String("..") || relative.startsWith(QLatin1String("../"));
    return outside ? QString() : relative;
}

QString TemplateRenderer::shownPath(const TemplateContext &context)
{
    if (context.filePath.isEmpty())
        return QStringLiteral("untitled");
    const QString relative = pathInProject(context);
    return relative.isEmpty() ? QFileInfo(context.filePath).fileName() : relative;
}

QList<TemplatePlaceholder> TemplateRenderer::placeholders(const QString &templateText)
{
    QList<TemplatePlaceholder> found;
    QRegularExpressionMatchIterator tokens = tokenPattern().globalMatch(templateText);
    while (tokens.hasNext()) {
        const QRegularExpressionMatch token = tokens.next();
        if (token.hasCaptured(1))
            found.append({token.captured(1), token.capturedStart(), token.capturedLength()});
    }
    return found;
}

bool TemplateRenderer::isKnown(const QString &placeholder)
{
    static const QStringList known{QStringLiteral("selection"), QStringLiteral("file"),
                                   QStringLiteral("language"), QStringLiteral("input")};
    return known.contains(placeholder);
}

bool TemplateRenderer::uses(const QString &templateText, QLatin1StringView placeholder)
{
    return std::ranges::any_of(
        placeholders(templateText),
        [placeholder](const TemplatePlaceholder &found) { return found.name == placeholder; });
}
