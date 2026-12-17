# Dialogs

The app is in English, so its dialogs do not follow the language of the desktop. The platform theme,
for example the one of KDE, gives standard buttons such as OK and Cancel a text in that language.
`DialogButtonLocalizer` (`src/app/DialogButtonLocalizer.h`), installed once in `src/main.cpp`, sets
the English text whenever a `QDialogButtonBox` is shown, also in a `QMessageBox` or `QInputDialog`.
Buttons added with their own text keep it: questions use them for verbs such as "Reload" and "Keep my
edits" instead of Yes and No. File dialogs are left alone, so they keep the language of the desktop. The
stylesheet of the app makes Qt draw message boxes itself. Without one, the KDE theme shows its own box and
ignores the default button, so that Enter could delete a file.
