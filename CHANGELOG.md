# Changelog

All notable changes to Ijr++ are documented here.
The format is based on [Keep a Changelog](https://keepachangelog.com/).

## [Unreleased]

### Added
- `await`/coroutines: `AwaitExpr`, stackful-fiber suspension in the
  interpreter, and the emitted `ijr::Awaitable`/`AwaitSource` runtime
  (with `after`, `after_fn` and host-injectable awaitables).
- Generic constraints `where T: Base` on functions and classes.
- C type words: `const unsigned char*`, `unsigned long long`, `char**`.
- Compound assignment (`+= -= ...`) and multi-argument template calls.
- Header interop: real C/C++ headers callable (`free(p)` as a call,
  `using @std`, `p->member`, quoted includes, `ext::` bindings).
- A runtime ABI (`docs/runtime_abi.md`, version 4) and a C embedding API
  (`src/embed/ijr_embed.h`).
- The interpreter matches the compiled backend's semantics (32-bit
  `int`, C++ chars, value copies for arrays and objects, pointer
  identity, operator overloads).
- Libraries: a large Python 3.14 stdlib port (json, re, hashlib,
  struct, web, http, urllib, email, pickle, and many more - see
  `libraries/catalog.txt`), plus a full HTTP/1.1 + HTTP/2 + WebSocket
  + TLS server (`web`), and a Jupyter-style notebook (main/normal/
  markdown cells, a kernel, .ipynb import/export).

## [0.9.0] - 2026-12-13

### Added
- Reflection: `$typename(T)` (the Ijr spelling of a type) and `$fields(T)`
  (a class's field names as `array[str]`).
- Compile-time branches: `$comptime if` (`if constexpr`) and `$comptime:`
  blocks (declarations become `constexpr` and stay in scope).
- GPU reductions: `sum`/`dot` kernels lower to GCN ISA, `GpuMap` kinds
  `"sum"`/`"dot"`, and `Device.gpuSum`/`gpuDot` hooks.
- `$insn(popcnt|clz|ctz, x)` inside `$kernel`s lowers to GCN ISA
  (`v_bcnt_u32_b32`, `v_ffbh_u32`, `v_ffbl_b32`).
- `$lane` as an arithmetic term in elementwise kernels
  (`c[i] = a[i] + float($lane)`).
- Per-buffer GPU cache policies: `GpuMap(..., mtype)` selects
  UC/CC/WC/NC/RW for the output mapping.
- `array[auto]`: deduce the element type from the initializer.
- Libraries (the Python 3.14 stdlib port): `csv`, `string`, `shlex`.

### Changed
- Matmul runs in one GPU dispatch for the whole matrix (the kernel source
  loops rows; each lane owns a column) instead of one submission per row.
- Module import cycles now resolve (all modules merge into one program).
- Default arguments live on the forward declaration, so they work across
  modules.
- The VS Code extension is 0.8.0.

### Fixed
- Array literals made only of string literals are `array[str]` (C++ CTAD
  used to pick `std::vector<const char*>`).

## [0.8.0] - 2026-12-13

### Added
- Layout control: `$align(N)` on classes and fields, `$packed` classes,
  `$bits(N)` bitfields and the compile-time queries `sizeof`, `alignof`,
  `offsetof`.
- Linkage and ABI: `$section("name")` (functions and static fields),
  `$export` (C linkage + default visibility), `$cc(...)` calling
  conventions and `$naked` functions.
- Concurrency: `$atomic x += n / -= n / = n` (GCC `__atomic` builtins),
  `$fence[(acquire|release|acq_rel|seq_cst)]`, `$thread t = f(args)` /
  `$join t` (std::thread) and `$syscall(n, args...)` (the raw `syscall`
  instruction on Linux x86-64).
- Exact instructions: `$insn(popcnt|clz|ctz|bswap|pause|nop|rdtsc, x)`.
- `$comptime T x = e` compile-time constants (`constexpr`).

### Fixed
- The interpreter now gives static class fields real storage (reads used to
  return a fresh copy of the initializer and writes were lost) and
  `&obj.field` produces a reference into the field.

## [0.7.0] - 2026-12-13

### Added
- Function values: `func(int) -> int` is a first-class type (parameters,
  variables, class fields, generic arguments). Lambdas and named functions
  can be passed and stored as values.
- GPU kernel language: `$kernel`, `$lane`, `local[T]` workgroup memory,
  `barrier()` and the `exp()` builtin. Kernels stay normal functions on the
  CPU/SIMD/interpreter backends.
- Hex integer literals (`0xDEAD`).
- Layout control: `$align(N)` on classes and fields, `$packed` classes and
  `$bits(N)` bitfields, plus the compile-time queries `sizeof`, `alignof`
  and `offsetof`.
- IjrSDK (`sdk/`): the Device/Tensor AI-compute API with cpu, simd, hybrid
  and gpu backends, memory and cache controls (`sdk/memory.ijr`), and the
  `ai_1k` demo running in all four modes.
- AMD GPU backend in Ijr++ over the amdgpu kernel driver (no Vulkan, no
  ROCm): PM4 submission, GTT/VRAM memory domains, and compiler-lowered
  kernels (vecadd, copy, relu, scale, reverse, softmax, lane, matmul).

### Changed
- VS Code extension 0.7.0: grammar, completions and snippets for the new
  features.

### Fixed
- Lexer: unknown `$`-words stay `$` + identifier instead of being swallowed
  by the `$alloc`/`$balloc`/`$move`/`$const` lookahead.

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
