# Editor

## Indentation

Tab, Enter after an opener (`{`, `(`, `[`, and `:` in Python) and Tab on a selection of several lines
insert the same indent: one tab, or spaces. With spaces, Tab fills up to the next tab stop, so `ab` and
Tab gives `ab` and two spaces at a tab width of 4. Enter keeps the indent of the line as it is. Shift+Tab
removes one tab or up to one level of spaces.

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

One level of spaces is as wide as the tab width, or as the width of the choice for the file. The editor
sends `indentStyleChanged()` when the style or this width changes.

### Indent in the status bar

The status bar shows the indent of the current file between the cursor position and the encoding:
`Spaces: 4` (spaces, with the width of one level) or `Tabs`. It changes when you switch tabs, and when
the style of the open file changes, for example after Apply in the settings or a reload from disk. With
no file open it is hidden.

Click it for a menu with `Tabs`, `Spaces: 2`, `Spaces: 4` and `Spaces: 8`. The current style is
checked; a width the menu does not offer, such as a tab width of 3, checks none. A choice applies to
that file only, wins over the setting, the style of the file and the Makefile rule, and lasts while
its tab is open. It changes how new indents are typed, not the text that is already there, and it does
not mark the file as changed.

## Path in the status bar

The left of the status bar shows the path of the current file, relative to the open folder if it lies
in it, with its full path as tooltip. A status message, such as "… was changed on disk — reloaded",
takes that place: while it shows, the path stays hidden, also when you switch tabs. When the message
ends, the path of the current tab comes back. With no file open (the welcome page) there is no path.
