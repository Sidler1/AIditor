# AIditor

A fast, privacy-first code editor with no built-in AI; assistants run as sandboxed plugins. See [ROADMAP.md](ROADMAP.md) for status.

- [Crash recovery](docs/features/recovery.md): unsaved text, also of untitled tabs, is kept and offered again after a crash

AI, only with a plugin you enable:

- [AI actions](docs/features/ai-actions.md): prompts such as "Refactor with AI", with changes you accept or reject
- [AI memory](docs/features/ai-memory.md): notes for the assistant, off until you switch it on
- [Offline eval](docs/features/ai-eval.md): what a smaller context loses; not yet tested with a live model
- [Plugins](docs/features/plugins.md): how to connect another AI vendor

Tests: `cmake --build build && ctest --test-dir build` (details in [docs/testing.md](docs/testing.md)).
