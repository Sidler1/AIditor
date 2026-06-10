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

## v0.3 — "Workspace"

- [ ] Project-wide search (Find in Files) with a results panel
- [ ] File tree context menu: New File/Folder, Rename, Delete; "Reveal active file"
- [ ] Command palette (Ctrl+Shift+P) exposing every action
- [ ] Keyboard shortcut editor
- [ ] Git (read-only first): modified/added colors in the tree, branch in the status bar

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
- [ ] Diff preview & approval before AI edits touch the working tree
- [ ] Host API: `editor.applyEdit`, `workspace.openFile`, `workspace.listFiles`, confirm dialogs
- [ ] Plugin manager UI: details page, uninstall, update, review/revoke permissions
- [ ] Restart (or notify) plugins when the project folder changes
- [ ] Plugin lifecycle robustness (from the 2026-06-10 review): `PluginProcess::sendRequest`
      on a not-running process leaves the handler pending forever, and `start()` doesn't
      clear `m_pending` from a previous run — fail fast / clear on start
      (PluginProcess.cpp:39, 62-70, 91-94); `startPlugin` persists enabled=true and emits
      `pluginStarted` before launch is confirmed, so a broken plugin retries every launch
      (PluginHost.cpp:119-123)
- [ ] Integrated terminal panel
- [ ] Plugin templates + docs so other AI vendors (OpenAI, Grok, OpenRouter, …) are easy to add

## v0.5 — "Language intelligence"

- [ ] LSP client: diagnostics, completion, hover, go-to-definition (clangd & pyright first)
- [ ] Tree-sitter highlighting replacing the regex rules (fixes strings-in-comments edge cases)
- [ ] Indentation guides, code folding; minimap (maybe)

## v1.0 — "Ecosystem"

- [ ] Theme manager: bundled themes, user themes, **VSCode JSON theme import**, light theme
- [ ] VSCode extension compatibility layer (JS runtime hosting a VSCode API subset) — flagship goal
- [ ] Custom text buffer (rope / piece table) for very large files
- [ ] Packaging: AppImage/Flatpak, Windows, macOS
- [ ] Crash-safe autosave & local file history
- [ ] Sandbox hardening: per-plugin path grants UI, revoke at runtime, seccomp profile

## Explicitly out of scope for now

Collaborative editing, built-in debugger, built-in AI of any kind (stays plugin-only, forever).
