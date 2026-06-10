# AIditor Roadmap

Goals (from CLAUDE.md): fast, no built-in AI (plugins only), privacy & security first,
VSCode ecosystem compatibility long-term. Dark theme (Dracula) is the default look.

## v0.2 — "A real editor" (must-haves, in progress)

- [x] Find & Replace in file (Ctrl+F / Ctrl+H), Go to Line (Ctrl+G)
- [ ] Edit menu: Undo/Redo/Cut/Copy/Paste/Select All (shortcuts already work; make them visible)
- [ ] Auto-indent on newline, bracket auto-close, matching-bracket highlight
- [ ] Detect & reload files changed on disk — critical, AI plugins edit project files
- [ ] Session restore: last folder, open tabs, window geometry
- [ ] Recent Files / Recent Folders menu
- [ ] Drag & drop files onto the window to open
- [ ] Word-wrap toggle; line-ending (LF/CRLF) and encoding shown in the status bar
- [x] Editor appearance settings (font, size, tab width) applied live
- [x] Dracula default dark theme

## v0.3 — "Workspace"

- [ ] Project-wide search (Find in Files) with a results panel
- [ ] File tree context menu: New File/Folder, Rename, Delete; "Reveal active file"
- [ ] Command palette (Ctrl+Shift+P) exposing every action
- [ ] Keyboard shortcut editor
- [ ] Git (read-only first): modified/added colors in the tree, branch in the status bar

## v0.4 — "Assistant & plugins grow up"

- [ ] Assistant: multiline input, Markdown rendering, Stop button, conversation history
- [ ] Multi-turn sessions (claude --resume), per-conversation project context
- [ ] Diff preview & approval before AI edits touch the working tree
- [ ] Host API: `editor.applyEdit`, `workspace.openFile`, `workspace.listFiles`, confirm dialogs
- [ ] Plugin manager UI: details page, uninstall, update, review/revoke permissions
- [ ] Restart (or notify) plugins when the project folder changes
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
