#pragma once

#include "PluginManifest.h"

#include <QString>

// Copies a plugin folder into the install root without following links and
// without losing the installed version when something goes wrong.
//
// The source may hold only regular files and folders. A symbolic link (also
// to a folder or broken) or a special file (FIFO, socket, device) refuses
// the whole install, and the error names the entry. Hidden entries (and all
// below a hidden folder) are not copied, as before, but checked the same way.
//
// The copy goes into a hidden temporary folder next to the target. Only when
// every entry was copied and the copied plugin.json is valid and has the same
// id is it swapped in; on any failure the old version stays as it was.
// Only Unix is supported.
class PluginInstaller {
public:
    struct Result {
        bool ok = false;
        QString error;           // why it failed, for the user
        PluginManifest manifest; // the installed one, read from the copy
    };

    // Installs sourceDir as installRoot/<id>, replacing an installed version.
    // Refuses a source that is that folder, lies inside it or contains it.
    static Result install(const QString &sourceDir, const QString &installRoot);
};
