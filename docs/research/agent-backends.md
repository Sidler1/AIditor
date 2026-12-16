# Agent backends: what Runa needs from the Claude CLI, the alternatives, and a backend interface

- **Date:** 2026-11-30.
- **Checked against:** default branch `main` at commit `b5c5a92584e41db9f15bc19c185d741e51ca04fa` ("Merge branch
  'runa/runa-0a0a32/goal-221d6e20' into 'main'"). This is the newest `main` merged into this goal's branch. The
  code part was first written against `abb00e3469f7c2d88453395b4cfd98beee522148`. Between the two commits only
  frontend files and `docs/features/goals.md` changed, no backend file. Every file:line below was checked again
  by reading the code at `b5c5a925`.
- **Method:** the code was read with git, grep and read only. No `runa.db`, no `db_query`, no local Runa API, and
  nothing was run. No candidate tool was installed or run. Every external claim cites a source key such as [C1].
  §6 lists the full URLs with access dates. A † marks a fact taken from a summary of a truncated page rather than
  verbatim text; check it before relying on it.
- **Paths:** `internal/` means `backend/internal/`, `cmd/` means `backend/cmd/`. A bare `:<line>` repeats the file
  named last.
- **Context:** company decision f4a645de says Runa should support several agent backends, with Claude as the
  default. Backend-specific features are allowed but must be listed in a support matrix. Rule fd2dac31 says no
  task may stay stuck for good.

**In short.** Wrap the **OpenAI Codex CLI** first, behind a backend interface that keeps Claude as the default.
**`agy` (Antigravity CLI) is feasible: yes**, but only with a Gemini API key or Google Cloud credentials, never a
personal Google login, and only inside Runa's own process sandbox. It is not the first choice. **Aider cannot work
at all**, because it has no MCP client and so cannot call `task_report`. A Runa-owned loop on the model APIs
(Anthropic first) is the medium-term option. §5 gives the reasons.

## 1 Current state: every Claude CLI dependency

One function, `supervisor.run` (`internal/supervisor/supervisor.go:195-1018`), starts every task session, decodes
its stream and books its cost. A second, smaller launcher for one-shot calls is `openEconomySession` in
`internal/supervisor/consolidate.go:478-633`, and `playbook_induce.go:367-380` has a copy of it. The Claude
specifics around these launchers spread into `sandbox`, `store`, `orch`, `mcp`, `breaker`, `pricing`,
`skillmarket` and `cmd/runa`: settings JSON keys, built-in tool names, hook event names, the `mcp__runa__` prefix,
model ids, result fields and limit texts.

### 1.1 Session start and resume

- **Binary and preflight.** `claudecli.DefaultBinary = "claude"` (`internal/claudecli/claudecli.go:31`). The
  supervisor falls back to it too (`internal/supervisor/supervisor.go:196-198`). Before any claim, `claudecli.Check`
  runs `claude --version` (`internal/claudecli/claudecli.go:95`), parses "2.1.259 (Claude Code)" (`:123-133`) and
  refuses anything older than `MinClaudeVersion = "2.1.259"` (`:24`). That minimum exists for the
  `--permission-prompts` flag (`:28`). A success is cached per path, mtime and size; a failure is checked again
  (`:189-225`). The orchestrator claims nothing while the check fails (`internal/orch/orch.go:78`). The result shows
  in `/api/version` as `claude_ok` (`internal/api/version.go:24-25`).
- **Command line of a task session** (`internal/supervisor/supervisor.go:402-412`):
  `claude -p --output-format stream-json --input-format stream-json --include-partial-messages --verbose
  (--session-id|--resume) <id> --model <model> --permission-mode dontAsk --permission-prompts none
  --tools <list> --allowedTools <rules> --settings <run>/settings.json --mcp-config <run>/mcp.json
  --strict-mcp-config --setting-sources "" --append-system-prompt-file <run>/role.md`. Added to it: `--plugin-dir`
  once or twice (`:413-418`), `--max-budget-usd` when a cap applies (`:419-421`) and `--effort` (`:422`).
- **Session ids.** Runa picks the id itself: `store.NewID()` for a fresh session, the agent's stored `SessionID` for
  a resume (`:255-259`). `sessionFlag` turns it into `--session-id` or `--resume` (`:1541-1546`). The same id names
  the run directory `<data>/run/<id>` (`:276`), the raw log, and the `RUNA_SESSION_ID` given to the MCP server
  (`:285`).
- **When to resume.** `Config.Resumable` (`:156-163`) allows it only for a lasting agent with a role card and a
  stored session id, whose last context is below `DefaultResumeTokenLimit = 120000` (`:148`), with resume not
  switched off (`NoResume`, `:45`) and no failed resume of that agent in this process (`:136-145`). A paced or
  tier-stepped session never resumes (`:255`). After the run the session is saved, or dropped after a dead resume or
  a cancelled goal (`:939-948`; `internal/store/store.go:489`).
- **A session belongs to a model.** A tier change clears `session_id` when the model changes
  (`internal/store/tier.go:65-74`). `StartAgent` records `session_model` and keeps the id only for the same model
  (`internal/store/work.go:548`). Reading an agent hides a session of another model (`internal/store/store.go:476`).
- **Failed resume.** A resumed run whose result is `error_during_execution` with `num_turns` 0 means the stored
  conversation is missing (`internal/supervisor/supervisor.go:926-932`). `Run` then marks the agent, clears the
  session and starts fresh in the same call, without using up an attempt (`:183-191`).
- **First message and later messages.** The brief (memory digest, priority messages, run brief) is written as one
  stream-json user message on stdin (`:571-575`). Chat turns with images add image blocks (`:569-571`). Breaker
  steer and constrain notes are later user messages on the same stdin (`:672-673`). Stdin is closed on the `result`
  line, which lets the CLI exit (`:748-749`).
- **System prompt.** The role prompt goes to `<run>/role.md` and is passed with `--append-system-prompt-file`
  (`:288`, `:292`, `:411`).
- **Worktrees.** The CLI's working directory is `tools.Dir` (`:424`). `planTools` sets it to the agent's workspace
  (`internal/supervisor/tools.go:150`) and, for goal work, to the goal worktree (`:285`, `:322`). The worktree is
  plain git (`repo.Manager`). The only Claude-specific part is that `.claude/` is kept out of commits as a sandbox
  mask file (`internal/repo/repo.go:389`).
- **Process control.** Each session gets its own process group with Pdeathsig
  (`internal/supervisor/supervisor.go:426`; `internal/supervisor/procident_linux.go:22`). Pid and start ticks are
  recorded in `session_proc` (`supervisor.go:465`, `:1343-1348`). A stop sends SIGTERM, then SIGKILL (`:1231-1238`),
  and the group is reaped on exit (`:1244-1252`). After a crash of `runa serve`, the reaper finds leftover CLIs by
  binary name or the `@anthropic-ai/claude-code` package path (`internal/orch/procreap.go:179`).
- **One-shot sessions.** `openEconomySession` (`internal/supervisor/consolidate.go:478-538`) builds
  `-p --output-format stream-json --verbose --session-id <id> --model <economy> --max-budget-usd <b> --tools ""
  --permission-mode dontAsk --strict-mcp-config --setting-sources ""` (`:519-528`). The prompt goes on stdin
  (`:585`) and the cwd is an empty run dir (`:583`). A repair turn swaps `--session-id` for `--resume`
  (`:646-652`). Callers: memory consolidation (`consolidate.go:81`), reflection (`reflect.go:158`), title backfill
  (`titles_backfill.go:176`), memory suggestions (`memory_suggestion_oneshot.go:386`) and the limit probe
  (`limit_probe.go:64`). Playbook induction has its own copy of the command line
  (`internal/supervisor/playbook_induce.go:367-380`).
- **Structured output.** One-shots add `--json-schema` only when the CLI kind is Claude
  (`internal/supervisor/consolidate_contract.go:96-110`). The comment at `:99-101` already says other kinds would
  get the text contract only. This is the one existing capability gate in the code.

### 1.2 Stream and output parsing

- **Decoder.** `internal/stream/decoder.go:1` decodes "the newline-delimited JSON that `claude -p --output-format
  stream-json` emits". Each line keeps `type`, `subtype`, `session_id` and the raw bytes (`:11-17`). A malformed
  line becomes type `invalid` instead of ending the session (`:89-91`). Lines have no length limit (`:57-59`).
- **Result message.** `stream.Result` (`:20-34`) reads `subtype` (`success`, `error_max_budget_usd`,
  `error_during_execution`, ...), `is_error`, `result`, `structured_output` (the answer to `--json-schema`),
  `total_cost_usd`, `num_turns`, `duration_ms`, `usage` and `modelUsage`. `Result.Model()` picks the model with the
  highest `costUSD` (`:44-52`).
- **Event table.** Every line goes to the raw session log. Every type except `stream_event`, `rate_limit_event`
  and the system subtypes `thinking_tokens`/`status` becomes an event `cc.<type>` with the raw JSON
  (`internal/supervisor/supervisor.go:710-716`, `:168`). The UI and the cost checks read these `cc.*` payloads.
- **Partial messages.** `--include-partial-messages` adds `stream_event` lines. `sessionlog` drops them when a log
  is compacted (`internal/sessionlog/sessionlog.go:1-6`).
- **tool_use and tool_result.** `toolUses` reads `message.content[]` blocks of type `tool_use`
  (`supervisor.go:1199-1219`). `toolNames` strips `mcp__runa__` (`:1222-1228`). Subagent messages are told apart by
  `parent_tool_use_id` (`:1115-1129`). An open subagent is an `Agent` (older CLIs: `Task`) tool_use until its
  `tool_result` comes back (`:1140-1180`). Each subagent gets its own breaker (`:657-702`, `:751-765`).
- **Per-turn usage.** `turnCost` reads `message.id`, `message.model` and `message.usage` (`input_tokens`,
  `cache_creation_input_tokens`, `cache_read_input_tokens`, `output_tokens`) of each assistant message
  (`:1094-1113`); see §1.6.
- **Errors in the stream.** A `user` line whose `tool_result` has `is_error: true` and starts with "Sandbox is
  required but failed to initialize" ends the session as `sandbox_unavailable` (`:1024-1065`, `:732-738`). Bash
  results that are all bubblewrap setup errors (`bwrap: ...`) count the same
  (`internal/supervisor/sandbox_bash.go:16`, `:92`; `supervisor.go:950-993`).
- **End reasons from the result.** `error_max_budget_usd` becomes `cost_cap`. Any other non-success subtype is the
  reason itself. No result is `crashed`, and a clean end without a report is `no_report`
  (`supervisor.go:974-984`). A plan or staffing job that ends `success` completes without a report (`:995-1001`).
- **One-shot parsing.** Economy turns decode the same stream and keep only the result (`consolidate.go:598-604`);
  the `--json-schema` answer is read from `structured_output` (`consolidate.go:150`).
- **Stream logs read later.** The cost-check facts re-read the raw log for repeated tool calls
  (`internal/supervisor/costfacts.go:52`, `:62-63`, prefix at `:88`).

### 1.3 MCP tool wiring

- **Server config.** Per session, `<run>/mcp.json` defines one stdio server `runa`: the runa binary with
  `mcp-agent --agent --db --task --duty --role --max-attempts --max-blockers --data-dir --sandbox` and the env
  `RUNA_SESSION_ID` (`internal/supervisor/supervisor.go:282-291`). It is passed with `--mcp-config` and
  `--strict-mcp-config` (`:409`), so no user or project MCP server loads. One-shot sessions pass
  `--strict-mcp-config` without a config, so they have no MCP at all (`consolidate.go:526`).
- **The server opens the database directly.** `--db` is the path of `runa.db` (`supervisor.go:284`;
  `cmd/runa/main.go:165`). This works today because the Claude CLI and its MCP children run outside the sandbox;
  only Bash commands run inside it (§1.4). It matters for any backend that has to be sandboxed as a whole process
  (§4.4).
- **Server side.** `runa mcp-agent` serves JSON-RPC over stdio (`cmd/runa/main.go:165`): `initialize` with
  `instructions`, `tools/list` filtered by duty, role and job, and `tools/call` (`internal/mcp/server.go:477-509`,
  filter at `:303`). It speaks protocol versions `2024-11-05` to `2025-11-25` (`internal/mcp/protocol.go:9`) under
  the server name `runa` (`:27`). The tool registry is `internal/mcp/registry.go:120`. This part is plain MCP and
  not Claude-specific.
- **Dynamic tools.** When the bound job changes, the server sends `notifications/tools/list_changed`
  (`internal/mcp/list_changed.go:24`). No code handles deferred tools or ToolSearch.
- **Built-in tool names.** The CTO tool policy maps capabilities to Claude Code built-in names: `files` -> Read,
  Write, Edit, Glob, Grep; `files_read` -> Read, Glob, Grep; `shell` -> Bash; `web` -> WebSearch, WebFetch
  (`internal/store/tools.go:12-16`). The policy is looked up per `role@department`, then per `role`
  (`ToolPolicyFor`, `:60-77`). `planTools` turns it into `--tools` (`internal/supervisor/tools.go:158-159`), and the
  system prompt lists the same names (`internal/supervisor/prompt.go:1039`).
- **Allow rules.** `--allowedTools` and `settings.permissions` use Claude's permission-rule syntax: `mcp__runa` for
  the whole server (`tools.go:328`, legacy `:152`), `Edit(/<dir>/**)` and `Read(/<dir>/**)` (`:335`), `WebSearch`
  and `WebFetch` (`:338`), and `Bash` only with the sandbox on (`:355-357`). Deny rules keep Read and Edit off the
  secrets, tmp, `runa.db*` and `/proc` (`:366`, `:476-481`). All are written as `settings["permissions"]` (`:373`).
  No `--disallowedTools` is used.
- **Subagents.** The Explore subagent is the built-in `Agent` tool with the rule `Agent(Explore)`. The other
  built-in subagents (`general-purpose`, `Plan`, `statusline-setup`, `claude-code-guide`) are denied
  (`tools.go:418-428`).
- **Prefix assumptions.** `mcp__runa__` is hard-coded in the stream parser (`supervisor.go:1225`), the cost facts
  (`costfacts.go:88`), the breaker (`internal/breaker/breaker.go:203`) and the constrained-session allowlist
  (`internal/breaker/hook.go:14-22`).
- **Art.** Design rounds and drift reports are Knowledge Work tasks that submit through the MCP tools
  `art_submit_drafts` (`internal/art/prompt.go:22`) and `art_submit_drift_report` (`internal/art/driftrun.go:30`).
  Only knowledge workers get them (`internal/mcp/server.go:156-158`). The preview is plain HTML in a sandboxed
  iframe; nothing about it depends on the backend. Art needs only a working MCP client.

### 1.4 Sandbox and network

- **The sandbox is the CLI's own.** Runa does not wrap the `claude` process. Worker and scout sessions get
  `settings["sandbox"] = pol.ClaudeSettings()` (`internal/supervisor/tools.go:345-351`), which writes Claude Code's
  own sandbox keys: `enabled`, `failIfUnavailable: true`, `allowUnsandboxedCommands: false`,
  `autoAllowBashIfSandboxed: true`, `filesystem` (`allowWrite`, `denyRead`, `allowRead`, `denyWrite`) and
  `network.allowedDomains` (`internal/sandbox/sandbox.go:262-283`). The CLI then runs each Bash command in
  bubblewrap. File tools are bounded by the permission rules of §1.3. With the sandbox off, the block is
  `{"enabled": false}` and there is no plain Bash (`tools.go:355-360`).
- **Filesystem lists.** `denyRead` starts with `/home`, `/root`, the user's home and the data dir
  (`sandbox.go:111-114`). `allowRead`/`allowWrite` re-open the worktree, mirror, caches and toolchains (`:78`,
  `:123`, `:130`). `denyWrite` keeps mirror config, hooks and worktree admin files read-only (`:156-189`).
  `internal/sandbox/mount_plan.go:186`, `:225` model the CLI's own mount plan and drop `denyWrite` paths it cannot
  mount.
- **Network.** `netDomains` gives no hosts without the shell capability, `DefaultDomains` with `web`, and then the
  founder's extra hosts (`tools.go:37-45`; `sandbox.go:43`, `:71`; the comment at `:69` notes that the CLI accepts
  no bare `"*"`).
- **Environment.** The CLI gets an allowlisted env (`internal/supervisor/sessionenv.go:10-20`): HOME, TMPDIR, XDG,
  proxy variables, CA files and the login variables `CLAUDE_CONFIG_DIR` and `ANTHROPIC_API_KEY` (`:20`), plus the
  session's own (`supervisor.go:425`). A private temp dir per session sets `TMPDIR`, `TMP`, `TEMP` and
  `CLAUDE_CODE_TMPDIR` (`internal/supervisor/sessiontemp.go:267`, added to `allowWrite` at `:277-278`). It is kept
  short so the CLI's sandbox socket paths fit in 108 bytes (`:20-31`). `BASH_MAX_OUTPUT_LENGTH` sets the CLI's Bash
  output cap (`tools.go:381-384`).
- **Settings isolation.** `--setting-sources ""` and `--strict-mcp-config` keep user, project and local Claude
  settings out (`supervisor.go:409-410`). Runa writes no `excludedCommands` and no managed settings.
- **Backend-neutral parts.** Runa's own bubblewrap runner (`sandbox.Policy.Run`, `internal/sandbox/sandbox.go:371`,
  command builder `:587-606`) runs test commands, the lint hook and the sandbox probe, with its host-side allowlist
  proxy (`internal/sandbox/netbridge.go:21`, `netproxy.go:339`, `:362`). None of it depends on Claude, and it is
  the building block for sandboxing other backends (§4.4).

### 1.5 Model selection

- **Tier -> model id.** The only hard-coded tier map is the company template: economy `claude-haiku-5-5`, standard
  `claude-sonnet-5-5`, senior `claude-opus-5-5`, principal `claude-fable-5-1`
  (`internal/store/template/company.json:4-7`). It is read by `modelFor` (`internal/store/template.go:64`) and
  `tierModel` (`internal/store/tier.go:53-63`). It seeds `salary_table.model_id` and `tier_policy` once
  (`internal/store/money.go:236`, `:244`), and a hire reads `model_id` from `salary_table`
  (`internal/store/hires.go:70`). The default tier is `standard` (`tier.go:15`). The CTO's tier policy lives in
  `policy_version` (`internal/store/policy.go:31-52`).
- **Session model.** `--model agent.Model` (`internal/supervisor/supervisor.go:405`). Usage pacing and the review
  tier step can start a session one tier lower without changing the agent's tier (`:213-220`;
  `internal/supervisor/review_tier.go:14-36`; `OneTierLower`/`ModelTierRank` in
  `internal/store/usage_pacing_effects.go:65`, `:78`, `:99`). One-shot calls always use the economy tier
  (`internal/store/memory_consolidate.go:260-263`).
- **Effort.** `--effort <level>` is passed only while `session.effort` is on (`internal/supervisor/effort.go:34-40`,
  `:82-87`). Levels come per session kind and from CTO policy (`internal/store/effort.go:30-54`, `:75-87`). If the
  CLI refuses the flag ("error: ... --effort" on stderr, `effort.go:70-78`), the session runs again without it
  (`supervisor.go:875-886`, `:176-182`; economy turns `consolidate.go:617-626`).
- **Other model ids in code.** `runa demo` defaults to `claude-haiku-5-5` (`cmd/runa/main.go:52`). Commit trailers
  are built from the model id, assume the `claude-` prefix and name `noreply@anthropic.com`
  (`internal/gitcfg/gitcfg.go:298-303`). The price table is in §1.6.

### 1.6 Cost and token accounting

- **Source of truth.** The CLI's `result` line: `total_cost_usd`, `usage`, `num_turns`, `modelUsage`
  (`internal/stream/decoder.go:19-41`). The recorded model is the one with the highest `costUSD` (`:44-52`).
- **Resumed sessions.** `total_cost_usd` is the session's running total, so a resumed run books the difference to
  the last reported total; `usd_reported` keeps the raw value (`internal/supervisor/supervisor.go:598-601`,
  `:888-906`; `internal/store/cost_queries.go:42`).
- **No result.** A killed session books the live estimate, with all tokens counted as output
  (`supervisor.go:907-917`).
- **Live estimate.** Each assistant turn is priced from `message.usage` and list prices (`:1094-1113`;
  `internal/supervisor/meter.go:94-96`). Prices are hard-coded per model id with a `claude-sonnet-5-5` fallback
  (`internal/pricing/pricing.go:12`, `:19-24`, `:27-33`). Cache savings use the same table
  (`internal/store/cache_stats.go:25`). The estimate drives cost caps, session warnings and the breaker
  mid-session (`supervisor.go:790-837`).
- **cost_record.** One insert per session run (`internal/store/store.go:995`) and one per economy turn
  (`consolidate.go:559-569`; playbook induction `playbook_induce.go:405-414`).
- **Hard stop inside the CLI.** `--max-budget-usd` comes from the config or the tightest halt cap
  (`supervisor.go:225-244`, `:419-421`; `cmd/runa/main.go:268`). Hitting it ends the session with subtype
  `error_max_budget_usd`, which becomes `cost_cap` (`:976-977`).

### 1.7 Rate and usage limits

- **Stream event.** `rate_limit_event` with `rate_limit_info.status`, `resetsAt` (seconds, milliseconds or RFC3339),
  `rateLimitType` and `utilization` (`internal/supervisor/ratelimit.go:36-79`). `rejected` cancels the session and
  records `session.rate_limited`; `allowed_warning` is kept as a warning
  (`internal/supervisor/supervisor.go:717-731`).
- **Result text.** An error result whose text contains "usage limit", "rate limit", "rate_limit_error",
  "overloaded" or `529` counts as rate-limited (`ratelimit.go:82`, `:88-95`). The reset time is read from "usage
  limit reached|<ts>" (`:83`, `:99`; used at `supervisor.go:743-747`).
- **Dispatch hold.** The orchestrator holds the company and releases the task without using a try
  (`internal/orch/orch.go:785-787`). The hold ends at the CLI's reset time when it is known, else after a backoff of
  1, 2, 4, 8, 16, then 30 minutes (`orch.go:599-602`; `internal/store/dispatch_hold.go:39-47`). Warnings are stored
  (`orch.go:765-776`). There is one founder ask, "Claude usage limit reached, resumes at ..."
  (`dispatch_hold.go:215`). The hold is per company, not per backend.
- **Limit probe.** A one-shot economy call with a $0.05 cap, 60 s, the prompt "Reply with the single word OK." and
  `--max-turns 1` (`internal/supervisor/limit_probe.go:22-32`, `:64-65`). It is classified from
  `rate_limit_event`, the result subtype and the limit text (`:53-56`, `:91-116`). The dispatch pass starts it when
  due, every 15 minutes by default (`internal/orch/claude_limit.go:94-128`; `internal/store/claude_limit.go:50`).
  The founder's "Check now" calls it too (`internal/api/claude_limit.go:72`).
- **Sandbox hold.** `sandbox_unavailable` twice in 30 minutes holds dispatch and raises a "Claude Code sandbox
  failed" ask (`orch.go:790-797`; `internal/store/sandbox_hold.go:52`, `:82-90`). Its probe runs `true` through
  Runa's own sandbox, not through the CLI (`internal/orch/sandbox_probe.go:23`, `:45`).

### 1.8 Skills and plugins

- **Delivery.** Skills reach a session only as plugin directories passed with `--plugin-dir`
  (`internal/supervisor/memory_skills.go:23`; `supervisor.go:413-418`). Each has a Claude plugin manifest
  `.claude-plugin/plugin.json` (`memory_skills.go:77-85`) and `skills/<name>/SKILL.md` (`:51`, `:58-72`). The
  built-in `Skill` tool is added to `--tools` with the rule `Skill(<plugin>:*)` (`:118-122`). Bundled CLI skills are
  switched off with `disableBundledSkills` and `skillOverrides` (`:110-113`).
- **Memory skills.** Plugin `runa-memory` (`internal/store/memory_skills.go:27`), written per session from the
  digest (`supervisor.go:357-363`).
- **Company skills.** Plugin `runa-skills` in `<run>/company-skills` (`internal/supervisor/company_skills.go:23`,
  `:26`), copied from immutable install dirs (`:97`, `:113`; `internal/skillmarket/skillmarket.go:96-97`). Sessions
  without tools skip it (`:33-36`).
- **Offers and loads.** Offers are recorded at setup (`company_skills.go:64`; `internal/store/skill_usage.go:108`).
  A load is a `Skill` tool_use in a complete assistant message, read from `input.skill`
  (`memory_skills.go:141-151`; `supervisor.go:766-782`). It is stored as `skill_load` for company skills
  (`skill_usage.go:165`, prefix match `company_skills.go:76-80`) and as `memory.skill_loaded` plus `memory_use` for
  memory skills (`internal/store/memory_skills.go:188`).
- **Marketplaces.** The parser reads Claude Code's formats `.claude-plugin/marketplace.json`,
  `.claude-plugin/plugin.json` and `SKILL.md` (`internal/skillmarket/manifest.go:16-18`). The default marketplace is
  Anthropic's skills repository (`skillmarket.go:74-75`).
- **Own skills.** Plugin `own`. `SKILL.md` is rendered from `own_skill_version` (`internal/store/own_skills.go:32`,
  `:84-91`), written to an install dir (`internal/api/own_skills.go:158`) and then delivered like a company skill.
  Their source memories leave the digest (`own_skills.go:588`; `supervisor.go:1556-1562`).

### 1.9 Hooks

- **Wiring.** Hooks are Claude Code settings hooks in `<run>/settings.json`, edited by `editHooks`
  (`internal/supervisor/tools.go:497-519`). A session never starts without its breaker hook, and its Stop hook
  where a report is due: `checkLoopHooks` (`tools.go:633-643`; called at `supervisor.go:367`).
- **PreToolUse, matcher `*`:** `runa breaker-hook <marker> [goalRef] [--db --task]` (`tools.go:531-540`). It reads
  `tool_name` and `tool_input.command` from stdin and refuses with exit 2 (`cmd/runa/main.go:592-630`): Bash that
  touches another goal's branch or loops `go test`, and, in a constrained session, everything except Read, Glob,
  Grep, Skill and the report and blocker tools (`internal/breaker/hook.go:14-22`, `:45`, `:52-65`). The supervisor
  writes the constrain marker (`supervisor.go:669-670`).
- **Stop:** `runa stop-hook <marker>` exits 2 with a "you have not reported yet" text until the reported marker
  exists or `stop_hook_active` is set (`tools.go:555-556`; `cmd/runa/stophook.go:10`, `:24-35`).
- **PostToolUse, matcher `Edit|MultiEdit|Write` (lint_on_edit):** `runa lint-edit-hook` with a 15 s timeout
  (`tools.go:563`, `:583-584`). It reads `cwd` and `tool_input.file_path` and exits 2 with gofmt/vet output
  (`internal/lintedit/lintedit.go:62-75`, `:106-107`, `:131-132`). It runs in Runa's sandbox without network
  (`cmd/runa/lintedithook.go:37-43`; `internal/sandbox/lintedit.go:27`, `:44-45`).
- **PostToolUse (memory hook):** `runa memory-hook` with a 10 s timeout (`tools.go:590`, `:601-603`). It reads
  `session_id` and `tool_input.file_path` and answers with `hookSpecificOutput.additionalContext`
  (`internal/memhook/memhook.go:31-36`, `:96`, marker `:134`).
- **Dispatch.** The subcommands are in `cmd/runa/main.go:74-81`.

### 1.10 Failure and retry

- **Exit codes.** No code reads the CLI's exit code; `ExitErr` is only kept and checked for nil
  (`internal/supervisor/supervisor.go:859-871`). The end reason comes from the stream (§1.2) and from Runa's own
  signals: stop, interrupt, watchdog (`internal/supervisor/watchdog.go:56-68`), breaker and caps
  (`supervisor.go:952-984`).
- **Retry and backoff.** Transient reasons (`crashed`, any `error_*` subtype, `supervisor_error`, `no_report`,
  `stalled`, `max_duration`) get a backoff and a requeue (`internal/orch/orch.go:733-735`, `:883-900`;
  `internal/store/session_limits.go:25-28`). Rate limits and sandbox faults do not use a try (`orch.go:785-799`).
- **Parked tasks and fault kinds.** `Requeue` sets `park_fault_kind` for `supervisor_error` at the last attempt
  (`internal/store/work.go:465-474`). The fault kind comes from text matching: "start claude", "executable file not
  found" and "mcp" mean a `tool` fault (`internal/store/auto_replan.go:21`). Auto-replan runs once per kind after any
  session of the company ends `ok` (`auto_replan.go:26`, `:41`, `:52-58`).
- **System faults.** `system_fault` rows cover review plumbing (`internal/store/systemfault.go:50`, `:120-125`, from
  `internal/mcp/server.go:1052`). They are not CLI-specific.
- **Not handled.** There is no detection of "prompt is too long" or "session not found" text. The 120k resume limit
  is the only context guard (`supervisor.go:148`). `--max-turns` is used only by the limit probe.

### 1.11 Other Claude-specific dependencies

- **Permission mode.** `--permission-mode dontAsk --permission-prompts none` on every task session
  (`supervisor.go:406`), and `dontAsk` on one-shots (`consolidate.go:525`). Nothing uses `bypassPermissions` or
  `--dangerously-skip-permissions`.
- **CLAUDE.md.** Runa never gives the CLI a CLAUDE.md (`--setting-sources ""`). It reads the repository's
  `AGENTS.md`, else `CLAUDE.md`, itself and appends it to work, review and resolve-conflict briefs
  (`internal/repo/notes.go:10`; `internal/supervisor/reponotes.go:52`, `:76`). This is already backend-neutral.
- **CLI transcripts.** Maintenance deletes old CLI transcripts under `$CLAUDE_CONFIG_DIR` or
  `~/.claude/projects/<encoded cwd>/<id>.jsonl` that can no longer be resumed (`internal/orch/transcripts.go:10-32`,
  `:82`, `:145`; wired at `cmd/runa/main.go:344`).
- **Chat.** There is no separate path. A founder message queues a task of kind `chat` (`internal/store/chat.go:19`)
  that runs through `supervisor.Run`. A plain-text `result` without `chat_reply` becomes the answer
  (`supervisor.go:1002-1007`).
- **Tests and e2e.** `internal/fakeclaude` writes a fake `claude` launcher for tests (`fakeclaude.go:62`).
  `backend/e2e/e2e.sh` runs real Haiku sessions with a $0.50 budget and scans `~/.claude/projects` (`:2`, `:21`,
  `:416`). The e2e seed server points at a missing binary on purpose (`internal/e2eseed/serve.go:57`).

### 1.12 What is isolated and what is spread out

**Cleanly isolated** (one package or one function, easy to put behind an interface):

- Version preflight: `internal/claudecli` only.
- Stream decoding: `internal/stream` (one file); the result shape is the only contract.
- Command line and process control of a task session: `supervisor.go:402-426`, plus the process helpers in the
  same file.
- One-shot launcher: `openEconomySession`/`economyTurn` in `consolidate.go`, with the `EconomyCLI` seam for tests
  (`consolidate.go:546-548`). The copy in `playbook_induce.go:367-380` should be folded into it first.
- Limit text and event parsing: `internal/supervisor/ratelimit.go`, `limit_probe.go`.
- Model ids and prices: `store/template/company.json` and `internal/pricing` (two data tables).
- MCP server: `internal/mcp` speaks plain MCP. Only `mcp.json` and `--mcp-config` are Claude-specific.

**Spread across packages** (need a backend interface or a mapping layer):

- Built-in tool names and permission rules: `store/tools.go` (capability map), `supervisor/tools.go` (allow and
  deny rules, `Agent(...)`), `supervisor/prompt.go` (tool list in the prompt), `breaker/hook.go` (constrained
  allowlist).
- The `mcp__runa__` prefix: `supervisor.go`, `costfacts.go`, `breaker/breaker.go`, `breaker/hook.go`.
- Settings JSON: `supervisor/tools.go` (permissions, hooks), `sandbox/sandbox.go` (sandbox block),
  `supervisor/memory_skills.go` (skill keys), `supervisor/sessiontemp.go` (temp dir).
- Hooks: settings in `supervisor/tools.go`; hook programs in `cmd/runa`, `breaker`, `lintedit` and `memhook`. Each
  reads Claude's hook JSON (`tool_name`, `tool_input`, `stop_hook_active`, `hookSpecificOutput`) and uses exit 2.
- Stream message shapes beyond the decoder: `turnCost`, `toolUses`, `parentToolUseID`, `sandboxFailureText` and
  `skillLoads` in `supervisor.go` and `memory_skills.go`, the bash-sandbox check in `sandbox_bash.go`, the
  breaker's `ToolCalls`, the cost facts, and every UI or API reader of `cc.*` event payloads.
- Skills: the Claude plugin format in `supervisor` (memory and company skills), `skillmarket` (manifests), and
  `store` and `api` (own skills, `SKILL.md`).
- Sessions and resume: session ids and `--resume` in `supervisor`, `session_model` and tier rules in `store`,
  transcript cleanup in `orch/transcripts.go`, and the `error_during_execution` heuristic for a failed resume.
- Limits and holds: detection in `supervisor`, holds and probes in `orch` and `store`, and founder texts that name
  "Claude".
- Failure classification: result subtypes in `supervisor`, transient-reason lists in `orch` and `store`, fault
  text matching in `store/auto_replan.go`, and the process name in `orch/procreap.go`.
- Cost: result fields in `stream`, resume arithmetic in `supervisor`, prices in `pricing` and
  `store/cache_stats.go`.

**Already backend-neutral:** git worktrees (`repo`), Runa's own bubblewrap sandbox and proxy for tests and hooks
(`sandbox`), the MCP server's tools, Art's HTML check and preview, chat and Art as ordinary tasks, repository notes
in briefs, and the dispatch-hold mechanism itself (only its detection is Claude-specific).

## 2 Candidates

The lens for every candidate is the same: Runa starts one session per task, inside a git worktree and a sandbox,
and the session must call Runa's MCP tools (`task_report`, `blocker_raise`, `memory_*` and others). The criteria:

- **Headless:** can Runa start it with a prompt, no TTY, and read what happened from machine-readable output?
- **MCP:** Runa's workflow tools are MCP tools. A backend without an MCP client cannot report a task.
- **Tool-call reliability and long sessions:** does tool calling stay reliable once the context fills up
  (compaction, loop handling, malformed calls)?
- **Resume and interruption:** can Runa resume a session by id and stop one cleanly?
- **Sandbox fit:** does it run under Runa's sandbox, what does it need to write, and which hosts must it reach?
- **Cost, tokens and limits:** does the output report tokens and cost, and how do quota and rate-limit errors show?
- **Auth and licensing:** API key or subscription login, terms for automated use, code license.
- **Maturity:** release cadence, adoption, stability.

Plus each candidate's skills, plugins and hooks, because Runa uses all three (§1.8, §1.9).

Verdict scale: **usable** / **usable with limits** / **not usable**. The CLI candidates (§2.1–2.5) were read on
2026-11-29, the APIs (§2.6–2.9) on 2026-11-30.

### 2.1 Summary of the CLI candidates

| Criterion | Gemini CLI | Antigravity CLI (`agy`) | Codex CLI | OpenCode | Aider |
|---|---|---|---|---|---|
| Headless + JSON | yes: `-p`, `json` / `stream-json` [G1] | yes: `-p`, `json` / `stream-json`, stream input [A4] | yes: `codex exec --json` (JSONL) [C1] | yes: `opencode run --format json` (NDJSON, schema not documented) [O1] | text only, no JSON [R1][R3] |
| MCP client | stdio, SSE, streamable HTTP; include/exclude tools [G6] | stdio, streamable HTTP; enabled/disabled tools [A6] | stdio, streamable HTTP; enabled/disabled tools [C3][C4] | stdio, streamable HTTP; permission rules per tool [O5] | none released [R1][R5] |
| Compaction | auto, threshold setting [G7] | manual `/compact`; auto not documented [A7] | auto, token-limit settings [C4] | auto, `compaction` config; recent regressions [O6][O8] | history summarisation [R1] |
| Resume by id | `--resume <uuid>` [G8] | `--conversation <id>` [A4] | `codex exec resume <id>` [C1] | `--session <id>` [O1] | no session ids [R1] |
| Own sandbox | Docker/Podman/Seatbelt/gVisor/LXC, opt-in [G9] | namespaces on Linux, opt-in [A9] | bubblewrap on Linux [C7] | none [O4] | none [R1] |
| Usage in output | yes, field names not documented [G1] | yes: `usage` with token fields [A4] | yes: `usage` per turn [C1] | tokens + cost per step (community docs) [O14] | console text only [R3] |
| Auth | API key, Vertex, Google login (consumer tiers moved to agy) [G11][G3] | Google login, Gemini API key, ADC [A11] | API key or ChatGPT login [C9] | API keys, some subscription logins [O11] | API keys [R18] |
| License | Apache-2.0 [G3] | proprietary [A2] | Apache-2.0 [C10] | MIT [O15] | Apache-2.0 [R17] |
| Hooks | yes, 11 events [G14] | yes, 6 events [A8] | yes, 14 events [C11] | plugins (hook names not verified) [O12] | none [R1] |
| Verdict | usable with limits | usable with limits | **usable** | usable with limits | **not usable** |

### 2.2 Gemini CLI and the Antigravity CLI (`agy`): how they relate

- `agy` is the command of the **Antigravity CLI**, a terminal client for Google's Antigravity agent harness. Its
  README says it "brings the core capabilities of Antigravity 2.0 ... to your terminal". It shares a "Shared Core
  Agent Engine" with the Antigravity desktop app [A1].
- It was released on 2026-05-19 together with Antigravity 2.0. It is written in Go, and Wikipedia says it
  "replaced its earlier Gemini CLI for consumers" [A2]. It is a separate product, not a fork of the TypeScript
  Gemini CLI codebase.
- The switch took effect on 2026-06-18. A banner on several geminicli.com pages says: "Unpaid tier and Google One
  users: Gemini CLI was replaced by Antigravity CLI on June 18th, 2026" [G5]. The Gemini CLI README says free
  individual access and Google AI Pro / Ultra "moved to Antigravity CLI on June 18, 2026", and that Gemini CLI is
  now "maintained for enterprise Gemini Code Assist workflows on Google Cloud" [G3]. The quota page, last updated
  on the same day, still lists the individual tiers, so Google's own pages disagree on who is still served [G10].
- Migration: `agy plugin import gemini` converts Gemini CLI extensions, and `GEMINI.md` files are still read.
  Workspace skills move from `.gemini/skills/` to `.agents/skills/`. MCP configuration moves to
  `~/.gemini/config/mcp_config.json` and `.agents/mcp_config.json` [A3].
- Gemini CLI is still released and open source (Apache-2.0). `agy` has no LICENSE file in its repository, and
  Wikipedia lists it as proprietary [A1][A2][G3].

So these are two candidates: Gemini CLI, which in practice now needs an API key, Vertex or enterprise Code Assist,
and `agy`, which is where Google points consumer and Google One users.

### 2.3 Gemini CLI

**Headless.** A prompt with `-p/--prompt`, or a run without a TTY, starts headless mode. `-o/--output-format`
takes `text`, `json` or `stream-json` [G1]. Other flags include `-m/--model` (default `auto`) and
`--approval-mode default|auto_edit|yolo|plan` (`-y/--yolo` is deprecated), plus `-s/--sandbox`, `-r/--resume`,
`--allowed-mcp-server-names` and `--include-directories` [G2]. `json` prints one object with `response`, `stats`
("Token usage and API latency metrics") and an optional `error`. `stream-json` prints JSONL events: `init`
(session id, model), `message`, `tool_use`, `tool_result`, `error` and `result` (aggregated stats with a per-model
token breakdown) [G1]. The page does not document the field names inside these events. Exit codes are documented:
`0` success, `1` general or API error, `42` input error, `53` turn limit exceeded [G1]. No stdin stream input is
documented [G1][G2], so mid-session messages would need a stop and a resume.

**MCP.** It supports stdio (`command`), SSE (`url`) and streamable HTTP (`httpUrl`) servers under `mcpServers` in
`~/.gemini/settings.json` or `.gemini/settings.json` [G6]. Each server takes `includeTools` and `excludeTools`
(exclude wins), `timeout` (default 600000 ms), `trust` (skips all confirmations), `headers` and `oauth`. Global
`mcp.allowed` / `mcp.excluded` lists filter servers by name [G6]. Variables whose names look like secrets
(`*TOKEN*`, `*KEY*`, `*SECRET*`) are stripped from the environment a server inherits [G6]. If Runa ever passes a
session token by environment, the variable would have to be named in `env` explicitly. MCP OAuth "will not work
in: Headless environments without browser access" [G6].

**Tool-call reliability and long sessions.** `model.compressionThreshold` sets "the fraction of context usage at
which to trigger context compression"; its default is `0.5` [G7]. Loop detection is on by default
(`model.disableLoopDetection: false`). `model.maxSessionTurns` defaults to unlimited; when set, headless mode exits
with an error at the limit [G7]. Recent releases fixed retry behaviour, for example "prevent multi-hour quota
retries" [G4]. No issue research beyond the release notes was done.

**Resume and interruption.** Sessions are stored per project in `~/.gemini/tmp/<project_hash>/chats/`.
`-r/--resume` takes `latest`, an index or a UUID; `--list-sessions` and `--delete-session` also exist [G8].
Retention is on by default with `maxAge` 30 days [G7]. A November 2026 nightly added "kill child processes, record
cancelled tools, and preserve signal exit code on headless abort" (PR #30204) [G4]. Signal behaviour is not
otherwise documented.

**Sandbox fit.** The built-in sandbox is opt-in (`-s`, `GEMINI_SANDBOX`, `tools.sandbox`). It supports macOS
Seatbelt, Docker/Podman (image `ghcr.io/google/gemini-cli:latest`), gVisor and LXC; bubblewrap is not an option
[G9]. Inside Runa it would stay off, and Runa would have to sandbox the whole process (§4.4).
`tools.sandboxNetworkAccess` defaults to `false` [G7]. Config and credentials live in `~/.gemini/`
(`settings.json`, `mcp-oauth-tokens.json`) and session data in `~/.gemini/tmp/` [G8][G9]. The docs read name no env
var that moves that home directory, so Runa would give each session a writable `$HOME`. Network needs are the
model endpoint plus any MCP servers; the docs list no hosts.

**Cost, tokens and limits.** `stats` (json) and the `result` event (stream-json) carry token usage per model, but
the field names are not documented [G1]. How a 429 or quota error appears in headless output is not documented;
the only signal is the `error` object or event plus exit code `1` [G1]. Quotas: an unpaid Gemini API key gets 250
requests/day (Flash only); Code Assist Individual gets 1,000/day, AI Pro 1,500/day and Ultra 2,000/day [G10].

**Auth and licensing.** Auth options are Google login (cached), `GEMINI_API_KEY`, or Vertex AI through ADC, a
service account or `GOOGLE_API_KEY` [G11]. Headless mode reuses a cached credential, otherwise it needs an API key
or Vertex [G11]. The terms page says using Gemini CLI's OAuth from third-party software "is a violation of
applicable terms and policies", names "using OpenClaw with Gemini CLI OAuth" as an example, and says this "may be
grounds for suspension or termination of your account" [G12]. Scripting the CLI itself is not forbidden, but for
Runa an API key or Vertex is the safe route. Code license: Apache-2.0 [G3].

**Maturity.** About 109k stars and 15k forks [G3]. Nightly releases every day, preview and stable every week
(Tuesdays) [G3]. The latest stable release is v0.71.1 (2026-11-24), with v0.72.0-preview.0 the same day [G4]. Very
active, but its audience is now enterprise Code Assist [G3].

**Skills, plugins, hooks.** Skills are `SKILL.md` directories in `~/.gemini/skills/` or `.gemini/skills/`
(`.agents/skills/` also works). They are activated through an `activate_skill` tool with a consent prompt;
`gemini skills install ... --consent` skips it for headless use [G13]. Extensions bundle prompts, MCP servers,
commands, hooks, sub-agents and skills [G5]. Hooks go in `settings.json`. There are 11 events: `SessionStart`,
`SessionEnd`, `BeforeAgent`, `AfterAgent`, `BeforeModel`, `AfterModel`, `BeforeToolSelection`, `BeforeTool`,
`AfterTool`, `PreCompress` and `Notification`. Exit `0` means stdout is parsed as JSON, `2` blocks, and the default
timeout is 60 s [G14]. This is close to Claude Code's model, but the payloads differ.

**Verdict: usable with limits.** Headless JSON, MCP with tool filters, resume by UUID, hooks and the Apache-2.0
license fit Runa. Since 2026-06-18 consumer accounts have moved to `agy`, so Runa needs a Gemini API key or Vertex.
The usage fields are undocumented and must be checked against real output, and Runa must sandbox the whole process.

### 2.4 Antigravity CLI (`agy`)

**Headless.** Flags: `-p/--print/--prompt`, `--output-format text|json|stream-json`,
`--input-format text|stream-json`, `--json-schema`, `--model`, `--effort`, `--agent`, `-c/--continue`,
`--conversation <id>`, `--dangerously-skip-permissions`, `--print-timeout`, `--sandbox`,
`--mode accept-edits|auto|plan` and `--disable-slash-commands` [A4][A5]. The `json` envelope is documented field by
field: `conversation_id`, `status`, `response`, `error`, `duration_seconds` and `num_turns`, plus
`structured_output` with `--json-schema` [A4]. It also has `usage` with `input_tokens`, `output_tokens`,
`thinking_tokens`, `cache_read_tokens` and `total_tokens` [A4]. `status` is one of `SUCCESS`, `ERROR`, `CANCELED`,
`INTERRUPTED` (for example SIGINT), `INVALID`, `WAITING` or `RUNNING` [A4]. `stream-json` emits `init` (cwd, tools,
permission mode), then `step_update` events (user input, agent response, tool with name, parameters, output and
error, checkpoint, subagent info), then a final `result` [A4]. With `--input-format stream-json` one process stays
alive across turns [A4], the same model Runa uses with Claude today. In print mode a tool call that needs approval
is "soft-denied": the run continues, exits `0` and only prints a notice to stderr [A4]. Runa must therefore set
permissions up front, because a denied tool does not fail the run. Since v1.5.7 print mode defaults to the `auto`
permission mode when it is available [A4].

**MCP.** It supports stdio (`command`) and streamable HTTP (`serverUrl` or `url`). "The legacy HTTP+SSE transport
and the `httpUrl` field aren't supported" [A6]. Config files are `~/.gemini/config/mcp_config.json` and
`<workspace>/.agents/mcp_config.json`. Each server takes `enabledTools`, `disabledTools`, `disabled`, `headers`,
`oauth` and `timeoutSeconds` (default 180 s per call, 300 s to connect) [A6]. Permission rules such as
`mcp(server/tool)` and `mcp(server/*)` control approval, and unconfigured MCP tools default to Ask [A6]. Under the
soft-deny rule above, Runa's MCP tools must be allowed explicitly, or `task_report` silently does nothing.

**Tool-call reliability and long sessions.** `/compact` "summarize[s] the conversation so far into a compaction
checkpoint" [A7][A5]. Automatic compaction and its threshold are not documented in the pages read. That is an open
question for long Runa sessions.

**Resume and interruption.** Every JSON envelope and `init` event carries `conversation_id`. `--conversation <id>`
resumes that conversation, and `-c` resumes the latest one in the current directory [A4][A7]. Transcripts are
stored at `~/.gemini/antigravity-cli/brain/<conversationId>/.system_generated/logs/transcript.jsonl` [A8]. SIGINT
gives `status: INTERRUPTED` [A4]. SIGTERM and retention are not documented.

**Sandbox fit.** On Linux its own sandbox uses kernel namespaces to "isolate the filesystem, hide host processes,
and cut off networking"; sandboxed commands have no network by default, and `~/.ssh` and `.env` are blocked [A9].
The docs say that on "Linux hosts and some containers that block unprivileged user namespaces" `--sandbox` "has no
effect" [A9]. Whether it nests inside Runa's bwrap is not documented, so Runa would rely on its own whole-process
sandbox (§4.4). State lives under `~/.gemini/antigravity-cli/` and `~/.gemini/config/` [A4][A8]; no env var to move
it is documented. The Google login is stored in the OS keyring [A11], which is usually not reachable from a bwrap
session. That pushes Runa towards API-key auth.

**Cost, tokens and limits.** `usage` is in every envelope, cumulative in streaming sessions [A4]. It is the best
documented usage report of the five CLIs here, but it has no USD figure, so Runa prices it with its own table.
Quota or 429 errors appear as `status: ERROR` with an `error` string; no specific quota code is documented [A4].
The plans have weekly limits, and AI Pro refreshes quota "every five hours until the weekly limit is reached";
overage is paid with AI credits [A10].

**Auth and licensing.** A personal Google account logs in through a browser OAuth flow; headless runs use the
cached credentials ("Authenticate once with an interactive `agy` session first") [A11]. A Gemini API key needs
`"modelProvider": "gemini"` in `~/.gemini/antigravity-cli/settings.json` plus `GEMINI_API_KEY`; the env var alone
does nothing. ADC needs `AGY_ADC_AUTH=true` [A11]. Section 6 of the terms says "using third party software, tools,
or services to access the Service" is "a breach of this Agreement" and "may be grounds for suspension or
termination of your Antigravity and/or Gemini CLI accounts" [A12]. Whether an orchestrator that spawns the official
`agy` binary counts as such third-party software is not clear; that needs a legal reading before Runa uses
subscription logins. Section 5 says interactions are used "to evaluate, develop, and improve Google and Alphabet
research", with an opt-out in settings [A12]. License: proprietary; the repository has no LICENSE file [A1][A2].

**Maturity.** The CLI repository has about 3.3k stars and 1.3k open issues [A1]. The CHANGELOG's top entry is
1.5.20, and its headings carry no dates [A14]. The product is six months old. Wikipedia records a sandbox escape in
the product line, reported by Pillar Security and fixed on 2026-02-28 [A2].

**Skills, plugins, hooks.** Skills live in `.agents/skills/`, `~/.gemini/skills/` or
`~/.gemini/antigravity-cli/skills/` and are invoked as `/<skill-name>` [A3][A13]. A plugin is a `plugin.json`
bundling skills, MCP servers, agents, rules and hooks, installed to `~/.gemini/config/plugins/` [A13]. Hooks go in
`.agents/hooks.json` or `~/.gemini/config/hooks.json`. The events are `SessionStart`, `PreToolUse`, `PostToolUse`,
`PreInvocation`, `PostInvocation` and `Stop`, with JSON on stdin/stdout and a 30 s default timeout. `PreToolUse`
can answer `allow`, `auto_approve`, `deny`, `ask`, `force_ask` or `deny_unless_prior_grant` [A8].

**Verdict: usable with limits.** It has the richest headless contract (status, usage, conversation id, stream
input, JSON schema), MCP with tool filters, and hooks that map onto Runa's breaker and Stop hooks. The limits are
the proprietary license, a terms clause against third-party access that needs review, the keyring-based login,
soft-denied tools that exit `0`, and no documented automatic compaction. Use it with a Gemini API key or ADC, not a
personal subscription.

### 2.5 OpenAI Codex CLI

**Headless.** `codex exec` (alias `codex e`) runs one task. "By default, `codex exec` runs in a read-only
sandbox" [C1]. Flags: `--sandbox workspace-write|danger-full-access`, `--json`, `-o/--output-last-message`,
`--output-schema`, `--ephemeral`, `--skip-git-repo-check`, `--ignore-user-config`, `--ignore-rules` and `--trust`
[C1]; also `-m/--model`, `-p/--profile`, `-c/--config`, `-C/--cd`, `--add-dir` and `--approve-for-me` [C2].
`--full-auto` "is no longer supported" [C1]. Progress goes to stderr and only the final message to stdout. With
`--json`, stdout becomes JSONL with `thread.started` (carrying `thread_id`), `turn.started`, `turn.completed`,
`turn.failed`, `item.*` and `error` [C1]. Item types cover agent messages, reasoning, command executions, file
changes, MCP tool calls, web searches and plan updates [C1]. Exit codes are not documented in the pages read. A
long-running `codex app-server` (stdio, WebSocket or unix socket) exists; `codex mcp-server` was removed [C2].

**MCP.** It supports stdio and streamable HTTP servers as `[mcp_servers.<name>]` in `~/.codex/config.toml`; a
project `.codex/config.toml` only applies to trusted projects [C3]. Per server it takes `enabled_tools` (allow
list), `disabled_tools` (deny list, applied after the allow list), `enabled`, `required`, `env`, `env_vars`, `cwd`,
`url`, `bearer_token_env_var` and `http_headers` [C4]. A `required` server that fails to start makes `codex exec`
exit with an error [C1]. That is useful for Runa: a missing Runa MCP server fails fast instead of producing a
session that cannot report. Timeouts are `startup_timeout_sec` (default 10) and `tool_timeout_sec` (default 60)
[C3]; Runa tools that wait longer need a higher `tool_timeout_sec`. Per-tool approval goes through
`tools.<tool>.approval_mode` [C3]. MCP OAuth login has a `--no-browser` mode [C3]. Since 0.172.0, optional stdio
servers start lazily on first use [C5].

**Tool-call reliability and long sessions.** Automatic compaction is configurable:
`model_auto_compact_token_limit` (model default when unset), `model_auto_compact_token_limit_scope` and
`model_post_turn_compact_threshold_percent` [C4]. Hooks fire `PreCompact` and `PostCompact` [C11]. An issue search
found no compaction-specific bug on the first page. It did find recent reports on `exec --json` error details
(#64538), stale paths after resume (#64613) and persistent capacity errors and reconnect delays in 0.172.0 (#64632)
[C6].

**Resume and interruption.** `codex exec resume --last "<prompt>"` and `codex exec resume <SESSION_ID>` continue a
session. They restore the working directory, workspace roots and sandbox permissions, which `-C`, `--sandbox` and
`--add-dir` can override [C1][C5]. `--ephemeral` saves nothing, so such a run cannot be resumed [C1]. Hooks have an
`Interrupt` event [C11]. SIGINT and SIGTERM behaviour of `exec` is not documented in the pages read. `exec` takes
one prompt, so a mid-session message means stop and `exec resume` with the message (the way Runa already handles
priority messages: stop the session and run it again with the message on top).

**Sandbox fit.** On Linux Codex uses bubblewrap: the first `bwrap` on `PATH`, or a bundled helper that "requires
support for unprivileged user namespace creation" [C7]. 0.172.0 ships a `bwrap` binary as a release asset [C5].
"Codex surfaces a startup warning when `bwrap` is missing or when the helper can't create the needed user
namespace" [C7]. That is the same shape as Claude today: the CLI process runs outside, and the commands it runs go
into bwrap. The modes are `read-only`, `workspace-write` and `danger-full-access`. In `workspace-write`, extra
writable roots and network access are set with `sandbox_workspace_write.writable_roots` and `.network_access` [C4];
network access is a switch, and no per-domain allowlist like Claude's `network.allowedDomains` is documented. The
docs give no guidance for running inside another sandbox; the only container advice is to "use
`danger-full-access` only in a controlled environment (for example, an isolated CI runner or container)" [C1].
Nesting is known to fail when user namespaces are blocked [C7]. Config, auth and hooks live under `$CODEX_HOME`
(default `~/.codex`), so Runa can point each session at its own directory [C4][C11]. Commands need a git
repository unless `--skip-git-repo-check` is set [C1]; Runa always runs in a worktree.

**Cost, tokens and limits.** `turn.completed` carries `usage` with `input_tokens`, `cached_input_tokens`,
`output_tokens` and `reasoning_output_tokens` [C1]. It reports no cost, so Runa computes it from its price table.
Usage arrives per turn; if one `exec` run is one long turn, Runa's live cost estimate (§1.6) sees nothing until the
end, which weakens mid-session cost caps (to verify with a real run). With an API key, billing follows API pricing
[C8]. ChatGPT plans have 5-hour and weekly limits (Pro: "no five-hour limit"), and local and cloud use share the
allowance [C8]. Rate-limit errors come as `turn.failed` / `error` events; 0.172.0 also "identifies which API spend
limit was reached" [C5]. The exact error shape is not documented.

**Auth and licensing.** It supports a ChatGPT sign-in (subscription) or an API key [C9]. `CODEX_API_KEY` works for a
single run with `codex exec` only [C1]. API keys are the recommended default for automation, and device-code login
(`codex login --device-auth`, beta) exists for headless machines [C9]. Credentials are stored in
`~/.codex/auth.json` or the keyring (`cli_auth_credentials_store`: `file | keyring | auto | ephemeral`) [C9]. The CI
docs treat ChatGPT-managed auth as an advanced path ("Do not use this workflow for public or open-source
repositories") and warn against job-level API-key env vars [C1]. The pages read contain no clause against
automating the CLI with a ChatGPT plan. License: Apache-2.0 [C10].

**Maturity.** About 137k stars and 22k forks, with 5k+ open issues [C10]. The latest stable release is 0.172.0
(2026-11-24); nine 0.174.0 alphas were published between 2026-11-24 and 2026-11-27 [C5]. Cadence is very high, with
weekly-or-faster stable releases. Flags change (`--full-auto` removed, `mcp-server` removed), so Runa must pin a
version [C1][C2].

**Skills, plugins, hooks.** Skills are folders with a `SKILL.md` (`name`, `description`) in repo, user, admin and
system scopes; repo skills live in `.agents/skills`. Codex keeps only name, description and path in context and
reads the full `SKILL.md` when it picks a skill. Skills can be switched off in `config.toml` with
`[[skills.config]]` entries [C12]. A load is therefore a file read, not a `Skill` tool call, so Runa's load tracking
(§1.8) would need a new detector. Hooks go in `hooks.json` (`/etc/codex/`, `$CODEX_HOME/`, or `.codex/` in trusted
projects) or inline in `config.toml`. There are 14 events: `SessionStart`, `SessionEnd`, `UserPromptSubmit`,
`PreToolUse`, `PermissionRequest`, `PostToolUse`, `PreModelRequest`, `PostModelRequest`, `PreCompact`,
`PostCompact`, `SubagentStart`, `SubagentStop`, `Stop` and `Interrupt` [C11]. Exit `0` continues and `2` blocks or
feeds back stderr [C11]. Non-managed hooks need a hash-based trust review first, which
`--dangerously-bypass-hook-trust` skips [C11][C2]; Runa would use the `$CODEX_HOME` path. Whether hooks run under
`exec` is not stated [C11]. `codex plugin add|list|marketplace|remove` manages plugins [C2].

**Verdict: usable.** After `agy`, it has the clearest headless contract (JSONL, per-turn usage, `thread_id`,
resume by id). It has MCP with allow/deny lists and fail-fast `required` servers, configurable auto-compaction, the
richest hook set, `CODEX_HOME` for per-session state, a bubblewrap sandbox shaped like Claude's, and the Apache-2.0
license. The remaining work is on Runa's side: run it with an API key, choose between its own sandbox (no domain
allowlist) and Runa's whole-process sandbox, raise `tool_timeout_sec`, and pin a version.

### 2.6 OpenCode

The project is now `anomalyco/opencode`, MIT-licensed [O15]. OpenCode 2 shipped in November 2026. OpenCode 1
offers the upgrade as opt-in, and "Plugins made for OpenCode 1 need an update" [O9]. The unversioned docs describe
V2 [O4]. Everything below refers to V2.

**Headless.** `opencode run` takes `--model`, `--agent`, `--session`, `--continue`, `--file`, `--archived`,
`--format json` ("Emit newline-delimited JSON for scripts") and `--auto`, which means "Auto-approve permissions
that are not explicitly denied" [O1]. By default the CLI "discovers or starts one shared background server for
your user account", and `--standalone` runs a private one [O2]. Runa would use `--standalone` so that sessions do
not share a server across sandboxes. The NDJSON event schema and exit codes are not in the official docs [O1][O2].
Community adapters document `text`, `tool_use`, `step_start`, `step_finish`, `reasoning` and `error` events, with
`step_finish.part` carrying `reason`, `cost` and `tokens` (input, output, cache read/write) [O14]. Two recent issues
show headless rough edges: `opencode run` "exits 1 with empty stderr on server-side session failures (e.g.
provider quota)" (#66699, closed 2026-11-27), and `run` "waits forever on background jobs" (#66885, open) [O10].
There are also `opencode serve` (HTTP API with OpenAPI) and `opencode acp` (Agent Client Protocol over stdio)
[O1][O3].

**MCP.** Servers go under `mcp.servers`. Local servers use stdio (`command`, `cwd`, `environment`, `timeout`).
Remote servers use streamable HTTP (`url`, `headers`, `oauth`); legacy SSE is not mentioned [O5]. Timeouts default
to 30 s for startup, 30 s for the catalog and 12 hours for execution [O5]. Tools are filtered with permission rules
on the `<server>_<tool>` action, for example denying `context7_*` [O5]. The legacy `tools` field should not be used
in V2 agents [O7]. Remote OAuth uses PKCE; on headless hosts the callback URL is pasted into the prompt [O5].

**Tool-call reliability and long sessions.** `compaction` takes `auto`, `keep.tokens` and `buffer` ("share of the
model's context window kept free before automatic compaction starts"). Local summaries are the default and
provider-native compaction is opt-in [O6]. The issue tracker shows compaction is in flux. #66791 ("background
compaction regressed on long sessions" in 2.3.1/2.3.2) was closed on 2026-11-27. #66766 (a session waits on a
stalled compaction summary with no bound; fix PR #66913 opened 2026-11-28) and #66826 (compaction drops
tool-result images) are open [O8]. #66632 (empty tool results make sessions unrecoverable on strict
OpenAI-compatible backends) is also open [O8]. v2.4.1 fixed compaction keeping more history than `keep.tokens`
[O9].

**Resume and interruption.** Session ids look like `ses_…`. `--session <id>` and `--continue` resume, and `session
list|export|import|delete` exist [O1]. State is in a database whose path `opencode debug paths db` prints and
`OPENCODE_DB` overrides [O2]. The HTTP API has an interrupt route [O3]. CLI signal handling is not documented.

**Sandbox fit.** It has no sandbox of its own: "`shell` runs with the host user's filesystem, process, and network
authority" [O4]. The default policy allows every action except `.env` reads, which ask, and `external_directory` is
allowed by default [O4]. Runa's whole-process sandbox would be the only boundary (§4.4). Network needs: the
models.dev catalogue, the provider endpoints and update checks (`update` defaults to `"notify"`; `"disable"` turns
it off) [O6][O11]. Versioned plugins are checked "on startup and every 24 hours" [O12]. Local discovery probes
`127.0.0.1:11434`, `:1234` and `:8000` [O11]. Config comes from `~/.config/opencode/`, the project
`opencode.json(c)` or `.opencode/`, and `/etc/opencode` as the highest-precedence managed layer [O6]; that layer
lets Runa enforce policy. The default data and cache paths and any env vars beyond `OPENCODE_DB` are not
documented in the pages read [O2].

**Cost, tokens and limits.** Per community adapters, `step_finish` events report tokens and USD cost per step
[O14]. `opencode stats --json` sums usage [O1]. One open issue says the provider API cannot report context
occupancy separately from cumulative usage (#67166) [O8]. Retries are documented only for timeouts ("retries a
timed-out request up to three times"); 429 handling is not documented [O11]. A quota failure could exit `1` with
empty stderr until #66699 [O10].

**Auth and licensing.** It is provider-agnostic, using the models.dev catalogue. Auth goes through `opencode auth
login <provider>` with keys or OAuth [O1][O11]. Subscription logins are documented for ChatGPT Plus / Pro ("Usage
counts against your plan"), GitHub Copilot and OpenCode Go [O11]. Claude Pro/Max logins are not on the providers
page [O11]. Anthropic's terms now say "Using OAuth tokens obtained through Claude Free, Pro, or Max accounts in any
other product, tool, or service" is not permitted (reported 2026-02-20) [X1]. So through OpenCode, Claude is
reachable only with an API key. License: MIT [O15].

**Maturity.** About 230k stars and 31k forks [O15]. Seven V2 releases came out between 2026-11-13 and 2026-11-29,
with v2.4.3 the latest on 2026-11-29 [O9]. Upgrade notes list breaking changes in minor releases: in v2.4.0 a tool
was renamed, saved approvals were not remapped, and Copilot stopped reading `GITHUB_TOKEN`; in v2.4.2 "always allow"
for a web fetch became per site [O9]. It is very active but not stable. Runa would pin a version and re-test each
upgrade.

**Skills, plugins, hooks.** Skills are `.opencode/skills/<id>/SKILL.md`; `.claude/skills` and `.agents/skills`
(project and home) are also searched, so Runa's existing skills could load unchanged. They load through a `skill`
tool [O17]. Agents (`.opencode/agents/*.md`, primary or subagent) and commands (`.opencode/commands/*.md`) exist
[O7][O18]. Plugins are npm packages or local files (`.opencode/plugins/`) [O12]. The plugin hook reference returned
404, so hook names are unverified; events such as `http.request`/`http.response` and `session.retry` appear in docs
and issue titles [O11][O16]. `formatter` runs after edits [O6].

**Verdict: usable with limits.** It has headless runs with NDJSON, MCP with per-tool permission rules,
auto-compaction, resume by id, skills compatible with `.claude/skills`, many providers and the MIT license. The
limits: an undocumented event schema and exit codes, compaction regressions in the current release line, weekly
breaking changes, a shared background server by default, and no sandbox. It fits only with a pinned version and
Runa's own parser tests.

### 2.7 Aider

**Headless.** `-m/--message` and `-f/--message-file` "process reply, then exit (disables chat mode)". Other flags
are `--yes-always`, `--no-pretty`, `--no-stream`, `--dry-run` and `--auto-commits` (default on) [R1]. The scripting
page names the flag `--yes`, which does not match the options page [R2]. There is no JSON or stream-json output. An
issue opened on 2026-11-19 says "headless callers currently have no structured machine-readable output channel"
(#6003), and PR #6043 (`--events-jsonl`) is open [R3][R4]. "The python scripting API is not officially supported
or documented" [R2]. Exit codes are not documented [R1].

**MCP.** No release has an MCP client; the options reference has no MCP option [R1]. In the tracker, the native MCP
client PR #5694 was closed on 2026-09-09 without being merged, and PR #5539 and issue #4506 (native MCP, open since
2025-09-09) are still open [R5]. Third-party projects wrap Aider *as* an MCP server, which is the opposite of what
Runa needs.

**Tool-call reliability and long sessions.** Aider does not use tool calls for edits; it uses text edit formats
(whole, diff, udiff, editor-*) [R6]. Chat history is summarised by a weak model past `--max-chat-history-tokens`
[R1]. "Aider never _enforces_ token limits, it only _reports_ token limit errors from the API provider" [R7]. A repo
map (default 1k tokens) is sent with each request [R8]. This is robust for edits, but it cannot call Runa's tools
at all.

**Resume and interruption.** No session ids. `--restore-chat-history` reloads `.aider.chat.history.md` from the
repo [R1]. On Ctrl-C "the partial response remains in the conversation" [R9].

**Sandbox fit.** No sandbox of its own. It writes `.aider*` files into the repo and adds them to `.gitignore` by
default, and auto-commits are on by default [R1]. Both clash with Runa's worktree and commit rules unless turned
off. Config is read from `.aider.conf.yml` and `.env` in home, git root and cwd [R10]. Network: analytics are
enabled "for a random subset of users" unless turned off (`--analytics-disable`), update checks are on by default,
and model metadata is fetched [R11][R1][R12]. Open security reports affect headless use: in #5955 a shell-command
confirmation resolves to "yes" when stdin is at EOF; in #5885 a repo `.aider.conf.yml` can run commands through
`notifications-command`/`editor` without confirmation; #6040 and #6041 report more command execution at startup
[R13][R14][R15]. These were not verified, and no maintainer replies were visible.

**Cost, tokens and limits.** Tokens and cost appear only as console text (`Tokens: 3.1k sent, 128 cache hit, 1.4k
received.`), and the docs call the token counts estimates [R3][R7]. Rate-limit handling relies on provider errors
and litellm, with specific fixes such as no retry on insufficient credits (v0.81.0) [R12]. There is no structured
limit signal.

**Auth and licensing.** Own API keys only (env, `--api-key`, `--set-env`), plus OpenRouter OAuth [R18][R19][R12].
License: Apache-2.0 [R17].

**Maturity.** About 50k stars and 1.4k open issues [R17]. The latest PyPI release is 0.86.2 (2026-02-12), the only
release in the last 12 months; the one before was 0.86.1 on 2025-08-13 [R16]. GitHub still marks v0.86.0 as
"Latest" [R17]. PRs are still opened (newest seen #6054, 2026-11-28), but releases have stalled [R4].

**Skills, plugins, hooks.** None. The closest things are `--read CONVENTIONS.md` for conventions,
`--lint-cmd`/`--test-cmd`/`--auto-test` for checks, and `--load` for a file of `/commands` [R1].

**Verdict: not usable.** Aider has no MCP client, so it cannot call `task_report` or any other Runa tool. It also
has no structured output, no session ids, an unsupported scripting API, one release in twelve months, and open
security reports about headless confirmations. It is a pair-programming tool, not an orchestrable agent backend.

### 2.8 Direct model APIs with Runa's own loop

Here **Runa owns the agent loop**: it calls a model API, runs the requested tools (shell, file edits and its own
workflow tools) inside its own sandbox, sends the results back and repeats. "Headless" is given by construction;
the question per criterion becomes "what must Runa build, and what does the API give for free". This covers the
Anthropic Messages API, the OpenAI Responses API (with Chat Completions for comparison) and the Google Gemini API
(Developer API and Vertex AI). The agent SDKs are noted where they matter.

| Criterion | Anthropic Messages API | OpenAI Responses API | Gemini API |
|---|---|---|---|
| Tool loop | `tool_use` / `tool_result`, parallel calls, `pause_turn` [N1][N12] | `function_call` / `function_call_output`; reasoning items must be passed back [P1] | `functionCall` / `functionResponse`; thought signatures must be passed back [M2][M5] |
| Shell / edit tools | `bash` and text-editor schemas; the client runs them [N2][N3] | `shell` and `apply_patch`; the client runs them (hosted shell also exists) [P2][P3] | none for the client; Runa defines its own functions [M1][M4] |
| MCP | MCP connector (beta): public HTTPS only, tools only, allow/deny per tool [N4] | hosted `mcp` tool: public URL or Secure MCP Tunnel, `allowed_tools` [P4] | `mcp_server` tool†; Python SDK MCP is experimental; not in Gemini 3 Interactions [M1][M3][M16] |
| Compaction | server compaction (beta) plus context editing (beta) [N5][N6] | server compaction (`context_management`) plus stateless `/responses/compact` [P6][P7] | none found; Runa must summarise [M9][M11] |
| State / resume | stateless; Runa stores the transcript [N2][N11] | `previous_response_id` (30 days) or stateless with encrypted reasoning; background mode with cancel [P5][P8] | `generateContent` is stateless; Interactions API keeps state (55 days paid) [M3] |
| Usage reporting | input, output, cache read/write, server tool use [N11] | input, cached, cache write; reasoning tokens not verified [P14][P7] | prompt, cached, candidates, thoughts, tool-use prompt, total [M5] |
| 429 semantics | `rate_limit_error` with `retry-after`; spend cap without it; 529 overloaded [N9][N10] | `slow_down` plus billing codes under `insufficient_quota`; 503 overloaded [P10] | `rate_limit_exceeded`, `quota_exceeded`, `too_many_requests`; spend cap per 10 min [M4][M13] |
| Go SDK | `anthropic-sdk-go` v2, Apache-2.0 [N16] | `openai-go` v3, Apache-2.0 [P19] | `google.golang.org/genai`, Apache-2.0 [M15] |
| Verdict | **usable** | **usable** | usable with limits |

**What any Runa-owned loop must build** (the same for all three APIs; §2.9–2.11 note where an API takes a part off
Runa's hands):

1. **The tool loop.** Send a request, read the stop or finish reason, run every tool call (parallel calls
   included), return all results in one message, and repeat until the turn ends. Stop conditions are a turn limit,
   a budget limit, cancellation and a refusal. Anthropic's guidance: agents are "typically just LLMs using tools
   based on environmental feedback in a loop" and should have "stopping conditions (such as a maximum number of
   iterations)" [N20].
2. **Coding tools.** Shell (timeout, output truncation, killing the process group); read or view, edit (string
   replace or patch) and write a file; glob and grep; path containment to the worktree. Today the CLI brings all of
   these. With an API, Runa implements them in Go, inside its own sandbox (`sandbox.Policy.Run`,
   `internal/sandbox/sandbox.go:371`).
3. **Runa's workflow tools.** `task_report`, `blocker_raise`, `memory_*` and the others are served by Runa's MCP
   server (`internal/mcp/`, about 10.5k lines without tests). An own loop either (a) acts as an MCP client of that
   server over stdio and exposes its tools as function declarations, using the official Go MCP SDK, which has a
   client API and is at v1.x [X2][X3], or (b) calls the handlers in-process. Either way no provider remote-MCP
   feature is needed. Those features require a publicly reachable server [N4][P4][M1], which a sandboxed Runa server
   is not.
4. **Context management.** Use the API's compaction where it exists; otherwise summarise, or clear old tool
   results. Anthropic calls clearing old tool results "one of the safest lightest touch forms of compaction" [N21].
5. **State and resume.** Persist the transcript, including provider-specific opaque items (reasoning items, thought
   signatures, compaction items), so a parked task can resume later.
6. **Interruption.** Cancel the HTTP stream, kill running tool processes, record a clean "interrupted" state.
7. **Cost accounting.** Map each provider's usage fields to `cost_record` (input, cache read, cache write, output)
   and price them with `internal/pricing`; the CLI's `total_cost_usd` no longer exists.
8. **Retries.** Handle rate limits, overload and spend caps with the right backoff, and stop retrying when only a
   human can fix the problem.
9. **What the CLI gives on top.** Hooks (breaker, Stop, lint-on-edit, memory hook), skills, subagents (Explore),
   permission modes and the event stream that the session log and UI read. An own loop rebuilds these, or lists them
   as "not supported" in the matrix.

### 2.9 Anthropic Messages API

**Tool loop and tool-call reliability.** Client tools end a response with `stop_reason: "tool_use"`; Runa runs each
`tool_use` block and returns `tool_result` blocks [N1]. Several `tool_use` blocks can arrive at once, and all
results go back in one user message, one per `tool_use_id` [N2]. `tool_choice` can switch parallel calls off with
`disable_parallel_tool_use` [N1]. Some models reject forced tool use (`any`/`tool`) with a 400 [N22]. The stop
reasons are `end_turn`, `max_tokens`, `stop_sequence`, `tool_use`, `pause_turn`, `refusal` and
`model_context_window_exceeded`† [N11]. `pause_turn` means the request is resent unchanged with no new user
message† [N12]. A truncated `tool_use` at `max_tokens` means a retry with more output tokens† [N12]. The docs warn
against adding text right after `tool_result` blocks, because the model may then end its turn [N12].

Anthropic defines the coding tools, but the client runs them. `bash_20250124` "is schema-less", and the
application owns "the shell process, the timeout, and the safety checks" [N2]. The text editor
`text_editor_20250728` (`str_replace_based_edit_tool`) offers view, str_replace, create and insert† [N3]. A memory
tool (`memory_20250818`) is client-side as well: "Memory lives entirely in your application" [N7]. Runa writes the
executors, not the tool descriptions, which are the ones the models are trained on. A beta "tool runner" helper in
the SDKs can run the loop [N1]; it was not evaluated.

**MCP.** The MCP connector (beta header `mcp-client-2026-09-15` or `mcp-client-2025-11-20`) connects only remote
servers: "The server must be publicly exposed through HTTP ... Local STDIO servers cannot be connected directly"
[N4]. It supports "only tool calls", with allow/deny lists per tool in an `mcp_toolset`, and it is not eligible for
zero data retention [N4]. Runa would bridge its tools as client tools (§2.8 item 3).

**Long sessions.** Server-side compaction "replaces the older turns of a conversation with a summary that Claude
writes on the server". It is beta (`compact-2026-09-04`) and runs on demand or at a token threshold [N5]. Context
editing (`context-management-2025-06-27`) clears old tool results (`clear_tool_uses_20250919`, default trigger
100,000 input tokens, keeps 3 tool uses) and old thinking blocks [N6]. The docs say "for most use cases,
server-side compaction is the primary strategy" [N6]. Current models have 1M-token context windows and up to 128K
output tokens [N19]. Runa only switches compaction on and persists its output; both features are beta.

**Resume and interruption.** The API is stateless: "Nothing about your shell session travels between requests"
[N2][N11]. Resume means Runa replays its stored transcript; no server state can expire, but Runa stores all of it.
Errors can arrive after a 200 response, mid-stream, and the SDK does not retry those [N10]. Long outputs should be
streamed [N10]. Cancelling a stream was not documented in the pages read. The Claude Agent SDK has session resume
and fork [N13] (see below).

**Sandbox fit.** Client tools "run in your application"; server tools (web search, web fetch, code execution, tool
search) "run on Anthropic's infrastructure" [N1]. With client tools only, everything runs in Runa's sandbox, and the
process that talks to the API needs only the API host.

**Cost, tokens and limits.** `usage` has `input_tokens`, `output_tokens`, `cache_creation_input_tokens`,
`cache_read_input_tokens`, a 5m/1h `cache_creation` breakdown and `server_tool_use`† [N11]. These map one-to-one
onto `cost_record`, the same fields Runa already reads from the CLI (`internal/stream/decoder.go:20-34`). The
default cache TTL is 5 minutes, 1 hour can be selected; writes cost 1.25× (5m) or 2× (1h), reads 0.1× or less [N8].
The rate-limit headers are `anthropic-ratelimit-{requests,tokens,input-tokens,output-tokens}-{limit,remaining,reset}`
plus `retry-after`, and cache reads do not count toward input-token limits [N9]. 429 cases [N9]: `rate_limit_error`
carries `retry-after`; a spend-cap 429 (`enforced_spend_limit_reached`) has none, and retries fail until access
resumes; `ramp_limit_exceeded` covers fast ramp-ups; an organisation's own spend limit returns a 400. Overload is
529 `overloaded_error` [N10]. The SDKs retry 408, 409, 429 and 5xx twice by default, honour `retry-after` and
otherwise back off from 0.5 s to 8 s [N10]. Runa must treat the spend-cap 429 as a stop, not a retry; under rule
fd2dac31 that becomes one clear founder action.

**Auth and licensing.** API key (`x-api-key`), with workspaces [N11]. Under the Commercial Terms the customer owns
outputs, Anthropic does not train on customer content, and customers may build products on the API [N15]. Section
D.4 bars using the Services "to build a competing product or service" [N15]; Runa is an orchestrator, not a model
vendor, but counsel should confirm. The Go SDK is Apache-2.0 (earlier versions were MIT) [N16].

**Maturity.** The docs send `anthropic-version: 2026-10-21` [N11]. `anthropic-sdk-go` is at `v2.15.0` and needs Go
1.25+ [N16]. Older model IDs retire on fixed dates, for example `claude-sonnet-4-5` on 2026-11-30 [N11]. The
features Runa would lean on (MCP connector, compaction, context editing) are beta; the core tool loop is not.

**Claude Agent SDK.** It is Python/TypeScript only and bundles the Claude Code CLI (the Python wheel ships it)
[N13][N17]. Its features (tools, hooks, subagents, MCP, permissions, sessions, skills, plugins) are what Runa already
gets from the CLI [N13]. Its auth rules match the CLI's: third parties may not offer claude.ai login "for their
products, including agents built on the Claude Agent SDK" [N13]. Subscription OAuth is "intended exclusively for
purchasers" of those plans, and developers should use API keys [N14]. For a Go service that already drives the CLI
it adds nothing; it is not a separate backend.

**Verdict: usable.** The most complete API for an own loop: client-run bash and editor schemas, server compaction
and tool-result clearing, a stateless model that suits Runa's own state, usage fields that match `cost_record`,
well-documented 429/529 semantics, and an official Go SDK. The features that save work are beta, and the loop
duplicates what Runa already gets from the Claude CLI. It is best as the reference implementation of a
provider-neutral Runa loop, not as a replacement for the CLI.

### 2.10 OpenAI Responses API (and Chat Completions)

**Tool loop and tool-call reliability.** Tool calls arrive as `function_call` items (`call_id`, `name`, JSON
`arguments`), and Runa returns `function_call_output` items [P1]. For reasoning models, "any reasoning items
returned in model responses with tool calls must also be passed back with tool call outputs" [P1]. In stateless use
Runa requests `reasoning.encrypted_content` and replays it [P5][P7]. `parallel_tool_calls: false` turns parallel
calls off† [P1]. OpenAI defines coding tools that the client runs: `shell`, a "local shell runtime that you host and
execute yourself", whose results return as `shell_call_output`† (a hosted variant also exists) [P2]; and
`apply_patch`: "Your application applies each operation and returns its result" (`create_file`, `update_file`,
`delete_file`) [P3]. Runa writes the executors but gets tool descriptions tuned for the models. Chat Completions
"remains supported, Responses is recommended for all new projects" [P11]. Only Responses has compaction, the
`shell` and `apply_patch` tools and encrypted reasoning, so a new loop should target Responses. The Assistants API
shut down on 2026-08-26 [P12].

**MCP.** The hosted `mcp` tool (`server_url`) speaks streamable HTTP or HTTP/SSE. The server must be on "the public
Internet", or reached through a Secure MCP Tunnel (`tunnel_id`) [P4]. `allowed_tools` filters the tools, and
`require_approval` defaults to approval per call [P4]. The API does not store the `authorization` value, so it is
resent on every request [P4]. The OpenAI Agents SDK bridges MCP on the client side (`MCPServerStdio`,
`MCPServerStreamableHttp`) [P17]. Its own docs say to use the Responses API directly "when you want to own the
loop, tool dispatch, and state handling yourself" [P16], which is Runa's case. Runa would bridge its tools as
function tools (§2.8 item 3).

**Long sessions.** `context_management: [{"type": "compaction", "compact_threshold": …}]` compacts on the server
when the threshold is crossed (minimum 1000) and emits an encrypted `compaction` item [P7][P6]. The standalone
`/responses/compact` endpoint is "fully stateless and ZDR-friendly", and its output must not be pruned [P6].
Compaction "can reduce cache reuse" [P14]. Current flagship models have a 1.05M context window and 128K output
[P15]. The pages read did not mention a `truncation` parameter.

**Resume and interruption.** Server state works through `previous_response_id`, with responses kept for 30 days by
default; `store: false` turns storage off [P5]. Background mode (`background: true`) runs long responses that the
client polls; `POST /v1/responses/{id}/cancel` cancels them ("Canceling twice is idempotent"), and streams resume
from `starting_after` [P8]. Background mode stores data temporarily "even when you set `store` to `false`" [P8].
Stateless replay with encrypted reasoning plus `/responses/compact` survives a task that stays parked longer than
30 days, so it fits rule fd2dac31 better.

**Sandbox fit.** Function tools run "on the application side" [P1]. Hosted tools (hosted shell in OpenAI
containers, remote MCP calls made by "the API") run at OpenAI [P2][P4]. With local `shell`, `apply_patch` and
function tools only, all execution stays in Runa's sandbox.

**Cost, tokens and limits.** `usage` reports `input_tokens_details.cached_tokens` and `cache_write_tokens` [P14],
and input and output tokens† [P14]. `output_tokens_details.reasoning_tokens` was not verified in the part of the
reference that was read [P7]. The headers are `x-ratelimit-{limit,remaining,reset}-{requests,tokens}` plus
`Retry-After` [P9]. A 429 is either a rate limit (`rate_limit_error`, code `slow_down`) or a billing stop
(`credit_balance_exhausted`, `organization_spend_limit_exceeded`, `project_spend_limit_exceeded`,
`organization_usage_limit_exceeded`), and "the broader `error.type` can still be `insufficient_quota`" [P10].
Overload is 503 `server_is_overloaded` [P10]. The guidance: "Don't retry quota, billing, or other errors that
require you to take action" [P9]. The SDKs retry 429 and 503 [P9]. Runa must split the two 429 kinds by `code`.

**Auth and licensing.** API keys, with limits per organisation and project [P9]. API data is not used for training
unless the customer opts in. Zero data retention forces `store: false`, and Conversations are not ZDR-eligible
[P13]. The Services Agreement (effective 2026-01-01) gives the customer ownership of output and bars OpenAI from
using customer content to improve the services without consent [P20]. `openai-go` is Apache-2.0 [P19]; the Agents
SDK is MIT [P18].

**Maturity.** `openai-go` is at v3 (example pin `v3.108.0`) and needs Go 1.26+ [P19]. The Agents SDK
(Python/TypeScript) has about 31k stars [P18]. Model generations turn over quickly: the `gpt-5.x-codex` models were
shut down on 2026-07-23, and the current line is GPT-6.2 [P12][P15]. Model IDs should be configuration, not code.

**OpenAI Agents SDK.** Python/TypeScript, with MCP bridging, sessions, tracing and guardrails [P16][P17]. It is not
usable from Runa's Go backend without a sidecar. If Runa wants OpenAI's ready-made loop, the Codex CLI (§2.5) is
the closer fit.

**Verdict: usable.** Client-run `shell` and `apply_patch`, server and stateless compaction, a choice of server state
or stateless replay, background mode with cancel, clear rate-limit headers, separate billing-stop codes and an
Apache-2.0 Go SDK. The limits are the opaque items (encrypted reasoning and compaction items) that Runa must replay
exactly, a remote MCP that needs a public URL or tunnel, and fast model turnover.

### 2.11 Google Gemini API (Developer API and Vertex AI)

`ai.google.dev/gemini-api/docs/*` now redirects to `aistudio.google.com/docs/*`, and Vertex AI pages to
`docs.cloud.google.com`; §6 lists the final URLs.

**Tool loop and tool-call reliability.** Gemini has two APIs. `generateContent` uses `functionCall` (`name`, `args`,
optional `id`) and `functionResponse` [M5]; it is "fully supported" but no longer the recommended surface. The
Interactions API is GA "as of June 2026" and recommended for new projects; tools return as `function_call` steps,
answered with `function_result` steps (`name`, `call_id`, `result`) [M3][M7]. "The model *doesn't* execute the
function itself" [M1]. Parallel and compositional calls are supported; on Vertex, parallel results are matched by
`id` (v1beta1) or by name and order (v1)† [M19]. Thought signatures are the main trap: in stateless mode they must
be returned with the next request, and missing ones cause `missing_thought_signature` /
`MISSING_THOUGHT_SIGNATURE` or a 400 "Tool call part is missing thought_signature" [M2][M4][M5][M6]. The
Interactions API with `store: true` handles them for the client [M2]. Tool-related finish reasons include
`MALFORMED_FUNCTION_CALL`, `UNEXPECTED_TOOL_CALL` (an undeclared tool), `TOO_MANY_TOOL_CALLS` and `CONTINUATION`
(output limit reached, continue with a token) [M5]; Runa's loop needs a retry path for each. No retry guidance for
malformed calls was found. The pages read document no client-side shell or file-edit tool; an error example lists
tool types `bash` and `filesystem`, but no docs for them were found [M4], and Computer Use covers only UI actions
[M7]. Runa writes both the executors and the tool descriptions.

**MCP.** A server-side `mcp_server` tool (`url`, `headers`, `allowed_tools`, streamable HTTP only) has Google's
servers call the MCP URL† [M1]. For Interactions, "Gemini 3 does not support remote MCP, this is coming soon" [M3].
The Python SDK has "experimental" built-in MCP (an MCP `ClientSession` passed in `tools`) [M16]. No MCP or automatic
function calling was found for the Go SDK [M15]. Runa would bridge its tools as function declarations (§2.8 item
3). Google's Agent Development Kit has a Go version (`google.golang.org/adk/v2`, Apache-2.0, Go 1.26.10+) with MCP
tool support and "context compression" [M17][M18]; it would be a large new dependency for one provider.

**Long sessions.** Gemini 4 models have a 1M context "shared across input, thinking, and output tokens"; Gemini 3
and 2.5 have separate 1M input and 64K output budgets [M9][M10]. **No server-side compaction was found**
[M9][M11]. Runa must summarise or clear tool results itself, or adopt ADK's compression [M18].

**Resume and interruption.** `generateContent` is stateless [M3]. Interactions keeps history behind
`previous_interaction_id` for 55 days on paid tiers and 1 day on the free tier; tools, system instruction and
generation config must be re-sent on every call ("The API doesn't store tool declarations between requests")
[M3][M6]. `store=false` rules out background runs and `previous_interaction_id` [M3]. No explicit cancel endpoint
was found; a client cancel shows up as error `cancelled` (HTTP 499) [M4]. Stateless replay is again the model that
survives long parks.

**Sandbox fit.** Function calls run on the client [M1]. The built-in code execution tool is Python only, runs in
Google's environment with a 30 s limit and does not touch the client [M8]. The `antigravity-preview` managed agent
runs in a Google-hosted sandbox [M10], which is not Runa's. With function tools only, all execution stays in Runa's
sandbox.

**Cost, tokens and limits.** `usageMetadata` has `promptTokenCount` (including cached tokens),
`cachedContentTokenCount`, `candidatesTokenCount`, `toolUsePromptTokenCount`, `thoughtsTokenCount` and
`totalTokenCount` [M5]; Interactions reports cache hits in `usage.total_cached_tokens` [M11]. Runa must subtract the
cached tokens from the prompt count to fill `cost_record`. Thinking tokens bill at the output rate [M12]. Implicit
caching is on by default, but on Gemini 4 an agent-loop request caches only if it adds at least 2,050 tokens;
explicit caching is not supported on Interactions or Gemini 4 [M11]. The 429 errors are `rate_limit_exceeded`,
`quota_exceeded` (daily) and `too_many_requests` [M4]. Limits are counted per project as RPM, TPM and RPD, and RPD
resets at midnight Pacific time [M13]. Each tier also has a spend cap per 10 minutes (Tier 1: $10), whose breach is
a `429 RESOURCE_EXHAUSTED` [M13]; a busy Runa company on Tier 1 would hit it often. The Python SDK retries 429 and
5xx up to 4 times (about 1 s to 60 s), and 400, 402 and 403 should not be retried [M6]. Whether a 429 carries
`RetryInfo` details was not found. Prices change on 2026-12-01 for some models; Gemini 4 Carbon goes from $2/$10 to
$4/$20 per MTok [M12].

**Auth and licensing.** The Developer API uses an API key (`x-goog-api-key`); Vertex AI / "Gemini Enterprise Agent
Platform" uses the project with Application Default Credentials; the Go SDK supports both [M15][M19]. The Additional
Terms (effective 2026-03-23) require business use only and age 18+, require paid services for apps reachable from
the EEA, Switzerland or the UK, and let Google use content on unpaid tiers "to provide, improve, and develop Google
products", with human review [M14]. Runa should require a paid key or Vertex. The SDKs and ADK Go are Apache-2.0
[M15][M16][M17].

**Maturity.** The Interactions API has been GA since June 2026 [M3]. `go-genai` supports Interactions and advises
pinning `< 2.0.0`; no release tag or GA label was found [M15]. Beta features exist only on `/v1beta` [M6]. Model
turnover is fast: `gemini-2.5-pro` and `-flash` requests are rerouted on 2026-12-01, and Gemini 4 and 3.6+ will
reject `temperature`, `top_p` and `top_k` in a future release [M10][M6].

**Verdict: usable with limits.** Function calling, client execution, usage fields, an Apache-2.0 Go SDK and Vertex
auth all work for an own loop. Runa must build more than with the other two: its own shell and edit tool
definitions, its own compaction, thought-signature handling, and retry paths for malformed or undeclared tool
calls. The terms require a paid tier, and the Interactions API is young. Build it after Anthropic and OpenAI, on
the same loop.

### 2.12 Build effort: wrapping a CLI vs. an own loop

Estimates from this research and the size of Runa's current code; nothing was built or measured.

**Wrapping a CLI.** Runa's Claude-specific process layer is small: `stream/decoder.go` is 102 lines, `claudecli` is
about 225 lines without tests, and the flag building lives in `supervisor.go`. The sandbox package (about 1.7k
lines) and the MCP server (about 10.5k lines) are shared. A second CLI needs an argument builder, an event decoder
for its JSONL, a usage mapper, sandbox profile entries (config home, model hosts) and a fake executable for tests in
the style of `internal/fakeclaude`. Estimate: **about 0.8–1.5k lines of Go including tests, 1–2 engineer-weeks per
CLI**, on top of the interface (§4). Prompt and tool tuning come from the vendor.

**A minimal Runa-owned loop:**

| Component (from §2.8) | First provider (Go, incl. tests) | Next: Anthropic / OpenAI | Next: Gemini |
|---|---|---|---|
| Provider-neutral loop: turns, parallel calls, stop and budget limits, cancel | 600–900 lines | shared | shared |
| Provider adapter: request mapping, streaming, opaque items, usage mapping, error and 429 classification | 500–800 lines | SDK carries most of it | plus thought signatures and finish reasons |
| Coding tools: shell with process-group kill, view, edit or patch, write, glob, grep, path containment | 1,000–1,500 lines | executors only (schemas given) | executors and schemas |
| Runa tools as functions (MCP client over stdio, or in-process) | 300–500 lines | shared | shared |
| Context management | 100–300 lines (switch on server compaction) | as left | 400–700 lines (own summarise and clear) |
| Transcript persistence and resume | 400–600 lines | shared | shared |
| Event stream for the session log and UI; cost into `cost_record` | 300–500 lines | shared | shared |
| **Total** | **about 3.2–5k lines, 4–7 engineer-weeks** | **+1–2 weeks per provider** | **+2–3 weeks** |

Not in the minimal loop: hooks, skills, subagents (Explore) and permission modes. Each is roughly another 1–2
weeks, or a "not supported" entry in the matrix. A minimal loop can still be good: mini-swe-agent is about 100
lines of Python with bash as its only tool and reports over 74% on SWE-bench Verified [X4]. The model carries most
of the quality; Runa's extra cost lies in the production parts (workflow tools, cost accounting, resume,
cancellation, the event stream, safety in the sandbox).

The own loop buys features that work on every provider once built (a smaller matrix), no CLI churn (§2.5 removed
flags, §2.6 weekly breaking changes), no CLI config homes to sandbox, and exact control over cost and retries. It
costs the weeks above, ongoing work on tool descriptions and system prompts that a CLI vendor otherwise does, and
owning compaction quality on Gemini.

## 3 Support matrix

Legend: **yes** = supported, **limited** = works with a gap or a Runa-side workaround, **no** = not supported. The
Claude CLI column is today's baseline (§1). For the three API columns, "own loop" means the minimal Runa-owned loop
of §2.12; a feature outside it is **no (build)** with the effort in §2.12.

| Runa feature | Claude CLI (baseline) | Gemini CLI | Antigravity CLI (`agy`) | Codex CLI | OpenCode | Aider | Own loop: Anthropic API | Own loop: OpenAI API | Own loop: Gemini API |
|---|---|---|---|---|---|---|---|---|---|
| **Headless start, machine-readable events** | yes: `-p` stream-json in and out (`supervisor.go:402-412`) | yes: `-p -o stream-json`, field names undocumented [G1] | yes: `stream-json` in and out, documented envelope [A4] | yes: `exec --json` JSONL [C1] | limited: NDJSON schema only in community docs [O1][O14] | no: text only [R3] | yes: Runa owns the loop [N1] | yes: Runa owns the loop [P1] | yes: Runa owns the loop [M1] |
| **MCP tools** (`task_report` etc.) | yes: stdio `--mcp-config --strict-mcp-config` (`supervisor.go:282-291`, `:409`) | yes: stdio with include/exclude tools [G6] | limited: stdio works, but tools must be allowed explicitly or are soft-denied with exit 0 [A4][A6] | yes: stdio, `required` fails fast; raise `tool_timeout_sec` [C1][C3] | yes: stdio, per-tool permission rules [O5] | **no: no MCP client [R1][R5]** | yes: Runa bridges its stdio server via Go MCP client [X2]; remote MCP needs a public URL [N4] | yes: same bridge; hosted MCP needs public URL or tunnel [P4] | yes: same bridge; no MCP in the Go SDK [M15] |
| **Tool policy** (capabilities, path rules, secret denies) | yes: `--tools`, `--allowedTools`, deny rules (`store/tools.go:12-16`; `supervisor/tools.go:328-373`) | limited: approval modes and MCP filters only; path denies need Runa's sandbox [G2][G6] | limited: permission rules, but denied tools exit 0 [A4][A6] | limited: sandbox modes and MCP allow/deny; no path read rules documented [C3][C4] | limited: permission rules; default allows all [O4] | no: no tool model [R6] | yes: Runa defines every tool [N1] | yes: Runa defines every tool [P1] | yes: Runa defines every tool [M1] |
| **Skills** (memory, company, own; load tracking) | yes: `--plugin-dir` + `Skill` tool, loads from tool_use (`memory_skills.go:23`, `:141-151`) | limited: `SKILL.md` + `activate_skill` with consent; other dirs [G13] | limited: `.agents/skills`, invoked as `/<skill>`; load tracking unverified [A3][A13] | limited: `.agents/skills`; loaded by file read, so load tracking needs a new detector [C12] | limited: reads `.claude/skills` via a `skill` tool; delivery path differs [O17] | no: none [R1] | no (build): skill tool in own loop, ~1–2 weeks (§2.12) | no (build): as Anthropic | no (build): as Anthropic |
| **Hooks** (breaker PreToolUse, Stop, lint-on-edit, memory hook) | yes: settings hooks, exit 2 blocks (`supervisor/tools.go:497-643`) | limited: `BeforeTool`/`AfterTool`/`AfterAgent`, exit 2; payload adapter needed [G14] | limited: `PreToolUse`/`PostToolUse`/`Stop`; payload adapter needed [A8] | limited: 14 events incl. `PreToolUse`/`Stop`; trust review; hooks under `exec` not stated [C11] | limited: JS plugins only, hook names unverified [O12] | no: none [R1] | no (build): in-process calls of breaker, lint and memory logic per tool call (§2.12) | no (build): as Anthropic | no (build): as Anthropic |
| **Sandbox** (Runa's fs and network policy) | yes: CLI's own bwrap with Runa's policy, `failIfUnavailable` (`sandbox.go:262-283`) | limited: own sandbox has no bwrap option; Runa wraps the whole process (§4.4) [G9] | limited: own sandbox may have no effect under bwrap; Runa wraps the process [A9] | limited: own bwrap like Claude's, but network is on/off, no domain list [C4][C7] | limited: no sandbox at all; Runa wraps the process [O4] | no: none, plus auto-commits and `.aider*` files [R1] | yes: client tools run in `sandbox.Policy.Run` (`sandbox.go:371`) [N1] | yes: as Anthropic [P1] | yes: as Anthropic [M1] |
| **Cost caps** (hard stop and live estimate) | yes: `--max-budget-usd` plus per-turn estimate (`supervisor.go:225-244`, `:790-837`) | limited: no budget flag; usage only in `result` [G1] | limited: no budget flag; usage per envelope [A4] | limited: no budget flag; usage per turn, maybe only at the end [C1] | limited: no budget flag; cost per step [O14] | no: console text [R3] | yes: usage per request, Runa stops the loop [N11] | yes: as Anthropic [P14] | yes: as Anthropic [M5] |
| **Cost and token accounting** | yes: `total_cost_usd` + `usage` (`stream/decoder.go:20-34`) | limited: per-model stats, field names undocumented; no USD [G1] | yes: documented token fields; Runa prices them [A4] | yes: per-turn tokens; Runa prices them [C1] | limited: tokens and USD only in community docs [O14] | no: estimates in console text [R7] | yes: fields map 1:1 to `cost_record` [N11] | yes: cached and cache-write tokens [P14] | yes: subtract cached from prompt [M5] |
| **Limit detection** (wait vs. stop, reset time) | yes: `rate_limit_event`, result text, probe (`ratelimit.go:36-99`, `limit_probe.go`) | limited: only `error` + exit 1 [G1] | limited: `status: ERROR` + text, no quota code [A4] | limited: `turn.failed`/`error`, shape undocumented [C1][C5] | limited: 429 handling undocumented; quota exited 1 silently until #66699 [O10][O11] | no: provider text only [R12] | yes: `rate_limit_error` + `retry-after` vs. spend cap [N9] | yes: `slow_down` vs. billing codes [P10] | limited: codes known, `RetryInfo` not found; 10-min spend cap [M4][M13] |
| **Resume** | yes: Runa-chosen id, `--session-id`/`--resume` (`supervisor.go:255-259`, `:1541-1546`) | yes: `--resume <uuid>`, id from `init`; 30-day retention [G1][G8] | yes: `--conversation <id>` [A4] | yes: `exec resume <id>`, id from `thread.started` [C1] | yes: `--session ses_…` [O1] | no: no session ids [R1] | yes: Runa replays its transcript [N11] | yes: stateless replay with encrypted reasoning [P5] | yes: stateless replay with thought signatures [M2] |
| **Mid-session messages** (brief, steer, constrain, priority) | yes: stream-json on stdin (`supervisor.go:571-575`, `:672-673`) | limited: no stream input; stop and resume [G1] | yes: `--input-format stream-json` [A4] | limited: one prompt per `exec`; stop and resume [C1] | limited: stop and resume; HTTP interrupt route [O3] | no: cannot run | yes: Runa adds messages between turns | yes: as Anthropic | yes: as Anthropic |
| **Model tiers and effort** | yes: `--model`, `--effort` with fallback (`supervisor.go:405`; `effort.go:70-78`) | limited: `-m`; no effort flag found [G2] | yes: `--model`, `--effort` [A5] | limited: `-m`; effort not assessed [C2] | limited: `--model`, many providers; effort not assessed [O1] | no: cannot run | yes: model per request; Runa's tier map | yes: as Anthropic | yes: as Anthropic |
| **Structured output for one-shots** | yes: `--json-schema` (`consolidate_contract.go:96-110`) | limited: text contract fallback [G1] | yes: `--json-schema` [A4] | yes: `--output-schema` [C1] | limited: text contract fallback [O1] | limited: text contract fallback [R1] | limited: text contract; native schemas not assessed | limited: as Anthropic | limited: as Anthropic |
| **Explore subagent** | yes: `Agent(Explore)` (`supervisor/tools.go:418-428`) | limited: extension sub-agents, not mapped [G5] | limited: `--agent`, subagent steps, not mapped [A4] | limited: subagent hooks exist, not mapped [C11] | limited: subagent agents, not mapped [O7] | no: none | no (build): §2.12 | no (build) | no (build) |
| **Art previews** (`art_submit_drafts`, drift report) | yes: MCP tools (`art/prompt.go:22`, `mcp/server.go:156-158`) | yes: needs only MCP [G6] | limited: needs the explicit MCP allow rule [A6] | yes: needs only MCP [C3] | yes: needs only MCP [O5] | **no: no MCP [R5]** | yes: via the MCP bridge [X2] | yes: via the MCP bridge [X2] | yes: via the MCP bridge [X2] |
| **Chat** (text answer, image attachments) | yes: result text, image blocks (`supervisor.go:569-571`, `:1002-1007`) | limited: text; images not assessed [G1] | limited: text; images not assessed [A4] | limited: final message; images not assessed [C1] | limited: text; images not assessed [O1] | no: cannot run | limited: text; images not assessed | limited: as Anthropic | limited: as Anthropic |
| **Failure classification** | yes: result subtypes (`supervisor.go:974-984`) | yes: documented exit codes [G1] | limited: `status` enum, but soft-denies exit 0 [A4] | limited: exit codes undocumented [C1] | limited: exit codes undocumented [O2][O10] | no: undocumented [R1] | yes: stop reasons [N12] | yes: error codes [P10] | yes: finish reasons [M5] |
| **Unattended auth without terms risk** | yes: `ANTHROPIC_API_KEY` or CLI login (`sessionenv.go:18-20`) | yes: API key or Vertex [G11][G12] | limited: API key needs `modelProvider` setting; subscription login is a terms risk and keyring-bound [A11][A12] | yes: `CODEX_API_KEY` [C1][C9] | yes: API keys; no Claude subscription [O11][X1] | yes: API keys [R18] | yes: API key [N11][N15] | yes: API key [P9] | yes: paid key or Vertex [M14] |

**Backends that cannot work at all.** **Aider** cannot work: it has no MCP client, so it cannot call
`task_report`, `blocker_raise` or any other Runa tool, and every session would end `no_report` [R1][R5]. No
configuration fixes that. **`agy` with a personal Google login** cannot work unattended: the login lives in the OS
keyring, which a sandboxed session cannot reach [A11], and the terms may forbid it [A12]; `agy` with an API key or
ADC does work. The **Claude Agent SDK** is not a separate backend: it bundles the same CLI and is Python/TypeScript
only [N13][N17]. Every other candidate can work, with the limits shown.

## 4 Proposed design

> **Update (goal d19a641a): one engine per company.** The per-role `backend_policy` of §4.2 was not built. A
> company runs on exactly one engine for every role: the column `company.engine` (migration 229), `claude` by
> default. The interface landed as `internal/engine` (`engine.Engine`, `engine.Session`, `engine.Capabilities`, the
> contract suite `enginetest.Run`), not as `internal/backend`. A feature the engine lacks is skipped with a task note
> and a fallback instead of a dispatch fallback to another backend. How to add an engine:
> [docs/engines/adding-an-engine.md](../engines/adding-an-engine.md).

### 4.1 The backend interface

A new package `internal/backend` holds the interface; each backend is a sub-package (`backend/claude`,
`backend/codex`, ...). The supervisor keeps everything that is Runa's own (claims, briefs, caps, the breaker,
events, `cost_record`) and calls the backend for everything that is the tool's.

```go
// Backend is one agent runtime: a CLI Runa spawns, or Runa's own loop on a model API.
type Backend interface {
    Key() string                               // "claude", "codex", "gemini", "agy", "opencode", "loop-anthropic", ...
    Check(ctx context.Context) error           // preflight; today claudecli.Check (version, binary)
    Caps() Caps                                // what it supports; fixed in code, tested
    Models() []Model                           // tier -> model id, prices (today company.json + pricing)
    Start(ctx context.Context, s SessionSpec) (Session, error)
    OneShot(ctx context.Context, o OneShotSpec) (OneShotResult, error) // economy turns, limit probe
    ClassifyLimit(text string) (Limit, bool)   // wait (reset time) vs. stop (billing); today ratelimit.go
    Cleanup(ctx context.Context, keep func(sessionID string) bool) error // old transcripts; today orch/transcripts.go
}

type SessionSpec struct {
    RunaID, ResumeID  string        // Runa's id (run dir, log, MCP) and the backend's own id to resume, if any
    Model, Effort     string
    Dir, SystemPrompt string        // worktree; role prompt
    Brief             []Message     // first message, with images when Caps.Images
    Tools             ToolPolicy    // capabilities, allowed dirs, secret denies (store/tools.go terms, not tool names)
    MCP               MCPServer     // Runa's server: argv + env, or a socket (see 4.4)
    Sandbox           sandbox.Policy
    Hooks             HookSpec      // breaker, stop, lint-on-edit, memory: Runa's logic, the backend wires it
    Skills            []SkillDir    // memory, company and own skills as SKILL.md dirs
    BudgetUSD         float64       // 0 = none; a backend without Caps.HardBudget relies on Runa's kill path
}

type Session interface {
    Events() <-chan Event   // normalized: Init, Text, ToolUse{Name, Input, ParentID}, ToolResult{IsError}, Usage, Limit, SkillLoad, Result
    Send(m Message) error   // mid-session message; ErrUnsupported without Caps.StreamInput
    Stop(grace time.Duration) error
    Wait() (Outcome, error) // end reason, backend session id, cost, raw log path
}
```

`Caps` is a set of flags: `MCP`, `StreamInput`, `Resume`, `RunaSessionID` (Runa may choose the id),
`HardBudget`, `UsagePerTurn`, `ReportsUSD`, `LimitEvent`, `JSONSchema`, `Skills`, `SkillLoadEvents`, `PreToolBlock`,
`PostToolHook`, `StopHook`, `NativeSandbox`, `DomainAllowlist`, `Subagents`, `Images`, `Effort`. Each flag maps to a
matrix row (§3), so the matrix can be generated from code (§4.5 step c).

What moves where (from §1.12): the argv of `supervisor.go:402-422` and `consolidate.go:519-528` (plus the copy in
`playbook_induce.go`), `internal/stream`, `ratelimit.go`, `limit_probe.go`'s classification, `claudecli`, the
settings JSON (permissions, hooks, `ClaudeSettings`, skill plugin keys), the capability -> tool-name map of
`store/tools.go:12-16`, the `mcp__runa__` prefix (normalized to bare tool names in `Event`), the process names of
`orch/procreap.go:179` and the transcript cleanup all move into `backend/claude`. The `cc.*` events stay as they are
for Claude, so the UI does not change; a normalized event type is added for new backends.

### 4.2 Where the choice is made

- **Default:** Claude, for the whole company, as today. With no setting, nothing changes.
- **Override per role and department**, as a new CTO policy kind `backend_policy` with the same lookup as
  `tool_policy`: `role@department`, then `role`, then the company default (`internal/store/tools.go:60-77`). The CTO
  already owns model and tool policy, and the founder can set policy too, so no new authority is needed.
- **Why role@department and not per agent or per task.** A backend comes with its own model ids, so switching it is
  like switching a model: the stored session is useless afterwards, as `store/tier.go:65-74` already handles for
  tier changes. Switching per task would throw away resume and context every time. Capability needs follow the job,
  and the job follows role and department: engineering workers need the breaker's `PreToolUse` block for goal
  branches (§1.9) and the sandboxed shell, while Knowledge Work needs web search and the Art tools. A per-department
  setting also lets the company try a second backend on one department (for example Knowledge Work research tasks)
  with little blast radius.
- **Why not company-only.** Limits and budgets differ by provider. Spreading work over two providers is a real
  reason to use a second backend, and a single company switch cannot do that.
- **Model ids per backend.** `salary_table.model_id` and `company.json` map tier -> model for Claude only (§1.5). They
  become backend x tier -> model, with a price entry each (`internal/pricing`). The commit trailer
  (`gitcfg.go:298-303`) and `runa demo` default (`cmd/runa/main.go:52`) must take the backend's display name and
  address instead of assuming `claude-`.
- **Credentials.** One secret per backend (API key or cloud credential), in the existing secret store, passed through
  the session env allowlist (`sessionenv.go:10-20`), never a personal subscription login for non-Claude backends
  (terms: [G12][A12][X1][N14]).

### 4.3 Unsupported features: shown and handled, never silently broken

1. **Capability flags in code.** Each backend declares `Caps`. A contract test runs each backend against a fake
   executable (the `internal/fakeclaude` pattern) and fails if a declared capability does not work, or if an
   undeclared one is used.
2. **Each job kind declares what it needs.** Required capabilities block; degradable ones have a named fallback.
   - Required for every job that must report: `MCP`. Required for goal work with a shell: `PreToolBlock` (the
     breaker that refuses other goals' branches, `internal/breaker/hook.go`) and a sandbox (native or wrapped,
     §4.4). Required for Art rounds: `MCP` with the Art tools allowed.
   - Degradable, with the fallback Runa already has or can do in code: no `JSONSchema` -> the text contract
     (`consolidate_contract.go:99-102` already does this); no `Skills` -> memories stay in the digest instead of
     becoming skills; no `PostToolHook` -> lint runs at `task_report` instead of after each edit; no `Effort` -> the
     flag is left out (as `effort.go:70-78` does today); no `HardBudget` -> Runa's live estimate stops the session;
     no `StreamInput` -> priority messages and breaker notes use stop-and-resume; no `Subagents` -> the Explore line
     is left out of the brief and the prompt; no `Images` -> attachments are passed as file paths.
3. **Dispatch refuses a mismatch instead of failing late.** Before a claim, the orchestrator checks the agent's
   backend against the job's required capabilities. A mismatch never leaves the task stuck (rule fd2dac31): the
   session runs on the company default backend and an event `backend.fallback` names the missing capability. If the
   default is unavailable too, the founder gets one ask with one button that moves the role back to the default.
4. **The policy itself refuses impossible choices.** Setting `backend_policy` for a role checks the role's job kinds
   against the backend's required capabilities and rejects the change with the reason (for example "Aider has no MCP
   client: agents could not report"). Backends that can never meet the floor (`MCP`) are not offered at all.
5. **Visible in the UI.** The agent card and the role page show a backend badge with the degraded features ("Codex:
   no skills, lint at report"). Settings shows the support matrix for the installed backends, generated from
   `Caps`. The prompt's tool list (`prompt.go:1039`) only names tools the backend has.
6. **Limits and holds per backend.** The dispatch hold is per company today (§1.7). It becomes per company and
   backend, so a Claude usage limit does not stop Codex agents, and founder texts name the backend ("Codex usage
   limit reached", not "Claude usage limit reached", `dispatch_hold.go:215`). Billing stops (spend cap, credit
   exhausted) are a "stop" with one founder action, never a retry loop [N9][P10][M13].

### 4.4 Sandbox and MCP for backends without Claude's sandbox

Today Claude sandboxes the commands it runs, and the CLI plus its MCP child run outside the sandbox (§1.4). That is
why `runa mcp-agent` can open `runa.db` directly (§1.3). Two modes cover the candidates:

- **Native:** the backend sandboxes its own tool commands with Runa's policy. Claude does this fully; Codex can do
  it with bwrap but has no domain allowlist [C4][C7].
- **Wrapped:** Runa runs the whole backend process inside `sandbox.Policy` (the runner of `sandbox.go:371`, with its
  allowlist proxy), with the model API host and the backend's config home added. Gemini CLI, `agy` and OpenCode need
  this [G9][A9][O4]. The MCP server cannot then be a stdio child that opens `runa.db`, because the sandbox hides the
  data dir. Runa runs the MCP server outside and gives the backend a small stdio shim inside that relays to a unix
  socket bound into the sandbox, the same way `runa sandbox-netbridge` already relays network
  (`cmd/runa/main.go:99-106`). Backends with streamable-HTTP MCP could also reach it over the bridged socket.

### 4.5 Step plan

**(a) Claude behind the interface, no behaviour change.** Effort **L** (about 2–3 engineer-weeks; can split into a
one-shot goal and a task-session goal).
- Create `internal/backend` and `backend/claude`; move the parts listed in §4.1. Fold `playbook_induce.go`'s copy of
  the one-shot command line into `OneShot` first.
- The supervisor consumes normalized `Event`s for the breaker, cost estimate, skill loads and sandbox-failure
  detection; it still writes the raw `cc.*` events.
- Tests: golden tests that the argv, `settings.json` and `mcp.json` of a set of fixture sessions are byte-for-byte
  what they are today (recorded through `internal/fakeclaude`), plus the existing supervisor and orch tests unchanged.
- Risks: `supervisor.run` is the hottest path and about 800 lines; subtle behaviours (failed-resume heuristic,
  effort fallback, resume cost arithmetic, subagent breakers) can regress. Mitigation: golden tests first, move code
  without rewriting it, and keep `cc.*` events and UI readers untouched.

**(b) The first second backend: Codex CLI.** Effort **L** (about 1–2 weeks for the adapter, §2.12, plus 1–2 weeks
for policy, gating and UI).
- `backend/codex`: argv for `codex exec --json` and `exec resume <id>`, a per-session `CODEX_HOME` with
  `config.toml` (`[mcp_servers.runa]` with `required = true` and a high `tool_timeout_sec`, tool allow lists) and a
  `hooks.json` that calls the existing breaker and stop-hook programs through a payload adapter [C1][C3][C4][C11].
- JSONL decoder to normalized events; usage mapper and price-table rows; limit classification from
  `turn.failed`/`error`; a version pin and preflight like `claudecli.Check`; a fake `codex` executable for tests.
- `backend_policy` in the store, API and Settings; backend x tier -> model map; capability gate at dispatch;
  per-backend dispatch hold; `CODEX_API_KEY` as a company secret [C1]; model host in the network
  allowlist.
- Risks: flag churn (pin and preflight) [C1][C2][C5]; sandbox choice (native bwrap without a domain list vs. wrapped
  mode, nesting untested) [C4][C7]; cost visibility if usage arrives only at the end of a long turn [C1]; exit codes
  and SIGTERM behaviour undocumented. These must be checked with a real binary by hand, never in a gate (like
  `make e2e`).

**(c) The matrix as a maintained doc and in the UI.** Effort **M** (about 1 engineer-week).
- `docs/features/agent-backends.md` holds the matrix of §3 for the backends Runa ships. A test fails when a
  backend's `Caps` and the doc's table disagree, the same idea as the README link tests.
- `GET /api/backends` returns each backend's key, preflight state and `Caps`; Settings renders the matrix; agent
  cards show the badge; the role page shows what degrades before a change is saved.
- Risk: drift between doc and code; the test is the guard. The doc must say "not assessed" rather than guess.

**Later, not part of this plan: Runa's own loop.** Anthropic first, then OpenAI Responses, then Gemini (§2.12: about
4–7 engineer-weeks for the first provider). It needs the same interface and gains hooks, skills and Explore only by
building them once for all providers.

## 5 Recommendation

**First backend after Claude: the OpenAI Codex CLI**, with an OpenAI API key, behind the interface of step (a).

- It has the best fit of the candidates: headless JSONL with `thread_id`, resume by id, per-turn token usage
  [C1]; MCP over stdio with allow/deny lists and a `required` flag that fails fast when Runa's server is missing
  [C3][C4]; configurable auto-compaction [C4]; 14 hook events including `PreToolUse` and `Stop`, enough to carry
  Runa's breaker and stop hook [C11]; `CODEX_HOME` for per-session state [C4]; and a bubblewrap sandbox on Linux,
  the same shape as Claude today [C7].
- It is Apache-2.0 [C10], and API-key use carries no terms risk [C9].
- Its gaps have known workarounds: no USD in the output (Runa prices the tokens), no budget flag (Runa's kill
  path), skill loads by file read (a new detector or "limited" in the matrix), no domain allowlist in its sandbox
  (wrapped mode if the founder's host list matters), undocumented error shapes and exit codes (pin a version and
  check by hand).
- It also gives Runa a second provider for limits and budgets, which is the practical reason to have a second
  backend at all.
- If the founder wants Google instead, take the Gemini CLI with a Gemini API key or Vertex [G11] as the second
  backend: Apache-2.0, auto-compaction and hooks [G3][G7][G14], but undocumented usage fields [G1] and no bwrap
  option, so it needs wrapped mode [G9].

**Is `agy` / the Antigravity CLI feasible? Yes**, with conditions, and it is not the first choice.

- **Why yes:** it has the richest headless contract of all candidates: documented status, usage, conversation id,
  stream input and `--json-schema` [A4]. It has MCP over stdio with tool filters [A6], and `PreToolUse`,
  `PostToolUse` and `Stop` hooks that map onto Runa's breaker, lint and stop hooks [A8].
- **The conditions:** auth with a Gemini API key (`modelProvider: "gemini"` plus `GEMINI_API_KEY`) or ADC, never a
  personal Google login, which lives in the keyring and may breach §6 of the terms [A11][A12]; explicit MCP allow
  rules, because a denied tool is soft-denied with exit 0 and `task_report` would silently not happen [A4][A6]; and
  Runa's wrapped sandbox mode, because its own sandbox may have no effect on Linux hosts that block user namespaces
  [A9].
- **Why not first:** the license is proprietary [A1][A2], the product is six months old and had a sandbox escape
  [A2], automatic compaction is not documented [A7], and its consumer focus is exactly the subscription path Runa
  must not use [A12]. Codex has none of these problems. Revisit `agy` once automatic compaction is documented and
  Google clarifies the third-party clause.

**Not recommended:** Aider (cannot work, no MCP client [R5]) and OpenCode for now (undocumented event schema,
compaction regressions and weekly breaking changes [O8][O9][O14]). The own loop is the medium-term path once the
interface exists (§4.5), starting with the Anthropic API [N1][N5].

## 6 Sources

The CLI sources were accessed on 2026-11-29, the API sources on 2026-11-30. `developers.openai.com/codex/*` URLs
redirect (308) to `learn.chatgpt.com/docs/*`; the redirect targets are listed. `docs.claude.com` and
`docs.anthropic.com` go to `platform.claude.com`, and Agent SDK and legal pages to `code.claude.com`.
`platform.openai.com/docs/guides/*` goes to `developers.openai.com/api/docs/guides/*`.
`ai.google.dev/gemini-api/docs/*` goes to `aistudio.google.com/docs/*`, and `cloud.google.com` to
`docs.cloud.google.com`.

**Gemini CLI**
- [G1] https://geminicli.com/docs/cli/headless.md (also https://raw.githubusercontent.com/google-gemini/gemini-cli/main/docs/cli/headless.md), accessed 2026-11-29
- [G2] https://geminicli.com/docs/cli/cli-reference/, accessed 2026-11-29
- [G3] https://github.com/google-gemini/gemini-cli, accessed 2026-11-29
- [G4] https://github.com/google-gemini/gemini-cli/releases, accessed 2026-11-29
- [G5] https://geminicli.com/docs/extensions/, accessed 2026-11-29
- [G6] https://geminicli.com/docs/tools/mcp-server.md, accessed 2026-11-29
- [G7] https://geminicli.com/docs/cli/settings/, accessed 2026-11-29
- [G8] https://geminicli.com/docs/cli/session-management.md, accessed 2026-11-29
- [G9] https://geminicli.com/docs/cli/sandbox.md, accessed 2026-11-29
- [G10] https://geminicli.com/docs/resources/quota-and-pricing/, accessed 2026-11-29
- [G11] https://geminicli.com/docs/get-started/authentication.md, accessed 2026-11-29
- [G12] https://geminicli.com/docs/resources/tos-privacy/, accessed 2026-11-29
- [G13] https://geminicli.com/docs/cli/skills.md, accessed 2026-11-29
- [G14] https://geminicli.com/docs/hooks/, accessed 2026-11-29

**Antigravity CLI (`agy`)**
- [A1] https://github.com/google-antigravity/antigravity-cli, accessed 2026-11-29
- [A2] https://en.wikipedia.org/wiki/Google_Antigravity, accessed 2026-11-29
- [A3] https://antigravity.google/docs/cli/gcli-migration/, accessed 2026-11-29
- [A4] https://antigravity.google/docs/cli/headless, accessed 2026-11-29
- [A5] https://antigravity.google/docs/cli/reference/, accessed 2026-11-29
- [A6] https://antigravity.google/docs/mcp/, accessed 2026-11-29
- [A7] https://antigravity.google/docs/cli/conversations/, accessed 2026-11-29
- [A8] https://antigravity.google/docs/hooks/, accessed 2026-11-29
- [A9] https://antigravity.google/docs/sandbox/, accessed 2026-11-29
- [A10] https://antigravity.google/docs/plans/, accessed 2026-11-29
- [A11] https://antigravity.google/docs/install/, accessed 2026-11-29
- [A12] https://antigravity.google/terms, accessed 2026-11-29
- [A13] https://antigravity.google/docs/plugins/, accessed 2026-11-29
- [A14] https://raw.githubusercontent.com/google-antigravity/antigravity-cli/main/CHANGELOG.md, accessed 2026-11-29

**Codex CLI**
- [C1] https://learn.chatgpt.com/docs/non-interactive-mode.md (from https://developers.openai.com/codex/noninteractive), accessed 2026-11-29
- [C2] https://learn.chatgpt.com/docs/developer-commands?surface=cli, accessed 2026-11-29
- [C3] https://learn.chatgpt.com/docs/extend/mcp (from https://developers.openai.com/codex/mcp), accessed 2026-11-29
- [C4] https://learn.chatgpt.com/docs/config-file/config-reference, accessed 2026-11-29
- [C5] https://github.com/openai/codex/releases, accessed 2026-11-29
- [C6] https://github.com/openai/codex/issues?q=is%3Aissue+compact+OR+compaction+OR+resume, accessed 2026-11-29
- [C7] https://learn.chatgpt.com/docs/sandboxing.md (from https://developers.openai.com/codex/concepts/sandboxing.md), accessed 2026-11-29
- [C8] https://learn.chatgpt.com/docs/pricing, accessed 2026-11-29
- [C9] https://learn.chatgpt.com/docs/auth, accessed 2026-11-29
- [C10] https://github.com/openai/codex, accessed 2026-11-29
- [C11] https://learn.chatgpt.com/docs/hooks, accessed 2026-11-29
- [C12] https://learn.chatgpt.com/docs/build-skills (also https://developers.openai.com/codex/skills), accessed 2026-11-30

**OpenCode**
- [O1] https://opencode.ai/v2/docs/cli/commands/, accessed 2026-11-29
- [O2] https://opencode.ai/docs/cli.md, accessed 2026-11-29
- [O3] https://opencode.ai/v1/docs/server.md (serves the V2 HTTP API reference), accessed 2026-11-29
- [O4] https://opencode.ai/docs/permissions/, accessed 2026-11-29
- [O5] https://opencode.ai/docs/mcp-servers/, accessed 2026-11-29
- [O6] https://opencode.ai/docs/config/, accessed 2026-11-29
- [O7] https://opencode.ai/docs/agents/, accessed 2026-11-29
- [O8] https://github.com/anomalyco/opencode/issues?q=compaction, accessed 2026-11-29
- [O9] https://github.com/anomalyco/opencode/releases, accessed 2026-11-29
- [O10] https://github.com/anomalyco/opencode/issues?q=run+format+json, accessed 2026-11-29
- [O11] https://opencode.ai/docs/providers/, accessed 2026-11-29
- [O12] https://opencode.ai/docs/plugins/, accessed 2026-11-29
- [O14] https://takopi.pages.dev/reference/runners/opencode/stream-json-cheatsheet (community adapter documentation, not official), accessed 2026-11-29
- [O15] https://github.com/anomalyco/opencode, accessed 2026-11-29
- [O16] https://github.com/anomalyco/opencode/issues?q=anthropic+oauth, accessed 2026-11-29
- [O17] https://opencode.ai/docs/skills/, accessed 2026-11-29
- [O18] https://opencode.ai/docs/commands/, accessed 2026-11-29

**Aider**
- [R1] https://aider.chat/docs/config/options.html, accessed 2026-11-29
- [R2] https://aider.chat/docs/scripting.html, accessed 2026-11-29
- [R3] https://github.com/Aider-AI/aider/issues/6003, accessed 2026-11-29
- [R4] https://github.com/Aider-AI/aider/pulls, accessed 2026-11-29
- [R5] https://github.com/Aider-AI/aider/issues?q=mcp, accessed 2026-11-29
- [R6] https://aider.chat/docs/more/edit-formats.html, accessed 2026-11-29
- [R7] https://aider.chat/docs/troubleshooting/token-limits.html, accessed 2026-11-29
- [R8] https://aider.chat/docs/repomap.html, accessed 2026-11-29
- [R9] https://aider.chat/docs/usage/commands.html, accessed 2026-11-29
- [R10] https://aider.chat/docs/config/aider_conf.html, accessed 2026-11-29
- [R11] https://aider.chat/docs/more/analytics.html, accessed 2026-11-29
- [R12] https://aider.chat/HISTORY.html, accessed 2026-11-29
- [R13] https://github.com/Aider-AI/aider/issues/5955, accessed 2026-11-29
- [R14] https://github.com/Aider-AI/aider/issues/5885, accessed 2026-11-29
- [R15] https://github.com/Aider-AI/aider/issues (issues #6040, #6041, #5972), accessed 2026-11-29
- [R16] https://pypi.org/project/aider-chat/, accessed 2026-11-29
- [R17] https://github.com/Aider-AI/aider, accessed 2026-11-29
- [R18] https://aider.chat/docs/llms.html, accessed 2026-11-29
- [R19] https://aider.chat/docs/config/dotenv.html, accessed 2026-11-29

**Anthropic**
- [N1] https://platform.claude.com/docs/en/agents-and-tools/tool-use/overview, accessed 2026-11-30
- [N2] https://platform.claude.com/docs/en/agents-and-tools/tool-use/bash-tool, accessed 2026-11-30
- [N3] https://platform.claude.com/docs/en/agents-and-tools/tool-use/text-editor-tool, accessed 2026-11-30
- [N4] https://platform.claude.com/docs/en/agents-and-tools/mcp-connector, accessed 2026-11-30
- [N5] https://platform.claude.com/docs/en/build-with-claude/compaction, accessed 2026-11-30
- [N6] https://platform.claude.com/docs/en/build-with-claude/context-editing, accessed 2026-11-30
- [N7] https://platform.claude.com/docs/en/agents-and-tools/tool-use/memory-tool, accessed 2026-11-30
- [N8] https://platform.claude.com/docs/en/build-with-claude/prompt-caching, accessed 2026-11-30
- [N9] https://platform.claude.com/docs/en/api/rate-limits, accessed 2026-11-30
- [N10] https://platform.claude.com/docs/en/api/errors, accessed 2026-11-30
- [N11] https://platform.claude.com/docs/en/api/messages, accessed 2026-11-30
- [N12] https://platform.claude.com/docs/en/build-with-claude/handling-stop-reasons, accessed 2026-11-30
- [N13] https://code.claude.com/docs/en/agent-sdk/overview, accessed 2026-11-30
- [N14] https://code.claude.com/docs/en/legal-and-compliance, accessed 2026-11-30
- [N15] https://www.anthropic.com/legal/commercial-terms, accessed 2026-11-30
- [N16] https://github.com/anthropics/anthropic-sdk-go, accessed 2026-11-30
- [N17] https://github.com/anthropics/claude-agent-sdk-python, accessed 2026-11-30
- [N19] https://platform.claude.com/docs/en/about-claude/models/overview, accessed 2026-11-30
- [N20] https://www.anthropic.com/engineering/building-effective-agents, accessed 2026-11-30
- [N21] https://www.anthropic.com/engineering/effective-context-engineering-for-ai-agents, accessed 2026-11-30
- [N22] https://platform.claude.com/docs/en/build-with-claude/thinking-troubleshooting, accessed 2026-11-30

**OpenAI**
- [P1] https://developers.openai.com/api/docs/guides/function-calling, accessed 2026-11-30
- [P2] https://developers.openai.com/api/docs/guides/tools-shell, accessed 2026-11-30
- [P3] https://developers.openai.com/api/docs/guides/tools-apply-patch, accessed 2026-11-30
- [P4] https://developers.openai.com/api/docs/guides/tools-connectors-mcp, accessed 2026-11-30
- [P5] https://developers.openai.com/api/docs/guides/conversation-state, accessed 2026-11-30
- [P6] https://developers.openai.com/api/docs/guides/compaction, accessed 2026-11-30
- [P7] https://developers.openai.com/api/reference/resources/responses/methods/create, accessed 2026-11-30
- [P8] https://developers.openai.com/api/docs/guides/background, accessed 2026-11-30
- [P9] https://developers.openai.com/api/docs/guides/rate-limits, accessed 2026-11-30
- [P10] https://developers.openai.com/api/docs/guides/error-codes, accessed 2026-11-30
- [P11] https://developers.openai.com/api/docs/guides/migrate-to-responses, accessed 2026-11-30
- [P12] https://developers.openai.com/api/docs/deprecations, accessed 2026-11-30
- [P13] https://developers.openai.com/api/docs/guides/your-data, accessed 2026-11-30
- [P14] https://developers.openai.com/api/docs/guides/prompt-caching, accessed 2026-11-30
- [P15] https://developers.openai.com/api/docs/models, accessed 2026-11-30
- [P16] https://openai.github.io/openai-agents-python/, accessed 2026-11-30
- [P17] https://openai.github.io/openai-agents-python/mcp/, accessed 2026-11-30
- [P18] https://github.com/openai/openai-agents-python, accessed 2026-11-30
- [P19] https://github.com/openai/openai-go, accessed 2026-11-30
- [P20] https://openai.com/policies/business-terms, accessed 2026-11-30

**Google Gemini API**
- [M1] https://aistudio.google.com/docs/function-calling, accessed 2026-11-30
- [M2] https://aistudio.google.com/docs/thought-signatures, accessed 2026-11-30
- [M3] https://aistudio.google.com/docs/interactions-overview, accessed 2026-11-30
- [M4] https://aistudio.google.com/docs/api-errors, accessed 2026-11-30
- [M5] https://aistudio.google.com/api-reference/generate-content, accessed 2026-11-30
- [M6] https://aistudio.google.com/docs/troubleshooting, accessed 2026-11-30
- [M7] https://aistudio.google.com/docs/computer-use, accessed 2026-11-30
- [M8] https://aistudio.google.com/docs/code-execution, accessed 2026-11-30
- [M9] https://aistudio.google.com/docs/long-context, accessed 2026-11-30
- [M10] https://aistudio.google.com/docs/models, accessed 2026-11-30
- [M11] https://aistudio.google.com/docs/caching, accessed 2026-11-30
- [M12] https://aistudio.google.com/docs/pricing, accessed 2026-11-30
- [M13] https://aistudio.google.com/docs/rate-limits, accessed 2026-11-30
- [M14] https://aistudio.google.com/docs/terms, accessed 2026-11-30
- [M15] https://github.com/googleapis/go-genai, accessed 2026-11-30
- [M16] https://github.com/googleapis/python-genai, accessed 2026-11-30
- [M17] https://github.com/google/adk-go, accessed 2026-11-30
- [M18] https://adk.dev/ (from https://google.github.io/adk-docs/), accessed 2026-11-30
- [M19] https://docs.cloud.google.com/vertex-ai/generative-ai/docs/multimodal/function-calling, accessed 2026-11-30

**Cross-vendor and general**
- [X1] https://www.theregister.com/2026/02/20/anthropic_clarifies_ban_third_party_claude_access, accessed 2026-11-29
- [X2] https://github.com/modelcontextprotocol/go-sdk, accessed 2026-11-30
- [X3] https://pkg.go.dev/github.com/modelcontextprotocol/go-sdk@v1.7.0, accessed 2026-11-30
- [X4] https://github.com/SWE-agent/mini-swe-agent, accessed 2026-11-30
