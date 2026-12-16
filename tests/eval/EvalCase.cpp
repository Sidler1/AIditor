#include "EvalCase.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>

#include <optional>

#include "ai/ActionRegistry.h"
#include "editor/Language.h"

namespace {

std::expected<QByteArray, QString> readFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return std::unexpected(QStringLiteral("%1: %2").arg(path, file.errorString()));
    return file.readAll();
}

std::expected<QJsonObject, QString> readObject(const QString &path)
{
    const auto bytes = readFile(path);
    if (!bytes)
        return std::unexpected(bytes.error());
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(*bytes, &error);
    if (!document.isObject())
        return std::unexpected(QStringLiteral("%1: %2").arg(path, error.errorString()));
    return document.object();
}

// A text, or a list of its lines.
QString textOf(const QJsonValue &value)
{
    return value.isArray() ? value.toVariant().toStringList().join(u'\n') : value.toString();
}

QJsonObject answerOf(const QJsonValue &value)
{
    if (!value.isArray())
        return {};
    QJsonArray edits;
    for (const QJsonValue &edit : value.toArray()) {
        edits.append(QJsonObject{{QStringLiteral("oldText"), textOf(edit["oldText"])},
                                 {QStringLiteral("newText"), textOf(edit["newText"])}});
    }
    return {{QStringLiteral("edits"), edits}};
}

// An unrelated function, so that the sources in the repository stay short.
QString paddingFunction(const QString &languageId, int number)
{
    const QString text = languageId == QLatin1String("python") ? QStringLiteral(R"(
def padding_%1(values, offset=%1, scale=2):
    total = offset
    for value in values:
        total += value * scale
    if total > 1000:
        total -= 1000
    return total

)")
                                                               : QStringLiteral(R"(
int padding%1(const QList<int> &values, int offset, int scale)
{
    int total = offset + %1;
    for (const int value : values)
        total += value * scale;
    if (total > 1000)
        total -= 1000;
    return total;
}
)");
    return text.arg(number);
}

QString paddingStatement(const QString &languageId, int number)
{
    const QString text = languageId == QLatin1String("python")
                             ? QStringLiteral("    total += weights[%1] * %1\n")
                             : QStringLiteral("    total += weights[%1] * %1;\n");
    return text.arg(number);
}

// Takes the lines that begin with "@@" out of the source.
std::optional<QString> readSource(const QString &source, EvalCase &result)
{
    const auto atEndOfLine = [&result] {
        return qMax(qsizetype(0), result.text.size() - 1); // without the line break
    };
    int padding = 0;
    bool hasRegion = false;
    QStringList lines = source.split(u'\n');
    if (lines.constLast().isEmpty())
        lines.removeLast();
    for (const QString &line : std::as_const(lines)) {
        if (!line.startsWith(QLatin1String("@@"))) {
            result.text += line + u'\n';
            continue;
        }
        const QString mark = line.sliced(2);
        const int count = mark.section(u' ', 1).toInt();
        if (mark == QLatin1String("cursor")) {
            result.selectionStart = result.selectionEnd = result.text.size();
        } else if (mark == QLatin1String("selection")) {
            result.selectionStart = result.text.size();
        } else if (mark == QLatin1String("end selection")) {
            result.selectionEnd = atEndOfLine();
        } else if (mark == QLatin1String("region")) {
            result.regionStart = result.text.size();
            hasRegion = true;
        } else if (mark == QLatin1String("end region")) {
            result.regionEnd = atEndOfLine();
        } else if (mark.startsWith(QLatin1String("functions ")) && count > 0) {
            for (int i = 0; i < count; ++i)
                result.text += paddingFunction(result.languageId, ++padding);
        } else if (mark.startsWith(QLatin1String("statements ")) && count > 0) {
            for (int i = 0; i < count; ++i)
                result.text += paddingStatement(result.languageId, ++padding);
        } else {
            return QStringLiteral("unknown mark \"%1\"").arg(line);
        }
    }
    if (!hasRegion) {
        result.regionStart = result.selectionStart;
        result.regionEnd = result.selectionEnd;
    }
    if (result.regionEnd <= result.regionStart)
        return QStringLiteral("no region that may change");
    return std::nullopt;
}

} // namespace

std::expected<EvalCase, QString> EvalCase::load(const QString &folder)
{
    const QDir dir(folder);
    const auto json = readObject(dir.filePath(QStringLiteral("case.json")));
    if (!json)
        return std::unexpected(json.error());

    EvalCase result;
    result.id = dir.dirName();
    result.file = json->value(QStringLiteral("file")).toString();
    result.languageId = LanguageRegistry::instance().forFile(result.file)->id;
    result.input = json->value(QStringLiteral("input")).toString();
    result.needs = json->value(QStringLiteral("needs")).toVariant().toStringList();
    result.needsOutside = json->value(QStringLiteral("needsOutside")).toBool();
    result.lostInBudget = json->value(QStringLiteral("lostInBudget")).toString();
    result.informed = answerOf(json->value(QStringLiteral("informed")));
    result.uninformed = answerOf(json->value(QStringLiteral("uninformed")));
    const QJsonValue checks = json->value(QStringLiteral("checks"));
    result.mustContain = checks["mustContain"].toVariant().toStringList();
    result.mustNotContain = checks["mustNotContain"].toVariant().toStringList();
    result.maxChangedLines = checks["maxChangedLines"].toInt();

    const auto source = readFile(dir.filePath(QStringLiteral("source.txt")));
    if (!source)
        return std::unexpected(source.error());
    if (const auto problem = readSource(QString::fromUtf8(*source), result))
        return std::unexpected(result.id + QLatin1String(": ") + *problem);
    return result;
}

std::expected<EvalSet, QString> EvalSet::load(const QString &folder)
{
    const QDir dir(folder);
    EvalSet result;
    const ActionRegistry builtIn({}, QStringLiteral("/nonexistent"));
    if (const auto action = builtIn.action(dir.dirName())) {
        result.action = *action;
    } else {
        const auto fields = readObject(dir.filePath(QStringLiteral("action.json")));
        if (!fields)
            return std::unexpected(fields.error());
        const ParsedAction parsed = Action::parse(dir.dirName(), *fields);
        if (!parsed.problems.isEmpty()) {
            const ActionProblem &problem = parsed.problems.constFirst();
            return std::unexpected(
                QStringLiteral("action.json: %1: %2").arg(problem.field, problem.message));
        }
        result.action = parsed.action;
    }
    for (const QString &name : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        auto loaded = EvalCase::load(dir.filePath(name));
        if (!loaded)
            return std::unexpected(loaded.error());
        result.cases.append(std::move(*loaded));
    }
    return result;
}
