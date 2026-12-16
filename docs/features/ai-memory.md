# AI memory

Short notes that an assistant may use in later runs, such as "Percent values are limited in
`clamp.cpp`". The classes in `src/ai/Memory*` store them and decide what an assistant may
change. They have no user interface.

**The app does not use them yet**, see [what is missing](#not-built-yet). The
[design](../design/ai-actions-and-memory.md#3-b-memory) defines the format, all limits and
the reasons.

| Class | Task |
|---|---|
| `MemoryDocument`, `MemoryEntry` | The content of one file. One bad entry makes the whole file invalid. |
| `MemoryPolicy` | `decide()`: refuse, suggest or save a change by an assistant. No I/O, no state. |
| `MemoryLog` | The change log |
| `MemoryStore` | Reads and changes the files. The only class the app needs. |

## Files

| Scope | File below `~/.local/share/AIditor/memory/` |
|---|---|
| User, for every project | `user.json` |
| Project | `projects/<key>.json`; the key is made from the path of the project |
| Log | `log.jsonl`, and `log.1.jsonl` before it |

- Nothing is ever written into the project, so a cloned repository cannot bring notes and
  notes cannot be committed by accident. Only the user can read the files.
- A damaged file, or one from a newer version, is ignored and never overwritten.
  `snapshot()` says why.
- If the project folder was deleted and created again at the same place, its notes stay
  hidden from assistants until `confirmProject()`.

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
- One run can save 10 changes and suggest 10 more. A scope has at most 300 active notes, 50
  open suggestions and 2 KiB of pinned text. At a limit, calls are refused; nothing is
  removed to make room.
- Each change starts a new version. The first version and the last 19 before the current one
  are kept.
- A text that looks like a password is refused for an assistant. The user gets a warning
  first, also for hidden characters, which are removed when a text is saved.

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

- **The sandbox does not hide the folder of the app's data yet.** A plugin that was given the
  home folder could read and change the files. This has to come before the app uses the
  memory, see [storage](../design/ai-actions-and-memory.md#32-storage-and-scopes).
- The modes Off, Ask and Auto are passed in by the caller. Nothing stores them.
- `PluginHost` answers a memory call at once, but the store answers later.
- Choosing the notes for a run, the dialog for suggestions and the memory window.
- Taking over the notes of a folder that was moved.

`tst_memory` tests all of this, see [testing](../testing.md).
