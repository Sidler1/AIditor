# Git status

The Explorer colors changed, added and untracked files, and the status bar shows the
current branch. `GitStatus` asks `git` for this when a folder is opened, after a save and
when a file changes on disk. It never blocks the window and changes nothing in the project.

## Sandbox

A project can make `git status` run commands, for example with a clean filter in its
`.git/config`. No option of git switches all of these off, so AIditor never starts git
directly. It runs in a `bwrap` sandbox like a
[language server](lsp.md#sandbox):

- No network.
- It sees the opened folder, read-only. Nothing else of the user's files is mounted.
- The home folder is empty. Of the system it can only read program folders such as
  `/usr`, and a few files in `/etc`.
- It gets the same few environment variables as a plugin, so no `GIT_*` variable.
- It has no access to the terminal AIditor was started from.

A command of the project can still run, but only in there. The file system monitor and
hooks of git are switched off as well.

**Without a sandbox there is no git state:** no colors and no branch. This is so if `bwrap`
is missing or may not create a sandbox. The log of the app says so once per run, with the
reason. It says nothing for a folder without `.git`.

## Limits

- **The folder must contain all git data of the repository.** There is no state for
  - a subfolder of a repository,
  - a worktree or submodule whose `.git` file points out of the folder,
  - a clone that borrows objects from another one (`git clone --shared`).
- Changes inside of submodules and other nested repositories are not shown.
- The git settings of the user and the system do not apply. Files that only a global ignore
  file excludes are shown as untracked.
- A repository that belongs to another user has no state, also with `safe.directory`.

`tst_gitstatus` tests this, see [testing](../testing.md).
