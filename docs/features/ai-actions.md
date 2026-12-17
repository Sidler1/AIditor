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

- It edits title, description, template, `needs`, input, menus, position and whether the action is
  shown. `context`, `contextTokens`, `output` and `rights` can only be set in the file or by an
  import. A new action can only answer: no edits, no project tools, no notes. To get an action with
  more rights, duplicate one that has them.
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

- A token budget for the other built-in actions. They attach the open file as listed under
  [Package](#package), and their `contextTokens` has no effect. Sending less there is a cut that
  needs the [comparison of the design](../design/ai-threat-model-budget-guardrails.md#34-procedure-for-a-cut)
  first. The [offline eval](ai-eval.md) shows which information a budget loses.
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

## Writing a second transport

A new AI vendor needs a new plugin and no change in `src/`. The smallest example is
`tests/fixtures/plaintransport`, the complete one is `plugins/codeclaude`.

1. Write a `plugin.json`:

   ```json
   {
     "id": "example",
     "name": "Example",
     "version": "1.0.0",
     "command": ["python3", "main.py"],
     "capabilities": ["assistant"],
     "permissions": ["assistant.context", "assistant.edit", "assistant.memory"],
     "assistant": { "protocol": 1, "workspace": "none", "tools": true },
     "network": { "hosts": ["api.example.org"] }
   }
   ```

   `assistant.context` is required for a run, and the hosts must be named. `editor.read` and
   `editor.write` are refused. All fields: [plugin rights](plugin-permissions.md) and
   [assistant plugins](plugins.md#assistant-plugins).
2. Answer [`assistant.run`](plugins.md#assistantrun). Pass the texts on as they are; the plugin adds
   no instructions and no context of its own.
3. Read stdin all the time. `assistant.cancel` can arrive while the plugin waits for the vendor or for
   the result of a tool call. `plaintransport` does not handle the second case.
4. Keep the conversation. Each package is complete, but has no earlier questions or answers.
   `conversation.id` stays the same until the user starts a new one, which
   `assistant.newSession` reports.
5. If the vendor has tools or a memory of its own, say so with `ownTools` and `ownMemory`, and report
   [outside content](plugins.md#assistanttoolcall).
6. Install it with "Install plugin…" in the Plugins menu, or set `AIDITOR_PLUGIN_PATH` to the folder
   around it.
7. Add it to `transports()` in `tests/tst_aipackage.cpp`, and its rights to the confirmed ones in
   `init()`. The same cases then run for it. In place of the vendor it must talk to
   `tests/fixtures/scripted_model.py`.

So far only these two have run, both with a stand-in for the model.

## Context within a budget

`ContextBuilder` chooses what a run sends about the open file. It follows fixed rules, asks no
model, and gives the same result for the same input. `PackageInput::builtContext` takes the
result over into the package.

**Used for** actions with `surroundings` in their `context`. Of the built-in ones that is only
`refactor`.

```cpp
builder->request(input, languageId, client, [](const ContextBuilder::Result &result) {
    // result->items for the package, or result.error() for the user
});
```

**Budget.** `contextTokens` in the action, 200 to 100,000. The default is 4000, which `refactor` has.
`fix` has 6000 and `tests` 8000 for later. These are start values, not measured. Tokens are estimated as bytes of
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
| 6 | `surroundings` | 50 more lines on each side. All lines if nothing is selected and the action lists `file` or uses `{{selection}}`, as `refactor` does. | Evenly on both sides |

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

If the action needs nothing and nothing is selected, the last two only leave out the file.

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

## Guardrails

**The editor works without AI.** An assistant runs only as a plugin that the user has enabled.

- Without a running assistant there are no entries in the menu and the palette, and the panel says "No
  assistant running". Actions and notes are read only once one starts or the settings are opened.
- `src/editor/` includes nothing from `src/ai/` or `src/plugins/`.
- Reading and writing actions and notes, choosing the context within a budget and comparing suggested
  changes run on worker threads.

**The editor stays fast.** `bench_editor` fails if the best of several runs in a document of 200,000
lines takes longer than this:

| Operation | Limit |
|---|---|
| Find next without a match | 200 ms |
| Find previous with many matches | 50 ms |
| Keystroke while a search is active | 50 ms |
| Search for the partner of a bracket that has none | 100 ms |
| Keystroke, and jump to other lines, with syntax colors | 50 ms each |
| Keystroke and painting with 2000 problems | 50 ms |

It tests the editor alone. `bench_assistant` types while an answer of 64 KiB is streamed. Of all keys,
95 % must be painted within 50 ms and the slowest within 100 ms.

### Streamed answers

`AssistantMessageWidget` shows an answer while it arrives:

- Text is collected and shown at most every 50 ms. If rendering, layout and painting take longer than
  20 ms, the pause grows to five times that. At the end of a turn, also after "Stop" or an error, the
  rest is shown at once.
- Each block of Markdown has its own label, and code in a fence its own widget. Only the last block is
  rendered again. So a selection in a finished block stays while the answer goes on, but it cannot
  reach over several blocks.
- A new block starts after a blank line. The items of a list, indented text, and everything after a
  line that starts with an HTML tag stay in one block, because Markdown may read them together.
- A link whose target is defined elsewhere in the answer (`[1]: https://…`) is rendered again when the
  target arrives.

**Limit:** a single list or paragraph is one block, however long it is. With 8 KiB in one list, typing
stays within the limits above; with 64 KiB it does not.

## Tests

| Test | Covers here |
|---|---|
| `tst_actions` | Layers, checks, preview, export and import |
| `tst_actionsui` | Menu, palette and settings page, and no entries without an assistant |
| `tst_contextbuilder` | Budget, order of the cuts, local checks |
| `tst_aipackage` | Package, rights, and its way through both transports |
| `tst_refactorflow` | From the selection to the accepted change, and editing and saving without an assistant |
| `tst_aieval` | What the budget loses, see [offline eval](ai-eval.md) |
| `tst_assistantstream` | How a streamed answer is shown |
| `bench_editor`, `bench_assistant` | The limits above |

How to run them: [testing](../testing.md).
