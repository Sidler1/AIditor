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
