# Testing

## Test command

```sh
cmake -S . -B build -G Ninja   # once
cmake --build build && ctest --test-dir build
```

Add `--output-on-failure` to `ctest` to see the output of failing tests. CI
(`.github/workflows/ci.yml`) runs the same build and `ctest`. The tests set
`QT_QPA_PLATFORM=offscreen` themselves, so no display is needed.

## What runs

Each `tests/tst_*.cpp` is a QtTest executable linked against `aiditor_lib` and
registered with `aiditor_test(...)` in `tests/CMakeLists.txt`:

- `tst_manifest`, `tst_encoding`, `tst_search`, `tst_findinfiles`, `tst_settings`
- `tst_pluginprocess` — drives `PluginProcess` against a real child process,
  the Python echo plugin `tests/fixtures/echo_plugin.py` (line-delimited
  JSON-RPC over stdio). It covers request/response matching by id, plugin
  notifications, failing pending requests when the process exits, and
  buffering of partial lines. It skips itself if `python3` is not found.
- `bench_editor` — editor benchmark, also run by `ctest`.

## codeclaude plugin tests

`tst_codeclaude` runs the Python `unittest` suite `tests/test_codeclaude.py`
through `ctest`, so the test command above covers it. It loads
`plugins/codeclaude/main.py` by path and tests `build_prompt`, `alias_for` and
`handle_result_event`. It is registered only when CMake finds a Python 3
interpreter. To run just this test:

```sh
ctest --test-dir build -R tst_codeclaude --output-on-failure
```
