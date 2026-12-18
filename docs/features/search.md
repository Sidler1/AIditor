# Project search

The Search panel (Ctrl+Shift+F) finds a text in all files of the opened folder. `SearchWorker` in
`src/app/FindInFilesDock.cpp` reads the files on its own thread, so the window never waits. It skips
binary files, files over 2 MB and links, and stops after 5000 hits; the summary then ends with
`(showing first 5000)`.

The query is plain text. The match case button next to it turns case sensitivity on; it is off by
default. Regular expressions and replace in files are not part of the panel.

The find bar of the open file (Ctrl+F, Ctrl+H) has a regex mode. There, as in VSCode, `^` and `$`
match at the start and end of every line, the same for find, count, highlight and replace; see
[Regular expressions in the find bar](editor.md#regular-expressions-in-the-find-bar).

## Results

Every hit counts, also several on one line. After a hit the search goes on behind its end, so hits
never overlap. Each line with hits is one row: its line number, then the line without leading and
trailing spaces, with each hit in bold on a highlight. Above its rows each file has a row with its
path in the folder and its number of hits, for example `t.txt  (2)`.

The summary under the query counts hits and files in singular or plural: `1 result in 1 file`,
`2 results in 1 file`, `4 results in 2 files`, `No results`.

Opening a row opens the file, goes to the line and selects the first hit of that line. If the file
changed since the search, the selection stays inside the line. If the file cannot be opened, for
example because it was deleted since the search, a message says so, the status bar names the file,
and the current tab is left alone: its cursor and selection do not move.

## Unsaved changes

A file with unsaved changes in a tab is searched in the tab's text, not on disk: a word you just
typed is found, and a hit that is only on disk is not. The panel copies these texts once when a
search starts, so typing in the editor costs nothing and a search does not see edits made after it
started. Only modified tabs of files inside the searched folders count; other files are read from
disk. Untitled tabs are not searched.

## Order

Results always come in the same order. In each folder the names are sorted by their characters
(UTF-16 code units), not by the language of the desktop: upper case comes before lower case, and
`dir/x.txt` before `dir.txt`. Hidden files and folders are searched too.

## Excluded folders

Generated folders would bury the real hits, so the search does not enter them at all:

- `.git` is never searched, neither the folder nor the `.git` file of a worktree or submodule.
- The folder names in the setting `search/excludeFolders` are left out at any depth. The default is
  `node_modules`, `build`, `dist`, `target`, `.venv` and `__pycache__`.

Change the list under Settings → Appearance → Search → Excluded folders: names separated by commas.
An empty field leaves nothing out. The setting is a list; one text with commas also works in a
hand-edited settings file. Names must match exactly, including upper and lower case. The project
folder itself is never left out.

When folders were left out, the summary under the query names them, for example
`1 result in 1 file (excluded: build, node_modules)`. Check **Include excluded folders** in the
panel to search them as well. `.git` stays out.

[Go to file](command-palette.md#files) (Ctrl+P) leaves out the same folders.

`tst_findinfiles` tests this, see [testing](../testing.md).
