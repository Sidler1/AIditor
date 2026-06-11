#pragma once

#include <QIcon>
#include <QString>

// Maps file names to the bundled 16px file-type icons (and folders to the
// filled folder tints). One provider feeds both the Explorer tree and the
// editor tab icons so the two always agree. Icon colors live in the SVG
// resources, never here.
namespace FileIconProvider {

// File-type icon for a file name or path (extension/known-name based);
// falls back to a generic code icon for highlighted languages, then to the
// plain document icon. An empty path (untitled tab) gets the plain icon.
QIcon fileIcon(const QString &fileName);

QIcon folderIcon(bool open = false);

} // namespace FileIconProvider
