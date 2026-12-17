# Language servers (LSP)

AIditor talks to language servers with the
[Language Server Protocol](https://microsoft.github.io/language-server-protocol/).
A server finds problems in the code, knows where a name is defined and used, and
offers names to complete at the caret.

## What the editor shows

| Feature | How |
|---|---|
| Problems | A wavy underline and a bar left of the line number: red for errors, orange for warnings, cyan for information, gray for hints. The text is in the tooltip. F2 or F8 goes to the next problem and shows its text in the status bar. |
| Hover | Rest the mouse on a name |
| Completion | Ctrl+Space (*Show completions*), or typing a character after which the server offers completions (such as `.` or `->`). A list of at most 200 entries opens below the word, 10 rows at a time; the editor keeps the focus. Up and Down select (past the end to the other end), Page Up and Page Down jump by a page, Enter, Tab or a click inserts, Escape closes. Typing on filters the list without asking the server again: entries that start with the typed letters first, then those that contain them in this order, case ignored. If none fits, the list hides until you type back. Leaving the word, a selection or leaving the editor closes it. Not in read-only files. |
| Go to definition | Ctrl+click, Ctrl+B or F12. Several definitions are listed in the panel below the editor. |
| Find references | Alt+F7 or Shift+F12 lists them by file in the same panel. Enter or a double click opens one. |

The commands are in the Edit menu and the command palette. Their shortcuts can be
changed on the Keyboard page of the settings.

The editor never waits for a server. It asks and goes on; an answer that arrives
after the text has changed is dropped. Problems keep their place while you type,
until the server has checked the new text.

**Without a server all of this is off** and the editor works as before: no message,
and the commands are disabled. This is the case when

- no folder is open, or the file is outside of it (headers below `/usr` work),
- no server is installed for the language, or it is switched off,
- the file has 1,000,000 characters or more, or is opened as a large file,
- the server has failed. The status bar then says why. *Restart language servers* in
  the Edit menu starts it again.

## Choosing a server

A server starts with the first file that needs it, if it is in the `PATH`:

| Language | Server |
|---|---|
| C, C++ | `clangd --log=error` (one process for both) |
| Python | The first one of `basedpyright-langserver --stdio`, `pyright-langserver --stdio`, `pylsp`, `jedi-language-server` |
| Others | None, but you can enter a command |

*Settings → Language servers* switches a language off or sets another command.
Changes there start the servers again. Only these user settings count. A project
cannot choose what is started.

| Setting | Meaning |
|---|---|
| `lsp/<language>/enabled` | `false` switches the language off |
| `lsp/<language>/command` | Command with arguments, quoted like in a shell |
| `lsp/readOnlyPaths` | Folders servers may read, see [Sandbox](#sandbox). Separated by `;` in the dialog. |

`<language>` is an id from `src/editor/Language.cpp`, e.g. `cpp` or `python`.

clangd needs a `compile_commands.json` or `compile_flags.txt` in the project to
know its include paths.

## Parts

| Part | Job |
|---|---|
| `LspServers` (`src/lsp/`) | Which server runs for a language |
| `LanguageFeatures` (`src/editor/`) | Connects the editors of a window to the servers: starts them, sends changes 300 ms after the last key or before a question, passes the answers on |
| `TextPositions` (`src/editor/`) | Converts between text offsets and LSP positions |
| `DiagnosticMarks` (`src/editor/`) | Problems as offsets that move with the text |
| `CodeTooltip` (`src/editor/`) | Text of the tooltip. HTML and images from a server are not shown. |
| `CompletionPopup` (`src/editor/`) | The completion list at the caret. It filters the items of one answer and shows their labels as plain text. |
| `LocationsPanel` (`src/ui/`) | The list of references. Reads the lines of closed files in the background. |

The client itself is in `src/lsp/` and needs only Qt Core:

| Part | Job |
|---|---|
| `LspClient` | One server process, its open documents and the requests |
| `LspFrameParser` | Internal: splits the output of the server into messages |
| `LspTypes.h` | Plain structs for results: position, location, hover text, completion, diagnostic, error |

## Using the client

1. Fill an `LspServerConfig` with the command and the project folder, create an
   `LspClient` and call `start()`.
2. Report documents with `openDocument()`, `changeDocument()` and
   `closeDocument()`. This works in every state: the client keeps the documents
   and sends them when the server is ready, also after a restart.
3. Ask with `hover()`, `completion()`, `definition()` and `references()`. Each calls
   its handler exactly once, with a result or an `LspError`, and never before the
   call returns.
4. Show `diagnosticsPublished()`. Each signal replaces the earlier diagnostics of
   that file. Diagnostics for an older version of the text are dropped.
   `diagnostics()` returns the latest ones of an open document, or nothing while
   the server has not checked the current text.

To get references and diagnostics together with the structure of the code, use the
[structured context](structured-context.md).

Positions count lines and UTF-16 units from 0, like a `QString` index in a line.
Each change sends the whole text, so the caller should collect fast typing
before it calls `changeDocument()`.

### Completion

The client asks for plain text only: no snippets, no edits elsewhere in the file,
no commands. `completion()` returns at most 200 items (`kMaxCompletionItems`),
sorted by `sortText`. Each has the label as plain text, `filterText` and
`sortText` (the label if missing), the text to insert, the range it replaces if the
server named one, and the kind.

- Of a `CompletionList` it takes `isIncomplete`. If items were cut,
  `incomplete` is set too, so the caller asks again while the user types.
- An item with a snippet (which the server should not send) or without a label is
  left out. Of an edit with an insert and a replace range, the insert range counts.
- `documentVersion` in the result is the version of the text the server was asked
  about. If it differs from `documentVersion()` of the client, the text has
  changed since and the answer is late.
- `supportsCompletion()` and `completionTriggerCharacters()` come from the
  server's `completionProvider`. They are empty until the server is ready. A server
  without it is not asked: `completion()` returns an empty list.

## Supported messages

| Message | Use |
|---|---|
| `initialize`, `initialized`, `shutdown`, `exit` | Start and end |
| `textDocument/didOpen`, `didChange`, `didClose` | Documents, as far as the server asks for them. `didChange` has the whole text. |
| `textDocument/hover` | `hover()`: Markdown or plain text |
| `textDocument/completion` | `completion()`: plain text, at most 200 items |
| `textDocument/definition` | `definition()` |
| `textDocument/references` | `references()`, with the declaration |
| `$/cancelRequest` | Sent after a timeout |
| `textDocument/publishDiagnostics` | From the server: `diagnosticsPublished()` |

Other notifications from the server are ignored. Its requests are answered with
"method not found".

## When the server fails

The client never waits for the server. Problems show up in `state()`:

| Problem | State | Open requests |
|---|---|---|
| Program or `bwrap` missing, does not start, or an error or no answer to `initialize` in 30 s | `Failed` | – |
| Exit, crash or a broken message header | `Failed` | Fail with `Stopped` |
| More than 64 MB of input left unread | `Failed` | Fail with `Stopped` |
| No answer to a request in 10 s | Same state, or `NotResponding` if the server sent nothing at all | That one fails with `Timeout` |
| An error as the answer to a request | Same state | That one fails with `Server` |
| Request before the server is ready or after it has ended | Same state | That one fails with `NotReady` |
| A message that is not a JSON object | Same state, the message is ignored | – |
| No exit 2 s after `stop()` | `Stopped`, the process is killed | Failed at `stop()` |

`errorString()` explains `Failed`, with the last line the server wrote to stderr.
The client does not restart a server by itself. After a failure, call `start()`
again. `NotResponding` ends with the next message from the server.

The stderr output of servers is in the app log if `QT_LOGGING_RULES` contains
`aiditor.lsp.debug=true`.

## Sandbox

A server reads project files that may come from anyone, so it runs in the same
`bwrap` sandbox as a plugin, with fewer rights:

- No network.
- The project folder is read-only. All of it can be read, also secret files such as
  `.env`.
- The home folder is empty. Of the system, it can only read program folders such as
  `/usr` and `/opt`, and a few files in `/etc`.
- It gets the same few environment variables as a plugin.
- A server or toolchain outside the system directories, e.g. in the home folder,
  needs its folder in `readOnlyPaths`. The paths the user allows for plugins do
  not apply. AIditor adds the program itself and, for a server in a Python virtual
  environment, that environment. Anything else, e.g. `~/.nvm` for a server on
  Node.js, has to be added in the settings.

A server cannot store an index in the project. Files in its home folder are gone
when it ends.

Without `bwrap` the client ends in `Failed`. `sandboxed = false` in the
`LspServerConfig` starts the server without protection. Only tests do this; other
code must ask the user first.

## Limits

- Servers are not told when a file is saved, so checks they only do then are missing.
- Completion inserts plain text only: no snippets, no edits elsewhere in the file and
  no server commands. An item replaces the range the server named, else the part of
  the word before the caret, in one undo step. A list holds at most 200 items and is
  not asked for again while typing, also if the server said it was incomplete. An
  answer for an older text is dropped; if the list is still wanted, the editor asks
  once more.
- Not supported: rename, formatting, changed settings, progress.
- Only local files: locations with other URIs are left out.

`tst_lspclient` tests the client, `tst_codemarks`, `tst_languagefeatures` and
`tst_completion` test the rest, see [testing](../testing.md).

## Dependencies

The client adds no library: `QProcess` and `QJsonDocument` from Qt Core are enough for
the few messages it needs. A general LSP library would add code for a protocol that
is mostly not used here.

These programs are only needed at run time, and the editor works without them:

| Program | Why |
|---|---|
| `bwrap` (Bubblewrap) | The sandbox, already used for plugins |
| A language server | Installed by the user. AIditor does not contain or download one. |
