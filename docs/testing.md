# Testing

Configure once, then build and run all tests:

```sh
cmake -S . -B build -G Ninja
cmake --build build && ctest --test-dir build
```

The tests need Qt 6.5 or newer with the Qt Test module, and Python 3. They need
no display: the Qt tests run with `QT_QPA_PLATFORM=offscreen`, which
`tests/CMakeLists.txt` sets.

To run one test and see its output:

```sh
ctest --test-dir build -R tst_pluginprocess --output-on-failure -V
```

## Registered tests

`tests/CMakeLists.txt` registers these tests with `ctest`:

| Test | Source | Covers |
|---|---|---|
| `tst_manifest` | `tests/tst_manifest.cpp` | Which plugin ids are safe to install |
| `tst_encoding` | `tests/tst_encoding.cpp` | Encodings, line endings and large files in the editor |
| `tst_search` | `tests/tst_search.cpp` | Find and replace in the editor |
| `tst_findinfiles` | `tests/tst_findinfiles.cpp` | Search across project files |
| `tst_settings` | `tests/tst_settings.cpp` | Saved keyboard shortcut overrides |
| `bench_editor` | `tests/bench_editor.cpp` | Time limits for search, typing and bracket matching in a 200,000-line file |
| `tst_pluginprocess` | `tests/tst_pluginprocess.cpp` | JSON-RPC between the host and a plugin process |
| `tst_codeclaude` | `tests/test_codeclaude.py` | Prompt, model alias and usage helpers, cancel and session handling of the codeclaude plugin |

`tst_pluginprocess` and `tst_codeclaude` need Python 3. If CMake finds no
interpreter, it prints a warning and does not register them.

- `tst_pluginprocess` starts `tests/fixtures/echo_plugin.py` as a real child
  process. It checks that responses reach the right request, that notifications
  arrive, that open requests fail when the plugin exits, and that incomplete
  lines are buffered.
- `tst_codeclaude` is a Python `unittest` file for `plugins/codeclaude/main.py`.
  It covers `build_prompt`, `alias_for` and `handle_result_event`. It also checks
  that `assistant.cancel` stops the running process and answers the open
  `assistant.prompt` with error `cancelled`, that a run started before
  `assistant.newSession` does not affect the new conversation, and that pending
  host requests are locked. It never starts the `claude` CLI.

## Adding a test

For a Qt test, create `tests/tst_<name>.cpp` and add `aiditor_test(tst_<name>)`
to `tests/CMakeLists.txt`. Then add it to the table above.
