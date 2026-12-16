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

bool MemoryLog::append(const QString &path, const QList<MemoryLogLine> &lines)
{
    QByteArray bytes;
    for (const MemoryLogLine &line : lines)
        bytes += line.toJson();

    const qint64 size = QFileInfo(path).size();
    if (size > 0 && size + bytes.size() > kMaxBytes) {
        QString previous = path;
        previous.insert(previous.lastIndexOf(QLatin1Char('.')), QStringLiteral(".1"));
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
