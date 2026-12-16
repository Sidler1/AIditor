# AI actions

An action is one thing to ask the assistant for, such as "Explain" or "Fix". It is
plain data: a template for the instruction, what it needs, the form of the answer and
its rights. The classes in `src/ai/` load, change and render actions. They have no user
interface, start no plugin and need only Qt Core. Nothing in the app uses them yet.

The [design](../design/ai-actions-and-memory.md#2-a-actions) defines all fields, limits
and rules.

| Class | Task |
|---|---|
| `Action` | One action. Reads it from JSON and lists each problem with its field. |
| `TemplateStore` | The files with the user's changes |
| `ActionRegistry` | All actions as they apply in a project; change, reset, export, import |
| `TemplateRenderer` | Replaces the placeholders, for a run and for the preview |

## Layers

| Layer | File |
|---|---|
| Built-in | `resources/ai/actions.json`, part of the program: `chat`, `explain`, `fix`, `tests`, `document` |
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

## Export and import

`exportActions()` writes complete actions, so the file does not depend on other settings.
It contains no path.

An import has two steps, so that the user can see everything before it is saved:

1. `readImport()` refuses files over 1 MiB, with more than 200 actions or in another
   format. It returns all actions with their problems and saves nothing.
2. `importActions()` saves the chosen actions, all or none. If an id is already known,
   also as a built-in action, it is skipped unless the choice is to replace it or to
   import it as a copy.

`tst_actions` tests all of this, see [testing](../testing.md).
