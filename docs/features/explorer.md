# Explorer

The Explorer shows the open folder as a tree. A click opens a file. The context menu
creates files and folders, and renames or deletes the entry under the mouse. The colors
and the branch come from [git status](git-status.md).

## Hidden files

The tree lists hidden files and folders too, such as `.gitignore`, `.github` or `.env`.
They get git colors, and can be renamed, deleted and found with **Reveal active file** like
any other entry. A hidden file made with **New file…** shows up in the tree at once.

`.git` is never listed, at any depth: neither the folder of a repository nor the `.git`
file of a worktree or submodule. A file inside `.git` is not revealed. Only a folder opened
inside `.git` itself shows its files. There is no setting for this; [search](search.md)
skips `.git` the same way.

Measured once on a project of about 31,000 entries (offscreen, warm disk cache), listing the top folder and all of its folders takes
about 470 ms; leaving out `.git` adds about 25 ms of that.

`tst_explorerhidden` tests this, see [testing](../testing.md).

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

## Deleting

**Delete…** asks whether to move the file or folder to the trash, and moves it there with
**Move to Trash**. It can be restored from the trash of the desktop.

If the move fails, for example because there is no trash on that drive, a second question
asks whether to delete it permanently. Only **Delete Permanently** removes it for good,
with everything inside a folder. In both questions Cancel is the default button, so Enter
deletes nothing.

`tst_explorerdelete` tests this with a trash in a temporary folder, see [testing](../testing.md).

## When the entry changes meanwhile

Rename and Delete work on the path of the entry that was right-clicked, read when the menu
opens. If that file or folder is gone when the menu entry runs, or after a question or the
rename dialog is answered, a message says "no longer exists" and nothing changes on disk.
A file now in place of the clicked folder (or the other way round) counts as gone. Another
entry that has taken the row in the tree is never asked about or touched. A rename also
stops when the new name was taken while the dialog was open, also by a broken link.

`tst_explorercontext` tests this, see [testing](../testing.md).
