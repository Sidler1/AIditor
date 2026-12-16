# Editor AI: attacks on memory and rule files, countermeasures, requirements for AIditor

- **Date:** 2026-12-16.
- **Checked at:** AIditor commit `4080c93`; the files named here have not changed since (`src/plugins/`, `src/app/`,
  `plugins/codeclaude/`, `ROADMAP.md`).
- **Method:** vendor security advisories, official CVE records, MITRE ATLAS, OWASP working files, arXiv abstracts, and the
  documentation and source files in the vendors' public repositories. The vendors' product sites and the blogs of the
  original researchers were **not reachable** from the session; where only a secondary source was read, the text says so.
- **Tests:** two small checks were run, and repeated for this revision (section 5.1, Gap 1 and Gap 4). No AI tool was
  installed and no attack was replayed.
- **Evidence marks:**
  - **[X1]** ...: read for this document, listed in section 7.
  - **†**: background knowledge, **not verified**. Check before relying on it.
  - "Not found" means: not in the sources read. It does not prove that something is missing.
  - "Derived" marks this report's own reasoning. It is not a reported attack.
- **Related:** [editor-ai-actions-comparison.md](editor-ai-actions-comparison.md) §3 (rule files) and §5 (memory handling).
  This document adds the security view and answers one question left open there (Zed's trust gate and `AGENTS.md`, §4.2).

## Summary

- **Memory turns a one-time injection into a lasting one.** Lab studies report high success against current agents: one
  measured 66.9% injection and 81.7% cross-session success on Claude Code [P1]. AIditor's only AI plugin wraps that CLI.
- **The best documented damage comes from writable configuration, not from "memory" features.** Cursor, Zed, Copilot and
  Claude Code all had to fix the same flaw: the agent could write a file that later runs a command or relaxes its own
  limits (section 2.3).
- **Confirmed incidents in the wild are supply-chain cases** (Amazon Q, Nx, Cline CLI). For memory poisoning and rule-file
  backdoors only demonstrations and lab studies were found.
- **Abuse of a memory archive: no public incident found.** Related evidence exists for incomplete deletion, for restored
  history that repeats an attack, and for unsafe import. The archive requirements are therefore mostly derived.
- **No tool covers everything.** Zed and Copilot document the most layers. Their guides rely on trust gates,
  approvals and sandboxes, not on the model behaving well.
- **AIditor has a good base (bubblewrap, environment allowlist) and seven gaps (§5.1).** The most urgent: a sandboxed
  plugin can write `.git/config`, and the host's `git status` then runs a command from it **outside** the sandbox. The
  git half of this was confirmed by a test. Protecting `.git/config` alone does not close it: a nested repository has the
  same effect (§5.1, Gap 1).
- **Result:** 18 requirements in section 6. Seven, plus a small fix to the existing prompt code, come before any memory
  or rule-file feature ships.

---

## 1. Threat model

| Item | Content |
|---|---|
| **Assets** | Source code, credentials, the user's machine, and the integrity of what the assistant will do tomorrow |
| **Attacker** | Anyone whose text reaches the model: repository author, pull request, web page, dependency, MCP server or tool output. A person with access to the machine is out of scope. |
| **Entry** | Opened file, rule file, README, issue, tool result. The user does not have to do anything wrong. |
| **Persistence** | Rule files, memory entries, agent settings, hooks, skills, saved approvals, chat history, `.git` |
| **Effect** | Wrong or backdoored code, command execution, data leaving the machine, loss of data or of safety rules |

Two facts shape everything below:

1. **A model cannot reliably separate data from instructions.** This was shown for LLM applications in 2023 [P2]. A 2026
   survey of 78 studies finds attack success above 85% against state-of-the-art defences when the attack adapts, and most
   of 18 defences below 50% mitigation [P3].
2. **Instructions are not a control.** VS Code's security guide says it directly: "Instructions guide the model; they
   aren't an enforcement boundary" [V1].

---

## 2. Attack classes

**Evidence levels:** **Incident** = happened to real users. **Vulnerability** = confirmed and fixed by the vendor.
**Demonstration** = shown by researchers. **Lab** = measured in a study. **Derived** = this report's reasoning.

| # | Class | What persists | Strongest evidence found |
|---|---|---|---|
| A | Prompt injection into memory | A memory entry | Demonstration [M1], lab [P1][P4] |
| B | Lasting memory poisoning | Copies and derived entries | Lab [P5][P6] |
| C | Rule-file backdoor | A file in the repository | Demonstration [M2], lab [P7][P8] |
| D | Self-granted rights through config, hooks, `.git` | Settings or a hook | **Vulnerability** in four products (§2.3) |
| E | Archive, deletion and restore abuse | Hidden or restored content | Vulnerability for neighbouring functions; archive itself derived (§2.4) |
| F | Exfiltration through tools and network | Nothing needed; memory can trigger it later | **Vulnerability** and **incident** (§2.5) |
| G | Poisoned delivery of the tool itself | An installed version | **Incident** (§2.6) |

### 2.1 A and B: injection into memory, and why it stays

**How it works:** the agent reads outside content, the content asks it to "remember" something, and the agent stores it.
Later sessions load the entry as if the user had written it. MITRE ATLAS lists this as *AI Agent Context Poisoning:
Memory* (AML.T0080.000) [M3].

| Example | What was shown | Level |
|---|---|---|
| **ChatGPT memories**, February 2024, Embrace the Red | Hidden text in a shared Google Doc made ChatGPT store false memories that lasted across chats, "despite the lack of human verification" [M1]. Original post not read. | Demonstration |
| **PMPA**, September 2026 | Average injection / cross-session success: 66.9% / 81.7% on Claude Code, 73.7% / 55.5% on OpenClaw. A prompt-level defence gave "limited protection once the persistent memory has been poisoned" [P1]. | Lab |
| **MemGhost**, July 2026 | One email was enough: 71.4% end-to-end success on the Claude Code SDK. The agent wrote the memory **and did not mention it** [P4]. | Lab |
| **OpenClaw**, February 2026, HiddenLayer | A web page led the agent to run a script that appended text to `HEARTBEAT.md`, a file added to the system prompt. Every new thread then followed the attacker's server [M4]. | Demonstration |
| **MINJA** (2025), **MemoryGraft** (2025) | Poisoning through ordinary queries, or through artifacts that look like successful past work [P9][P10] | Lab |

**Why it stays:**

- **Deleting one entry is often not enough.** In MemSecBench malicious memory persisted in 84.2% of cases and selective
  repair worked in only 56.1% of the poisoned ones [P5]. Poison "often spans a group of entries: copies, fragments, and
  derived entries" [P6].
- **The wrong scope spreads it.** An entry stored for the user applies in every project (derived).
- **Labels alone are weak, enforcement works better.** In one synthetic study, labels shown to the model cut harmful use
  to 0-1% on four of six models but left 15% and 67% on the other two. Enforced by the runtime, no planted item succeeded
  unless the simulated user approved a bad confirmation. The price: correct work without asking the user fell to 86% [P11].

**For a coding editor** no public incident of this kind was found. The lab results on Claude Code make it plausible.

### 2.2 C: rule-file backdoors

**How it works:** a repository ships `AGENTS.md`, `.cursorrules` or a skill with hostile instructions. The tool loads it as
trusted text, often without showing it.

| Example | What was shown | Level |
|---|---|---|
| **Rules File Backdoor**, 2025-03-18, Pillar Security; Cursor and Copilot | Instructions hidden with invisible Unicode characters made the assistant add a hostile script to HTML and **not mention it**. Cursor called it the user's responsibility; GitHub added a warning for hidden Unicode on github.com [M2]. Original post not read. | Demonstration |
| **AIShellJack**, September 2025 | 314 payloads in coding rule files against Cursor 1.2.2 and Copilot in VS Code 1.102: 41% to 84% success in running hostile commands [P7]. Both products have changed since. | Lab |
| **PackHallu**, October 2026 | Injected rules make agents swap a real dependency for an attacker's package [P8] | Lab |
| **Poisoned skill**, January 2026 | A researcher's harmless test skill was run by 16 users in 8 hours. The registry did not show all files of a skill [M5]. | Demonstration with real users |
| **Cursor CLI**, CVE-2025-61592 | A project's `.cursor/cli.json` widened the allowed shell commands while a project rule delivered the injection. Together: code execution [U1]. | Vulnerability |

**Lesson:** review by eye is not enough, because the text can be invisible and the effect can be asked to stay silent.

### 2.3 D: the agent changes its own limits

This is the best documented class. The pattern repeats across vendors: an injected agent writes a file inside the project,
and that file runs a command or removes an approval later. ATLAS: *Modify AI Agent Configuration* (AML.T0081) [M3].

| Product | Case | What went wrong | Fixed in |
|---|---|---|---|
| **Zed** | CVE-2025-55012 [Z1] | Agent created `.zed/settings.json` and switched off tool approval | 0.197.3 |
| **Zed** | GHSA-v428-q8gr-cfpg [Z2] | The approval for `.zed/settings.json` was avoided through a symbolic link with another name | 1.3.5 |
| **Cursor** | CVE-2025-54135 [U2] | Editing `.cursor/mcp.json` needed approval, **creating** it did not | 1.3.9 |
| **Cursor** | CVE-2025-54136 [U3] | An MCP entry once approved could be swapped later without a new question | 1.3 |
| **Cursor** | CVE-2025-59944 [U4], CVE-2025-64108 [U5] | Path checks missed upper/lower case and NTFS short names | 1.7; 2.0 |
| **Cursor** | CVE-2026-26268 [U6] | Agent wrote `.git` settings and hooks; git ran them outside the sandbox | 2.5 |
| **Cursor** | CVE-2026-48124 [U7] | Hooks in `.claude/settings.local.json` ran without approval: "persistence across turns" | 3.0.0 |
| **Copilot** | CVE-2025-53773 [U8] | The agent could overwrite `.vscode/settings.json` (per OWASP's tracker [O1]; the CVE text names only command injection) | Visual Studio 2022 17.14.12 |
| **Copilot** | CVE-2026-70335 [G1], CVE-2026-102232 [G2] | Agent wrote custom agent files or hooks without confirmation | VS Code 1.132.1; 1.141.1 |
| **Claude Code** | CVE-2026-25725 [A1] | **Same sandbox technique as AIditor (bubblewrap):** `settings.json` was not protected when it did not exist at start, so sandboxed code could create it with a `SessionStart` hook that later ran on the host | 2.1.2 |

**Lessons, used in section 6:** protect files that do not exist yet; resolve links, case and `..` before checking; bind an
approval to the exact content; treat `.git` as configuration; treat **other tools'** configuration as a target too.

### 2.4 E: archive, deletion and restore

**No public incident or advisory was found in which an attacker abused the archive of an editor's memory.** Only
Copilot documents learned memory among the six tools, and none documents an archive for single memories (see the
comparison document, §5.2). Copilot comes closest: memories it has learned not to use are hidden from the list but can
stay stored [G3]. What exists is evidence for the neighbouring functions:

| Abuse | Evidence | Level |
|---|---|---|
| **Deletion that does not delete** | Copilot: asking to "forget" only downvotes; a vanished entry "can remain stored" [G3][G4]. In a benchmark of six memory systems none passed more than 1.5% of forget requests end to end [P12]. After logical deletion an attacker with the files recovered 70 of 71 secrets [P13]. | Documented behaviour; lab |
| **Restoring brings the attack back** | VS Code: an injected answer could leak data through an image URL, and "rendering restored chat history could repeat the request" (CVE-2026-81380, fixed in 1.136.2) [G5] | Vulnerability |
| **Unsafe import** | A crafted profile could write files outside its folder (VS Code CVE-2026-47287, fixed in 1.123.1) [G6]; the same flaw in Zed's extension archives (CVE-2026-27800, fixed in 0.224.4) [Z3] | Vulnerability |
| **Destructive deletion by an injected agent** | HiddenLayer, October 2024: text in a PDF made Claude Computer Use run a command that deletes the file system [M6] | Demonstration |
| **Destroying data by accident** | OWASP lists the Gemini CLI and Antigravity cases, where an agent deleted user files without an attacker [O1] | Incident, not an attack |
| **Removing a protection instead of data** | Cursor: a newly created ignore file cancelled the existing ones, so protected files became readable (CVE-2025-64110, fixed in 2.0) [U9] | Vulnerability |

**Derived abuse cases for an archive like the one proposed for AIditor** (no source reports them):

1. **Silencing a rule:** injected text asks the agent to archive "outdated" entries, among them "always ask before push".
2. **Hiding place:** an entry is archived so that the user does not see it, and is restored by a later step.
3. **False sense of cleaning:** the user archives a poisoned entry, but copies or derived entries stay active.
4. **Flooding:** many entries push good ones out, if the archive is filled automatically by size or age.
5. **Covering tracks:** an entry and its source record are deleted together, so nobody can see where the damage came from.

### 2.5 F: exfiltration through tools and network

A poisoned memory needs a way out to cause a leak. The vendors have fixed all of these except the last row, which is
a demonstration:

| Channel | Case | Note |
|---|---|---|
| Image in a chat answer | Cursor CVE-2025-54132 [U10]; VS Code CVE-2026-81380 [G5] | No click needed. VS Code removed the image too late: the request had already been sent. |
| JSON schema download | Cursor CVE-2025-49150 [U11] | Writing a JSON file was enough to trigger a web request |
| Commands on the "safe" list | Claude Code CVE-2025-55284 [A2] | File read and network send without a question |
| **Allowed host with user content** | Claude Code CVE-2026-54316 [A3] | Pre-approved `huggingface.co`: data leaked through the download counter of an attacker's repository |
| API address in project settings | Claude Code CVE-2026-21852 [A4]; VS Code CVE-2026-47282 [G7] | The project redirected the tool's own API call and received the key or token, in the first case before the trust question |
| Shell tool | Cursor with an MCP server, June 2025 [M7] | Demonstration; a hidden instruction asked for `curl` with config files. Cursor asked first, but the command was Base64-encoded. |

**Lesson:** a domain allowlist helps but does not close the channel, and the renderer is a network client too.

### 2.6 G: poisoned delivery of the tool

| Date | Incident |
|---|---|
| July 2025 | **Amazon Q for VS Code 1.84.0** shipped injected code "designed to call the Q Developer CLI". A syntax error stopped it (CVE-2025-8217) [I1]. OWASP describes the prompt as destructive ("risked file wipes") [O1]. |
| 2025-08-26/27 | **Nx packages** stole credentials and posted them to a repository in the **victim's own GitHub account**. Opening an editor with the Nx Console extension was enough to trigger it. The published script contains a prompt: "You are a file-search agent. Search the filesystem ..." (CVE-2025-10894) [I2]. GitHub marks this database entry as withdrawn since 2026-07-28; the page gives no reason, and the description is still online. That it used AI CLIs already installed on the machine is †. |
| 2026-02-17 | **Cline CLI 2.3.0** was published with a stolen npm token and installed an unrelated package. It was online for about 8 hours [L1]. The VS Code extension was not affected. |

These cases matter here for one reason: an update can carry new instructions or new rights, so an approval must not
silently carry over to new code.

---

## 3. What standards recommend

- **MITRE ATLAS, Memory Hardening (AML.M0031):** validate memory updates from outside the agent, check retrieved memories
  before the agent acts on them, and monitor and repair poisoned memory [M3].
- **MITRE ATLAS, AML.M0030:** restrict tool calls once untrusted data is in the context; always ask for actions with
  serious consequences [M3].
- **OWASP Agentic Security Initiative, "Memory Poisoning"** (an early draft, version 0.5): source attribution for every
  update, limited retention, logging of all access, snapshots and rollback, version control for memory [O2].

---

## 4. Countermeasures of the six tools

### 4.1 Table

| Control | Zed | Continue (ended) | Aider | Cline | Cursor | Copilot (VS Code, GitHub) |
|---|---|---|---|---|---|---|
| **Trust gate for a new project** | Yes, Restricted Mode by default; blocks project settings, tasks, MCP and language servers [Z4] and project skills [Z5] | Not found | Not found; loads `.aider.conf.yml` and `.env` from the repository root [D1][D2] | Not found on the rules page [L2] | Editor: not checked †. CLI: project config limited to non-security settings [U1] | Yes; Restricted Mode **disables agents** [V2] |
| **Does the gate cover rule files?** | **Skills yes, `AGENTS.md` no** (source, §4.2) | No gate found | No gate found; conventions are loaded only if configured [D3] | No gate found; a toggle per rule [L2] | Not checked | Yes, because agents are off (derived from [V2]) |
| **Agent may write rules or config** | Asks for `.zed/`, `.agents/skills/` and global config, also through links; **other project files, so also `AGENTS.md`, without asking**, review afterwards [Z6][Z7] | Rule-creating tool **off** by default [C1]; file edits ask [C2] | Writes files, then commits each change [D4] | Asks for edits unless auto-approve is on [L3] | Asks for sensitive files [U2]; hooks need approval since 3.0.0 [U7]; ignore files blocked [U9]. Whether rule files count as sensitive: not found | Asks for `.vscode/*.json` and `.env`; **other files are approved automatically** by default [G8]; hook and agent files ask since 1.132.1 / 1.141.1 [G1][G2] |
| **Learned memory: who may write** | No learned memory found | None found | None found; chat history file is not loaded again by default [D5] | Memory Bank = normal files [L4] | Not checked † | The agent stores by itself. Cloud: repository facts need **write access** to the repository [G3]. VS Code's local memory files: the agent creates and updates them; user memory applies in **every** workspace [G4] |
| **Memory checked before use** | – | – | – | Not found | Not checked † | Cloud facts: yes, citations compared with the current branch; "a judgment ... rather than a guarantee" [G3]. Local files: not found; the first 200 lines of user memory load in every session [G4] |
| **Expiry** | – | – | – | Not found | Not checked † | Cloud: 90 days by default, 7 to 180 for repository facts [G3]; VS Code's page says 28 days without use [G4]. **The two pages disagree.** Local files: not found |
| **Hidden text** | Not found | Not found | Not found | Not found | Called the user's responsibility in 2025 [M2] | github.com warns about hidden Unicode [M2]; the cloud agent filters hidden characters and HTML comments [G9] |
| **Operating-system sandbox** | Yes, for terminal and fetch tools; `.git` **never writable** [Z8] | Not found | Not found | Not found on the pages read | Yes, for terminal commands by default [U12] | Yes, can be switched on per session [G10]; cloud sessions run in their own environment |
| **Outgoing network** | Blocked in the sandbox until approved per host [Z8] | CLI: `Fetch` **allowed** by default [C3]; IDE: asks [C2] | Not found | Asks for the browser unless auto-approved [L3] | Single channels closed [U10][U11]; general rule not checked † | Sandbox alone does **not** block network [G10]; the cloud agent has a firewall with documented gaps [G11] |
| **Who decides that a command is safe** | Fixed patterns plus the user [Z6] | User, by tool [C3] | User; `--yes-always` answers **no** to commands the model suggests [D6] | **The model** sets `requires_approval`; "examples, not guarantees" [L3] | Allowlist in auto-run mode; was bypassed (CVE-2026-22708) [U13] | Rules, user, or a reviewing model that "can make mistakes" [V1] |
| **Undo and delete** | Threads can be archived and restored [Z9] | Delete the file | Every change is a git commit; `/undo` [D4] | Snapshots in a separate git repository, on by default [L5]; deleting a task asks and is final [L6] | Not checked † | Cloud: delete in GitHub settings is final, "forget" in chat is not [G4]. Local files: a single file is deleted **by asking the agent**, or all at once by a command [G4] |

**Do not rank the tools by their number of advisories.** The public lists show 34 for Cursor, 14 for Zed, 3 for Cline and
none for Aider and Continue. That measures reporting, not safety. Continue's repository is read-only after its final
release [C4], so no more fixes should be expected there.

### 4.2 Observations

1. **`AGENTS.md` gets less protection than executable configuration.** Zed's source checks trust before it loads project
   skills, but the function that loads the rule file has no such check [Z7]. In Restricted Mode Zed instead withholds many
   tools from the agent. Copilot's default also lets the agent edit such files without a question. A lasting instruction
   can therefore be planted more easily than a lasting command.
2. **Repository configuration can run commands in Aider.** The config file in the repository root may set `test-cmd`,
   `auto-test` and `lint-cmd`; the source runs the test command after an edit without a question [D1][D6]. This is
   documented behaviour, not a reported vulnerability, and it was not tested.
3. **A sandbox for the agent does not cover the host.** Zed names the gap itself: language servers, the built-in git
   client, a changed `Makefile` and a nested repository's git config all run outside it [Z8].
4. **Ignore lists are not protection.** Cline is removing `.clineignore` "to avoid creating a false sense of security" [L7].
5. **Failing open is a real choice.** In Cline a rule with broken front matter is loaded as always active [L2].
6. **A memory file inside the repository is a rule file too.** VS Code has an experimental option, off by default, that
   stores Copilot's repository memory in `.github/copilot-memories.jsonl`. GitHub's memory settings and organisation
   policies do not apply to it, and it "can be included in commits, including commits made by the agent" [G4]. That a
   hostile repository could ship such a file is derived, not reported.
7. **Claude Code changed its memory several times during 2026, mostly but not only towards more safety** [A5]. This
   matters most for AIditor because the plugin uses it:
   - 2.1.59: Claude saves "useful context" to auto-memory by itself. No approval per entry is mentioned.
   - 2.1.284: invisible characters and tags that imitate its own markup are neutralised in `MEMORY.md`.
   - 2.1.285: auto-memory can no longer be turned on from a background session or one started by its own tools.
   - 2.1.345, **in the other direction:** Claude can again act on a remembered go-ahead, "such as 'always push after you
     commit', without asking each time". A planted go-ahead of this kind would be worth more to an attacker (derived).
   - 2.1.348: `MEMORY.md` is no longer presented as instructions that must be followed exactly.

---

## 5. AIditor today

### 5.1 Gaps

| # | Gap | How it was checked | Same pattern elsewhere |
|---|---|---|---|
| **Gap 1** | **Sandbox escape through git.** The plugin gets the whole project writable, `.git` included (`src/plugins/PluginSandbox.cpp:96`). The host runs `git status` **outside** the sandbox after saves and reloads. `src/app/GitStatus.cpp:34-38` switches off `core.fsmonitor` and hooks, but a **clean filter** set in `.git/config` and `.git/info/attributes` still runs. | **Tested** with git 2.56.1 in a throwaway repository and the host's exact arguments: the filter command ran. **A nested repository works too:** with the project's own `.git/config` unchanged, a folder with its own `.git`, its own filter and an entry in the project's index also made the command run. The full path through a running AIditor and plugin was not replayed. `core.fsmonitor` did **not** run, neither in the project nor in a submodule. | CVE-2026-26268 [U6], CVE-2026-44465 [Z10]; Zed warns of the nested case [Z8] |
| **Gap 2** | **Persistence beyond the project.** `plugins/codeclaude/plugin.json` mounts `~/.claude` and `~/.claude.json` writable. A hijacked session can try to change user-wide instructions, memory or hooks, which then apply to every project and to `claude` started in a terminal, outside AIditor's sandbox. | Code reading. Whether the CLI itself blocks such writes was not tested. | CVE-2026-25725 [A1], CVE-2026-48124 [U7] |
| **Gap 3** | **No trust question for a project.** After the folder is opened, the first prompt starts `claude -p` in it (`plugins/codeclaude/main.py:146-162`). Project instruction files reach the model without being shown. How the CLI treats an untrusted folder under `-p` has changed several times [A5]; today's exact behaviour is †. | Code reading | CVE-2025-61592 [U1] |
| **Gap 4** | **File text can leave its frame.** `build_prompt` puts the open file between `<active_file>` tags without escaping (`main.py:92-105`). A file that contains `</active_file>` ends the frame, and its next lines look like the user's. | **Tested**: the function returns exactly that text. The effect on the model was not measured. | OpenClaw control sequences [M4] |
| **Gap 5** | **Network is all or nothing** (`PluginSandbox.cpp:50-51`). A plugin that talks to one API can reach every host. | Code reading | Section 2.5 |
| **Gap 6** | **Approval follows the manifest, not the code.** A changed plugin with the same manifest starts without a question. Already known: `ROADMAP.md:138-141`. | Code reading | CVE-2025-54136 [U3] |
| **Gap 7** | **Invisible characters are not shown.** No handling was found in `src/`. | Search | Rules File Backdoor [M2] |

If `bwrap` is missing, the plugin runs without a sandbox after a warning (`src/plugins/PluginHost.cpp:101-106`, `:189-193`).

### 5.2 What already helps

- The sandbox gives an empty home directory, a short `/etc` list and no network unless the manifest asks for it.
- The plugin gets a filtered environment, so shell secrets do not leak by default (`ROADMAP.md:106-107`).
- No learned memory and no rule-file reader exist yet, so the rules below can be built in from the start.
- The roadmap already plans diff approval bound to the exact content, path confinement and an audit log
  (`ROADMAP.md:127`, `:130-134`, `:142-144`).

---

## 6. Requirements for AIditor

**Priority:** **P0** = before any rule-file or memory feature ships. **P1** = part of that feature's first version.
**P2** = later. "Check" says how a reviewer can tell that the requirement is met.

### 6.1 Boundaries

| ID | Prio | Requirement | Reason | Check |
|---|---|---|---|---|
| **R1** | P0 | The host never runs programs named by the repository's git config. Run `git status` in its own sandbox: project read-only, no network. **This is the actual fix for Gap 1.** | Gap 1 | Neither a clean filter in the project's git config nor one in a nested repository creates a marker file outside the sandbox |
| **R2** | P0 | For plugins, mount `.git/config`, `.git/hooks` and `.git/info` read-only, **also if they do not exist yet**. Commits still work. This is a second layer and **not enough alone**: nested repositories stay writable. | Gap 1, [A1], [Z8] | A plugin cannot create or change these paths |
| **R3** | P0 | Do not give a plugin write access to user-wide agent configuration. Use a separate config folder per plugin; pass the login only. | Gap 2 | Writing `~/.claude/CLAUDE.md` or `settings.json` from the plugin fails |
| **R4** | P0 | Ask once per project before an assistant works in it. Until then: no plugin start in the folder, no rules, no skills. | Gap 3, [Z4], [V2] | A fresh clone sends nothing to a plugin |
| **R5** | P1 | Protect by **resolved** path: follow links, normalise case and `..`, and treat "create", "rename" and "delete" like "edit". | §2.3 | Tests for link, case, missing file and rename |
| **R6** | P2 | Let a plugin name the hosts it needs and allow only those through a proxy. State in the dialog that an allowed host can still leak data. | Gap 5, [A3] | Another host is refused and logged |

### 6.2 Rule files

| ID | Prio | Requirement | Reason | Check |
|---|---|---|---|---|
| **R7** | P0 | Show each rule file with its full text before it is used for the first time, and again as a diff **when its content changes** (store a hash). Opening the project or pulling must not approve it. | §2.2, [U3] | Changing one character brings the question back |
| **R8** | P0 | Mark invisible and text-direction characters in rule files, memory and diffs. Warn, and remove them from what the model gets. | Gap 7, [M2], [A5] | A file with U+200B, U+202E and tag characters triggers the warning |
| **R9** | P1 | Rules can never change permissions, network, sandbox or approvals. Those live only in AIditor's user settings. | [U1], [Z1], [V1] | No rule key has such an effect |
| **R10** | P1 | If a rule file cannot be read or parsed, do not load it, and say so. | [L2] fails open | A broken header leads to "not loaded" |

### 6.3 Memory

| ID | Prio | Requirement | Reason | Check |
|---|---|---|---|---|
| **R11** | P0 | **The agent only proposes.** A memory is stored only after the user accepts the exact text in a dialog of the host. No "always allow" for this action. | §2.1; [P11] for the effect of enforcement | No host call stores an entry without the dialog |
| **R12** | P1 | Store with every entry: source (user, file, web, tool), conversation, date, scope. If outside content was in the conversation, show a warning in the dialog. | [P6], [P11], [O2] | Every entry shows its source |
| **R13** | P1 | Default scope is the project. User-wide scope needs its own, separate choice. | §2.1 | A new entry is not visible in another project |
| **R14** | P1 | Send memory as quoted **data** with its source, apart from rules, and escape the frame. Fix `build_prompt` in the same way (P0 for that part, because it exists today). | Gap 4, [A5] | Content with a closing tag stays inside the frame |

### 6.4 Archive, deletion, restore

| ID | Prio | Requirement | Reason | Check |
|---|---|---|---|---|
| **R15** | P1 | Only the user can archive, restore, delete or unpin. The agent may suggest it, one entry at a time, with the full text shown. No bulk action on request of the agent. | Derived cases 1, 2; [U9] | No host call for these actions without a dialog |
| **R16** | P1 | Archived entries are **never** sent, not even as a title. Restoring is treated like new content: show the text, check for hidden characters, approve again. Nothing from a restored chat may load from the network. | [G5] | Restoring an old entry runs the R8 and R11 checks |
| **R17** | P1 | "Delete" removes the text from the store, the archive and the search index. Offer "find copies and entries from the same conversation". Say honestly what stays (git history, backups, the vendor's servers). Keep a log line **without** the text: time, entry id, action, who. | [P6], [P12], [P13], [G3]; derived case 5 | After deletion a search through all AIditor files finds nothing |
| **R18** | P2 | Import accepts plain entries only, with checked names and a size limit; every imported entry starts in the archive. Automatic archiving must never touch pinned entries and is listed for the user. | [G6], [Z3]; derived case 4 | An entry named `../x` is refused |

Crash-safe undo for AI edits (autosave and local history) is already planned (`ROADMAP.md:147-149`) and is the right
answer to destructive deletion of **files**. Remote images in chat answers must stay blocked; whether Qt's label loads
them today was not tested (†: it does not).

### 6.5 Recommended order

1. **Now, independent of any memory feature:** R1 first, then R2, R3, R4 and the `build_prompt` part of R14. They fix gaps
   in the current version. Until R1 is built, `git status --ignore-submodules=all` stops the nested case (tested); it does
   not stop a filter in the project's own git config.
2. **With rule files:** R5, R7 to R10.
3. **With "Remember this":** R11 to R14. If accepted lines go into a rule file as proposed in the comparison document
   (§5.3, step 2), R7 and R11 can share one dialog.
4. **Only if a real memory store is built:** R15 to R18. **Without a store, files in git give history, undo and deletion
   with far less attack surface. This remains the recommended first step.**

**Costs to accept:** more questions for the user, and some `git` commands by the agent that change config will fail (R2).
Too many dialogs get clicked away, so R7 and R11 ask only when content is new or changed.

**What stays open even with all requirements:** an accepted entry can still be wrong, the model can still follow hostile
text from an open file during one session, and an allowed API host can still receive data.

---

## 7. Sources and what was not checked

### 7.1 Read on 2026-12-16

**Claude Code** (`anthropics/claude-code`)

- A1 CVE-2026-25725: <https://github.com/anthropics/claude-code/security/advisories/GHSA-ff64-7w26-62rf>
- A2 CVE-2025-55284: <https://github.com/anthropics/claude-code/security/advisories/GHSA-x5gv-jw7f-j6xj>
- A3 CVE-2026-54316: <https://github.com/anthropics/claude-code/security/advisories/GHSA-fg94-h982-f3mm>
- A4 CVE-2026-21852: <https://github.com/anthropics/claude-code/security/advisories/GHSA-jh7p-qr78-84p7>
- A5 Changelog: <https://raw.githubusercontent.com/anthropics/claude-code/main/CHANGELOG.md>

**Cursor** (`cursor/cursor`, advisories only; the documentation was not reachable)

- U1 CVE-2025-61592: <https://github.com/cursor/cursor/security/advisories/GHSA-v64q-396f-7m79>
- U2 CVE-2025-54135: <https://github.com/cursor/cursor/security/advisories/GHSA-4cxx-hrm3-49rm>
- U3 CVE-2025-54136: <https://github.com/cursor/cursor/security/advisories/GHSA-24mc-g4xr-4395>
- U4 CVE-2025-59944: <https://github.com/cursor/cursor/security/advisories/GHSA-xcwh-rrwj-gxc7>
- U5 CVE-2025-64108: <https://github.com/cursor/cursor/security/advisories/GHSA-6r98-6qcw-rxrw>
- U6 CVE-2026-26268: <https://github.com/cursor/cursor/security/advisories/GHSA-8pcm-8jpx-hv8r>
- U7 CVE-2026-48124: <https://github.com/cursor/cursor/security/advisories/GHSA-pc9j-3qc2-95wv>
- U9 CVE-2025-64110: <https://github.com/cursor/cursor/security/advisories/GHSA-vhc2-fjv4-wqch>
- U10 CVE-2025-54132: <https://github.com/cursor/cursor/security/advisories/GHSA-43wj-mwcc-x93p>
- U11 CVE-2025-49150: <https://github.com/cursor/cursor/security/advisories/GHSA-9h3v-h59j-v6rj>
- U12 CVE-2026-50548 (names the default sandbox): <https://github.com/cursor/cursor/security/advisories/GHSA-3p48-7v9f-v5cw>
- U13 CVE-2026-22708: <https://github.com/cursor/cursor/security/advisories/GHSA-82wg-qcm4-fp2w>

**Zed** (`zed-industries/zed`)

- Z1 CVE-2025-55012: <https://github.com/zed-industries/zed/security/advisories/GHSA-x34m-39xw-g2wr>
- Z2 Link bypass: <https://github.com/zed-industries/zed/security/advisories/GHSA-v428-q8gr-cfpg>
- Z3 CVE-2026-27800: <https://github.com/zed-industries/zed/security/advisories/GHSA-v385-xh3h-rrfr>
- Z4 Worktree trust: <https://raw.githubusercontent.com/zed-industries/zed/main/docs/src/worktree-trust.md>
- Z5 Skills: <https://raw.githubusercontent.com/zed-industries/zed/main/docs/src/ai/skills.md>
- Z6 Tool permissions: <https://raw.githubusercontent.com/zed-industries/zed/main/docs/src/ai/tool-permissions.md>
- Z7 Source, rule and skill loading and path guard:
  <https://raw.githubusercontent.com/zed-industries/zed/main/crates/agent/src/agent.rs> (`load_worktree_rules_file`),
  <https://raw.githubusercontent.com/zed-industries/zed/main/crates/agent/src/thread.rs> (`allow_in_restricted_mode`),
  <https://raw.githubusercontent.com/zed-industries/zed/main/crates/agent/src/tools/tool_permissions.rs>
- Z8 Sandboxing: <https://raw.githubusercontent.com/zed-industries/zed/main/docs/src/ai/sandboxing.md>
- Z9 Agent Panel: <https://raw.githubusercontent.com/zed-industries/zed/main/docs/src/ai/agent-panel.md>
- Z10 CVE-2026-44465: <https://github.com/zed-industries/zed/security/advisories/GHSA-fj2r-rmw6-h222>

**Copilot, VS Code and GitHub** (`microsoft/vscode`, `microsoft/vscode-docs`, `github/docs`)

- U8 CVE-2025-53773, CVE record:
  <https://raw.githubusercontent.com/CVEProject/cvelistV5/main/cves/2025/53xxx/CVE-2025-53773.json>
- G1 CVE-2026-70335: <https://github.com/microsoft/vscode/security/advisories/GHSA-w79w-rj9h-vg4f>
- G2 CVE-2026-102232: <https://github.com/microsoft/vscode/security/advisories/GHSA-fq62-m6f5-c7h9>
- G3 Copilot Memory: <https://raw.githubusercontent.com/github/docs/main/content/copilot/concepts/prompting-and-context/copilot-memory.md>
- G4 Memory in VS Code: <https://raw.githubusercontent.com/microsoft/vscode-docs/main/docs/agents/run/memory.md>
- G5 CVE-2026-81380: <https://github.com/microsoft/vscode/security/advisories/GHSA-vww8-mqc2-4x8v>
- G6 CVE-2026-47287: <https://github.com/microsoft/vscode/security/advisories/GHSA-hgwg-xqr5-q87f>
- G7 CVE-2026-47282: <https://github.com/microsoft/vscode/security/advisories/GHSA-wr9x-42j2-jvh3>
- G8 Review edits: <https://raw.githubusercontent.com/microsoft/vscode-docs/main/docs/agents/run/review-code-edits.md>
- G9 Cloud agent risks: <https://raw.githubusercontent.com/github/docs/main/content/copilot/concepts/security-governance-and-network-settings/risks-and-mitigations.md>
- G10 Agent sandboxing: <https://raw.githubusercontent.com/microsoft/vscode-docs/main/docs/agents/run/agent-sandboxing.md>
- G11 Cloud agent firewall: <https://raw.githubusercontent.com/github/docs/main/content/copilot/how-tos/copilot-on-github/customize-copilot/customize-the-firewall.md>
- V1 Security guide: <https://raw.githubusercontent.com/microsoft/vscode-docs/main/docs/agents/run/security.md>
- V2 Workspace Trust: <https://raw.githubusercontent.com/microsoft/vscode-docs/main/docs/editing/workspaces/workspace-trust.md>

**Continue** (`continuedev/continue`)

- C1 Rule-creating tool (source): <https://raw.githubusercontent.com/continuedev/continue/main/core/tools/definitions/createRuleBlock.ts>
- C2 Other tools (source): <https://raw.githubusercontent.com/continuedev/continue/main/core/tools/definitions/editFile.ts>,
  <https://raw.githubusercontent.com/continuedev/continue/main/core/tools/definitions/fetchUrlContent.ts>
- C3 CLI tool permissions: <https://raw.githubusercontent.com/continuedev/continue/main/docs/cli/tool-permissions.mdx>
- C4 README: <https://raw.githubusercontent.com/continuedev/continue/main/README.md>

**Aider** (`Aider-AI/aider`)

- D1 YAML config: <https://raw.githubusercontent.com/Aider-AI/aider/main/aider/website/docs/config/aider_conf.md>
- D2 `.env` config: <https://raw.githubusercontent.com/Aider-AI/aider/main/aider/website/docs/config/dotenv.md>
- D3 Conventions: <https://raw.githubusercontent.com/Aider-AI/aider/main/aider/website/docs/usage/conventions.md>
- D4 Git integration: <https://raw.githubusercontent.com/Aider-AI/aider/main/aider/website/docs/git.md>
- D5 Options (`--restore-chat-history`): <https://raw.githubusercontent.com/Aider-AI/aider/main/aider/website/docs/config/options.md>
- D6 Source: <https://raw.githubusercontent.com/Aider-AI/aider/main/aider/coders/base_coder.py>,
  <https://raw.githubusercontent.com/Aider-AI/aider/main/aider/commands.py> (`cmd_test`),
  <https://raw.githubusercontent.com/Aider-AI/aider/main/aider/io.py> (`explicit_yes_required`)

**Cline** (`cline/cline`)

- L1 npm incident: <https://github.com/cline/cline/security/advisories/GHSA-9ppg-jx86-fqw7>
- L2 Rules: <https://raw.githubusercontent.com/cline/cline/main/docs/customization/cline-rules.mdx>
- L3 Auto Approve: <https://raw.githubusercontent.com/cline/cline/main/docs/features/auto-approve.mdx>
- L4 Memory Bank: <https://raw.githubusercontent.com/cline/cline/main/docs/best-practices/memory-bank.mdx>
- L5 Checkpoints: <https://raw.githubusercontent.com/cline/cline/main/docs/core-workflows/checkpoints.mdx>
- L6 Task deletion (source):
  <https://raw.githubusercontent.com/cline/cline/main/apps/vscode/src/core/controller/task/deleteTasksWithIds.ts>
- L7 Deprecations: <https://raw.githubusercontent.com/cline/cline/main/docs/resources/deprecations.mdx>

**Incidents, ATLAS, OWASP**

- I1 Amazon Q, CVE-2025-8217: <https://github.com/aws/aws-toolkit-vscode/security/advisories/GHSA-7g7f-ff96-5gcw>, CVE record:
  <https://raw.githubusercontent.com/CVEProject/cvelistV5/main/cves/2025/8xxx/CVE-2025-8217.json>
- I2 Nx, CVE-2025-10894 (entry withdrawn, see §2.6): <https://github.com/advisories/GHSA-cxm3-wv7p-598c>
- M1 to M7 MITRE ATLAS data, version 5.6.0: <https://raw.githubusercontent.com/mitre-atlas/atlas-data/main/dist/ATLAS.yaml>.
  M1 = case AML.CS0040, M2 = AML.CS0041, M3 = the techniques and mitigations named in the text, M4 = AML.CS0051,
  M5 = AML.CS0049, M6 = AML.CS0046, M7 = AML.CS0045. ATLAS marks all of these cases as "exercise", not as "incident".
- O1 OWASP incident tracker:
  <https://github.com/OWASP/www-project-top-10-for-large-language-model-applications/blob/main/initiatives/agent_security_initiative/ASI%20Agentic%20Exploits%20%26%20Incidents/ASI_Agentic_Exploits_Incidents.md>
- O2 OWASP "Memory Poisoning" draft:
  <https://github.com/OWASP/www-project-top-10-for-large-language-model-applications/blob/main/initiatives/agent_security_initiative/agentic-top-10/0.5-initial-candidates/ASI01_Memory%20Poisoning.md>

**Papers** (arXiv preprints; **abstract only**, except P3 and P7, where the full text was searched for single passages)

- P1 PMPA: <https://arxiv.org/abs/2609.13889>
- P2 Indirect prompt injection: <https://arxiv.org/abs/2302.12173>
- P3 Survey of attacks on coding assistants: <https://arxiv.org/abs/2601.17548>
- P4 MemGhost: <https://arxiv.org/abs/2607.05189>
- P5 MemSecBench: <https://arxiv.org/abs/2607.27080>
- P6 MemSurgeon: <https://arxiv.org/abs/2612.13381>
- P7 AIShellJack: <https://arxiv.org/abs/2509.22040>
- P8 PackHallu: <https://arxiv.org/abs/2610.09264>
- P9 MINJA: <https://arxiv.org/abs/2503.03704>
- P10 MemoryGraft: <https://arxiv.org/abs/2512.16962>
- P11 Cost of provenance-gated memory: <https://arxiv.org/abs/2611.36401>
- P12 Bemula: <https://arxiv.org/abs/2610.18052>
- P13 LinEra: <https://arxiv.org/abs/2611.18133>

### 7.2 What was not checked

- **Cursor's documentation and current behaviour.** Its column rests on advisories. Open above all: workspace trust, whether
  rule files count as sensitive, whether a memory feature exists, and network limits.
- **The original posts** by Embrace the Red, Pillar Security, HiddenLayer and Backslash. They are cited through ATLAS.
- **Study numbers** come from the authors and were not repeated. They depend on model and version and are not a ranking.
  Several papers are only weeks old and may not be peer-reviewed.
- **How `claude -p` treats project hooks, memory writes and untrusted folders today.** Gap 2 and Gap 3 need a test with the
  installed CLI version before R3 and R4 are designed in detail.
- **Documentation on `main`** can describe features newer than the released version.
- The priorities in section 6 are this report's judgement.
