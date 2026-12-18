# AIditor Roadmap

Goals (from CLAUDE.md): fast, no built-in AI (plugins only), privacy & security first,
VSCode ecosystem compatibility long-term. Dark theme (Dracula) is the default look.

## v0.2 — "A real editor" — ✅ complete (review findings fixed 2026-06-10)

- [x] Find & Replace in file (Ctrl+F / Ctrl+H), Go to Line (Ctrl+G)
- [x] Edit menu: Undo/Redo/Cut/Copy/Paste/Select All
- [x] Auto-indent on newline, bracket auto-close, matching-bracket highlight
- [x] Block indent/outdent (Tab/Shift+Tab on a selection)
- [x] Editor zoom (Ctrl +/-/0, Ctrl+scroll)
- [x] Detect & reload files changed on disk — critical, AI plugins edit project files
- [x] Session restore: last folder, open tabs, window geometry
- [x] Recent Files / Recent Folders menu
- [x] Drag & drop files onto the window to open
- [x] Word-wrap toggle; line-ending (LF/CRLF) and encoding shown in the status bar
- [x] Editor appearance settings (font, size, tab width) applied live
- [x] Dracula default dark theme

### v0.2 release blockers (from review) — all fixed

- [x] Session restore fixes: session saved by path (`session/currentFile`), no clobber
      during the restore loop, CLI file args no longer wipe the saved workspace
- [x] Encoding safety: invalid UTF-8 detected (`QStringDecoder`), file opens read-only
      with a warning badge instead of being silently corrupted on save; UTF-8 BOM
      stripped on load and restored on save
- [x] Crash on quit: `~PluginHost` stops plugins over a detached copy
- [x] Zoom no longer breaks indentation (tab stop re-derived on font change)
- [x] Enter with an active selection indents from post-deletion content
- [x] Line-ending menu only dirties the document when the EOL actually flips
      (and respects read-only buffers)
- [x] Lone `\r` line endings normalized on load
- [x] codeclaude: guarded stdin write, concurrent stderr drain, guaranteed reply —
      the Assistant dock can no longer get stuck busy

### v0.2 nice-to-have (gaps noticed in review) — done

- [x] Save All action (Ctrl+Alt+S; skips untitled tabs, no dialogs)
- [x] Read-only files: status-bar badge + Save As escape hatch on save attempts

## Quality, tooling & CI — cross-version track (added 2026-06-11 after agent review)

The single biggest roadmap gap the panel found: ~20 real bugs were fixed by manual review
with **zero** automated tests, no CI, no benchmarks, no lint. Stand this up early so the
fixes stop being one edit away from regressing. Spans versions; seed it now.

- [x] **v0.3** — Test framework (QtTest + `ctest`) with regression tests: encoding
      round-trips, find/replace + navigation semantics, manifest/id validation,
      find-in-files, shortcut overrides (6 suites)
- [x] **v0.3** — CI: headless `QT_QPA_PLATFORM=offscreen` build + smoke test + `ctest` on
      every push (`.github/workflows/ci.yml`)
- [x] **v0.3** — `.clang-format` encoding the documented style, applied repo-wide
- [x] **v0.3** — Single-source the app version from CMake `PROJECT_VERSION` (was a stale
      `0.1.0` literal in `main.cpp`); `--version` now reads `AIDITOR_VERSION`, bumped to 0.2.0
- [x] **v0.3** — Performance benchmark with asserted budgets (`bench_editor`: find-next,
      keystroke, bracket scan on a 200k-line file), runs in CI
- [ ] **v0.4** — `.clang-tidy` / static analysis (scan-build/cppcheck), aimed at the
      process/JSON-RPC lifetime bugs; fuzz the JSON-RPC framing and manifest parsers
      (the untrusted plugin boundary; both have already produced real bugs)
- [ ] **v0.4** — README / CONTRIBUTING / build-from-source + plugin-authoring docs
      (build steps live only in CLAUDE.md today; goal #4 presumes outside contributors)
- [ ] **v0.5** — Golden/snapshot tests for the highlighter — they lock current behavior and
      become the differential oracle for the tree-sitter migration

## v0.3 — "Workspace" — ✅ complete (2026-06-11)

- [x] Project-wide search (Find in Files, Ctrl+Shift+F) with a results panel — async on a
      worker thread (streamed per file, cancellable via generation counter, skips
      binary/>2MB/.git, 5000-match cap); bug-hunter-verified threading
- [x] Find bar: regex + whole-word toggles (compiled QRegularExpression; \1 backrefs in
      regex replace; invalid-pattern indicator)
- [x] Large-file / binary-file guard: >5MB or any line >100k chars → degraded mode
      (highlight + wrap off, still editable); binary/invalid-UTF-8 already read-only
- [x] Split editor / side-by-side (Ctrl+\, two groups via QSplitter; Ctrl+1/Ctrl+2 focus;
      move-tab semantics; empty-group collapse) — bug-hunter-verified (ASan/UBSan clean)
- [x] File tree context menu: New File/Folder, Rename, Delete; "Reveal active file"
- [x] Command palette (Ctrl+Shift+P): fuzzy-filtered, runs any menu command
- [x] Go to file (Ctrl+P): project files ranked by name, recent first, `name:42` for a line; `>` switches to commands
- [x] Keyboard shortcut editor (Settings → Keyboard; persists overrides, applies live + on start)
- [x] Settings as editable JSON (Settings → Advanced; editor/* keys, validated on OK)
- [x] Trim-trailing-whitespace (on-save setting) and a welcome/empty state (recent files/folders)
- [x] Git (read-only): modified/added colors in the tree, branch in the status bar
      (async `git status`, refreshed on save/reload)

### Performance & cleanup — done early (2026-06-10, pulled into the v0.2 wrap-up)

- [x] Search-highlight performance: highlights cover only the visible region (recomputed
      on scroll/resize/edit/zoom/wrap), match count is a separate scan debounced 200 ms
- [x] `loadFile` picks the language before `setPlainText` (single highlight pass)
- [x] `FindBar::open` no longer double-emits `searchChanged`
- [x] Recent-menus churn: no rebuild when the path is already on top; session restore
      no longer reshuffles the user's recency order
- [x] FileTreeDock `clicked`+`activated` double fire: kept as-is intentionally — the
      second `openFile` early-returns on the already-open tab (cheap no-op), and the two
      connections are what make both single-click and keyboard Enter work
- [x] Save As records the new path in Recent Files and saves the session
- [x] Reset Zoom is per-tab (like Zoom In/Out) and lost its dead `setFont` call
- [x] Dead code removed: `highlightCurrentLine()` wrapper, unused `QPushButton`
      forward declaration
- [x] `jsonc`: JSON keeps the masked `/* */` block-comment rule; the single-line `//`
      rule was dropped (no string masking → clobbered real JSON strings). Line comments
      wait for tree-sitter (v0.5).

### Agent-panel review round (2026-06-10) — all findings fixed

- [x] Security: reject path-traversal plugin ids on install; scope the plugin process
      environment to an allowlist (no leaking host shell secrets to network plugins)
- [x] Performance: search-highlight and bracket scans bounded to the visible region /
      block text (were ~140ms per keystroke/scroll on a 200k-line file); match recount
      debounced off the find-field keystroke
- [x] Bugs: read-only buffers no longer marked modified on external delete; find-bar
      match count no longer stale when opening a tab with search active
- [x] UI conventions: Ctrl+W / Ctrl+Q / Ctrl+, / Alt+Z shortcuts, Open Folder chord,
      Ctrl+PgUp/PgDown tab cycling, Reopen Closed Tab, Shift+Enter reverse find,
      Escape closes find bar, F3 after close, "x of N" match count, window-wide zoom,
      clickable Ln/Col with selection count, tab disambiguation + untitled numbering
- [x] Search-path latency (found re-running the panel): match recount and Find
      Next/Previous used `document()->find()`/per-char scans costing ~140-190ms for a
      no-match term on a 200k-line file; both now use a `toPlainText()` + `indexOf`
      sweep (~20-30ms), verified to preserve find/navigation semantics. Panel re-run to
      CLEAN across security, performance, bugs, and UI conventions.

## v0.4 — "Assistant & plugins grow up"

- [ ] Assistant: multiline input, Markdown rendering, Stop button, conversation history
- [ ] Multi-turn sessions (claude --resume), per-conversation project context
- [ ] Diff preview & approval before AI edits touch the working tree. Built: the panel and
      the approval (`docs/features/suggested-changes.md`). Open: nothing starts an assistant
      run yet, and the sandbox still lets plugins write to the project directly
- [ ] Host API to read, list and edit project files. Built as the tools `read_file`,
      `list_files` and `propose_edit` of `assistant.toolCall` (`docs/features/plugins.md`).
      Open: starting a run
- [ ] Plugin manager UI: details page, uninstall, update, review/revoke permissions.
      Built: **Settings > Plugins** lists each plugin's approved rights, takes them back and
      removes installed plugins (`docs/features/plugin-permissions.md#revoke-and-uninstall`).
      Open: details page, updates
- [ ] Host API path confinement: these tools run in the *unsandboxed host* on the plugin's
      behalf. Built: paths stay inside the project (no `..`/symlink escapes), `.git` and
      secret files (`.env`, `.ssh`, …) are excluded, and accepting a change is bound to the
      diff the user saw. Open: excluding `.gitignore`-d files
- [ ] Plugin secrets: a host-mediated key store so AI plugins don't read raw tokens off
      disk (codeclaude relies on `~/.claude` being mounted) — needed before "easy to add
      OpenAI/Grok/OpenRouter plugins" means users pasting keys into plugin-readable files
- [x] Ask again when a plugin's code changes, also under an unchanged manifest: an approval
      counts only for the plugin's folder and a fingerprint of its files, a change asks
      again with the reason, and the current folder is no longer searched for plugins
      (`docs/features/plugin-permissions.md#folder-and-code`)
- [ ] Plugin provenance & safe updates: record where a plugin came from, warn on author
      change across updates
- [ ] Plugin activity/audit log (per-plugin host-API calls, esp. `editor.read` + `network`)
      surfaced in the manager — the privacy-accountability counterpart to enforcement; cheap
      to add at the `handleRequest` dispatch point
- [ ] Resource limits on plugins (CPU/memory/PID/disk via cgroups/rlimit or
      `systemd-run --scope`) + bounded JSON-RPC line/rate limits — bwrap alone can't cap these
- [x] Crash-safe autosave — **promoted from v1.0**: with AI plugins writing the working tree
      (this milestone's theme) and a save path that can lose data, an editor that drops
      buffer contents on a crash is too risky to defer to v1.0. Built: recovery copies of unsaved tabs, offered after a crash
      (`docs/features/recovery.md`)
- [ ] Local file history (older versions of saved files); not part of crash recovery
- [x] Restart plugins when the project folder changes
- [ ] Plugin lifecycle robustness (from the 2026-06-10 review): `PluginProcess::sendRequest`
      on a not-running process leaves the handler pending forever, and `start()` doesn't
      clear `m_pending` from a previous run — fail fast / clear on start
      (PluginProcess.cpp:39, 62-70, 91-94); `startPlugin` persists enabled=true and emits
      `pluginStarted` before launch is confirmed, so a broken plugin retries every launch
      (PluginHost.cpp:119-123)
- [ ] Integrated terminal panel
- [ ] Plugin templates + docs so other AI vendors (OpenAI, Grok, OpenRouter, …) are easy to add

## v0.5 — "Language intelligence"

- [x] LSP client: diagnostics, completion, hover, go-to-definition (clangd & pyright first).
      Built: diagnostics, hover, go-to-definition, references, completion as plain text
      (`docs/features/lsp.md`)
- [ ] Tree-sitter highlighting replacing the regex rules (fixes strings-in-comments edge
      cases) — parsing must be incremental / off-main-thread, not just "swap the rules".
      Built: C++ and Python, incremental and on a worker thread (`docs/features/syntax.md`).
      Open: all other languages, which still use the regex rules
- [ ] Problems panel (aggregates LSP diagnostics) + Output panel (plugin/build logs that
      today only reach the app log) — a bottom dock; reuses the v0.4 terminal dock area
- [ ] Format-on-save (defers to LSP formatters) and path breadcrumbs above the editor
- [ ] Indentation guides, code folding; minimap (maybe)

## v1.0 — "Ecosystem"

- [ ] **Cross-platform plugin sandbox (split out of "packaging" — it's a security-model
      blocker, not a packaging detail).** `PluginSandbox` is bubblewrap-only; shipping
      Windows/macOS as below would run *every* plugin — including network AI plugins that
      read your code — fully unsandboxed, gutting goal #3 on two of three target OSes.
      Needs a real per-OS design (macOS App Sandbox/`sandbox-exec`, Windows
      AppContainer/job objects) sequenced *with* packaging, not after.
- [ ] VSCode extension compatibility layer (JS runtime hosting a VSCode API subset) —
      flagship goal. **Requires a dedicated security design**: a JS/node-ish host is a huge
      new trust boundary at odds with the out-of-process bwrap model — define the exposed
      API subset, how extension capabilities map to the permission model, and whether
      extensions run sandboxed/out-of-process. Not a single checkbox.
- [ ] Theme manager: bundled themes, user themes, **VSCode JSON theme import**, light theme
- [ ] Multiple cursors / column selection (Ctrl+D, Alt+Click, Alt+Shift+drag) — Sublime's
      headline feature, universal in VSCode/Zed. Blocked on the custom buffer below
      (QPlainTextEdit has a single QTextCursor), so listed here as a known buffer requirement
- [ ] Custom text buffer (rope / piece table) for very large files
- [ ] Packaging: AppImage/Flatpak, Windows, macOS — with reproducible builds / dependency
      pinning as a named sub-item (Qt floor is enforced; no ceiling/toolchain pin yet)
- [ ] Crash reporting — **local-only** (write a backtrace to disk, never network; keep it
      explicit so it can't drift into telemetry), pairs with crash-safe autosave (now v0.4)
- [ ] Accessibility: screen-reader labeling (`setAccessible*`), a high-contrast theme — a
      real release-readiness gate; fold into the theme manager pass
- [ ] Localization wiring (QTranslator + `.ts`/`.qm`): strings already use `tr()`, but the
      groundwork is wasted without the loader and a language picker (low priority)
- [ ] Sandbox hardening: per-plugin path grants UI, revoke at runtime, seccomp profile

## Explicitly out of scope for now

Collaborative editing, built-in debugger, built-in AI of any kind (stays plugin-only, forever).
