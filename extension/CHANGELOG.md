# Changelog

## 0.11.0

- **Formatter** (document and range): normalises leading indentation to four
  spaces per nesting level (levels are read from the existing structure, so
  blocks never move) and trims trailing whitespace; CRLF is preserved. New
  `ijr.formatOnSave`.
- **Rename symbol** (F2), scoped to the enclosing function for locals and
  parameters and to the class for members; refuses keywords, builtins, sigils
  and decorators.
- **Code actions**: insert a missing `:` when the compiler says `expected :`,
  "did you mean" quick fixes for unknown names, and Check / Format source
  actions.
- **Inlay hints** for `:=` declarations, inferred from literals, constructors
  and known function/method return types (`ijr.inlayHints`).
- **Test Explorer** integration: discovers `*_test.ijr` and `.rsijr` files
  (`ijr.testGlob`), runs them with the interpreter (or compiles + runs), and
  reports pass/fail with output. New `Ijr++: Run Tests` command and a `test`
  task action.
- Fixed the declaration model dropping return types (`-> T` was lost when the
  header ended in `:`), which also improves hover, completion and inlay hints.
- Still no debug adapter: `ijr-interpreter --help` has no DAP/debug CLI and the
  pause API is C++-only.

## 0.10.0

- Editor intelligence on top of the highlighting:
  - **Outline** (document symbols) for classes, data types, functions, methods,
    constructors, properties, signals and fields.
  - **Folding** for declaration bodies, indented blocks, import groups, comment
    blocks and `` ` region `` markers.
  - **Go to definition** inside the document and across workspace `.ijr` files
    (on-demand index, `ijr.workspaceIndex`).
  - **Hover** for declaration signatures, doc comments (the backtick comment
    above a declaration), parameters, primitive types and the existing keyword
    / sigil help.
  - **Completion** now also offers declarations, fields and parameters, plus
    the new sigils and snippets.
  - **Semantic tokens** for keywords, types, functions, methods, properties,
    variables, parameters, strings, numbers, comments, operators, decorators
    and `$` sigils (per notebook cell too).
- **Diagnostics** reworked: checks run on open, save and (debounced) while
  typing; ranges come from the compiler's line/column; messages that name a
  token underline it; warnings and notes keep their severity; generated-C++
  paths are ignored; untitled buffers are checked through a temp file;
  a missing runtime is reported once. New `ijr.diagnosticsOnChange`,
  `ijr.diagnosticsDelay`.
- **Run modes** (`ijr.runMode`): `terminal`, `output` or `interpret`
  (`ijr-interpreter --run`, no g++). New `Ijr++: Run in Interpreter` command and
  `ijr.interpreterPath`.
- **Status bar kernel picker**: the status bar item now lists every discovered
  Ijr++ runtime and the run mode (`Ijr++: Pick Kernel / Run Mode`), and shows
  the last check result.
- **Tasks**: `ijr` task definitions (`compile`, `run`, `check`) for
  `tasks.json`.
- Explorer context menu entries for Run / Check / Compile on `.ijr` files.
- **Grammar** completed against LANG.md:
  - Lambdas `|x| x`, `|x|:` block bodies (without breaking `a | b`).
  - `for x in xs` (`in` is not a global keyword), `else if`.
  - `inherits: A, B`, `signal name: T`, `new Type`.
  - C type words (`const unsigned char*`, `unsigned long long`, `char**`,
    fixed-width integer types).
  - Scientific floats (`1.5e-3`, `2E+10`, `3.14f`), fixed-width numbers.
  - `@ERROR`, `@Risk` decorators; `array[T]` stays a type, not a call.
  - `$comptime:` blocks, `await`, `$QML`, `$volatile`, `$DYN` / `$ANY` and the
    other sigils refreshed from LANG.md.
- New snippets: `await`, `awaitfunc`, `lambda`, `inherits`, `whereclass`,
  `ctype`, `bwidth`.
- `language-configuration.json`: enter rules for block openers and comments,
  better indent patterns (`else` / `Except` unindent), comment-aware
  indentation.
- No debug adapter yet: the interpreter's debug API is C++-only and the
  shipped binary exposes no DAP surface. No formatter: the compiler has none.

## 0.9.0

- Version alignment with Ijr++ 0.9.0.
- Grammar brought up to date with the language:
  - `$comptime` declarations, `$comptime if` branches and `$comptime:` blocks.
  - Reflection `$typename(T)` / `$fields(T)`.
  - Kernel and low-level sigils: `$lane`, `$insn`, `$atomic`, `$fence`,
    `$thread` / `$join`, `$syscall`, `$volatile`, `$DYN` / `$ANY`.
  - Layout and ABI decorators: `$align`, `$packed`, `$bits`, `$section`,
    `$export`, `$cc`, `$naked`, `$kernel`, `$QML`, `$SIMD`, `$alloc`,
    `$balloc`, `$move`.
  - `local[T]` workgroup memory, `func(...) -> T` function types, `where T: Base`
    generic constraints.
  - Compound assignment operators (`+= -= *= /= %= &= |= ^= <<= >>=`),
    multi-argument template calls (`f[int, str](...)`), `p->member` pointer
    member access.
  - `include <...>`, `include "..."` and `import c::x <h>` headers.
  - Reserved words, types and builtins refreshed from LANG.md (`exp`,
    `barrier`, `sizeof`, `alignof`, `offsetof`, `super`, `SELF`, `IDK`, hex
    literals, `double`).
- Snippets: `where` clause, `$comptime` block, `$comptime if`, `$atomic`,
  `$thread` / `$join`, `$insn`, `$syscall` and a compound-assignment choice.
- Completion: new keywords/types/builtins and the compound assignment
  operators; hover help for the new sigils.

## 0.7.0

- Grammar for the new language features: `local[T]` types, the `func(...) -> T`
  function type, and the `exp` / `barrier` builtins.
- New snippets: GPU `$kernel`, workgroup kernel (`local`, `$lane`, `barrier`),
  and function values.

## 0.6.0

- Version alignment with Ijr++ 0.6.0 (interpreter + notebook release).
- No grammar changes: the 0.5.0 highlighting remains current.

## 0.5.0

- Richer syntax colours: function and method calls, properties, scoped
  names, `new Type`, booleans/null/`#error`, bit-width suffixes.
- Logo in the README and a project icon.
- Packaged and installed for VS Code and VS Code Insiders.

## 0.4.0

- Initial release: syntax highlighting, snippets, completion, hover,
  run/check/compile buttons, diagnostics on save and runtime configuration.
- Supports VS Code and VS Code Insiders.
