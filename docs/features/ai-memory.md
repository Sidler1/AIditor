# AI memory

Short notes that an assistant gets with its requests, such as "Percent values are limited in
`clamp.cpp`". You write them, or an assistant suggests them. Notes inform an assistant. They
do not enforce anything.

The memory is **off** for every assistant until you switch it on in
Settings → AI memory. The [design](../design/ai-actions-and-memory.md#3-b-memory) defines the
format, all limits and the reasons.

## Modes

Each assistant plugin has one mode for the notes of the open project and one for the notes of
all projects. A single action can ask for less with its right `memory`: `read` sends the notes but allows
no changes, `none` sends nothing.

| Mode | The assistant gets the notes | Its changes |
|---|---|---|
| Off (default) | no | refused |
| Ask | yes | wait as suggestions until you accept or reject them |
| Auto | yes | saved without asking, up to 10 per run; then suggested |

- **Auto is a deliberate choice.** The page asks first. For all projects you must also tick
  that you have understood it. For a plugin with network access the question names the servers
  that get the notes.
- **No plugin can change a mode.** There is no host method for it, the sandbox hides the
  settings, and the settings page is the only code that stores one.
- A mode counts as Off if the plugin does not run in the sandbox (no `bwrap`), if its right
  `assistant.memory` is not confirmed, and for project notes without a project.
- Auto belongs to the code of the plugin. Once a file in its folder has changed, Auto acts
  like Ask until you choose it again. A plugin with a link out of its folder cannot have Auto.
- The mode is read again for each call. A lower one counts at once, a higher one from the next
  run.
- In Auto a change is still only suggested if the note is [locked](#who-may-do-what), another
  assistant wrote it, its text has hidden characters, or text from outside the project was seen
  in the conversation.

They are stored in the settings of the app:

| Key | Value |
|---|---|
| `plugins/<id>/memory/user/mode` | `off`, `ask` or `auto`; anything else is `off` |
| `plugins/<id>/memory/projects/<key>/mode` | the same for one project |
| `…/autoConfirmedAt`, `…/autoFingerprint` | beside the mode: when Auto was chosen, and a hash of all files of the plugin |

## Settings page

Settings → AI memory has the modes at the top and the editor for the notes below. Choose a list, then a
note:

| List | What you can do |
|---|---|
| Notes | Edit, pin, archive, move between this project and all projects, see the history, delete. "Let assistants change it" takes back the [lock](#who-may-do-what) of a note you wrote or edited. |
| Suggestions | Save or archive as suggested, edit first, or reject |
| Not reviewed | Keep or undo a change that was saved without asking |
| Archive | Restore, see the history, delete |

- "New note…" adds a note. This works in every mode, also in Off.
- The list shows the beginning of a note; the details show all of it, who wrote it and why.
- Edited texts are saved with Save, OK or Apply. Everything else is done at once.
- The history can bring back an older version or delete all older ones.
- Archive and Delete list other notes that say the same or come from the same conversation. Delete
  also removes the history and the suggestions for the note.
- "Change log…" shows the latest 500 lines of the [log](#log).
- The assistant panel has a link to this page while suggestions wait or a mode is Auto.

## Classes

All are in `src/ai/`, except for the page in `src/ui/MemoryPage.*`.

| Class | Task |
|---|---|
| `MemoryDocument`, `MemoryEntry` | The content of one file. One bad entry makes the whole file invalid. |
| `MemoryPolicy` | `decide()`: refuse, suggest or save a change by an assistant. `choose()`: the notes for a run. No I/O, no state. |
| `MemoryLog` | The change log |
| `MemoryStore` | Reads and changes the files |
| `MemoryModes` | Stores the modes and says which one counts now |
| `MemoryService` | Answers the memory calls of `PluginHost` under these modes and fills `PackageInput` |

## Files

| Scope | File below `~/.local/share/AIditor/memory/` |
|---|---|
| User, for every project | `user.json` |
| Project | `projects/<key>.json`; the key is made from the path of the project |
| Log | `log.jsonl`, and `log.1.jsonl` before it |

- Nothing is ever written into the project, so a cloned repository cannot bring notes and
  notes cannot be committed by accident. Only the user can read the files.
- The sandbox shows every plugin an empty folder in the place of `~/.local/share/AIditor` and
  `~/.config/AIditor`, also if a folder around them was allowed. A plugin whose own folder
  contains one of them does not start.
- The files are read when the first assistant starts or the settings are opened.
- A damaged file, or one from a newer version, is ignored and never overwritten.
  `snapshot()` says why.
- If the project folder was deleted and created again at the same place, its notes stay
  hidden from assistants until you press "Use them here" on the settings page (`confirmProject()`).

## Who may do what

| | User | Assistant | Assistant, locked entry |
|---|---|---|---|
| Add, change, archive | yes | by mode: refused, suggested or saved | only suggested |
| Restore, pin, unlock, go back to a version, move to the other scope | yes | no | no |
| Delete for good | yes | no | no |

- An entry is locked while it is pinned or after the user has written or edited it.
  `unlock()` takes back the second.
- An assistant has one way in, `assistantCall()`, with one entry per call. An archived entry
  does not exist for it.
- Each change starts a new version. The first version and the last 19 before the current one
  are kept.
- A text that looks like a password is refused for an assistant. The user gets a warning
  first, also for hidden characters, which are removed when a text is saved.

## Limits

| What | Limit | Above it |
|---|---|---|
| Text of a note, reason of a change | 600 and 200 characters | Refused |
| Active notes in a scope | 300 | A new one is refused, also for the user |
| Pinned text in a scope | 2 KiB | Pinning is refused |
| Open suggestions in a scope | 50 | Every change by an assistant is refused |
| Changes saved in one run (Auto) | 10 | Suggested instead |
| Suggestions in one run | 10 | Every further change in the run is refused |
| Text sent with a run | 8 KiB | Left out and counted |
| Older versions of a note | 20 | The oldest but the first is removed |

Nothing else is removed to make room. The numbers are start values, not measured.

## Notes of a run

Only active notes of a scope that is not Off are sent: all pinned ones, then up to 8 KiB in
total, those of the project first and the latest first. The package says how many were left
out; the panel does not show it yet. Damaged files and notes that wait for `confirmProject()` are not sent.

## Calls

Every function of `MemoryStore` returns at once. One worker thread does all file work in the
order of the calls, then `snapshot()` is brought up to date and the result is delivered in
the thread of the store. Nothing in `src/editor/` uses it, so typing never waits for it.

Each change takes a lock, reads the file again and writes it as a whole, so that several
windows can work on it. What the user changes must still be the version they have seen.
Otherwise nothing happens and the result is `version_conflict`.

## Log

One line of JSON per decision, never with the text of a note. At 1 MiB a new file is
started.

- A change by an assistant is logged before it is saved. Without a log line it does not
  happen.
- A change by the user also happens if it cannot be logged; the result then has a message.
- Refused calls are written when the run ends, equal ones once with `count`. Call
  `finishRun()` for that.

## Not built yet

- A default mode for new projects, and trust per project. Each project starts with Off, but nothing stops
  you from switching the memory on in a project you do not trust.
- "Remember this…" in the editor and `/remember` in the panel.
- Names of the outside sources. A suggestion only says that there were some.
- Taking over the notes of a folder that was moved.

`tst_memory` and `tst_memorymodes` test what is built, see [testing](../testing.md). The test
with the real sandbox is skipped where `bwrap` may not create one, and `ctest` then still says "Passed".
CI [enforces it](../testing.md#sandbox-in-ci): there it fails instead.
