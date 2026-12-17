# Plugins

A plugin is a folder with a `plugin.json` and a program. The program runs as a
process of its own and exchanges JSON-RPC messages with AIditor, one JSON object
per line, on stdin and stdout.

| Topic | Page |
|---|---|
| Methods, errors, limits and paths | this page |
| What the core puts into a package | [AI actions](ai-actions.md#package) |
| How to write a plugin for another AI vendor | [AI actions](ai-actions.md#writing-a-second-transport) |
| Rights in `plugin.json`, network, the dialog | [Plugin rights](plugin-permissions.md) |
| Diff and approval of suggested changes | [Suggested changes](suggested-changes.md) |

## Installing

**Plugins > Install plugin…** (also in **Settings > Plugins**) copies the chosen folder to
`~/.config/AIditor/plugins/<id>` (`PluginInstaller`). If that plugin is installed
already, AIditor asks before it replaces it.

- The folder may contain only regular files and folders. A symbolic link (also to a folder or a
  broken one) or a special file such as a FIFO, socket or device refuses the whole install. The
  message names the entry. `plugin.json` itself must be a regular file too.
- Hidden entries (names that start with `.`) are not copied, but checked the same way.
- The copy goes into a hidden folder next to the target first. Only when every entry was copied
  and the copied `plugin.json` is valid with the same id does it take the place of the installed
  version, in one rename. If anything fails, the installed version stays as it was, and a running
  plugin starts again with it.
- A folder that is the installed plugin folder, lies inside it or contains it is refused. Picking
  the installed folder itself therefore changes nothing.
- This works on Unix only.

### Where AIditor looks

AIditor reads plugins from these folders. The first one with a given id wins.

1. The install folder, `~/.config/AIditor/plugins`
2. `plugins` next to the `AIditor` program, and `../plugins` from there
3. The folders in `AIDITOR_PLUGIN_PATH`, separated by `:`

The current folder is not searched, so a project opened from a terminal cannot bring a plugin
of its own.

## Methods

Requests from the plugin to the host:

| Method | Right | Parameters | Result |
|---|---|---|---|
| `editor.activeFile` | `editor.read` | none | `path`, `text` and `selection` of the active tab, empty if there is none |
| `editor.insert` | `editor.write` | `text` | `ok: true`, even if no tab is open or it is read-only and nothing was inserted |
| `ui.message` | `ui` | `text` | `ok: true`. Shows the text in the status bar for 5 seconds. |
| `assistant.toolCall` | depends on the tool | see below | `ok`, `code`, `text` |

They need an `id`. The host ignores a method of this table sent without one.

Notifications from the host to the plugin:

| Method | When | Parameters |
|---|---|---|
| `host.initialize` | The process has started | `hostVersion`, `projectRoot`, `permissions` |
| `assistant.setModel` | The user picks a model | `model` |
| `assistant.newSession` | The user starts a new conversation | none |
| `assistant.cancel` | The user presses Stop | `run`; none for `assistant.prompt` |

### Starting and project changes

AIditor starts the enabled plugins when its window is on screen and the last session or the files from
the command line are open. So the sandbox gets the right project folder, and the dialog for rights comes
after the window. A plugin keeps its folder until it ends. When the user opens another folder,
AIditor therefore stops each running plugin and starts it again with the new one. It stays enabled,
and the conversation with the assistant begins anew. If the folder changes again before that, the
plugin starts only once, with the last folder.

### Stopping a plugin

AIditor sends SIGTERM and does not wait, so the window stays usable. A plugin that still runs after
2 seconds is killed.

- Its runs end at once, and it gets no new ones. Open requests to it fail when the process has ended.
- If the user starts the plugin again before that, the new process starts after the old one has
  ended. The same happens when an installed plugin is replaced.
- Only closing AIditor waits: all plugins get SIGTERM together and share the 2 seconds.

### Assistant plugins

A plugin with the capability `assistant` appears in the assistant panel. The core
owns wording, context, memory and tools. The plugin is transport only: it sends a
finished package to its vendor and streams the answer back. A new vendor needs a
new plugin and no change in the core. `plugins/codeclaude` (the `claude` CLI) and
`tests/fixtures/plaintransport` (about 50 lines) are two examples.

```json
"assistant": { "protocol": 1, "workspace": "read", "tools": true }
```

| Field | Meaning |
|---|---|
| `protocol` | Must be `1` |
| `workspace` | `read`: the sandbox mounts the project read-only. `none` (default): not at all. |
| `tools` | The plugin can carry tool calls. Without it no tool is offered. Default `false`. |

With `ownTools` (a list that is not empty) or `ownMemory` (`true`) a plugin says that its vendor
has tools or a memory of its own. They give no right; the [memory](ai-memory.md) warns about
both. `conversations` and `ownInstructions` from the
[design](../design/ai-actions-and-memory.md#42-manifest) are allowed but not used yet.
A plugin without the `assistant` object gets the request `assistant.prompt` with
the typed `text` only, and no tools.

### assistant.run

The host sends this request. The plugin needs the right `assistant.context` for it.

| Field | Content |
|---|---|
| `protocol`, `run`, `conversation`, `action` | Version, ids and title of the run |
| `model` | Picked by the user; missing if the plugin decides |
| `instruction` | `system` for the system channel and `task` |
| `memory` | `included`, `omitted`, `text` |
| `context` | A list of items, each with `kind`, `path`, `lines` and the framed `text` |
| `tools` | The allowed tools, each with `name`, `description` and `inputSchema` |
| `output`, `limits` | Expected form of the answer, highest number of tool calls |

What the plugin does with it:

1. Pass `instruction.system` on as the system prompt.
2. Join `memory.text` (if `included`), each `context[].text` and `instruction.task`
   with one empty line each, in this order. That is the user message. Add nothing.
3. Offer `tools` to the model. Send each call as `assistant.toolCall`.
4. Stream the answer with the notification `assistant.delta` (`for`: id of the
   request, `text`) and finish with the result `{"text": ...}`.
5. After `assistant.cancel`, stop and answer with the error `-32000`, `cancelled`.

The tools end with the answer, with a cancel, when the plugin stops and when the
project changes. The notification `assistant.status` is optional: `models`, `model`,
`costUsd`, `turnCostUsd`, `contextUsed`, `contextWindow`, `sessionId`, `state`.

### CodeClaude

- The tools reach the CLI as an MCP server that runs inside the plugin. Only the
  tools of the package are allowed, and MCP servers from other settings are ignored.
- Of its own tools the CLI keeps `Read`, `Grep` and `Glob`, and only if the package
  offers `read_file`. It has no shell, no web and no direct write access.
- Its own memory is switched off with `CLAUDE_CODE_DISABLE_AUTO_MEMORY`.
- `~/.claude` is still writable for it, because the login is there.
- **The tests use a stand-in for the CLI.** The options were not tried with a real one.

### assistant.toolCall

```json
{
  "jsonrpc": "2.0", "id": 7, "method": "assistant.toolCall",
  "params": {
    "run": "r-1", "call": "c-1", "name": "read_file",
    "arguments": { "path": "src/main.cpp", "startLine": 10 }
  }
}
```

| Tool | Right | Arguments | Effect |
|---|---|---|---|
| `read_file` | `assistant.context` | `path`, optional `startLine`, `endLine` | Returns the text in an `<aiditor-context>` frame |
| `list_files` | `assistant.context` | optional `folder`, `glob` | Returns one path per line. `*` and `?` stay within a name, `**` crosses folders. |
| `propose_edit` | `assistant.edit` | `path` and either `edits` (list of `oldText`, `newText`) or `content` | Suggests a change. Writes nothing. |
| `memory_add` | `assistant.memory` | `text`, `scope` (`project` or `user`), `reason` | Suggests a note, or saves it in mode Auto |
| `memory_update` | `assistant.memory` | `id`, `version`, `text`, `reason` | The same with a new text for a note |
| `memory_archive` | `assistant.memory` | `id`, `version`, `reason` | The same with moving a note to the archive |

- A run belongs to one plugin and offers only the tools it was started with. It
  ends when the plugin stops or the project changes.
- A call with a known `call` id is not carried out again. It gets the first answer.
- An unknown argument is refused, not ignored.
- `read_file` reads the file on disk, without unsaved changes. `propose_edit` works on the text in the
  editor if the file is open, and says so if an edit does not match because of unsaved changes.
- A plugin that has seen web, MCP or shell output says so with
  `"outsideContent": {"seen": true}` in `params`. That holds for the rest of the run. The result of
  `assistant.run` can have the same object. The memory keeps it for the conversation.
- If the action may only change one file, `propose_edit` refuses all others.
- The memory tools are only offered for a [memory](ai-memory.md#modes) that is not off. The user
  alone sets its mode; a plugin has no method for it.

## Errors

A request the host does not carry out gets a JSON-RPC error:

| Code | Meaning |
|---|---|
| `-32601` | Unknown method |
| `-32602` | `run`, `call`, `name` or `arguments` is missing or malformed, or `outsideContent` is malformed |
| `-32001` | The user has not confirmed the right |
| `-32002` | There is no window, as with `AIditor --run-plugin` |
| `-32010` | The run is unknown, has ended or belongs to another plugin |
| `-32011` | The tool is unknown or not offered in this run |

A tool call that was carried out but failed has a normal result with `ok: false`.
`text` explains it to the model.

| `code` | Meaning |
|---|---|
| `invalid_arguments` | An argument is missing, unknown or has a wrong value, or the change has no effect |
| `path_refused` | The path is outside the project, in `.git`, may contain secrets or is not a file |
| `not_found` | There is no such file or folder |
| `not_allowed` | The file is not UTF-8 text, or nobody is there to review a change |
| `limit_reached` | One of the limits below |
| `edit_out_of_scope` | The action may not change this file |
| `edit_no_match`, `edit_ambiguous` | `oldText` is not in the file, or more than once |
| `memory_off` | The memory is off |
| `version_conflict` | The note has changed. `text` has the current version. |
| `looks_like_secret` | The note looks like a password or key |
| `rejected_before` | The user has rejected the same suggestion since the app was started |
| `store_unavailable` | The notes or their log cannot be written, or another window uses them |

On success `code` is `ok`, `suggested` for a change that waits for the user, `saved` for a note saved in
mode Auto, or `duplicate` for a note that exists already.

## Limits

| What | Limit |
|---|---|
| Line from the plugin | 16 MiB with its newline. A longer one is dropped with a warning in the log. After three in a row the plugin is stopped. |
| Tool calls in a run | 100 |
| Arguments of a call | 256 KiB |
| `read_file` | 2,000 lines and 64 KiB per call, files up to 8 MiB. A cut answer names the line to go on with. |
| `list_files` | 1,000 files, 50,000 entries looked at. The answer says if it was cut. |
| `propose_edit` | 100 edits per call, 20 files and 1 MiB of new text per run |
| Text and reason of a note | 600 and 200 characters |
| `call`, `glob` and the `id` of a note | 200 characters |

A dropped line gets no error: a request in it is not answered, and an answer in it
does not arrive.

There is no further limit for `editor.insert` and `ui.message`, and none for the number
of requests outside of a run.

## Paths

The host runs outside the sandbox, so it checks every path of a tool call
itself (`PathConfinement`, `AssistantTools`):

- Links and `..` are resolved as the system does it. The result must be the
  project folder or lie below it. An absolute path is fine if it does.
- What cannot be checked is refused: an empty or too long path, a link loop, a
  folder that cannot be read.
- `.git` is refused for all tools.
- `read_file` refuses files that may contain secrets, and `list_files` leaves them
  out: `.env`, `.env.*`, `.netrc`, `id_rsa`, `id_ed25519`, `*.pem`, `*.key`, and
  everything in `.ssh`, `.aws` and `.gnupg`. Upper and lower case do not matter.
  `propose_edit` takes only a complete new text (`content`) for them.
- Files are opened without following links, so a folder that is swapped for a
  link after the check does not lead out of the project. `list_files` leaves out
  links.
- Files in `.gitignore` are **not** left out.
- This works on Unix only. On other systems every path is refused.

**These checks cover tool calls only:**

- `editor.activeFile` returns whatever is in the active tab, also a `.env` or a
  file outside the project.
- A plugin **without** an `assistant` object gets the project folder with **read
  and write access**, without a right for it. It can read `.env` and change files
  without any approval.
- A plugin with `"workspace": "read"` can read every file of the project itself,
  also `.env`, but change none. With `none` it has no access at all. Granted paths
  do not open more of the project.
- The sandbox shows only the folder that is open. After a change the plugin
  [starts again](#starting-and-project-changes) with the new one.
- Folders the user adds under **Settings > Plugins > Additional allowed paths** are
  open to all plugins. Some folders are [refused](plugin-permissions.md#refused-paths).
- Without `bwrap` there is no sandbox at all, and the dialog warns about it. It
  [appears again](plugin-permissions.md#confirmation) if `bwrap` is missing later.

## Rights and approval

- The user confirms all rights in `plugin.json` before the first start, and again
  when a new version asks for more, the sandbox is missing, or the plugin's
  [folder or code](plugin-permissions.md#folder-and-code) has changed. The network right can
  name single hosts. A [proxy](plugin-permissions.md#network-proxy) enforces the list, but only with `bwrap`.
  See [Plugin rights](plugin-permissions.md).
- `propose_edit` never writes. The change appears as a diff, and **Accept** puts
  it in the editor, unsaved. If the file has changed since, nothing is applied.
  See [Suggested changes](suggested-changes.md).

## Tests

```sh
cmake --build build && ctest --test-dir build
```

| Test | Covers here |
|---|---|
| `tst_manifest` | Valid and invalid rights, refused paths, and that no right shares the network of the host |
| `tst_pluginsandbox` | The way of a plugin to the network: arguments for `bwrap`, relay and proxy. That a refused path keeps a plugin from starting. The project folder at launch and after a change |
| `tst_networkproxy` | Which hosts the proxy lets through |
| `tst_pathconfinement` | Links, `..`, absolute paths and other ways out of the project |
| `tst_plugininstaller` | Install and replace, refused links, special files and overlapping folders, and that a failed copy keeps the old version |
| `tst_dialogbuttons` | Install plugin in the window: the Replace question, and that a refused link or the installed folder itself leaves the installed version as it was |
| `tst_pluginhost` | Tools, errors, limits, runs, stopping and starting again, and the dialog for rights |
| `tst_editapproval`, `tst_diffpreview` | Approval of suggested changes |
| `tst_pluginprocess` | The JSON-RPC connection, the limit for a line, many lines at once, and stopping a plugin that ignores SIGTERM |
| `tst_aipackage` | `assistant.run` from the panel to two transports and back. That the panel stays as it is when the project changes |
| `tst_memorymodes` | Memory tools in each mode, and what the sandbox hides |

No test covers the errors `-32601` and `-32002`. `tst_manifest` only looks at the arguments for
`bwrap`. One case each of `tst_memorymodes` and `tst_pluginsandbox` starts a command in a real
sandbox, if the system allows one. None does so with a whole plugin. All tests are listed in [Testing](../testing.md).
