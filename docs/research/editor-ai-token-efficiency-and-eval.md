# Editor AI: token efficiency with quality evidence, an eval method for actions, and the cost of dropping `--resume`

- **Date:** 2026-12-16.
- **Checked at:** branch `runa/aiditor-90eff1/goal-a1100de0`, worktree commit `c6874302c38a82cbb2db140c526c1aa2c1ae9f0a`.
  AIditor facts were read from `plugins/codeclaude/main.py` and `ROADMAP.md` (read only). Nothing was built or run.
- **Method and its limit:** this is a desk study written **without web access**. The sandbox of this session refused
  outbound connections (`CONNECT tunnel failed, response 403` for `aider.chat`), so **no product page, blog post or
  paper was opened or re-read** for this document. The same limit applies to the sibling document
  [editor-ai-actions-comparison.md](editor-ai-actions-comparison.md). Every statement carries one evidence mark:
  - **[B:Sn] / [B:Rn]**: the statement is made in an existing Runa research document that read the page on 2026-11-29
    or 2026-11-30: [agent-knowledge-and-mcp-tools.md](agent-knowledge-and-mcp-tools.md) (source key `S<n>`, §2.6 and
    its Sources) or [agent-backends.md](agent-backends.md) (source key `R<n>`, §2.7 and §6). Only the statement in that
    document was read, not the page behind it.
  - **[C]**: read in this repository (`file:line`). This is the only evidence that was read first-hand in this task.
  - **†**: recalled from the author's background knowledge of the product, blog post or paper. **Not re-read.** It can
    be wrong or out of date, and recalled numbers can be off. Verify every † before it is quoted or used in a decision.
  - **?**: the author is unsure, or could not recall the detail. "Not known" means exactly that, not "does not exist".
- **Nothing is invented on purpose.** Where a number is not known, the text says so. §7 lists the URLs and paper ids
  that the † statements come from, none of them opened, and §7.3 names what to check first.
- **Input documents (referenced, not copied):** [agent-knowledge-and-mcp-tools.md](agent-knowledge-and-mcp-tools.md)
  §2.6 (prompt caching, compaction, fixed instruction costs) and §2.4 (tool count against accuracy), and
  [agent-backends.md](agent-backends.md) §1.1 (session start and resume), §1.6 (cost accounting) and §2.7 (Aider:
  edit formats, repo map, token reports). They describe Runa's agents. This document is about an editor user's
  assistant (AIditor with the `codeclaude` plugin), so only their facts about caching, resume and Aider are reused.
- **Scope:** (1) token efficiency in Zed, Continue, Aider, Cline, Cursor and Copilot for four techniques: repo map,
  structured context, prompt caching, diff output instead of whole files, each with the quality evidence found;
  (2) an eval method for AIditor's assistant actions; (3) what dropping `--resume` costs in `codeclaude`.

## Summary

- **The quality evidence is uneven.** The best-measured technique is **edit format**: Aider publishes benchmark numbers
  per format and model, and the main finding is that the format that is cheapest in output tokens is not always the
  most reliable one (§3.4). A diff saves output tokens, but a weak model fails to produce a valid diff more often than
  it fails to rewrite a file, and some vendors (Cursor) chose whole-file rewrites with a trained apply model for that
  reason [†][?]. **Repo maps** have one documented design (Aider, 1k tokens by default, graph ranking [B:S43]) and no
  independent ablation was found for any of the six tools. **Prompt caching** is a price effect with hard numbers
  (reads 0.1×, writes 1.25× or 2× [B:S8]), not a quality effect, if the prefix does not change. **Structured
  context** (explicit attachments, outlines instead of whole files) rests on design arguments and vendor posts; no
  controlled comparison was recalled [†][?].
- **Eval method** (§5): a versioned case set per action, with deterministic checks first (does the edit apply, does
  the file still parse, is the diff confined to the selection, do the tests pass), a pairwise LLM judge only for free
  text, tokens and USD recorded for every run, k repeats, and a **paired** comparison of baseline and candidate with a
  confidence interval. A cut (shorter context, smaller map, diff output) is accepted only if the lower bound of the
  quality difference stays above a margin chosen in advance, and only if tokens fall. §5.6 gives a sweep that finds the
  knee of the quality-against-tokens curve instead of guessing it.
- **Cost of dropping `--resume`** (§6): `codeclaude` passes `--resume <session_id>` when it has one
  (`plugins/codeclaude/main.py:144`, `:154-155`) [C]. Without it every prompt is a fresh `claude -p` run that sees only
  the active file, the selection and the one prompt (`build_prompt`, `:92-105`) [C]. The cost is **first a quality
  cost**: no follow-up questions, no "do the same for the other function". The token side has two parts that pull in
  opposite directions: a fresh run saves the growing history, but pays the system prompt and tool definitions again
  and loses cache hits on the history, and it makes the agent re-read files it already read. With resume the history
  also grows by one full copy of the active file per turn, because `build_prompt` inserts the file every turn [C]. No
  measurement exists; §6.5 proposes one with fields the plugin already reads. §6.4 lists two defects found while
  reading the code (cost double count, resume after a project change) as inferences to check.

---

## 1. What AIditor sends today (the baseline)

Read from the repository; nothing was run.

- **One CLI run per prompt.** `run_claude` starts `claude -p --output-format stream-json --include-partial-messages
  --verbose`, adds `--model` when the picker is not "default" and adds `--resume <session_id>` when a session id is
  stored (`plugins/codeclaude/main.py:146-155`) [C]. The prompt goes in on stdin (`:180`) [C].
- **Context = active file + selection + prompt.** `build_prompt` returns the bare prompt when the host gives no
  `text`; otherwise it writes "Context: the user has this file open in their editor:", an `<active_file path="...">`
  block with the **whole file text**, an optional `<selection>` block and the prompt (`:92-105`) [C]. There is no size
  limit, no outline, no repo map, no project rule file in this function [C]. The `claude` CLI itself reads its own
  `CLAUDE.md` files and tools when it runs in the project directory (`cwd`, `:160-164`) [C]; the sibling document
  records that the host adds nothing of this kind ([editor-ai-actions-comparison.md](editor-ai-actions-comparison.md)
  §1).
- **Usage and cost fields are already read.** `handle_result_event` takes `total_cost_usd` and sums
  `input_tokens`, `cache_read_input_tokens`, `cache_creation_input_tokens` and `output_tokens` from the `result`
  event's `usage` into `contextUsed` (`:108-128`) [C]. These are the raw numbers an eval needs (§5.4).
- **Session state.** `session_id` is set from the CLI's `init` event (`:203-217`) and cleared by
  `assistant.newSession` (`:276-282`) [C]. `ROADMAP.md:126` still lists "Multi-turn sessions (claude --resume),
  per-conversation project context" as an open item [C], although the plugin already passes the flag. What the open
  item still lacks (per-conversation project context) is not stated there.
- **Planned and relevant:** diff preview and approval before AI edits (`ROADMAP.md:127`), host APIs `editor.applyEdit`
  and `workspace.listFiles` (`:128`), secret-file exclusion (`:130-134`) [C].

---

## 2. Reading guide for the evidence

| Technique | Cheap if | Risk to quality | Best evidence found |
|---|---|---|---|
| Repo map | the map is much smaller than the files it stands for | the map ranks the wrong symbols, or hides the body the model needs | design description only [B:S43]; no ablation recalled [?] |
| Structured context | the user or the tool picks parts instead of whole files | a needed part is left out and the model guesses | vendor posts and design reasoning [†][?] |
| Prompt caching | a long prefix is reused within the TTL | a changed prefix wastes the write; none to quality | price table [B:S8]; cache-break list for Claude Code [B:S18] |
| Diff output | the change is small compared with the file | invalid or misplaced diffs, "lazy" elisions | Aider benchmarks and posts [†]; one counter-example (Cursor) [†][?] |

Two caveats apply to every row. First, token savings are measured in **tokens**, not in money, and cached input is
priced differently from fresh input [B:S8]. Second, almost all quality numbers below are **vendor or maintainer
numbers on public benchmarks**, not measurements of AIditor's actions (§5 exists to close that gap).

---

## 3. Token efficiency in the six tools

### 3.1 Repo map and codebase structure

| Tool | What it does | Token facts | Quality evidence |
|---|---|---|---|
| **Aider** | A **repo map**: tree-sitter extracts definitions and references, a graph ranking picks the most referenced symbols that fit the budget; the map is sent with every request [B:S43][B:R8] | Default **1k tokens** (`--map-tokens`); rebuilt when files change [B:S43][B:R1] | The author's own post "Building a better repository map with tree sitter" (2023) explains the choice of tree-sitter and graph ranking over ctags [†]. No ablation with numbers recalled [?] |
| **Continue** | `@codebase` retrieval: embeddings plus full-text search, with reranking; repo-map style outline for some models [†][?] | Number of retrieved chunks is configurable [†][?] | None recalled [?] |
| **Cursor** | Embedding index of the repository, built from chunked files; used by codebase search; index sync uses file hashes so that only changed parts are re-embedded [†][?] | Not stated as a token budget [?] | Cursor's own post on semantic search reports a gain in answer accuracy when the agent also uses semantic search, with percentages that were **not recalled reliably** [†][?]; check before quoting |
| **Cline** | **No index**: the model lists, searches and reads files with tools, and reads the top-level structure first [†][?] | Pays tokens in tool calls at run time instead of an index [†] | Cline's own reasoning is a design argument (no stale index, no embeddings leaving the machine), not a measurement [†][?] |
| **Zed** | The agent explores with tools; a large file is returned as an **outline** (symbols with line ranges) instead of full text, and the model asks for ranges [†][?] | Size threshold of the outline not recalled [?] | An internal eval suite exists in the Zed repository for the edit tools (§3.4); none recalled for outlines [†][?] |
| **Copilot** | Workspace search (`#codebase`, `@workspace`) over a local or remote index; agent mode reads files with line ranges and uses semantic search [†][?] | Not recalled [?] | None recalled [?] |

**Independent evidence for the idea (not for any single tool):**

- **Retrieval quality.** Anthropic's "Contextual Retrieval" post reports fewer failed retrievals when each chunk is
  stored with a short generated context: a reduction of **49 %**, and **67 %** with reranking [†]. This supports
  *better chunks*, not repo maps.
- **Interface design.** The SWE-agent paper (arXiv 2405.15793 [†]) argues, with ablations, that the interface the
  model works through (a file viewer showing a window of lines, a search command with capped output, an edit command
  with a lint check) changes the resolve rate on SWE-bench. Exact deltas not recalled [?]. This is the strongest
  recalled evidence that **structure and output caps matter**, and it is the basis for the "outline plus ranges"
  pattern.
- **Localisation first.** The Agentless paper (arXiv 2407.01489 [†]) uses a hierarchical localisation (files, then
  classes and functions, then lines) built from a repository structure tree before it edits, and reports competitive
  SWE-bench Lite results at low cost. Numbers not recalled [?].
- **Position effects.** "Lost in the Middle" (arXiv 2307.03172 [†]) found that models use information at the start and
  end of a long context better than information in the middle. This is the main published reason that "more context"
  is not free in quality terms.
- **Tool count.** Related fact already in the repository: tool selection accuracy degrades once the tool list grows
  past 30-50 tools, per vendor numbers [B:S6][B:S7] (see [agent-knowledge-and-mcp-tools.md](agent-knowledge-and-mcp-tools.md)
  §2.4).

**What this means for AIditor:** `build_prompt` sends the whole active file [C]. A cheap first step with a real design
argument is a **size guard**: send the selection plus a window around it, or an outline, for files above a size limit
(the limit is a decision, §5.6 tells how to choose it). A repo map would need an indexer the application does not
have; the `claude` CLI explores files with its own tools, so a map is of little use for `codeclaude` today.

### 3.2 Structured context (explicit attachments, outlines, ignore files)

| Tool | Mechanism | Token effect | Quality evidence |
|---|---|---|---|
| **Aider** | The user adds files with `/add`; everything else is represented by the map; read-only files can be loaded with `--read` [B:R1][B:S43] | Only added files are sent whole | The docs say token counts are estimates and Aider "never _enforces_ token limits" [B:R7]; no quality number |
| **Continue** | `@` context providers (file, folder, docs, diff, terminal, problems); `.continueignore` [†][?] | The user decides; chips show what is attached [†] | None recalled [?] |
| **Cline** | `@file`, `@folder`, `@problems`, `@terminal`; a context-window bar; automatic or manual compaction of the conversation (`/smol`) [†][?] | Compaction replaces old turns with a summary [†] | None recalled [?] |
| **Cursor** | `@Files`, `@Code`, `@Docs`; rules with `globs` attach only on matching files [B:S36][†] | Rules that do not match are not sent [B:S36] | None recalled [?] |
| **Copilot** | `#file`, `#selection`, `#codebase`; instruction files with `applyTo` globs [B:S49][†]; content exclusion for admins [†][?] | Scoped instructions keep unrelated rules out [†] | None recalled [?] |
| **Zed** | `@` mentions; rules library [†] | The user decides [†] | None recalled [?] |

The common pattern is **explicit, visible, removable context** (a chip, a mention) plus **glob-scoped rules**. The
argument for it is cost and control. The argument for the quality side is the position and length evidence above
(§3.1) and Anthropic's engineering posts on context engineering and tool output design (§7.2), which recommend
returning only high-signal tokens, pagination, truncation with a hint and a `concise` or `detailed` response mode
[†][?]. None of these is a controlled study of editor actions.

Fixed instruction text has a cap in several products: Codex 32 KiB of `AGENTS.md`, Devin 16 KiB, Claude Code auto
memory 200 lines or 25 KB [B:S34][B:S56][B:S14] (documented in the knowledge document §2.6). A cap is a token measure
that is also a quality measure: a rule that does not fit is not read.

### 3.3 Prompt caching

Facts that were read in the existing documents:

- Claude API: prefix order `tools`, `system`, `messages`; up to 4 breakpoints; TTL 5 minutes or 1 hour; **writes cost
  1.25× (5 min) or 2× (1 h), reads 0.1×** (0.05× for Opus 5.5 and Sonnet 5.5, per that document); changing tool
  definitions invalidates the whole cache [B:S8].
- Claude Code breaks its cache on a model switch, a fast-mode toggle, adding an upfront MCP server, compaction and an
  upgrade, but not on file edits, skill invocations or subagents [B:S18].
- In Claude Code, compaction is a separate paid request and `/rewind` is cheaper [B:S19].
- OpenAI caches from **1,024 tokens**, with a TTL of 30 minutes or 12 hours [B:S55].
- Aider caches in this order: system prompt, read-only files, repo map, then the rest [B:S44]. That order puts the
  most stable parts first, which is what any prefix cache needs.
- Cache reads do not count toward the Anthropic input-token rate limits [B:N9, agent-backends.md §2.9].

| Tool | Caching, as far as known |
|---|---|
| **Aider** | Explicit: `--cache-prompts` and keep-alive pings to hold the cache open for the 5-minute TTL [B:S44][†] |
| **Cline** | Uses provider caching where the API offers it and shows cache reads and writes in its usage display [†][?] |
| **Continue, Cursor, Copilot, Zed** | Not documented to the user in a way that was recalled; caching happens server-side or in the vendor's own backend [?] |
| **AIditor / `codeclaude`** | Inherited from the `claude` CLI; the plugin reads `cache_read_input_tokens` and `cache_creation_input_tokens` but does nothing to protect the prefix [C] |

**Quality evidence:** none is needed in principle. A cache hit returns the same tokens the provider would have
processed anyway, so caching changes **price and latency, not output**, as long as the prefix is the same. The risk
is **indirect**: techniques that make the prefix unstable (changing tool lists, a file inserted before the stable
rules, reordering) destroy the hit rate. For AIditor the practical rules from the sources are: stable content first,
volatile content (the active file, the selection, the prompt) last, which `build_prompt` already does, since the file
and the prompt come after the CLI's own system prompt [C][B:S8]. Within one resumed conversation the history is also a
cached prefix, as long as turns follow each other within the TTL [B:S8][†].

### 3.4 Diff output instead of whole files

This is the best-evidenced topic, so the evidence is listed one item at a time.

**Formats.** Aider supports `whole` (return the whole file), `diff` (SEARCH/REPLACE blocks), `diff-fenced`, `udiff`
(unified diff), and `editor-diff` / `editor-whole` for the second step of architect mode [B:R6]. It does not use tool
calls for edits [B:R6, agent-backends.md §2.7].

**Evidence, in the order of strength:**

1. **Aider's code-editing benchmark.** Aider maintains a leaderboard on 133 Python exercises from Exercism, scored as
   percent solved, with the share of answers that used the **correct edit format** reported next to it; a second,
   multi-language benchmark ("polyglot", 225 exercises in six languages) was added later [†]. The format is part of
   what the leaderboard varies per model; weaker models are listed with the format that works best for them [†]. This
   is the main public source of "format against reliability" data. The page itself was not opened here.
2. **"Unified diffs make GPT-4 Turbo 3X less lazy" (Aider, December 2023).** A benchmark built from refactoring tasks
   that tempt the model to elide code ("laziness") showed the unified diff format raising the score from about 20 % to
   about 61 %, and the post's explanation was that a format which looks like a familiar diff discourages the model from
   writing "…rest of the code…" placeholders [†]. The exact figures need verification [?].
3. **"LLMs are bad at returning code in JSON" (Aider, 2024).** The finding was that asking for code inside a JSON or
   function-call wrapper scored lower than plain text, for the models tested [†]. This is a caution against forcing
   "structured output" onto code edits. Numbers not recalled [?].
4. **Architect mode ("Separating code reasoning and editing", Aider, September 2024).** One model plans in prose, a
   second produces the edit in `editor-diff` or `editor-whole`. The post reported a new best on the code-editing
   benchmark for a reasoning model as architect, about 85 % [†][?]. Token effect: two calls, so more total tokens, but
   the cheap editor model writes the long output [†].
5. **OpenAI GPT-4.1 release (April 2025).** OpenAI says GPT-4.1 was trained to follow diff formats better and cites the
   Aider polyglot benchmark in diff format, with roughly 52.9 % for GPT-4.1 against about 18 % for GPT-4o, and fewer
   extraneous edits [†][?]. OpenAI also documents its own patch format and an `apply_patch` tool [B:P3, agent-backends.md
   §2.10]. It is a vendor claim on a third party's benchmark.
6. **Counter-example: Cursor "fast apply".** Cursor describes rewriting the **whole file** with a model trained for it,
   made fast by speculative decoding, because models make more errors when they must produce diffs (line numbers,
   exact context) and spend fewer "thinking" tokens before the first output token [†][?]. A speed figure of about 1,000
   tokens per second was recalled [†][?]. This is a product post, not a benchmark, and it is the reason this document
   does not claim that diffs are always better.
7. **Zed.** Zed's agent edits through a tool that describes the change and a **second step that produces the actual
   edits** (search/replace style), parsed in a streaming parser; the repository contains evals that run real models many
   times and assert a minimum pass rate [†][?]. Quality numbers not recalled.
8. **Anthropic text editor tool.** The built-in `str_replace` editor tool (view, `str_replace`, create, insert) is the
   vendor's own edit-by-diff design [B:N3, agent-backends.md §2.9]. Claude Code uses the same idea, so `codeclaude` gets
   diff-style edits through the CLI without writing a format [†][?].

**Token effect, in general terms.** Output tokens are the expensive and slow side. A whole-file rewrite costs output
tokens proportional to the **file size**; a diff costs output tokens proportional to the **change size** plus the
context lines used to locate it. The saving grows with file size and shrinks as the change touches more of the file.
No tool measures this for the user. The figure for a given project must come from the eval in §5 (metric: output
tokens per successful edit).

**Summary of the diff evidence:**

| Claim | Support | Strength |
|---|---|---|
| Diffs reduce output tokens for small changes in large files | arithmetic, plus Aider's own design choice | strong (by construction), size of effect not measured here |
| Diff formats cut "lazy" elision | one Aider benchmark and post | medium, single source [†][?] |
| Diff reliability depends on the model | Aider leaderboard lists best format per model | medium [†] |
| A trained apply step can beat model-written diffs | Cursor post | weak (vendor post, no numbers recalled) [†][?] |
| JSON wrapping hurts code quality | one Aider post | medium to weak [†][?] |

**What this means for AIditor:** the editor will receive edits from a plugin, and `ROADMAP.md:127-128` plans diff
preview and `editor.applyEdit`. The host should **accept more than one edit shape** (a replacement range, or a
search/replace pair) and **measure the share of edits that apply cleanly**, as Aider's leaderboard does with its "correct
edit format" figure. The choice of format per model should come from that measurement, not from a rule.

---

## 4. Comparison across the six tools in one table

"Quality evidence" means a source that compares a quality number, not a source that describes the feature.

| Tool | Repo map / structure | Structured context | Caching | Diff output | Any quality number found? |
|---|---|---|---|---|---|
| **Zed** | Outline of large files, tool search [†][?] | `@` mentions [†] | not recalled [?] | Two-step edit tool with a streaming parser [†][?] | Evals exist in the repository; no figures recalled [†][?] |
| **Continue** | `@codebase` retrieval [†][?] | `@` providers, `.continueignore` [†][?] | not recalled [?] | Apply step after chat code blocks [†][?] | none recalled [?] |
| **Aider** | Graph-ranked repo map, 1k tokens [B:S43] | `/add`, `--read` [B:R1] | Explicit, ordered prefix, keep-alive [B:S44] | `whole`, `diff`, `udiff`, editor formats [B:R6] | **Yes**: leaderboards and posts [†] |
| **Cline** | No index, tool exploration [†][?] | `@` mentions, compaction [†][?] | provider caching, shown to the user [†][?] | Diff edits with approval [†] | none recalled [?] |
| **Cursor** | Embedding index [†][?] | `@` symbols, scoped rules [B:S36][†] | not recalled [?] | Whole-file rewrite by apply model [†][?] | semantic search post, figures unreliable [†][?] |
| **Copilot** | Workspace index [†][?] | `#` variables, `applyTo` rules [B:S49][†] | not recalled [?] | Edit mode with a working set [†][?] | none recalled [?] |

**Reading:** only Aider publishes data that lets a third party compare quality across formats and models. For the
other five tools, the honest statement is "design known, quality effect not published or not found". This is the
reason AIditor should measure itself (§5).

---

## 5. Eval method for assistant actions

**Goal.** Decide whether a change to what the assistant is sent or asked to produce (shorter context, smaller map, a
size guard, diff output, a new prompt template) keeps quality while it lowers tokens, and know it before release.

Everything in this section is a **proposal of this report**. It combines published practice (§7.2) with what the
plugin already exposes. Nothing here was built.

### 5.1 Unit of evaluation: an action and a case

- **Action:** a named user-facing operation. The sibling document recommends explain, fix, write tests, document, and
  user commands expanded from templates ([editor-ai-actions-comparison.md](editor-ai-actions-comparison.md) §2.3).
- **Case:** one fixed input and its checks. A case file holds: action id, file path and text (or a pointer to a
  fixture), selection range, the prompt as expanded, extra attachments, the list of **checks** (§5.3) and tags (language,
  file size band, selection present or not, task type).
- **Store:** plain files in the repository (for example `evals/actions/<action>/<case>.json` plus fixture files) so a
  case is reviewable and versioned. The path is a suggestion only.

### 5.2 Where cases come from

| Source | Use | Caveat |
|---|---|---|
| Hand-written seed cases | A few per action, written to be unambiguous | The author's bias decides what is covered |
| Public benchmarks, adapted | Edit actions: Aider's Exercism-based benchmark (133 Python tasks; polyglot has 225 in six languages) [†]; "Can It Edit?" (instructional code editing, arXiv 2312.12450 [†]); SWE-bench (arXiv 2310.06770 [†]) for whole-repository tasks | They test a different mix than editor actions, and models may have seen them [†] |
| Real use | Cases from the user's own sessions | Needs consent and removal of secrets; do not collect without an explicit opt-in |
| Mutations | Take a passing case, delete the text a cut would remove, and check the answer changes | Detects whether a cut is **noticed** (§5.6) |

A fixed seed of **30 to 50 cases per action** is enough to find large breaks. It is not enough to detect small
regressions: with a pass rate near 50 % the 95 % confidence interval half-width of one measurement is at most
`1.96 × 0.5 / √n`, which is about ±18 points for n = 30, ±14 for n = 50, ±10 for n = 100, ±7 for n = 200 and ±5 for
n = 400 (arithmetic, not a measurement). A **paired** comparison (§5.5) is tighter than this, because the same cases are
run on both sides.

### 5.3 Metrics

**Deterministic checks first.** They are cheap, repeatable and do not depend on a judge model.

| Check | Applies to | How |
|---|---|---|
| **Edit applies** | edit actions | The edit parses and applies to the fixture; Aider's "correct edit format" figure is the same idea [†] |
| **Still parses** | edit actions | The edited file passes a parser, or the project's compiler or linter; a regression is an error count that rises |
| **Scope adherence** | edit actions with a selection | The diff outside the selection is empty, or only touches allowed ranges. Counts "extraneous edits" [†] |
| **Functional pass** | fix, tests, refactor | Run the project's tests on the result; for "write tests" run the new tests against the original code and against a mutated version |
| **Minimality** | edit actions | Changed lines against a reference patch; shorter is better only if the functional check passes |
| **No laziness** | edit and whole-file actions | No placeholder lines such as "rest of file unchanged" in applied text [†] |
| **Format of the answer** | all | Required sections or code fence present |

**Rubric and judge for free text** (explain, document, review):

- A **checklist of facts** per case that a correct answer must state (written by a person), checked by string match or
  by a judge that answers yes or no per item. Prefer this to a single "score 1-10".
- A **pairwise judge** (baseline answer against candidate answer) with the order **swapped** on a second run, because
  LLM judges favour position and length [†] (the MT-Bench study, arXiv 2306.05685 [†]). Count a win only when both
  orders agree; report ties.
- **Calibrate the judge**: label a sample of 30-50 pairs by hand and report the agreement. If it is low, the judge
  metric is not used for decisions.

**Cost and speed metrics for every run:**

| Metric | Source in the plugin |
|---|---|
| Input tokens (fresh), cache read, cache write, output tokens | `usage` of the `result` event (`input_tokens`, `cache_read_input_tokens`, `cache_creation_input_tokens`, `output_tokens`), already read at `main.py:118-127` [C] |
| USD | `total_cost_usd` of the `result` event (`:112-117`) [C]; see §6.4 on whether it is per run or cumulative |
| Turns and tool calls | `num_turns` of the `result` event (field exists in the stream, see [agent-backends.md](agent-backends.md) §1.2) [B] |
| Latency | time from request to `result`; the plugin does not record it today [C] |

Derived: **USD per successful case** (total USD divided by passes) and **tokens per success**. A cut that saves 30 %
of tokens and loses 15 % of passes is worse on this metric.

**Reliability across repeats.** Model output varies between runs. Run each case **k times** (k = 3 to 5 for a first
version) and report the pass rate per case and two summaries: "passes at least once" and "passes every time". The
second is what a user feels. Report both; do not hide a gap between them.

### 5.4 Harness: test the real code path

- `codeclaude` speaks JSON-RPC with the host. `handle_prompt` asks the host for `editor.activeFile` and then runs
  `claude` (`main.py:251-260`) [C]. A **fake host** can answer `editor.activeFile` from a case file, send
  `assistant.prompt` and read the `assistant.delta`, `assistant.status` and final result messages. That evaluates
  exactly what a user gets, including `build_prompt` and the flags, and it needs no change to the plugin [C].
- For the model call there are two layers, as in the company's test discipline (fake only at process and network
  boundaries): **unit tests** of the parser, the apply step and the checks use a fake executable and no model; the
  **quality eval** calls the real model, costs money and runs on demand or on a schedule, **not** on every commit.
- Record in every result line: case id, action, run index, **model id and effort**, plugin version, prompt-template
  version, context-policy version (the cut under test), the metrics above and the raw answer. Without the model id the
  comparison is void, because models change under the same alias (the plugin passes aliases such as `sonnet`,
  `main.py:26-31`) [C].
- Keep results as JSON lines in a directory that is **not** in the repository (size, secrets), and a small summary
  table that is.

### 5.5 Regression comparison for cuts

A **cut** is any change that removes or shortens what the model receives or produces: a size guard on the active file, a
smaller map, fewer rules, a shorter system text, diff output instead of whole files.

1. **Freeze the baseline.** Run the full case set on the current behaviour, same day, same model, same k as the
   candidate. Do not compare with numbers from an older run: models, defaults and load change.
2. **Run the candidate** on the same cases with the same seeds and repeats.
3. **Compare paired, per case.** For each case compute the pass rate on both sides and the difference. Report the mean
   difference with a 95 % confidence interval from a **paired bootstrap over cases** (resample cases, not runs), or, for
   a single run per case, McNemar's test on the discordant pairs [†]. Anthropic's "Adding Error Bars to Evals" (arXiv
   2411.00640 [†]) recommends exactly this kind of reporting: standard errors that account for repeated questions, and
   **paired differences** for model comparisons.
4. **Decide against a margin fixed in advance.** Write down the "non-inferiority margin" before running: the largest
   quality loss the team accepts for the token saving (for example 2 points of pass rate). Accept the cut when the
   **lower bound** of the confidence interval of (candidate − baseline) is above the negative margin **and** tokens or
   USD per success fall by the agreed amount. The margin is a team decision; this document does not set it.
5. **Slice the result.** Report the same difference per tag (file size band, selection or no selection, language,
   action). A cut can be harmless on average and harmful on large files; averages hide that.
6. **Look at the losers.** Read the cases that went from pass to fail. A regression table without the failing answers
   does not tell whether the cut or the noise caused it.
7. **Keep a regression set.** Every real failure that is fixed becomes a case, with a tag naming the cut that caused it,
   so the next cut is tested against it.

### 5.6 Finding the right cut instead of guessing

- **Budget sweep.** Run the same cases with the context cap at 100 %, 75 %, 50 % and 25 % of the file or of the
  current token count. Plot quality against tokens. The **knee** (the point after which quality falls quickly) is the
  candidate setting. The sweep replaces a guessed limit ("send at most N lines") with a measured one.
- **Needle cases for truncation.** Add cases where the answer depends on text that sits **outside** the window a cut
  would keep (a function defined 500 lines above the selection, a rule at the end of a long file). A good eval fails
  on these when the cut is too hard, which shows that the eval can see the problem. If no case fails at 25 %, the case
  set is too easy to guard anything (cf. the position effects in §3.1).
- **Ablation per component.** Remove one context component at a time (the whole file, the selection, the rules, the
  attachments) and record the loss. A component whose removal costs nothing is a candidate to cut; one whose removal
  costs a lot is protected.
- **Output side.** For diff against whole-file output, compare the **apply rate** and the **pass rate** per model; a
  format that saves output tokens but lowers the apply rate fails the margin test. This is the same measurement as
  Aider's "correct edit format" column [†].

### 5.7 What this method does not give

- It measures the cases that were written. A cut can hurt a task type that has no case.
- Judge-based scores are noisy and can drift with the judge model; deterministic checks come first for that reason.
- Public benchmark numbers (§3.4) do not transfer to editor actions without a local run.
- Cost of the eval itself was **not estimated**: it depends on case sizes, k and the model. Estimate it from the first
  small run before the full set is built.

---

## 6. What dropping `--resume` costs

**What the code does.** `run_claude` copies `session_id` into `resume` under the state lock
(`plugins/codeclaude/main.py:142-145`) and adds `--resume <id>` to the command when it is set (`:154-155`) [C]. The id
comes from the CLI's `system/init` event of the previous run and passes a UUID-alphabet check before it reaches argv
(`:203-212`) [C]. `assistant.newSession` clears it (`:276-282`) [C]. Without the flag each prompt is an independent
`claude -p` run.

### 6.1 What a fresh run sees

Only what `build_prompt` writes: the active file (whole text) and selection if the host provides them, and the prompt
(`:92-105`) [C], plus whatever the CLI loads itself for the project (its system prompt, tools, and project instruction
files; the host does not control this) [C][†]. It does not see the earlier question, the earlier answer, the files the
agent read in earlier turns, or the plan it made.

### 6.2 Quality cost (listed first because it is the larger one)

| Effect | Evidence | Strength |
|---|---|---|
| Follow-ups fail: "do the same for the other function", "make it shorter", "why did you choose that?" have no referent | follows from the code: no history is sent [C] | certain |
| Multi-turn work (a fix, then tests for the fix, then a rename) must be re-explained each time, or the user pastes the previous answer | follows from the code [C] | certain |
| The agent loses what it learned by reading files and re-reads them, which costs tool calls and tokens | plausible; not measured here [?] | inference |
| The roadmap item "Multi-turn sessions (claude --resume)" (`ROADMAP.md:126`) would stay open or be redefined [C] | repository | certain |
| Conversation history in the UI (`ROADMAP.md:125`) would be display only; the model would not see it [C] | repository | certain |

### 6.3 Token and money cost: two opposing effects

Notation (a model, **not measured**): `P` = tokens of the CLI's fixed prefix (system prompt, tool definitions, project
instruction files), `F` = tokens of the active file, `u` = tokens of the user prompt, `a` = tokens of the answer, `n` =
the turn number in a conversation. The sizes of `P`, `F`, `u` and `a` in a real session are **not known** to this
report. The price multipliers are from [B:S8]: cache read 0.1× (0.05× for Opus 5.5 and Sonnet 5.5), cache write 1.25×
for the 5-minute TTL, 2× for 1 hour.

**With `--resume`**

- Turn `n` carries the whole history: `P` plus the sum of earlier turns, plus the new turn. Because `build_prompt`
  inserts the **whole file at every turn** (`:92-105`) [C], the history contains up to `n` copies of `F` when the user
  stays in one file. History therefore grows by roughly `F + u + a` plus tool traffic per turn, not by `u + a` [C].
- Most of that history is a cache **read** at 0.1× if the next turn comes within the TTL (5 minutes by default), else
  the prefix is written again at 1.25× [B:S8]. The idle time between a user's editor turns can easily exceed five
  minutes [†][?], so a share of turns will pay the write price for the whole history. Not measured.
- When the history gets large the CLI compacts it, which is a separate paid request and breaks the cache [B:S18][B:S19].
  The plugin has **no guard** for history size; Runa's own supervisor limits resume to a context below 120,000 tokens
  (`DefaultResumeTokenLimit`, [agent-backends.md](agent-backends.md) §1.1) [B], the plugin does not [C].
- A resumed turn cannot start from a smaller prefix. Per-turn cost rises with `n`.

**Without `--resume`**

- Every turn sends `P + F + u` only. Per-turn cost is flat in `n` and bounded by the file size.
- `P` is the same text for every run, so it can be a cache hit across runs if runs fall within the TTL and the provider
  matches by identical prefix [B:S8][†]. If the gap is longer than the TTL, every run pays the write price (1.25×) for
  `P`. Whether the CLI places the cache breakpoints so that this works across separate `-p` runs was **not verified** [?].
- If the user pastes the previous answer to get continuity, that text is sent as fresh input at full price every
  turn, and the **user** pays the work of the lost context.
- Agent re-reading of files (tool calls) adds turns and output tokens [?].

**Where the break-even sits.** A fresh run is cheaper per turn when `n` is large and the history, even cached, is
bigger than `P + F`; resume is cheaper when follow-ups are short and arrive within the TTL, because the new turn adds
little and the rest is a 0.1× read, and when it avoids re-reading files. The crossing point **depends on numbers this
report does not have**. §6.5 shows how to get them. The honest summary: dropping `--resume` cuts the growth term and
the risk of compaction, and gives up all continuity; it is a **quality decision first** and a token decision second.

**Alternatives to dropping it** (none was built or tested):

1. Keep `--resume` but send the active file **only when it changed** or when the user asks, so history does not collect
   copies of the same file. This directly attacks the `F`-per-turn growth found in `build_prompt` [C].
2. Keep `--resume` but start a new session after a token limit or an idle gap longer than the cache TTL, with a short
   summary of the last turns written by the host. The token limit would come from the `contextUsed` the plugin already
   reports (`:121-127`) [C]; see §6.4 on whether that figure is reliable.
3. Replace resume by a **host-built history**: the host keeps the last few turns and prepends them to the prompt. This
   gives control over size, but the history is then ordinary user text; whether it is a cache hit depends on byte-equal
   prefixes [?], and tool-use state is lost like in a fresh run.

### 6.4 Defects found while reading the code (inferences, not run)

Both items come from reading `main.py` against facts in the existing documents. **Neither was reproduced**; check
before acting.

1. **Possible cost double count under resume.** `handle_result_event` adds the `result` event's `total_cost_usd` to a
   running total at every turn (`:112-117`) [C]. [agent-backends.md](agent-backends.md) §1.6 states that for a
   resumed Claude session `total_cost_usd` is **the session's running total**, so Runa books the difference to the last
   reported total [B]. If the same holds for the editor plugin, the displayed `costUsd` grows too fast with `--resume`
   (turn 2 would add turn 1 again). If instead each `-p` run reports only its own cost, the code is right. Dropping
   `--resume` would make the code right in both cases. This also affects the cost metric of §5.3.
2. **Resume after a project change.** `host.projectChanged` updates `project_root` but does not clear `session_id`
   (`:265-269`) [C]. [agent-backends.md](agent-backends.md) §1.11 records that the CLI keeps its transcripts under
   `~/.claude/projects/<encoded cwd>/<id>.jsonl` [B]. If the working directory changes, the stored id may point at a
   transcript that the CLI does not find under the new directory, and the run would fail or start without history. The
   plugin has no retry-without-resume path (Runa's supervisor has one for this case, §1.1 "Failed resume" [B]).
3. **`contextUsed` may overstate context fill.** The plugin sums `cache_read_input_tokens` and the other fields of the
   `result` event's `usage` (`:121-127`) [C]. If that `usage` aggregates several API requests of one run (a run with tool
   calls makes several), the cached prefix is counted once per request. Runa's supervisor reads usage **per assistant
   message** for its live estimate ([agent-backends.md](agent-backends.md) §1.6) [B], which hints that the two differ
   [?]. Not verified. It matters for §6.3 alternative 2 and for the per-turn context metric.

### 6.5 How to measure it

Use the harness of §5.4 with a **scripted conversation** (for example five turns on one file: explain, fix, add a test,
rename, summarise) and run it twice: with `--resume` as today and with the flag removed. For each turn record the
`usage` fields, `total_cost_usd`, `num_turns` and the answer. Then:

- Plot input tokens (fresh, cache read, cache write) per turn for both modes. This gives `P`, `F` and the growth per
  turn for the model in use, and shows whether separate `-p` runs hit the cache for `P`.
- Repeat with a **gap longer than the 5-minute TTL** between turns, because that is where resume loses its cache.
- Score the answers of turns 2 to 5 with the checks of §5.3. Without resume these turns will fail every follow-up that
  needs history, so the quality difference is visible at once; the question is how large the money difference is.
- Check §6.4 item 1 by comparing `total_cost_usd` of turn 2 with turn 1 and with the sum of the `usage` fields priced by
  the provider's list prices.

---

## 7. Sources and what was not checked

### 7.1 Sources read in this task

- `plugins/codeclaude/main.py` (lines 1-315) and `ROADMAP.md` (lines mentioning `resume`), read in this worktree [C].
- [agent-knowledge-and-mcp-tools.md](agent-knowledge-and-mcp-tools.md) and [agent-backends.md](agent-backends.md) (first
  1,155 lines of the latter, plus its source list for the Aider entries), and
  [editor-ai-actions-comparison.md](editor-ai-actions-comparison.md), read in full or in the parts cited.

Keys `[B:S…]` and `[B:R…]` refer to those documents' own source lists. The ones used here (read by their authors on
2026-11-29 or 2026-11-30; not re-read by this author):

- S6, S7 tool search and accuracy; S8 prompt caching (<https://platform.claude.com/docs/en/build-with-claude/prompt-caching>);
  S14 Claude Code memory; S18 Claude Code prompt caching (<https://code.claude.com/docs/en/prompt-caching>); S19 Claude
  Code costs (<https://code.claude.com/docs/en/costs>); S34 Codex `AGENTS.md`; S36 Cursor rules
  (<https://cursor.com/docs/context/rules>); S43 Aider repository map (<https://aider.chat/docs/repomap.html>); S44 Aider
  prompt caching (<https://aider.chat/docs/usage/caching.html>); S49 Copilot custom instructions; S55 OpenAI prompt
  caching (<https://developers.openai.com/api/docs/guides/prompt-caching>); S56 Devin `AGENTS.md`.
- R1 Aider options (<https://aider.chat/docs/config/options.html>); R6 Aider edit formats
  (<https://aider.chat/docs/more/edit-formats.html>); R7 Aider token limits
  (<https://aider.chat/docs/troubleshooting/token-limits.html>); R8 Aider repo map.
- N3 (Anthropic text editor tool), N9 (rate limits) and P3 (OpenAI `apply_patch`) are cited from the numbered source
  list of [agent-backends.md](agent-backends.md) §6; section numbers are given with each use.

### 7.2 Sources behind the † statements (not opened)

These are the places the † statements come from. Addresses and ids are as the author remembers them; **any may have
moved or be wrong**.

- Aider: leaderboards <https://aider.chat/docs/leaderboards/>; "Building a better repository map with tree sitter"
  <https://aider.chat/2023/10/22/repomap.html>; "Unified diffs make GPT-4 Turbo 3X less lazy"
  <https://aider.chat/2023/12/21/unified-diffs.html>; "LLMs are bad at returning code in JSON"
  <https://aider.chat/2024/08/14/code-in-json.html>; "Separating code reasoning and editing" (architect mode)
  <https://aider.chat/2024/09/26/architect.html>.
- OpenAI, "Introducing GPT-4.1 in the API" (April 2025) <https://openai.com/index/gpt-4-1/>, and the GPT-4.1 prompting
  guide for the patch format.
- Cursor, post on near-instant full-file edits and a later post on semantic search (titles and addresses not
  confirmed); docs entry <https://cursor.com/docs/>.
- Zed: <https://zed.dev/docs/> and the public repository for the agent edit evals (path not confirmed).
- Continue: <https://docs.continue.dev/>. Cline: <https://docs.cline.bot/> and <https://github.com/cline/cline>.
  Copilot: <https://docs.github.com/en/copilot> and <https://code.visualstudio.com/docs/copilot/>.
- Anthropic: "Contextual Retrieval" <https://www.anthropic.com/news/contextual-retrieval>; engineering posts on context
  engineering and on writing tools for agents (<https://www.anthropic.com/engineering>, titles recalled, addresses not
  confirmed).
- Papers (arXiv ids as recalled): SWE-bench 2310.06770; SWE-agent 2405.15793; Agentless 2407.01489; Lost in the
  Middle 2307.03172; MT-Bench and LLM-as-judge 2306.05685; Can It Edit? 2312.12450; Adding Error Bars to Evals
  2411.00640; HumanEval ("Evaluating Large Language Models Trained on Code") 2107.03374.

### 7.3 What to check first

Highest value, in this order:

1. The two Aider posts and the leaderboard page (§3.4 items 1-4): exact figures, model names and dates. They carry the
   only numbers in §3.4 that the sibling documents did not already read.
2. The GPT-4.1 diff-format figures (item 5) and the Cursor apply post (item 6): the figures were recalled with
   doubt.
3. The Cursor semantic-search post and any Zed, Continue, Cline or Copilot publication with a before and after number
   for repo maps, outlines or retrieval (§3.1). **If none exists, the statement "no ablation found" stands and should
   be recorded as a finding.**
4. How the `claude` CLI places cache breakpoints for separate `-p` runs, and whether `total_cost_usd` and `usage` of a
   resumed `-p` run are cumulative or per run (§6.3, §6.4). Both can be settled by one scripted run (§6.5), without
   reading any page.

### 7.4 What was not checked

- Every † and ? statement. The tools change often; menu labels, defaults and benchmark numbers may be a release or more
  out of date.
- Prices and token sizes of the CLI's own prefix `P`: unknown.
- Any measurement of AIditor: nothing was run, no token was counted, no model was called.
- The effect of caching on latency: not covered.
- The recommendations are this report's judgement. No usability test or benchmark of AIditor backs them.
