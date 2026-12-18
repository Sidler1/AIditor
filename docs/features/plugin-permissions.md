# Plugin rights

A plugin states in its `plugin.json` what it wants to do. The user confirms
these rights before the plugin starts, and the host refuses requests for anything
else. Access to the project folder is a right only for plugins with an `assistant`
object (`workspace`). All others can read and write it, see [Plugins](plugins.md#paths).

```json
{
  "permissions": ["assistant.context", "assistant.edit"],
  "network": { "hosts": ["api.example.org", "example.org:8443"] },
  "paths": ["~/.config/example:ro"]
}
```

## Permissions

| Name | Allows | Host methods |
|---|---|---|
| `editor.read` | Read the active file, its path and the selection | `editor.activeFile` |
| `editor.write` | Insert text in the active editor | `editor.insert` |
| `ui` | Show messages in the status bar | `ui.message` |
| `assistant.context` | Receive the prompt with its context, read project files in a run | `assistant.run`; `assistant.toolCall`: `read_file`, `list_files` |
| `assistant.edit` | Suggest changes, which the user reviews | `assistant.toolCall`: `propose_edit` |
| `assistant.memory` | Get notes of the [memory](ai-memory.md) and suggest some, if the user switches it on | `assistant.toolCall`: `memory_add`, `memory_update`, `memory_archive` |

A plugin with an `assistant` object may not ask for `editor.read` or
`editor.write`.

## Network

| `network` | Meaning |
|---|---|
| missing or `false` | No network |
| `{"hosts": [...]}` | These 1 to 20 hosts. Full names in lower case, port 443 if none is given. No wildcards, no IP addresses, no `localhost`. |
| `true` | Every host. Not allowed with an `assistant` object. |

With `"userHosts": true`, `hosts` may be empty. It is meant for hosts the user
adds in the settings. That setting does not exist yet, so it gives no access.

No plugin sandbox shares the network of the host: `bwrap` gets `--unshare-all`, and with a
network right also `--unshare-net` by name. The only way out is the proxy below, which checks
each host. [Limits](#limits) names the exceptions.

### From the plugin to the proxy

| Part | Where | Job |
|---|---|---|
| `HTTPS_PROXY`, `HTTP_PROXY` | in the sandbox | Point to `http://127.0.0.1:3128`, also in lower case. `NO_PROXY` is empty. |
| `aiditor-netbridge` | in the sandbox | Passes connections from there to the Unix socket. Starts the plugin and ends with it. |
| Unix socket | mounted into the sandbox | In a folder of its own in `XDG_RUNTIME_DIR`, which only the user can open |
| `NetworkProxy` | in AIditor | Checks the host and connects |

- The relay is needed because HTTP clients cannot use a proxy on a Unix socket. It checks
  nothing, so a plugin gains nothing by going around it. It must lie next to the `AIditor` program.
- A program that ignores the proxy variables has no network. Names cannot be looked up in the
  sandbox, and there is no connection to services on this machine.
- Every plugin process has a proxy of its own, which ends with it. If the proxy cannot start,
  the plugin does not start.

### Network proxy

`NetworkProxy` (`src/plugins/NetworkProxy.h`) follows
[the guardrails design](../design/ai-threat-model-budget-guardrails.md), section 4.4. It is an
HTTP proxy on a Unix socket that only the user can open, and runs on a thread of its own.

| Request | Answer |
|---|---|
| `CONNECT` to a host and port in the list, in upper or lower case | `200`, then a tunnel |
| Any other host, port or notation, also every IP address | `403` |
| A listed host whose addresses are all on this machine or in a private network | `403` |
| A listed host that is not found or cannot be reached | `502` |
| Any method but `CONNECT`, so also plain HTTP | `405` |
| Malformed / head over 8 KiB | `400` / `431` |
| More than 64 connections at once | `503` |

With `"network": true` every host, port and IP address counts as listed. Local addresses are
refused all the same.

The proxy resolves the name itself and connects to exactly the address it checked. Every
refusal is a line in the log.

### Limits

- **Without `bwrap` the list is not enforced,** and the dialog says so.
- A Unix socket in a granted path leads around the proxy. AIditor refuses the
  [usual folders](#refused-paths) for sockets. It does not look for sockets elsewhere, for example
  in `/tmp` or in the home folder. The project folder and the folder of the plugin are not checked.
- The proxy sees names, not content: a listed host can still receive whatever the plugin can read.

CI [enforces the check in a real sandbox](../testing.md#sandbox-in-ci).

## Refused paths

No plugin gets `/run`, `/var/run` or the folder in `XDG_RUNTIME_DIR`, because sockets there lead
around the proxy. This also covers everything in them, every folder around them (`/var`, `/`) and
links to any of these. A path must be absolute or start with `~/`.

| Where the path comes from | What happens |
|---|---|
| `paths` in `plugin.json` | The manifest is [invalid](#invalid-manifests) |
| `paths`, but it became a link only after the manifest was read | The plugin does not start |
| **Settings > Plugins > Additional allowed paths** | No plugin starts until the path is removed there |

The log and the message name the path and the reason. The last two checks need `bwrap`: without it
nothing is mounted, and a plugin sees all files of the user. Building the sandbox checks each path
once more and leaves out a refused one, with a line in the log.

The socket of the plugin's own proxy also lies in `XDG_RUNTIME_DIR`. AIditor mounts it itself, so
the check does not apply to it. The check also does not apply to the folders that
[language servers](lsp.md#sandbox) may read.

## Confirmation

- The dialog lists every permission, path and host on a line of its own. The user
  allows all of them or the plugin does not start.
- The answer is stored in the settings under `plugins/<id>/approvedPermissions`.
  Each host is one entry, `network:<host>:<port>`. Read access to the project is
  `workspace:read`.
- If a manifest asks for something that is not stored, the dialog appears again
  and marks the new lines. An old approval of the whole network does not cover a
  host list.
- `plugins/<id>/approvedWithoutSandbox` stores whether `bwrap` was missing when the
  user answered. Without `bwrap` only such an answer counts. Otherwise the dialog
  appears again with the warning that the plugin runs without a sandbox, also for
  a plugin without any rights, and the plugin does not start if the user declines.
  An approval from before this entry counts as given with a sandbox.
- An answer given without `bwrap` stays valid when `bwrap` is back. The plugin then
  starts in the sandbox.
- A running plugin keeps the rights it was started with. Changing its manifest
  has no effect until the next start, which asks.
- A host method without its right gets the JSON-RPC error `-32001`.

### Folder and code

An answer counts only for the plugin's folder and the code in it. With the rights, AIditor
stores:

| Key | Value |
|---|---|
| `plugins/<id>/approvedFolder` | The plugin's folder, with links resolved |
| `plugins/<id>/approvedFingerprint` | A SHA-256 over the name, size and SHA-256 of every file in the folder, hidden ones too, and the target of every link (`src/core/Fingerprint.h`) |

At every start AIditor reads the folder again, before the dialog. A change made while AIditor
runs therefore counts, and a change made while the dialog is open asks at the next start. The
dialog appears again with the reason as a warning under the title, in this order:

| Case | Text in the dialog |
|---|---|
| The approval is from before these keys | *This approval is from an older version of AIditor, which did not record the code of the plugin.* |
| The plugin with this id lies in another folder | *The plugin was found in another folder: \<folder\>* |
| The fingerprint cannot be made: a link leads out of the folder, or a file cannot be read or is not a normal file, such as a pipe | *The code of this plugin cannot be checked, for example because a link leads out of its folder. AIditor asks at every start.* |
| A file was added, removed, renamed or changed, also `plugin.json` | *The code of this plugin has changed.* |

- If only the folder or the code is new, the dialog looks like the one at a first start
  (*Enable \<name\>?*) and marks no line as new. If rights are new as well, it marks them.
- *Allow and start* stores the rights with the current folder and fingerprint. *Cancel* stores
  nothing, and the next start asks again.
- An old approval asks once. After *Allow and start* it is stored with folder and fingerprint,
  and the next start asks nothing. The very first start of a plugin shows no reason.
- A fingerprint that cannot be made is stored empty, so such a plugin asks at every start.
- Files Python writes when it runs do not count: `__pycache__`, `*.pyc` and `.pytest_cache`,
  also inside a folder with such a name. A normal run of a Python plugin therefore does not ask.
  Such a name is still checked: a link with it that leads out of the folder, or a pipe or other
  file that is not a normal file, makes the check fail as under any other name.
- A plugin without rights asks nothing in a sandbox, so its code is not checked there.

Limits of the check:

- The folder alone is checked, not a program outside it that the plugin starts, such as the
  `claude` CLI of `codeclaude`.

AIditor no longer looks for plugins in `plugins` of the current folder, so a project opened from
a terminal cannot bring a plugin of its own. For development, put the folder that holds the
plugin into `AIDITOR_PLUGIN_PATH`. [Where AIditor looks](plugins.md#where-aiditor-looks) lists
all folders.

## Revoke and uninstall

**Settings > Plugins** shows under each plugin the rights the user allowed, one line each in
the words of the dialog (for example *• Show messages in the status bar*), or *No rights
approved*. Below are two buttons:

- **Take back rights** can be clicked only while an approval is stored. It stops the plugin,
  unticks its box and deletes the approval. The list then reads *No rights approved*. The plugin
  is not started with AIditor any more, and the next time the user enables it the dialog asks
  again as on a first start (*Enable \<name\>?*). Other plugins keep their rights.
- **Remove…** is shown only for a plugin in the [install folder](plugins.md#installing), the
  folder **Install plugin…** copies to. Plugins found elsewhere, for example through
  `AIDITOR_PLUGIN_PATH`, have no such button. It asks *Remove the plugin "\<name\>"? Its folder
  is deleted: \<folder\> Its memory stays.* with **Remove** and **Cancel**. Cancel is the
  default, so Enter keeps the plugin. After **Remove** the row stays disabled until the plugin
  has ended and its folder is gone, then disappears, and the Plugins menu is rebuilt. Its
  folder and its settings keys are deleted; its memory settings (`plugins/<id>/memory`) and its
  [memory](ai-memory.md) notes stay. If it fails, a message says why.

The `PluginHost` functions behind them:

- `approvedRightsText(id)` lists the stored rights in the words of the dialog
  (`PermissionDialog::describeGrant`).
- `revokeApproval(id)` stops the plugin and removes `approvedPermissions`,
  `approvedWithoutSandbox`, `approvedFolder`, `approvedFingerprint` and `enabled`. A plugin
  that is still ending gets no right, and the next start asks as on a first start.
- `uninstall(id, onDone)` works only for a plugin whose folder lies directly in the
  [install folder](plugins.md#where-aiditor-looks), with links resolved; `isRemovable(id)`
  tells. A folder that is a link is refused, also one that leads to another folder in it.
  It stops the plugin and waits for its process to end (a plugin that does not end in time is
  killed), checks the folder again, removes every key under `plugins/<id>` except
  `plugins/<id>/memory`, and deletes the folder. Links in the folder are removed, not followed.
  The notes in the memory stay. `onDone` gets an empty text, or what went wrong for the user.
  The plugin cannot start while this runs.

## Invalid manifests

A manifest with an unknown permission, an invalid host, an unknown key in
`network`, an invalid value in `assistant`, a [refused path](#refused-paths) or a list of the wrong
type is refused as a whole. The log names the reason, and so does the message when the user
installs the plugin.
