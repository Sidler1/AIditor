# Structured context

`StructuredContextProvider` (`src/context/`) tells what is known about the code at
one cursor position. It combines the [syntax tree](syntax.md) and the
[language server](lsp.md) and returns plain structs. It needs only Qt Core and adds
no dependency. Only the [context builder](ai-actions.md#context-within-a-budget) uses it.

| Part | Content | Source |
|---|---|---|
| `scope` | The innermost function or class around the cursor | Syntax tree |
| `signatures` | Functions and classes of the file, with name, range and signature | Syntax tree |
| `references` | All places that use the name at the cursor, with its declaration. A cursor right behind a name counts. | Language server |
| `diagnostics` | Problems in the whole file | Language server |

## Missing parts

Each part is optional. A missing part means "not known"; an empty list means that
there are none.

| Situation | Missing |
|---|---|
| No grammar for the language, or build without tree-sitter | `scope`, `signatures` |
| Cursor outside of any function or class | `scope` |
| No server, or it is starting, has failed or is deleted meanwhile | `references`, `diagnostics` |
| No name at the cursor, or the server answers with an error or not in time | `references` |
| The server has not checked the current text yet | `diagnostics` |

## Using it

```cpp
provider->request({path, languageId, text, offset}, client, [](const StructuredContext &context) {
    if (context.scope)
        use(context.scope->signature);
});
```

- The handler is called exactly once, on the thread of the provider, and never
  before `request()` returns. Deleting the provider drops open requests.
- Parsing runs on a worker thread. Each request parses the whole text.
- A server that does not answer delays the result by its request timeout, 10 s by
  default.
- `client` is the `LspClient` of the file, or null. The file must be open there
  with the same text, so send pending changes first. The provider does not open or
  change documents.
- Positions from the syntax tree are `QString` indexes, those from the server are
  lines and columns.

`tst_structuredcontext` tests it, see [testing](../testing.md).
