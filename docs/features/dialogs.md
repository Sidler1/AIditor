# Dialogs

The app is in English, so its dialogs do not follow the language of the desktop. The platform theme,
for example the one of KDE, gives standard buttons such as OK and Cancel a text in that language.
`DialogButtonLocalizer` (`src/app/DialogButtonLocalizer.h`), installed once in `src/main.cpp`, sets
the English text whenever a `QDialogButtonBox` is shown, also in a `QMessageBox` or `QInputDialog`.
Buttons added with their own text keep it: questions use them for verbs such as "Reload" and "Keep my
edits" instead of Yes and No. File dialogs are left alone, so they keep the language of the desktop. The
stylesheet of the app makes Qt draw message boxes itself. Without one, the KDE theme shows its own box and
ignores the default button, so that Enter could delete a file.

## Settings as JSON

Settings → Advanced shows the editor settings as JSON. OK and Apply check the whole text before any page is
saved. If it is not valid JSON, or a known setting has the wrong type or is out of range, the dialog stays
open on this page and names the line and column below the field; the typed text stays. Known settings are
`fontFamily` (text), `fontSize` (8 to 32), `tabWidth` (2 to 8), `indentWithSpaces`,
`trimTrailingWhitespace` and `wordWrap` (true or false; see [Indentation](editor.md#indentation)). Other names are stored unchecked. The rules are in `src/app/SettingsJson.cpp`.

## Keyboard shortcuts

Settings → Keyboard lists every menu command with a field for its key. While you type, the field is
checked against the keys of all other commands, also the second key of a command such as Close tab
(Ctrl+F4 and Ctrl+W) and the start of a chord (Ctrl+K collides with Ctrl+K, Ctrl+C). A collision is
named below the field ("Already used by New file"); "Take over" removes the colliding key from the
other command, which keeps its other keys, and leaves it with this one. OK and Apply refuse while a
command changed in the dialog still collides: the dialog stays open on the Keyboard page and saves
nothing. Clashes the keys already had before the dialog opened do not block saving.

"Reset" next to each field brings back all keys the command has by default. A command whose keys
equal its defaults has no entry in the settings: Apply removes `shortcuts/<command>` instead of
storing the default keys. Other values are stored with all keys, as `Ctrl+F4; Ctrl+W`. The
defaults are the keys the window gives the actions in `src/app/MainWindow.cpp`;
`SettingsDialog::applyShortcutOverrides` remembers them before it applies a stored value.
