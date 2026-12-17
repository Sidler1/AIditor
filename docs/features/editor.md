# Editor

## Indentation

Tab, Enter after an opener (`{`, `(`, `[`, and `:` in Python) and Tab on a selection of several lines
insert the same indent: one tab, or spaces. With spaces, Tab fills up to the next tab stop, so `ab` and
Tab gives `ab` and two spaces at a tab width of 4. Enter keeps the indent of the line as it is. Shift+Tab
removes one tab or up to one level of spaces.

Which of the two a file uses is decided in this order:

1. A choice for the file, made through `EditorWidget::setIndentSpaces(width)` or `setIndentTabs()`
   (`clearIndentOverride()` drops it).
2. Makefiles (`Makefile`, `makefile`, `GNUmakefile`, `Makefile.*`, `*.mk`, `*.mak`) use tabs, since make
   needs a tab before each command.
3. The style of the file: on load, the first 20 indented lines are counted. If at least twice as many
   start with a tab as with two or more spaces, or the other way round, that style is used. Lines
   indented by one space, such as ` * ` in a block comment, do not count.
4. The setting "Indent with spaces" (Settings → Appearance, next to "Tab width"; `indentWithSpaces`
   in the JSON, on by default).

One level of spaces is as wide as the tab width, or as the width of the choice for the file. The editor
sends `indentStyleChanged()` when the style or this width changes.
