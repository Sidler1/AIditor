# Testing

Configure once, then build and run all tests:

```sh
cmake -S . -B build -G Ninja
cmake --build build && ctest --test-dir build
```

The tests need Qt 6.5 or newer with the Qt Test module, and Python 3. They need
no display: the Qt tests run with `QT_QPA_PLATFORM=offscreen`, which
`tests/CMakeLists.txt` sets. Add `--output-on-failure` to `ctest` to see
the output of failing tests.

To run one test and see its output:

```sh
ctest --test-dir build -R tst_pluginprocess --output-on-failure -V
```

## CI

`.github/workflows/ci.yml` runs on every push and pull request, on Ubuntu 26.04. Ubuntu 24.04 has
only Qt 6.4. The workflow installs the packages, checks the [sandbox](#sandbox-in-ci), configures and
builds as above, and then runs:

```sh
QT_QPA_PLATFORM=offscreen ./build/AIditor --version
AIDITOR_REQUIRE_SANDBOX=1 QT_QPA_PLATFORM=offscreen ctest --test-dir build --output-on-failure
```

- The first command checks that the app starts without a display. It is not a `ctest` test.
- The second one runs all [registered tests](#registered-tests). `tst_codeclaude`, the Python test
  of the plugin, is one of them, so it has no step of its own.
- `libtree-sitter-dev` and `pkg-config` are installed for the tests that need a grammar, and
  `bubblewrap` for those that use a real sandbox.

### Sandbox in CI

Five cases use a real sandbox. `realSandboxHidesMemoryAndSettings` and `realSandboxHidesRecoveryCopies`
in `tst_memorymodes` and `realSandboxReachesOnlyListedHosts` in `tst_pluginsandbox` start a plugin in it,
`realSandboxKeepsFiltersIn` and `realSandboxFollowsGitFile` in `tst_gitstatus` start git. CI does not
pass without a sandbox:

1. If Ubuntu restricts user namespaces, the workflow turns `kernel.apparmor_restrict_unprivileged_userns`
   off. This affects only the runner.
2. A step of its own runs `bwrap --unshare-all --ro-bind / / true`. If that fails, the job ends
   with an error before it builds.
3. `AIDITOR_REQUIRE_SANDBOX=1` is set for `ctest`. With this variable (any value but an empty one) the five
   cases fail with the reason if `bwrap` is missing or may not create a sandbox. Without it they are
   [skipped](#skipped-cases). The check is `NEEDS_REAL_SANDBOX()` in `tests/RealSandbox.h`.
4. After the tests, a step prints the result lines of the five cases, because `ctest` does not show
   them for a test that passed.

The variable does not change skips for another reason, such as no Python 3, no `git` or no Unix sockets.
Step 4 shows `SKIP` if `git` or Unix sockets are missing.

## Registered tests

`tests/CMakeLists.txt` registers these tests with `ctest`, `tst_aieval` through
`tests/eval/CMakeLists.txt`. `ctest --test-dir build -N` lists them.

| Test | Source | Covers |
|---|---|---|
| `tst_manifest` | `tests/tst_manifest.cpp` | Which plugin ids are safe to install, which rights and [paths](features/plugin-permissions.md#refused-paths) a manifest may ask for, and that no right shares the network of the host |
| `tst_encoding` | `tests/tst_encoding.cpp` | Encodings, line endings and large files in the editor; in a file with [mixed line endings](features/editor.md#line-endings) untouched lines keep theirs on save (also a lone CR), new and changed ones get the most frequent, LF or CRLF from the status bar converts all, and the status bar shows `Mixed` |
| `tst_search` | `tests/tst_search.cpp` | Find and replace in the editor, and the find bar with two editor groups: only its group shows matches, closing it leaves no marks, F3 still works |
| `tst_findinfiles` | `tests/tst_findinfiles.cpp` | [Search across project files](features/search.md): binary and `.git` files skipped, case, a sorted and stable order, [excluded folders](features/search.md#excluded-folders) not entered (counted folders), the toggle of the panel and its summary, and the list in the settings and the settings dialog |
| `tst_projectfileindex` | `tests/tst_projectfileindex.cpp` | The file list behind [Go to file](features/command-palette.md#files): `.git`, excluded folders and linked folders left out, hidden files in, on a worker thread, the cap of the list, a cancelled, superseded and destroyed listing that reports nothing, the ranking (kinds, case, recent first, limit) and `name:42` |
| `tst_commandpalette` | `tests/tst_commandpalette.cpp` | [Go to file and the command palette](features/command-palette.md): recent files at once and the rest when the listing ends, the folder beside the name and its color from the theme, the files listed again on opening, `>`, Ctrl+P and Ctrl+Shift+P switching modes, `name:42` choosing a line, another project's files dropped; in the main window the menu entries, their keys and the Keyboard page, the toolbar box, Reopen closed tab in the File menu, on the Keyboard page and in the palette with Ctrl+Shift+T still working, a file opened at line 42, and no recent paths or "Clear list" among the commands |
| `tst_explorerrename` | `tests/tst_explorerrename.cpp` | [Renaming](features/explorer.md#renaming) in the Explorer of the main window, through its menu and dialog: a file with unsaved edits keeps them and its undo history, takes the new language and saves only under the new name; a folder with two open files moves both tabs, and the session, Recent files and file watch follow |
| `tst_explorerdelete` | `tests/tst_explorerdelete.cpp` | [Deleting](features/explorer.md#deleting) in the Explorer through its menu and questions, with HOME and XDG_DATA_HOME in a temporary folder: a file, a hidden file and a folder go to that trash after one question, Cancel keeps the file, and when the trash fails a second question comes, whose Cancel keeps the folder and whose Delete Permanently removes it |
| `tst_explorercontext` | `tests/tst_explorercontext.cpp` | [Rename and Delete when the entry changes meanwhile](features/explorer.md#when-the-entry-changes-meanwhile), with HOME and XDG_DATA_HOME in a temporary folder: a file removed while the menu is open, a folder replaced by a new file in its row (Delete and Rename) or by a file of the same name, a file removed while the first or second delete question or the rename dialog is open, all with a message and nothing else touched; a new name taken while the rename dialog is open, also by a broken link; a normal rename and delete of a file and a folder |
| `tst_explorerhidden` | `tests/tst_explorerhidden.cpp` | [Hidden files](features/explorer.md#hidden-files) in the Explorer: dotfiles and dot-folders listed, `.git` never (the folder at the top and in a nested repository, the file of a worktree), a folder opened inside `.git` shows its files, a `.gitignore` made with New file… appears, a hidden folder renamed through the menu, and Reveal finds a hidden file but nothing in `.git` |
| `tst_navigationhistory` | `tests/tst_navigationhistory.cpp` | The places of back and forward navigation, without a window: back and forward in order, a jump of a few lines that replaces the last place, at most 50 places, a new jump after going back that drops the places ahead, places in a deleted file or folder skipped, both ways kept when the place the user is at (also the oldest) is deleted, a renamed file or folder followed, and lines that move with edits |
| `tst_gobackforward` | `tests/tst_gobackforward.cpp` | [Back and forward](features/editor.md#back-and-forward) in the main window: a search hit, a reference and (with `tests/fixtures/fake_lsp_server.py`, skipped without Python 3) a definition from one file to another, a jump to the next problem and Go to line through its dialog, each back and forward again, also with the keys; typing records nothing; the Edit menu entries with both keys, disabled without a place, in the command palette only when enabled and on the Keyboard page; a closed file opened again, a deleted file skipped, a renamed file followed, and a place that moves with lines inserted above it, by typing and by a reload from disk |
| `tst_settings` | `tests/tst_settings.cpp` | Saved keyboard shortcut overrides |
| `tst_settingsjson` | `tests/tst_settingsjson.cpp` | The [JSON of the settings](features/dialogs.md#settings-as-json): what is refused and at which line and column, and that the dialog stays open and saves nothing until the text is valid |
| `tst_settingsplugins` | `tests/tst_settingsplugins.cpp` | The Plugins page of the settings with running fake plugins: [approved rights, Take back rights and Remove…](features/plugin-permissions.md#revoke-and-uninstall), and no Remove for a plugin outside the install folder |
| `tst_gitstatus` | `tests/tst_gitstatus.cpp` | [Git status](features/git-status.md): parsing of fixed `git status` output (names, renames, branch), with a real git the colors (also of a hidden file) and the branch of the Explorer, also for a subfolder or a link, and the sandbox: its arguments, no git without it, and filters of a hostile project |
| `tst_pathconfinement` | `tests/tst_pathconfinement.cpp` | Keeping plugin paths inside the project |
| `tst_networkproxy` | `tests/tst_networkproxy.cpp` | The [proxy for host lists](features/plugin-permissions.md#network-proxy): listed and unlisted hosts, names that lead to local addresses, malformed requests, and the tunnel |
| `tst_pluginsandbox` | `tests/tst_pluginsandbox.cpp` | The [way of a plugin to the network](features/plugin-permissions.md#from-the-plugin-to-the-proxy): arguments for `bwrap`, the relay `aiditor-netbridge`, and the proxy that starts and ends with a plugin. Also that [refused paths](features/plugin-permissions.md#refused-paths) from the manifest or the settings keep a plugin from starting, and which [project folder](features/plugins.md#starting-and-project-changes) a plugin gets at launch and after a change |
| `tst_pluginhost` | `tests/tst_pluginhost.cpp` | The assistant API of the plugin host (`assistant.toolCall`), [stopping](features/plugins.md#stopping-a-plugin) a plugin and starting it again, also when the project changes, and the rights the user confirms |
| `tst_plugininstaller` | `tests/tst_plugininstaller.cpp` | [Installing](features/plugins.md#installing) a plugin: install and replace, refused links and special files (also hidden ones and a linked `plugin.json`), refused overlapping folders, and that a failed copy keeps the old version |
| `tst_editapproval` | `tests/tst_editapproval.cpp` | Holding, accepting and rejecting suggested changes, conflicts, and the line diff |
| `tst_diffpreview` | `tests/tst_diffpreview.cpp` | The panel for suggested changes and the way of an accepted change into the editor |
| `tst_assistantstream` | `tests/tst_assistantstream.cpp` | [Streamed answers](features/ai-actions.md#streamed-answers): pieces of any size look like the whole text, finished blocks stay, updates at most every 50 ms, and all text is shown when a turn ends, fails or is stopped |
| `bench_editor` | `tests/bench_editor.cpp` | Time limits for search, typing, bracket matching, syntax colors, diagnostics and typing with an open completion list of 200 items in a 200,000-line file, without an assistant ([limits](features/ai-actions.md#guardrails)) |
| `bench_assistant` | `tests/bench_assistant.cpp` | Time limits for typing in a 200,000-line file while a plugin streams an answer of 64 KiB ([limits](features/ai-actions.md#guardrails)) |
| `tst_treesitter` | `tests/tst_treesitter.cpp` | The [syntax layer](features/syntax.md): highlighting, functions and classes, parsing after a change and on a worker thread |
| `tst_editorsyntax` | `tests/tst_editorsyntax.cpp` | [Colors in the editor](features/syntax.md#colors-in-the-editor): before and after a parse, after changes, only in visible lines, and without a grammar |
| `tst_highlight_markup` | `tests/tst_highlight_markup.cpp` | [Markdown, YAML, HTML and CSS](features/syntax.md#markdown-yaml-html-and-css): which files they get, their colors, fenced code and block comments over several lines, the `#` comment of YAML, no marker for HTML and CSS, and the language box and Toggle line comment in the window |
| `tst_highlight_rust` | `tests/tst_highlight_rust.cpp` | [Rust](features/syntax.md#rust): `.rs` files, colors of a sample with lifetimes, chars, raw strings, numbers and attributes, comment markers inside strings and chars, block comments and raw strings over several lines, a nested block comment ending at its first `*/`, the `//` marker, and Toggle line comment in the window for Rust and YAML (enabled) and Markdown (disabled) |
| `tst_editorgutter` | `tests/tst_editorgutter.cpp` | [Line numbers](../DESIGN.md#83-editor-island) with the real stylesheet, on the painted pixels: on the baseline of their code line and in its size at zoom 0 and +14, and five digits not cut |
| `tst_editorindent` | `tests/tst_editorindent.cpp` | [Indentation](features/editor.md#indentation): Python `if x:`, Enter, a line, Enter and Tab give only spaces; Enter after `{` in a file indented with tabs gives tabs; Makefiles get a tab even with spaces on; a file without indentation follows the setting for Tab, Tab behind text and a selection; Enter at column 0, inside the indent, behind it and in the text, with spaces and with tabs, copies only the indent before the cursor; `{|}` and Enter over a selection; Tab and Shift+Tab on one and on two whole lines, top down and bottom up, leave out the line the selection reaches at its start; a clear file style wins over the setting; the override and its signal |
| `tst_editorreload` | `tests/tst_editorreload.cpp` | [Reload from disk](features/editor.md#reload-from-disk): one undo step back to the text before, unmodified after the reload and modified after undo; a change on disk of a clean file; undo after "Reload" in the main window's question gives the edits back, as the question says; the cursor and the view stay on its line with lines added, removed and changed above it and changed below it; large-file mode and text that is not valid UTF-8 (and back) load anew without undo; line endings, BOM, indent style and Python colors follow |
| `tst_editorexternal` | `tests/tst_editorexternal.cpp` | [A deleted file that comes back](features/editor.md#a-deleted-file-that-comes-back): a deleted file keeps its text, counts as modified and has its folder watched; created again with the same and with other content, unedited (reload), edited before or while it was missing (asks, edits kept), and edited and undone (reload); the file watch is back afterwards; its folder deleted and created again; Save while it is missing. [Saving over a file that changed on disk](features/editor.md#saving-over-a-file-that-changed-on-disk): Save refuses a change nobody noticed until told to overwrite, also for a file back after it was deleted with the same bytes, and Save As checks only the tab's own path |
| `tst_recoverystore` | `tests/tst_recoverystore.cpp` | [Recovery copies](features/editor.md#recovery-copies): the folder in the app data, write, list and remove, the size limit in UTF-8 bytes, modes 0700 and 0600, and ownership: the copies of a live window or of another running process are not listed, those of a window that is gone or of a crashed process (stale lock) are, once |
| `tst_recoveryrestore` | `tests/tst_recoveryrestore.cpp` | [Recovery copies](features/editor.md#recovery-copies) in the main window: a second process edits a file and an untitled tab, is killed once both copies are written (at least 2 s after the last key) and a new window restores them as unsaved changes without writing the file; a file changed on disk since is named in the question and the status bar and not written; Discard deletes the copies; the copies go when a tab is closed, the window closes normally, the tab is saved or undo takes it back to the file |
| `tst_indentwidth` | `tests/tst_indentwidth.cpp` | [Indentation](features/editor.md#indentation), the width of a level of spaces: C files indented by 2, 4 and 8, Python, YAML and text find their width, also with lines of only whitespace in between; aligned continuation lines and block comments do not change it; no step, a tie, only steps of one or over 8 keep the tab width; a changed tab width does not overrule it, a choice for the file does; Enter after `  if (a) {` gives 4 spaces, Tab 2 and Shift+Tab removes 2; a file with tabs is unchanged; a reload finds the width again; the status bar shows `Spaces: 2`, and its `Spaces: 8` stays over a reload |
| `tst_statusindent` | `tests/tst_statusindent.cpp` | [Indent in the status bar](features/editor.md#indent-in-the-status-bar) of the main window: hidden without a file; `Spaces: 4` for a Python file and `Tabs` for a Makefile, following tab changes; a click opens the menu (Tabs, Spaces 2/4/8), whose choices change Tab in that file only; the setting and tab width reach it through `indentStyleChanged()`, and a width of 3 checks no menu entry. The [path in the status bar](features/editor.md#path-in-the-status-bar): hidden on the welcome page and while a status message (a reload from disk, a later message) shows, also across a tab change; back with the current tab's path when the message ends |
| `tst_linecomment` | `tests/tst_linecomment.cpp` | [Line comments](features/editor.md#line-comments): `//` and `#` in and out again for C, C++, JavaScript, TypeScript, Python and CMake; the smallest indent, empty lines, a selection that ends at the start of a line, removing one space after the marker, mixed lines, tabs, one undo step, the selection after it; nothing in JSON, plain text and read-only files. In the main window: the Edit menu entry with Ctrl+/, the command palette and the Keyboard page, and that it is disabled without a marker, following tab changes and the language box |
| `tst_pluginprocess` | `tests/tst_pluginprocess.cpp` | JSON-RPC between the host and a plugin process, the limit for a line, many lines at once, also when the plugin ends, and [stopping](features/plugins.md#stopping-a-plugin) without blocking |
| `tst_lspclient` | `tests/tst_lspclient.cpp` | The [client for language servers](features/lsp.md): message framing, requests, completion (items, the cap of 200, trigger characters, late answers), diagnostics, sandbox arguments and servers that fail |
| `tst_codemarks` | `tests/tst_codemarks.cpp` | [Language features](features/lsp.md) without a server: UTF-16 positions, problems that move with the text, tooltips, and the choice of a server |
| `tst_languagefeatures` | `tests/tst_languagefeatures.cpp` | [Language features](features/lsp.md) in the main window: problems, hover, definition, references, late answers, the text after a reload from disk, a document renamed by save as or in the [Explorer](features/explorer.md#renaming), and the editor without a server or with a failed one |
| `tst_completion` | `tests/tst_completion.cpp` | [Completion](features/lsp.md) in the main window: Ctrl+Space and trigger characters, the keys of the list, filtering without asking the server, a late answer dropped, the server's range replaced in one undo step, and the editor without completion |
| `tst_structuredcontext` | `tests/tst_structuredcontext.cpp` | The [structured context](features/structured-context.md): all parts together, and what is left without a server or a grammar |
| `tst_actions` | `tests/tst_actions.cpp` | [AI actions](features/ai-actions.md): layers, reset, checks, preview, export and import |
| `tst_actionsui` | `tests/tst_actionsui.cpp` | [AI actions](features/ai-actions.md) in the window: entries of the context menu and the command palette, settings page, import dialog |
| `tst_dialogbuttons` | `tests/tst_dialogbuttons.cpp` | [Dialogs](features/dialogs.md): English standard buttons on a simulated German desktop, and the questions for unsaved changes, files changed on disk, deleting a file and replacing a plugin, and the question about [unsaved changes kept after a crash](features/editor.md#recovery-copies) (Discard and Restore, Restore the default). Also the reason when a plugin is not installed, and that a link in the plugin folder or picking the installed folder itself leaves the installed version as it was. Save over a file changed on disk: the question, Cancel as default, Enter and Escape, Reload (undo gives the edits back) and Overwrite; Save all names the skipped file without asking |
| `tst_hinttext` | `tests/tst_hinttext.cpp` | [Hint text](../DESIGN.md#33-text-tiers) with the real stylesheet: one gray, its contrast on dialog and panel, and no label in the color of code comments |
| `tst_docktitlebar` | `tests/tst_docktitlebar.cpp` | The [title row of a panel](../DESIGN.md#82-tool-windows-dock-islands) with the real stylesheet: 28 px with its title and hide button, no space while compact, both ways. In the main window the Search panel starts right below the Explorer\|Search switcher, and gets its title row back when shown alone |
| `tst_contextbuilder` | `tests/tst_contextbuilder.cpp` | The [context of a run](features/ai-actions.md#context-within-a-budget): budget, what is left out first, local checks, and what is left without a server or a grammar |
| `tst_aipackage` | `tests/tst_aipackage.cpp` | The [package](features/ai-actions.md#package) for assistant plugins: contents, limits, rights, and its way through two transports. Also that the panel stays as it is when the [project changes](features/plugins.md#starting-and-project-changes) |
| `tst_refactorflow` | `tests/tst_refactorflow.cpp` | ["Refactor with AI"](features/ai-actions.md#refactor-with-ai) from end to end in the main window: accept, reject, stop, errors, notes, and the editor without an assistant |
| `tst_aieval` | `tests/eval/tst_aieval.cpp` | The [offline eval](features/ai-eval.md): whole file against the context within a budget, with stored answers instead of a model |
| `tst_memory` | `tests/tst_memory.cpp` | The [AI memory](features/ai-memory.md): format, decisions, locks, versions, limits, log, and files used by two windows |
| `tst_memorymodes` | `tests/tst_memorymodes.cpp` | The [modes of the memory](features/ai-memory.md#modes) with real plugin processes, the notes of a run, what the sandbox hides (also the [recovery copies](features/editor.md#recovery-copies)), the settings page and the link in the panel |
| `tst_codeclaude` | `tests/test_codeclaude.py` | Message, allowed tools, model alias and usage helpers, cancel and session handling of the codeclaude plugin |

### Skipped cases

`ctest` shows a test as passed even if cases of it were skipped. Run it with `-V` to see `SKIP`.

`tst_pluginprocess`, `tst_lspclient`, `tst_languagefeatures`, `tst_completion`,
`tst_structuredcontext`, `tst_pluginsandbox` and `tst_codeclaude` need Python 3. If CMake finds no
interpreter, it prints a warning and does not register them. `tst_pluginsandbox` is also
registered on Linux only. `tst_pluginhost`,
`tst_aipackage`, `tst_actionsui`, `tst_memorymodes`, `tst_refactorflow`, `tst_assistantstream` and
`bench_assistant` are always registered.
Without `python3` in the `PATH`, `tst_aipackage` and `tst_assistantstream` skip what needs a plugin and
the others skip everything. `tst_contextbuilder` skips its two cases with a language
server if CMake found no Python 3.
Without `git` in the `PATH`, `tst_gitstatus` only checks the parser and that git does not run
without a sandbox.
`realSandboxHidesMemoryAndSettings` and `realSandboxHidesRecoveryCopies` in `tst_memorymodes`,
`realSandboxReachesOnlyListedHosts` in `tst_pluginsandbox`, and `realSandboxKeepsFiltersIn` and `realSandboxFollowsGitFile` in
`tst_gitstatus` are skipped where `bwrap` is missing or may
not create a sandbox, for example inside of another one. In CI they [fail instead](#sandbox-in-ci).

A plugin with a network right needs a Unix socket for its proxy. Where these are not allowed, as in the
sandbox of some coding agents, these cases are skipped:

| Test | Cases |
|---|---|
| `tst_networkproxy` | `listeningSocketServes`, `failedListenIsReported` |
| `tst_pluginsandbox` | `bridgeConnectsToTheSocket`, `processBringsItsProxy`, `realSandboxReachesOnlyListedHosts` |
| `tst_memorymodes` | `pageWarnsAboutCloudPlugins` |
| `tst_refactorflow` | the three rows with `codeclaude` |

To check the five cases with a real sandbox on your own machine:

```sh
AIDITOR_REQUIRE_SANDBOX=1 ctest --test-dir build -R 'tst_pluginsandbox|tst_memorymodes|tst_gitstatus' -V
```

Without tree-sitter grammars, `tst_treesitter` only checks that the syntax layer
returns nothing, `tst_editorsyntax` that the regex rules stay in use, and
`tst_structuredcontext` that the parts from the server are still there. `tst_aieval` is
skipped if the C++ or the Python grammar is missing.

- `tst_pluginprocess` starts `tests/fixtures/echo_plugin.py` as a real child
  process. It checks that responses reach the right request, that notifications
  arrive, that open requests fail when the plugin exits, and that incomplete
  lines are buffered, also when one line comes in many pieces. With a lowered limit
  it checks that oversized lines are dropped without filling the buffer, and that
  three in a row stop the plugin. With a shorter time limit it checks that `stop()` returns at
  once and that a plugin that ignores SIGTERM is killed.
- `tst_gitstatus` creates its repositories in a temporary folder and ignores the git settings of
  the user. A script in place of `bwrap` notes its arguments and starts git without a sandbox. Only
  the cases that start with `realSandbox` use the real one. The case with the filters first
  runs git without a sandbox, to show that the filter of the test does run there.
- `tst_lspclient` starts `tests/fixtures/fake_lsp_server.py`, a small language
  server that can also crash, stay silent or stop reading. It runs the server
  without `bwrap`. The sandbox test only checks the arguments for `bwrap`.
- `tst_languagefeatures` and `tst_completion` use the same server with the real main
  window. They never start an installed server such as clangd.
- `tst_structuredcontext` and `tst_contextbuilder` use the same server without any window.
- `tst_networkproxy` uses real sockets, but no name leaves the machine: the test says what
  a name resolves to, and "public" addresses end at a server on loopback. Only `localhost` is
  looked up for real.
- `tst_pluginsandbox` runs the relay without a sandbox. A script in place of `bwrap` asks the
  proxy of a plugin for a host. For refused paths, such a script shows whether the plugin was
  started and with which arguments. The same shows the project folder of each start, with the real
  main window. Only `realSandboxReachesOnlyListedHosts` uses the real `bwrap`.
- `tst_manifest`, `tst_pluginsandbox` and `tst_memorymodes` need a folder that is not refused. If the
  folder for temporary files lies in `/run`, they create one next to the test program. The build
  folder must then not lie in `/run` as well.
- `tst_pluginhost` starts the plugins in `tests/fixtures/hostapi*`, which relay
  tool calls to the host. It checks reading and listing, refused escapes, that
  edits are only proposed, that memory suggestions reach the core, and the
  limits. It also answers the dialog for [plugin rights](features/plugin-permissions.md)
  and checks that rights the user did not confirm are refused. It runs them without `bwrap`, or for the
  question about a missing sandbox with a script in its place, so it does not test the sandbox.
- `tst_editapproval` uses a stand-in for the editor. `tst_diffpreview` uses the
  real main window and clicks the buttons of the panel. Neither starts a plugin.
  See [suggested changes](features/suggested-changes.md).
- `tst_assistantstream` feeds the message widget directly, in pieces of 1 to 20 characters, and compares
  each step and the final image with the text in one piece. For the end of a turn it starts a small
  plugin of its own, without `bwrap`.
- `bench_assistant` starts a small plugin of its own, without `bwrap`, that sends 20 characters every
  2 ms. A second thread types a key every 50 ms, also while the main thread is blocked. The time of a
  key runs from then until the editor has painted it. Unlike `bench_editor`, the p95 and the slowest
  of all keys count. The same typing without an answer shows what the editor needs alone. To see the
  times, on a machine that is not busy:

  ```sh
  ctest --test-dir build -R bench_assistant -V
  ```
- `tst_dialogbuttons` installs a translator that gives standard buttons German texts, as the
  platform theme of a German desktop does. It does not use a real platform theme.
- `tst_actionsui` uses the real main window and settings dialog, and starts
  `tests/fixtures/hostapi` as the assistant, without `bwrap`.
- `tst_aipackage` runs the same cases with `tests/fixtures/plaintransport` and with
  `plugins/codeclaude`. Both talk to `scripted_model.py`, which calls the tools that the
  test names and returns what it got to see. `fake_claude.py` takes the place of the CLI.
  How [another transport](features/ai-actions.md#writing-a-second-transport) joins.
- `tst_refactorflow` uses the same plugins and stand-ins in the real main window, plus a
  script in place of `bwrap` that starts the plugin without a sandbox and relay. The model can also
  be told to wait, to fail or to end the plugin.
- `tst_memorymodes` starts `tests/fixtures/hostapi` with the same kind of script in place of `bwrap`.
  Only `realSandboxHidesMemoryAndSettings` and `realSandboxHidesRecoveryCopies` use the real one.
- `tst_recoverystore` starts its own program again as a second process: once it holds its lock
  until the test closes its input, once it ends without cleaning up, as a crash does.
- `tst_recoveryrestore` starts its own program again as a main window in a second process and kills
  it. It waits for the copies, which come 3 s after the last key, so it takes about 15 s.
- `tst_codeclaude` is a Python `unittest` file for `plugins/codeclaude/main.py`.
  It covers `build_message`, the options for the CLI, the tool server, `alias_for` and
  `handle_result_event`. It also checks
  that `assistant.cancel` stops the running process and answers the open
  `assistant.run` with error `cancelled`, that a run started before
  `assistant.newSession` does not affect the new conversation, and that pending
  host requests are locked. It never starts the `claude` CLI.

**Open for QA:** the buttons have not been checked on a real German KDE desktop. With a file that has
unsaved changes, closing its tab must show Save, Discard and Cancel, and the settings OK, Cancel and Apply.

**What no test shows:** no test calls a live model, a real CLI of a vendor or the network. Whether an
answer is good is not tested, see [what the eval cannot show](features/ai-eval.md#what-is-measured).

## Adding a test

For a Qt test, create `tests/tst_<name>.cpp` and add `aiditor_test(tst_<name>)`
to `tests/CMakeLists.txt`. Then add it to the table above.
