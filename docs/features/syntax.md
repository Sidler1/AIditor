# Syntax parsing

The editor colors code with the regex rules in `src/editor/Language.cpp`. The
build also links [tree-sitter](https://tree-sitter.github.io/) parsers for C++
and Python, which are meant to replace those rules. Nothing in the editor uses
them yet.

## Build

Tree-sitter is optional. Without it, or without a grammar, AIditor builds and
works as before.

| Part | Where it comes from | If it is missing |
|---|---|---|
| Core library, 0.20.8 or newer | Installed package, found with `pkg-config` | CMake warns and builds without tree-sitter |
| Grammars | Installed package (`tree-sitter-cpp`, `tree-sitter-python`), else the archive in `third_party/tree-sitter/` | CMake warns and builds without that grammar |

- On Arch Linux, install the core library with `pacman -S tree-sitter`.
- To build without tree-sitter, use `cmake -S . -B build -DAIDITOR_TREE_SITTER=OFF`.
- CMake prints the result as `tree-sitter grammars: cpp;python`.

`cmake/TreeSitter.cmake` does the work. For each available grammar it links the
parser to `aiditor_lib` and defines `AIDITOR_TREE_SITTER_CPP` or
`AIDITOR_TREE_SITTER_PYTHON`. Code that uses a parser must:

- sit inside that `#ifdef`,
- declare the parser itself, such as `extern "C" const TSLanguage *tree_sitter_cpp();`,
- check the result of `ts_parser_set_language`. It is `false` when an installed
  grammar does not fit the core library.

`tst_treesitter` parses a short snippet with each available grammar. It is not
registered when there is none. See [testing](../testing.md).

## Dependencies

| Component | Version | License | Size |
|---|---|---|---|
| tree-sitter core | 0.20.8 or newer | MIT | 0.3 MB shared library (0.26.9) |
| tree-sitter-cpp | 0.23.4 | MIT | 1.1 MB archive, 3.4 MB compiled |
| tree-sitter-python | 0.23.6 | MIT | 0.3 MB archive, 0.5 MB compiled |

Compiled sizes are from a release build. The linker leaves out parsers that
nothing calls, so the app does not grow until the editor uses them. A package
that contains the parsers must include their `LICENSE` files.

### Why tree-sitter

- It builds a syntax tree, so a `//` inside a string is not taken for a comment.
- It parses again only what changed, which suits typing in large files.
- It still returns a tree for code with errors, which is normal while typing.
- The core is a small C library that needs nothing but the C library.

### Why these two languages

C++ is the language of AIditor itself. Python is the language of its plugins.

### Why the grammars are archives in the repository

- **Not every distribution has them.** Arch Linux packages the Python grammar but
  not the C++ one.
- **No download while building.** Builds work offline and always use the same source.
- **Readable history.** The generated C++ parser alone has 530,000 lines.
- **Easy to check.** The files are the unchanged release archives from GitHub.
  CMake stops if one does not match its SHA-256.

The bundled Python grammar is 0.23.6, not 0.25.0, because the newer one needs
parser ABI 15. Version 0.23.6 uses ABI 14, which core 0.20.8 can load.

### Alternatives

| Alternative | Why not |
|---|---|
| Keep the regex rules | They see one line at a time, apart from block comments and similar, and do not know the structure of the code |
| KSyntaxHighlighting | Many languages, but also rule-based without a syntax tree, and adds a KDE library |
| TextMate grammars | Used by VSCode, but also rule-based, and need another regex engine |
| Semantic tokens from a language server | Need a running server for each language; they can add to a parser, not replace it |
| Download the grammars with CMake | The first build would need network access |
| Commit the unpacked sources | 21 MB of generated code in the repository |

### Updating a grammar

1. Download `https://github.com/tree-sitter/tree-sitter-<name>/archive/refs/tags/v<version>.tar.gz`
   and save it as `third_party/tree-sitter/tree-sitter-<name>-<version>.tar.gz`
   in place of the old one.
2. Set the version and the `sha256sum` in `cmake/TreeSitter.cmake`.
3. Check `LANGUAGE_VERSION` in its `src/parser.c`. Above 14, also raise the
   minimum version of the core library.
4. Run `tst_treesitter` and update the table above.
