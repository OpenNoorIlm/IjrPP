# Changelog

All notable changes to Ijr++ are documented here.
The format is based on [Keep a Changelog](https://keepachangelog.com/).

## [0.6.0] - 2026-12

### Added
- `ijr-interpreter`: a tree-walking interpreter - `ijr-interpreter --run app.ijr`
  runs a program without invoking g++, and `--repl` gives an interactive
  session with persistent declarations. Meant for fast debugging before a
  release build.
- `ijr-notebook` (`notebook/`): a Qt Quick notebook written in Ijr++ whose
  cells run through `ijr-interpreter`; includes check, save/open and run-all.
- Standard library ported from Python 3.14 (pure Ijr++, no Cython):
  `bisect`, `heapq`, `colorsys`, `statistics`, `random`, `textwrap`,
  `base64`, `html`, `fnmatch`, `calendar` and `fractions`.

### Changed
- Ijr-Installer installs `ijr-interpreter` (and `ijr-notebook` when built).
- Makefile: `interpreter`, `interpreter-test`, `notebook`, `notebook-test`
  targets; fixed the `qt-test` target being swallowed by a comment.

## [0.5.0] - 2026-12

### Added
- Ijr-Teacher (`teacher/`): lessons, code execution and recommendations in
  Ijr++, with a QML UI. `$QML` functions are exposed to QML through a
  generated `IjrQmlBridge`.
- VS Code / VS Code Insiders extension (`extension/`): syntax highlighting,
  snippets, completion, hover, run/check/compile buttons, diagnostics on save
  and runtime configuration.
- Input builtins `input`, `inputl`, `input_int`, `input_float`; `print` and
  `printl` are variadic.
- `main(args : array[str])` gives command-line arguments to the entry point.
- `jip` URL installs (`url::<root>::<url>`) and `jip` itself rewritten in
  Ijr++ (`src/jip/jip.ijr`).
- Ijr-Installer update/remove actions with `.ver` metadata (`version`,
  `commit`), offline-safe updates.
- Qt Quick projects (`--qt-qml`), Qt Designer `.ui` forms, and generic
  `--cmake` project output.
- Scoped names in expressions (`std::atoi`, `QObject::connect`), full block
  lambdas, `include <...>` pass-through, `break`/`continue`, range `for`
  loops, `else if`, and `--help` / `--version`.

### Changed
- `--simd-sdk intel|amd` enables `-mavx2` on x86, so SIMD lowers to real
  AVX2 instructions.

## [0.4.0] - 2026-12

### Language
- Indentation-based syntax, backtick comments, f-strings.
- Classes with access modifiers, inheritance (multiple), constructors
  (`InMySelf`), destructors (`Del`), static members and virtual dispatch.
- Generics: type parameters (`temp@type[T]`), value parameters
  (`temp@int[N]`, `temp@bool[B]`, `temp@value[V]`), explicit template calls.
- Type unions (`int|str`) in return types, variables, parameters, fields,
  properties and generic arguments (lowered to `ijr::Dyn`), plus `Dyn`, `Any`
  and arbitrary-width integers (`IjrBig`, `b'IDK`).
- Signals/slots (`signal`, `emit`), properties (`property ... get/set`),
  meta annotations (`@inline`, `@nodiscard`, ...).
- Error classes, `@Risk Try/Except`, `call @ERROR`, `#error`, `expr else (arm)`.
- Lambdas/closures, `ref`/`out`/`$const` parameters, grouped `T@(a, b)`
  parameters, variadic `T(xs)...`, named returns, `scoped` declarations.
- Multiple returns and destructuring (`return a, b` / `(x, y) := f()`).
- Control flow: `if`/`else if`/`else`, `while`, C-style and range-based `for`,
  `break`, `continue`.
- SIMD lane vectors: `SIMD::T`, `$SIMD` bindings/qualifiers, `--simd-sdk`
  target selection (amd/intel/riscv/arm/none).
- `include <...>` / `include "..."` pass-through to C++.

### Toolchain
- `ijr-parse` / `ijr-compile`: parse, check, emit C++, compile, cache, run.
- Sanitizer modes (`--internal-error`, `--external-error`), testbench mode.
- Qt project generation: `--qt-project`, `--inbuilt-qt`, `--outbuild-qt`,
  `--qt-folder`, `--qt-version`, `--qt-qml`, `--qt-console`, `--cmake`.
- `jip` package manager - now written in Ijr++ - with registries for `c`,
  `cpp` and `ijr`, ad-hoc URL installs (`url::<root>::<url>`), lockfiles and
  `init/install/remove/list/search`.
- `libraries/` standard library catalog (`math`, `str`, `collections`).
- `installer/`: the Ijr-Installer (written in Ijr++), with install, update
  (against `.ver` metadata, offline-safe) and remove.
- `$QML` functions are exposed to QML through a generated `IjrQmlBridge` in
  Qt Quick projects.
- `teacher/`: the Ijr-Teacher - lessons, code execution and recommendations in
  Ijr++, with a QML UI.
- Built-in I/O: `print`/`printl` (variadic), `input`, `inputl`, `input_int`,
  `input_float`.
- `main(args : array[str])` gives command-line arguments to the entry point.
