# Art and design systems: current state, state of the art, gaps

- **Date:** 2026-11-29
- **Checked against:** default branch `main`, commit `7e4689154fc868cbf141838f3c2361c8f485fb5a` (merge commit "Merge
  branch 'runa/runa-0a0a32/goal-54350da7' into 'main'"). All three drafts used the same commit. The goal branch adds
  only the three draft files on top of it (`git diff --stat 7e468915 HEAD` lists nothing else), so every file:line
  below is valid at this commit. The cited lines were re-checked by reading the code, not taken over unchecked.
- **Method:** code, tests and docs read with git, grep and read; outside sources read on the web. No `runa.db`, no
  `db_query`, no local Runa API, nothing run. So section 1 says what is **built**, not how often it is used.
- **Paths:** relative to the repository root. `art/` means `backend/internal/art/`, `fe/art/` means
  `frontend/src/art/`. A bare `:<line>` repeats the file named last.
- **Built in three steps:** design rounds (migration `214_art.sql`, commit `7e4b1df2`), approval into a design doc
  (commit `79308540`, migration `215_art_design_doc.sql`), and the frontend brief section plus "Find drifting" (commit
  `ff9eacc3`, migration `216_art_drift.sql`). The feature page is `docs/features/art.md`.
- **Sources:** every external claim links its source; all were accessed on 2026-11-29. The tools named in section 2
  are **inspiration only**: Art copies none of their names, layouts, text or code.

## Summary

Art already does what most AI design tools do not. It has a founder-only approval and a versioned design doc written
in code. A decision log keeps both chosen and rejected drafts with reasons. The doc goes into frontend briefs, and a
drift check compares code against it. The loop is still open at both ends. The founder starts every run, writes
free-text feedback every round, starts every drift check and presses every Retry. Drift findings are shown and
nothing more. The doc is prose: no machine-readable token file, no colour roles, no type scale, radius, shadow or
dark/light modes, and no accessibility check anywhere in Art. The top gaps (section 3) are:

1. drift runs only by hand and its findings lead nowhere;
2. frontend changes are not checked against the doc where they happen (review and pull request);
3. the doc is not machine-readable, so prompt, brief and drift check each re-parse Markdown;
4. the token model is too narrow for a real design system;
5. drafts reach the founder with no quality checks (token adherence, contrast).

## 1 Current state

### 1.1 Design runs and the fixed prompt

- **Start:** the founder uses **Start design run** on **Work → Art** with an optional topic (`fe/art/ArtPage.tsx:64-105`).
  That calls `POST /api/v1/art/runs` (`backend/internal/api/art.go:44-59`). `CreateArtRun` stores the run with round 1
  **pending**; the topic is capped at 32 KiB (`backend/internal/store/art.go:108-149`, `:40-42`).
- **Engine:** the art engine runs on the scheduler tick in the background (`backend/cmd/runa/main.go:451-454`), at most
  every `TickEvery` = 10 s (`art/art.go:142`). A pending round becomes a **Knowledge Work** task created in code, with no
  planning agent (`art/art.go:244-265`, `:321-331`). Without that department the round fails with the reason
  (`:251-254`), so it never stays pending (`docs/features/art.md:18-22`).
- **Task:** title "Art: design drafts for <topic> (round N)" and acceptance "2 or 3 self-contained HTML/CSS drafts …
  submitted with art_submit_drafts" (`art/prompt.go:104-114`). Only Knowledge Work workers get `art_submit_drafts`
  (`backend/internal/mcp/registry.go:383-393`, `backend/internal/mcp/server.go:155-158`).
- **The fixed prompt:** Go constants, the same for every company (`art/prompt.go:11-14`), assembled by `Prompt`
  (`:116-145`). Only the topic, the feedback, the current-state summary, the earlier rounds and the approved doc are
  inserted, each in a fence longer than any backtick run inside it (`:206-221`; `docs/features/art.md:26-40`). It says:
  - the result is "2 to 3 small mockups the founder looks at side by side", not repository code (`art/prompt.go:25-26`);
  - research comparable tools and "use what you find as inspiration only. Never copy any of them 1:1: no product names,
    no logos, no exact layouts and no copied text" (`:28-31`);
  - deliver 2 or 3 clearly different mockups, each a title, one self-contained HTML document with an inline `<style>`,
    and its reasoning (`:33-37`);
  - HTML rules "checked by code": no script, no `on*`, no `javascript:`, no external references, images only as inline
    SVG or `data:` URIs, system fonts only, at most 200 KB, realistic content (`:39-44`);
  - "Write every title, reasoning and every text in the mockups in English." (`:46`);
  - submit in one `art_submit_drafts` call with `{title, html, reasoning, closeness}`; "Do not change files in the
    repository." (`:48-51`);
  - round 2+: the feedback is "a hard requirement", and the drafts span "close to current", "moderate" and "bold"
    (`:63-67`);
  - with an approved doc: keep its colours, spacing, typography, components and UI rules unless the topic or the
    feedback asks otherwise, and say in the reasoning what moves away (`:72-76`).
- **First run:** `art_run.first_run` is stored (`backend/internal/store/art.go:135`) but no code reads it. The real
  switch is round 1 with no stored summary (`art/art.go:290-296`).

### 1.2 The existing-frontend summary

- **Detection in code:** `MirrorFrontend` lists the default branch of the company's mirror with `git ls-tree -r`
  (`art/frontend.go:164-205`). A file counts as frontend when it lies below a top-level `frontend`, `web`, `ui`,
  `client` or `webapp` directory (`:33-34`), has a UI extension (`.html .htm .css .scss .sass .less .tsx .jsx .vue
  .svelte`, `:40`), or is a `package.json` depending on a UI framework (`:36-37`, `:218-239`). Dependency and build
  directories are skipped, and the walk stops at 20,000 paths and 8 levels (`:23-28`, `:42-43`).
- **The ask:** in round 1 the prompt asks the agent to read the frontend and write "a current-state summary: colours,
  spacing, typography, components and pages, in plain sentences, at most a page" (`art/prompt.go:53-57`). It comes back
  as `current_state_summary` in the same tool call (`backend/internal/mcp/tools_art.go:50-54`) and is stored per run
  (`backend/internal/store/art.go:365-381`).
- **Use:** later rounds quote it as context (`art/prompt.go:130-132`); the page shows it collapsed
  (`fe/art/ArtPage.tsx:115-120`). It is agent-written free text; no code checks it against the repository.

### 1.3 Sandboxed preview

- **Server check before storing:** `art_submit_drafts` runs `CheckDrafts` first and saves nothing on a refusal
  (`backend/internal/mcp/tools_art.go:43-49`). It allows 2 or 3 drafts with title and reasoning (`art/art.go:114-128`),
  at most 200 KiB each (`:62-68`; `backend/internal/store/art.go:39`). It refuses `<script>`, `on*`, `<link>`,
  `<iframe>`, `<frame>`, `<object>`, `<embed>`, `<base>`, meta refresh, form `action`, `@import` and `srcset`
  (`art/art.go:30-43`). It also refuses any URL that is not a `data:` URI or `#fragment`, checking the
  entity-decoded text too (`:46-51`, `:75-105`).
- **Browser isolation:** `MockupPreview` renders each draft in an iframe with `sandbox=""`, `referrerPolicy="no-referrer"`
  and `srcDoc` (`fe/art/MockupPreview.tsx:17-34`). `mockupDoc` prepends the CSP `default-src 'none'; style-src
  'unsafe-inline'; img-src data:; font-src data:; form-action 'none'; base-uri 'none'` and scrubs scripts, `base`,
  `meta[http-equiv]` and `on*` again (`fe/art/mockupDoc.ts:1-35`).
- **Layout:** drafts sit side by side, each a fixed 360 px high (`fe/art/ArtPage.tsx:30`, `:183-196`), with title,
  closeness chip, reasoning and **Approve** (`:198-211`).

### 1.4 Feedback rounds

- **Form:** **Feedback for the next round** is enabled only when the latest round is done (`fe/art/ArtPage.tsx:266-315`).
  `POST /api/v1/art/feedback` refuses empty feedback and a latest round that is not done
  (`backend/internal/api/art.go:61-89`). `StartArtRoundFeedback` inserts round N+1 as pending
  (`backend/internal/store/art.go:159-183`).
- **Context:** the next prompt carries the feedback as a hard requirement, the summary, and the latest 3 earlier rounds
  with the first 6 KiB of each draft's html (`art/prompt.go:19-23`, `:128-135`, `:180-199`).
- **Failures:** a running round fails when its task failed, was cancelled or superseded, ended without drafts, is gone,
  or ran past `RoundTimeout` = 3 h (`art/art.go:139`, `:333-363`). The page shows the error and one **Retry**
  (`fe/art/ArtPage.tsx:243-264`; `backend/internal/api/art.go:91-112`).

### 1.5 Approval into `docs/design/` with the decision log

- **Choosing:** **Approve** takes every part from one draft; **Combine drafts** picks one draft per part
  (`fe/art/ArtPage.tsx:150-181`). The five parts are colours, spacing, typography, components and UI rules
  (`backend/internal/store/artapproval.go:31-32`).
- **Extraction in code:** `art.Preview`/`DraftParts` read the parts out of the draft's CSS and reasoning with regexes
  (`art/designdoc.go:193-205`, `:214-466`). The UI rules are four fixed defaults ("One UI language: English", empty,
  loading and error states, `:60-66`) plus up to 12 reasoning sentences with "always", "never" or "must" (`:417-439`).
  Every section is editable before approval (`fe/art/ArtApproval.tsx:186-243`).
- **Founder only:** `POST /api/v1/art/approve` accepts only a `human:` actor, otherwise 403 `founder_only`
  (`backend/internal/api/art_approval.go:136-139`). It needs all five sections (`:157-162`).
- **The doc:** `art.Build` writes Markdown in code, never by an agent (`art/designdoc.go:484-523`): `## Design tokens`
  (Colours, Spacing, Typography), `## Components`, `## UI rules`, `## Decision log`, at the fixed path
  `docs/design/design.md` (`:21`; `docs/features/art.md:158-173`).
- **Decision log:** one entry per approval with **Chosen** (part → draft), **Why** and **Rejected** with reasons;
  earlier entries are copied word for word (`art/designdoc.go:513-517`, `:525-587`). Every part is marked "(text edited
  by the founder)" because the API always sends all five texts (`:557-561`; `docs/features/art.md:168-170`).
- **Delivery in code:** the engine commits the doc on a delivery goal's branch with no agent session, checks the
  committed bytes, records one done task, publishes the branch and closes the goal so it goes through QA. Only then is
  the doc stored as the company's approved doc (`art/approve.go:84-168`, publish and store at `:153-167`;
  `docs/features/art.md:222-242`). A pending or writing approval older than 1 h fails (`art/approve.go:28`); Retry
  reuses the goal (`:170-179`).

### 1.6 The frontend skill/checklist

- It is a **brief section**, not a Claude Code skill. `briefWorker` adds it after the "Planned files" line
  (`backend/internal/supervisor/prompt.go:989`, `:998-1004`; `docs/features/art.md:190-220`).
- **When:** `frontendTask` decides in code from the task's declared files with `art.FrontendPath`; a task with no files
  is never frontend work (`backend/internal/supervisor/design_doc_brief.go:30-43`).
- **What:** with an approved doc, a fixed `design_checklist` ("Use the existing components and design tokens only …",
  "Cover the empty, loading and error states …", "Keep all UI text in one language.") and the doc without its log, cut
  at 12 KiB (`backend/internal/supervisor/design_doc_brief.go:19-28`, `:48-86`).
- **Budget:** the doc is the first part cut when a first message is over budget; the note then says "Design doc not
  shown; read docs/design/design.md in the repository." The checklist is never cut
  (`backend/internal/supervisor/first_message_budget.go:26`, `:68`, `:105`).
- **Only workers:** `writeDesignDoc` is called only from `briefWorker`, so review briefs carry no design section
  (`backend/internal/supervisor/prompt.go:1002-1004`).

### 1.7 Find drifting

- **Start:** a button on the Art page, disabled until a doc is approved (`fe/art/ArtDrift.tsx:64-81`).
  `POST /api/v1/art/drift` is the only caller of `Engine.StartDrift` (`backend/internal/api/art_drift.go:37`;
  `art/driftrun.go:56`). There is no schedule and no check at merge.
- **Code check:** pins the default-branch head (`art/driftrun.go:105-132`). `ParseTokens` reads the colours, a spacing
  scale, the font families and the UI language back out of the Markdown doc (`art/doctokens.go:69-164`). The scan reads
  frontend style, markup and script files, skips `docs/design/`, build output and tests (`art/drift.go:73-108`), and
  caps at 2,000 files, 16 MiB and 1,000 findings (`:35-45`). Four kinds (`:27-33`): **colour** literals off the token
  colours, **spacing** off the scale, **font** families the doc does not name, and **language** for text clearly in
  another language, for English and German only (`:511-522`; `docs/features/art.md:277-309`).
- **Agent report:** a Knowledge Work task, "Art: drift report against design doc vN", judges only component reuse,
  missing empty/loading/error states, layout and hierarchy, and wording. It must not repeat the code findings, and it
  delivers a fix proposal per finding (`art/driftrun.go:253-272`). The report is submitted with
  `art_submit_drift_report` (`backend/internal/mcp/tools_artdrift.go:20-44`), with a 2 h timeout and Retry
  (`docs/features/art.md:311-359`).
- **Follow-up:** findings are one table per kind and the report is rendered as Markdown (`fe/art/ArtDrift.tsx:156-229`).
  No code turns a finding or report into a ticket, goal or task; nothing in orch, qa or the ticket code reads drift runs.

### 1.8 Next to Art: Runa's own design system

Runa's own UI has a hand-written design system in `docs/design/` (`README.md`, `tokens.md`, `components.md`,
`do-dont.md`, `style-backlog.md`). Its tokens are in `frontend/src/theme/tokens.css`, with dark and light values,
radius, shadows, motion and a contrast table (`docs/design/README.md:61-75`). A **test gate**,
`frontend/src/theme/noHardcodedStyles.test.ts`, fails on hard-coded colours and sizes, and an allowlist only shrinks
(`docs/design/README.md:81-103`). A WCAG contrast test exists too (`frontend/src/theme/contrast.test.ts:37`). Art
neither reads nor writes these files: its doc is a separate `docs/design/design.md`, and the drift scan skips
`docs/design/` (`art/drift.go:92`). So Runa's own system is stricter than what Art gives other companies. It enforces
in CI, models modes and checks contrast. Art only reports, on demand.

## 2 State of the art

The tools below are **inspiration only**. Art must not copy any of them 1:1. Vendor numbers are vendors' own
measurements and are marked as such.

### 2.1 Design-system tools

- **Token tiers are the norm.** Material 3 has reference, system (roles such as `primary`, `on-surface`) and component
  tokens, as CSS custom properties on the web ([Material Web: theming](https://material-web.dev/theming/material-theming);
  [m3.material.io: Foundations](https://m3.material.io/foundations)). Primer has base tokens that never appear in code,
  functional tokens such as `bgColor-inset` that respect colour modes, and few component tokens, built with Style
  Dictionary ([primer/primitives](https://github.com/primer/primitives);
  [Primer: token names](https://primer.style/foundations/primitives/token-names)).
- **Stable names, varying values.** A Carbon theme gives the same token names new values; the defaults are white, g10,
  g90 and g100 ([Carbon: Themes overview](https://carbondesignsystem.com/elements/themes/overview/)). Atlassian's themes
  cover light, dark, high contrast and also density, reduced motion and custom type
  ([Atlassian: Design tokens explained](https://atlassian.design/foundations/tokens/design-tokens/)). Salesforce SLDS 2
  exposes "global styling hooks" (`--slds-g-*`) for colour, font, radius, shadow, spacing and sizing and does not
  support overriding them
  ([Salesforce: SLDS styling hooks](https://developer.salesforce.com/docs/platform/lwc/guide/create-components-css-custom-properties)).
- **Governance.** Carbon sends experiments to Carbon Labs and moves contributions through Discovery, Delivery, Launch
  and Scale under a steering committee ([Carbon: Contributing](https://carbondesignsystem.com/contributing/get-started/);
  [Carbon: product development lifecycle](https://carbondesignsystem.com/contributing/product-development-lifecycle/)).
- **Context for agents.** Figma's MCP server gives coding agents design context (`get_design_context`,
  `get_variable_defs`, `get_code_connect_map`) ([Figma developers: MCP server](https://developers.figma.com/docs/figma-mcp-server/)).
  Code Connect maps design components to code components; Figma reports a 19.6% lower median task time with it, a
  vendor measurement ([Figma blog: The benefits of Code Connect in MCP](https://figma.com/blog/the-benefits-of-code-connect-in-mcp)).
  Atlassian calls its system a "context engine" for AI: structured content, agent skills and an MCP server
  ([Atlassian blog: the context engine for the AI era](https://www.atlassian.com/blog/ai-at-work/atlassian-design-system-building-the-context-engine-for-the-ai-era)).
  Adobe Spectrum ships MCP servers for token values and component schemas
  ([Spectrum Design Data: AI](https://opensource.adobe.com/spectrum-design-data/ai)).
- **States as a catalogue.** Storybook 9 groups interaction, accessibility and visual tests; its accessibility addon
  runs axe-core on every story ([Storybook blog: Storybook 9](https://storybook.js.org/blog/storybook-9/);
  [Storybook docs: accessibility testing](https://storybook.js.org/docs/writing-tests/accessibility-testing)).
- **Code you own.** shadcn/ui copies component source into the project, and a registry item can carry "code, config,
  rules, docs" ([shadcn/ui docs](https://v3.shadcn.com/docs);
  [shadcn/ui: universal registry](https://ui.shadcn.com/docs/changelog/2025-07-universal-registry)). Radix Primitives
  are unstyled, accessible parts following WAI-ARIA ([Radix Primitives](https://radix-ui.com/primitives)).

### 2.2 AI UI and design generators

| Tool | Where consistency comes from | Source |
| --- | --- | --- |
| v0 | shadcn/ui by default, or an imported team design system; heavily changed components can give "unexpected" output | [v0 docs: Design systems](https://v0.app/docs/design-systems) |
| Figma First Draft / Make | Fixed built-in libraries; Make later took style context from one library at a time | [Figma help: Use First Draft](https://help.figma.com/hc/en-us/articles/23955143044247); [Figma blog: Config 2025 recap](https://www.figma.com/blog/config-2025-recap/) |
| Stitch | Gemini-based generation from prompt or image, paste to Figma, code export | [Google Developers blog: Introducing Stitch](https://developers.googleblog.com/en/stitch-a-new-way-to-design-uis/) |
| Lovable | Persistent workspace and project instructions; reads `AGENTS.md`/`CLAUDE.md`; warns instructions may be missed in long chats | [Lovable docs: Knowledge](https://docs.lovable.dev/features/knowledge) |
| Bolt | A design system "compiled" from the team's component library and docs, re-synced on change | [Bolt: Design system intro](https://support.bolt.new/building/design-system/introduction) |
| Uizard | Theme generated from a prompt, screenshot or URL | [Uizard: Design a website theme](https://uizard.io/blog/design-a-website-theme-in-uizard/) |
| Claude skills | Anthropic's `frontend-design` skill: one committed aesthetic, CSS variables, no generic default fonts | [Claude blog: Improving frontend design through Skills](https://claude.com/blog/improving-frontend-design-through-skills) |

- **How well it works:** Atlassian reports about 70% design-system accuracy in one pass, better over iterations
  (vendor) ([Atlassian blog: Turning handoffs into handshakes](https://www.atlassian.com/blog/how-we-build/turning-handoffs-into-handshakes-integrating-design-systems-for-ai-prototyping-at-scale)).
  Atlassian also found a portable DESIGN.md did worse than its MCP server and skills in its own, non-conclusive tests
  ([Atlassian blog: DESIGN.md is here](https://www.atlassian.com/blog/how-we-build/atlassians-design-md-is-here-what-we-learned-testing-portable-design-context-in-practice)).
- **Feedback:** chat everywhere, plus point-and-edit on an element (Lovable visual edits,
  [Lovable docs: Visual edits](https://docs.lovable.dev/features/visual-edit)).
- **No approval state:** in these tools the latest generation is the current version. None of the docs reviewed shows
  an approval step that writes a versioned design contract with rejected options and reasons.

### 2.3 Design-token pipelines: the W3C Design Tokens format

- The W3C Design Tokens Community Group published its **first stable version, 2025.10, on 2025-10-28**, with Format,
  Color and Resolver modules ([W3C DTCG blog](https://w3.org/community/design-tokens/2025/10/28/design-tokens-specification-reaches-first-stable-version/);
  [Design Tokens Format Module 2025.10](https://www.w3.org/community/reports/design-tokens/CG-FINAL-format-20251028/)).
  It is a Community Group report, **not a W3C Standard**; tools cite the dated version they follow
  ([DTCG FAQ](https://www.designtokens.org/faq/)).
- The format is JSON with `$value`, `$type`, `$description`, groups, aliases and `$extensions`. The **Resolver** module
  models sets, modifiers (for example "theme" with light and dark contexts) and a resolution order
  ([Design Tokens Resolver Module 2025.10](https://www.w3.org/community/reports/design-tokens/CG-FINAL-resolver-20251028/)).
  Brand × theme as two modifiers is still discussed
  ([public-design-tokens-log, Jan 2026](https://lists.w3.org/Archives/Public/public-design-tokens-log/2026Jan/0027.html)).
- **Style Dictionary** v5 takes DTCG 2025.10 as its base format and builds CSS, JS, iOS and Android outputs
  ([Style Dictionary 5.5.0 README](https://unpkg.com/style-dictionary@5.5.0/README.md);
  [zeroheight help: Style Dictionary v5 migration](https://help.zeroheight.com/hc/en-us/articles/48049028236187)).
  **Tokens Studio** stacks theme groups for brand × mode and converts to DTCG
  ([Tokens Studio: themes overview](https://docs.tokens.studio/manage-themes/themes-overview);
  [Tokens Studio: convert to DTCG](https://docs.tokens.studio/convert-to-dtcg-format)). **Terrazzo** supports resolvers
  ([Terrazzo: resolvers](https://terrazzo.app/docs/guides/resolvers/)).

### 2.4 Drift detection and visual-regression testing

- **Token lint rules:** Atlassian's `ensure-design-token-usage` enforces tokens over hard-coded values and is
  auto-fixable ([Atlassian: ensure-design-token-usage](https://atlassian.design/components/eslint-plugin-design-system/ensure-design-token-usage)).
  Mozilla's Stylelint rules `use-design-tokens` and `no-base-design-tokens` flag raw values and block base
  (non-semantic) tokens in components ([Firefox source docs: use-design-tokens](https://firefox-source-docs.mozilla.org/code-quality/lint/linters/stylelint-plugin-mozilla/rules/use-design-tokens.html)).
  `stylelint-declaration-strict-value` accepts any variable, so alone it cannot tell a token from a non-token
  ([npm: stylelint-declaration-strict-value](https://npmjs.com/package/stylelint-declaration-strict-value)).
- **Design-side lint:** Figma **Check designs** finds hard-coded colours, text styles, radius and spacing and suggests
  the matching variable ([Figma help: Check designs](https://help.figma.com/hc/en-us/articles/39592284074263-Check-designs-in-Figma)).
  Users ask for a way to ignore intended exceptions
  ([Figma forum: Check designs](https://forum.figma.com/product-updates-3/check-designs-catch-what-s-off-ship-what-s-right-54551)).
- **Adoption as a trend:** Omlet tracks component adoption as a trend line
  ([Zeplin blog: How Optimizely uses Omlet](https://blog.zeplin.io/optimizely-harmony-session-2023)). Productboard
  feeds react-scanner, ESLint and Stylelint into dashboards
  ([Productboard: measuring design system adoption](https://productboard.com/blog/how-we-measure-adoption-of-a-design-system-at-productboard)).
- **Visual regression:** Playwright `toHaveScreenshot` keeps baselines and has `threshold`, `maxDiffPixels` and
  `maxDiffPixelRatio` ([Playwright: SnapshotAssertions](https://playwright.dev/docs/api/class-snapshotassertions)).
  Chromatic keeps baselines per branch, carries accepted ones over on merge, and TurboSnap skips unchanged stories
  ([Chromatic docs: test](https://www.chromatic.com/docs/test); [Chromatic docs: TurboSnap](https://chromatic.com/docs/turbosnap)).
  Applitools offers Strict, Layout and Ignore-Colors match levels
  ([Applitools: match levels](https://applitools.com/docs/eyes/concepts/best-practices/match-levels)). Percy's Visual
  Review Agent boxes only meaningful changes and summarises them
  ([BrowserStack docs: Visual Review Agent](https://www.browserstack.com/docs/percy/ai-agents/visual-review-agent/overview)).
  In all of them a baseline is whatever someone last accepted.

### 2.5 Accessibility checks

- **WCAG 2.2** is in force; it adds 2.4.11 Focus Not Obscured (AA) and 2.5.8 Target Size, at least 24 × 24 CSS px (AA)
  ([W3C WAI: What's new in WCAG 2.2](https://w3.org/WAI/standards-guidelines/wcag/new-in-22/)). **WCAG 3** is a Working
  Draft, the latest from 2026-03-03 ([W3C WAI news: WCAG 3 Working Draft](https://www.w3.org/WAI/news/2026-03-03/wcag3)).
  APCA is a candidate contrast method for WCAG 3, not a requirement
  ([Myndex/apca-introduction](https://github.com/Myndex/apca-introduction)).
- **Engines:** axe-core avoids false positives by design
  ([Deque: coverage report](https://www.deque.com/automated-accessibility-coverage-report/)). Pa11y runs
  HTML_CodeSniffer and axe ([pa11y/pa11y](https://github.com/pa11y/pa11y)). Lighthouse scores on axe audits
  ([Chrome for Developers: Lighthouse accessibility scoring](https://developer.chrome.com/docs/lighthouse/accessibility/scoring)).
- **Coverage is partial:** in Deque's data, automated tests found 57% of issues by volume and touched 16 of 50 WCAG 2.1
  AA criteria. Contrast alone was about 30% of all issues (vendor)
  ([Deque blog: automated testing identifies 57 percent](https://www.deque.com/blog/automated-testing-study-identifies-57-percent-of-digital-accessibility-issues)).
  GDS found the best single tool caught 37% of planted barriers and 29% were caught by none
  ([GOV.UK accessibility blog](https://accessibility.blog.gov.uk/2017/02/24/what-we-found-when-we-tested-tools-on-the-worlds-least-accessible-webpage/)).

### 2.6 Design review workflows

- Critique works best with a sharp, specific question and the purpose stated first
  ([A List Apart: Asynchronous design critique](https://alistapart.com/article/async-design-critique-giving-feedback/);
  [Atlassian/Loom: design review](https://www.atlassian.com/blog/loom/design-review)). Microsoft runs async design
  reviews like pull requests
  ([Microsoft playbook: async design reviews](https://playbook.microsoft.com/code-with-engineering/design/design-reviews/recipes/async-design-reviews/)).
- Decision records are superseded, never edited
  ([Martin Fowler: Architecture Decision Record](https://www.martinfowler.com/bliki/ArchitectureDecisionRecord.html)).
  Thoughtworks named "design system decision records"
  ([Thoughtworks Radar](https://thoughtworks.com/radar/techniques/design-system-decision-records)).
- **VLM-as-judge:** UICrit improved LLM UI feedback by 55% with few-shot and visual prompting, but it "does not yet
  match" humans ([arXiv 2407.08850](https://arxiv.org/abs/2407.08850)). MLLMs are not replacements for human evaluation
  ([arXiv 2510.08783](https://arxiv.org/abs/2510.08783v1)). Pairwise judging beats absolute scoring
  ([arXiv 2505.05026](https://arxiv.org/abs/2505.05026v1)). DesignPref found that a model tuned on **one** designer's
  pairwise choices predicted that designer better than one trained on 20× more aggregate data
  ([arXiv 2511.20513](https://arxiv.org/abs/2511.20513)).

### 2.7 Consistency across many products

- **Foundation, brand, product layers** with a cascade: Adobe Spectrum's spec
  ([Spectrum Design Data: spec](https://opensource.adobe.com/spectrum-design-data/spec)). Figma's extended collections
  let each brand override a parent's values ([Figma help: extended collections](https://help.figma.com/hc/en-us/articles/36346281624471)).
  Wayfair and Infinum keep token names shared and values per brand
  ([Wayfair: UI at scale](https://medium.com/wayfair-design/ui-at-scale-how-wayfair-supports-multiple-brands-and-geos-with-a-shared-code-base-4e2bfb1e7067);
  [Infinum: multibrand tokens](https://infinum.com/blog/multibrand-design-system-tokens/)).
- **One component set, many surfaces:** Polaris web components serve all Shopify surfaces, and apps "automatically
  inherit updates" ([Shopify: Polaris unified](https://shopify.dev/changelog/blog/polaris-unified-and-for-the-web)).
- **Contribution sized by frequency versus cost** ([EightShapes: Defining contributions](https://eightshapes.com/articles/defining-contributions)),
  with centralised or federated teams
  ([Brad Frost: Beyond the toolkit](https://bradfrost.com/blog/post/clarity-conferencebeyond-the-toolkit-spreading-a-system-across-people-products/)).

## 3 Gaps

Ranked by impact on (a) consistent, high-quality UI across all companies, (b) little back-and-forth for the founder
and (c) unattended operation (company rules: Runa runs unattended and resolves stuck states itself or gives the
founder one clear button; code before AI). Each recommendation is sized as one goal.

### Gap 1: Drift runs only by hand, and its findings lead nowhere

- **Current state:** the founder must press **Find drifting**. There is no schedule and no trigger after a merge.
  Findings and the agent's fix proposals are only displayed; no ticket, goal or task follows.
- **Evidence:** the only caller of `StartDrift` is `backend/internal/api/art_drift.go:37`; display only in
  `fe/art/ArtDrift.tsx:156-229`; the agent writes fix proposals that nobody acts on (`art/driftrun.go:265-268`).
  Outside practice: Atlassian's token rule auto-fixes; Omlet and Productboard track drift as a trend (2.4).
- **Recommendation, goal "Art: automatic drift check with fix goals":** after every merge to the default branch that
  touches frontend files, Runa runs the code drift check in code and stores it as today. When it has findings, Runa
  opens one fix goal per check, with the nearest-token replacement per finding and the doc version, so a worker fixes
  the code with no founder step. Only a value that repeats across many files becomes one founder question: "adopt into
  the doc, or fix the code?"

### Gap 2: Frontend changes are not checked against the doc where they happen

- **Current state:** only worker briefs of tasks whose declared files look like frontend get the doc. Review briefs
  get none, and `.ts` files outside a frontend directory do not count. No pull request is checked against the doc,
  so drift is only found after it is merged.
- **Evidence:** `writeDesignDoc` only from `briefWorker` (`backend/internal/supervisor/prompt.go:989`, `:1002-1004`);
  `uiExts` without `.ts`/`.js` (`art/frontend.go:40`); `frontendTask` needs declared files
  (`backend/internal/supervisor/design_doc_brief.go:30-43`). By contrast, Runa's own UI has a CI gate
  (`docs/design/README.md:81-97`). Outside: Chromatic and Percy block the pull request until changes are reviewed (2.4).
- **Recommendation, goal "Art: design check on frontend pull requests":** before a goal's branch is published, Runa
  runs `art.Scan` on the files the branch changed and keeps only findings that are new against the default branch. New
  findings go into the reviewer's brief together with the design section and checklist, and the review must fix them
  or name an approved exception. This runs in code and adds no founder step.

### Gap 3: The design doc is not machine-readable

- **Current state:** the doc is Markdown only. Prompt, brief and drift check each read it back as prose, and frontend
  code cannot import it.
- **Evidence:** fixed Markdown at `docs/design/design.md` (`art/designdoc.go:21`, `:484-523`); `ParseTokens` re-parses
  code spans from the Markdown (`art/doctokens.go:69-164`). Outside: DTCG 2025.10 is the first stable token format, and
  Style Dictionary v5 builds from it (2.3). Atlassian found structured context beat a prose DESIGN.md in its own tests
  (2.2).
- **Recommendation, goal "Art: DTCG token file beside the design doc":** each approval also writes
  `docs/design/tokens.json` in code, in DTCG 2025.10 format, from the same values `art.Build` writes. Each token carries
  the decision-log entry in `$extensions`. The drift check reads the JSON instead of parsing Markdown, and the doc
  states the DTCG version it follows.

### Gap 4: The token model is too narrow for a real design system

- **Current state:** the doc keeps raw colour literals, a spacing scale and font families. There are no colour roles
  (surface, text, accent, danger), no type scale, radius, shadow or motion, no dark/light modes and no approved contrast
  pairs. Runa's own hand-written system has all of these.
- **Evidence:** extraction is literals by regex (`art/designdoc.go:214-334`); `ParseTokens` keeps only font families
  from Typography (`art/doctokens.go:127-154`); drift kinds are colour, spacing, font and language only
  (`art/drift.go:27-33`). Runa's own tokens cover dark and light, radius, shadows, motion and contrast
  (`docs/design/README.md:53-59`, `:65`). Outside: Material 3 and Primer role tiers, Carbon/Atlassian modes, Mozilla's
  `no-base-design-tokens` (2.1, 2.4).
- **Recommendation, goal "Art: colour roles, type scale and modes in the design doc":** extraction and the doc gain
  colour roles (from the draft's custom property names), a type scale, radius and shadow. The approval form shows them
  as editable sections. The drift check reports a raw value with the role it should use. A second theme (dark or
  light) is stored as a mode when the draft defines one.

### Gap 5: Drafts reach the founder with no quality checks

- **Current state:** drafts are checked for safety only. Nothing checks whether a draft keeps the approved tokens,
  whether its text/background pairs pass WCAG contrast, or whether targets and focus are visible.
- **Evidence:** `CheckHTML` covers tags and URLs (`art/art.go:30-51`); the default UI rules name language and states,
  not contrast or focus (`art/designdoc.go:60-66`); Runa's own contrast test lives outside Art
  (`frontend/src/theme/contrast.test.ts:37`). Outside: contrast is about 30% of all accessibility issues and is pure
  arithmetic (2.5).
- **Recommendation, goal "Art: token and contrast check on every draft":** when drafts are submitted, Runa runs the
  drift scan against the approved tokens and a WCAG 2 contrast check of each text/background pair, in code. The results
  appear as a short "checks" line on each draft card, never as a founder question. A draft below AA contrast is
  refused with what to fix, like a safety refusal. The approval of a doc colour pair below AA is refused too.

### Gap 6: The founder writes free-text feedback every round

- **Current state:** each round needs a written answer, so the founder has to know what to ask for. Drafts state no
  question they differ on.
- **Evidence:** the feedback form and API need non-empty text (`fe/art/ArtPage.tsx:266-315`;
  `backend/internal/api/art.go:75-78`); the prompt asks for three closeness levels, not a choice
  (`art/prompt.go:63-67`). Outside: critique works best with one sharp question (2.6); pairwise judging is the strong
  use of VLMs (2.6).
- **Recommendation, goal "Art: one decision question per round":** the research agent submits, with its drafts, the
  one question they differ on and its two or three options. The page shows the options as buttons, and the chosen
  option becomes the next round's feedback; free text stays optional. This turns each round into one click.

### Gap 7: Transient failures wait for a founder Retry

- **Current state:** failed rounds, approvals and drift reports wait for the founder's **Retry**, even after a timeout
  or a crashed session that a plain retry would fix.
- **Evidence:** Retry endpoints and buttons (`backend/internal/api/art.go:91-112`;
  `backend/internal/api/art_approval.go:227`; `backend/internal/api/art_drift.go:76`); timeouts 3 h, 1 h, 2 h
  (`art/art.go:139`; `art/approve.go:28`; `art/driftrun.go:27-29`).
- **Recommendation, goal "Art: automatic retry of failed rounds, approvals and reports":** on a timeout or a failed
  task, the engine retries once in code, on its own tick, and records the attempt as today. Only a second failure, or a
  cause a retry cannot fix (no department, no frontend), shows the Retry button with the reason. This follows "code
  before AI" and keeps the founder at one clear button.

### Gap 8: The current-state baseline is unverified and ignores an existing design system

- **Current state:** the summary of the existing frontend is agent-written prose, asked again in every run and checked
  by nothing. An existing design system in the repository is never read. For Runa itself, that means `tokens.md` and
  `tokens.css`.
- **Evidence:** summary from the tool call (`backend/internal/mcp/tools_art.go:50-54`), per run
  (`backend/internal/store/art.go:365-381`); `first_run` unused (`:135`); the drift scan skips `docs/design/`
  (`art/drift.go:92`); Runa's own system (`docs/design/README.md:61-75`).
- **Recommendation, goal "Art: code-built frontend baseline per company":** before round 1, Runa extracts in code the
  values the frontend really uses: custom properties, the most used colours, spacing and font families. Existing token
  files (`tokens.css`, `*.tokens.json`) count first. Runa stores the result per company with the commit sha and quotes it
  in every round 1 next to the agent's summary. Before any approval, this baseline also serves as the doc for a first
  drift check.

### Gap 9: The UI language is fixed to English

- **Current state:** the prompt makes every mockup text English, and every doc starts with "One UI language: English".
  A company whose product is in another language gets mockups and a doc that disagree with its product. The language
  drift check knows only English and German.
- **Evidence:** `art/prompt.go:46`; `art/designdoc.go:62`; `art/drift.go:511-522`; the checklist says "one language"
  without naming it (`backend/internal/supervisor/design_doc_brief.go:23`).
- **Recommendation, goal "Art: the company's UI language in mockups and doc":** the frontend baseline (gap 8) detects
  the product's UI language. The prompt asks for mockup text in that language (reasoning stays English), and the
  default UI rule names it. The brief checklist then says "Keep all UI text in <language>".

### Gap 10: The doc counts as approved before it is merged

- **Current state:** the doc is stored as the approved doc once its branch is published, not once QA merges it. Briefs
  quote it and point workers to `docs/design/design.md`, which may not be on the default branch yet. If the pull
  request is held or closed, the approved doc and the repository disagree.
- **Evidence:** store after publish (`art/approve.go:153-167`); brief and budget note
  (`backend/internal/supervisor/design_doc_brief.go:48-62`; `backend/internal/supervisor/first_message_budget.go:68`).
- **Recommendation, goal "Art: design doc state follows its pull request":** the approval records "published" and
  becomes the approved doc only when its pull request is merged. Until then, briefs quote it as
  "approved, merging" and say not to read the path. A closed pull request turns the approval failed with the reason.

### Gap 11: The decision log cannot tell edited sections from untouched ones

- **Current state:** every part is marked "text edited by the founder", so the log loses the signal of what the founder
  changed. That signal is the most valuable preference data Art has.
- **Evidence:** `art/designdoc.go:557-561`; `backend/internal/api/art_approval.go:157-162`;
  `docs/features/art.md:168-170`.
- **Recommendation, goal "Art: mark only sections the founder changed":** the approve API compares each section text
  with the code-built preview of the chosen draft. Only a differing section gets the mark, and the log entry records
  the diff size. Supersession words ("superseded by entry N") make clear which decision still governs.

### Gap 12: No visual baseline, and a narrow preview

- **Current state:** drafts are only live iframes, a fixed 360 px high, with no viewport switch or theme toggle.
  Nothing renders the approved draft or the real frontend to compare them.
- **Evidence:** `fe/art/ArtPage.tsx:30`, `:183-196`; `fe/art/MockupPreview.tsx:17-34`; no screenshot code in
  `backend/internal/art`. Outside: per-branch baselines and Layout/Ignore-Colors matching (2.4).
- **Recommendation, goal "Art: mobile and desktop preview with theme toggle":** each draft card gets a desktop and
  mobile width and, when the draft defines both themes, a light/dark switch, all inside the existing sandbox and CSP.
  Screenshot baselines of the approved draft need a headless browser on the host and are left to a later goal.

## 4 Where Art could lead rather than follow

- **Approval with reasons, kept forever.** None of the generators or systems reviewed records why an option was
  rejected next to the decision (2.2). Art's log ("Chosen", "Why", "Rejected") is the start of a design ADR series
  (2.6) that agents read before proposing a change.
- **A personal preference model from the log.** DesignPref shows that one decider's pairwise choices beat generic taste
  (2.6). Art's log is exactly that data. Giving the drafting agent the founder's latest chosen/rejected pairs as
  few-shot examples can make round 1 land closer, so fewer rounds are needed.
- **Tokens with provenance.** Putting the decision-log entry into each DTCG token's `$extensions` ties every value to a
  founder decision and its reason. No tool reviewed does this.
- **Drift as a closed loop that separates "fix the code" from "change the system".** Lint tools compare code with a
  package; visual tools compare with the last accepted screenshot (2.4). Art compares with a founder-approved doc
  version. Code fixes code with no founder step, and only "adopt into the doc?" reaches the founder. A drift count per
  doc version shows consistency improving over time, which vendors only claim.
- **Accessibility at the design stage.** Rejecting a failing colour pair before it becomes an approved token means code
  built from the doc starts compliant. Results are labelled "automated checks passed (covers part of WCAG)", never
  "accessible" (2.5).
- **Agents as federated contributors with a human gate.** Federated design-system models rely on product teams
  contributing (2.7). In Runa the product teams are agents. A frontend task that needs a new value can propose it as a
  small approval with the drift evidence. Small changes are one click and large ones a full round, sized by frequency
  versus cost.
- **Safe previews as a principle.** Art's server-side HTML check plus a sandboxed, CSP-locked iframe
  (`art/art.go:30-105`; `fe/art/mockupDoc.ts:1-35`) is stricter than anything the generators document. Keep it as a
  stated rule.
- **Honest judging.** The papers show VLMs are weak as absolute scorers (2.6). Art should show pass/fail code checks and
  a short pairwise rationale, never a "quality score".

## 5 Proposed Art focus for the direction document

- **Close the drift loop without the founder:** an automatic drift check after merges and on frontend pull requests,
  with fix goals in code; the founder only answers "adopt into the doc or fix the code" (gaps 1, 2).
- **Make the design doc a real, machine-readable design system:** a DTCG 2025.10 token file beside the doc, with colour
  roles, type scale, radius, shadow and modes, read by prompt, brief and drift check alike (gaps 3, 4).
- **Check quality before the founder sees it:** token adherence and WCAG contrast on every draft and every approved
  colour pair, in code, shown as results rather than questions (gap 5).
- **One click per round:** each round ends with one decision question with options, and transient failures retry
  themselves before a Retry button appears (gaps 6, 7).
- **Start from what each company already has:** a code-built baseline of the existing frontend, its tokens and its UI
  language, so every company's doc fits its product (gaps 8, 9).
