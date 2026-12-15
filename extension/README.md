# Ijr++ for VS Code

![Ijr++](images/icon.png)

Language support for [Ijr++](https://github.com/OpenNoorIlm/IjrPP), a small
statically typed language that compiles to C++17.

Works in both **VS Code** and **VS Code Insiders**.

## Features

- **Syntax highlighting** for `.ijr` and `.rsijr` files: keywords, types,
  classes/functions, `$`/`@` sigils (`$comptime`, `$lane`, `$insn`, `$atomic`,
  `$fence`, `$thread`, `$syscall`, `$align`, `$packed`, `$section`, ...),
  `$b'` bit widths, f-strings, backtick comments, compound assignment,
  template calls, `p->member`, `include <...>` headers, C type words
  (`const unsigned char*`), scientific floats, lambdas `|x| x`, `where`
  constraints, `inherits:` bases and operators.
- **Snippets** for `main`, functions, classes, generic classes, error classes,
  properties, signals, loops, imports, SIMD, GPU/workgroup kernels, `where`
  constraints, `$comptime` blocks, atomics, threads, awaits, lambdas,
  fixed-width numbers, testbenches and more.
- **Auto-completion** for keywords, types, builtins (`printl`, `input_int`,
  `SIMD`, `barrier`, ...), sigils, compound assignment operators, snippets and
  every declaration, field and parameter in the current document.
- **Hover help** for keywords, sigils, builtins and primitive types, plus the
  signature and doc comment (the backtick comment above it) of any declaration.
- **Go to definition** (F12) inside the document and across the workspace's
  `.ijr` files (indexed on demand; disable with `ijr.workspaceIndex`).
- **Outline** (document symbols) for classes, data types, functions, methods,
  constructors, properties, signals and fields.
- **Folding** for declaration bodies, `if`/`for`/`while` blocks, import groups,
  comment blocks and `` ` region `` / `` ` endregion `` markers.
- **Semantic tokens** for keywords, types, functions, methods, properties,
  variables, parameters, strings, numbers, comments, operators, decorators and
  `$` sigils (also applied per notebook cell when the cell language is Ijr++).
- **Formatting** (`` Shift+Alt+F ``): a safe formatter that normalises the
  leading indentation to 4 spaces per nesting level (computed from the existing
  structure, so blocks never move) and strips trailing whitespace. It never
  joins, splits or reorders lines. Range formatting and `ijr.formatOnSave` are
  supported.
- **Rename symbol** (F2) inside the current document, scoped to the enclosing
  function for locals/parameters and to the class for members.
- **Code actions**: quick fixes for `expected :` (insert the colon), "did you
  mean" suggestions for unknown names, plus Check and Format source actions.
- **Inlay hints**: inferred types for `:=` declarations (`n := 3` shows
  `: int`), from literals, constructors and known function/method return types.
- **Test Explorer**: discovers `*_test.ijr` and `.rsijr` files (`ijr.testGlob`),
  runs them with the interpreter (or compiles + runs), and reports pass/fail
  with output. `Ijr++: Run Tests` runs everything.
- **Run / Check / Compile buttons** in the editor title bar, the context menu,
  the explorer context menu and as CodeLens above `func main`.
- **Diagnostics**: `ijr-parse --check` runs on open, save and (debounced) while
  typing; errors appear in the Problems panel with ranges taken from the
  compiler's line/column, and are underlined on the offending token when the
  message names one.
- **Tasks**: `ijr` task definitions (`compile`, `run`, `check`, `test`) for
  `tasks.json`, e.g.
  `{"type": "ijr", "action": "compile", "file": "${file}"}`.
- **Runtime / kernel picker**: the status bar item (`Ijr++: <runtime> · <mode>`)
  opens a quick pick of every discovered Ijr++ runtime (compiler or
  interpreter) and the run mode (`terminal`, `output`, `interpret`).
- **Runtime configuration**: `Ijr++: Configure Runtime` finds or asks for the
  compiler path.

## Requirements

An Ijr++ compiler on your machine: `ijr-compile` / `ijr-parse` on `PATH`, or
`~/IjrPP/bin/ijr` from the Ijr-Installer. For the `interpret` run mode also
`ijr-interpreter` (shipped with Ijr++). Configure them with
`Ijr++: Configure Runtime` if they are somewhere else.

## Settings

| Setting | Default | Meaning |
|---|---|---|
| `ijr.compilerPath` | `ijr-compile` | Compiler path or command |
| `ijr.interpreterPath` | `ijr-interpreter` | Interpreter used by the `interpret` run mode |
| `ijr.compilerArgs` | `[]` | Extra compiler flags (e.g. `--simd-sdk amd`) |
| `ijr.outputDirectory` | `""` | Where binaries go (empty = next to the source) |
| `ijr.runMode` | `terminal` | `terminal`, `output` or `interpret` |
| `ijr.useTerminal` | `true` | Run programs in the integrated terminal |
| `ijr.diagnosticsOnSave` | `true` | Check on open/save and show Problems |
| `ijr.diagnosticsOnChange` | `true` | Re-check while typing (debounced) |
| `ijr.diagnosticsDelay` | `500` | Debounce delay in milliseconds |
| `ijr.workspaceIndex` | `true` | Index workspace `.ijr` files for go-to-definition |
| `ijr.formatOnSave` | `false` | Format before saving |
| `ijr.inlayHints` | `true` | Show inferred types for `:=` |
| `ijr.testGlob` | `**/*{_test.ijr,.rsijr}` | Test file discovery glob |
| `ijr.runOnSave` | `false` | Compile + run on every save |

## Tasks

Add to `.vscode/tasks.json`:

```json
{
  "version": "2.0.0",
  "tasks": [
    { "type": "ijr", "action": "compile", "file": "${file}", "problemMatcher": [] },
    { "type": "ijr", "action": "check", "file": "${file}", "problemMatcher": [] },
    { "type": "ijr", "action": "run", "file": "${file}", "problemMatcher": [] },
    { "type": "ijr", "action": "test", "file": "${file}", "problemMatcher": [] }
  ]
}
```

## Build and install

```sh
cd extension
vsce package                    # produces ijrpp-0.11.0.vsix
code --install-extension ijrpp-0.11.0.vsix
code-insiders --install-extension ijrpp-0.11.0.vsix
```

## Notes and limitations

- **No debug adapter yet.** The interpreter has a rich debugging API in C++
  (`callStack`, `frameLocals`, `evalInFrame`, `setPauseHook` in
  `src/interp/interp.hpp`), but `ijr-interpreter --help` exposes no DAP or
  debug CLI surface and the API is C++, which a VS Code extension cannot call.
  A debugger needs a native DAP shim first; until then, use the `interpret`
  run mode for fast no-g++ runs.
- The formatter is deliberately conservative: it does not re-space
  expressions, because the language is indentation-based and comments/strings
  must stay byte-for-byte intact.
- Rename is document-scoped (not a whole-workspace refactor).
- The notebook kernel itself is the Jupyter kernelspec in `notebook/kernel.json`
  (`ijr-interpreter --kernel`); the status bar picker selects the runtime and
  run mode used by the extension's commands.

## License

GPL-3.0.
