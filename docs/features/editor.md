# Editor

## Indentation

Tab, Enter after an opener (`{`, `(`, `[`, and `:` in Python) and Tab on a selection of several lines
insert the same indent: one tab, or spaces. With spaces, Tab fills up to the next level (see the width
below), so `ab` and Tab gives `ab` and two spaces at a width of 4. Enter copies the indent as it is,
but only the part before the cursor: Enter at the start of a line or inside its indent leaves that
line's indent unchanged.
Shift+Tab removes one tab or up to one level of spaces. Tab and Shift+Tab on a selection leave out a last
line that the selection reaches only at its start, as when whole lines are selected.

Which of the two a file uses is decided in this order:

1. A choice for the file, made in the [status bar](#indent-in-the-status-bar) (in code:
   `EditorWidget::setIndentSpaces(width)` or `setIndentTabs()`; `clearIndentOverride()` drops it).
2. Makefiles (`Makefile`, `makefile`, `GNUmakefile`, `Makefile.*`, `*.mk`, `*.mak`) use tabs, since make
   needs a tab before each command.
3. The style of the file: on load, the first 20 indented lines are counted. If at least twice as many
   start with a tab as with two or more spaces, or the other way round, that style is used. Lines
   indented by one space, such as ` * ` in a block comment, do not count.
4. The setting "Indent with spaces" (Settings → Appearance, next to "Tab width"; `indentWithSpaces`
   in the JSON, on by default).

The width of one level of spaces, used by Tab, Shift+Tab and Enter after an opener, is decided in
this order:

1. The width of a choice for the file in the status bar.
2. The width of the file, if the style found in the file is spaces: on load and on a reload from disk,
   each step in from one non-empty line to the next over the same lines votes for its size, from 2 to
   8 columns. The size with more votes than any other is the width. Blank lines, lines indented with
   tabs and the lines of a block comment after its `/*` line do not vote. Steps of one column (the
   ` * ` of a comment) and of more than 8 do not vote either, and continuation lines aligned under a
   bracket are outvoted by the real levels. So a file indented by 2 spaces gets levels of 2, and
   Enter after `  if (a) {` gives 4 spaces.
3. The tab width setting (Settings → Appearance), if no size gets more votes than all others (no
   steps, or a tie at the top), or if the style found in the file is not spaces. Changing the setting
   does not change a width found in the file.

The editor sends `indentStyleChanged()` when the style or this width changes.

### Indent in the status bar

The status bar shows the indent of the current file between the cursor position and the encoding:
`Spaces: 4` (spaces, with the width of one level) or `Tabs`. It changes when you switch tabs, and when
the style of the open file changes, for example after Apply in the settings or a reload from disk. With
no file open it is hidden.

Click it for a menu with `Tabs`, `Spaces: 2`, `Spaces: 4` and `Spaces: 8`. The current style is
checked; a width the menu does not offer, such as a tab width of 3, checks none. A choice applies to
that file only, wins over the setting, the style and width of the file and the Makefile rule, and lasts
while its tab is open, also over a reload from disk. It changes how new indents are typed, not the
text that is already there, and it does not mark the file as changed.

## Line comments

Edit → Toggle line comment (Ctrl+/, also in the command palette and on the Keyboard page of the
settings) comments out the line of the cursor or every line of the selection. A selection that ends at
the start of a line leaves that line out.

- The marker is `//` for C, C++, JavaScript, TypeScript and Rust and `#` for Python, CMake and YAML. JSON,
  Markdown, HTML, CSS and plain text have none; there the entry is disabled. It follows the language of the current tab, also after
  a change in the language box.
- If every non-empty line already starts with the marker (after its indent), the marker and one space
  after it are removed. Otherwise each non-empty line gets the marker and a space, all in the same
  column: the smallest indent of these lines, with tabs as wide as on screen. A tab wider than that
  indent stays behind the marker.
- Empty lines, and lines of only spaces or tabs, stay as they are.
- It is one undo step, and the same lines stay selected. A read-only file is not changed.

In code: `EditorWidget::toggleLineComment()`, with the marker in `Language::lineComment`.

## Move, duplicate and delete lines

In the Edit menu, the command palette and on the Keyboard page, with the keys of VSCode:

| Command | Key | What it does |
|---|---|---|
| Move line up | Alt+Up | Swaps the lines with the one above; the cursor or selection moves along. |
| Move line down | Alt+Down | Swaps the lines with the one below; the cursor or selection moves along. |
| Duplicate line | Shift+Alt+Down | Puts a copy below; the cursor or selection goes to the copy. |
| Delete line | Ctrl+Shift+K | Removes the lines; the cursor keeps its column on the line below, or on the line above if the last lines were removed, and stops at the end of a shorter line. |

- They act on the cursor line or all selected lines; a selection that ends at the start of a line
  leaves that line out.
- Each is one undo step and leaves the clipboard alone. A read-only file, also one that is not valid
  UTF-8, is not changed; without an open file the entries are disabled.
- The first line does not move up, the last does not move down, and a file keeps whether it ends with
  a line break. On the empty line after a final line break they do nothing.

In code: `EditorWidget::moveLinesUp()`, `moveLinesDown()`, `duplicateLines()` and `deleteLines()`.

## Back and forward

Edit → Go back (Ctrl+Alt+Left or Alt+Left) returns to the place you were at before a jump, and
Edit → Go forward (Ctrl+Alt+Right or Alt+Right) goes the way again. Both are also in the command
palette and on the Keyboard page of the settings. Each entry is disabled while there is no place to go
to.

- These jumps record the place you leave: Go to definition, a place in the list of references or
  definitions, Go to next problem, a hit of Search in files, and Go to line. A jump that leaves the
  cursor where it was records nothing. Typing, clicking and moving the cursor with the keys record
  nothing.
- A jump within 5 lines of the last place in the same file replaces that place. A jump after going back
  drops the places ahead, as in a browser.
- At most 50 places are kept; the oldest go first.
- A place in an open tab moves with lines inserted or removed above it, also by a
  [reload from disk](#reload-from-disk). A reload that loads the text anew keeps the line numbers.
- A place in a closed file opens the file again. If the file no longer exists, the place is skipped.
  A file or folder renamed in the Explorer keeps its places. In an untitled file, Go back leaves no
  place to come forward to.

In code: `NavigationHistory` holds the places, `MainWindow::recordJump()` and `navigate()` use it.

## Reload from disk

A file changed by another program is reloaded by itself if its tab has no unsaved changes. With unsaved
changes the editor asks first: "Reload from disk? Undo brings your edits back." "Reload" takes the text
on disk; "Keep my edits", also Enter and Escape, keeps the editor's text.

- A reload is one undo step. Only the part that differs is replaced, and the file is then unchanged.
  Undo gives the text before the reload back, as an unsaved change: after "Reload", your edits.
- The cursor moves with the text, so the cursor stays on its line when lines above or
  below it change. A cursor inside the changed part goes to its end. The view moves with the cursor.
- Line endings, a UTF-8 BOM, the indent style, the colors and the text the language server gets follow
  the new text.
- A file in large-file mode, or one that is not valid UTF-8, before or after the reload, is loaded anew
  without an undo step. The cursor keeps its offset, clamped to the new text.

In code: `EditorWidget::reloadFromDisk()`, which uses `replaceText()`.

### A deleted file that comes back

A file deleted by another program keeps its text in the tab. The tab counts as modified, so closing it
asks to save. Save writes the file again.

While the file is missing, the editor watches the nearest folder that still exists. When the file is
created again, it counts as changed on disk:

- If the text was not edited, the file is reloaded as above. If the same bytes came back, the tab is
  simply unmodified again.
- If the text was edited, before or after the file was deleted, the editor asks as above. If the same
  bytes came back, it does not ask and the edits stay unsaved.
- Edits that were undone back to the text of the deleted file do not count as edits.

After that the file is watched again. If its folder was deleted too, the watch moves down as the
folders come back.

### Saving over a file that changed on disk

Save, also Save As to the same path and Save in the question when a tab is closed, first compares the
file on disk with the text the tab last loaded or saved. If another program changed it and the tab has not
taken that in, for example in the moment before the editor noticed, or if the file is back after it was
deleted, the editor asks: "Overwrite it with the text in the editor?"

- "Overwrite" saves the editor's text.
- "Reload" takes the text on disk, as above: undo brings your edits back. Nothing is saved.
- "Cancel", also Enter and Escape, does nothing. The file and the editor's text stay as they are.

The file watch does not ask about the same change again. After "Keep my edits" in the reload question,
Save asks too. A file that is still missing is simply written.

Save all asks nothing. It skips such files and names them in its message: "Not saved, changed on
disk: …". Save each one on its own to choose.

In code: `EditorWidget::saveFile()` refuses with `DiskChange::Refuse`, the default;
`EditorWidget::diskChangedSinceSync()` tells why; `MainWindow::save()` asks.

## Line endings

The status bar shows the line ending of the file: `LF`, `CRLF`, or `Mixed` when the file has more
than one kind. LF, CRLF and a lone CR each count as a kind. The editor works with `\n` in all cases.

- A file with one kind is saved with that kind. A file of lone CRs only is saved with LF.
- In a mixed file, a line that did not change since the file was last read or saved keeps its ending.
  New and changed lines get the most frequent ending of the file; a tie goes to LF, then CRLF. A last
  line without a line break gets the most frequent ending too when lines are added after it.
- A lone CR in a mixed file stays the ending of its line as long as the line does not change.
- Choosing LF or CRLF in the status bar converts all lines on the next save and ends the mixed state.
- After a save or a reload the endings of the file on disk count. A mixed file whose save leaves one
  kind is shown with that kind.

On save of a mixed file, `EditorWidget::withKeptLineEndings()` compares the lines with those of the
text last read or saved (common head and tail, then a line diff), so lines between separate edits and
lines brought back by undo keep their ending. Files with one kind keep no data per line. Tests:
`tests/tst_encoding.cpp`.

## Tabs

A tab shows the whole file name up to a tab width of 200 px. A longer name is cut in the middle, so
its ending stays visible (`a_rather_l…oller.json`). Tabs never get narrower than that: when they do not
fit, the strip scrolls with the two arrows at its right end, and the current tab is always scrolled into
view, also after opening a file, reopening a closed tab or restoring the last session. The tooltip of a
tab holds the full path, or the name of an untitled file.

In code: `EditorTabBar` in `MainWindow.cpp` caps the width; `MainWindow::setTabLabel()` sets text and
tooltip; the arrows are styled in `dark.qss` (`QTabBar#editorTabBar`).

## Session and closed tabs

The session keeps the open files (untitled tabs are left out) and, for each one, its place: the cursor
line and column, the first visible line and the editor group (left or right).

The last session brings each file back to its place once its text is loaded. A split comes back with
its two groups and the files of the right group open there. Each group selects the tab it had
selected, and the current file stays current. Files that no longer exist are skipped, here and by
**Reopen closed tab**. A session saved before places existed, or one whose
places do not match its files, opens as before: one group, each file at the top.

**Reopen closed tab** remembers the place of the last 20 closed files while the window is open. The
file opens in its group again: a right group that closed with its last tab is made again if the left
group has tabs, else the file opens in the left group. A file that is open again already is only
selected, where it is.

A file that got shorter meanwhile is clamped: a line past the end goes to the last line (the empty one
after a final line break), a column past the end of its line goes to the line end, and a first visible
line past the end goes to the last line, as far as the view can scroll.

Once the last session was restored or a folder opened (a start with files on the command line keeps
the saved session as it is), the window writes the session when a tab opens or closes, when a tab
moves to the right group, and when the window closes, not on each cursor move. In code: `EditorPlace`, `EditorWidget::place()` and
`applyPlace()`, `MainWindow::saveSession()` and `restoreSession()`; the settings key `session/places`
runs parallel to `session/openFiles`. Tests: `tests/tst_sessionplaces.cpp`.

## Regular expressions in the find bar

With the regex button on, `^` and `$` match at the start and end of every line, not only of the
file. The highlights, the match count, Find next, Find previous, Replace and Replace all find the
same matches. A match of no characters counts as a match: `^$` finds each empty line, which is
marked over its whole width, and `^` or `$` alone finds each line start or end, marked with a thin
bar. Replace puts the text there, so Replace all of `^` with `// ` comments out every line. A line
break at the end of the file ends the last line; it does not start an empty line, so `^`, `$` and
`^$` do not match after it. Find next from a caret that already sits on such a match goes on to the
next one. A file
with CRLF line ends is edited with `\n`, so `$` matches before each line end and the file is saved
with CRLF again. In code: `EditorWidget::rebuildSearchPattern()`. Tests: `tests/tst_search.cpp`.

## Path in the status bar

The left of the status bar shows the path of the current file, relative to the open folder if it lies
in it, with its full path as tooltip. A status message, such as "… was changed on disk — reloaded",
takes that place: while it shows, the path stays hidden, also when you switch tabs. When the message
ends, the path of the current tab comes back. With no file open (the welcome page) there is no path.

## Recovery copies

Unsaved text survives a crash. Three seconds after the last change, the window keeps a copy of each
tab with unsaved changes, also of untitled tabs, and the next start offers Restore or Discard. What is
kept, where, when it goes, and how a file changed on disk is handled: [Crash recovery](recovery.md).
