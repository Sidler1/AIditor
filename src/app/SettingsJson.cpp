#include "SettingsJson.h"

#include <QCoreApplication>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSettings>

#include <algorithm>

namespace {

struct Texts {
    Q_DECLARE_TR_FUNCTIONS(SettingsJson)
};

enum class Type { Text, Flag, Number };

struct Known {
    QLatin1String name;
    Type type;
    SettingsJson::Range range{}; // of a number
};

constexpr Known kKnown[] = {
    {QLatin1String("fontFamily"), Type::Text},
    {QLatin1String("fontSize"), Type::Number, SettingsJson::kFontSize},
    {QLatin1String("tabWidth"), Type::Number, SettingsJson::kTabWidth},
    {QLatin1String("indentWithSpaces"), Type::Flag},
    {QLatin1String("trimTrailingWhitespace"), Type::Flag},
    {QLatin1String("wordWrap"), Type::Flag},
};

bool isSpace(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

qsizetype skipSpaces(const QByteArray &json, qsizetype from)
{
    while (from < json.size() && isSpace(json[from]))
        ++from;
    return from;
}

// The last character before the offset that is not a space.
qsizetype previous(const QByteArray &json, qsizetype offset)
{
    do {
        --offset;
    } while (offset > 0 && isSpace(json[offset]));
    return std::max<qsizetype>(offset, 0);
}

SettingsJson::Problem problemAt(const QByteArray &json, qsizetype offset, const QString &text)
{
    // Back to the first byte of a character such as "ä".
    while (offset > 0 && offset < json.size() && (json[offset] & 0xC0) == 0x80)
        --offset;
    const QByteArray before = json.first(offset);
    const qsizetype lineStart = before.lastIndexOf('\n') + 1;
    return {text, int(before.count('\n')) + 1,
            int(QString::fromUtf8(before.sliced(lineStart)).size()) + 1};
}

// Not errorString(), which follows the language of the desktop.
QString describe(QJsonParseError::ParseError error, const QByteArray &json, qsizetype offset)
{
    const QString noValue =
        Texts::tr("Expected a value: a number, true, false or a text in double quotes.");
    // The parser does not tell a missing value from a missing name.
    if (json[offset] == ':' || (error == QJsonParseError::MissingObject &&
                                json[previous(json, offset)] == ':'))
        return noValue;
    switch (error) {
    case QJsonParseError::UnterminatedObject:
        return Texts::tr("Expected a comma, a name in double quotes or }.");
    case QJsonParseError::MissingNameSeparator:
        return Texts::tr("Expected a colon after the name.");
    case QJsonParseError::UnterminatedArray:
    case QJsonParseError::MissingValueSeparator:
        return Texts::tr("Expected a comma or ].");
    case QJsonParseError::IllegalValue:
    case QJsonParseError::TerminationByNumber:
    case QJsonParseError::IllegalNumber:
        return noValue;
    case QJsonParseError::UnterminatedString:
        return Texts::tr("The closing double quote of a text is missing.");
    case QJsonParseError::MissingObject:
        return Texts::tr("Expected another entry after the comma.");
    case QJsonParseError::GarbageAtEnd:
        return Texts::tr("Nothing may follow the closing }.");
    default:
        return Texts::tr("This is not valid JSON.");
    }
}

// The character the parser refused. It mostly names the place after that one.
qsizetype errorOffset(const QByteArray &json, const QJsonParseError &error)
{
    const qsizetype offset = std::min<qsizetype>(error.offset, json.size());
    const bool exact = error.error == QJsonParseError::GarbageAtEnd ||
                       error.error == QJsonParseError::IllegalNumber;
    return exact && offset < json.size() ? offset : previous(json, offset);
}

// Where the values of the outer object start. The JSON must be valid.
QHash<QString, qsizetype> valueOffsets(const QByteArray &json)
{
    QHash<QString, qsizetype> offsets;
    QString name;
    int depth = 0;
    for (qsizetype i = 0; i < json.size(); ++i) {
        switch (json[i]) {
        case '{':
        case '[':
            ++depth;
            break;
        case '}':
        case ']':
            --depth;
            break;
        case ':':
            if (depth == 1)
                offsets.insert(name, skipSpaces(json, i + 1));
            break;
        case '"': {
            const qsizetype start = i;
            while (++i < json.size() && json[i] != '"') {
                if (json[i] == '\\')
                    ++i;
            }
            if (depth == 1) { // through the parser, for names with escapes
                const QByteArray quoted = json.sliced(start, i + 1 - start);
                name = QJsonDocument::fromJson('[' + quoted + ']').array().at(0).toString();
            }
            break;
        }
        }
    }
    return offsets;
}

bool accepts(const Known &known, const QJsonValue &value)
{
    switch (known.type) {
    case Type::Text:
        return value.isString();
    case Type::Flag:
        return value.isBool();
    case Type::Number:
        break;
    }
    const double number = value.toDouble();
    return value.isDouble() && number >= known.range.min && number <= known.range.max &&
           number == int(number);
}

QString expected(const Known &known)
{
    switch (known.type) {
    case Type::Text:
        return Texts::tr("\"%1\" must be a text in double quotes.").arg(known.name);
    case Type::Flag:
        return Texts::tr("\"%1\" must be true or false.").arg(known.name);
    case Type::Number:
        break;
    }
    return Texts::tr("\"%1\" must be a whole number from %2 to %3.")
        .arg(known.name)
        .arg(known.range.min)
        .arg(known.range.max);
}

QJsonValue typed(const Known &known, const QVariant &value)
{
    switch (known.type) {
    case Type::Text:
        return value.toString();
    case Type::Flag:
        return value.toBool();
    case Type::Number:
        break;
    }
    return std::clamp(value.toInt(), known.range.min, known.range.max);
}

} // namespace

QJsonObject SettingsJson::stored()
{
    QSettings settings;
    settings.beginGroup(QStringLiteral("editor"));
    QJsonObject object;
    for (const QString &name : settings.childKeys())
        object.insert(name, QJsonValue::fromVariant(settings.value(name)));
    for (const Known &known : kKnown) {
        if (settings.contains(known.name))
            object.insert(known.name, typed(known, settings.value(known.name)));
    }
    return object;
}

std::optional<SettingsJson::Problem> SettingsJson::check(const QString &text)
{
    const QByteArray json = text.toUtf8();
    const qsizetype start = skipSpaces(json, 0);
    if (start == json.size() || json[start] != '{')
        return problemAt(json, start, Texts::tr("The settings must stand between { and }."));

    QJsonParseError error;
    const QJsonObject object = QJsonDocument::fromJson(json, &error).object();
    if (error.error != QJsonParseError::NoError) {
        const qsizetype offset = errorOffset(json, error);
        return problemAt(json, offset, describe(error.error, json, offset));
    }

    const QHash<QString, qsizetype> offsets = valueOffsets(json);
    const Known *first = nullptr;
    for (const Known &known : kKnown) {
        if (!object.contains(known.name) || accepts(known, object.value(known.name)))
            continue;
        if (!first || offsets.value(known.name) < offsets.value(first->name))
            first = &known;
    }
    if (!first)
        return std::nullopt;
    return problemAt(json, offsets.value(first->name), expected(*first));
}
