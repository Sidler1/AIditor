#pragma once

#include <QString>

#include <optional>

// Confines plugin-supplied paths to the open project. The host runs outside
// the plugin sandbox, so every host API that touches a file on a plugin's
// behalf has to pass the plugin's path through here first.
//
// This answers only "does it lie inside the project?". Secret files, .git and
// git-ignored files are inside and need their own check on the returned path.
class PathConfinement {
public:
    // Resolves path (relative to projectRoot, or absolute) the way the kernel
    // would: symlinks first, then "..". Returns the canonical absolute path if
    // it is the project root or lies below it, otherwise nullopt. The target
    // may be missing, so that files can be created.
    //
    // Fails closed: an empty or overlong path, a NUL, a missing root, a symlink
    // loop, an unreadable folder and a name that QString cannot represent are
    // all refused. Only Unix is supported; elsewhere everything is refused.
    //
    // Use the returned path, never the plugin's, and resolve again right before
    // each access: a plugin can write to the project and swap a folder for a
    // symlink after the check. This narrows that race but cannot close it.
    static std::optional<QString> resolve(const QString &projectRoot, const QString &path);
};
