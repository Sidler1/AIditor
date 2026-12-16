# Editor AI: actions, rule files, context selection and memory handling in Zed, Continue, Aider, Cline, Cursor and Copilot

- **Date:** 2026-12-16.
- **Checked at:** AIditor commit `2f012df` (`ROADMAP.md`, `plugins/codeclaude/`, `src/`). Nothing was built or run.
- **Method:** the product sites were not reachable from the session, but `raw.githubusercontent.com` was. For five of the
  six tools the documentation **source files** in the vendors' public repositories (branch `main`) were read on
  2026-12-16. The published pages may differ slightly. Cursor's documentation source was not available there.
- **Evidence marks:**
  - **[Z1]**, **[C1]**, **[A1]**, **[L1]**, **[G1]** ...: read for this document, listed in section 6.
  - **[B:Sn]** / **[B:Rn]**: taken from [agent-knowledge-and-mcp-tools.md](agent-knowledge-and-mcp-tools.md) or
    [agent-backends.md](agent-backends.md) (source keys there). The page behind it was not re-read.
  - **†**: background knowledge, **not verified**. Almost all † are in the Cursor rows. Check before relying on it.
  - "Not found" means: not on the pages read. It does not prove that the feature is missing.
- **Input documents:** [agent-knowledge-and-mcp-tools.md](agent-knowledge-and-mcp-tools.md) §2.2 (memory), §2.3 (shared
  knowledge), §2.6 (context cost) and [agent-backends.md](agent-backends.md) §2.7 (Aider). They cover Runa's agents; this
  document covers what an editor user sees and operates.

## Summary

- **The market moved.** Continue's repository is read-only after a final 2.0.0 release [C1]. Zed removed its Inline
  Assistant and replaced its Rules Library with skills and `AGENTS.md` [Z2][Z3]. VS Code's prompt files run only in a
  harness that will be removed by February 2027 [G3]. Do not copy those three designs.
- **Actions:** offer a few right-click actions and a `/` menu, store user commands as **skills** (`SKILL.md`), and show
  every AI edit as a diff before it is written.
- **Rule files:** read `AGENTS.md` first; add one folder of glob-scoped rules; show which files are active; load project
  rules only from trusted projects.
- **Context:** keep "active file + selection", add removable `@` attachments, build no embedding index now.
- **Memory:** start with files the user owns plus a "Remember this" action that proposes a diff. Pin and archive for
  single memories were found in none of the six tools, so AIditor would have to design them itself.

---

## 1. What AIditor has today

- The assistant plugin gets the active file's path, text and selection (`editor.activeFile`, used in `build_prompt` in
  `plugins/codeclaude/main.py`). The plugin has permission `editor.read` and `network: true`
  (`plugins/codeclaude/plugin.json`).
- There is no AI entry in an editor context menu, no `/` menu, no template mechanism, no rule-file reader in the host and
  no memory store. The only custom context menu found in `src/` is the file tree's (`src/app/FileTreeDock.cpp:63`).
- Open v0.4 items this document builds on: conversation history (`ROADMAP.md:125`), diff preview and approval (`:127`),
  `editor.applyEdit` and `workspace.listFiles` (`:128`), path confinement and secret-file exclusion (`:130-134`),
  terminal (`:157`), plugin templates for other vendors (`:158`); LSP diagnostics are v0.5 (`:162`).

---

## 2. Actions: right-click, slash commands, templates, diff output

### 2.1 Table

| Tool | Right-click / selection | Slash commands | User templates and placeholders | Output as a diff |
|---|---|---|---|---|
| **Zed** | "Add to Agent Thread" on a selection [Z6]; Inline Assistant removed [Z3] | `/` lists skills; `/compact`, `/create-skill` [Z2][Z4] | Skills: `.agents/skills/<name>/SKILL.md` or `~/.agents/skills/`; no placeholders found [Z2] | Review tab for all changes; accept or reject per hunk or all [Z4] |
| **Continue** (ended) | Submenu with two entries: add to chat, edit [C2]; `Ctrl+I` edits the selection [C3] | User prompts with `invokable: true` [C4] | Markdown files with front matter; no placeholders on the page; highlighted code can be added [C4] | Inline diff, accept or reject per change or all [C3] |
| **Aider** (terminal) | None; with `--watch-files`, comments ending in `AI!` (change) or `AI?` (question) trigger it from any editor [A2] | About 40, e.g. `/add`, `/ask`, `/architect`, `/diff`, `/undo`, `/test` [A1] | No templates found; `/load` runs a file of commands [A1], `--message-file` sends a prompt file [A5] | Writes and **commits first**; `/diff` shows, `/undo` reverts [A3] |
| **Cline** | Add to, Fix, Explain, Improve with Cline; Fix also in the lightbulb; "Add to Cline" in the terminal [L1] | `/newtask`, `/smol`, `/newrule`, `/deep-planning`, `/reportbug` [L2] | Skills run as `/<name>` [L2]; no placeholders found | Diff with Approve or Reject before writing [L3]; checkpoints with Compare and Restore [L4] |
| **Cursor** | Add selection to chat, inline edit † | Built-in commands †; skills are documented [B:S35] | Custom commands in `.cursor/commands/*.md` †; skills [B:S35] | Inline diff and per-file review † |
| **Copilot** (VS Code) | Explain, Fix [G1]; inline chat on a selection [G2] | `/plan`, `/compact`, `/clear`, `/fork`, `/<skill>` [G4] | Skills; older prompt files `.github/prompts/*.prompt.md` with `${selection}` and `${input:name}`, deprecated with the Local harness [G3] | Keep or Undo per change, file or all; agent edits are **already on disk** while pending [G5] |

### 2.2 Observations

1. **Skills replace tool-specific templates.** Zed, Cline and Copilot run a `SKILL.md` as a slash command [Z2][L2][G4],
   and Cursor documents skills too [B:S35]. The format is shared, the folder is not: Zed `.agents/skills/`, Cline
   `.cline/skills/` and also `.claude/skills/` [L5].
2. **Named placeholders are fading.** They were found only in VS Code's deprecated prompt files [G3]. Elsewhere the user
   types free text after the command and the selection travels as normal context.
3. **Three safety models:** approve before writing (Cline), write then keep or undo (Copilot, Zed), commit then revert
   (Aider).
4. **Context menus are short:** one to four entries in the tools where the menu could be read.

### 2.3 Conclusion and recommendation for AIditor

- **Editor submenu "Assistant"** with five entries: Add to chat, Explain, Fix, Write tests, Document. The first fills the
  dock input; the others send a fixed prompt with the selection. Cline and Copilot show that Explain and Fix are the core.
- **`/` completion in the dock** with the same actions plus user commands.
- **User commands as skills**, read from `.agents/skills/<name>/SKILL.md` (project) and `~/.agents/skills/` (user), not
  as an AIditor-only prompt format. Text after the command is the free input. If placeholders are wanted, limit them to
  `{{selection}}`, `{{file}}` and `{{input}}`, expanded by the host so that every vendor plugin gets finished text. The
  placeholders are this report's proposal, not a standard.
- **Approve before writing** (Cline's model) as default. It matches `ROADMAP.md:127` and the rule in `:134` that the
  dialog binds to the exact diff. Accept and reject per hunk is the target; whole-file approval is enough for a first
  version.
- **Not recommended:** auto-commit, and comment triggers as in Aider, which mix instructions into the source code.

---

## 3. Rule files

### 3.1 Table

| Tool | Own files | Scoping | Order and conflicts | Reads foreign files |
|---|---|---|---|---|
| **Zed** | `AGENTS.md` (project), `~/.config/zed/AGENTS.md` (personal) [Z1] | Whole project or user [Z1] | **Only the first match** is used: `.rules`, `.cursorrules`, `.windsurfrules`, `.clinerules`, `.github/copilot-instructions.md`, `AGENT.md`, `AGENTS.md`, `CLAUDE.md`, `GEMINI.md`; project beats personal [Z1] | Yes, that list [Z1] |
| **Continue** (ended) | `.continue/rules/*.md`, `rules` in `config.yaml` [C5] | `globs`, `regex`, `description`, `alwaysApply` [C5] | Loaded in file-name order and joined [C5] | First of `AGENTS.md`, `AGENT.md`, `CLAUDE.md` at the workspace root (source code) [C6] |
| **Aider** | None automatic; `CONVENTIONS.md` via `--read` or `read:` in `.aider.conf.yml` [A4] | Always on once configured, read-only [A4] | Not found | Any file the user names; no automatic detection found [A4] |
| **Cline** | `.clinerules/`, `.cline/rules/`; global `~/Documents/Cline/Rules` and others [L6] | `paths` globs; no front matter means always on [L6] | All combined; workspace beats global [L6] | `.cursorrules`, `.windsurfrules`, `AGENTS.md` [L6] |
| **Cursor** | `.cursor/rules/*.mdc` †, User and Team Rules, `AGENTS.md` [B:S36]; `.cursorrules` is the older form † | `alwaysApply`, `globs`, description, `@` mention [B:S36] | Team, then Project, then User [B:S36] | `AGENTS.md` [B:S36] |
| **Copilot** (VS Code) | `.github/copilot-instructions.md` or `AGENTS.md`; `.github/instructions/**/*.instructions.md`; personal `~/.copilot/` [G6] | `applyTo` globs; nested `AGENTS.md` [G6] | Combined, **no general precedence** between files [G6] | `AGENTS.md`; the deprecated Local harness also `CLAUDE.md` [G6]. On GitHub's side also `CLAUDE.md`, `GEMINI.md` [B:S49] |

### 3.2 Observations

1. **`AGENTS.md` is the common file.** Five of six read it by themselves; Aider can load it with `--read`.
2. **Glob scoping is common, its key is not:** `globs` (Continue, Cursor), `paths` (Cline), `applyTo` (Copilot).
3. **First match can hide rules.** In Zed a leftover `.cursorrules` wins over `AGENTS.md` [Z1].
4. **The better tools show what is active.** Cline has a toggle per rule and reports "Conditional rules applied" [L6];
   Continue lists rules in its toolbar [C5]; VS Code shows used instruction files under References where available [G7].
5. **Rules from a cloned repository are an attack path.** Zed loads project **skills** only from trusted worktrees, which
   "prevents a malicious project from injecting instructions into your agent's system prompt" [Z2]. Whether its trust
   gate also covers `AGENTS.md` was not found.

### 3.3 Conclusion and recommendation for AIditor

- **Read `AGENTS.md` at the project root**, plus one personal file in AIditor's config folder. On conflict, project
  beats personal, as in Zed and Cline.
- **One scoped folder:** `.aiditor/rules/*.md` with front matter `globs` and `description`. Without `globs` a rule is
  always on. Combine all matching files; do not use "first match wins".
- **Offer foreign files, do not load them silently:** show "found `.cursorrules`" with a one-click opt-in.
- **Show active rules** in the dock with name, size and a toggle (Cline's model), and cap the total size. Codex's 32 KiB
  is a usable reference [B:S34].
- **Trust gate:** ask once per project before its rules or skills reach a plugin.
- **Avoid double loading:** `codeclaude` wraps the `claude` CLI, which reads its own instruction files. The host needs a
  manifest flag such as "reads project rules itself". The flag is a proposal and does not exist yet.

---

## 4. Context selection

### 4.1 Table

| Tool | Default context | How the user adds more | Whole-codebase search | Excluding files |
|---|---|---|---|---|
| **Zed** | The message; the agent searches by itself [Z4] | `@` files, directories, symbols, threads, skills, diagnostics, branch diff, URLs; selection by shortcut or `+`; images [Z4] | Agent tools [Z4][Z5]; no index found | Not checked |
| **Continue** (ended) | Chat: the typed text; active file with `Alt+Enter`; edit: selection plus current file [C3][C7] | `@Files`, `@Terminal`, `@Git Diff`, `@Problems`, `@Open` and others [C7][C8] | Agent tools; embedding-based `@Codebase` is **deprecated** [C9] | `.gitignore`, `.continueignore` (documented for the old index) [C9] |
| **Aider** | Repo map (1k tokens by default, can grow) plus files in the chat [A6] | `/add`, `/read-only`, `/web`, `/paste`, or an `AI` comment in a file [A1][A2] | Repo map by graph ranking, no embeddings [A6] | `.aiderignore` [A5] |
| **Cline** | The message; reads files with tools; open tabs also decide which rules apply [L1][L6] | `@/file`, `@/folder/`, drag and drop, `+`; other sources are just described in words [L1] | Agent tools; no index found | `.clineignore`, **to be removed**: it was never an access barrier [L7] |
| **Cursor** | Open file † | `@` files, folders, docs and more † | Embedding index † | `.cursorignore` † |
| **Copilot** (VS Code) | Active file or selection "when the interface, harness, and context settings include it" [G8] | `#` file, folder, `#selection`; Add Context; drag and drop; paste [G9] | `#codebase` semantic index, partly by **upload to GitHub**, plus grep and usages [G10] | `.gitignore`, `files.exclude`, `search.exclude`; bypassed for an open file [G10]; admin content exclusion [G11] |

### 4.2 Observations

1. **Agentic search is winning over a local index.** Continue deprecated its embedding provider in favour of tools [C9];
   Zed and Cline work with tools. Copilot keeps an index, but runs it as a service [G10].
2. **Attachment lists get shorter.** Cline now documents only files and folders for `@` [L1].
3. **Ignore files are not a security boundary.** Cline says so and is removing its own [L7]; VS Code bypasses
   `.gitignore` for an open file [G10].
4. **Cost display is normal:** Zed shows the tokens of the thread next to the input [Z4], Aider has `/tokens` [A1].

### 4.3 Conclusion and recommendation for AIditor

- **Keep active file plus selection as default, but make it visible:** show both as chips the user can remove before
  sending. Today the dock shows context use and cost (`src/app/AssistantDock.cpp:967-1007`), but no control for the
  file that goes along.
- **`@` completion in this order:** file, folder, selection, open tabs; then diagnostics (after LSP, `ROADMAP.md:162`)
  and terminal output (after `:157`).
- **Show an estimated size** next to the chips. Label it as an estimate.
- **No embedding index now.** The `claude` CLI already searches by itself. Revisit only for a vendor plugin without file
  tools; a repo map like Aider's would be the cheaper first step.
- **Enforce exclusions in the host** (`ROADMAP.md:130-134`), also for the open file: warn before a `.env` is sent. Do
  not add an `.aiditorignore` that only looks like protection. The host check does not cover files a CLI reads through
  its own sandbox paths; that has to be limited there.

---

## 5. Memory handling by the user

**Written** memory is files the user owns. **Learned** memory is facts the tool stores by itself.

### 5.1 Table

| Tool | Written / learned | See | Edit | Pin (always include) | Archive | Delete |
|---|---|---|---|---|---|---|
| **Zed** | Written: `AGENTS.md`, skills. Learned: not found | Files; skills page in settings [Z2] | Files; "Open" on the skills page [Z2] | Personal or project `AGENTS.md` is always on [Z1] | Not for memory; **threads** can be archived and restored [Z4] | Delete button for skills [Z2] |
| **Continue** (ended) | Written: rules; the agent can create one on request [C5]. Learned: not found | Rules list in the toolbar [C5] | Files | `alwaysApply: true` [C5] | Not found | Delete the file |
| **Aider** | Written: conventions file, chat history file `.aider.chat.history.md` [A4][A5]. Learned: not found | Files; `/ls` lists files in the chat [A1] | Files | `read:` in the config [A4] | Not found | `/drop`, `/clear`, `/reset` for the session [A1]; delete the file |
| **Cline** | Written: rules. "Memory Bank" is a **method**: markdown files in `memory-bank/` that Cline updates when told to [L8] | Files; Rules panel [L6] | Files | Rule without front matter is always on [L6] | No archive; a rule can be **switched off without deleting** it [L6] | Delete the file |
| **Cursor** | Written: rules [B:S36]. Learned: no memory feature on the rules page read by the earlier document [B:S36]; a "Memories" feature existed at some time † | Rules settings † | Files † | `alwaysApply` [B:S36] | Not checked | Delete the rule † |
| **Copilot: cloud memory** | Learned: repository facts and user preferences [G12] | Repository or personal settings on GitHub, ranked by usefulness [G12][G13] | **No** direct edit; state a correction in chat [G12] | Not found; upvotes are automatic and only extend the life [G12] | No; downvoted entries are hidden until they expire [G12] | Yes, single or several [G13]. "Forget" in chat only downvotes [G14] |
| **Copilot: local files** (deprecated harness) | Learned: files under `/memories/` for user, repository, session [G14] | "Chat: Show Memory Files" [G14] | Ask the agent [G14] | First 200 lines of user memory load in every session [G14] | Not found | Ask the agent, or "Clear All Memory Files" [G14] |

**Conflicting sources:** GitHub gives a 90-day default expiry, 7 to 180 days for repository facts [G12], which agrees with
[B:S45]. The VS Code page says unused entries are deleted after 28 days [G14]. This document follows GitHub, which runs
the service. The two also disagree on whether memory is on by default in VS Code [G13][G14].

### 5.2 Observations

1. **Only Copilot documents learned memory** among the tools whose pages were read. The others rely on files.
2. **See and delete are standard, edit is not.** GitHub's settings allow neither creating nor editing a memory [G12].
   With plain files all three come for free.
3. **Pin exists only for whole rule files**, as "always on". **Archive exists only next to memory:** Zed archives
   threads, Cline switches rules off.
4. **Hidden states confuse.** In Copilot a memory that vanished from the list may still be stored, and "forget" does not
   delete [G12][G14].
5. **Evidence makes memory trustworthy.** Copilot stores citations, checks them before use and lets entries expire, yet
   says a memory "should not be relied on as a rule that will always be followed" [G12].

### 5.3 Conclusion and recommendation for AIditor

- **Step 1, no store:** `AGENTS.md` and `.aiditor/rules/` are the memory. The user sees, edits and deletes them in the
  editor and git keeps the history.
- **Step 2, "Remember this"** in the dock and as `/remember`: it proposes one line for a rules file **as a diff**, and
  nothing is stored without approval. Cline's `/newrule` [L2] and Continue's rule creation [C5] are the closest examples.
- **Step 3, a learned store only if step 2 is not enough.** Then with a list view from the first version:

  | Operation | Recommended behaviour |
  |---|---|
  | See | One list with text, scope (user or project), source conversation, date and last use. No hidden entries. |
  | Edit | Directly in the list. This is the gap in Copilot's settings. |
  | Pin | Always sent, never expires; show the total size of pinned entries. |
  | Archive | Never sent, stays visible under a filter, can be restored. Expired entries go here, not to deletion. |
  | Delete | Final, with confirmation. "Forget this" in chat must do the same or say that it does not. |

- **Store as plain files** (markdown or JSONL), project entries separate from user entries. Copilot's experimental
  `.github/copilot-memories.jsonl` [G14] shows the risk: such a file can be committed by accident, so keep it outside the
  repository by default and never store secrets.
- **Do not mix facts with rules:** send learned facts as hints, rules as instructions.
- The store design (pin, archive, list) is this report's judgement. None of the six tools demonstrates it, so test it
  with users before building it. Runa's own archive-and-restore lifecycle for agent memory is a related example
  ([agent-knowledge-and-mcp-tools.md](agent-knowledge-and-mcp-tools.md) §1.2).

---

## 6. Sources and what was not checked

### 6.1 Read on 2026-12-16

Base for all paths: `https://raw.githubusercontent.com/`. Every link below was opened.

**Zed** (`zed-industries/zed`)

- Z1 Instructions: <https://raw.githubusercontent.com/zed-industries/zed/main/docs/src/ai/instructions.md>
- Z2 Skills: <https://raw.githubusercontent.com/zed-industries/zed/main/docs/src/ai/skills.md>; replacement of Rules:
  <https://raw.githubusercontent.com/zed-industries/zed/main/docs/src/ai/rules.md>
- Z3 Inline Assistant removed: <https://raw.githubusercontent.com/zed-industries/zed/main/docs/src/ai/inline-assistant.md>
- Z4 Agent Panel: <https://raw.githubusercontent.com/zed-industries/zed/main/docs/src/ai/agent-panel.md>
- Z5 Documentation index (lists the Tools page): <https://raw.githubusercontent.com/zed-industries/zed/main/docs/src/SUMMARY.md>
- Z6 Editor context menu (source): <https://raw.githubusercontent.com/zed-industries/zed/main/crates/editor/src/mouse_context_menu.rs>

**Continue** (`continuedev/continue`)

- C1 README, end of maintenance: <https://raw.githubusercontent.com/continuedev/continue/main/README.md>
- C2 VS Code menu definition (source): <https://raw.githubusercontent.com/continuedev/continue/main/extensions/vscode/package.json>
- C3 Edit: <https://raw.githubusercontent.com/continuedev/continue/main/docs/ide-extensions/edit/quick-start.mdx>,
  <https://raw.githubusercontent.com/continuedev/continue/main/docs/ide-extensions/edit/how-it-works.mdx>
- C4 Prompts: <https://raw.githubusercontent.com/continuedev/continue/main/docs/customize/deep-dives/prompts.mdx>
- C5 Rules: <https://raw.githubusercontent.com/continuedev/continue/main/docs/customize/deep-dives/rules.mdx>
- C6 Rule loader (source): <https://raw.githubusercontent.com/continuedev/continue/main/core/config/markdown/loadMarkdownRules.ts>
- C7 Chat context: <https://raw.githubusercontent.com/continuedev/continue/main/docs/ide-extensions/chat/context-selection.mdx>
- C8 Context providers: <https://raw.githubusercontent.com/continuedev/continue/main/docs/customize/deep-dives/custom-providers.mdx>
- C9 `@Codebase` deprecated: <https://raw.githubusercontent.com/continuedev/continue/main/docs/reference/deprecated-codebase.mdx>

**Aider** (`Aider-AI/aider`)

- A1 Commands: <https://raw.githubusercontent.com/Aider-AI/aider/main/aider/website/docs/usage/commands.md>
- A2 Watch files: <https://raw.githubusercontent.com/Aider-AI/aider/main/aider/website/docs/usage/watch.md>
- A3 Git integration: <https://raw.githubusercontent.com/Aider-AI/aider/main/aider/website/docs/git.md>
- A4 Conventions: <https://raw.githubusercontent.com/Aider-AI/aider/main/aider/website/docs/usage/conventions.md>
- A5 Options: <https://raw.githubusercontent.com/Aider-AI/aider/main/aider/website/docs/config/options.md>
- A6 Repository map: <https://raw.githubusercontent.com/Aider-AI/aider/main/aider/website/docs/repomap.md>

**Cline** (`cline/cline`)

- L1 Adding context: <https://raw.githubusercontent.com/cline/cline/main/docs/core-workflows/working-with-files.mdx>
- L2 Commands: <https://raw.githubusercontent.com/cline/cline/main/docs/core-workflows/using-commands.mdx>
- L3 IDE walkthrough: <https://raw.githubusercontent.com/cline/cline/main/docs/usage/ide.mdx>
- L4 Checkpoints: <https://raw.githubusercontent.com/cline/cline/main/docs/core-workflows/checkpoints.mdx>
- L5 Skills: <https://raw.githubusercontent.com/cline/cline/main/docs/customization/skills.mdx>
- L6 Rules: <https://raw.githubusercontent.com/cline/cline/main/docs/customization/cline-rules.mdx>
- L7 Deprecations: <https://raw.githubusercontent.com/cline/cline/main/docs/resources/deprecations.mdx>
- L8 Memory Bank: <https://raw.githubusercontent.com/cline/cline/main/docs/best-practices/memory-bank.mdx>

**Copilot** (`microsoft/vscode-docs`, `github/docs`)

- G1 Smart actions: <https://raw.githubusercontent.com/microsoft/vscode-docs/main/docs/editing/copilot-smart-actions.md>
- G2 Inline chat: <https://raw.githubusercontent.com/microsoft/vscode-docs/main/docs/chat/inline-chat.md>
- G3 Prompt files: <https://raw.githubusercontent.com/microsoft/vscode-docs/main/docs/agent-customization/prompt-files.md>
- G4 Cheat sheet: <https://raw.githubusercontent.com/microsoft/vscode-docs/main/docs/agents/reference/ai-features-cheat-sheet.md>
- G5 Review edits: <https://raw.githubusercontent.com/microsoft/vscode-docs/main/docs/agents/run/review-code-edits.md>
- G6 Instructions reference: <https://raw.githubusercontent.com/microsoft/vscode-docs/main/docs/agents/reference/custom-instructions-reference.md>
- G7 Custom instructions: <https://raw.githubusercontent.com/microsoft/vscode-docs/main/docs/agent-customization/custom-instructions.md>
- G8 Context concepts: <https://raw.githubusercontent.com/microsoft/vscode-docs/main/docs/agents/concepts/context.md>
- G9 Add context: <https://raw.githubusercontent.com/microsoft/vscode-docs/main/docs/chat/copilot-chat-context.md>
- G10 Workspace context: <https://raw.githubusercontent.com/microsoft/vscode-docs/main/docs/agents/reference/workspace-context.md>
- G11 Content exclusion: <https://raw.githubusercontent.com/github/docs/main/content/copilot/how-tos/configure-content-exclusion/exclude-content-from-copilot.md>
- G12 Copilot Memory: <https://raw.githubusercontent.com/github/docs/main/content/copilot/concepts/prompting-and-context/copilot-memory.md>
- G13 Manage memory: <https://raw.githubusercontent.com/github/docs/main/content/copilot/how-tos/use-copilot-agents/copilot-memory/manage-for-yourself.md>
- G14 Memory in VS Code: <https://raw.githubusercontent.com/microsoft/vscode-docs/main/docs/agents/run/memory.md>

### 6.2 Taken from the existing documents, not re-read

- **Cursor:** S35 Agent Skills <https://cursor.com/docs/skills>, S36 Rules <https://cursor.com/docs/context/rules>.
- S34 Codex `AGENTS.md` <https://learn.chatgpt.com/codex/agent-configuration/agents-md>; S45 Copilot Memory
  <https://docs.github.com/en/copilot/concepts/agents/copilot-memory>; S49 GitHub custom instructions support, see
  "Sources" in [agent-knowledge-and-mcp-tools.md](agent-knowledge-and-mcp-tools.md).

### 6.3 What was not checked

- **Cursor:** every † statement. Open above all: the current commands folder, the index, the ignore files, and whether
  "Memories" still exists and how the user manages it. Re-read <https://cursor.com/docs> before citing the Cursor rows.
- No tool was installed or run. Menu labels come from documentation or source code; JetBrains variants were not compared.
- The documentation on `main` can describe features that are newer than the released version.
- The recommendations are judgement, not the result of a user test. They do not depend on a † statement.
