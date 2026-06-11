#include "FileIconProvider.h"

#include "editor/Language.h"

#include <QFileInfo>
#include <QHash>

namespace {

QIcon themed(const char *name)
{
    // Cached: QIcon SVG rendering is lazy but the lookup table isn't free.
    static QHash<QString, QIcon> cache;
    const QString key = QLatin1String(name);
    auto it = cache.find(key);
    if (it == cache.end()) {
        it = cache.insert(key, QIcon(QStringLiteral(":/theme/icons/") + key +
                                     QStringLiteral(".svg")));
    }
    return *it;
}

} // namespace

namespace {

// Suffix/known-name mapping; resolved once per distinct file name (see the
// cache in fileIcon). The detection — language registry included — never
// looks past the file name, so the bare name is a sound cache key.
QIcon resolveFileIcon(const QString &name)
{
    const QString suffix = QFileInfo(name).suffix().toLower();

    if (suffix == QLatin1String("c") || suffix == QLatin1String("cc") ||
        suffix == QLatin1String("cpp") || suffix == QLatin1String("cxx") ||
        suffix == QLatin1String("h") || suffix == QLatin1String("hh") ||
        suffix == QLatin1String("hpp") || suffix == QLatin1String("hxx"))
        return themed("file-cpp");
    if (suffix == QLatin1String("cmake") ||
        name.compare(QLatin1String("CMakeLists.txt"), Qt::CaseInsensitive) == 0)
        return themed("file-cmake");
    if (suffix == QLatin1String("md") || suffix == QLatin1String("markdown"))
        return themed("file-md");
    if (suffix == QLatin1String("json") || suffix == QLatin1String("yml") ||
        suffix == QLatin1String("yaml"))
        return themed("file-json");
    if (suffix == QLatin1String("py"))
        return themed("file-py");

    // Anything else the editor can highlight gets the generic code icon.
    if (!name.isEmpty() &&
        LanguageRegistry::instance().forFile(name) != LanguageRegistry::instance().plainText())
        return themed("file-code");
    return themed("file");
}

} // namespace

namespace FileIconProvider {

QIcon fileIcon(const QString &fileName)
{
    // The Explorer queries the decoration of every visible row on each paint;
    // cache the resolved icon per file name so the registry's linear scan
    // (unknown extensions) runs once, not per paint.
    static QHash<QString, QIcon> cache;
    const QString name = QFileInfo(fileName).fileName();
    auto it = cache.find(name);
    if (it == cache.end())
        it = cache.insert(name, resolveFileIcon(name));
    return *it;
}

QIcon folderIcon(bool open)
{
    return themed(open ? "folder-open" : "folder");
}

} // namespace FileIconProvider
