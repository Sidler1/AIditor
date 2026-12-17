#include "Fingerprint.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

#include <algorithm>
#include <filesystem>
#include <system_error>

namespace {

QByteArray hashOf(const QString &path)
{
    QFile file(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    return file.open(QIODevice::ReadOnly) && hash.addData(&file) ? hash.result().toHex()
                                                                 : QByteArray();
}

bool ignored(const QString &relativePath, const QList<QRegularExpression> &ignore)
{
    if (ignore.isEmpty())
        return false;
    const QStringList names = relativePath.split(QLatin1Char('/'));
    return std::any_of(names.cbegin(), names.cend(), [&ignore](const QString &name) {
        return std::any_of(ignore.cbegin(), ignore.cend(), [&name](const QRegularExpression &re) {
            return re.match(name).hasMatch();
        });
    });
}

} // namespace

QString Fingerprint::ofFolder(const QString &folder, const QStringList &ignore)
{
    const QString root = QFileInfo(folder).canonicalFilePath();
    if (root.isEmpty())
        return {};

    QList<QRegularExpression> patterns;
    for (const QString &pattern : ignore)
        patterns.append(QRegularExpression(QRegularExpression::wildcardToRegularExpression(
            pattern, QRegularExpression::NonPathWildcardConversion)));

    // No field can contain the null character that ends it.
    QList<QByteArray> lines;
    const auto add = [&lines](const char *kind, const QByteArray &path, const QByteArray &size,
                              const QByteArray &content) {
        lines.append(path + '\0' + kind + '\0' + size + '\0' + content + '\0');
    };
    QDirIterator files(root, QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot,
                       QDirIterator::Subdirectories);
    while (files.hasNext()) {
        const QFileInfo file = files.nextFileInfo();
        const QString relative = file.filePath().mid(root.size() + 1);
        // An ignored entry still must not lead out of the folder or be a pipe.
        const bool skip = ignored(relative, patterns);
        const QByteArray path = QFile::encodeName(relative);
        if (file.isSymLink()) {
            std::error_code error;
            const std::filesystem::path target =
                std::filesystem::read_symlink(file.filesystemFilePath(), error);
            if (error || !file.canonicalFilePath().startsWith(root + QLatin1Char('/')))
                return {};
            if (!skip)
                add("link", path, {}, QByteArray::fromStdString(target.string()));
        } else if (file.isFile()) {
            if (skip)
                continue;
            const QByteArray hash = hashOf(file.filePath());
            if (hash.isEmpty())
                return {};
            add("file", path, QByteArray::number(file.size()), hash);
        } else if (!file.isDir()) {
            return {}; // such as a pipe
        }
    }
    std::sort(lines.begin(), lines.end());
    return QString::fromLatin1(
        QCryptographicHash::hash(lines.join(), QCryptographicHash::Sha256).toHex());
}

QStringList Fingerprint::generatedNames()
{
    return {QStringLiteral("__pycache__"), QStringLiteral("*.pyc"),
            QStringLiteral(".pytest_cache")};
}
