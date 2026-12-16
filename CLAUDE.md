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
  - `PluginHost` — discovery (searches `~/.config/AIditor/plugins`, `<appdir>/plugins`, `<appdir>/../plugins`, `./plugins`, `$AIDITOR_PLUGIN_PATH`), lifecycle, and the permission-gated host API (`editor.activeFile` ← `editor.read`, `editor.insert` ← `editor.write`, `ui.message` ← `ui`). All manifest grants (API permissions, paths, network) are user-approved on first start as one signature (persisted via QSettings — a manifest change re-prompts); adding a host API method means adding it to the `requiredPermission` table + dispatch in `handleRequest`.
  - `PluginSandbox` — wraps plugin commands in bubblewrap (`bwrap`). Default visibility: system dirs read-only, a **private** `/tmp`, an empty tmpfs home, the plugin dir read-only, the open project folder read/write. Extras come from the manifest `"paths"` array (`~` expansion, `:ro` suffix = read-only; CodeClaude e.g. needs `~/.claude` and the claude binary paths) and from user-added paths in Settings; network only with `"network": true`. Mount order matters: project (rw) before plugin dir (ro) so ro wins when nested. The project root is passed via `$AIDITOR_PROJECT_ROOT` and `host.initialize`; plugins capture it at start (open a folder before starting a plugin). Falls back to unsandboxed with a dialog warning if bwrap is missing. Debug with `AIditor --print-sandbox <id>` (prints launch argv, one arg per line).
  - `PluginProcess` — one running plugin: QProcess + JSON-RPC framing/correlation. Pending request handlers are failed when the process dies, so callers never hang.
  - `HostServices` — abstract editor-access interface, implemented by `MainWindow`.
- The Assistant dock (`src/app/AssistantDock`) serves any running plugin with the `assistant` capability: host sends `assistant.prompt` requests; the plugin streams `assistant.delta` notifications (`{"for": <request id>, "text": ...}`) and resolves the request with the full text. Plugins may also send `assistant.status` notifications (model list/current model, `costUsd`/`turnCostUsd`, `contextUsed`/`contextWindow`, `sessionId`, `state`) — parsed defensively and rendered in the dock's status strip; the host sends `assistant.setModel` (model picker), `assistant.newSession` (new-conversation button) and `assistant.cancel` (Stop button, enabled only while a prompt runs; the plugin then terminates the work and answers the pending `assistant.prompt` with error `cancelled`, which the dock shows as a quiet "Stopped." note, not an error) notifications back, and broadcasts `host.projectChanged` (`{"projectRoot": ...}`) to all running plugins whenever the project folder changes (sandbox mounts still stay fixed at start).
- `plugins/codeclaude/` — reference assistant plugin (Python stdlib only) wrapping `claude -p --output-format stream-json`. Includes the active file/selection as context (hence `editor.read`); keeps the conversation going via `--resume`, honors the model picker (`--model`), and reports cost/usage per turn via `assistant.status`.

- App shell UI: a main toolbar (file actions, dock toggles, Install Plugin, Settings), the Plugins menu (enable/disable + "Install Plugin…", which copies a plugin folder to `PluginHost::installRoot()` and rebuilds the menu), and `SettingsDialog` (sandbox info + user-granted extra paths). Enabled plugins persist (QSettings) and auto-start on launch.
- Theming: the default theme is **Dracula** (draculatheme.com) in a JetBrains-Islands layout (canvas `#343649` > editor `#282a36` > panels `#1e1f29`, accent `#bd93f9`) = Fusion style + dark `QPalette` + `resources/theme/dark.qss` + bundled monochrome SVG icons, all applied in `main.cpp` before `MainWindow` exists (the highlighter and gutter derive colors from the palette; Dracula syntax colors live in `SyntaxHighlighter.cpp`'s dark branch). **`DESIGN.md` is the binding design system** — planes, color ladder, spacing, typography, component canon, state matrix, Qt pitfalls; design every new surface against it before implementing, and update it when a design decision is made or reversed. **All UI/visual work goes through the `ui-designer` agent** (`.claude/agents/ui-designer.md`) — colors belong in the palette/QSS, never in widget C++.
- Editor settings (`editor/fontFamily`, `editor/fontSize`, `editor/tabWidth` in QSettings) are read by `EditorWidget` on construction (defaults via `SettingsDialog::editorFont()`) and re-applied to open editors by `MainWindow::applyEditorSettings()` after the Settings dialog (two-pane: Appearance / Plugins) is accepted.
- Feature planning lives in `ROADMAP.md` — check items off as they land.

## Project agents (`.claude/agents/`)

Specialist agents exist for the recurring kinds of work — delegate to them instead of doing it inline:
- `ui-designer` — implements ALL visual work (theming, QSS, layout, icons); never hardcode colors in C++.
- `modern-ui-researcher` — harsh UI critic; north star is **JetBrains-grade desktop IDE** design (IntelliJ/Fleet). Must research current references on the web before judging anything, and is allowed to challenge the whole existing look (theme, chrome, density, layout) — only Qt Widgets is fixed. Produces critiques/specs for ui-designer; writes no code.
- `security-auditor` — reviews plugin/sandbox/host-API/privacy changes (report-only); run it before adding host API methods or loosening sandbox rules.
- `performance-auditor` — reviews keystroke/paint/open/startup hot paths (report-only); run it on anything touching EditorWidget or the highlighter.
- `bug-hunter` — adversarial correctness review of a diff or subsystem (report-only); run it after landing a feature series.
- `build-doctor` — diagnoses and fixes build breaks and runtime crashes (may edit code).

Headless debug flags: `--list-plugins` (discovery), `--print-sandbox <id>` (launch argv), `--run-plugin <id>` (start a plugin + JSON-RPC round trip), `--screenshot <path>` (render the window to a PNG for UI review; positional files open first).

Still open: text buffer data structure (custom replacement for QPlainTextEdit), JS runtime for VSCode extension compat, theme loading, restarting plugins when the project folder changes.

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
