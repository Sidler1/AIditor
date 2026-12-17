# Explorer

The Explorer shows the open folder as a tree. A click opens a file. The context menu
creates files and folders, and renames or deletes the entry under the mouse. The colors
and the branch come from [git status](git-status.md).

## Renaming

**Rename…** asks for the new name and renames the file or folder on disk. The new name
must not exist yet.

Open tabs follow the rename: a tab of the renamed file, or of any file inside the renamed
folder, takes the new path. The text is not read again, so the tab keeps its unsaved edits
and its undo history. Save writes the new file only; the old name is not created again.

With the new path, these change too:

- the tab title and icon, the window title and the path in the status bar
- the language, found again from the new file extension
- the watch for changes on disk
- the [language server](lsp.md): it closes the document under the old name and opens it
  under the new one, with the text of the tab
- the saved session, **Recent files** and **Reopen closed tab**

Only renames in the Explorer are followed. A file renamed outside of AIditor counts as
deleted: its tab keeps the text and the old path.

`tst_explorerrename` and `tst_languagefeatures` test this, see [testing](../testing.md).
