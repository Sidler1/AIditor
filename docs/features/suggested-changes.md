# Suggested changes

An assistant suggests changes with `propose_edit` (see [Plugins](plugins.md)), and
the user decides about each file in the **Suggested changes** panel below the
editor. The rules come from [the design](../design/ai-actions-and-memory.md),
section 2.9.

**Only `propose_edit` goes through this panel.** A plugin without an `assistant`
object in its manifest can still write to the project folder itself, which the panel
neither sees nor prevents.

## What the user sees

- The panel opens with the first suggestion, without taking the focus, and
  closes when everything is decided. Until then it can be hidden and shown again
  with **View > Suggested changes**.
- It shows one diff per file. Several suggestions for a file become one diff.
- A new diff can be decided after half a second, so that a click meant for the
  one before does not count.

| Button | Effect |
|---|---|
| **Accept** | Puts the change in the editor as one undo step and opens the file if needed. The file on disk stays as it is until the user saves. |
| **Reject** | Discards everything suggested for this file |
| **Update** | Shown instead of Accept if the file has changed since. Fits the suggestion to the new text and shows the new diff, which then has to be accepted. |

The panel warns about files that can change how tools behave, such as
`AGENTS.md` or `.github/`, and shows hidden characters as `[U+200B]`.

## What is checked

- Accepting compares the buffer, or the file if it is not open, with the text
  the diff was made from. If they differ, nothing changes and the suggestion
  becomes a conflict. A suggested complete new text cannot be updated; the
  assistant has to send it again.
- The path must be inside the project and not in `.git`. It is checked again on
  accept and on save, because a folder can be swapped for a link in between.
- For files that may contain secrets, such as `.env`, only a complete new text
  can be suggested. Otherwise the answer would tell the plugin what is in them.
- Opening another project drops all suggestions.
- If a run is stopped or fails, what it has suggested and the user has not decided yet is
  taken back. Suggestions of earlier runs stay.

Accepting single parts of a diff is not possible yet.

## Code

| Class | Task |
|---|---|
| `EditApproval` (`src/plugins/`) | Holds the suggestions and all rules above, without UI. Reads files and compares texts in a worker. |
| `LineDiff` (`src/plugins/`) | Computes the diff and marks hidden characters |
| `DiffPreview` (`src/ui/`) | Shows the diff and passes the decision on |
| `MainWindow` | Implements `EditBuffers`, the way into the editor |

Tests: `tst_editapproval` for the rules, `tst_diffpreview` for the way through
the window, `tst_refactorflow` for a whole run with an assistant.
