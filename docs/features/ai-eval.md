# Offline eval of AI actions

`tst_aieval` (`tests/eval/`) compares two contexts for the assistant: the whole file, as most
actions send it, and the [context within a budget](ai-actions.md#context-within-a-budget). It needs
no network, no plugin and no model, so it runs with `ctest`. Cases exist for one action,
"Refactor with AI", which is sent within the budget.

**Result: in this set the budget does lose cases.** It keeps 9 of 13 and sends 63 % less. This is no
proof that a shorter context is as good, see [what it cannot show](#what-is-measured).

## Result

Print it with `ctest --test-dir build -R tst_aieval -V`. "Quarter" is a cut that is meant to do
harm. It shows that the cases notice one.

| Context | Solved | Edits apply | Parses | Only the region changed | Tokens, all cases |
|---|---|---|---|---|---|
| Full file | 13 of 13 | 13 | 13 | 13 | 68,781 |
| Budget (4000 tokens) | 9 of 13 | 12 | 12 | 12 | 25,763 |
| Quarter of it | 4 of 13 | 12 | 12 | 12 | 11,232 |

| Case the budget loses | Why |
|---|---|
| `cpp-far-constant` | A constant more than 50 lines away is neither a signature nor near the selection |
| `cpp-far-method` | Only the 100 nearest signatures are sent; the file has more |
| `cpp-twin-block` | The body of another function is not sent, so the edit matches two places |
| `py-far-import` | Imports at the top of a long file are not sent |

- None of them fails because of the number of tokens: each stays below 2500 of 4000, and the same
  four fail with a budget of 100,000. The fixed rules of `ContextBuilder` leave the text out.
- The four cases are there on purpose. 8 of the 13 need something far away, so 9 of 13 says
  which kind of task is at risk, not how often that happens to users.
- A real model can call `read_file` for what is missing, and can repeat an edit that was
  refused. The stub does neither.

## What is measured

| Question | Offline | Needs a live model |
|---|---|---|
| Is the text a good answer needs still in the package? | yes | |
| Can the model quote the lines it has to change? | yes | |
| Do the edits apply, with the tool and the review of the app? | yes, for the stored answers | for its own answers |
| Does the result parse, is only the region changed, is there no placeholder? | yes, for the stored answers | for its own answers |
| How many tokens does the context take? | estimated, bytes ÷ 4 | real numbers, cost and time |
| Does the model find the right answer in the context? | | yes |
| Does a shorter context distract it less, or does it miss something we did not list? | | yes |
| Does it fetch missing text with `read_file`? | | yes |
| **Does the budget reduce the accuracy?** | | yes, with the [procedure of the design](../design/ai-threat-model-budget-guardrails.md#34-procedure-for-a-cut): 80 cases, 3 repeats, at most 5 points lost |

More limits:

- **The answers are written by hand,** not recorded from a model. So are the `needs` of each case.
- The result is parsed, not compiled or run. "Solved" compares texts, so a correct answer in
  other words would fail. A live eval needs tests of the project instead.
- The long files are filled with generated functions. Real files have other signatures.
- 13 cases are too few for statistics. There is no case with a language server, with notes or with
  hostile text.

## How it works

1. The harness builds the package with `ContextBuilder` and `PackageBuilder`. Without a language
   server, which is the poorest context.
2. A stub takes the place of the model. It sees only the package. If all `needs` of the case
   and all lines that the `informed` answer quotes are in it, it gives that answer, otherwise the
   `uninformed` one, a guess.
3. The answer goes through `AssistantTools` and `EditApproval`, as a call of `propose_edit` does.
4. The scorer checks in this order: edits apply, result parses, only the region changed, no placeholder
   such as `// ...`, checks of the case.

The test fails if

- the budget loses a case without `lostInBudget`, or keeps one that has it,
- a case is not solved with the full file, or is solved by the guess,
- a quarter of the budget is as good as all of it,
- fewer than a quarter of the cases need something more than 50 lines away.

So a green test means "no new loss", not "no loss". Without the C++ and the Python grammar it is skipped.

## Adding a case

Each case is a folder in `tests/eval/cases/<action>/`. `action.json` holds the action if the app has
no built-in one with this id. Without `contextTokens` the default of 4000 applies.
For another action, add a folder and load it in `tst_aieval.cpp`.

`case.json`:

| Field | Content |
|---|---|
| `file` | Path in the project; the ending decides the language |
| `input` | What the user typed |
| `needs` | Texts of the file without which nobody can solve it |
| `needsOutside` | Whether one of them is more than 50 lines away from the selection. The test checks it. |
| `lostInBudget` | Why the budget loses the case. Leave it out if it does not. |
| `informed`, `uninformed` | Edits with `oldText` and `newText`, each a text or a list of lines. No `uninformed` without `needs`. |
| `checks` | `mustContain` and `mustNotContain` for the region, `maxChangedLines` (added and removed) |

`source.txt` is the file. Lines that begin with `@@` are taken out:

| Line | Meaning |
|---|---|
| `@@selection`, `@@end selection` | The selected lines |
| `@@cursor` | The cursor, if nothing is selected |
| `@@region`, `@@end region` | What may change. Default: the selection. |
| `@@functions 40` | 40 unrelated functions |
| `@@statements 70` | 70 statements inside of a function |
