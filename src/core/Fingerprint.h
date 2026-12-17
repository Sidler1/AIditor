#pragma once

#include <QString>
#include <QStringList>

// A hash over the code in a folder, so a change to it can be noticed later.
// The functions can be called in any thread.
namespace Fingerprint {
// SHA-256 over the sorted relative path, size and SHA-256 of every file; for a
// link its target text. Empty if it cannot be made, such as for a link that
// leads out of the folder or a pipe. Reads all files.
//
// ignore holds wildcard patterns such as "*.pyc". An entry whose name, or the
// name of a folder above it, matches one is left out with all it contains. It
// still makes the result empty if it is a link out of the folder or a pipe.
QString ofFolder(const QString &folder, const QStringList &ignore = {});

// Names that tools write next to the code: __pycache__, *.pyc, .pytest_cache.
QStringList generatedNames();
} // namespace Fingerprint
