#include "Memory.h"

#include "plugins/LineDiff.h"

#include <QFileInfo>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <iterator>
#include <limits>

namespace {

const QString kFormat = QStringLiteral("aiditor-memory");
constexpr int kFormatVersion = 1;
constexpr int kMaxOutsideSources = 20;

// In the order of the enums.
constexpr QLatin1StringView kScopes[] = {QLatin1StringView("user"), QLatin1StringView("project")};
constexpr QLatin1StringView kOps[] = {QLatin1StringView("create"),  QLatin1StringView("update"),
                                      QLatin1StringView("archive"), QLatin1StringView("restore"),
                                      QLatin1StringView("pin"),     QLatin1StringView("unpin"),
                                      QLatin1StringView("unlock"),  QLatin1StringView("revert")};
constexpr QLatin1StringView kOutside[] = {QLatin1StringView("no"), QLatin1StringView("unknown"),
                                          QLatin1StringView("yes")};
constexpr QLatin1StringView kStatus[] = {QLatin1StringView("active"),
                                         QLatin1StringView("archived")};

template <typename Enum, size_t N>
QString nameOf(Enum value, const QLatin1StringView (&names)[N])
{
    return names[size_t(value)];
}

QString timeText(const QDateTime &time)
{
    return time.toUTC().toString(Qt::ISODate);
}

// Reads the fields of one object. Keeps the first problem of the whole file. Its
// place in the file is only worked out then: that would take most of the time.
class Reader {
public:
    // The reader of the object around it must live longer. index: in a list.
    Reader(const QJsonValue &value, QString *problem, const Reader *parent = nullptr,
           const QString &key = {}, qsizetype index = -1)
        : m_object(value.toObject())
        , m_problem(problem)
        , m_parent(parent)
        , m_key(key)
        , m_index(index)
    {
        if (!value.isObject())
            fail({}, QStringLiteral("must be an object"));
    }

    void fail(const QString &key, const QString &message) const
    {
        if (m_problem->isEmpty())
            *m_problem = QStringLiteral("%1 %2").arg(pathOf(key), message);
    }
    QJsonValue value(const QString &key) const
    {
        return m_object.value(key);
    }
    Reader object(const QString &key) const
    {
        return {value(key), m_problem, this, key};
    }
    template <typename Read>
    void array(const QString &key, Read read) const
    {
        const QJsonValue list = value(key);
        if (!list.isArray())
            fail(key, QStringLiteral("must be a list"));
        const QJsonArray values = list.toArray();
        for (qsizetype i = 0; i < values.size(); ++i)
            read(Reader(values.at(i), m_problem, this, key, i));
    }
    QString string(const QString &key) const
    {
        const QJsonValue text = value(key);
        if (!text.isString())
            fail(key, QStringLiteral("must be a text"));
        return text.toString();
    }
    QString filled(const QString &key) const
    {
        const QString text = string(key);
        if (text.isEmpty())
            fail(key, QStringLiteral("is empty"));
        return text;
    }
    bool flag(const QString &key) const
    {
        const QJsonValue flag = value(key);
        if (!flag.isBool())
            fail(key, QStringLiteral("must be true or false"));
        return flag.toBool();
    }
    qint64 number(const QString &key) const
    {
        const qint64 number = value(key).toInteger(-1);
        if (number < 1)
            fail(key, QStringLiteral("must be a whole number from 1"));
        return number;
    }
    int version(const QString &key) const
    {
        const qint64 version = number(key);
        if (version > std::numeric_limits<int>::max())
            fail(key, QStringLiteral("is too large"));
        return int(version);
    }
    QDateTime time(const QString &key) const
    {
        const QDateTime time = QDateTime::fromString(value(key).toString(), Qt::ISODate);
        if (!time.isValid())
            fail(key, QStringLiteral("must be a time"));
        return time.toUTC();
    }
    template <typename Enum, size_t N>
    Enum name(const QString &key, const QLatin1StringView (&names)[N]) const
    {
        const QString name = value(key).toString();
        const auto found = std::find(std::begin(names), std::end(names), name);
        if (found == std::end(names)) {
            fail(key, QStringLiteral("has an unknown value"));
            return Enum{};
        }
        return Enum(found - std::begin(names));
    }
    // The text of a note as it may be stored.
    QString note(const QString &key) const
    {
        const QString text = string(key);
        if (text.isEmpty() || MemoryText::length(text) > MemoryText::kMaxLength)
            fail(key, QStringLiteral("must have 1 to 600 characters"));
        else if (MemoryText::cleaned(text) != text)
            fail(key, QStringLiteral("has hidden characters or is not trimmed"));
        return text;
    }

private:
    QString pathOf(const QString &key) const
    {
        QString path = m_parent ? m_parent->pathOf(m_key) : QString();
        if (m_index >= 0)
            path += QStringLiteral("[%1]").arg(m_index);
        if (!path.isEmpty() && !key.isEmpty())
            path += QLatin1Char('.');
        return path + key;
    }

    QJsonObject m_object;
    QString *m_problem;
    const Reader *m_parent;
    QString m_key;
    qsizetype m_index;
};

QJsonObject toJson(const MemoryAuthor &by)
{
    if (by.isUser())
        return {{QStringLiteral("kind"), QStringLiteral("user")}};
    QJsonObject json{{QStringLiteral("kind"), QStringLiteral("assistant")},
                     {QStringLiteral("plugin"), by.plugin},
                     {QStringLiteral("model"), by.model},
                     {QStringLiteral("run"), by.run}};
    if (!by.approved.isEmpty())
        json.insert(QStringLiteral("approved"), by.approved);
    return json;
}

MemoryAuthor readAuthor(const Reader &json)
{
    const QString kind = json.string(QStringLiteral("kind"));
    if (kind == QLatin1String("user"))
        return {};
    if (kind != QLatin1String("assistant"))
        json.fail(QStringLiteral("kind"), QStringLiteral("has an unknown value"));
    return {.plugin = json.filled(QStringLiteral("plugin")),
            .model = json.string(QStringLiteral("model")),
            .run = json.string(QStringLiteral("run")),
            .approved = json.value(QStringLiteral("approved")).toString()};
}

QJsonObject toJson(const MemoryOrigin &origin)
{
    QJsonObject json{{QStringLiteral("channel"), origin.channel},
                     {QStringLiteral("outside"), nameOf(origin.outside, kOutside)},
                     {QStringLiteral("outsideSources"), origin.outsideSources}};
    if (origin.channel == QLatin1String("selection"))
        json.insert(QStringLiteral("file"), origin.file);
    if (origin.channel == QLatin1String("assistant")) {
        json.insert(QStringLiteral("plugin"), origin.plugin);
        json.insert(QStringLiteral("model"), origin.model);
        json.insert(QStringLiteral("conversation"), origin.conversation);
        json.insert(QStringLiteral("run"), origin.run);
    }
    return json;
}

MemoryOrigin readOrigin(const Reader &json)
{
    MemoryOrigin origin;
    origin.channel = json.string(QStringLiteral("channel"));
    if (origin.channel == QLatin1String("selection")) {
        origin.file = json.string(QStringLiteral("file"));
    } else if (origin.channel == QLatin1String("assistant")) {
        origin.plugin = json.filled(QStringLiteral("plugin"));
        origin.model = json.string(QStringLiteral("model"));
        origin.conversation = json.string(QStringLiteral("conversation"));
        origin.run = json.string(QStringLiteral("run"));
    } else if (origin.channel != QLatin1String("manual")) {
        json.fail(QStringLiteral("channel"), QStringLiteral("has an unknown value"));
    }
    origin.outside = json.name<OutsideContent>(QStringLiteral("outside"), kOutside);
    origin.outsideSources = json.value(QStringLiteral("outsideSources")).toArray();
    return origin;
}

// How the state came about: the same in an entry and in its history.
QJsonObject changeToJson(const MemoryVersion &version)
{
    return {{QStringLiteral("op"), nameOf(version.op, kOps)},
            {QStringLiteral("at"), timeText(version.at)},
            {QStringLiteral("by"), toJson(version.by)},
            {QStringLiteral("reason"), version.reason}};
}

// The state itself is in state and how it came about in change.
MemoryVersion readVersion(const Reader &state, const Reader &change)
{
    MemoryVersion version;
    version.version = state.version(QStringLiteral("version"));
    version.text = state.note(QStringLiteral("text"));
    version.archived = state.name<int>(QStringLiteral("status"), kStatus) == 1;
    version.pinned = state.flag(QStringLiteral("pinned"));
    version.op = change.name<MemoryOp>(QStringLiteral("op"), kOps);
    version.at = change.time(QStringLiteral("at"));
    version.by = readAuthor(change.object(QStringLiteral("by")));
    version.reason = change.string(QStringLiteral("reason"));
    return version;
}

QJsonObject toJson(const MemoryVersion &version)
{
    QJsonObject json = changeToJson(version);
    json.insert(QStringLiteral("version"), version.version);
    json.insert(QStringLiteral("text"), version.text);
    json.insert(QStringLiteral("status"), nameOf(version.archived, kStatus));
    json.insert(QStringLiteral("pinned"), version.pinned);
    return json;
}

QJsonObject toJson(const MemoryEntry &entry, MemoryScope scope)
{
    QJsonArray history;
    for (const MemoryVersion &version : entry.history)
        history.append(toJson(version));
    const MemoryVersion &current = entry.current;
    return {{QStringLiteral("id"), entry.id},
            {QStringLiteral("scope"), nameOf(scope, kScopes)},
            {QStringLiteral("text"), current.text},
            {QStringLiteral("status"), nameOf(current.archived, kStatus)},
            {QStringLiteral("pinned"), current.pinned},
            {QStringLiteral("userEdited"), entry.userEdited},
            {QStringLiteral("reviewed"), entry.reviewed},
            {QStringLiteral("origin"), toJson(entry.origin)},
            {QStringLiteral("createdAt"), timeText(entry.createdAt)},
            {QStringLiteral("updatedAt"), timeText(current.at)},
            {QStringLiteral("archivedAt"),
             entry.archivedAt.isValid() ? QJsonValue(timeText(entry.archivedAt)) : QJsonValue()},
            {QStringLiteral("version"), current.version},
            {QStringLiteral("lastChange"), changeToJson(current)},
            {QStringLiteral("history"), history}};
}

MemoryEntry readEntry(const Reader &json, MemoryScope scope)
{
    MemoryEntry entry;
    entry.id = json.string(QStringLiteral("id"));
    if (!MemoryNames::isEntryId(entry.id))
        json.fail(QStringLiteral("id"), QStringLiteral("is not valid"));
    if (json.string(QStringLiteral("scope")) != nameOf(scope, kScopes))
        json.fail(QStringLiteral("scope"), QStringLiteral("belongs to another file"));
    entry.current = readVersion(json, json.object(QStringLiteral("lastChange")));
    entry.userEdited = json.flag(QStringLiteral("userEdited"));
    entry.reviewed = json.flag(QStringLiteral("reviewed"));
    entry.origin = readOrigin(json.object(QStringLiteral("origin")));
    entry.createdAt = json.time(QStringLiteral("createdAt"));
    if (entry.current.archived)
        entry.archivedAt = json.time(QStringLiteral("archivedAt"));
    json.array(QStringLiteral("history"), [&entry](const Reader &item) {
        const MemoryVersion version = readVersion(item, item);
        if (version.version >= entry.current.version ||
            (!entry.history.isEmpty() && version.version <= entry.history.constLast().version))
            item.fail(QStringLiteral("version"), QStringLiteral("is not in order"));
        entry.history.append(version);
    });
    return entry;
}

QJsonObject toJson(const MemorySuggestion &suggestion)
{
    const bool create = suggestion.op == MemoryOp::Create;
    const bool archive = suggestion.op == MemoryOp::Archive;
    return {
        {QStringLiteral("id"), suggestion.id},
        {QStringLiteral("op"), nameOf(suggestion.op, kOps)},
        {QStringLiteral("entry"), create ? QJsonValue() : QJsonValue(suggestion.entry)},
        {QStringLiteral("baseVersion"), create ? QJsonValue() : QJsonValue(suggestion.baseVersion)},
        {QStringLiteral("text"), archive ? QJsonValue() : QJsonValue(suggestion.text)},
        {QStringLiteral("reason"), suggestion.reason},
        {QStringLiteral("because"), suggestion.because},
        {QStringLiteral("createdAt"), timeText(suggestion.createdAt)},
        {QStringLiteral("by"), toJson(suggestion.by)},
        {QStringLiteral("conversation"), suggestion.conversation},
        {QStringLiteral("outside"), nameOf(suggestion.outside, kOutside)},
        {QStringLiteral("outsideSources"), suggestion.outsideSources}};
}

MemorySuggestion readSuggestion(const Reader &json)
{
    MemorySuggestion suggestion;
    suggestion.id = json.filled(QStringLiteral("id"));
    suggestion.op = json.name<MemoryOp>(QStringLiteral("op"), kOps);
    if (suggestion.op > MemoryOp::Archive)
        json.fail(QStringLiteral("op"), QStringLiteral("cannot be suggested"));
    if (suggestion.op != MemoryOp::Create) {
        suggestion.entry = json.string(QStringLiteral("entry"));
        suggestion.baseVersion = json.version(QStringLiteral("baseVersion"));
    }
    if (suggestion.op != MemoryOp::Archive) {
        suggestion.text = json.filled(QStringLiteral("text"));
        if (MemoryText::length(suggestion.text) > MemoryText::kMaxLength)
            json.fail(QStringLiteral("text"), QStringLiteral("must have 1 to 600 characters"));
    }
    suggestion.reason = json.string(QStringLiteral("reason"));
    suggestion.because = json.string(QStringLiteral("because"));
    suggestion.createdAt = json.time(QStringLiteral("createdAt"));
    suggestion.by = readAuthor(json.object(QStringLiteral("by")));
    if (suggestion.by.isUser())
        json.fail(QStringLiteral("by"), QStringLiteral("must be an assistant"));
    suggestion.conversation = json.value(QStringLiteral("conversation")).toString();
    suggestion.outside = json.name<OutsideContent>(QStringLiteral("outside"), kOutside);
    suggestion.outsideSources = json.value(QStringLiteral("outsideSources")).toArray();
    return suggestion;
}

// Calls use(c) for each character, with surrogate pairs joined.
template <typename Use>
void eachCharacter(const QString &text, Use use)
{
    for (qsizetype i = 0; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (c.isHighSurrogate() && i + 1 < text.size() && text.at(i + 1).isLowSurrogate())
            use(QChar::surrogateToUcs4(c, text.at(++i)));
        else
            use(char32_t(c.unicode()));
    }
}

bool isHidden(char32_t c)
{
    const bool plain = (c >= 0x20 && c < 0x7F) || c == U'\n'; // nearly all, so this comes first
    return !plain && LineDiff::isHidden(c);
}

} // namespace

void MemoryOrigin::addOutside(OutsideContent content, const QJsonArray &sources)
{
    outside = std::max(outside, content);
    for (const QJsonValue &source : sources) {
        if (outsideSources.size() < kMaxOutsideSources && !outsideSources.contains(source))
            outsideSources.append(source);
    }
}

void MemoryEntry::startVersion(MemoryOp op, const MemoryAuthor &by, const QString &reason,
                               const QDateTime &at)
{
    history.append(current);
    if (history.size() > kMaxHistory) // the first version always stays
        history.removeAt(history.constFirst().version == 1 ? 1 : 0);
    ++current.version;
    current.op = op;
    current.by = by;
    current.reason = reason;
    current.at = at;
}

void MemoryEntry::setArchived(bool archived)
{
    current.archived = archived;
    archivedAt = archived ? current.at : QDateTime();
}

std::expected<MemoryDocument, QString> MemoryDocument::parse(const QByteArray &bytes,
                                                             MemoryScope scope)
{
    QJsonParseError parseError;
    const QJsonDocument json = QJsonDocument::fromJson(bytes, &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        return std::unexpected(QStringLiteral("is not valid JSON (%1 at byte %2)")
                                   .arg(parseError.errorString())
                                   .arg(parseError.offset));
    }
    const QJsonValue version = json[QStringLiteral("formatVersion")];
    if (json[QStringLiteral("format")].toString() != kFormat)
        return std::unexpected(QStringLiteral("is not a memory file"));
    if (version.toDouble() > kFormatVersion)
        return std::unexpected(QStringLiteral("was written by a newer version of AIditor"));
    if (version.toInteger() != kFormatVersion)
        return std::unexpected(QStringLiteral("has no valid formatVersion"));

    QString problem;
    const Reader root(json.object(), &problem);
    MemoryDocument document;
    document.scope = scope;
    if (root.string(QStringLiteral("scope")) != nameOf(scope, kScopes))
        root.fail(QStringLiteral("scope"), QStringLiteral("belongs to another file"));
    document.revision = root.number(QStringLiteral("revision"));
    if (scope == MemoryScope::Project) {
        const Reader project = root.object(QStringLiteral("project"));
        document.root = project.filled(QStringLiteral("root"));
        document.rootInode = project.string(QStringLiteral("rootInode"));
    }
    QSet<QString> ids;
    root.array(QStringLiteral("entries"), [&](const Reader &item) {
        document.entries.append(readEntry(item, scope));
        const QString id = document.entries.constLast().id;
        if (ids.contains(id))
            item.fail(QStringLiteral("id"), QStringLiteral("is used twice"));
        ids.insert(id);
    });
    root.array(QStringLiteral("proposals"), [&document](const Reader &item) {
        document.suggestions.append(readSuggestion(item));
    });
    if (!problem.isEmpty())
        return std::unexpected(problem);
    return document;
}

QByteArray MemoryDocument::toJson() const
{
    QJsonArray entryList;
    for (const MemoryEntry &entry : entries)
        entryList.append(::toJson(entry, scope));
    QJsonArray suggestionList;
    for (const MemorySuggestion &suggestion : suggestions)
        suggestionList.append(::toJson(suggestion));
    QJsonObject json{{QStringLiteral("format"), kFormat},
                     {QStringLiteral("formatVersion"), kFormatVersion},
                     {QStringLiteral("scope"), nameOf(scope, kScopes)},
                     {QStringLiteral("revision"), revision},
                     {QStringLiteral("entries"), entryList},
                     {QStringLiteral("proposals"), suggestionList}};
    if (scope == MemoryScope::Project) {
        json.insert(QStringLiteral("project"),
                    QJsonObject{{QStringLiteral("root"), root},
                                {QStringLiteral("name"), QFileInfo(root).fileName()},
                                {QStringLiteral("rootInode"), rootInode}});
    }
    return QJsonDocument(json).toJson();
}

const MemoryEntry *MemoryDocument::entry(const QString &id) const
{
    const auto found = std::find_if(entries.cbegin(), entries.cend(),
                                    [&id](const MemoryEntry &entry) { return entry.id == id; });
    return found == entries.cend() ? nullptr : &*found;
}

MemoryEntry *MemoryDocument::entry(const QString &id)
{
    const auto found = std::find_if(entries.begin(), entries.end(),
                                    [&id](const MemoryEntry &entry) { return entry.id == id; });
    return found == entries.end() ? nullptr : &*found;
}

qsizetype MemoryDocument::activeEntries() const
{
    return std::count_if(entries.cbegin(), entries.cend(),
                         [](const MemoryEntry &entry) { return !entry.current.archived; });
}

qsizetype MemoryDocument::pinnedBytes() const
{
    qsizetype bytes = 0;
    for (const MemoryEntry &entry : entries) {
        if (entry.current.pinned && !entry.current.archived)
            bytes += entry.current.text.toUtf8().size();
    }
    return bytes;
}

QString MemoryNames::of(MemoryScope scope)
{
    return nameOf(scope, kScopes);
}

QString MemoryNames::of(MemoryOp op)
{
    return nameOf(op, kOps);
}

bool MemoryNames::isEntryId(const QString &id)
{
    static const QRegularExpression re(QStringLiteral("\\Am-[a-z0-9]{12}\\z"));
    return re.match(id).hasMatch();
}

qsizetype MemoryText::length(const QString &text)
{
    qsizetype count = 0;
    eachCharacter(text, [&count](char32_t) { ++count; });
    return count;
}

QString MemoryText::normalized(const QString &text)
{
    // The last two are line breaks of QTextDocument.
    static const QRegularExpression lineEnds(QStringLiteral("\\r\\n|\\r|\\x{2028}|\\x{2029}"));
    const bool other = std::any_of(text.cbegin(), text.cend(), [](QChar c) {
        return c == QLatin1Char('\r') || c == QChar(0x2028) || c == QChar(0x2029);
    });
    return other ? QString(text).replace(lineEnds, QStringLiteral("\n")).trimmed() : text.trimmed();
}

bool MemoryText::hasHidden(const QString &text)
{
    bool found = false;
    eachCharacter(text, [&found](char32_t c) { found = found || isHidden(c); });
    return found;
}

QString MemoryText::cleaned(const QString &text)
{
    const QString all = normalized(text);
    if (!hasHidden(all))
        return all;
    QString result;
    eachCharacter(all, [&result](char32_t c) {
        const bool needed = c == 0x200C || c == 0x200D || c == 0xFE0F;
        if (needed || !isHidden(c))
            result += QChar::fromUcs4(c);
    });
    return result.trimmed();
}

bool MemoryText::looksLikeSecret(const QString &text)
{
    static const QRegularExpression secret(
        QStringLiteral("-----BEGIN[^\\n]*PRIVATE KEY-----"
                       "|(?<![A-Za-z0-9])(?:sk-|ghp_|github_pat_|glpat-|xoxb-|AKIA)"
                       "[A-Za-z0-9_-]{16}"
                       "|(?i:password|passwd|secret|token|api_key)[\"']?\\s*[=:]\\s*"
                       "(?=\\S*[0-9])\\S{8}"));
    // A hidden character inside of a secret must not protect it.
    QString visible;
    eachCharacter(text, [&visible](char32_t c) {
        if (!isHidden(c))
            visible += QChar::fromUcs4(c);
    });
    return secret.match(visible).hasMatch();
}
