# AI actions

An action is one thing to ask the assistant for, such as "Explain" or "Fix". It is
plain data: a template for the instruction, what it needs, the form of the answer and
its rights. The classes in `src/ai/` load, change and render actions and build the package
for a plugin. They have no user interface, start no plugin and need only Qt Core. The user
interface is in `src/ui/`.

The [design](../design/ai-actions-and-memory.md#2-a-actions) defines all fields, limits
and rules.

| Class | Task |
|---|---|
| `Action` | One action. Reads it from JSON and lists each problem with its field. |
| `TemplateStore` | The files with the user's changes |
| `ActionRegistry` | All actions as they apply in a project; change, reset, export, import |
| `TemplateRenderer` | Replaces the placeholders, for a run and for the preview |
| `ContextBuilder` | Chooses what is sent about the open file, within the budget of the action |
| `PackageBuilder` | Builds the request `assistant.run` from an action, the editor and the notes |
| `ActionCommands` | The entries in the context menu and the command palette |
| `ActionsPage` | The settings page |
| `ActionImportDialog` | Shows the actions of a foreign file, to choose from |

## Menu and command palette

- The context menu of the editor has the submenu "Assistant", and the command palette has
  entries such as "Assistant: Explain". Both are made from the registry each time they open.
  No entry is written in the code.
- `menus` decides where an action appears and `order` at which place. An action whose `needs`
  are not met is gray in the menu and left out of the palette.
- The entries exist only while a plugin with the capability `assistant` runs. The files are
  read when the first one starts, on another thread, and again after the settings were open
  or another folder was opened.
- An entry puts the finished instruction into the input of the assistant panel. The user can
  change it and sends it. Undo brings a draft back. An action with a required input asks for
  it first.
- It is sent with the context and the rights of the action, also if the user has changed the
  text. After the input was emptied, the next prompt is the free prompt, the action `chat`.
- What cannot be sent is explained by a line above the input, and the text stays. Only a file
  that may contain secrets opens a question.

## Refactor with AI

The built-in action `refactor` is the first one that goes the whole way within a budget.

1. The user selects code, takes "Refactor with AI" from the context menu or the command
   palette, and presses Enter in the assistant panel.
2. `ContextBuilder` chooses the context on worker threads. Stop ends this step too; then
   nothing was sent.
3. `PackageBuilder` adds the notes that the [memory mode](ai-memory.md#modes) allows, and the
   plugin of the user runs in its own process. The editor stays usable.
4. The answer comes as [suggested changes](suggested-changes.md). Accept changes the editor,
   Reject changes nothing.

Stop, an error or the end of the plugin process is shown in the conversation and takes back
what this run has suggested. The action may read notes, but not suggest new ones.

## Settings page

Settings → AI actions edits the actions for all projects or for the open one.

- Edits are saved with OK or Apply. Both refuse an action that is not valid and show it.
  New, duplicate, delete, reset and import are saved at once.
- Next to each field stands where its value comes from, or "Reset" if this layer changes it.
  "Reset action" resets one action, "Reset all…" all built-in ones.
- The preview shows the instruction with the open editor or with sample data, marks inserted
  values, and marks unknown placeholders in the template.
- If the default of a changed action is new, the page offers "Keep mine" and "Use the default".
- Export writes the selected action or all changed and custom ones. Import first shows every
  action of the file with its full template, its rights and any hidden characters. Nothing is
  chosen at the start.
- All files are read and written on another thread.

## Not built yet

- Only actions with `surroundings` in their `context` get it from `ContextBuilder`, so far
  `refactor`. The others attach the open file as listed under [Package](#package). Sending
  less there is a cut that needs the
  [comparison of the design](../design/ai-threat-model-budget-guardrails.md#34-procedure-for-a-cut) first.
  The [offline eval](ai-eval.md) shows which information a budget loses.
- The settings page does not show `contextTokens`. It can be set in the file or by an import.
- The right `edit: selection` is only enforced for the file, not for the selected lines.
- The panel does not show what is attached, and nothing can be removed from it.
- Every package is complete. Unchanged files are sent again in each turn.
- The assistant panel does not offer the actions with `/`. The page leaves `dock` in `menus`
  as it is.
- A comparison of an old and a new default, and a view of everything that is sent.

## Layers

| Layer | File |
|---|---|
| Built-in | `resources/ai/actions.json`, part of the program: `chat`, `explain`, `fix`, `refactor`, `tests`, `document` |
| Global | `~/.config/AIditor/actions.json` |
| Project | `~/.config/AIditor/projects/<key>/actions.json`; the key is made from the path of the project |

- A layer replaces single fields of the one below. The project wins.
- Both files lie in the settings folder of the app, never in the project. A cloned
  repository cannot bring actions.
- An invalid action cannot be used, the others still can. A damaged file, or one from a
  newer version, is ignored as a whole and never overwritten; `warnings()` names it.
- A reset removes one field, one action or all changes to built-in actions from a layer.
  Then the layer below applies again. Custom actions are only deleted one by one.
- A change to a built-in action stores the revision it is based on. `isDefaultNewer()` tells
  when a later version of AIditor has another default. The change stays until the user resets it.

## Placeholders and preview

| Placeholder | Becomes |
|---|---|
| `{{selection}}` | `the selected text (context ctx-2)`, or the open file if nothing is selected |
| `{{file}}` | The path in the project, in quotes. Only the name for a file elsewhere. |
| `{{language}}` | The language, such as `C++` |
| `{{input}}` | What the user typed |

- File content is never inserted, only a reference to it.
- `\{{` writes a literal `{{`. Inserted text is not searched for placeholders.
- An action with an unknown placeholder cannot be saved. The preview shows it unchanged
  and reports its position.
- `preview()` uses the same code as a real run. It takes sample data if there is no
  editor, or if the editor lacks what the action needs, and says so.

## Package

`PackageBuilder` makes one request for any plugin with an `assistant` object, see
[assistant.run](plugins.md#assistantrun). Nothing in it depends on a vendor.

- **Instruction:** a fixed system text and the task. The system text says that only the task
  is an instruction, and whether the assistant can change files.
- **Context:** `file` or `surroundings`, then `selection`, with unsaved changes. Each text is
  in an `<aiditor-context>` frame that its content cannot close or fake.
- **Memory:** notes in an `<aiditor-memory>` frame. They are data: no note is ever in the
  system text or the task, and none changes the tools.
- **Tools:** only what the action, the confirmed rights and the manifest all allow. The host
  refuses every other call, whatever the plugin or the model says.

| Right | Tools |
|---|---|
| `read: project` | `read_file`, `list_files` |
| `edit` other than `none` | `propose_edit`. With `selection` or `file` only for the open file. |
| `memory: propose` | `memory_add`, `memory_update`, `memory_archive`, if the memory is on |

| Part | Limit | Above it |
|---|---|---|
| Typed text | 16 KiB | Not sent, with a message |
| Selection | 64 KiB | Not sent, with a message |
| File | 64 KiB | `surroundings` instead, marked `reduced` |
| Surroundings | 50 lines on each side, 16 KiB | Cut at line ends |

The panel asks before it sends a file that may contain secrets, such as `.env`. A file
outside the project is named without its folder.

## Context within a budget

`ContextBuilder` chooses what a run sends about the open file. It follows fixed rules, asks no
model, and gives the same result for the same input. `PackageInput::builtContext` takes the
result over into the package.

```cpp
builder->request(input, languageId, client, [](const ContextBuilder::Result &result) {
    // result->items for the package, or result.error() for the user
});
```

**Budget.** `contextTokens` in the action, 200 to 100,000. The default is 4000; `fix` has 6000
and `tests` 8000. These are start values, not measured. Tokens are estimated as bytes of
UTF-8 divided by 4, with the frames and escaped characters. The sum of all items is never above
the budget. Instruction, memory and tools do not count.

**Parts,** the most important first:

| # | Part | Content | Order inside |
|---|---|---|---|
| 1 | `selection` | The selected text. Never cut: if it is too large, nothing is sent. | – |
| 2 | `diagnostics` | Errors and warnings of the file, at most 20 | Errors first, then the nearest |
| 3 | `surroundings` | The function or class around the selection or cursor | Evenly on both sides |
| 4 | `signatures` | Functions and classes whose code is not in part 3, at most 100 | Nearest first |
| 5 | `references` | Uses of the name at the start of the selection, at most 30. In other files of the project only path and line. | Open file first, nearest first |
| 6 | `surroundings` | 50 more lines on each side. All lines if the action lists `file` and nothing is selected. | Evenly on both sides |

**What is left out first:** the parts from the last to the first, and inside a part the entries
farthest away. Nothing of a part is sent once a more important one had to be cut, even if it
would fit. `reduced` says that something is missing.

- Parts 2 to 6 need `surroundings` or `file` in the `context` of the action. With `selection`
  alone, only the selection is sent.
- Code is sent as hunks like in a diff, under a header such as `@@ -12,8 +12,8 @@ int f()`.
  The lines have no `+`, `-` or space in front, so that edits match the file. Lines that
  the selection shows in full are not repeated. The kind is `file` if all lines are there.
- The system text then explains the headers and asks for edits instead of whole files.
- The selection and the code keep the ids that the task refers to. The lists come behind them.
- If a single line is too long for the budget, only the part around the cursor is sent.

**Missing sources.** Without a language server, parts 2 and 5 are missing. Without a grammar,
parts 3 and 4 are missing and the lines grow around the selection. A server gets 2 seconds to answer;
after that only the problems it has already reported are used.

**Local checks** come before anything else, so no plugin is involved. A run is refused if

- the editor lacks what the action `needs`, or the selection has only spaces,
- the selection is over the budget,
- the file has more than 2 Mi characters,
- the file lies outside of the open project, also through a link. Without a project or for an
  unsaved document there is nothing to check.

The free prompt is sent without the file if one of the last two applies and nothing is selected.

**Threads.** Nothing happens while the user types; only `request()` starts work. Checks, parsing and
the choice run on worker threads. It does not read the memory of the assistant.

## Export and import

`exportActions()` writes complete actions, so the file does not depend on other settings.
It contains no path.

An import has two steps, so that the user can see everything before it is saved:

1. `readImport()` refuses files over 1 MiB, with more than 200 actions or in another
   format. It returns all actions with their problems and saves nothing.
2. `importActions()` saves the chosen actions, all or none. If an id is already known,
   also as a built-in action, it is skipped unless the choice is to replace it or to
   import it as a copy.

`tst_actions`, `tst_contextbuilder` and `tst_aipackage` test these classes, `tst_actionsui` the user interface and
`tst_refactorflow` the way from the selection to the accepted change, see [testing](../testing.md).
