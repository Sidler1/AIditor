#include "MemoryLog.h"

#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>

bool MemoryLogLine::isSameAs(const MemoryLogLine &other) const
{
    MemoryLogLine same = other;
    same.at = at;
    same.count = count;
    return toJson() == same.toJson();
}

QByteArray MemoryLogLine::toJson() const
{
    QJsonObject json{{QStringLiteral("at"), at.toUTC().toString(Qt::ISODate)},
                     {QStringLiteral("scope"), MemoryNames::of(scope)},
                     {QStringLiteral("op"), op},
                     {QStringLiteral("by"), by},
                     {QStringLiteral("result"), result}};
    const auto insert = [&json](const QString &key, const QString &value) {
        if (!value.isEmpty())
            json.insert(key, value);
    };
    insert(QStringLiteral("project"), project);
    insert(QStringLiteral("entry"), entry);
    insert(QStringLiteral("run"), run);
    insert(QStringLiteral("conversation"), conversation);
    insert(QStringLiteral("because"), because);
    if (version > 0)
        json.insert(QStringLiteral("version"), version);
    if (count > 1)
        json.insert(QStringLiteral("count"), count);
    return QJsonDocument(json).toJson(QJsonDocument::Compact) + '\n';
}

std::optional<MemoryLogLine> MemoryLogLine::fromJson(const QByteArray &line)
{
    const QJsonObject json = QJsonDocument::fromJson(line).object();
    const auto text = [&json](const char *key) {
        return json.value(QLatin1StringView(key)).toString();
    };
    MemoryLogLine result;
    result.at = QDateTime::fromString(text("at"), Qt::ISODate);
    result.op = text("op");
    result.by = text("by");
    result.result = text("result");
    if (!result.at.isValid() || result.op.isEmpty() || result.by.isEmpty())
        return std::nullopt;
    result.scope = text("scope") == MemoryNames::of(MemoryScope::Project) ? MemoryScope::Project
                                                                          : MemoryScope::User;
    result.project = text("project");
    result.entry = text("entry");
    result.version = json.value(QStringLiteral("version")).toInt();
    result.run = text("run");
    result.conversation = text("conversation");
    result.because = text("because");
    result.count = json.value(QStringLiteral("count")).toInt(1);
    return result;
}

namespace {

// Where the full log goes.
QString previousOf(QString path)
{
    return path.insert(path.lastIndexOf(QLatin1Char('.')), QStringLiteral(".1"));
}

} // namespace

bool MemoryLog::append(const QString &path, const QList<MemoryLogLine> &lines)
{
    QByteArray bytes;
    for (const MemoryLogLine &line : lines)
        bytes += line.toJson();

    const qint64 size = QFileInfo(path).size();
    if (size > 0 && size + bytes.size() > kMaxBytes) {
        const QString previous = previousOf(path);
        if ((QFile::exists(previous) && !QFile::remove(previous)) || !QFile::rename(path, previous))
            return false;
    }

    QFile file(path);
    if (!file.open(QIODevice::Append, QFileDevice::ReadOwner | QFileDevice::WriteOwner))
        return false;
    const qint64 before = file.size();
    if (file.write(bytes) == bytes.size() && file.flush())
        return true;
    file.resize(before); // half a line would damage the next one
    return false;
}

QList<MemoryLogLine> MemoryLog::read(const QString &path, qsizetype limit)
{
    QList<MemoryLogLine> result;
    for (const QString &name : {path, previousOf(path)}) {
        QFile file(name);
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QList<QByteArray> lines = file.readAll().split('\n');
        for (auto line = lines.crbegin(); line != lines.crend() && result.size() < limit; ++line) {
            if (const auto parsed = MemoryLogLine::fromJson(*line))
                result.append(*parsed);
        }
    }
    return result;
}
