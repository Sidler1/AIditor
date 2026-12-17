#pragma once

#include "MemoryPolicy.h"

// What the core knows about a plugin that wants to use the memory.
struct MemoryPlugin {
    QString id;
    QString folder;
    bool sandboxed = false; // it cannot reach the files of the memory and the settings
    bool allowed = false;   // the user confirmed the right "assistant.memory"
};

// The modes of the memory: docs/design/ai-actions-and-memory.md, sections 3.5 and
// 3.6. They are stored per plugin, and per project for the notes of a project.
// Only the settings page changes them; no host method leads here.
//
// The functions can be called in any thread.
namespace MemoryModes {
// What the user has chosen; Off if nothing was. projectRoot only matters for the
// notes of a project, which are Off without one.
MemoryMode stored(const QString &pluginId, MemoryScope scope, const QString &projectRoot);
// Auto needs the fingerprint of the code the user has seen it for. False if the
// mode cannot be stored.
bool store(const QString &pluginId, MemoryScope scope, const QString &projectRoot, MemoryMode mode,
           const QString &fingerprint = {});

// The stored mode, or Off if the plugin may not use the memory at all.
MemoryMode allowed(const MemoryPlugin &plugin, MemoryScope scope, const QString &projectRoot);
// The mode that counts for a change: Auto becomes Ask if the code of the plugin is
// not the confirmed one. Reads the whole folder of the plugin then.
MemoryMode effective(const MemoryPlugin &plugin, MemoryScope scope, const QString &projectRoot);

// Changes with every file of the folder. Empty if it cannot be made, such as for a
// link that leads out of the folder. Reads all files: Fingerprint::ofFolder with
// nothing ignored.
QString fingerprint(const QString &folder);
} // namespace MemoryModes
