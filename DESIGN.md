# AIditor Design System

This document is the **single source of truth for how AIditor looks and feels**. Every new
feature, panel, dialog, or control must be designed against it *before* implementation. The
goal: a new surface should be indistinguishable in polish and language from the existing ones.

The styling itself lives in code — `resources/theme/dark.qss` (chrome), the `QPalette` set in
`src/main.cpp` (roles for custom painting), and `EditorTheme` constants in
`src/editor/SyntaxHighlighter.h` (the few colors QSS/QPalette can't reach). When this document
and the code disagree, the code has drifted: fix one of them deliberately, never silently.

Validated 2026-06 against the JetBrains bar (IntelliJ New UI / Islands theme / Fleet) at a
researched, screenshot-verified **9/10**. The rules below are what got it there.

---

## 1. North star & design principles

**The reference is JetBrains, not VSCode.** When JetBrains and VSCode conventions differ,
follow JetBrains. Concretely that means: denser information, one composed top bar, tool
windows that are *hidden* (never "closed"), live status-bar widgets, file-type iconography
everywhere, and the **Islands** surface model (rounded panels floating on a canvas — the
JetBrains default look since 2025.3).

Principles, in tension-resolution order:

1. **Fast** beats pretty. No visual feature may add per-keystroke, per-paint, or per-scroll
   cost in the editor (see §13). A decoration that costs typing latency is wrong by definition.
2. **Calm chrome, one accent.** The purple accent `#bd93f9` has a strict budget (§3.4).
   Everything else is a quiet gray ladder. If a new feature "needs" a second accent, the
   design is wrong (the one sanctioned exception: the find current-match orange, §3.5).
3. **Three planes, always legible** (§3.1). Every new surface must declare which plane it
   sits on. Nothing floats between planes.
4. **States are not optional.** Every interactive control ships hover, pressed,
   checked/selected, focus, and disabled states on day one (§9). A control with missing
   states reads as broken.
5. **Empty states are designed, not defaulted** (§10). A blank panel is a bug.
6. **Theme-loading future:** colors live in QSS/QPalette, never in widget C++ (§4.3). This is
   what keeps the path to VSCode theme compatibility open — it is an architectural rule, not
   a style preference.

---

## 2. The Islands layout model

The window is composed of full-width **chrome strips** (top bar, status bar) sandwiching a
**canvas** on which rounded **islands** float:

```
┌──────────────────────────────────────────────────────────────┐
│ ☰  AIditor ⌄                    [🔍 Search…       Ctrl+P] ⧉ 💬 ⚙ │  top bar (38px, canvas)
├──────────────────────────────────────────────────────────────┤
│ ╭─────────────╮ ╭──────────────────────────╮ ╭─────────────╮ │
│ │Explorer│Srch│ │ tab.cpp ×  │        [⧉]  │ │Assistant  ⌄›│ │
│ │             │ │──────────────────────────│ │             │ │  canvas #343649
│ │  (panel     │ │                          │ │  (panel     │ │  shows through
│ │   island    │ │   (editor island         │ │   island    │ │  4px gaps
│ │   #1e1f29)  │ │    #282a36 — brightest)  │ │   #1e1f29)  │ │
│ ╰─────────────╯ ╰──────────────────────────╯ ╰─────────────╯ │
├──────────────────────────────────────────────────────────────┤
│ src/app/Foo.cpp ⎇ master  49:35  Spaces: 4  UTF-8  LF  C++  │  status bar (24px, canvas)
└──────────────────────────────────────────────────────────────┘
```

Geometry (declared **compact density** — do not mix in the 10px "standard" values):

| Property | Value | Where |
|---|---|---|
| Island corner radius | **8px** | every island corner (QSS `border-radius`) |
| Gap between islands | **4px** | `QMainWindow::separator` + `setContentsMargins(4,4,4,4)` |
| Tab-strip corner offset | **8px** | first tab / tab-bar inset off the rounded corner |
| Island header row | **28px** | dock title bars, dock switcher tabs |

Rules:
- The canvas (`#343649`) is **lighter** than the editor (`#282a36`) — JetBrains' dark-theme
  Islands rule, with a ≥1.20:1 contrast ratio between editor surface and canvas. Panels
  (`#1e1f29`) are darker than both, so the editor reads as the brightest plane. Never invert
  this order.
- Rounded corners require gaps. **Never ship a rounded corner against a touching neighbor.**
- Islands are built with wrapper widgets that have `Qt::WA_StyledBackground` set and an
  object-name QSS rule (`#dockIsland`, `#welcomePage`). Inner views (trees, lists) are made
  `background: transparent` so the corners survive.
- Top bar, menu popups, and status bar are *chrome*, not islands — full-width, borderless,
  canvas-colored.
- A **new bottom panel** (terminal, problems…) is a panel island in the bottom dock area:
  same radius/gap/header rules. If the count of distinct tool windows ever exceeds ~5,
  revisit the (researched and rejected) left tool-window stripe; below that, panel toggles
  stay in the top bar (the Fleet pattern).

---

## 3. Color system

### 3.1 The three planes + chrome

| Hex | Name | Used for |
|---|---|---|
| `#343649` | **canvas** | window background, top bar, status bar, island gaps, splitters |
| `#282a36` | **editor surface** | editor island, find bar, welcome page, active tab |
| `#1e1f29` | **panel surface** | dock islands, tab strip, dock headers, tree/list hosts |
| `#21222c` | **popup chrome** | menus, tooltips, command palette, combo popups |

### 3.2 The support ladder

| Hex | Name | Used for |
|---|---|---|
| `#1a1b23` | recessed surface | input fields, code blocks, settings sidebar pane, chips |
| `#191a21` | deep border | hairlines *inside* panels (find-bar bottom, palette input bottom, sidebar edge) |
| `#2b2d3a` | quiet hover / input border | hover tint on **dark panels**; resting border of recessed inputs |
| `#2f3142` | section hairline / editor hover | all section rules & footer hairlines; hover on **editor-surface** elements; caret-row (`AlternateBase`) |
| `#424559` | canvas hover | hover on **canvas/bright** surfaces (toolbar, status bar, menus' bar items) |
| `#4c5066` | canvas pressed | pressed state paired with `#424559` |
| `#44475a` | selection | text selection, selected list/tree items, menu item selection, scrollbar handles |
| `#3a3c50` | raised button | neutral `QPushButton` resting fill (border `#44475a`) |

**Hover/pressed pairing rule:** the hover tint matches the plane —
dark panels use `#2b2d3a` (or `#2f3142` on editor surface), canvas/bright chrome uses
`#424559`/`#4c5066`. Using the canvas pair on a dark panel makes the row glow; using the
panel tint on canvas makes it invisible.

### 3.3 Text tiers

| Hex | Tier | Used for |
|---|---|---|
| `#f8f8f2` | primary | editor text, active tab, selected items, emphasized titles |
| `#e8e8e2` | chrome text | default UI text (menus, buttons, message bodies) |
| `#b4b4b4` | hint | explanatory text: captions, notes, empty-state bodies, empty-list placeholders; counts, summaries and plugin meta lines |
| `#9a9db2` | secondary | dock titles, inactive tabs, status items with the path label, role captions, icon idle tint |
| `#6272a4` | comment | code comments and decoration (empty-state icons, pressed scrollbars, busy dots); **never** for text to read |
| `#545771` | faint | shortcut hints |
| `#5a5d72` | disabled | disabled text everywhere |

Pick the *lowest* tier that stays legible: chrome should whisper, content should speak.

**Hint rule:** every text that explains something uses the hint gray, set once in the "Hint
text" rule of `dark.qss`; a new hint label adds its object name there. It is neutral on purpose:
a blue one reads as a link, and `#8be9fd` is for real links only. Hint text needs a WCAG
contrast of at least 4.5:1 on its background:

| Background | `#b4b4b4` |
|---|---|
| dialog / canvas `#343649` | 5.72:1 |
| panel `#1e1f29` | 7.89:1 |
| editor surface `#282a36` | 6.87:1 |
| recessed list `#1a1b23` | 8.27:1 |
| plugin row, hovered `#424559` | 4.55:1 |

### 3.4 Accent — strict budget

`#bd93f9` (Dracula purple) may appear **only** as:

1. Active-tab underline (2px) — editor tabs and dock switcher tabs.
2. Focus borders on inputs (`:focus` border-color).
3. Checked states: toggle fill `rgba(189,147,249, 0.12–0.20)` + accent border or lit
   `QIcon::On` glyph; checkbox/radio checked fill; settings sidebar selection
   `rgba(189,147,249, 0.20)`.
4. Primary buttons (`:default` / `#accentButton`): accent fill, `#21222c` text,
   hover `#caa6fb`, pressed `#a97df5`, disabled `#4a3d66`/`#8a8da2`.
5. The assistant's name in transcript role captions.

Anything else is over budget. Toggles use **fill + lit glyph**, never an underline
(underline = tab metaphor, fill = toggle metaphor).

### 3.5 Semantic colors

| Hex | Meaning | Used for |
|---|---|---|
| `#ff5555` | danger | invalid-regex border, "no results" count, tint of removed diff rows, errors in the code (`EditorTheme::kError`) |
| `#ffb86c` | warning / current match | encoding warning pill; **find current match** (`EditorTheme::kCurrentMatch`, rendered as `rgba(255,184,108,0.35)` → flattened `#735c49` on the editor; deliberately outside the accent budget); warnings in the code (`EditorTheme::kWarning`) |
| `#8be9fd` | link | link-styled actions (underline on hover *only*), recent-file rows, `QPalette::Link` |
| green (Dracula `#50fa7b` family) | VCS added | git-status coloring in the tree, tint of added diff rows |
| orange (`#ffb86c` family) | VCS modified | git-status coloring in the tree |

### 3.6 QPalette roles (custom painting reads these — keep in sync)

`Window`=canvas · `Base`=editor surface · `AlternateBase`=`#2f3142` (caret row) ·
`Text`=`#f8f8f2` · `WindowText`/`ButtonText`=`#e8e8e2` · `Button`=`#21222c` ·
`Highlight`=`#44475a` · `PlaceholderText`=`#6272a4` · `Link`=`#8be9fd` ·
`Accent`=`#bd93f9` (Qt ≥ 6.6; fall back to `Link`-style retrieval where needed) ·
`Dark`=`#191a21` · `Shadow`=`#121318` · Disabled `Text/WindowText/ButtonText`=`#5a5d72`.

The syntax highlighter chooses its scheme from `QPalette::Base` lightness (< 128 → dark);
the gutter paints with `QPalette::Base` background, `PlaceholderText` numbers, and
`WindowText` for the current line. Dracula token colors live in `SyntaxHighlighter.cpp`'s
dark branch — until real theme loading lands, that file plus `EditorTheme` are the only
sanctioned C++ color literals.

---

## 4. Where colors live (the theming architecture)

1. `src/main.cpp` — applies Fusion style, the dark `QPalette`, and loads `dark.qss`,
   **before `MainWindow` is constructed**. Theme bootstrap only; never style there.
2. `resources/theme/dark.qss` — the central stylesheet. All chrome styling. Organized by
   surface with section comments; new rules go in the matching section.
3. `EditorTheme` namespace (`SyntaxHighlighter.h`) — constants for `QTextCharFormat` /
   `ExtraSelection` work that neither QSS nor a palette role can express. Add here only
   as a last resort, with a comment saying *why* QSS can't reach it.

**The rule: no color literals in widget C++.** Custom painting uses palette roles; widget
styling uses object-name QSS selectors. SVG icon files may (must) contain literal colors.
This is enforced because VSCode-theme loading will eventually swap the palette + QSS — any
hardcoded color becomes a theme bug that day.

**Object-name convention:** every styled custom widget gets a lowerCamelCase object name
scoped by surface — `toolbarProjectButton`, `dockTitleLabel`, `assistantMessageRole`,
`settingsSectionTitle`, `welcomeActionShortcut`, `findToggle`, `statusEolButton`,
`pluginRowMeta`, `emptyListHint`. State variations use **dynamic properties** styled via
attribute selectors (`[invalid="true"]`, `[noResults="true"]`, `[warning="true"]`,
`[accent="true"]`, `[roundedTop="true"]`, `[searchActive="true"]`) — and the C++ that flips
a property must `unpolish()/polish()` **only when the value actually changes** (§13).

---

## 5. Spacing, sizing & alignment

Spacing scale: **2 / 4 / 8 / 12 / 16 px**. 2px = intra-cluster (icon pairs, toggle runs),
4px = related elements & island gaps, 8px = standard padding & insets, 12px = content side
padding, 16px = between content groups (e.g. transcript messages). No bevels, no gradients;
borders are 1px; elevation, when truly needed, is a `QGraphicsDropShadowEffect`
(blur 12, y-offset 2, `QPalette::Shadow` @ alpha 90 — the find bar is the only current user).

Control metrics:

| Control | Height | Notes |
|---|---|---|
| Top bar | 38px | 16px icons, 6px padding → 28×28 hit targets, `spacing: 4px` |
| Island header row | 28px | dock title bars & switcher tabs, 12px/500 text |
| Find-bar controls | 24px | fields, ghost buttons, nav buttons — one shared height |
| Inputs (forms) | ~28px | `padding: 5px 8px`, radius 5px |
| Status bar | 24px | 12px text, 12px icons |
| Tree rows | ~21px | `padding: 2px 2px`, indentation 14px |
| Checkbox/radio indicator | 16px | radius 4px / 8px |

Radius scale: 3px (micro: tab close), 4px (small: menu items, pills, toggles), 5px (controls:
buttons, inputs, settings rows), 6px (containers: menus, code blocks, project button,
welcome actions, assistant input), 8px (islands, command palette), 12px (chips only).

Alignment rules (these caused real review failures — they are checked, not aspirational):
- **One left text edge per page.** All text on a surface starts on a single x (the welcome
  page aligns title/subtitle/sections/rows on one 12px edge; the 34px title gets 4px padding
  because its glyphs carry ~8px optical inset). Account for button-internal padding.
- **Form fields share one column edge** across *all* sections of a page — one `QFormLayout`
  per page with section-header rows spanning both columns. Comment labels align under the
  **control** column, not the label column.
- Stacked related fields (find/replace) must be **pixel-identical in width** — grid layouts
  with the fields in one column, trailing clusters in fixed-width columns.
- Counters/labels attach to the element they describe (inside the field if possible), never
  floating in layout air.
- Icon clusters that act as one unit (prev/next) get 0px internal spacing; 8px to neighbors.

---

## 6. Typography

System UI font (user-configurable editor font is separate; never style the editor font in
chrome). Scale — use these sizes only:

| Size / weight | Role |
|---|---|
| 34px / 600 | Welcome hero title (one per app) |
| 17px / 600 | Dialog page titles (`#pageTitle`) |
| 14px / 400 | Prominent body (welcome actions, palette input); markdown headings cap at 14px/600 |
| 13px / 600 | Section titles (`#settingsSectionTitle`), names (plugin rows, empty-state titles), project button |
| 13px / 400 | Content body (transcript prose) |
| 12px / 600 | Role captions, file-group headers, welcome section labels |
| 12px / 500 | Dock titles & switcher tabs |
| 12px / 400 | Standard chrome: status bar, captions, counts, ghost buttons, hints |
| 11px / 400 | Subordinate-in-row controls (assistant plugin combo, shortcut hint in pill) |

Rules:
- **Sentence case everywhere** — menus, buttons, labels, dialogs ("Replace all", "Install
  plugin…", "Open folder…"). No Title Case, no ALL-CAPS micro-labels (Qt QSS has no
  `letter-spacing`, so caps can't be tracked out and read cramped).
- Weight 600 is the strongest emphasis in chrome; never bold whole paragraphs.
- Monospace appears only in editor-content contexts: the editor itself, code blocks, inline
  code. Never for UI labels or shortcut hints.
- Section headers in settings/forms are **titled separators**: 13px/600 `#e8e8e2` label +
  1px `#2f3142` rule filling the remaining row width.

---

## 7. Iconography

All icons are bundled monochrome SVGs in `resources/theme/icons/` (registered in
CMakeLists). Style contract:

- **16×16 viewBox, ~14×14 live area, 1.5px stroke** (2.25 stroke units pre-scale where the
  source grid demands it), rounded caps/joins, outline style. Filled shapes only for tiny
  glyphs that can't read as outlines (dot, radio-dot, check).
- Idle tint `#9a9db2`; semantic/file-type icons use one muted Dracula tint per type
  (C/C++ purple, CMake cyan, Markdown blue-gray, JSON/YAML muted yellow, Python muted green)
  — single tint per icon, shape must differ between types, so theme swaps stay clean.
- Checked/lit toolbar toggles use a dedicated `-on.svg` variant recolored `#bd93f9`
  (loaded as the `QIcon::On` state). Two-state toggles inside fields use `match-case.svg` /
  `match-case-on.svg` pairs, etc.
- Naming: `thing.svg`, `thing-on.svg`, `thing-dim.svg`, `thing-disabled.svg`. Folders have
  `folder.svg` / `folder-open.svg` (outline weight matching file icons — folders must not
  carry more ink than files).
- Sizes in use: 16px (toolbar, tabs, tree, find-bar buttons), 12px (status bar, chevrons,
  combo arrows), 20px (settings plugin rows), 32px (empty-state hero glyphs, rendered from
  the 16px source).
- Before adding an icon, check the inventory: arrow-up/down, branch, chat(+empty/on),
  check(+disabled), chevron-up/down/left/right (left/right +disabled), close(+dim), copy(+done), dot, file +
  file-cpp/cmake/md/json/py/code, files(+on), float-dim, folder(+open), gear, install,
  match-case(+on), menu, new-file, plugin, radio-dot(+disabled), regex(+on), save, search,
  send, split, whole-word(+on).
- New icons must sit next to `gear.svg` at 16px on `#343649` without reading lighter or
  heavier. When in doubt, screenshot a contact sheet.
- File-type icons come from one provider (`src/app/FileIconProvider`) feeding **both** the
  tree and the editor tabs — never duplicate the mapping.

---

## 8. Component canon

How each surface is built. New features reuse these patterns wholesale.

### 8.1 Top bar (the only top chrome row)
The QMenuBar is hidden; its menus live behind the hamburger. Left → right: hamburger ·
project button ("Name ⌄", 13px/600, menu = Open folder + recents) · *expanding spacer* ·
search pill (160px, recessed `#2b2d3a`, magnifier + "Search…" + right-aligned `Ctrl+P`
hint in `#545771` 11px, opens the palette in file mode; `>` switches to commands) · panel-toggle buttons (checkable, lit-glyph
pattern) · gear. New global actions: into the hamburger menus and/or command palette — the
toolbar gains a button only if it's a *frequent* action (JetBrains toolbar rule: Save/New/Open
explicitly do **not** qualify). Critical: window-level shortcut registration is maintained by
`MainWindow::registerWindowCommands()` — any menu rebuild must route through it or accelerators
die / actions leak (a real use-after-free lived here; see §12).

### 8.2 Tool windows (dock islands)
One 28px header per island — never two stacked header rows. Tabified docks (Explorer|Search):
the switcher *is* the header (top position, 12px/500 tabs, accent underline on active, hide
chevron overlaid at the row's right edge). Solo docks (Assistant): a `DockTitleBar` — title
left (12px/500 `#9a9db2`), quiet controls right (e.g. the plugin combo at 11px,
chevron-hidden), and a **hide chevron** (`chevron-left/right.svg` matching the dock's edge).
Tool windows are hidden, never "closed" — no ✕ in dock headers. Dock bodies are `#dockIsland`
wrappers (rounded bottom); inner views transparent. Default sizes: left panel 260px (min 200),
right panel 340px (min 280) — a new dock declares both. The `roundedTop` dynamic property
moves the rounded top to the title bar when no switcher sits above it.

### 8.3 Editor island
Tab strip forms the rounded top (`QTabWidget` styled, tab bar `setDrawBase(false)`, 8px
corner offset). Tabs: 16px file-type icon + name, `padding: 7px 16px 5px`, active = editor-
surface fill + `#f8f8f2` + 2px accent underline; the close button is a custom per-tab widget
that doubles as the **modified indicator** (dot when dirty, dim ✕ on the active tab, nothing
on clean unselected tabs, full ✕ on hover) — never a text suffix. Top-right corner widget:
split-editor button.

**Tab strip rule** (`EditorTabBar`, `MainWindow::configureGroup()`, `tests/tst_tabbar.cpp`):
- **Whole names** up to a 200px tab (`kMaxTabWidth`); `app.cpp` never becomes `ap…`.
- **Longer names elide in the middle**, so start and ending, extension included, stay
  visible.
- **Tabs never shrink to fit** (minimum size = size hint, no expanding): when they do not
  fit, the strip scrolls instead.
- **The current tab is always in view** — after selecting it, opening or re-selecting a file,
  reopening a closed tab and restoring the session.
- **Scroll arrows**: two 24px buttons at the strip's right end, 12px `chevron-left/right.svg`
  in `#9a9db2` on an opaque `#1e1f29` (tabs scroll below them); hover `#2f3142`, pressed
  `#4c5066`; at the strip's end the arrow is disabled and shows the `-disabled` glyph
  `#5a5d72`.
- **Tooltip** = full path (native separators); an untitled tab shows its name.

Editor: 8px right document margin; caret-row highlight from
`AlternateBase`; selection color swaps to the match-orange only while `searchActive` is set.
Line numbers use the code font at the current zoom, in the same size, on the baseline of the
first row of their line. The gutter fits the largest number with 6px on each side.
Problems from a language server: a wavy underline, plus a 3px bar at the left edge of the
gutter in the line where they start, in the color of the worst one (error `#ff5555`, warning
`#ffb86c`, information `QPalette::Link`, hint `PlaceholderText`). The gutter does not get wider.
The text is in the tooltip and, for the keyboard, in the status bar (F2). With Ctrl held, a hand
cursor shows that a click goes to the definition.

### 8.4 Find bar
An overlay **inside the editor island, below the tab bar** (editor-surface background, 1px
`#191a21` bottom hairline, drop shadow). Grid layout: fields in one stretch column
(pixel-equal widths), trailing fixed clusters. Inside the find field, trailing: the
`1/130` counter (12px `#b4b4b4`; `#ff5555` + `[noResults]` when empty) then the
Aa / word / .* icon toggles (checkable trailing `QAction`s with `-on` icon states). Prev/next
= one 0-spacing unit; ✕ at the 8px margin. Replace / Replace all are **ghost buttons**
(transparent until hover). Invalid regex = `[invalid="true"]` red border, never a dialog.
The bar **never covers text**: while it is open, the editor below it gets a top viewport
margin of the bar's height (with or without the Replace row), and the line numbers move
down with the text. Scrolled text keeps its place on screen; at the top of the file it moves
down, so line 1 stays readable. The margin follows the bar's editor on tab and group changes
and is 0 in every other editor and in all editors once the bar closes.

### 8.5 Status bar
Live widgets, not dead text. Left: project-relative path (`#9a9db2`, elide-middle). Right:
branch (12px icon + name) · cursor `49:35 (7 selected)` · indent (`Spaces: 4` / `Tabs`) ·
encoding · EOL · language combo.
Every item gets the same hover pill (`#424559`, radius 4px) — uniform affordance: if one item
in a region is clickable, all its neighbors must look clickable too. Combos in the status bar
hide their chevron and use `AdjustToContents`. **File-specific items hide (not disable) when
no editor is open.** Warning state = `#ffb86c` pill with dark text. New status info follows
this exact widget pattern, right side, 12px.

### 8.6 Inputs & buttons
Recessed fields: `#1a1b23` fill, 1px `#2b2d3a` border, radius 5px, hover border `#44475a`,
focus border accent, disabled `#5a5d72` on `#1e1f29`. Neutral buttons: raised `#3a3c50` /
border `#44475a`. Primary action: accent button (one per dialog, the `:default`). Ghost
buttons (transparent, chrome on hover) for in-surface actions like Replace. Checkbox/radio:
16px recessed wells filling accent when checked, bundled glyph SVGs, 8px label spacing.
Link-styled `QPushButton`s: `#8be9fd`, underline on hover only.

### 8.7 Scrollbars
Chrome scrollbars: slim arrowless rounded handles (`#44475a`, hover `#565970`, pressed
`#6272a4`, transparent track, 12px lane). The **editor** uses `OverlayScrollBar`: paints only
a palette-derived pill — invisible idle, 150ms fade-in on scroll/hover, fades after 1s, 6px
resting → 10px hover, 10px lane, **zero timers firing when idle**. Any new heavy-scroll
surface (e.g. a future terminal) should reuse `OverlayScrollBar`.

### 8.8 Trees & lists
Transparent over their island wrapper. Rows: hover `#2b2d3a`, selected `#44475a` +
`#f8f8f2`, inactive-selected `#2f3142`. Chevron branch indicators (no ± boxes), 14px indent,
elide-middle + full-path tooltips. File rows always carry their type icon; git status tints
the file name (modified = orange family, added = green family).

### 8.9 Assistant panel (the template for any future chat/feed surface)
Transcript = per-message widgets in a `QScrollArea` (never one flat text dump): 12px/600 role
caption (assistant name in accent), 4px gap, 13px body with markdown (inline code on
`EditorTheme::kRecessedSurface`), 16px between messages, 12px side padding. Fenced code →
`#assistantCodeBlock` frames: `#1a1b23`, 1px `#2f3142`, radius 6px, 8px padding, NoWrap +
h-scroll (never reflow code), hover-revealed Copy button, syntax highlighting via the
existing `SyntaxHighlighter` keyed on the fence tag. One label per markdown block, 8px between
blocks. Streaming appends incrementally (only the last block re-renders, at most every 50 ms);
autoscroll only when already pinned at bottom; 200-message cap;
busy state = animated `·/··/···` in the pending message. Input: auto-growing `QPlainTextEdit`
(1→6 lines), Enter sends / Shift+Enter newline, bottom-aligned icon send button (accent).
Why a prompt was not sent stands above the input (`#assistantNotice`, 12px `#ffb86c`, gone
with the next edit), never in a dialog.
Test hook: `AIDITOR_FAKE_TRANSCRIPT=1` (canned conversation + populated status strip) /
`=2` (empty state).

**Status strip**: a 22px transparent row (`#assistantStatusBar`) between the transcript and
the input, 4px above it, sharing the input's horizontal edges. Left: the model picker
(`#assistantModelBox`, the `#assistantPluginBox` pattern — 11px, transparent, hover pill,
resting chevron hidden). Right: compact context and cost readouts (`#assistantContextLabel`
"45.2k / 1M", `#assistantCostLabel` "$0.13" — 11px `#b4b4b4`, padding 1px 6px; exact numbers
live in the tooltips). At ≥ 80% of the context window the context label flips a
`[warning="true"]` dynamic property → `#ffb86c` (repolish only on flip, §13). The whole
strip stays hidden until the plugin's first `assistant.status` notification (§10 — no dead
chrome) and hides again when no plugin runs. The title bar carries a 16px `plus.svg`
"New conversation" button (`#assistantNewButton`, `#dockHideButton` hover) left of the
plugin combo.

### 8.10 Welcome page
The editor island's empty state (same rounded plane, `WA_StyledBackground`). One left text
edge (§5), block optically centered at ~44% height, Start actions as flat rows with
right-aligned faint shortcut hints, Recent sections always present (muted "No recent files"
when empty — layout stability across states).

### 8.11 Settings dialog
IntelliJ-shaped: recessed sidebar pane (180px) with a search field that filters categories,
content pages with one `QFormLayout` + titled separators, footer hairline + `OK (accent) /
Cancel / Apply`. Apply applies without closing. New settings pages follow this skeleton; new
groups use titled separators, never caps labels. Lists cap their height (~5 rows) and show a
centered `#emptyListHint` when empty; destructive/secondary buttons disable without a valid
selection. A page that edits a list of things ("AI actions") puts the list left and a scrolling
form right. Its form is one grid: label, value, and where the value comes from (hint text, or a
cyan "Reset" link if it was changed). Problems stand in red below their field.

"AI memory" has the same two parts under a row of mode selectors. Its buttons stay below the
scrolling details, so that they are always in view. Warnings about modes, servers and outside
text are `#ffb86c`. A choice that lets an assistant act without asking opens a dialog whose
default button is Cancel; for all projects its confirm button needs a ticked checkbox first.

### 8.12 Popups (menus, palette, tooltips)
Popup chrome `#21222c` with 1px `#44475a` border. Menus: radius 6px, 4px padding, item
radius 4px, selection `#44475a`, disabled `#5a5d72`, separators `#2f3142`. The editor's context
menu is the standard one; additions come below it after a separator, grouped in a submenu. Tooltips
share the popup chrome, `padding: 4px 8px`. The code tooltip adds 12px Markdown with code in
the editor font; problems come first, above a rule.

**Palette** (Go to file and commands, one popup): 560px wide, centered 60px below the window
top; `#21222c`, 1px `#3a3c50` border, radius 8px. A prominent 14px input on `#1a1b23` with an
accent bottom border on focus; the list below it is at most 360px high, roomy rows
(`padding: 7px 10px`, radius 5px, §9 hover and selection).

![Palette in file mode (left) and command mode (right)](docs/features/images/palette-modes.png)

- **Files** (Ctrl+P, empty input): a row is the file name in the normal foreground, then 10px
  later its folder in the hint gray `#b4b4b4` (`qproperty-hintColor`), elided from the start.
  Recent files come first; typing ranks name prefix → name → path → scattered letters, then
  recent, then shorter paths ([details](docs/features/command-palette.md#files)). `name:42`
  opens the file at line 42. At most 200 rows.
- **Commands** (Ctrl+Shift+P, input `>`): the command name, its shortcut right-aligned in the
  faint `#545771` (`#b4b4b4` on the selected row).
- A `>` at the start of the input is the switch: typing or deleting it changes the mode, and
  Ctrl+P / Ctrl+Shift+P do the same while the palette is open. The placeholder says so:
  "Go to file by name, add :line for a line, > for commands".

### 8.13 Suggested changes (diff panel)
A panel island in the bottom dock area, solo `DockTitleBar` with a 12px `#b4b4b4` summary
("4 changes in 3 files") and the hide chevron. Visible only while something is undecided; it
never takes the focus. Left: the file list (200px, §8.8 rows), hidden for a single file.
Right: path (13px/600, elide-middle) · `+4 −6 by plugin` (12px hint gray) · Reject (neutral) ·
Accept (accent). **Update** takes the place of Accept on a conflict. Notes go on one line
below, `[warning="true"]` → `#ffb86c`.

The diff sits in a code frame like §8.9 (`#1a1b23`, 1px `#2f3142`, radius 6px): editor font,
no wrap, `OverlayScrollBar`, two line-number columns and a sign column. Row tints are
`rgba(80,250,123,0.14)` for added and `rgba(255,85,85,0.16)` for removed, set in the QSS with
`qproperty-`. The `+` / `−` signs are required: color alone is not enough. Only visible rows
are painted.

### 8.14 References
A panel island in the bottom dock area, solo `DockTitleBar` with the searched name as title
("References to “area”"), a 12px `#b4b4b4` summary ("3 places in 2 files") and the hide
chevron. The tree is the one of the Search panel (`#searchResults`), with file icons. It opens
only when the user asks for it and then takes the focus, so that the arrow keys and Enter work.
Its View menu entry is disabled until there is something to show.

---

## 9. Interaction-state matrix

Every interactive element implements **all** of these; copy the values for its plane:

| State | Dark panels / editor surface | Canvas & bright chrome |
|---|---|---|
| Hover | `#2b2d3a` (editor surface: `#2f3142`) | `#424559` |
| Pressed | `#262834` / one step darker | `#4c5066` |
| Selected | `#44475a` + `#f8f8f2` text | same |
| Inactive-selected | `#2f3142` + `#e8e8e2` | — |
| Checked (toggle) | accent fill `rgba(189,147,249,0.12–0.20)` + lit glyph/accent border | same |
| Focus | accent border (inputs/buttons); never the dotted Fusion rect (`outline: 0` on views) | same |
| Disabled | text `#5a5d72`; recessed fields flatten to `#1e1f29` | same |

Hover feedback appears on the **container** (row, pill, button surface) — never by recoloring
descendant labels (Qt can't do ancestor-`:hover` descendant selectors anyway, §12).

---

## 10. Empty, loading & error states

- **Empty state pattern** (JetBrains): centered block — 32px muted icon (`#6272a4`) · title
  13px/600 `#9a9db2` · one body line 12px `#b4b4b4` · **exactly one** action (link-styled or
  a chip). Say things once: never repeat the message in a placeholder, a title, *and* a combo.
- **Hide what has no action**: if a panel's controls can't do anything in the empty state
  (assistant input with no plugin), hide them — don't show disabled husks.
- **Empty lists** get a centered `#b4b4b4` placeholder ("No additional paths").
- **Loading/streaming**: animated `·/··/···` in `PlaceholderText` color, or a quiet progress
  affordance in the header — never a modal, never a frozen blank.
- **Inline errors**: dynamic-property styling on the offending control (`[invalid]` red
  border, `[warning]` orange pill). Dialogs only for decisions, not for validation.

---

## 11. UX writing

Sentence case (§6). Short. Verbs for actions ("Install plugin…", "Open folder…"; trailing
ellipsis iff a dialog follows). No exclamation marks, no "please". Empty-state bodies state
the situation + the way out in one line. Shortcut hints render in the faint tier next to the
action they trigger, in Qt's native shortcut format ("Ctrl+Shift+P"). Cursor position format
is `line:col`, selections as `49:35 (7 selected)`.

---

## 12. Qt pitfalls (paid for in bugs — read before building UI)

1. **Ancestor pseudo-state descendant selectors don't work**: `QPushButton:hover QLabel {…}`
   renders the label permanently styled. Style the container's surface instead.
2. **`WA_StyledBackground` is required** for QSS backgrounds/radius on plain `QWidget`
   containers (islands, bars). Without it the rule silently doesn't paint.
3. **QSS has no `letter-spacing`** — hence the sentence-case rule for micro-labels.
4. **`QMenu::clear()` deletes menu-owned actions.** Anything caching `QAction*` across a
   rebuild must hold `QPointer<QAction>` and re-snapshot; window-level shortcut registration
   must be rebuilt via `registerWindowCommands()`. Never rebuild a menu synchronously from
   one of its own actions' `triggered` handlers — queue it.
5. **`resizeDocks()` before the window is realized gets undone** by state restore — defer via
   `showEvent` + 0-timer. A hidden `QStackedWidget` page inflates the central minimum size
   (`QSizePolicy::Ignored` on parked pages).
6. **`QMainWindow`'s internal dock tab bars are deleted/recreated** at will — overlays on
   them need event filters *with destroyed-guards*.
7. **QTabWidget can't host a widget between tab bar and pane** — the find bar is an overlay
   positioned there manually (re-anchored on resize via event filter).
8. **Trailing `QLineEdit` actions** are the way to put toggles inside a field; their spacing
   isn't QSS-controllable — pad the field and inset the SVG live area instead.
9. **The editor's selection color is opaque** over ExtraSelections — the current-match tint
   works by swapping `selection-background-color` via the `[searchActive]` property.
10. **Offscreen screenshots default to 800×600**, clamping the window. Use
    `QT_QPA_PLATFORM=offscreen:configfile=/tmp/offscreen.json` with
    `{"screens":[{"width":1280,"height":820}]}`.
11. **`QToolTip` with radius** paints corner artifacts on non-translucent windows — tooltips
    stay square.
12. `QStatusBar QComboBox` needs `drop-down/down-arrow` zeroed + `AdjustToContents`, or the
    chevron floats detached from short text.

---

## 13. Performance constraints on UI work

Goal #1 is speed; the auditor's benchmark is a 200k-line file with imperceptible typing
latency (~1–2ms/keystroke today — keep it there).

- Nothing new on the keystroke path: no full-document scans (`toPlainText()` is a full copy —
  use `EditorWidget::plainTextSnapshot()`), no undebounced `contentsChanged` work, no
  retained live `QTextCursor`s on the editor document.
- Search highlighting is **viewport-only** by design; the full match count is debounced
  (200ms). Keep both invariants.
- No allocations or string building in `paintEvent`s; no per-paint icon/regex construction
  (cache icons — `FileIconProvider` pattern; compile regexes once).
- Idle means **timer-silent**: animations must deregister when finished (`OverlayScrollBar`
  is the reference implementation).
- `unpolish()/polish()` (style re-resolution) only when a dynamic property actually flips.
- Decorative effects are budgeted: one drop shadow exists (find bar); don't multiply them.
- Anything touching `EditorWidget`, the highlighter, or scroll/paint paths gets a
  **performance-auditor** review before merge.

---

## 14. Process: shipping a new surface

1. **Design first**: write down which plane it sits on, its header pattern, its empty state,
   and its state matrix — by referencing sections of this document, not by inventing.
2. **Reuse the canon** (§8). If the new surface genuinely needs a new pattern, that pattern
   gets researched against current JetBrains references (the `modern-ui-researcher` agent
   exists for exactly this) and then *added to this document*.
3. Implement via the `ui-designer` agent rules: QSS + palette only, object names + dynamic
   properties, existing spacing/typography values.
4. **Verify by looking**: build, then screenshot
   (`QT_QPA_PLATFORM=offscreen:configfile=/tmp/offscreen.json ./cmake-build-debug/AIditor
   --screenshot /tmp/shot.png <files…>`) and inspect at pixel level — alignment, states,
   both empty and populated content. Check the welcome page and settings for collateral
   regressions.
5. Run the relevant report-only agents: `performance-auditor` (anything near the editor),
   `security-auditor` (anything near plugins/host API), `bug-hunter` after a feature series.
6. Update this document when a decision is made or reversed. Stale design docs are worse
   than none.

## 15. Known debt (accepted, tracked — don't redesign around it)

- Code-block header row (language tag + Copy/Insert) in the assistant — currently hover-Copy
  only; 4px gap wanted between code-block content and its h-scrollbar.
- Plugins-page enable checkbox could read richer (switch-style); assistant empty-state block
  sits at ~48% vs the 44% welcome rule.
- True floating overlay scrollbars (no reserved lane) — `OverlayScrollBar` currently keeps a
  slim 10px lane.
- Inter as the chrome font (Fleet's face) — bundling/licensing unresearched.
- Light theme exists only as the highlighter's light branch; the full QSS is dark-only until
  theme loading lands.

## 16. Reference set

JetBrains sources this system was validated against (re-research before *changing* the bar,
not for routine feature work): IntelliJ New UI documentation · the Islands theme
(default since 2025.3; SDK "Supporting Islands Theme" page has the geometry/contrast numbers)
· Fleet's Islands UI · IntelliJ Platform UI Guidelines (toolbar, icons, layout, search field,
tool window, empty state, settings) · JetBrains AI Assistant chat (the assistant-panel bar).
