# Syntax highlighting and parsing

The editor colors all languages with the regex rules in
`src/editor/Language.cpp`. For C++ and Python, the colors of a
[tree-sitter](https://tree-sitter.github.io/) syntax tree replace them. `.h` files
count as C++. C (`.c`) has no grammar.

## Languages

The editor picks the language from the file name, then from the extension (any case). Other
files are plain text. The line marker is the one Toggle line comment uses; block comments are
only colored.

| Language | Files | Line marker | Block comments | Tree-sitter |
|---|---|---|---|---|
| Plain Text | `.txt`, `.log`, all other files | none | none | no |
| C | `.c` | `//` | `/* */` | no |
| C++ | `.cpp`, `.cxx`, `.cc`, `.hpp`, `.hxx`, `.hh`, `.h`, `.ipp`, `.tpp` | `//` | `/* */` | yes |
| Python | `.py`, `.pyw`, `.pyi` | `#` | none | yes |
| JavaScript | `.js`, `.mjs`, `.cjs`, `.jsx` | `//` | `/* */` | no |
| TypeScript | `.ts`, `.tsx`, `.mts`, `.cts` | `//` | `/* */` | no |
| JSON | `.json`, `.jsonc` | none | `/* */` | no |
| CMake | `CMakeLists.txt`, `.cmake` | `#` | none | no |
| Markdown | `.md`, `.markdown` | none | `<!-- -->` | no |
| YAML | `.yml`, `.yaml` | `#` | none | no |
| HTML | `.html`, `.htm` | none | `<!-- -->` | no |
| CSS | `.css` | none | `/* */` | no |
| Rust | `.rs` | `//` | `/* */` | no |

"yes" holds only in a build with that grammar, see [Build](#build).

Markdown, YAML, HTML, CSS and Rust use regex rules only, described below. AIditor has no
tree-sitter grammars for them yet; they may follow.

## Colors in the editor

`EditorWidget` reports each change to a `SyntaxService` and gives the finished
tree to `SyntaxHighlighter`, which colors the visible lines. The UI thread never
parses. Both ways of coloring use the same colors, set in
`src/editor/SyntaxHighlighter.cpp`.

| Situation | Colors |
|---|---|
| Language without a grammar, or with one that cannot be used, or build without tree-sitter | Regex rules |
| File is open, first parse not finished | Regex rules |
| Text has changed, parse not finished | Regex rules for the changed part of a line; other text keeps its colors |
| Parse finished | Tree, for the visible lines; other lines when they are scrolled into view |
| File over 5 MB or with a line over 100,000 bytes | None |

The regex rules always run too, because they color the text until a tree is
ready. Code blocks in the assistant panel only use the regex rules.

### Markdown, YAML, HTML and CSS

All four use regex rules only.

- **Markdown** (`.md`, `.markdown`): headings, `*em*` and `_em_`, `**strong**`, inline code,
  links, list markers, quotes and `<!-- -->` comments. Fenced code (```` ``` ```` or `~~~`) spans
  lines and is shown as code, with nothing inside colored. A fence closes at the next fence
  marker, even one in the middle of a line. There is no line comment marker.
- **YAML** (`.yml`, `.yaml`): keys, quoted strings, `true`/`false`/`null`, numbers, anchors,
  aliases, tags, `---`/`...` and `%` directives. A `#` is a comment at the start or after a
  space, not inside a quoted string. The line comment marker is `#`. Block scalars (`|`, `>`)
  and strings over several lines are not recognized.
- **HTML** (`.html`, `.htm`): tag names, attribute names and values (only those with `=`),
  entities such as `&amp;`, the doctype, and `<!-- -->` comments over several lines. The
  contents of `<script>` and `<style>` are not colored as JavaScript or CSS.
- **CSS** (`.css`): selectors (the text before `{` on a line), properties, numbers with units,
  `#rgb` colors, strings, at-rules such as `@media`, `!important`, and `/* */` comments over
  several lines. A selector over several lines is colored on its last line only.

HTML and CSS have only block comments. Toggle line comment knows line markers only, so neither
has a marker and the entry is disabled for them.

### Rust

Rust (`.rs`) uses regex rules only. Colored are keywords, primitive types (`i32`, `str` ...) and
`String`, `Vec`, `Option`, `Result`, `Some`, `None`, `Ok`, `Err`, function calls and macros
such as `println!`, numbers with `_` and suffixes (`1_000u32`, `0xff_u8`, `2.5e-3_f64`),
attributes `#[...]` and `#![...]`, strings, byte strings, raw strings (`r"..."`, `r#"..."#`),
char literals and lifetimes. `'a` and `'static` are lifetimes, `'a'` and `'\''` are chars.
Strings, chars, lifetimes and `//` comments skip each other, so `"http://x"` and `'/'` are no
comment and `"it's"` has no lifetime. The line comment marker is `//`.

- `/* */` comments and raw strings with one or two `#` (`r#"..."#`, `r##"..."##`) span lines.
- Rust nests block comments. Here a comment ends at its first `*/`, so in `/* a /* b */ c */`
  the part ` c */` is not colored. Comments without nesting are colored correctly.
- Normal strings and `r"..."` without `#` are colored only when they end on the same line.

## Syntax layer

`src/syntax/` needs only Qt Core and shows no tree-sitter types in its API.

| Class | Job |
|---|---|
| `SyntaxService` | Keeps the tree of one document up to date and emits `parsed()` |
| `SyntaxTree` | The result for one version of a text; answers queries |
| `Grammar` | Internal: the parsers and the highlight queries |

Give `SyntaxService` the text with `setDocument()` and report each change with
`edit()`. It parses on a worker thread:

- A change is parsed after 25 ms without another one. Only the changed part is
  parsed again.
- The worker also keeps the text, so a change does not copy a large file on the
  UI thread.
- A change during a parse cancels it. `parsed()` only reports the latest text.
- While `isPending()`, `tree()` is the last finished tree, and its positions
  refer to the older text.

`SyntaxTree` has three queries. Positions are `QString` indexes.

| Query | Result |
|---|---|
| `highlights(start, length)` | Colored parts of a range, with the `TokenKind` values of the regex rules |
| `enclosingSymbol(position)` | The innermost function or class around a cursor |
| `symbols()` | Name, range and signature of the functions and classes in a file, without those inside function bodies |

The [structured context](structured-context.md) combines the last two with answers
from a language server.

Without a grammar for the language, `SyntaxTree::supports()` is false, trees are
null, queries return nothing and `parsed()` is not emitted. If the highlight query
does not fit an installed grammar, the app log has a warning, `parsed()` is emitted
and the trees are null.

In code with syntax errors, tree-sitter can read the broken part differently
after a change than when it parses the whole text at once. This goes away when
the error is fixed.

To change what is colored, edit the queries in `src/syntax/Grammar.cpp`.

## Build

Tree-sitter is optional. Without it, or without a grammar, AIditor builds and
works as before.

| Part | Where it comes from | If it is missing |
|---|---|---|
| Core library, 0.20.8 or newer | Installed package, found with `pkg-config` | CMake warns and builds without tree-sitter |
| Grammars | Installed package (`tree-sitter-cpp`, `tree-sitter-python`), else the archive in `third_party/tree-sitter/` | CMake warns and builds without that grammar |

- On Arch Linux, install the core library with `pacman -S tree-sitter`.
- With the core library, CMake also needs a C compiler, because the grammars are C.
- To build without tree-sitter, use `cmake -S . -B build -DAIDITOR_TREE_SITTER=OFF`.
- CMake prints the result as `tree-sitter grammars: cpp;python`.

`cmake/TreeSitter.cmake` does the work. For each available grammar it links the
parser to `aiditor_lib` and defines `AIDITOR_TREE_SITTER_CPP` or
`AIDITOR_TREE_SITTER_PYTHON`. Only `src/syntax/Grammar.cpp` uses the parsers. If an
installed grammar does not fit the core library, the language counts as not
supported. `tst_treesitter` tests the layer, see [testing](../testing.md).

## Dependencies

| Component | Version | License | Size |
|---|---|---|---|
| tree-sitter core | 0.20.8 or newer | MIT | 0.3 MB shared library (0.26.9) |
| tree-sitter-cpp | 0.23.4 | MIT | 1.1 MB archive, 3.4 MB compiled |
| tree-sitter-python | 0.23.6 | MIT | 0.3 MB archive, 0.5 MB compiled |

Compiled sizes are from a release build. The two parsers add about 4 MB to the app.
A package that contains the parsers must include their `LICENSE` files.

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
4. Run `tst_treesitter`, which fails if a highlight query no longer fits, and
   update the table above.
