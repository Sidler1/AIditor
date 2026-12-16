# Editor AI: actions, rule files, context selection and memory handling in Zed, Continue, Aider, Cline, Cursor and Copilot

- **Date:** 2026-12-16.
- **Checked at:** branch `runa/aiditor-90eff1/goal-a1100de0`, worktree commit `2f012dfe93d3421fb7d893e7b3a76c7746772152`.
  AIditor facts (section 1) were read from `ROADMAP.md`, `plugins/codeclaude/plugin.json` and the file list of `src/`.
  Nothing was built or run.
- **Method and its limit:** this is a desk comparison written **without web access**. The sandbox of this session
  refused every outbound connection (`CONNECT tunnel failed, response 403` for `aider.chat`, `docs.continue.dev`,
  `docs.cline.bot`, `zed.dev`, `cursor.com`, `docs.github.com`), so **no product page was opened or re-read** for this
  document. Two evidence levels are used, and every table cell carries one of them:
  - **[B:Sn]** the statement is made in an existing Runa research document and was read there on 2026-11-29 or
    2026-11-30: [agent-knowledge-and-mcp-tools.md](agent-knowledge-and-mcp-tools.md) (source key `S<n>`, §2.2, §2.3,
    §2.6 and Sources) or [agent-backends.md](agent-backends.md) (source key `R<n>`, §2.7 and §6). Here only the
    statement in that document was read, not the page behind it.
  - **†** the statement comes from the author's background knowledge of the product, **not re-read** from any page. It
    can be out of date: these products change their menus, file names and defaults every few months. Check every †
    before it is used in a decision or quoted.
  - **?** the author is not sure the statement is right, or a behaviour could not be recalled at all. A cell that says
    "not known" means exactly that, not "the product has no such feature".
- **Sources:** section 6 lists the documentation entry points for each product. They were **not opened** in this task.
  The page paths are the best-known ones and may have moved.
- **Input documents (referenced, not copied):**
  [agent-knowledge-and-mcp-tools.md](agent-knowledge-and-mcp-tools.md) §2.2 (memory types, scope, retrieval, decay),
  §2.3 (knowledge sharing between agents) and §2.6 (context cost), and [agent-backends.md](agent-backends.md) §2.7
  (Aider as a backend). Those documents are about Runa's agents and backends. This one is about the editor user's
  surface, so the overlap is small: Cursor rules, Copilot memory and Aider's repo map are cited from them by key.
- **Scope:** the four topics of the task, for the six tools **as used inside an editor** (Zed, VS Code with Continue,
  Cline or Copilot, Cursor; Aider in a terminal next to an editor). Agent-backend suitability, MCP and skills are out of
  scope here; see the two input documents.

## Summary

- **Actions** (section 2): every tool offers three entry points: a selection or right-click action, a `/` command and a
  prompt template. The tools that let the user *write* their own commands do it with **markdown files in the project**
  (Continue prompts, Cline workflows, Cursor commands, Copilot prompt files) [†]. Edits come back as a **diff the user
  accepts or rejects**, except in Aider, which writes and commits first and offers `/undo` [†]. **Recommendation:**
  context-menu actions plus a `/` menu in the dock, user commands as markdown files with three placeholders, and no
  AI-edit without a diff preview (this is already a v0.4 item in `ROADMAP.md:127`).
- **Rule files** (section 3): `AGENTS.md` is the common denominator (Zed, Cursor, Copilot [B:S36][B:S49]; Cline, Continue
  ?). Tool-specific files differ in name and scoping: `.cursor/rules/*.mdc`, `.github/copilot-instructions.md` plus
  `.github/instructions/*.instructions.md`, `.clinerules`, `.continue/rules`, `.rules` (Zed), `CONVENTIONS.md` (Aider,
  by flag only) [†]. **Recommendation:** read `AGENTS.md` first, add one scoped folder `.aiditor/rules/*.md` with
  `globs` front matter, show which files were loaded, and never silently trust rules from a freshly cloned repository.
- **Context selection** (section 4): the default in all six is "open file and selection plus what the user attaches". The
  attach syntax is `@` (Zed, Continue, Cline, Cursor), `#` (Copilot) or `/add` (Aider) [†]. Indexing of the whole
  codebase is a Cursor and Continue feature; Cline and Aider choose by tool use or repo map instead [†][B:S43].
  **Recommendation:** keep "active file + selection" as the default, add attachment chips for file, selection and
  later diagnostics and terminal, show what is sent, and defer any embedding index.
- **Memory handling** (section 5): the user can **see and edit** rule files in every tool. Only Copilot (Memory) and
  possibly Cursor (Memories) have learned memory with a user-facing list and delete [B:S45][?]. **Pin** exists only as
  an analogue (always-apply rules, default rules). **Archive** was found in none of the six [?]. **Recommendation:** no
  learned memory in AIditor yet; start with user-owned markdown and an explicit "remember this" action that proposes a
  diff to a rules file. If a store comes, give it list, edit, pin, archive and delete from day one.

---

## 1. What AIditor has today (the baseline for the recommendations)

Read from the repository at the commit above. Nothing here was run.

- **Assistant dock and plugin protocol.** `src/app/AssistantDock.{h,cpp}` is the chat panel; plugins with capability
  `assistant` receive `assistant.prompt` requests. The only context a plugin gets is the `editor.activeFile` reply
  (path, text, selection), which `plugins/codeclaude/main.py` turns into an `<active_file>` block. The plugin manifest
  grants `editor.read` (`plugins/codeclaude/plugin.json`).
- **No editor-side action surface for the assistant.** There is no context-menu entry, no `/` menu and no template
  mechanism. The file tree has a context menu (`ROADMAP.md:77`); the editor has none for AI.
- **No rule-file reader in the host.** `codeclaude` wraps the `claude` CLI, which reads its own `CLAUDE.md` files; the
  host passes nothing of the kind. A second vendor plugin (`ROADMAP.md:158`) would get no project rules.
- **No memory.** Conversations resume through `claude --resume` (`ROADMAP.md:126`, in the roadmap as open). There is no
  user-visible store of facts.
- **Planned and relevant** (`ROADMAP.md:123-158`, all open): Stop button and conversation history (`:125`), diff
  preview and approval before AI edits touch the working tree (`:127`), host API `editor.applyEdit`,
  `workspace.openFile`, `workspace.listFiles` and confirm dialogs (`:128`), path confinement that excludes secret files
  (`:130-134`), plugin templates for other vendors (`:158`), later an LSP client for diagnostics (`:162`).

---

## 2. Actions: right-click, slash commands, templates and placeholders, diff output

### 2.1 Table

| Tool | Right-click / selection action | Slash commands | User templates and placeholders | Output as a diff |
|---|---|---|---|---|
| **Zed** | Selection to the inline assistant and to the agent thread via shortcut and context menu; exact menu labels not recalled [†][?] | Slash commands in text threads (for example `/file`, `/tabs`, `/diagnostics`, `/fetch`, `/selection`, `/prompt`); the agent thread uses `@` mentions instead [†][?] | Saved prompts in the **Rules Library**; a `/prompt` command inserts one into a text thread; no placeholder syntax recalled [†][?] | Inline assistant shows the change in place; the agent thread shows edits in a review view with accept and reject per hunk [†] |
| **Continue** | VS Code and JetBrains: selection to chat, "edit" on selection (shortcut and context menu) [†] | Built-in `/` commands exist; user commands are **prompts** invoked with `/name` [†] | Prompt files `.continue/prompts/*.prompt` (or `prompts` in `config.yaml`) with a template body; `{{{ input }}}` style placeholders and context mentions inside the prompt [†][?] | Inline edit shows a diff in the editor with accept and reject per block [†] |
| **Aider** | None: terminal tool. `--watch-files` lets an editor trigger it through `AI!` / `AI?` comments saved in a file [†] | In-chat `/add`, `/drop`, `/read-only`, `/ask`, `/code`, `/architect`, `/diff`, `/undo`, `/commit`, `/run`, `/test`, `/lint`, `/map`, `/tokens`, `/clear`, `/web` and more [†] | No template system; `--load` runs a file of `/commands`; `--message-file` feeds a prompt file [B:R1] | **Edits are written, then auto-committed** (default on) [B:R1]; `/diff` shows the last change and `/undo` reverts the commit [†] |
| **Cline** | VS Code code actions and context menu: add selection or terminal output to Cline, fix, explain, improve [†][?] | `/newtask`, `/smol` (compact), `/newrule`, `/reportbug`, `/deep-planning` and others [†][?] | **Workflows**: markdown files in `.clinerules/workflows/` run as `/name.md` [†][?]; no placeholder syntax recalled [?] | Every edit appears in a diff view with approve or reject; checkpoints let the user compare and restore [†] |
| **Cursor** | "Add to chat" and inline "Edit" on a selection (shortcut and context menu) [†] | Built-in `/` commands plus **custom commands** as markdown files in `.cursor/commands/` [†][?] | Custom commands are plain markdown; text typed after the command name is added; no named placeholders recalled [†][?] | Inline edit shows red and green lines with accept and reject; agent edits show a per-file review [†] |
| **Copilot** (VS Code) | Context menu "Copilot" submenu: explain, fix, generate docs, generate tests, review selection [†] | `/explain`, `/fix`, `/tests`, `/doc`, `/new`, `/clear`, `/help`; chat participants such as `@workspace`, `@terminal` [†] | **Prompt files** `.github/prompts/*.prompt.md` with front matter (`description`, `mode`, `tools`) and variables such as `${selection}`, `${file}`, `${input:name}`; run as `/prompt-name` [†][?] | Inline chat and edit mode show a diff per file; the user keeps or undoes each change [†] |

### 2.2 Observations

1. **User-defined commands are files in the repository** in four of six tools (Continue, Cline, Cursor, Copilot). That
   makes commands reviewable, versioned and shareable with the team, which is the same sharing pattern that section 2.3 of
   the knowledge document finds for rules: must-hold knowledge travels as versioned files [B:S36][B:S49]. Whether the
   prompts of Zed live in files or only in its own library is not known to the author [?].
2. **Placeholders are few and the same.** Where templates exist they offer the selection, the current file and a free
   input [†][?]. Nothing more elaborate is needed for the usual actions (explain, fix, tests, docs).
3. **The diff is the norm, Aider the exception.** Five tools show a change before the user keeps it; Aider relies on
   git for undo [B:R1][†]. For an editor whose roadmap already lists "Diff preview & approval before AI edits touch the
   working tree" (`ROADMAP.md:127`), the diff-first model is the fit.
4. **Slash command and context menu overlap** in all tools that have both: the same action (explain, fix, tests) is
   reachable from the editor and from the chat input [†].

### 2.3 Conclusion and recommendation for AIditor

- **Build in this order:** (a) an editor context submenu "Assistant" with a few built-in actions (explain, fix, write
  tests, document) that sends `assistant.prompt` with the selection; (b) a `/` completion in the dock input listing the
  same actions plus user commands; (c) user commands as markdown files, for example `.aiditor/commands/<name>.md`, with
  optional front matter `description` and three placeholders `{{selection}}`, `{{file}}`, `{{input}}`.
- **Expand templates in the host, not in the plugin.** The host knows the editor state, and any vendor plugin then gets a
  finished prompt. This keeps plugins simple (`ROADMAP.md:158`). This is a design choice of this report, not something
  any of the six tools was shown to do.
- **Output:** a change proposal goes through the diff preview of `ROADMAP.md:127` and `editor.applyEdit`
  (`ROADMAP.md:128`); until then an answer stays text with code blocks. Do not write into the buffer without a visible
  diff. Per-hunk accept and reject is the common bar [†].
- **Not recommended now:** chat participants (`@workspace`-style routing in Copilot) and auto-commit like Aider. Both
  need machinery AIditor does not have, and auto-commit conflicts with the user's own git flow.
- **Open questions:** whether Zed's saved prompts and Copilot's `${...}` variables are as described (check §6 pages
  before copying a syntax); the exact label of each context-menu entry.

---

## 3. Rule files: AGENTS.md, .cursorrules, copilot-instructions.md and others

### 3.1 Table

| Tool | Files it reads | Scoping | Precedence and limits | Reads other tools' files |
|---|---|---|---|---|
| **Zed** | `.rules` at the project root; the **Rules Library** for user rules; "default rules" are added to every thread [†] | Whole project (file) or user-wide (library) [†] | Zed documents a list of fallback names and uses the first it finds [†][?] | Yes: documented fallbacks include `.cursorrules`, `.windsurfrules`, `.clinerules`, `.github/copilot-instructions.md`, `AGENT.md`, `AGENTS.md`, `CLAUDE.md`, `GEMINI.md` [†][?] |
| **Continue** | `.continue/rules/*.md` and `rules` in `config.yaml`; rules from the Continue Hub [†] | Front matter `globs`, `regex`, `alwaysApply`, `description` (agent decides) [†][?] | Not recalled [?] | `AGENTS.md` and others: not known [?] |
| **Aider** | No automatic rule file. `CONVENTIONS.md` is loaded by `--read CONVENTIONS.md` or `read:` in `.aider.conf.yml` [B:R1][†] | Always on once configured; read-only, so it is cached [†][?] | None documented | No [†][?] |
| **Cline** | `.clinerules` as a file **or a folder** of markdown files; global rules in a user folder; each rule can be toggled in the UI [†][?] | Per file toggle; later versions add conditional rules [†][?] | Not recalled [?] | Reads `.cursorrules` and `.windsurfrules` [†][?]; `AGENTS.md` was reported as supported [?] |
| **Cursor** | `.cursor/rules/*.mdc`; `.cursorrules` (older); User Rules in settings; Team Rules; `AGENTS.md` [B:S36] | Four rule types: always apply, auto-attached by `globs`, agent-requested by description, manual `@` mention [B:S36][†] | Team → Project → User [B:S36] | `AGENTS.md` yes [B:S36]; others no [†][?] |
| **Copilot** | `.github/copilot-instructions.md`; `.github/instructions/*.instructions.md`; `AGENTS.md`; `CLAUDE.md`; `GEMINI.md` [B:S49][B:S47] | `applyTo` glob in the front matter of `*.instructions.md` [†] | Personal, repository and organisation instructions combine; precedence is documented by GitHub [†][?] | Yes, as listed [B:S49] |

### 3.2 Observations

1. **`AGENTS.md` is the shared file.** Cursor, Copilot and Zed read it [B:S36][B:S49][†]; the knowledge document also
   records that Codex merges it from the repository root down up to 32 KiB and Devin caps it at 16 KiB [B:S34][B:S56],
   so a **size cap** is normal. Cline's and Continue's position is not certain [?].
2. **Everyone else adds a scoped, multi-file format** on top: Cursor `.mdc` with `globs`, Copilot `applyTo`, Continue
   `globs`, Cline folder of rules [B:S36][†]. Scoping by glob is the one capability that matters, because it keeps
   unrelated rules out of the prompt (context cost, knowledge document §2.6).
3. **Cross-reading is a convenience, not a standard.** Zed reads many foreign names, Cursor reads only `AGENTS.md`,
   Aider reads none [†][?]. No product shows the user *which* file won. The user-visible list of active rules is
   Cline's toggle UI and Cursor's rules page [†][B:S36].
4. **Rules are untrusted input.** A repository the user just cloned can carry rules that steer the assistant. None of the
   sources read for this report discusses that risk; it is an inference from how rules are injected, not a documented
   finding [?].

### 3.3 Conclusion and recommendation for AIditor

- **Read `AGENTS.md` at the project root first.** It is the only file name several unrelated tools agree on.
- **Add exactly one AIditor-specific folder** for scoped rules, `.aiditor/rules/*.md`, with front matter `globs` and
  `description`, to be matched against the active file. Do not invent a second scoping scheme; `globs` is the common
  word [B:S36][†].
- **Do not auto-ingest foreign formats.** Show "found `.cursorrules`, `.github/copilot-instructions.md`" in the dock
  with a one-click opt-in per file. This costs a settings row and avoids a hidden prompt change.
- **Be transparent:** list the loaded rule files in the dock (name and size) and cap the total, as the other tools do
  (32 KiB is the Codex figure [B:S34]).
- **Trust gate:** ask once per project before rule files from the project are sent to a plugin that has `network`
  (`plugins/codeclaude/plugin.json` has it). This follows `ROADMAP.md:130-134` on host-side confinement; it is a
  recommendation of this report.
- **Plugin side:** for `codeclaude` the `claude` CLI already reads `CLAUDE.md`; the host must not duplicate it. Host
  injection is for plugins that do not read project files themselves.
- **Open questions:** whether Cline and Continue read `AGENTS.md`; whether Zed's fallback list is current; Copilot's
  exact precedence order.

---

## 4. Context selection

### 4.1 Table

| Tool | Default context | How the user adds more | Whole-codebase retrieval | Excluding files |
|---|---|---|---|---|
| **Zed** | Open file and selection in inline assist; the agent thread starts empty and uses tools to read files [†][?] | `@` mentions of files, directories, symbols, threads, rules and URLs; images; `/` commands in text threads [†] | The agent searches with tools; a semantic index in the agent was not recalled [†][?] | Project-level file scan exclusions; no dedicated AI ignore file recalled [†][?] |
| **Continue** | Chat: current selection or file by choice; edit: the selection [†] | `@` context providers: file, folder, code, docs, diff, terminal, problems, url, web, codebase, repo map and more [†][?] | Embeddings-based `@codebase`; user-chosen embedding model [†] | `.continueignore` [†][?] |
| **Aider** | Only the files the user has added with `/add`; a repo map of the rest is always sent (default 1k tokens, graph ranking) [B:S43][B:R8] | `/add` (editable), `/read-only`, `/web <url>`, `/paste` [†] | **Repo map** by tags and graph ranking, not embeddings [B:S43] | `.gitignore`; `--aiderignore` [†][?] |
| **Cline** | The task text; Cline explores with tools and asks to read files [†] | `@file`, `@folder`, `@url`, `@problems`, `@terminal`, `@git-changes`, drag and drop [†][?] | **No index**; it chooses files itself by reading, listing and searching [†][?] | `.clineignore` [†][?] |
| **Cursor** | Open file and cursor position in chat; agent finds files itself [†] | `@Files`, `@Folders`, `@Code`, `@Docs`, `@Git`, `@Web`, `@Link`, `@Past Chats`, `@Cursor Rules`, and others [†][?] | **Embedding index** of the repository, optional per project [†] | `.cursorignore` and `.cursorindexingignore` [†][?] |
| **Copilot** | Active file and selection; edit mode has an explicit working set of files [†] | `#file`, `#selection`, `#codebase`, `#editor`, `#changes`, `#problems`, `#fetch`, `#githubRepo`; `@workspace` participant; drag and drop [†] | `#codebase` and `@workspace` search the workspace, with a local or remote index [†][?] | Content exclusion set by repository or organisation admins [†][?] |

### 4.2 Observations

1. **Two designs exist.** *Index and mention* (Continue, Cursor, Copilot) and *agent explores* (Cline, Zed agent,
   Aider through its repo map). The second needs no embedding model and no index storage, but costs tool calls and
   tokens at run time [†][B:S43].
2. **Default context is small and visible:** active file plus selection. The extras come from an explicit `@`, `#` or
   `/add` token, which doubles as the display of what is sent (a chip or a line in the prompt) [†].
3. **Everyone has an ignore mechanism**, mostly an own file (`.cursorignore`, `.clineignore`, `.continueignore`) and
   `.gitignore` reuse [†][?]. AIditor's roadmap already requires that host APIs "exclude secret files (`.env`, `.ssh`,
   `.gitignore`-d)" (`ROADMAP.md:130-133`).
4. **Context has a cost** that the user rarely sees before sending. Aider reports tokens after the fact and its docs
   call the counts estimates [B:R7]; AIditor's dock already shows context use and cost from `assistant.status`.

### 4.3 Conclusion and recommendation for AIditor

- **Keep the default** (active file and selection from `editor.activeFile`). It matches every tool's baseline.
- **Add an attachment row** to the dock input, with a typed `@` completion for: file (from `workspace.listFiles`,
  `ROADMAP.md:128`), selection, open tabs; later diagnostics (LSP, `ROADMAP.md:162`) and terminal output (terminal panel,
  `ROADMAP.md:157`). Each attachment is a visible chip that can be removed before sending.
- **Show size before sending:** a token estimate next to the chips. This reuses the status strip's context fields and
  addresses the cost visibility gap of observation 4.
- **Defer an embedding index.** It needs a model, storage and an indexer thread, none of which exists, and the agent-
  explores design works with `codeclaude` today because the `claude` CLI reads files itself. Revisit when a second vendor
  plugin without file tools arrives.
- **Exclusions are host-side and mandatory:** the host applies the secret-file and `.gitignore` exclusion before any file
  text leaves for a plugin (`ROADMAP.md:130-134`). An own `.aiditorignore` is optional and lower priority.
- **Open questions:** Zed's current default for the agent thread; whether Continue and Copilot indexes are local or
  remote today; the Copilot exclusion mechanism's current name.

---

## 5. Memory handling by the user: see, edit, pin, archive, delete

"Memory" here means anything the assistant carries between conversations. Two kinds are separated, as the knowledge
document does (section 2.2 there: learned memory is kept apart from written instructions [B:S14][B:S31][B:S45]):
**written** (files the user owns) and **learned** (facts the tool stores by itself).

### 5.1 Table

| Tool | Written memory | Learned memory | See | Edit | Pin | Archive | Delete |
|---|---|---|---|---|---|---|---|
| **Zed** | Rules Library, `.rules` [†] | Not known [?] | Library list [†] | Yes, in the library [†] | "Default rule" marker adds a rule to every thread [†] | Not known [?] | Delete from library [†] |
| **Continue** | `.continue/rules`, prompts [†] | None native recalled [?] | Files | Files | `alwaysApply: true` [†][?] | Not known [?] | Delete the file |
| **Aider** | `CONVENTIONS.md`; chat history file `.aider.chat.history.md`, reloadable with `--restore-chat-history` [B:R1][†] | None; history is summarised past a token limit [B:R1] | Files | Files | `--read` keeps a file always loaded [B:R1][†] | Not known [?] | Delete the file |
| **Cline** | `.clinerules`; the **Memory Bank** is a documented *pattern* of markdown files that Cline is told to maintain, not a built-in store [†][?] | Not built in [†][?] | Files; task history list [†] | Files | Rule toggle on or off [†][?] | Not known [?] | Delete files or tasks [†][?] |
| **Cursor** | Rules, `AGENTS.md` [B:S36] | The rules page documents no memory feature [B:S36]; a "Memories" feature has been reported in settings and its current state is not known to the author [†][?] | Rules page [B:S36] | Rules: yes | `alwaysApply` rules [B:S36] | Not known [?] | Delete rule or memory entry [†][?] |
| **Copilot** | Instruction files [B:S49] | **Copilot Memory**: facts with code citations, checked against the current branch, expiring after 90 days by default (7 to 180), upvote resets, downvoted facts deleted [B:S45] | Memory settings of the repository, per the docs page [B:S45][?] | Not known whether a fact can be edited [?] | Upvote as renewal, not a pin [B:S45] | Not known [?] | Yes, and downvote removes [B:S45][?] |

### 5.2 Observations

1. **See and edit are solved by plain files** in all six: the user opens the rule or conversation file in the editor.
   That is why files win for written memory [†].
2. **Learned memory with a user surface is rare.** Of the six, Copilot's is documented in the existing research [B:S45].
   Devin, Codex and Claude Code also keep it apart from rules, per the knowledge document [B:S14][B:S31][B:S38]. They
   are not in the scope of this comparison.
3. **Pin has no common name.** The nearest equivalents are "always apply" (Cursor, Continue), "default rule" (Zed) and
   `--read` (Aider). They pin *a rule file*, not a learned fact.
4. **Archive was not found in any of the six.** The choice is keep or delete, with expiry in Copilot [B:S45]. A
   hidden-but-restorable state is a feature Runa itself has for its agents' memories (a row can be archived and restored,
   `agent-knowledge-and-mcp-tools.md` §1.2, "Lifecycle"), which is evidence that it is useful, not that editors offer it.
5. **Provenance and validity make memory trustworthy:** Copilot checks citations and expires facts, Devin stamps each
   note with source and date [B:S45][B:S38]. A store without them grows stale (knowledge document §2.2, patterns).

### 5.3 Conclusion and recommendation for AIditor

- **Do not build learned memory in the next milestone.** The roadmap's own v0.4 theme is stop, history, diff and plugin
  safety (`ROADMAP.md:123-158`); a hidden store would add an untrusted-write path before the diff preview exists.
- **Written memory first:** `AGENTS.md` and `.aiditor/rules/` (section 3) are the memory. The user sees and edits them in
  the editor itself, versions them in git and deletes them with the file manager. This gives *see, edit, delete* for
  free.
- **An explicit "Remember this" action** in the dock (and `/remember`) that **proposes a line for a rules file as a
  diff** the user accepts. This puts learned content behind the same review gate as code edits and reaches what Copilot
  does with its dreaming pull requests for instruction changes [B:S46], without a background writer.
- **If a store is added later,** give it from the start: a list view, edit in place, **pin** (always include), **archive**
  (hidden, restorable, not deleted), **delete**, plus provenance (conversation, date) and scope (user or project). Prefer
  markdown or JSON files under the project or user config over a database, so git and the user's tools keep working.
  Add an age or validity check (Copilot's 90 days and citations are the model [B:S45]).
- **Keep learned memory out of the rules path:** never present a learned fact as a rule the assistant "must" follow;
  Copilot's own docs say a memory should not be relied on as a rule [B:S45].
- **Open questions:** whether Cursor still ships a Memories feature; whether Copilot Memory facts can be edited by the
  user; whether Continue or Cline have gained a built-in store since the author's knowledge was fixed.

---

## 6. Sources and what was not checked

### 6.1 Sources

**None of these pages was opened for this document** (no network in the session). They are the documentation entry
points the statements marked † come from. Page paths are best known and may have moved; the entry points are stable.

- Zed: <https://zed.dev/docs/> (AI section: rules, inline assistant, text threads and slash commands, agent panel)
- Continue: <https://docs.continue.dev/> (rules, prompts, context providers, edit)
- Aider: <https://aider.chat/docs/usage/commands.html>, <https://aider.chat/docs/usage/conventions.html>,
  <https://aider.chat/docs/usage/watch.html>, <https://aider.chat/docs/repomap.html>
- Cline: <https://docs.cline.bot/> and <https://github.com/cline/cline> (rules, workflows, slash commands, memory bank)
- Cursor: <https://cursor.com/docs/context/rules>; the pages for commands, `@` symbols and indexing sit under
  <https://cursor.com/docs/> (paths not confirmed)
- GitHub Copilot: <https://docs.github.com/en/copilot/how-tos/configure-custom-instructions/add-repository-instructions>
  and <https://code.visualstudio.com/docs/copilot/> (custom instructions, prompt files, chat context)

**Statements marked [B:Sn] and [B:Rn]** come from the existing documents; their own source lists give the pages and
access dates:

- S14, S31, S38 (Claude Code, Codex, Devin memory), S34 (Codex `AGENTS.md`, 32 KiB), S36 (Cursor Rules), S43 (Aider
  repo map), S45 (Copilot Memory), S46 (GitHub Changelog, 2026-10-28), S47, S49 (Copilot custom-instruction files),
  S56 (Devin `AGENTS.md`): see "Sources" in [agent-knowledge-and-mcp-tools.md](agent-knowledge-and-mcp-tools.md).
- R1 (Aider options reference, <https://aider.chat/docs/config/options.html>), R7 (Aider token limits,
  <https://aider.chat/docs/troubleshooting/token-limits.html>), R8 (Aider repo map,
  <https://aider.chat/docs/repomap.html>), all accessed 2026-11-29 by that document's author: see §6 of
  [agent-backends.md](agent-backends.md).

### 6.2 What was not checked

- Every † statement. The six products change often; the author's knowledge may be a release or more behind. Menu labels,
  default file names (`.cursor/commands/`, `.clinerules/workflows/`, `.continue/prompts/`), placeholder syntaxes and
  whether Cline and Continue read `AGENTS.md` are the least certain items.
- Whether Zed's agent thread has an index or only tool search.
- Whether Cursor's Memories feature still exists, and its management UI.
- Any version numbers, prices or release dates: none are given on purpose.
- AIditor's behaviour was read from the roadmap and the file list, not by running the application; `ROADMAP.md` items
  marked open were taken as open without checking the code for partial work.
- The recommendations are this report's judgement. No usability test or measurement backs them.

### 6.3 Suggested next step

Before the recommendations become tasks, one person with web access re-reads the pages in 6.1 and turns each † into a
checked statement with an access date, or removes it. Sections 2.3, 3.3, 4.3 and 5.3 do not depend on any single † cell:
they rest on the shared pattern (files in the repository, `AGENTS.md`, `@`-style attachment, diff before apply) that
appears in more than one tool and in the existing documents' notes [B:S36][B:S45][B:S49].
