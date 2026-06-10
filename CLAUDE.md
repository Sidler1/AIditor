# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Project Vision

AIditor is a code editor (C++) with these goals, in priority order:

1. **Fast** — VSCode-like experience but with native performance. Performance is a primary design constraint, not an afterthought.
2. **No built-in AI** — ships with zero AI integration by default. AI agents (Claude Code, Grok, OpenAI, OpenRouter, etc.) are added by the user via the plugin system, never bundled.
3. **Privacy & security first** — no telemetry, no network calls without explicit user opt-in. Plugins (especially AI plugins that send code to external services) must be sandboxed/permission-gated.
4. **VSCode ecosystem compatibility** — aim for compatibility with VSCode extensions and themes where feasible. Theme compatibility (JSON-based) is the realistic near-term target; extension compatibility requires a JS runtime hosting the VSCode extension API and is a major long-term effort — design the plugin architecture with this in mind from the start.

When making architectural decisions, weigh them against these goals — e.g. prefer designs that keep AI/plugin code out of the core editor process, and avoid dependencies that phone home.

## Current State & Architecture

**UI toolkit: Qt 6 Widgets** (decided 2026-06; requires Qt ≥ 6.5). C++23, CMake ≥ 3.28.

Layout under `src/`:
- `src/main.cpp` — `QApplication` setup, CLI parsing (positional args are files to open).
- `src/app/` — application shell. `MainWindow` owns a `QTabWidget` of editors, the menu/actions, save-prompt logic, the file-tree dock (`FileTreeDock`, a `QFileSystemModel`-backed Explorer set via File → Open Folder), and the language selector combo in the status bar.
- `src/editor/` — editor core; keep app-shell code out of here.
  - `EditorWidget` — the editing widget. Currently a `QPlainTextEdit` subclass (line-number gutter); its public surface (`loadFile`/`saveFile`/`filePath`/`language`/`setLanguage`) is the contract the app depends on, so the backing implementation can be replaced with a custom buffer later without touching callers. Language is auto-detected on every file-path change (open/save-as); manual `setLanguage` overrides until the path changes.
  - `Language` / `LanguageRegistry` — data-driven language definitions (id, name, extensions, regex highlight rules, multi-line block rules). To add a language, add an entry in `LanguageRegistry`'s constructor — no highlighter changes needed.
  - `SyntaxHighlighter` — generic `QSyntaxHighlighter` driven by a `Language`. Single-line regex rules run in order (later rules overwrite, comments last); multi-line constructs (block comments, docstrings, template literals) use `BlockRule`s with the block-state encoding the active rule index. Colors are two fixed light/dark schemes pending real theme support.

- `src/plugins/` — out-of-process plugin system. Plugins are directories with a `plugin.json` manifest (id, command argv, capabilities, permissions); the host runs the command (cwd = plugin dir) and speaks **newline-delimited JSON-RPC 2.0 over stdin/stdout** (stderr passes through to the app log). This was chosen over native `.so` plugins for process isolation and language-agnosticism, and over an embedded JS runtime for now (that comes later for VSCode extension compat).
  - `PluginHost` — discovery (searches `~/.config/AIditor/plugins`, `<appdir>/plugins`, `<appdir>/../plugins`, `./plugins`, `$AIDITOR_PLUGIN_PATH`), lifecycle, and the permission-gated host API (`editor.activeFile` ← `editor.read`, `editor.insert` ← `editor.write`, `ui.message` ← `ui`). Manifest permissions are user-approved on first start (persisted via QSettings); adding a host API method means adding it to the `requiredPermission` table + dispatch in `handleRequest`.
  - `PluginProcess` — one running plugin: QProcess + JSON-RPC framing/correlation. Pending request handlers are failed when the process dies, so callers never hang.
  - `HostServices` — abstract editor-access interface, implemented by `MainWindow`.
- The Assistant dock (`src/app/AssistantDock`) serves any running plugin with the `assistant` capability: host sends `assistant.prompt` requests; the plugin streams `assistant.delta` notifications (`{"for": <request id>, "text": ...}`) and resolves the request with the full text.
- `plugins/codeclaude/` — reference assistant plugin (Python stdlib only) wrapping `claude -p --output-format stream-json`. Includes the active file/selection as context (hence `editor.read`).

`./cmake-build-debug/AIditor --list-plugins` prints discovered plugins and exits — useful for debugging discovery headlessly.

Security model honesty: permissions gate the *host API* only; plugin processes are not OS-sandboxed yet. Sandboxing (e.g. bubblewrap) is future work — keep it in mind when extending the API.

Still open: text buffer data structure (custom replacement for QPlainTextEdit), JS runtime for VSCode extension compat, plugin OS sandboxing, theme loading.

Use Qt palette colors (not hardcoded colors) in custom painting — this keeps the path to VSCode theme support clean.

## Build

```bash
# Configure (CLion does this automatically; needed for fresh checkouts)
cmake -S . -B cmake-build-debug -G Ninja

# Build
cmake --build cmake-build-debug

# Run (positional args open files)
./cmake-build-debug/AIditor [files...]

# Headless smoke test (no display needed)
QT_QPA_PLATFORM=offscreen ./cmake-build-debug/AIditor --version
```

There is no test framework, linter, or formatter configured yet. When one is added, document the commands here.
