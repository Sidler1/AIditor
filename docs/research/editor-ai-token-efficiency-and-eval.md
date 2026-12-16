# Editor AI: token efficiency with quality evidence, an eval method, and the cost of dropping `--resume`

- **Date:** 2026-12-16. AIditor facts were read at commit `2f012df`. Nothing in AIditor was built, run or measured.
- **Scope:** (1) repo map, structured context, prompt caching and diff output in Zed, Continue, Aider, Cline, Cursor
  and Copilot, each with its quality evidence; (2) an eval method for assistant actions; (3) what dropping `--resume`
  costs.
- **Method:** the product sites (`aider.chat`, `zed.dev`, `cursor.com`, `openai.com`, ...) were not reachable from
  this session. GitHub and arXiv were. So the **source files** of the docs, posts and benchmark data in the vendors'
  public repositories were read, and the papers on arXiv. Published pages may differ slightly.
- **Evidence marks:**
  - **[A1]**, **[Z1]**, **[P1]** ...: read for this document on 2026-12-16, listed in §7.
  - **[C]**: read in this repository (`file:line`).
  - **[B:Sn]** / **[B:§n]**: taken from [agent-knowledge-and-mcp-tools.md](agent-knowledge-and-mcp-tools.md) (source
    `Sn`, §2.6) or [agent-backends.md](agent-backends.md) (section number). The page behind it was not re-read.
  - **†**: background knowledge, **not verified**. Almost all † are about Cursor, whose sources are not public.
  - **Inference**: this report's own conclusion. "Not found" means: not in the files read.

## Summary

- **Less context can be better, not only cheaper.** In SWE-agent's ablation, showing the model the whole file instead
  of a 100-line window lowered the solve rate from 18.0 % to 12.7 %; a 30-line window also lost (14.3 %) [P1]. In
  Agentless, file skeletons found the right place more often than complete files (58.3 % against 53.7 %) at about a
  seventh of the cost [P2]. AIditor sends the whole active file on every prompt [C].
- **Diff output saves tokens but costs reliability on weaker models.** In all three complete same-model pairs in
  Aider's data, whole-file output scored higher than diff, by 2 to 11 points (§3.4) [A5][A6]. On large files the
  picture turns: there the benchmark that exists compares diff styles, and the style matters a lot (20 % to 61 %)
  [A1].
- **Repo map:** no ablation with and without a map was found for any tool. The nearest numbers are Aider finding the
  right file in 70.3 % of SWE-bench Lite tasks with its map [A4], and Agentless finding it in 78.7 % by prompting with
  the repository structure against at most 70.3 % with embeddings [P2].
- **Prompt caching** changes price, not answers. Reads cost 0.1× of input, writes 1.25× or 2× [B:S8].
- **Eval method (§5):** fixed cases per action, deterministic checks first, repeated runs, paired comparison against
  the old behaviour, and a quality margin fixed before the run. Zed and Cline keep evals of this kind in their
  repositories [Z3][L4].
- **Dropping `--resume` (§6)** loses every follow-up question. It saves tokens only in the history: about **one extra
  turn's input over a five-turn conversation** while the cache is warm, but about 12 turns' input if every turn comes
  after the cache has expired. Re-reading even a small file eats the warm saving. **Recommendation: keep `--resume`**,
  stop sending the unchanged file again, and start a new session after long gaps.
- **Likely defect found:** since Claude Code 2.1.277 a resumed headless run reports the session's running cost total
  [K1]. The plugin adds these totals up (`main.py:115`) [C], so the displayed cost is too high from the second turn on
  (§6.4). Not reproduced.

## 1. What AIditor sends today

- **One CLI run per prompt:** `claude -p --output-format stream-json --include-partial-messages --verbose`, plus
  `--model` if chosen, plus `--resume <id>` if a session id is stored (`plugins/codeclaude/main.py:146-155`) [C]. The
  id is copied under the lock at `:144` [C].
- **Context:** `build_prompt` writes the **whole text** of the active file, the selection if there is one, then the
  prompt (`:92-105`) [C]. The host passes the full editor text (`src/plugins/PluginHost.cpp:247-252`) [C]. There is no
  size limit and no outline. The CLI adds its own system prompt, tools and project instructions.
- **Usage:** the plugin reads `total_cost_usd` and sums the four token fields of `usage` into one number (`:112-126`)
  [C]. The split between fresh, cached and output tokens is lost there.
- **Planned:** multi-turn sessions (`ROADMAP.md:126`), diff preview before AI edits (`:127`), `editor.applyEdit`
  (`:128`) [C].

## 2. Overview of the six tools

| Tool | Repo map or index | Structured context | Caching | Edit output | Published quality numbers |
|---|---|---|---|---|---|
| **Aider** | Ranked repo map, 1k tokens by default [A3] | Files added by the user; the map covers the rest [A3] | Opt-in, ordered prefix, keep-alive pings [A7] | `whole`, `diff`, `udiff` and others, chosen per model [A5] | **Yes**, per model and format [A5][A6] |
| **Zed** | No map found; agent tools | Files over 16 KiB become a symbol outline with line numbers [Z1] | Sends Anthropic cache markers [Z4] | List of `old_text` / `new_text` pairs [Z2] | Pass thresholds in eval code, no results [Z3] |
| **Cline** | No index found in the docs; `search_codebase` tool [L1] | `@file`, `@folder`, sent whole [L2] | Compaction reuses the conversation's cache [L3] | `apply_patch` for GPT models, `editor` for others [L1] | Eval suite, no results found [L4] |
| **Continue** (no longer maintained [N1]) | `@codebase`: embeddings + keywords, now **deprecated** [N2] | Agent tools instead of `@codebase` [N2] | Opt-in `promptCaching` [N3] | A second "apply" model writes the final diff [N4] | Not found |
| **Copilot** (VS Code) | Semantic index `#codebase` [G1] | Summarised workspace structure "instead of the full codebase to preserve tokens" [G2] | Cache Explorer shows hit rate and first difference per request [G3] | Edits applied through a speculative decoder endpoint (Feb. 2025) [G2] | Not found |
| **Cursor** | Embedding index † | `@` symbols †; rules scoped by `globs` [B:S36] | † not known | Whole-file rewrite by a trained apply model † | Vendor posts †, not verified |

## 3. The four techniques

### 3.1 Repo map

**How it works.** Aider parses the repository with tree-sitter, builds a graph of files and their references, and
sends the most referenced symbols that fit the budget. The budget is 1k tokens by default, and the map grows
"significantly at times", above all when no file has been added to the chat [A3].

**Quality evidence:**

| Finding | Number | Source | Limit |
|---|---|---|---|
| Aider with repo map picks the right file | 70.3 % of SWE-bench Lite tasks | [A4] | No run without the map for comparison |
| Right file found by prompting with the repository structure / with embeddings / with both | 78.7 % / 67.7-70.3 % / 81.7 % | [P2] | Research pipeline with GPT-4o (May 2024) |
| Solve rate without any special search tool / with a summarised result list / with one-by-one results | 15.7 % / 18.0 % / 12.0 % | [P1] | GPT-4 Turbo, 300 tasks |
| Retrieval misses in the top 10 after adding context to each chunk and reranking | 12.9 % → 4.7 % | [H1] | 248 queries over 9 codebases; measures retrieval, not edits |

A **bad** search tool is worse than none (12.0 % against 15.7 %) [P1]. Continue dropped its embedding search in favour
of agent tools [N2]; its docs claim better accuracy but give no number.

**For AIditor (inference):** no own map now. The `claude` CLI already searches files with its tools, and no source
shows that a map on top of that helps.

### 3.2 Structured context

| Finding | Number | Source |
|---|---|---|
| File viewer: 100 lines / 30 lines / whole file | 18.0 % / 14.3 % / 12.7 % solved | [P1] Table 3 |
| Right element found from skeletons / from complete files | 58.3 % at $0.02 / 53.7 % at $0.15 | [P2] Table 2 |
| History: last 5 observations in full, older ones collapsed / full history | 18.0 % / 15.0 % solved | [P1] Table 3 |
| Same facts, placed in the middle of a long context instead of at the start or end | more than 20 % drop for GPT-3.5 Turbo | [P3] |
| OpenHands condenser: up to 2× lower cost per turn | 54 % solved, against 53 % without | [B:S42], costs [B:S41] |

The numbers are from 2023 to 2025 models. Newer models probably lose less; **how much is not known**. In the four rows
that cut something, a moderate cut did not hurt and mostly helped; the hard cut (30 lines) did hurt.

Zed's rule is the simplest to copy: up to 16,384 bytes the whole file, above that an outline; without an outline, the
first 1 KB [Z1]. The threshold is a constant in the code, and no measurement for it was found.

**For AIditor (inference):** add a size guard to `build_prompt`. Above a limit, send the selection with surrounding
lines plus the path; the CLI can read the rest itself. Find the limit with §5.5 instead of copying 16 KiB.

### 3.3 Prompt caching

- **Price (Claude API):** writes 1.25× (kept 5 minutes) or 2× (1 hour), reads 0.1×, or 0.05× for Opus 5.5 and Sonnet
  5.5. The order is tools, system, messages; a change early in the request invalidates everything after it [B:S8].
- **How long it lives in Claude Code:** the changelog treats 1 hour as normal for subscribers and 5 minutes as the
  default for API keys, where 1 hour must be switched on [K2].
- **Aider** orders the prompt as system prompt, read-only files, repo map, editable files, and can ping every 5
  minutes to keep the cache alive [A7].
- **What breaks it in Claude Code:** model switch, fast-mode toggle, a new upfront MCP server, compaction, upgrade;
  not file edits [B:S18].

**Quality evidence:** none needed for the cache itself, because the model processes the same text. The risk is
indirect. VS Code's docs warn: "Do not remove necessary instructions, tools, or context only to increase cache reuse"
[G3].

**For AIditor (inference):** the order is already right, since file and prompt come after the CLI's fixed part. The
cheap improvement is to **report the four token fields separately** instead of one sum. Without that nobody can see a
cache miss.

### 3.4 Diff output instead of whole files

**Same model, both formats.** These are all complete pairs in Aider's data files. "Valid" is the share of cases in
which all edits were well formed.

| Model (benchmark) | Diff: solved / valid | Whole file: solved / valid | Source |
|---|---|---|---|
| Qwen2.5-Coder-32B (polyglot, 225 tasks) | 8.0 % / 71.6 % | **16.4 %** / 99.6 % | [A6] |
| gemini-exp-1206 (edit, 133 tasks) | 69.2 % / 84.2 % | **80.5 %** / 100 % | [A5] |
| Llama 3.1 405B (edit, 133 tasks) | 63.9 % / 92.5 % | **66.2 %** / 100 % | [A5] |

The o1-mini pair was left out because its diff run covers only 36 of the 133 tasks. GPT-4 Turbo (April 2024) has no
whole-file run in the data, and its diff run covers only 33 tasks [A5].
Each row is one run per format on different days, so small gaps such as the Llama row may be noise.

**Across all models** on the polyglot list, the median share of valid answers is 94.2 % for `diff` (47 entries, lowest
64.4 %) and 99.6 % for `whole` (15 entries, lowest 92.9 %) (own calculation from [A6]). Stronger models manage diff
well: GPT-4.1 reaches 98.2 % valid and 52.4 % solved, against 23.1 % solved for GPT-4o of August 2024 [A6]. OpenAI
says it trained GPT-4.1 extensively on a diff format [O1].

**Large files and "lazy" answers.** On 89 refactoring tasks in large files, GPT-4 Turbo scored 20 % with
search/replace blocks and 61 % with unified diffs; answers with placeholder comments fell from 12 tasks to 4 [A1].
Aider's later results file lists 50.6 % for the same model (`gpt-4-1106-preview`) with unified diffs, so the 61 % was
not reproduced there [A8]. A later GPT-4 Turbo showed the same direction with smaller numbers (21.4 % and 34.1 %)
[A8]. Whole-file output was not part of that test.

**What makes diffs work:**

| Design choice | Effect | Source |
|---|---|---|
| No line numbers; give the old text and the new text | Recommended independently by Aider and OpenAI | [A1][O1] |
| Ask for whole blocks (a function), not single changed lines | Without it 30-50 % more edit errors | [A1] |
| Tolerant matching when applying | Without it 9× more edit errors | [A1] |
| Reject an edit that breaks the syntax | 18.0 % solved with the check, 15.0 % without | [P1] |
| Plain text instead of code inside JSON | JSON lower by 0.4 to 9.5 points in four models, five runs each | [A2] |
| Second model writes the edit (architect mode) | o1-preview: 79.7 % alone, 85.0 % with an editor model that writes **whole files**, 80.5-82.7 % with diff editors | [A9] |

The JSON finding is from August 2024. Tools now do send edits as tool calls (Zed [Z2], Cline [L1]), so it may not hold
for current models.

**Token effect.** A whole-file answer costs output tokens in proportion to the file, a diff in proportion to the
change. This follows from the format; **no source with measured token savings was found**. A failed diff costs a
retry, so the number to compare is output tokens per **successful** edit (§5.3).

**For AIditor (inference):** the CLI already edits files with its own tools. For the planned `editor.applyEdit`
(`ROADMAP.md:128`), accept old-text/new-text pairs **and** a full replacement, count how many apply, and choose per
model as Aider and Cline do. Tolerant matching must run **before** the confirm dialog, because the dialog has to show
the exact change that will be written (`ROADMAP.md:134`) [C].

## 4. What the evidence does not cover

- Nearly all numbers are solve rates on public coding tasks. None measures "explain", "document" or a small edit in an
  open editor.
- Only Aider publishes data per model and format. For the other five tools the design is known, the effect is not.
- Cursor's claims about its index and apply model could not be checked and should not be used for a decision.

So AIditor has to measure its own actions.

## 5. Eval method for assistant actions

This section is a **proposal**. It uses published practice where a source is given.

### 5.1 Precedents

- **Zed** runs its edit evals as Rust tests against real models, 50 to 200 runs per case, and fails below a pass rate
  set per case, from 0.5 to 1.0. They are ignored in normal test runs [Z3]. Checks compare with several accepted
  diffs.
- **Cline** describes three layers: contract tests without a model, 5 smoke scenarios with 3 trials each, and 12 real
  bug fixes. It computes pass@k and pass^k and has a folder for regression baselines. **Little of it runs
  automatically today:** according to the README only the contract tests guard pull requests, the smoke tests are
  switched off in CI, and the nightly run of the 12 bug fixes is "not yet implemented" [L4].
- **Aider** reports solved tasks and valid edit format side by side [A5][A6].

### 5.2 Cases

A **case** is one action (explain, fix, write tests, document, free prompt) with a file, a selection, the prompt, the
checks, and tags for language and file size.

- Start with 30 to 50 hand-written cases per action, stored as files in the repository.
- Add every real failure that gets fixed.
- For edit actions, adapt public tasks: Aider's exercises [A5] or CanItEdit, which is built from a code block plus an
  edit instruction [P6]. Models may have seen them in training.
- Use real user sessions only with consent and after removing secrets.

### 5.3 Metrics

| Metric | For | How |
|---|---|---|
| **Edit applies** | edits | Share of answers whose edits all apply; Aider's "valid" figure |
| **Still parses** | edits | Parser or compiler reports no new error |
| **Task solved** | fix, tests | Project tests pass; new tests must also fail on a deliberately broken version |
| **Stays in scope** | edits | No change outside the selection or the allowed files |
| **No placeholders** | edits | No "rest of the code unchanged" comments |
| **Facts covered** | explain, document | Hand-written list of facts, yes or no for each |
| **Tokens** | all | Fresh input, cache write, cache read, output, **separately** |
| **Cost and time per success** | all | Total divided by the number of passed cases |

Use an **LLM judge** only for free text. Judges prefer certain positions and longer answers. Ask twice with the order
swapped and count a win only if both agree [P4]. Check the judge against 30 to 50 pairs labelled by hand first.

### 5.4 Harness

`codeclaude` talks JSON-RPC over stdin and stdout and asks the host for `editor.activeFile` (`main.py:251-260`) [C]. A
small **fake host** can answer from a case file, send `assistant.prompt` and collect the result. That tests the real
`build_prompt` and the real flags without changing the plugin.

- **State today:** the project's test command is `ctest`. It runs the six programs registered in
  `tests/CMakeLists.txt:12-17` (`tst_manifest`, `tst_encoding`, `tst_search`, `tst_findinfiles`, `tst_settings`,
  `bench_editor`), all C++ [C]. No test covers `plugins/codeclaude/main.py`, and no eval exists.
- **Proposal, tests:** unit tests for the checks and the fake host, with a fake `claude` executable, should be
  registered with `add_test`, so that `ctest` runs them like every other test.
- **Proposal, eval runs:** runs against a real model cost money and their results vary. They are a measurement, not a
  test: a script started by hand, whose results are compared as in §5.5.
- Store per run: case, repeat, exact model id, CLI version, prompt version, all metrics, raw answer. The plugin passes
  aliases such as `sonnet` (`main.py:26-31`) [C], and what an alias points to changes over time.
- Run edit cases in a throwaway copy of the fixture, because the CLI can change files.

### 5.5 Regression comparison for cuts

A **cut** is any change that shortens what the model gets or writes: size guard, outline, fewer rules, diff output.

1. **Run old and new together:** same cases, model and CLI version, same day, at least 3 repeats per case.
2. **Compare per case, not only the averages.** Paired differences give a tighter result from the same runs [P5].
   Treat repeats and related cases as one group; ignoring that made standard errors about three times too small in one
   real example [P5].
3. **Fix the margin first,** for example "at most 3 points fewer solved". The value is a team decision.
4. **Accept the cut only if** the lower end of the 95 % interval of (new − old) is above the negative margin **and**
   cost per success falls. A result that is merely "not significantly worse" is not enough; with few cases that is
   always true.
5. **Look at the groups:** file size, language, with and without selection. A cut can be harmless on average and bad
   for large files.
6. **Read the cases that changed from pass to fail.** Add them to the set.

**How many cases.** For a single pass rate near 50 % the 95 % interval is about ±18 points with 30 cases, ±14 with 50,
±10 with 100 and ±5 with 400 (`1.96 × 0.5 / √n`). Paired comparison does better, but 30 cases still only find large
damage. The paper gives a formula for the number needed [P5].

**Finding the limit.** Run the same cases with the file context at 100, 75, 50 and 25 % and use the smallest size
before quality drops. Include cases whose answer lies **outside** the kept part. If these do not fail at 25 %, the
case set cannot detect a harmful cut.

**First three experiments:** (a) size guard on the active file; (b) sending the file only when it changed (§6.5); (c)
search/replace against full replacement once `editor.applyEdit` exists.

## 6. What dropping `--resume` costs

### 6.1 Quality

Without the flag a run sees only the active file, the selection, the prompt and what the CLI loads itself [C].

| Lost | Certainty |
|---|---|
| Follow-ups such as "now the same for the other function" or "why?" have nothing to refer to | certain, follows from the code |
| Files already read and steps already planned must be found again | certain, size not measured |
| The open roadmap item for multi-turn sessions (`ROADMAP.md:126`) could not be met this way | certain |

There is also a gain. Long histories can hurt: 15.0 % solved with full history against 18.0 % with older tool output
collapsed [P1]. VS Code's docs say that one long session across unrelated tasks "degrades response quality and
increases token usage", and advise staying in the session while working on the same task [G4]. That argues for **new
sessions between tasks, not between prompts**.

### 6.2 Tokens: the model

Not measured; derived from the code and the price factors. One model request per prompt is assumed.

- `F` file, `u` prompt, `a` answer, `P` fixed part of the CLI (system prompt, tools, project rules), all in tokens.
- `H = F + u + a`: what each turn adds to the history. `F` is in there **every time**, because `build_prompt` sends
  the whole file with every prompt [C].
- `r` = cache read factor (0.1), `w` = cache write factor (1.25 for 5 minutes, 2 for 1 hour).

Both variants pay for `P`, `F` and `u` in turn `n`. `--resume` additionally pays for the history:

| Cache state | Extra cost of `--resume` in turn `n` ≥ 2 | Sum over turns 2-5 |
|---|---|---|
| Warm (next prompt before the cache expires), 5-minute cache | `r·(n−1)·H + (w−r)·a` | **1.0·H + 4.6·a** |
| Warm, 1-hour cache | `r·(n−1)·H + (w−r)·a` | **1.0·H + 7.6·a** |
| Expired before every turn, 5-minute cache | `w·(n−1)·H` | **12.5·H** |
| Expired before every turn, 1-hour cache | `w·(n−1)·H` | **20·H** |

The sums follow from `(n−1)` adding up to 1 + 2 + 3 + 4 = 10 over turns 2 to 5, and `(w−r)·a` occurring four times.
With 0.05 as read factor (Opus 5.5, Sonnet 5.5) the warm sums are `0.5·H + 4.8·a` and `0.5·H + 7.8·a`. If a prompt
leads to several model requests, because tools are used, each further request reads the history once more at `r`.

### 6.3 Tokens: what a fresh run pays instead

1. **Reading again.** Every file the agent had read before, other than the active one, costs `w` per token again, plus
   output tokens for the tool call and one more request.
2. **The fixed part `P`, maybe.** If separate runs do not share a cache, each fresh run pays `w·P` instead of `r·P`.
   The CLI has a flag, `--exclude-dynamic-system-prompt-sections`, to improve cache sharing in print mode between
   users [K3], so part of the system prompt varies. Whether two runs in one project share the cache was **not
   checked**.
3. **The user's work.** Pasted earlier answers are new input at full price.

**Example with assumed sizes:** turn 3, `H` = 8,000, `a` = 500, warm 5-minute cache. `--resume` costs
`0.1 × 2 × 8,000 + 1.15 × 500` = 2,175 token units extra. A fresh run that has to re-read 1,740 tokens of other files
(`× 1.25`) has already lost that saving. With the 1-hour cache the extra is `1,600 + 1.9 × 500` = 2,550 units, which
re-reading 1,275 tokens (`× 2`) uses up.

**Result (inference):** with a warm cache dropping `--resume` saves little and is often more expensive. With an
expired cache and a large file it saves a lot. The problem is therefore long gaps and repeated files, not `--resume`
itself.

### 6.4 Defects found while reading the code

Not reproduced; check before fixing.

1. **Cost counted several times.** `handle_result_event` adds `total_cost_usd` to its own total (`main.py:112-117`)
   [C]. Changelog 2.1.277: "Fixed a headless resume (`claude -p --resume`, the SDK, ...) starting the session's cost
   and usage totals at zero; headless sessions now save their totals at exit" [K1]. Runa's code also treats the value
   as a running total [B:§1.6]. Example: turns costing $0.10 each report 0.10, 0.20, 0.30; the plugin shows $0.60
   instead of $0.30. The dock displays this value (`src/app/AssistantDock.cpp:989`) [C]. `turnCostUsd` (`:117`) is
   then also the session total. With older CLI versions the sum is right, so a fix must handle both.
2. **Project change keeps the session.** `host.projectChanged` sets the new folder but keeps `session_id` (`:265-269`)
   [C]. The CLI stores sessions per folder [B:§1.11], so the next run may not find the session, and the plugin has no
   retry without `--resume`.
3. **`contextUsed` may be too high.** The plugin takes `usage` from the final `result` line (`:118-126`) [C]. If that
   adds up several requests, the cached part counts more than once. The dock uses this figure for its 80 % warning
   (`AssistantDock.cpp:977`) [C]. Uncertain.

### 6.5 Recommendation

| Option | Follow-ups work | Tokens | Verdict |
|---|---|---|---|
| Drop `--resume` | no | saves history, pays for re-reading | **no** |
| Keep as is | yes | history grows by a full file per turn | works, wasteful |
| **Keep, send the file only if it changed** since the last prompt of this session | yes | history grows by `u + a` while the file is unchanged | **first step** |
| Plus: offer a new session after a long gap or above a context limit | yes, within a task | avoids the expired-cache case | **second step**; Runa uses 120,000 tokens as limit [B:§1.1] |

After a compaction the earlier copy of the file may be gone, so send the file again then. This case needs a test.

**Measure first.** One scripted conversation (explain, fix, test, rename, summarise) on one small and one large file,
three variants: with `--resume`, without it, and with the file sent only on change. Repeat with a pause longer than
the cache life. Record the four token fields, `total_cost_usd` and the checks from §5.3 for each turn. The first two
turns already settle §6.4 item 1 and the open cache question in §6.3.

## 7. Sources

Read on 2026-12-16. GitHub files are from the default branch at the commit given.

**Aider** (`Aider-AI/aider` @ `5dc9490`, folder `aider/website/`)

- A1 `docs/unified-diffs.md`, published as <https://aider.chat/2023/12/21/unified-diffs.html>
- A2 `_posts/2024-08-14-code-in-json.md` and `_data/code-in-json.yml` (averages calculated from the data; the
  strict-JSON variant has four runs in the file)
- A3 `docs/repomap.md`
- A4 `_posts/2024-05-22-swe-bench-lite.md`
- A5 `_data/edit_leaderboard.yml`, shown at <https://aider.chat/docs/leaderboards/edit.html>
- A6 `_data/polyglot_leaderboard.yml`, shown at <https://aider.chat/docs/leaderboards/> (69 entries, December 2024 to
  October 2025)
- A7 `docs/usage/caching.md`
- A8 `_data/refactor_leaderboard.yml`
- A9 `_posts/2024-09-26-architect.md` and `_data/architect.yml`

**Zed** (`zed-industries/zed` @ `94963a084a8d`)

- Z1 `crates/agent/src/outline.rs:8-10`, `:35-66`
- Z2 `crates/agent/src/tools/edit_file_tool.rs:61-64`
- Z3 `crates/agent/src/tools/evals/` (`edit_file.rs`, `write_file.rs`, `terminal_tool.rs`) and
  `crates/eval_utils/src/eval_utils.rs`
- Z4 `crates/anthropic/src/completion.rs`

**Cline** (`cline/cline` @ `df56020`): L1 `docs/tools-reference/all-cline-tools.mdx`; L2
`docs/core-workflows/working-with-files.mdx`; L3 `docs/features/auto-compact.mdx`; L4 `evals/README.md`

**Continue** (`continuedev/continue` @ `5522c6f`): N1 `README.md`; N2 `docs/reference/deprecated-codebase.mdx`; N3
`docs/customize/model-providers/top-level/anthropic.mdx`; N4 `docs/customize/model-roles/apply.mdx`

**VS Code / Copilot** (`microsoft/vscode-docs` @ `dfc6c6e`): G1 `docs/agents/reference/workspace-context.md`; G2
`blogs/2025/02/24/introducing-copilot-agent-mode.md`; G3 `docs/agents/agent-troubleshooting/cache-explorer.md`; G4
`docs/agents/best-practices.md`

**Claude Code** (`anthropics/claude-code`, `CHANGELOG.md`, top entry 2.1.348): K1 version 2.1.277; K2 version 2.1.108;
K3 version 2.1.98

**Cookbooks:** H1 `anthropics/claude-cookbooks`, `capabilities/contextual-embeddings/guide.ipynb`; O1
`openai/openai-cookbook`, `examples/gpt4-1_prompting_guide.ipynb`

**Papers**

- P1 SWE-agent, <https://arxiv.org/abs/2405.15793>, Table 3 (GPT-4 Turbo, SWE-bench Lite)
- P2 Agentless, <https://arxiv.org/abs/2407.01489>, Table 2
- P3 Lost in the Middle, <https://arxiv.org/abs/2307.03172>
- P4 Judging LLM-as-a-Judge, <https://arxiv.org/abs/2306.05685>
- P5 Adding Error Bars to Evals, <https://arxiv.org/abs/2411.00640>
- P6 Can It Edit?, <https://arxiv.org/abs/2312.12450>

**Input documents:** [agent-knowledge-and-mcp-tools.md](agent-knowledge-and-mcp-tools.md) §2.6 (caching, compaction)
and [agent-backends.md](agent-backends.md) §1.1, §1.6, §1.11 (resume, cost, stored sessions).

**Open points:** every † about Cursor; whether separate `claude -p` runs share the cache for the fixed part; whether
`usage` in the `result` line covers one request or the whole run; real sizes of `P`, `F` and `a` in AIditor; the
effect of all of this on current models.
