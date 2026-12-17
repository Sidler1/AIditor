# Go to file and the command palette

One popup has two modes. The input decides: text that starts with `>` lists commands, any
other text lists files. `CommandPalette` in `src/app/CommandPalette.cpp` shows it,
`ProjectFileIndex` in `src/app/ProjectFileIndex.cpp` lists and ranks the files.

| Opens | Mode |
|---|---|
| File → Go to file… (Ctrl+P), the search box in the toolbar | Files, empty input |
| View → Command palette… (Ctrl+Shift+P) | Commands, the input holds `>` |

While the palette is open, Ctrl+P and Ctrl+Shift+P switch between the modes, and typing or
deleting the `>` does the same. Both keys can be changed on the Keyboard page of the settings.

![File mode with "edit:42" typed, and command mode](images/palette-modes.png)

## Files

- The files of the opened folder, hidden ones included. `.git` and the
  [excluded folders](search.md#excluded-folders) of the project search are left out, and the list
  stops at 50000 files.
- Each row shows the file name, and its folder in gray beside it.
- Recent files come first: the files of File → Recent files that still exist, also those outside the
  folder (with their full folder). Without an open folder the palette lists only them.
- Typing ranks the files, ignoring case: names that start with the text, then names that contain
  it, then paths that contain it, then names and paths that hold its letters in order. Among equal
  matches the recent files come first, then the shorter paths. The list shows the best 200.
- `name:42` opens the file at line 42. Enter opens the selected file; it is a jump for
  [Go back](editor.md#back-and-forward).

Opening the palette lists the files again on a thread of its own. Typing never waits for that: the
list shows the files known so far and is filled in when the listing ends.

## Commands

Every command of the menus, and the AI actions that can run now. The paths in Recent files and
Recent folders and their "Clear list" are no commands; the file mode lists the recent files.
Enter runs the selected command.

`tst_commandpalette` and `tst_projectfileindex` test this, see [testing](../testing.md).
