# Knowledge between agents and MCP tools: current state, state of the art, gaps

- **Date:** 2026-11-29
- **Checked at:** default branch `main`, commit `9bca21cc0ef803b3fb9ef2a7b4c9f5dc3a300910` (merge commit "Merge branch
  'runa/runa-0a0a32/goal-931-67345103' into 'main'", 2026-11-29T07:38:33Z). Every `file:line` below holds on this
  commit. All four drafts this report was built from were checked at the same commit, so no reference had to be moved.
  The goal branch was later synced with `main` at `0265afdf` (Issue #933, CI job times). Of the cited files only
  `api/api.go` changed there: one added route moves `decode` from `:401-402` to `:402-403`.
- **Supersedes:** the version of 2026-10-23, commit `ee0ac8958e1889213ad56528090b6797fdcc47c9` (merged by `9f3daac1`,
  merge request `!680`), including its one later edit `5d3c0762` (2026-10-27, two sentences on the review-note cap).
- **Method:** code, checked-in test goldens and git history only, read with git, grep and read. No database, no
  `db_query`, no local Runa API, no tests run. So this report says what is **built**. It does not say whether a
  switch is on in any installation, or what effect a measure had. External claims (section 2) come from web sources,
  all read on 2026-11-29 and listed under [Sources](#sources) as `[S<n>]`.
- **Paths:** relative to `backend/internal/` unless they start with `backend/` or `docs/`. A bare `:<line>` repeats the
  file named last.
- **Switches:** many mechanisms sit behind a key in `app_state`, and most are off by default. Each claim names its key.
- **Direction points:** the direction document is not in the repository. It lives in the database table
  `direction_version` (`store/direction.go:12-13`). So the D numbers in section 3 follow the numbering of the previous
  report (direction version 4 of this company, 2026-10-17). That report quotes D1, D7, D8 and D11 and uses D3 without
  quoting it; see section 3.

## Summary

- **Top gaps for unattended operation** (section 3):
  1. Tools that a role's own prompt tells it to use are in no job allowlist: the CTO's `policy_get`/`policy_set`,
     QA's `pr_release`/`qa_rerun`, the heads' forge writes, `priority_send`. Only a `priority` job reaches them
     (`mcp/registry.go:483-505`). The CEO has no task reader outside the chat (`mcp/registry.go:383`), and a blocker
     job cannot re-plan a stuck task (`task_replan` only in goal_recheck, `:489`).
  2. Blocker answers are passed on one at a time: `BlockerNote` returns only the newest resolved blocker
     (`store/blockers.go:780`), and `remember` on a founder-answered blocker is still optional, with only a hint
     (`mcp/tools_messages.go:64-67`). This is the one recommendation of the previous report that is still unbuilt.
  3. Most knowledge features are off by default: legacy digest (`store/memory_digest_mode.go:28-39`), `task_get`,
     citations, suggestions, consolidation, memory skills, similar blockers. A fresh company gets the 60 newest memory
     rows and keyword search.
  4. Every non-chat job pays about 8.6 KB (about 2,000 tokens) for the 12 forge read tools, including the CFO's and
     head reviews, and Runa sets no tool-search option on purpose (`mcp/registry.go:454`, `:461-462`).
  5. No single budget ties the first message together: the digest, brief parts, notes, messages and dependency
     results each have their own cap or none (`supervisor/brief_budget.go:9-11`, `store/jobs.go:808-882`).
- **Previous recommendations** (section 4): of the 8 of 2026-10-23, 5 are done, 2 changed (Issue #874 reshaped both),
  1 is still open (measure 5, the `remember` refusal), 0 obsolete. Open rests: batch dependency tools, `db_query`
  outside scout and knowledge, a `describe` for `db_query`, output schemas beyond `task_get`.
- **State of the art** (section 2): deferred tool loading is now the default in Claude Code [S16][S17]; repository
  bots have memory with code citations, validation and 90-day expiry [S45]; background consolidation ("dreaming") is
  common [S32][S38][S46]; `SKILL.md` is the shared skill format with explicit listing budgets of 1-2 % of the context
  window [S15][S22][S33]. The MCP revision is still 2026-07-28 [S1][S4].

---

## 1. Current state

### 1.1 How a session receives knowledge

The first message of a session is assembled in this order:

1. **Memory digest.** `supervisor/supervisor.go:359` (`sessionDigest`) and `:1557-1558`, which call
   `DigestSelectedWithout`. The digest sits between the static prompt and the brief, so the cached prefix stays the
   same (comment at `supervisor/supervisor.go:554`).
2. **Priority block.** `priorityBlock` (`supervisor/supervisor.go:556-560`); the order is set by `firstMessageParts`
   (`supervisor/sessionbrief.go:56-65`).
3. **The brief.** `buildRunBriefPartsWith` (`supervisor/prompt.go:262`): header (`:271`), founder answers (`:272`),
   the job section of the kind's brief function (`:273-280`; kind map `:210-228`, default `briefWorker`), the
   `db_query` section (`:282-289`), messages (`:294`) and repo notes (`:295`).

What the system records:

- The whole brief is stored as a `session.brief` event, clipped at `BriefClipBytes = 32768`
  (`supervisor/sessionbrief.go:15`, `:26`).
- The digest selection is stored as `session.digest` and `session.digest_text` (`supervisor/sessionbrief.go:126-138`,
  `store/store.go:850`, `:854`).
- A brief part over `briefPartBudget = 16384` bytes only raises a `brief.part_over_budget` event; the part is still
  sent whole (`supervisor/brief_budget.go:9-11`, `:26-30`).

The **worker job section** (`briefWorker`, `supervisor/prompt.go:986-1055`) carries spec and acceptance (`:989-992`),
planned files (`:995-997`), dependency results (`:998-1005`), review history (`:1006-1014`), task notes
(`:1016-1018`), the resolved-blocker note (`:1019-1021`), earlier attempts of replaced tasks (`:1022`) and the tool
policy and worktree rules (`:1031-1050`).

### 1.2 Memory: rules, decisions, facts

#### Kinds, scopes, writers

- **Kinds:** `fact`, `decision`, `rule` (`store/memory.go:20`), checked in `checkMemory` (`store/memory.go:118-119`)
  and by a CHECK constraint (`store/migrations/008_memory_firing.sql:9`).
- **Scopes:** `agent`, `role`, `department`, `company` (`store/migrations/008_memory_firing.sql:7`). The `scope_id` is
  the agent id, `role@department`, the department id or the company id (`:8`), resolved by `scopeIDFor`
  (`store/memory.go:97-112`, role key `:89-94`). Defaults: scope `agent`, kind `fact` (`store/memory.go:169-174`).
- **Size:** `MaxMemoryText = 600` runes (`store/memory.go:23`, `:121-127`); a title may have `MaxMemoryTitle = 60`
  runes (`store/memory_titles.go:14`, `:23-28`), taken only while `memory.titles` is on (`mcp/memory_titles.go:36-41`).
- **Company scope** is refused only for duty `worker` (`store/memory.go:182-183`). The tool text says "heads and
  C-level only" (`mcp/registry.go:205`), but staff and scout also hold `memory_write` (`mcp/registry.go:210`) and the
  code does not stop them from writing company scope.
- **Held writes** (Issue #816): a worker that heads no department and writes role or department scope gets a held
  `agent_write` suggestion instead (`store/memory_suggestion.go:649-651`, `mcp/tools_memory.go:60-67`). Agent scope is
  always written at once (`store/memory_suggestion.go:647-648`).
- **Duplicates:** the same text in the same scope returns the live row (`store/memory.go:191-203`, `:279-282`). A
  similar row comes back only as a hint: bm25 picks up to 10 candidates (`:70`), token Jaccard ≥ 0.5 decides (`:67`,
  `:355-386`); the hint quotes 80 characters (`mcp/memory_write.go:10`, `:54-67`). With `memory_cross_scope_dedup` on,
  the check spans every scope the writer sees (`store/memory.go:336-351`, `store/memory_cross_scope_dedup.go:9`,
  `:16`).
- **Event:** every write emits `memory.written` (`store/memory.go:294-301`).
- **Other writers:** blocker `remember` (§1.8), stale role informs turned into role facts (§1.7), kept suggestions,
  consolidation.

#### `paths` (switch `memory.path_rules`) and `enforced_by` (switch `memory_enforced_rules`)

- **paths:** comma-separated globs, empty = everywhere (`store/migrations/128_memory_paths.sql:2-4`). Off = ignored
  (`store/memory_paths.go:15`, `:22`; MCP drops the argument, `mcp/tools_memory.go:39-45`). At most 10 globs of 200
  characters (`store/memory_paths.go:43-44`). The MCP layer refuses commas, absolute or home paths and `..`
  (`mcp/memory_paths.go:47-85`). `*` and `?` match within a segment, `**` across, a plain directory matches below it
  (`store/memory_paths.go:74-94`).
- **Effect:** a memory with paths stands only for a task whose files match (`store/memory_digest_mode.go:519-527`;
  legacy `store/memory.go:907-909`; task mode `store/memory_digest_mode.go:173-175`). A job's files are its
  `task_file` rows for work, the reviewed task's files for review, the goal's files plus conflict files for qa_merge,
  and paths named in the subject for planning (`store/digest_files.go:13-47`).
- **Edit hook:** after a file edit, a PostToolUse hook shows up to 3 matching path rules, at most 1500 bytes, once per
  session, skipping rules the digest showed in full (`memhook/memhook.go:1-3`, `:21-22`, `:61`, `:81`, `:191`).
- **Paths backfill** proposes `paths` suggestions from paths named in a rule's text and never sets them itself
  (`store/memory_paths_backfill.go:10-14`, `:101-109`). It does not check the globs against the repository's files.
- **enforced_by:** the name of a Go test that fails when the rule is broken
  (`store/migrations/151_memory_enforced_by.sql:2-4`). Checked for switch, `^Test[A-Za-z0-9_]+$`, kind rule and
  existence on the default branch (`store/memory_enforced.go:77-103`). An enforced rule is shown only as a catalog
  line "(enforced by `<test>`)" (`store/memory.go:916-934`; `store/memory_digest_mode.go:229-237`). Consolidation
  clears marks whose test is gone and offers up to 10 new marks (`supervisor/consolidate_enforced.go:16`, `:48-86`).

#### Lifecycle

- **supersedes:** full id or 8+ character prefix (`store/memory.go:54`, `:212-213`); the target must be visible,
  unique and live (`:215-238`); its open suggestions are settled (`:251-266`). Superseded and archived rows drop out of
  search and digests (`store/memory.go:390-391`).
- **Archive:** a fired agent's memories are archived and return on reinstatement (`store/memory.go:640-644`,
  `:681-684`); the founder can archive or restore a row (`:689-713`).
- **Fact TTL:** only facts expire (`store/memory_ttl.go:8-10`), aged from `last_read_at` or, with `memory.citations`
  on, from the last non-violated use (`:39-50`). It runs in daily maintenance when `FactTTLDays > 0`
  (`store/retention.go:16-18`; `orch/orch.go:1198-1199`, `:1260-1274`).
- **Consolidation** (switch `memory.consolidate`, `store/settings_memory_consolidate.go:7`, `:15`): clusters rules and
  facts of one scope by content-word Jaccard ≥ 0.35 or a shared path (`store/memory_consolidate.go:23`, `:131-141`),
  after 15 minutes idle and at most once a day per scope (`:24-25`), drafts a suggestion on the economy tier (`:260`,
  `:394-423`). Cross-scope consolidation merges a narrower rule into a broader one
  (`store/memory_consolidate_cross.go:9-12`, `:48-117`).
- **Review at merge** (Issue #609): `FlagMemoriesForReview` flags up to 5 memories per merge that name changed files
  or symbols, with a 7-day skip window (`store/memory_review.go:18`, `:23`, `:107-171`; called from
  `qa/memreview.go:97`). Two `violated` citations within 30 days also queue a review (`store/memory_use.go:62-65`,
  `:73-115`).
- **Write lint** (`memory_write_lint`: off, hint, strict; `store/memory_write_lint.go:19`, `:22-26`): flags `Issue #N`,
  commit hashes, a leading date and text over 300 runes (`:35-40`, `:101-113`) in role, department and company scope
  (`:140-142`). Strict mode refuses a rule or decision without a `lint_ok` reason (`mcp/memory_write_lint.go:35-46`)
  and lets a series write supersede its newest member (`store/memory_write_lint_series.go:14-40`).

#### How the digest is built

- **Budget:** `DigestBytes = 4096` (`store/memory.go:765`); per company 4096, 8192 or 12288 for `work` and `review`
  jobs only (`store/memory_digest_bytes.go:15`, `:19`, `:71-77`). Facts, decisions and earlier results are clipped to
  300 bytes; rules are shown whole (`store/memory.go:768`, `:785-790`), unless `memory_digest_rule_clip` clips rules
  after the third to 160 runes (`store/memory_digest_clip.go:14`, `:20`, `:23`, `:49-56`).
- **Mode:** `legacy` by default; `task` must be set (`store/memory_digest_mode.go:28-39`) and applies only when the
  session has a task (`store/memory.go:853`).
- **Legacy** (`store/memory.go:893-1001`): the 60 newest visible rows (`:894-895`), sorted by kind then scope
  (`:770-771`, `:910-915`); Standing gets two thirds of the room when there are related hits (`:938-941`).
- **Task mode** (`store/memory_digest_mode.go:154-358`): every rule, but decisions and facts only from the 60 newest
  (`:156`, `:176-184`). `ruleRelevance` gives +100 for a path match and +1 per task term (`:65-88`, `:126-145`); the
  query is title + spec, extended by the job subject when the spec is short (`store/job_subject.go:10-50`). With
  `memory.citations` on, recent `used`/`helpful` citations add up to 3 (`store/memory_digest_mode.go:91-122`,
  `:201-210`). Sections: "Rules for this task" up to half the budget, skipped never cut (`:258-278`); a sixth reserved
  for the catalog (`:279-283`); "Standing" half of the rest (`:284-297`); "Related to this task" (`:298-318`).
- **Catalog:** one line of at most 80 characters per unshown rule (`store/memory_digest_mode.go:56-62`, `:406-449`).
  With `memory_skills:<company>` on, one line "N more memories are available as skills" replaces it (§1.4).
- **Read marks:** only memories shown in full refresh `last_read_at` (`store/memory_digest_mode.go:356`; legacy
  `store/memory.go:994-999`). Memories that back an own skill are left out (`store/memory.go:839-842`).

#### `memory_search` and citations

- **Search:** FTS5 with bm25 over `memory_fts` and `result_fts` (`store/memory.go:585-638`); quoted words of 3+
  characters, OR-joined, at most 12, rare words first (`store/memory.go:428-527`). 1-20 hits, default 8
  (`store/memory_search.go:6-11`), each clipped to 400 bytes unless found by id (`mcp/tools_memory.go:116-118`). A
  short id returns that memory first (`store/memory_search.go:16-63`). Visibility: company, own department, role and
  agent; a head sees every role of its department (`store/memory.go:390-413`).
- **Citations** (switch `memory.citations`): verdicts `used`, `helpful`, `violated` (`store/memory_use.go:10-14`).
  Sources: `task_report.used_memories` (required while on, `[]` allowed; `mcp/memory_citations.go:19`, `:55`; enforced
  at `mcp/tools_tasks.go:75`), `task_accept`/`task_reject` fields, `memory_cite` after a report
  (`mcp/memory_citations.go:161-190`), and memory-skill loads (`store/memory_skills.go:212`). They feed digest ranking,
  fact TTL, violation review, proven memories for own skills, and the first-report rule check
  (`memory_report_rule_check`, `store/memory_report_rule_check.go:14-18`, `:48-70`).

#### Memory suggestions

- **Table** `memory_suggestion` (`store/migrations/124_memory_suggestion.sql:7-19`). Kinds: reject and failure drafts
  become rules, blocker drafts facts (`store/memory_suggestion.go:38`); plus `review`, `consolidate`, `paths`,
  `agent_write` (`:608`).
- **Sources** (switch `memory.auto_suggest`, `store/settings_memory_suggest.go:7`, `:14`): resolved blockers
  (`store/blockers.go:499`), rejected reviews (`store/jobs.go:500`), failed tasks (`store/store.go:705`). Filters: 40+
  characters, at most 10 per department per day, no decision or dependency blockers
  (`store/memory_suggestion.go:20`, `:24`, `:34`). With `memory_reflect_drafts` on, a model rewrites reject and failure
  drafts into one lesson of at most 300 characters (`store/memory_reflect.go:12-33`).
- **Decisions** (Issue #874): code keeps every paths suggestion, drops suggestions older than `SuggestionMaxAge`, and
  sends the rest to one economy one-shot turn (`supervisor/memory_suggestion_oneshot.go:16-27`). The tool
  `memory_suggestion_decide` still exists (`mcp/registry.go:384`).

### 1.3 Task results

- **Storage:** `task_result` (`store/migrations/001_init.sql:41-50`) plus `findings_json`
  (`store/migrations/127_task_result_findings.sql:4`); `result_fts(summary_md)` with an insert trigger
  (`store/migrations/008_memory_firing.sql:27-29`).
- **`task_report`** (`mcp/tools_tasks.go:54-219`): requires `used_memories` while citations are on (`:75-77`), strips
  worker artifacts with a system prefix (`:116`; `mcp/server.go:970-980`), runs the git and test steps and appends
  `commit:`/`path:`/`test-*` artifacts (`:130-163`, `mcp/server.go:840-864`). `reportedCommit` takes the last `commit:`
  entry of the newest done result (`mcp/server.go:984-998`). Findings (switch `reports.findings`): at most 20 of 600
  characters (`store/findings.go:16`, `:53-54`).
- **In a later brief:** "Results of the tasks you depend on" lists each dependency's latest done result
  (`supervisor/prompt.go:998-1005`, `store/work.go:428-450`), clipped to 600 bytes, 300 when there are findings
  (`supervisor/prompt.go:1685`, `:1714-1724`), ending in "[clipped; task_get `<id>` …]" while `tools.task_get` is on
  (`:1622-1624`, `:1697`). Planning briefs list dependent goals by title and state only (`store/goaldeps.go:291-303`).
  Replacement tasks get earlier attempts (`supervisor/prompt.go:1022`).
- **"Earlier result" in the digest:** found by keyword only, the latest done result of a done task in the caller's
  department (CEO and staff: whole company), never the current task (`store/memory.go:604-620`); merged with memories
  and cut at 6 (`:633-636`); line format in `relatedLine` (`store/memory.go:1006-1015`).
- **`task_get`** (switch `tools.task_get`, `store/task_get.go:12`, `:19`): duties head and worker
  (`mcp/registry.go:383`), a head only while it heads a department (`mcp/server.go:246-248`). Parts summary, result,
  reviews, blockers (`mcp/task_get.go:20`, `:144`), paged at 20,000 runes, 50,000 at most (`mcp/task_get.go:106-109`).
  It shows only the **accepted** result (`store/task_get.go:204-221`) and the last resolved blocker (`:223-233`);
  visibility is the caller's department, an open goal it has a task in, or the job's goal (`store/task_get.go:49-56`).
- **`chat_task_result`** (CEO chat only, `mcp/registry.go:344`) shows the accepted result, or else the newest result of
  any status (`store/task_result.go:75-88`), so it can differ from `task_get` for the same task.

### 1.4 Skills

- **Memory skills** (switch `memory_skills:<company>`, Issue #755, `store/memory_skills.go:48-53`): in task mode, the
  clipped and unshown rules become one `SKILL.md` each in plugin `runa-memory` (`store/memory_digest_mode.go:323-339`,
  `store/memory_skills.go:27`, `:79-95`), name at most 64 characters, description at most 1024 (`:117-166`), written to
  `<DataDir>/run/<session>/memory-skills`, never into the worktree (`supervisor/memory_skills.go:16-26`). A load emits
  `memory.skill_loaded` and a `used` citation (`store/memory_skills.go:182-213`).
- **Marketplace installs:** only the founder changes skills, each change with a `human:` actor and a `skill.*` event
  (`store/skills.go:14-28`). Defaults `anthropics/skills` and `anthropics/claude-plugins-official`
  (`skillmarket/skillmarket.go:71-76`). Pins are full shas in a bare cache (`store/skills.go:99-107`,
  `skillmarket/cache.go:23-35`); the hourly refresh sets `latest_sha` and never moves a pin
  (`orch/skill_market_refresh.go:18-58`). Context cost: `always_tokens` in every session the skill is offered to,
  `body_tokens` on load (`skillmarket/skillmarket.go:43-48`), summed per department against a 200,000-token window
  (`store/skills.go:432-467`). Delivered as plugin `runa-skills` with `--plugin-dir`
  (`supervisor/company_skills.go:22-26`, `supervisor/supervisor.go:413-418`); bundled skills are off
  (`supervisor/memory_skills.go:104-113`).
- **Own skills** (`store/migrations/155_own_skills.sql:2-16`): versions with `source_memory_ids`, `source_playbook_id`,
  `proven` and `sha`; only the founder saves and publishes (`store/own_skills.go:16-23`, `:296-355`); proven = cited
  helpful at least once (`:540-583`); their source memories leave the digest (`:585-619`).
- **Proposals and usage:** only the scout (skills run) or CEO proposes; the founder decides
  (`store/skill_proposals.go:11-14`); tools `skill_catalog`, `skill_propose`, `skill_disable`
  (`mcp/registry.go:239-263`). Offers and loads are recorded per session (`store/migrations/154_skill_usage.sql:2-24`).
  Auto-disable (on, at most 1 % loads over 7 days, `store/skill_usage.go:41`) runs hourly
  (`orch/skill_autodisable.go:18-86`). Usage never creates a proposal by itself (`mcp/skill_propose.go:54-62`).

### 1.5 Playbooks

- **Model and storage:** `Playbook{Name, UseWhen, Draft, Steps, …}` (`store/playbooks.go:9-35`), JSON in `app_state`
  `playbooks:<company>`, at most 50 of 30 steps (`:37-61`); `SetPlaybooks` replaces the list (`:63-94`).
- **Writers:** the founder or a head via `PUT settings/playbooks` (`api/playbooks.go:47-59`), the founder's
  `/playbook save <goal>` (`mcp/chat_commands.go:227-241`), and auto-drafts (switches `planning.auto_playbooks` and
  `planning.auto_playbooks_induce`, off; `store/settings_auto_playbooks.go:5-60`): 3 goals in 30 days with the same
  steps and dir Jaccard ≥ 0.6 (`store/auto_playbook.go:19-27`); with induce one Haiku turn capped at $0.20
  (`supervisor/playbook_induce.go:22-60`).
- **Readers:** only planning briefs, as "- name: use when" (`store/playbooks.go:378-393`,
  `supervisor/prompt.go:588-597`). `playbook_apply` is for heads in `plan_mandate` only (`mcp/registry.go:291-293`). A
  worker never learns which playbook its task came from.

### 1.6 The direction document

- **Storage:** append-only versions in `direction_version` (`store/direction.go:12-13`, `:55-66`); writers are the CEO
  agent and a human (`store/direction.go:32-34`, `:43-47`). No length limit beyond the API's 1 MiB body
  (`api/api.go:401-402`).
- **Tools:** `direction_update` and `direction_get` exist only for duty `ceo` (`mcp/registry.go:234-237`), listed in
  every job (`mcp/registry.go:462`). The founder writes through `POST direction` (`api/scout.go:30-34`, `:235-253`).
- **Readers:** only the scout brief prints it ("## Direction document", `supervisor/prompt.go:1865-1871`), and not in
  focus or skills runs (`:1861-1864`). Workers, heads and planners never see it: the only call of `st.Direction` in
  `supervisor/` is `supervisor/prompt.go:1867`.

### 1.7 Messages and task notes

- **`message_send`** (`mcp/registry.go:176-180`) for ceo, head, worker, staff, scout; in worker, plan_goal,
  goal_recheck, plan_mandate and blocker jobs (`mcp/registry.go:468`, `:488-494`), not in review. One row per
  recipient (agent or role; `store/jobs.go:798-852`); repeated sends with the same `send_key` add no rows
  (`store/jobs.go:804-807`, `:854-869`). **No length limit** on subject or body (`store/jobs.go:808-882`).
- **Delivery:** in the recipient's next brief (`store/jobs.go:909-929`), fenced as agent-written text
  (`supervisor/prompt.go:405-418`). `priority_send` stops or starts a session (`store/priority.go:10-14`, `:50-172`).
- **Stale messages:** an undelivered role or named-agent `inform` older than 24 hours becomes a role fact
  (`store/role_tips.go:14`, `:41`, `:51-52`); stale `request`s are forwarded to the recipient's head or the CEO
  (`store/message_forward.go:13-161`); both run in maintenance (`orch/orch.go:1203`, `:1210`).
- **Task notes** (Issue #723): `message_send` with `task_id` writes a note (`mcp/tools_messages.go:340-342`) that stays
  with the task and its successors (`store/task_note.go:64-97`), reaches a running worker at once
  (`store/task_note.go:35-62`), and is rendered under `TaskNotesCap = 3000` runes, newest whole
  (`store/task_note.go:108-143`).

### 1.8 Blockers and their answers

- **Levels and limits:** worker → head → CEO → founder (`store/blockers.go:10-13`, `:93-105`); kinds `missing_info`,
  `access`, `decision`, `dependency`, `other` (`:18`); at most 2 per task (`:16`).
- **Raise** (`store/blockers.go:39-131`): settled in code when a founder answer on the task or goal already covers it
  (`:61-65`, `store/blocker_founder_match.go:11-64`); the same blocker right after its answer parks the task with one
  founder ask (`store/blockers.go:66-81`); too many blockers park it as a loop (`:82-92`). Similar resolved blockers
  (switch `blockers_similar`, off) are shown as information (`store/blockers_similar.go:5-17`,
  `mcp/blocker_similar.go:12-24`).
- **Resolve:** `blocker_resolve` needs a note that the blocked agent reads (`store/blockers.go:419-521`); `ask_human`
  asks the founder with up to 6 options, answered through an `ask_answer` job (`store/blockers.go:587-765`).
- **How answers reach the worker:** `BlockerNote` returns **only the latest** resolved blocker
  (`store/blockers.go:780`), printed by `briefWorker` (`supervisor/prompt.go:1019-1021`). Founder answers of the task
  **and its whole goal** open every brief (`supervisor/prompt.go:388-403`, `store/blockers.go:895-900`).
- **Into memory:** `remember` on resolve or escalate writes a memory in the same transaction (`store/blockers.go:337-417`).
  It is optional: the schema requires only `note` (`mcp/registry.go:200-203`), and a founder-answered resolve without
  it only gets `rememberHint` in the reply (`mcp/tools_messages.go:64-67`). Without `remember`, the note becomes a
  `blocker` suggestion when `memory.auto_suggest` is on (`store/blockers.go:498-500`).

### 1.9 MCP tools per role

#### Gating

Runa offers one MCP server, `runa`, written as the only server into each session's `mcp.json` and started with
`--strict-mcp-config` (`supervisor/supervisor.go:282-286`, `:409`). The registry (`mcp/registry.go:119-430`) holds 69
Runa tools (lines 120-384) and 25 forge tools (385-429). A tool is listed only if every layer allows it:

| # | Gate | Where |
|---|---|---|
| 1 | Duty (`ceo`, `head`, `worker`, `staff`, `scout`, `""`) and optional role (`cfo`, `cto`); the CTO is duty head with role cto (`store/template/company.json:32-43`) | `mcp/registry.go:104-116`, `mcp/server.go:261-273` |
| 2 | Chat vs non-chat: chat tools exist only in the CEO chat | `mcp/server.go:142`, `:150`, `:166` |
| 3 | Job-only tools (`jobs` on the entry, e.g. `task_accept` only in review) | `mcp/job_tools.go:14-26`, `mcp/registry.go:512` |
| 4 | Job allowlist per job kind (Issue #875); `priority` = nil = all | `mcp/registry.go:483-505`, `everyJob` `:461-463`, `workerJob` `:468` |
| 5 | Agent, department and switch rules: hold tools for CEO and QA heads, `db_query` for scout and knowledge, `task_get` switch, rework-only `goal_branch_update`, suggestion deciders | `mcp/server.go:234-259`, `:153-163` |
| 6 | Forge tool policy (`forge_read`, `forge_write`, `forge_milestone`, `forge_merge`) and a forge binding | `mcp/forge.go:49-106`, `store/tools.go:62-74` |
| 7 | Forge role extras: `forge_comment` never for workers, destructive requests for CEO and heads, `forge_close_change` for QA | `mcp/registry.go:87-102`, `mcp/forge_caps.go:83-97` |
| 8 | Token capabilities; "fresh" tools hidden while unknown | `mcp/forge_caps.go:18-44`, `:101-118` |
| 9 | Schema switches (shape only): `findings`, `used_memories`, memory fields | `mcp/server.go:302-328` |

- **Default tool policy** (`store/template/company.json:15-24`): CEO, CFO, CTO and heads get forge read, write and
  milestone; `head@qa` gets read, merge and milestone but **no** `forge_write`; workers get `forge_read` plus files,
  shell or web by department; the scout gets `files_read` and `shell`, **no forge tool**.
- **Mid-session changes:** a change of the bound job's kind or status sends `notifications/tools/list_changed`
  (`mcp/list_changed.go:3-13`).
- **Deferred loading:** Runa sets no tool-search option; a grep for `ENABLE_TOOL_SEARCH`, `defer_loading` and
  `alwaysLoad` in `backend/` finds nothing. Whether Claude Code defers the runa tools is its own default (section 2.4).
- **Decided in code first:** review (`orch/review_in_code.go:39-42`), hire_review and counter
  (`orch/hire_in_code.go:83`, `:123`), ask_answer (`orch/ask_answer_in_code.go:17`), qualify_ticket
  (`orch/qualify_ticket_in_code.go`), final-check tests (`orch/final_check_in_code.go:50`), through the same handlers
  in-process (`orch/review_in_code.go:102`).
- **In no job allowlist** (only a no-job or `priority` session lists them): the forge writes `forge_comment`,
  `forge_issue_create`, `forge_push`, `forge_open_change`, `forge_label_create`, `forge_ci_retry`,
  `forge_request_destructive`, and the Runa tools `policy_get`, `policy_set`, `priority_send`, `qa_rerun`,
  `memory_suggestion_decide` (`mcp/registry.go:483-505`). The supervisor always passes `--task <id>`
  (`supervisor/supervisor.go:284`), so a `priority` job is the practical way to reach them. The goldens confirm it:
  `forge_push` appears only in `none.*` and `priority.*` goldens, and `policy_set` is absent from
  `on.plan_mandate.head_engineering.golden` (`backend/internal/mcp/testdata/tools_list/`).

#### Tool table (Runa tools; line numbers in `mcp/registry.go`)

| Tool | Line | Who | Job kinds | Purpose |
|---|---|---|---|---|
| mandate_create | 120 | ceo | only plan_goal, goal_recheck | One department's slice of a goal |
| mandate_close | 125 | ceo | goal_recheck | Close a mandate early |
| task_create | 128 | head | only plan_mandate | 1-10 tasks with deps, files, final_check |
| task_accept / task_reject | 150 / 154 | head | only review | Accept or send back a result |
| hire_request | 157 | head | plan_mandate, staffing | Ask for a worker |
| task_report | 163 | worker, scout, "" | worker jobs, scout | Report once |
| test_plan / task_split | 172 / 173 | worker | worker jobs | Show test command; split 1-5 |
| message_send | 176 | ceo, head, worker, staff, scout | worker jobs, plan_goal, goal_recheck, plan_mandate, blocker | Message or task note |
| hire_decide | 181 | cfo | only hire_review | Approve, deny or counter |
| counter_accept / counter_withdraw | 187 / 188 | head | only counter | Answer a counter |
| policy_get / policy_set | 189 / 190 | cto | none/priority | Tier, tool and effort policy |
| blocker_raise | 196 | worker, head | worker jobs, plan_mandate, staffing, qa_merge | Park and ask up |
| blocker_resolve | 200 | head, ceo | only ask_answer, blocker | Answer (remember, wait_for_goal) |
| blocker_escalate | 203 | head | only blocker | Pass to the CEO |
| memory_write / memory_search | 204 / 211 | ceo, head, worker, staff, scout | every job (search also chat) | Record; keyword search |
| memory_cite | 214 | worker | worker jobs | Cite after the report |
| proposal_submit / proposal_recheck | 217 / 225 | scout | scout | Proposals |
| db_query | 231 | scout; head/worker in knowledge | every job | Read-only SELECT |
| direction_update / direction_get | 234 / 237 | ceo | every job, chat | Direction document |
| scout_run | 238 | ceo | chat | Start a scout run |
| skill_catalog / skill_propose / skill_disable | 239 / 240 / 257 | scout, ceo | scout, chat | Skills |
| fire_propose / fire_decide | 264 / 267 | head / cfo | review / only fire_review | Firing |
| task_retry / task_supersede / task_escalate | 270 / 271 / 301 | head | only failure | Failure handling |
| task_cancel | 277 | head, ceo | plan_goal, goal_recheck, plan_mandate, qa_merge | Cancel |
| task_dep_add / task_dep_remove | 278 / 281 | head, ceo | planning jobs | One dependency per call |
| goal_depend_add / goal_depend_remove | 284 / 288 | head, ceo | planning jobs, blocker | Goal waits for goal or issue |
| playbook_apply | 291 | head | only plan_mandate | Create a playbook's tasks |
| task_withdraw | 294 | head, ceo | planning jobs | Withdraw a mistaken task |
| task_replan | 297 | ceo | goal_recheck | Requeue a failed or blocked task |
| pr_hold / pr_release / qa_rerun | 298 / 299 / 300 | ceo; head in QA | qa_merge+chat / chat / none | Holds and re-runs |
| ticket_assign / ticket_dismiss | 302 / 305 | head | only qualify_ticket | Test-failure tickets |
| ticket_create | 308 | ceo, head | every job, chat | Small fix ticket |
| priority_send / chat_priority | 319 / 320 | head, ceo / ceo | none / chat | Interrupt an agent |
| goal_recheck_done | 321 | ceo | only goal_recheck | End a re-check |
| session_ok / session_stop | 322 / 323 | head, ceo | only cost_check | Expensive sessions |
| chat_* (reply, ask_founder, propose_goals, context, goal, diagnostics, task_result, ask, propose_action), bug_report_get | 324-374 | ceo | chat | Founder chat |
| ask_human | 375 | ceo | only blocker | Ask the founder |
| goal_branch_update | 379 | head, ceo, worker (rework) | worker jobs, blocker | Merge main into a goal branch |
| task_claim | 382 | "" | worker jobs | Legacy claim |
| task_get | 383 | head, worker | every job | One task, paged |
| memory_suggestion_decide | 384 | suggestion decider | none/priority | Decide a suggestion |

Forge tools (385-429): 12 reads listed in every job (`forge_status`, `forge_issues`, `forge_issue`, `forge_comments`,
`forge_change_status`, `forge_ci_status`, `forge_milestones`, `forge_labels`, `forge_releases`, `forge_branches`,
`forge_ci_failures`, `forge_ci_log`; `mcp/registry.go:454`); milestone writes in plan_goal; `qa_run_tests`,
`forge_merge`, `qa_reject` only in qa_merge, `forge_close_change` in qa_merge; and the 7 writes in no allowlist above.

#### Per role: exists / overlaps / missing

Counts come from the "on" goldens, where every switch is on and every forge capability is held
(`mcp/tools_list_golden_test.go:24-26`).

| Role | Exists | Overlaps | Missing |
|---|---|---|---|
| **Worker** (incl. final checks and review-goal tasks) | 21 tools in `work` (`on.work.worker_engineering.golden`): report, split, test_plan, blocker_raise, memory_cite/search/write, message_send, task_get, 12 forge reads; +`goal_branch_update` on rework; +`db_query` in knowledge. QA workers get no `qa_*` tool. | `memory_cite` vs required `used_memories` (`mcp/memory_citations.go:19-20`); `forge_ci_status` / `forge_ci_failures` / `forge_ci_log` at three depths; task note vs `blocker_raise`. | No founder question except through the blocker chain; no full pipeline job list, test report or artifacts; no `forge_ci_retry` (not in `workerJob`, `mcp/registry.go:468`); no PR diff or review-thread reader; no `direction_get` (`:237`); no full dependency result without the `task_get` switch. |
| **Head** | Planning (`task_create`, `playbook_apply`, dependency, withdraw, cancel, hire), review (accept, reject, fire_propose), blocker (resolve, escalate, goal_branch_update), failure (retry, supersede, escalate), cost_check, qualify_ticket, counter; in every job `ticket_create`, memory, `task_get`, forge reads. 18-27 tools. | Four ways to end a task (`task_cancel`, `task_withdraw`, `task_supersede` drop, `mandate_close`); three ways to wait for work (`goal_depend_add`, `ticket_create.depends_on_goal`, `blocker_resolve.wait_for_goal`); `ticket_create` vs `forge_issue_create`; `priority_send` vs urgent message vs task note. | No tool edits a task's spec or acceptance; no queue or mandate listing (`db_query` only in knowledge); review job has no `message_send` (`mcp/registry.go:492`); no forge write in any job; `priority_send` and `memory_suggestion_decide` only in none/priority. |
| **Head of QA** | 23 tools in `qa_merge` (`on.qa_merge.head_qa.golden`): `qa_run_tests`, `forge_merge`, `qa_reject`, `forge_close_change`, `pr_hold`, `task_cancel`, `blocker_raise`, plus every-job tools. | Four exits from one job (`qa_reject`, `pr_hold`, `forge_close_change`, `blocker_raise`). | `pr_release` and `qa_rerun` not in the `qa_merge` allowlist (`mcp/registry.go:499`): QA can hold but not release or re-queue; no `forge_ci_retry` (re-runs are in code, `qa/cifailure.go`); template gives `head@qa` no `forge_write` (`store/template/company.json:21`). |
| **CEO** | plan_goal (27 tools), goal_recheck (28: `task_replan`, `mandate_close`, `goal_recheck_done`), blocker (`blocker_resolve`, `ask_human`, dependency tools), chat (20 tools); direction tools in every job. | `chat_priority` = `priority_send` handler (`mcp/registry.go:319-320`); three ways to ask the founder (`ask_human`, `chat_ask_founder`, `chat_propose_action` answer_ask); action cards duplicate direct tools (hold, replan, remove dependency, task note); `chat_task_result`/`chat_goal` overlap `task_get`. | No task reader outside the chat (`task_get` is head and worker only, `mcp/registry.go:383`); a blocker job cannot `task_replan` (`:489`, `:494`); `qa_rerun` in no allowlist, not even the chat's (`:503-504`). |
| **CFO** | `hire_decide` or `fire_decide`, memory search and write, 12 forge reads (15 tools, `on.hire_review.cfo.golden`). | none of note | No budget or cost reader; the forge reads are about 8.6 KB of schema a hiring decision does not need. |
| **CTO** | Everything a head has, plus `policy_get` and `policy_set` (`mcp/registry.go:189-195`). | – | Policy tools in no allowlist, although its role prompt says "You own model-tier policy and tool policy" (`supervisor/prompt.go:84`); only a priority job reaches them. |
| **Scout** | 10 tools (`on.none.scout.golden`): proposals, skills, `db_query`, `task_report`, memory, `message_send`. | `skill_*` shared with the CEO chat. | No forge read (`store/template/company.json:23`), though `proposal_submit` dedupes against open forge issues in code (`mcp/registry.go:217`); no CI log reader. |

#### Context cost of tool lists

Sizes of the checked-in goldens (indented JSON, so the wire size is a bit smaller; `git ls-tree -l` on
`backend/internal/mcp/testdata/tools_list/`). "on" = forge bound and every switch on; "off" = no forge, defaults.

| Session | Tools on / off | Bytes on / off |
|---|---|---|
| worker, engineering, `work` | 21 / 8 | 25,349 / 11,128 |
| scout, no job | 10 / 10 | 19,539 / 17,092 |
| head, `review` | 19 / 6 | 20,866 / 6,973 |
| head, `plan_mandate` | 27 / 14 | 32,496 / 19,675 |
| head of QA, `qa_merge` | 23 / – | 23,330 / – |
| CEO, `goal_recheck` | 28 / 16 | 26,697 / 18,077 |
| CEO, `chat` | 20 / 20 | 26,003 / 26,003 |
| CFO, `hire_review` | 15 / 3 | 12,377 / 3,757 |
| CEO, no job (largest) | 45 / 24 | 46,924 / 28,713 |

- The 12 forge reads cost about 8.6 KB (the difference between the CFO's on and off goldens), roughly 2,000 tokens at
  4 characters per token, in every non-chat job.
- The largest single entries are `task_create` (`mcp/registry.go:128-149`), `chat_propose_action` (`:353-374`),
  `skill_propose`/`skill_catalog` (`:239-256`) and `ticket_create` (`:308-318`).
- Per-job lists stay at 15-28 tools; the 40-46-tool lists appear only in no-job and priority sessions.
- Not counted: the DB table list in knowledge and scout briefs (`supervisor/dbquery_brief.go`), and the built-in Claude
  Code tools.

### 1.10 Observed weaknesses

- **One answer, many copies.** A blocker answer can live as `resolution_md`, as a founder answer repeated in every
  brief of the goal, as a `remember` memory, as a suggestion and as an earlier result quoting it; nothing links them.
  Dedup and consolidation act only on memories, behind switches.
- **Missing links.** The direction reaches only the scout (`supervisor/prompt.go:1865-1871`). Earlier results are found
  by keyword and limited to the department (`store/memory.go:604-620`). Only the newest blocker answer reaches the
  worker (`store/blockers.go:780`). Results do not link to the memories they produced; `memory_use` is the only trace,
  and only with citations on. Playbooks reach only planning briefs. Skill usage never feeds proposals in code.
- **Defaults.** With every switch off, an agent gets a legacy digest of the 60 newest rows and keyword search; task
  mode, path rules, citations, suggestions, consolidation, memory skills, `task_get`, findings and similar blockers are
  opt-in.
- **Context cost.** Independent caps (digest 4096, brief part flag 16384, notes 3000 runes, dependency summaries 600
  bytes, search hits 400 bytes) with no total; messages unbounded (`store/jobs.go:808-882`); a rule that does not fit
  is skipped, not shortened (`store/memory_digest_mode.go:258-278`); always-paid skill descriptions
  (`skillmarket/skillmarket.go:43-48`); forge reads in every job.

---

## 2. State of the art

Sources were read on 2026-11-29 and are listed under [Sources](#sources). Not re-checked since the previous version:
A2A, blackboard research and the arXiv approaches it rated (ACE, Mem0, Reflexion and others); those findings stand as
written on 2026-10-23.

### 2.1 What changed since 2026-10-23

1. **No new MCP revision.** 2026-07-28 is still the latest; the draft changelog lists only an OAuth reference update
   and restored `_meta` fields [S1][S4]. New details covered here: `ttlMs`/`cacheScope` on cacheable lists [S3] and
   the tool name rules [S2].
2. **Deferred tool loading is the default in Claude Code.** MCP tool search is "on by default" [S16], set by
   `ENABLE_TOOL_SEARCH` [S17]; the API's tool search tool is stable [S6].
3. **Repository bots have memory.** GitHub Copilot Memory became generally available on 2026-10-28, and "Copilot
   dreaming" is in public preview [S46]. Facts carry code citations, are checked against the current branch before
   use, are voted up or down, and expire after 90 days by default [S45].
4. **Background consolidation.** Devin consolidates a Git repository of notes in a daily "dreaming" session [S38];
   Codex writes memories in the background with separate extract and consolidation models [S32]; OpenAI's JS sandbox
   memory extracts notes and consolidates them into `MEMORY.md` [S28].
5. **Agent Skills are the common format.** Cursor [S35], Codex [S33], Devin [S39] and OpenHands [S40] read `SKILL.md`;
   Devin moved playbooks into skills, skills-only for new accounts since 2026-10-24 [S39]; Microsoft Agent Framework
   enables an `AgentSkillsProvider` by default [S29].
6. **Skill listings have budgets:** 1 % of the context window in Claude Code [S15], 2 % in Codex [S33].
7. **Scoped stores with decay-aware ranking:** CrewAI's single `Memory` class with path scopes and a recency half-life
   [S26]; Microsoft marks its older memory classes "deprecated for removal after December 31, 2026" [S29].
8. **Compaction is an API feature** (`compact-2026-09-04` on demand, `compact-2026-01-12` by threshold) [S9][S10];
   Claude Code documents what breaks its prompt cache [S18].

### 2.2 Memory: types, scope, retrieval, decay

| Product | Types | Scope | Retrieval | Decay / expiry |
|---|---|---|---|---|
| LangGraph | Thread-scoped short-term state; long-term JSON documents: semantic, episodic, procedural [S24] | Custom `namespace` plus key, across threads [S24] | `store.search(namespace, filter, query)` [S24] | None; advice to delete old checkpoints by cron [S25] |
| CrewAI | One `Memory` class replaces short-term, long-term, entity and external memory [S26] | Path scopes like `/agent/researcher`, read-only slices, `private` records [S26] | 0.5 × similarity + 0.3 × recency + 0.2 × importance [S26] | Recency `0.5^(age/30 days)` lowers rank only; near-duplicates (0.85) consolidated [S26] |
| Microsoft Agent Framework | Context providers with `before_run`/`after_run`; `FileMemoryProvider` [S29] | Stable `scope`, e.g. user id [S29] | Provider injects instructions or tools per call [S29] | Older classes deprecated after 2026-12-31 [S29] |
| OpenAI Agents SDK | Sessions are history, "not semantic memory" [S27]; JS sandbox memory extracts then consolidates [S28] | Session id; sandbox memory by `conversationId` or `groupId` [S27][S28] | Last N items; `memory_summary.md` in the prompt [S27][S28] | TTL on some session backends; no expiry for sandbox memory [S27][S28] |
| AG2 | Context variables, outside model input [S30] | `COPIED`, `LOCAL`, `SHARED` for delegation [S30] | Tools access them directly [S30] | No long-term memory on the pages read [S30] |
| Claude Code / Agent SDK | `CLAUDE.md`, auto memory, `.claude/rules/*.md`; all "context", hooks give hard guarantees [S14][S20] | Managed, user, project, local; rules with `paths:` load on matching files [S14] | Auto memory loads the first 200 lines or 25 KB of `MEMORY.md` [S14] | Not stated [S14] |
| Codex | `AGENTS.md` plus memories, a "helpful recall layer" [S31][S32] | Local per machine, off by default [S32] | Background extraction from idle chats, secrets redacted [S32] | None stated [S32] |
| Devin | Preferences, corrections, decisions, gotchas; Knowledge deprecated for skills [S37][S38] | Personal; a Devin Bot has shared memory [S38] | Git "memory drive", each bullet with `[source: <session>; added: <date>]` [S38] | Daily dreaming removes "stale notes that no session has used" [S38] |
| Cursor | Project, User, Team rules and `AGENTS.md`; no memory feature on the rules page [S36] | Team → Project → User [S36] | `alwaysApply`, `globs`, description, `@` mention [S36] | n/a |
| OpenHands | `AGENTS.md` plus skills; `paths` skills act as rules [S40] | Project → user → registry [S40] | `triggers` or `paths`, "injected once per conversation" [S40] | n/a |
| Aider | Repo map, no persistent memory [S43] | Repository | Graph ranking, 1k tokens by default [S43] | Rebuilt on change [S43] |
| GitHub Copilot Memory | Repository facts and user preferences [S45] | Same repository only; write access needed [S45] | Citations checked against the current branch before use [S45] | 90 days default (7-180), upvote resets, downvoted facts deleted [S45] |
| Renovate / Dependabot | No learned memory; config only [S50][S51] | Shared presets via `extends` [S50]; one `dependabot.yml` per repo [S51] | n/a | Versioned by tag [S50] |

**Patterns.** Learned memory is kept apart from written instructions (Claude Code [S14], Codex [S31]; Copilot says a
memory "should not be relied on as a rule that will always be followed" [S45]). Validity checks replace pure age
(Copilot citations and votes [S45], Devin pruning by non-use [S38]). Consolidation runs in the background [S24][S28]
[S32][S38][S46]. Each entry carries provenance [S38][S45].

### 2.3 Knowledge sharing between agents

- Shared scope or slice: CrewAI crews share memory unless an agent has its own; writing a read-only slice raises
  `PermissionError` [S26]. LangGraph shares by namespace [S24][S25]. AG2 `Scope.SHARED`, and "Sharing does not provide
  synchronization" [S30].
- Versioned files: Claude Code shares `CLAUDE.md`, rules and skills in the repository [S14][S20]; Codex merges
  `AGENTS.md` from the root down up to 32 KiB [S34]; Cursor Team Rules rank above project rules [S36]; Renovate shares
  presets pinned by tag [S50].
- Copilot shares one repository memory across cloud agent, code review, CLI and Autofix, and reads
  `.github/copilot-instructions.md`, `.github/instructions/**`, `AGENTS.md`, `CLAUDE.md` and `GEMINI.md`
  [S45][S47][S49].
- **Pattern:** must-hold knowledge is shared as versioned files; learned memory is personal (Devin, Codex) or bound to
  one repository (Copilot). No product shares learned memory across repositories without a human step; Copilot
  dreaming opens a pull request for instruction or skill changes [S46].

### 2.4 MCP tool design

- **Specification 2026-07-28** [S1][S2][S5]: stateless, no `initialize`; `tools/list` must not vary per connection but
  may vary by authorization; servers should return tools in a deterministic order; results carry a `resultType`; a tool
  may return `input_required`; tasks moved to an extension.
- **Cacheable lists** [S3]: `ListToolsResult` has `ttlMs` (0 = immediately stale) and `cacheScope` (`public` or
  `private`).
- **Names** [S2]: 1-128 characters of `A-Z a-z 0-9 _ - .`, unique per server. Stateful tools should return a handle and
  state its lifetime [S2].
- **Annotations** [S3]: `readOnlyHint` (default false), `destructiveHint` (true), `idempotentHint` (false),
  `openWorldHint` (true); clients must treat them as untrusted unless the server is trusted [S2][S3]. In practice,
  Copilot code review uses only `readOnlyHint: true` tools, and the cloud agent uses MCP tools without asking [S48].
- **Structured output** [S2]: with an `outputSchema`, servers must return conforming `structuredContent` and should also
  return the JSON as text; schemas default to JSON Schema 2020-12 [S3]. Execution errors are results with
  `isError: true` [S2].
- **Deferred loading:**

  | Product | Mechanism | Numbers | Source |
  |---|---|---|---|
  | Claude API | `defer_loading: true` plus regex or BM25 tool search | Up to 10,000 tools, 5 results per search; "Keep your 3–5 most frequently used tools non-deferred"; worth it from 10 tools or 10k tokens | [S6] |
  | Claude Code / Agent SDK | `ENABLE_TOOL_SEARCH`: unset/`true` on, `auto` at 10 % of context, `auto:N`, `false`; `alwaysLoad` exempts a server | Up to five tools per search; under ~10 tools upfront is "typically faster" | [S16][S17] |
  | Microsoft Agent Framework | `extend_tools` per invocation | – | [S29] |
  | Copilot cloud agent | Static `tools` allowlist | – | [S48] |

  In Claude Code, adding or removing an MCP server breaks the prompt cache only when tools are loaded upfront [S18].
- **Tool count vs accuracy:** "Claude's ability to pick the right tool degrades once you exceed 30–50 available tools"
  [S6]; five servers with 58 tools take about 55K tokens, and tool search raised accuracy from 49 % to 74 % (Opus 4) and
  79.5 % to 88.1 % (Opus 4.5) with 85 % fewer definition tokens (vendor numbers) [S7]. RAG-MCP reports 43.13 % vs
  13.62 % selection accuracy [S52]; semantic discovery over 121 tools reports 99.6 % fewer tool tokens at 97.1 % hit rate
  [S53]; MCP-Atlas finds "63.3% of diagnosed failures are cognitive rather than tool-call related" [S54].

### 2.5 Skills

- **Format** [S22][S23]: `SKILL.md` with required `name` (1-64, lowercase, matches the directory) and `description`
  (1-1024 characters); optional `license`, `compatibility`, `metadata`, `allowed-tools`; folders `scripts/`,
  `references/`, `assets/`. Progressive disclosure in three tiers: metadata (~100 tokens) at start, body (under 5,000
  tokens, under 500 lines) on activation, resources as needed [S22][S13].
- **Implementations:**

  | Product | Selection | Listing budget | Source |
  |---|---|---|---|
  | Claude Code | Model invokes by description; `disable-model-invocation`, `user-invocable`, `paths` | 1 % of context; descriptions cut at 1,536 characters; least-invoked lose descriptions first; re-attached after compaction up to 5,000 tokens each, 25,000 total | [S15] |
  | Claude Agent SDK | Filesystem only, via `settingSources` | – | [S20][S21] |
  | Codex | Implicit by description or `$`/`/skills`; `allow_implicit_invocation: false` | 2 % of context or 8,000 characters; capped at 10,000 tokens | [S33] |
  | Cursor | Agent decides; `paths`; reads `.claude/skills` and `.codex/skills` too | – | [S35] |
  | Devin | `triggers: ["user", "model"]`; playbooks migrate to skills | – | [S39] |
  | OpenHands | Catalog then invoke; `triggers`, `paths` | – | [S40] |

- **Patterns:** skills replace older stores (Devin Knowledge and playbooks [S37][S39], Cursor dynamic rules [S35]);
  path-scoped activation is common [S15][S35][S40]; only name plus description is always paid, under a budget
  [S15][S33].

### 2.6 Context cost

- **Prompt caching:** Claude API prefix order `tools`, `system`, `messages`; up to 4 breakpoints; TTL 5 minutes or 1
  hour; writes 1.25× or 2×, reads 0.1× (0.05× for Opus 5.5 and Sonnet 5.5); changing tool definitions invalidates the
  whole cache [S8]. Claude Code breaks its cache on model switch, fast mode toggle, adding an upfront MCP server,
  compaction and upgrade, but not on file edits, skill invocations or subagents [S18]. OpenAI caches from 1,024 tokens,
  TTL 30 minutes or 12 hours [S55]. Aider caches system prompt, read-only files and repo map in order [S44].
- **Compaction and context editing:** server-side compaction replaces older turns with a summary [S9]; the threshold
  default is 150,000 input tokens, at least 50,000 [S10]; context editing clears old tool results and invalidates cached
  prefixes [S11]; the memory tool is client-side under `/memories` [S12]. In Claude Code compaction is a separate paid
  request and `/rewind` is cheaper [S19]. OpenHands' condenser claims "Up to 2x reduction in per-turn API costs" [S41]
  at 54 % vs 53 % solved [S42].
- **Fixed instruction costs are capped:** Codex 32 KiB of `AGENTS.md` [S34]; Devin 16 KiB per `AGENTS.md` [S56]; Claude
  Code auto memory 200 lines or 25 KB, `CLAUDE.md` "under 200 lines" [S14]; `MAX_MCP_OUTPUT_TOKENS` 25,000 [S16].

### 2.7 Comparison with Runa

| Topic | Practice | Runa today (section 1) |
|---|---|---|
| Memory store | Scoped stores [S24][S26], learned memory apart from instructions [S14][S31] | Four scopes, three kinds; rules double as instructions; `enforced_by` links a rule to a test (§1.2) |
| Validity | Citations checked against the branch, use-based expiry, votes [S45] | Fact TTL by non-use; merge review flags memories naming changed files; `paths` globs never checked against files (§1.2) |
| Consolidation | Background, daily [S38][S46] | Idle-time consolidation behind `memory.consolidate`, once a day per scope (§1.2) |
| Provenance | Source and date per entry [S38] | `source_task_id` stored, not shown in the digest line (§1.2) |
| Ranking | Similarity + recency + importance [S26] | Path +100, term +1, citation bonus; no recency term (§1.2) |
| Tool loading | Deferred by default, 3-5 core tools always loaded [S6][S16] | Per-job allowlists of 15-28 tools; no tool-search option set (§1.9) |
| Structured output | `outputSchema` + `structuredContent` [S2] | Only `task_get` has an output schema (`mcp/registry.go:383`) |
| Skills | `SKILL.md`, listing budget 1-2 % [S15][S33] | Marketplace, own and memory skills with token estimates and auto-disable (§1.4) |
| Instruction changes | Proposed as pull requests [S46] | Memories and founder-published skills; no PR path for rules (§1.2, §1.4) |

### 2.8 Limits of section 2

- Long pages were cut at about 40,000 characters; facts past the cut came from an automatic summary: Claude Code memory
  [S14], skills [S15] and MCP [S16] (the `ENABLE_TOOL_SEARCH` values come from [S17]); prompt caching [S8]; context
  editing [S11]; OpenAI sessions [S27] and sandbox memory [S28]; Codex skills [S33]; OpenAI prompt caching [S55];
  Dependabot options [S51].
- The agentskills.io adopter showcase did not render; adopters are taken from their own docs. AG2 long-term memory and a
  Cursor memory feature were not found on the pages read.
- Accuracy and token numbers are the vendors' or authors' own, not measured for Runa.
- A search snippet said Copilot memories expire after 28 days; the docs say 90 days by default, and 28 days is chat data
  retention for Actions-based sessions [S45].

---

## 3. Gaps and recommendations

Ranked by impact on unattended operation first (a stuck state that only a person or a priority job can clear), then by
cost per session. Size: S = under a day, M = up to a week, L = longer.

**Direction points.** The direction document is not in the repository (it is stored in `direction_version`,
`store/direction.go:12-13`), so this table uses the D numbering of the previous report, which read this company's
version 4 (2026-10-17). That report quotes: **D1** "blocker loops … are Runa's problem" (no founder effort); **D7** "No
wasted sessions, retries or repeated work"; **D8** visible state; **D11** "better handoffs; shared context; less
duplicate work; clearer blockers and answers". It uses **D3** for deterministic, code-first measures without quoting
the text. No other points are used here.

| Rank | Gap | Current state | Target state | Evidence | Size | D |
|---|---|---|---|---|---|---|
| 1 | Role tools unreachable from the role's own jobs | `policy_get`/`policy_set`, `pr_release`, `qa_rerun`, `priority_send`, `memory_suggestion_decide` and 7 forge writes are in no job allowlist; the CTO prompt says it owns policy; QA can hold a PR but not release or re-queue it; a stuck task in a blocker job cannot be re-planned. | Each role's allowlist holds the tools its prompt names: policy tools in the CTO's plan_mandate and blocker jobs, `pr_release` and `qa_rerun` in `qa_merge`, `task_replan` in the CEO's blocker job. A test pins "every tool a role prompt names is in one of that role's job lists". | `mcp/registry.go:483-505`, `:189-190`, `:297-300`, `:489`, `:494`, `:499`; `supervisor/prompt.go:84`; goldens `on.plan_mandate.head_engineering.golden` | S | D1, D8 |
| 2 | Blocker answers reach the worker one at a time and rarely become memory | `BlockerNote` passes only the newest resolved blocker; earlier answers of the same task need `task_get` or the founder block; `remember` is optional and a founder-answered resolve gets only a hint. | The worker brief lists every resolved blocker of the task and its predecessors, capped like task notes. A founder-answered `blocker_resolve`/`blocker_escalate` without `remember` is refused unless it gives `remember: ""` with a reason (previous measure 5, step 2). | `store/blockers.go:780`; `supervisor/prompt.go:1019-1021`; `mcp/registry.go:200-203`; `mcp/tools_messages.go:64-67` | S | D1, D11 |
| 3 | The CEO cannot read tasks outside the chat | `task_get` is head and worker only; `chat_task_result` and `chat_goal` are chat only; in a blocker or goal_recheck job the CEO decides without the full result. | `task_get` for duty `ceo` in non-chat jobs, with company-wide visibility like `memory_search` gives the CEO; `chat_task_result` reads through the same accepted-result rule. | `mcp/registry.go:344`, `:383`; `store/task_get.go:49-56`, `:204-221`; `store/task_result.go:75-88` | S | D1, D8 |
| 4 | Knowledge features off by default | Legacy digest, and `task_get`, citations, suggestions, consolidation, memory skills, findings and similar blockers all opt-in; a new company gets the 60 newest rows and keyword search. | Defaults set by evidence: each switch whose before/after block in the knowledge flow panel shows no harm becomes default on; a switch with no effect is removed with its code. | `store/memory_digest_mode.go:28-39`; `store/task_get.go:12`, `:19`; `store/settings_memory_suggest.go:7`, `:14`; `store/settings_memory_consolidate.go:7`; `store/memory_skills.go:48-53`; `store/blockers_similar.go:5-17`; `store/knowledge_flow_experiments.go:65` | M | D7, D11 |
| 5 | Forge reads paid in every non-chat job; tool loading not chosen on purpose | 12 forge reads (about 8.6 KB, ~2,000 tokens) in every job, including CFO hire and fire reviews and head reviews; Runa sets no `ENABLE_TOOL_SEARCH` or `alwaysLoad`, so behaviour follows Claude Code's default. | Forge reads only in jobs that use them (work, qa_merge, plan_goal, blocker); `ENABLE_TOOL_SEARCH` set explicitly in the session env, with a small always-loaded core (`task_report`, `memory_search`, `message_send`) per [S6][S17]; cache-read share per job kind measured before and after. | `mcp/registry.go:454`, `:461-462`, `:492`, `:500-501`; goldens `on/off.hire_review.cfo.golden`; [S6][S16][S17][S18] | S | D7 |
| 6 | No total budget for the first message | Digest 4096 bytes, brief parts only flagged above 16 KiB, founder answers of the whole goal in every brief, messages and notes with no length limit before rendering. | One first-message budget with a share per part; parts over budget are cut with a pointer (`task_get`, `memory_search <id>`), not only flagged; message bodies capped at write time. | `store/memory.go:765`; `supervisor/brief_budget.go:9-11`, `:26-30`; `store/blockers.go:895-900`; `store/jobs.go:808-882`; `store/task_note.go:108` | M | D7 |
| 7 | Scout cannot see the forge | The scout's policy has no `forge_read`, so it cannot check open issues, PRs or CI before proposing; `proposal_submit` dedupes against forge issues only afterwards, in code. | `forge_read` in the scout's default policy (reads only, matching its read-only charter). | `store/template/company.json:23`; `mcp/registry.go:217`; `supervisor/prompt.go:85` | S | D7 |
| 8 | Memories are not validated against the code | `paths` globs are never checked against the repository; code keeps every paths suggestion, so a wrong glob is kept; validity is judged by age and merge review only. | Like Copilot's citation check [S45]: a memory whose globs match no file at the default branch is flagged for review and not shown; a `violated` verdict counts as a downvote toward review. | `store/memory_paths_backfill.go:10-14`, `:101-109`; `supervisor/memory_suggestion_oneshot.go:16-27`; `store/memory_use.go:62-65`; [S45] | M | D7, D11 |
| 9 | The direction document reaches only the scout | Workers, heads and planners never see it; `direction_get` is CEO only; planners see only the CEO's reading of it in specs. | The current direction (or its point list) in the `plan_goal` and `plan_mandate` briefs, within the first-message budget of rank 6. | `supervisor/prompt.go:1865-1871`; `mcp/registry.go:234-237` | S | D11 |
| 10 | Heads cannot change or ask about a task in place | No tool edits a task's spec or acceptance (withdraw and re-create instead); no queue listing; review jobs have no `message_send`, so a question means a reject. | A `task_update` for spec and acceptance of an unclaimed task in plan_mandate; `message_send` with `task_id` in review. | `mcp/registry.go:128`, `:271`, `:492` | M | D7 |
| 11 | Earlier results found by keyword and department only | The digest's "earlier result" lines come from FTS over summaries in the caller's department; files, goals and dependencies play no part. | Rank results that share `task_file` paths or the goal above keyword hits; show other departments' results that touched the same files. | `store/memory.go:604-620`, `:633-636`; `store/digest_files.go:13-47` | M | D11 |
| 12 | Digest lines carry no age and ranking has no recency term | `source_task_id` and `created_at` are stored, but the line shows neither; task-mode ranking scores path, terms and citations only. | Show the source date in each digest line; add a small recency term to `ruleRelevance` (CrewAI uses a 30-day half-life [S26]). | `store/memory_digest_mode.go:126-145`; `store/memory.go:1006-1015`; [S26][S38] | S | D11 |
| 13 | Structured output only for `task_get` | `task_get` is the only registry entry with an output schema; protocol negotiation already exists. | `outputSchema` and `structuredContent` for `memory_search` and `db_query`, keeping the JSON text block [S2]. | `mcp/registry.go:383`; `mcp/protocol.go:11`, `:42-48`; [S2][S3] | M | D8 |
| 14 | Two readers disagree on a task's result | `task_get` shows only the accepted result; `chat_task_result` falls back to the newest result of any status. | One store reader for both, with the status shown. | `store/task_get.go:204-221`; `store/task_result.go:75-88` | S | D8 |
| 15 | Dependency tools take one item per call | `task_dep_add` and `goal_depend_add` take one dependency per call (rated low value before). | Optional list form, all or none, like `task_create`. | `mcp/registry.go:278`, `:284` | S | D7 |

**Order.** Ranks 1-3 remove stuck states that today need a priority job or a person and are small. Rank 4 decides
which of the many switches become the default and is where most knowledge-flow gain sits. Ranks 5-6 cut fixed tokens
in every session. Ranks 7-15 improve quality or cost at the margin.

**Not recommended** (unchanged from the previous version): graph memory (Zep/Graphiti), MemGPT-style paging, A2A as a
wire protocol and a trained skill curator (SkillOS) still do not fit one binary with one SQLite store; a grep over
`backend/` finds none of them.

---

## 4. Previous recommendations

Status of the 8 recommendations of the 2026-10-23 version (its §4.2), judged on `9bca21cc` from code and git history.
"Done" means built; whether a switch is on, or had the effect its "Verify" line expected, needs the database and is not
checked here. Merge request numbers (`!N`) are GitLab merge requests named in the merge commits.

**Count: 5 done, 2 changed, 1 still open, 0 obsolete.**

| # | Recommendation | Status | Evidence |
|---|---|---|---|
| 1 | Experiment: clip digest rules after the top 3 to 160 characters plus the short id (`memory_digest_rule_clip`) | done (experiment) | Issue #639, `!681`, merge `07ee3221`. `store/memory_digest_clip.go:14` (key), `:20` (3 whole), `:23` (160), `:49` `clippedRuleText`; used at `store/memory_digest_mode.go:258-266`; revert `api/settings_revert.go:408-413`. The budget was also addressed by a per-company budget for work and review (Issue #752, `store/memory_digest_bytes.go:19`, `:32`) and memory skills (Issue #755). The default stays `DigestBytes = 4096` (`store/memory.go:765`). |
| 2 | Stale `inform` to a named agent becomes a role fact in the recipient's scope; requests stay listed | done (requests part went further) | Issue #643, `!685`, merge `aa424deb`; follow-up `!692`, merge `f6c49935`. `store/role_tips.go:41` `ConvertStaleRoleTips`, `:51-52` (role or named recipient), `:78`; called at `orch/orch.go:1203`. Stale requests are now forwarded to the recipient's head (Issue #682, `!735`, `store/message_forward.go:161`, `orch/orch.go:1210`); Issues #707 and #725 extended it. |
| 3 | Experiment: code decides clear paths suggestions (`memory.paths_auto_decide`, globs checked against the default branch) | changed | No key `paths_auto_decide` in `backend/`; `store/memory_paths_backfill.go:45`, `:123` do not check repository files. Issue #874 (`!1033`, merge `0826b6d5`, 2026-11-18) moved suggestion decisions into code: paths suggestions are kept with no model turn, old ones dropped, the rest go to one economy turn (`supervisor/memory_suggestion_oneshot.go:16-27`). The goal (no head turns on trivial paths decisions) is met; the "drop when no glob matches" rule was not built, so a wrong glob is kept (section 3, rank 8). |
| 4 | Citation nudge: a done `task_report` without `used_memories` gets the digest ids once | changed | Built as Issue #641 (`!683`, merge `ea217b4c`), extended by Issue #654; replaced by Issue #874 ("require used_memories, drop the citation nudge"). `mcp/memory_citations.go:19` (required, `[]` allowed), `:55` (in `required`), `:60-66`; enforced at `mcp/tools_tasks.go:75`. The nudge is enforced by the schema now. `memory_cite` (`mcp/memory_citations.go:135-152`) adds late citations. |
| 5 | Blocker answers become memory: after 7 days with `memory.auto_suggest`, refuse a founder-answered resolve without `remember` | still open | `remember` is optional: `mcp/registry.go:202-203` (only `note` required), `mcp/memory_write.go:12-16`; `mcp/tools_messages.go:64-67` adds only `rememberHint`. Related work: Issue #671 (daily cap), Issue #674 (similar resolved blockers on raise, `mcp/blocker_similar.go:9-12`), Issue #735 (reflection drafts). Carried into section 3, rank 2. |
| 6 | Write-time lint for history-laden rules and the prompt sentence "Do not file dated status messages as facts." | done (experiment, extended) | Issue #640, `!682`, merge `a9153a96`. Sentence at `supervisor/prompt.go:115`, pinned by `supervisor/digest_test.go:52-53`. Lint `store/memory_write_lint.go:19` (key `memory_write_lint`, not `memory.write_lint` as proposed), `:35` (300 runes), `:101`. Extended by Issue #676 (series, `store/memory_write_lint_series.go`) and Issue #734 (strict mode, `store/memory_write_lint.go:49-71`). |
| 7 | Experiment: optional memory `title` (at most 60 characters) in the catalog line, migration with down | done (experiment) | Issue #645, `!687`, merge `9ba328fa`. Migration `store/migrations/135_memory_title.sql`; `store/memory_titles.go:9-22` (key `memory_titles`); catalog `store/memory_digest_mode.go:392-394`; tool argument `mcp/memory_titles.go`; backfill Issue #656 (`store/memory_titles_backfill.go`). |
| 8 | Knowledge flow panel: before/after block per experiment switch | done | Issue #644, `!686`, merge `6b1e5bc2`. `store/knowledge_flow.go:60` (`Experiments`), `:238`, `:338`; `store/knowledge_flow_experiments.go:65` `flowExperiments`; later extended to memory skills (Issue #755) and session effort. Whether each experiment was then judged is a database question (section 3, rank 4). |

**Open rests carried by that version from the first report and its gap list:**

| Item | Status now | Evidence |
|---|---|---|
| First report measure 4: prompt sentence against dated status facts | done | `supervisor/prompt.go:115` (Issue #640) |
| First report measure 8: undelivered messages reach their recipients | done | row 2 above |
| First report measure 13 / gap 2.3.1 #1: batch `task_dep_add`, `goal_depend_add` | still open (by choice) | `mcp/registry.go:278`, `:284`; section 3, rank 15 |
| First report measures 7, 9, 10, 11: experiments to be judged | done (instrument built) | row 8 above |
| Gap: no read tool for goals, events, PR state beyond `task_get` | still open | `mcp/registry.go:461-462`; forge reads cover PR state where a forge is bound |
| Gap: `db_query` only for scout and knowledge | still open | `mcp/server.go:155-163` |
| Gap: stale memory suggestions | done | Issue #626; now also expired by code (`supervisor/memory_suggestion_oneshot.go:21-22`) |
| Gap: caller errors filed as `internal` | done | Issues #677 (`!730`) and #737 (`!799`) |
| Gap: job-scoped `task_accept` makes agents guess the task id | done | Issue #642; `supervisor/prompt.go:942` |
| Gap: no way to look up a settled blocker | changed | `blocker_raise` answers an already resolved blocker (`mcp/tools_messages.go:40-41`) and lists similar ones (Issue #674); `BlockerNote` still returns only the latest (`store/blockers.go:780`) |
| Gap: no `describe` or column search in `db_query` | still open (eased) | `noSuchColumnHint` lists real columns (`mcp/dbquery.go:103`, `:120`) |
| Gap: output schemas for one tool only | still open | `mcp/registry.go:383`; negotiation added by Issue #675 (`mcp/protocol.go:11`, `:42-48`); section 3, rank 13 |
| Gap: cross-department task reading bounded | still open (by design) | `store/task_get.go:40`; the refusal explains why (Issue #876, `mcp/task_get.go:79`) |
| Not recommended: graph memory, MemGPT paging, A2A wire protocol, trained skill curator | still not adopted | no match for `graphiti`, `memgpt`, `a2a` or `skillos` in `backend/*.go` |

**Pattern.** As after the first report, most measures were built on the day the report merged (Issues #639 to #645,
2026-10-23); later issues (#671, #673, #676, #734, #735, #752, #755, #874) extended or reshaped them. The next step is
to judge the switches by their effect (section 3, rank 4), not to repeat the build status.

---

## Sources

All accessed **2026-11-29**. Internal evidence is the repository at `9bca21cc` as cited in the text.

**MCP**

- S1: MCP specification 2026-07-28, Key changes — <https://modelcontextprotocol.io/specification/latest/changelog>
- S2: MCP specification 2026-07-28, Tools — <https://modelcontextprotocol.io/specification/2026-07-28/server/tools>
- S3: MCP schema 2026-07-28 (`ToolAnnotations`, `Tool`, `CacheableResult`) —
  <https://raw.githubusercontent.com/modelcontextprotocol/modelcontextprotocol/main/schema/2026-07-28/schema.ts>
- S4: MCP draft changelog — <https://modelcontextprotocol.io/specification/draft/changelog>
- S5: MCP blog, 2026-07-28 release — <https://blog.modelcontextprotocol.io/posts/2026-07-28/>

**Anthropic platform**

- S6: Tool search tool — <https://platform.claude.com/docs/en/agents-and-tools/tool-use/tool-search-tool>
- S7: Advanced tool use (2025-11-24) — <https://www.anthropic.com/engineering/advanced-tool-use>
- S8: Prompt caching — <https://platform.claude.com/docs/en/build-with-claude/prompt-caching>
- S9: Compaction — <https://platform.claude.com/docs/en/build-with-claude/compaction>
- S10: Compaction at a token threshold — <https://platform.claude.com/docs/en/build-with-claude/compaction-threshold>
- S11: Context editing — <https://platform.claude.com/docs/en/build-with-claude/context-editing>
- S12: Memory tool — <https://platform.claude.com/docs/en/agents-and-tools/tool-use/memory-tool>
- S13: Equipping agents for the real world with Agent Skills (2025-10-16) —
  <https://www.anthropic.com/engineering/equipping-agents-for-the-real-world-with-agent-skills>

**Claude Code and Claude Agent SDK**

- S14: Claude Code, Memory — <https://code.claude.com/docs/en/memory>
- S15: Claude Code, Skills — <https://code.claude.com/docs/en/skills>
- S16: Claude Code, MCP — <https://code.claude.com/docs/en/mcp>
- S17: Agent SDK, Tool search — <https://code.claude.com/docs/en/agent-sdk/tool-search>
- S18: Claude Code, Prompt caching — <https://code.claude.com/docs/en/prompt-caching>
- S19: Claude Code, Costs — <https://code.claude.com/docs/en/costs>
- S20: Agent SDK, Claude Code features — <https://code.claude.com/docs/en/agent-sdk/claude-code-features>
- S21: Agent SDK, Skills — <https://code.claude.com/docs/en/agent-sdk/skills>

**Agent Skills**

- S22: Agent Skills specification — <https://agentskills.io/specification>
- S23: Agent Skills overview — <https://agentskills.io/>

**Frameworks**

- S24: LangGraph, Memory — <https://docs.langchain.com/oss/python/langgraph/memory>
- S25: LangGraph, Persistence — <https://docs.langchain.com/oss/python/langgraph/persistence>
- S26: CrewAI, Memory — <https://docs.crewai.com/en/concepts/memory>
- S27: OpenAI Agents SDK (Python), Sessions — <https://openai.github.io/openai-agents-python/sessions/>
- S28: OpenAI Agents SDK (JS), Sandbox agent memory —
  <https://openai.github.io/openai-agents-js/guides/sandbox-agents/memory>
- S29: Microsoft Agent Framework, Context providers —
  <https://learn.microsoft.com/en-us/agent-framework/agents/conversations/context-providers>
- S30: AG2, Context variables — <https://docs.ag2.ai/docs/user-guide/context/variables/> (also read: the agents guide,
  <https://docs.ag2.ai/docs/user-guide/agents>)

**Coding agents**

- S31: Codex, Customization overview — <https://learn.chatgpt.com/docs/customization/overview>
- S32: Codex, Memories — <https://learn.chatgpt.com/docs/customization/memories?surface=app>
- S33: Codex, Build skills — <https://learn.chatgpt.com/docs/build-skills>
- S34: Codex, AGENTS.md — <https://learn.chatgpt.com/codex/agent-configuration/agents-md>
- S35: Cursor, Agent Skills — <https://cursor.com/docs/skills>
- S36: Cursor, Rules — <https://cursor.com/docs/context/rules>
- S37: Devin, Knowledge (deprecated) — <https://docs.devin.ai/product-guides/knowledge>
- S38: Devin, Memory — <https://docs.devin.ai/product-guides/memory.md>
- S39: Devin, Skills — <https://docs.devin.ai/product-guides/skills.md>
- S40: OpenHands, Skills — <https://docs.openhands.dev/overview/skills>
- S41: OpenHands SDK, Context condenser — <https://docs.openhands.dev/sdk/guides/context-condenser>
- S42: OpenHands blog, Context condensation (2025-04-09) —
  <https://openhands.dev/blog/openhands-context-condensensation-for-more-efficient-ai-agents>
- S43: Aider, Repository map — <https://aider.chat/docs/repomap.html>
- S44: Aider, Prompt caching — <https://aider.chat/docs/usage/caching.html>

**CI bots**

- S45: GitHub Docs, Copilot Memory — <https://docs.github.com/en/copilot/concepts/agents/copilot-memory>
- S46: GitHub Changelog, GitHub intelligence (2026-10-28) —
  <https://github.blog/changelog/2026-10-28-github-intelligence-puts-your-code-context-and-history-to-work>
- S47: GitHub Docs, About Copilot in the cloud (coding agent) —
  <https://docs.github.com/en/copilot/concepts/agents/coding-agent/about-coding-agent>
- S48: GitHub Docs, Configure MCP servers for your repository —
  <https://docs.github.com/en/copilot/how-tos/use-copilot-agents/coding-agent/extend-coding-agent-with-mcp>
- S49: GitHub Docs, Custom instructions support —
  <https://docs.github.com/en/copilot/reference/custom-instructions-support>
- S50: Renovate, Shareable config presets — <https://docs.renovatebot.com/config-presets/>
- S51: GitHub Docs, Dependabot options reference —
  <https://docs.github.com/en/code-security/dependabot/working-with-dependabot/dependabot-options-reference>

**Research and other providers**

- S52: RAG-MCP (arXiv 2505.03275) — <https://arxiv.org/abs/2505.03275>
- S53: Semantic Tool Discovery for MCP (arXiv 2603.20313) — <https://arxiv.org/abs/2603.20313>
- S54: MCP-Atlas (arXiv 2602.00933) — <https://arxiv.org/abs/2602.00933>
- S55: OpenAI API, Prompt caching — <https://developers.openai.com/api/docs/guides/prompt-caching>
- S56: Devin, AGENTS.md — <https://docs.devin.ai/onboard-devin/agents-md.md>
