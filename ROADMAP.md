# AIditor Roadmap

Goals (from CLAUDE.md): fast, no built-in AI (plugins only), privacy & security first,
VSCode ecosystem compatibility long-term. Dark theme (Dracula) is the default look.

## v0.2 — "A real editor" — reopened: code review (2026-06-10) found release blockers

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

### v0.2 release blockers (from review)

- [ ] Session restore fixes: `openFile()`→`saveSession()` clobbers `session/currentTab`
      during the restore loop (focused tab never restored); launching with CLI file args
      wipes the saved session (open files + project root); saved tab index counts all
      tabs but the file list skips untitled tabs — save the current tab's *path* instead
      (MainWindow.cpp:609-657, main.cpp:189-192)
- [ ] Encoding safety: files are hard-decoded as UTF-8 — invalid bytes become U+FFFD and
      save silently corrupts the file permanently. Detect undecodable input
      (`QStringDecoder` error tracking), open read-only with a warning; handle the UTF-8
      BOM deliberately instead of leaving editable U+FEFF (EditorWidget.cpp:241/282/312)
- [ ] Crash on quit: `~PluginHost` iterates `m_running` while `stop()` synchronously
      fires the `stopped` lambda that removes from it — UB whenever a plugin is running;
      stop over a local copy / disconnect first (PluginHost.cpp:22-26 vs :113)
- [ ] Zoom breaks indentation: `tabStopDistance` (pixels, set once in the constructor) is
      never rescaled on zoom, so `indentWidth()` shrinks (4→3→2 spaces) after Ctrl+= —
      recompute the tab stop on font change (EditorWidget.cpp:73-74, 454-458)
- [ ] Enter with an active selection mis-indents: `handleAutoIndent` reads line/pos
      before `removeSelectedText()`, so indent and the `{|}` closer check use stale
      content (EditorWidget.cpp:552-583)
- [ ] Line-ending menu dirties a clean document even when the EOL didn't change —
      only `setModified(true)` when it actually flipped (MainWindow.cpp:334-345)
- [ ] Normalize lone `\r` line endings on load (classic-Mac/mixed files currently keep
      literal CRs in the buffer)
- [ ] codeclaude: guard `proc.stdin.write` against `BrokenPipeError` (worker thread dies
      and the request never resolves → Assistant dock stuck busy forever) and drain
      stderr while streaming (with `--verbose`, a full ~64 KB pipe deadlocks both sides)
      (plugins/codeclaude/main.py:83-119)

### v0.2 nice-to-have (gaps noticed in review)

- [ ] Save All action (matters when an AI plugin is about to read the project)
- [ ] Read-only files: open with an indicator, clear message on save attempt instead of
      a generic failure

## v0.3 — "Workspace"

- [ ] Project-wide search (Find in Files) with a results panel
- [ ] File tree context menu: New File/Folder, Rename, Delete; "Reveal active file"
- [ ] Command palette (Ctrl+Shift+P) exposing every action
- [ ] Keyboard shortcut editor
- [ ] Git (read-only first): modified/added colors in the tree, branch in the status bar

### Performance & cleanup (carried over from the 2026-06-10 review)

- [ ] Search-highlight performance: up to 5000 live `QTextCursor` extra selections are
      retained (document adjusts each on every edit), the full document is re-searched on
      every keystroke, and the list is deep-copied on every cursor move — highlight only
      the visible region and/or debounce (EditorWidget.cpp:85-88, 111-135, 660-672)
- [ ] `loadFile` highlights the whole document twice (plain, then detected language) —
      set the language before `setPlainText` (EditorWidget.cpp:284-286)
- [ ] `FindBar::open` with prefilled text emits `searchChanged` twice → double full scan
      per Ctrl+F (FindBar.cpp:106-110)
- [ ] Recent-menus churn: rebuilt on every file open; session restore reshuffles the
      user's recency order each launch (MainWindow.cpp:562-572)
- [ ] FileTreeDock connects both `clicked` and `activated` → double-click opens twice
      (FileTreeDock.cpp:24-25)
- [ ] Save As should record the new path in Recent Files and save the session
      (MainWindow.cpp:737-750)
- [ ] Reset Zoom: drop the dead `setFont` line; decide per-tab vs all-tabs (today it
      resets every tab while Zoom In/Out are per-tab) (MainWindow.cpp:284-289)
- [ ] Dead code: remove vestigial `EditorWidget::highlightCurrentLine()` wrapper
      (EditorWidget.cpp:357-360) and the unused `QPushButton` forward declaration
      (FindBar.h:7)
- [ ] `jsonc` is registered as an extension but the JSON language has no comment rules
      (Language.cpp:255)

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
