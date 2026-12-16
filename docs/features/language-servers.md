# Language servers

`src/lsp/` is a client for the
[Language Server Protocol](https://microsoft.github.io/language-server-protocol/).
It needs only Qt Core. **The editor does not use it yet:** no server is configured
and nothing is shown.

| Part | Job |
|---|---|
| `LspClient` | One server process, its open documents and the requests |
| `LspFrameParser` | Internal: splits the output of the server into messages |
| `LspTypes.h` | Plain structs for results: position, location, hover text, diagnostic, error |

## Use

1. Fill an `LspServerConfig` with the command and the project folder, create an
   `LspClient` and call `start()`.
2. Report documents with `openDocument()`, `changeDocument()` and
   `closeDocument()`. This works in every state: the client keeps the documents
   and sends them when the server is ready, also after a restart.
3. Ask with `hover()`, `definition()` and `references()`. Each calls its handler
   exactly once, with a result or an `LspError`, and never before the call returns.
4. Show `diagnosticsPublished()`. Each signal replaces the earlier diagnostics of
   that file. Diagnostics for an older version of the text are dropped.

Positions count lines and UTF-16 units from 0, like a `QString` index in a line.
Each change sends the whole text, so the caller should collect fast typing
before it calls `changeDocument()`.

## When the server fails

The client never waits for the server. Problems show up in `state()`:

| Problem | State | Open requests |
|---|---|---|
| Program missing, does not start, or no answer to `initialize` in 30 s | `Failed` | – |
| Exit, crash or invalid output | `Failed` | Fail with `Stopped` |
| More than 64 MB of input left unread | `Failed` | Fail with `Stopped` |
| No answer to a request in 10 s | Same state, or `NotResponding` if the server sent nothing at all | That one fails with `Timeout` |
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
- The project folder is read-only, the home folder is empty.
- It gets the same few environment variables as a plugin.
- A server or toolchain outside the system directories, e.g. in the home folder,
  needs its folder in `readOnlyPaths`. The paths the user allows for plugins do
  not apply.

A server cannot store an index in the project. Files in its home folder are gone
when it ends.

Without `bwrap` the client ends in `Failed`. `sandboxed = false` starts the server
without protection; the caller must ask the user first.

## Limits

- Not supported: completion, rename, formatting, changed settings, progress. Requests from
  the server are answered with "method not found".
- Only local files: locations with other URIs are left out.

`tst_lspclient` tests the client, see [testing](../testing.md).
