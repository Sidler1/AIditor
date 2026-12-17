# Crash recovery

Unsaved text survives a crash. The window keeps a copy of each tab with unsaved changes, and the next
start offers to bring them back.

## What is kept, and when

- Every tab with unsaved changes gets a copy: files and untitled tabs alike.
- One timer for the whole window waits three seconds after the last change in any tab. Then every tab
  that changed since its last copy and still has unsaved changes gets a new copy. While you type, nothing
  is copied, so changes from the last few seconds before a crash can be missing.
- The text is handed to a worker thread of its own, which writes the copy with `QSaveFile`. Typing only
  restarts the timer.
- A text over 5 MB (UTF-8 bytes) gets no copy, and an older copy of that tab is removed, because it
  would bring back a text you have changed since. Nothing tells you about it.

## When a copy goes

- When the tab is saved, reloaded from disk, or undo takes it back to the text on disk.
- When the tab is closed, after the question about its unsaved changes is answered with Save or Discard.
  Cancel keeps the tab and its copy.
- When the window closes normally, after every question about unsaved changes was answered with Save or
  Discard: all copies of the window go, also those it restored. If you cancel the close, they stay.

A window that ends without closing normally (a crash, a kill) leaves its copies for the next start.

## Where

The copies lie in `recovery` in the app data folder, `~/.local/share/AIditor/AIditor/recovery`, never in
the project. Folders are made with mode 0700, copies with mode 0600, so only you can read them; a folder
left from before with wider rights is narrowed. Each copy is one JSON file with the text, the path of the
file (empty for an untitled tab), the name of an untitled tab, and the time of change and size of the
file on disk when the tab last loaded, reloaded or saved it.

The plugin sandbox hides the folder from every plugin, like the AI memory and the settings, also if a
folder around it was granted to the plugin.

## The question at the next start

Once the window is shown, a question "Restore unsaved changes" names the kept files and untitled tabs:

- **Restore** (the default, also for Enter and Escape) opens each as unsaved changes. A file opens with
  the kept text, one undo step away from the text on disk; a file already open from the last session
  gets the text in its tab. An untitled tab stays untitled. Nothing is saved until you save. The status
  bar says how many were restored. The window first writes copies of the restored tabs of its own, then
  deletes the old ones, so a crash right after Restore loses nothing.
- **Discard** deletes the copies. The status bar says "Unsaved changes discarded".

Only a click on Discard loses the text.

## A file changed on disk since

If the file changed on disk after the copy was made (another time of change or size, or it was created
or deleted since), the question marks it "(changed on disk since)" and adds: "A file changed on disk
since: it stays as it is until you save." After Restore the status bar names it as well. The file is not
written: its tab shows the kept text as unsaved changes, and undo shows what is on disk now. Saving is up
to you. The tab was loaded from the file as it is now, so Save does not ask again: check the
changes, for example with undo, before you save.

A deleted file opens under its path with the kept text, so saving creates it again. If a file cannot be
read, or is no longer valid UTF-8, the kept text opens in an untitled tab instead, and the status bar
names the file.

## A second window

Each running window owns a folder of its own in `recovery`, with a lock file beside it (`QLockFile`).
While a window runs, no other window or process offers its copies. At its start a window offers only
folders whose lock is stale, because the process that wrote them is gone, and takes them over, so a
second window does not offer them as well. The question comes only at the start, so the copies
of a window that crashes while another one runs are offered at the next start.

## Not part of it

There is no local file history: only the newest copy of each tab is kept, and only until it is saved,
discarded or closed. Recovery does not keep older versions of saved files.

## In code

- `RecoveryStore` (`src/editor/RecoveryStore.h`): the folder, the lock, the worker thread, the size limit
  (`kDefaultMaxBytes`) and `list()`, `discard()` and `clear()`.
- `MainWindow::writeRecoveryCopies()` on the single-shot timer, `dropRecoveryCopy()`, and
  `MainWindow::offerRecovery()`, which `src/main.cpp` calls after `window.show()`.
- `EditorWidget::diskModifiedAtSync()` and `diskSizeAtSync()`: the file on disk at load, reload and save.
- `PluginSandbox::appFolders()` (`src/plugins/PluginSandbox.cpp`) hides the folder.

## Tests

All are registered in `tests/CMakeLists.txt` and run with `ctest`:

- `tst_recoverystore`: the folder in the app data, write, list and remove, the size limit in UTF-8 bytes,
  modes 0700 and 0600 and the narrowing of an old folder, and that the copies of a live window or another
  running process are not listed, while those of a window that is gone or a crashed process are, once.
- `tst_recoveryrestore`: a second process edits a file and an untitled tab and is killed once both copies
  are written, at least 2 s after the last key; a new window restores them as unsaved changes without
  writing the file; a file changed on disk is named in the question and the status bar and not written;
  Discard deletes the copies; the copies go when a tab is closed, the window closes normally, the tab is
  saved, or undo takes it back to the file.
- `tst_dialogbuttons` (`recoveryQuestion`): the buttons Discard and Restore, with Restore the default.
- `tst_memorymodes`: `sandboxHidesRecoveryCopies` checks the sandbox arguments. `realSandboxHidesRecoveryCopies`
  runs a plugin in a real bubblewrap sandbox. It skips where bubblewrap cannot run, unless
  `AIDITOR_REQUIRE_SANDBOX` is set; then it fails.

Not covered by a test: a file that cannot be read or is not valid UTF-8 at Restore, a deleted file at
Restore, Save after restoring a file changed on disk, and a text over the size limit in the main window.
