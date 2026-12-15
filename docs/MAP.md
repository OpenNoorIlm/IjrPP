# Ijr++ Source Map

A complete, file-by-file map of the Ijr++ repository: what each file defines,
what it uses, what uses it, and what it does in plain language.

> **Maintaining this map**
> - Every tracked source file gets one entry: `### <path>` followed by
>   Purpose / Defines / Uses / Used by / Inheritance / Plain language.
> - When you add, rename or delete a file, update its entry (and the index at
>   the bottom) in the same change. `git ls-files` is the source of truth for
>   what must be mapped.
> - Fast way to regenerate the raw facts: `git ls-files` for the file list,
>   `grep -nE '^(class|data|ERROR class|func) ' <file>.ijr` for Ijr++
>   declarations, `grep -n 'inherit'`, and `grep -rn '<name>'` for references.
> - Generated/asset files (images, JSON, HTML) are listed with what they are
>   for, even though there is no code to map in them.
> - The map is grouped by top-level directory, mirroring the repository.

---

## 1. Overview

Ijr++ is a small statically typed language whose compiler **transpiles to
C++17** (C++20 only when the program uses `await` coroutines). The same
front end also feeds a **tree-walking interpreter** for fast debug runs, a
**notebook kernel** and an **embedding C ABI**.

### 1.1 The compilation pipeline (text diagram)

```
  .ijr source text
        |
        v
  +----------------+   characters -> tokens
  | Lexer          |   (src/lexer/lexer.cpp)
  |  token.hpp     |   keyword table, numbers, strings, f-strings,
  |  lexer.hpp     |   operators, INDENT/DEDENT insertion
  +----------------+
        |  vector<Token>
        v
  +----------------+   tokens -> syntax tree
  | Parser         |   (src/parser/parser.cpp,
  |  ast.hpp       |    recursive descent: one method per grammar rule)
  |  ast.cpp       |   -> Ijr::Program (classes, funcs, data, imports...)
  +----------------+
        |  Ijr::Program (AST)
        v
  +----------------+   imports -> files / #include lines
  | ModuleResolver |   (src/module/module.cpp)
  | ModuleLoader   |   merges imported ijr:: modules transitively
  +----------------+
        |  merged Ijr::Program
        v
  +----------------+   rules: self params, duplicates, else arms, loops...
  | SemanticChecker|   (src/sema/sema.cpp)
  +----------------+
        |  checked Ijr::Program
        v
  +----------------+   AST -> C++ text
  | CodeGen        |   (src/codegen/codegen.cpp)
  |  emit_*_runtime|   runtime helper headers emitted on demand
  +----------------+
        |  C++ source (std::string)
        v
  +----------------+   g++ -std=c++17/20 -fwrapv ...
  | g++            |   (invoked by src/main.cpp)
  +----------------+
        |  native binary (or Qt/CMake project)
        v
```

### 1.2 The other execution paths

```
  Ijr::Program --+
                 |
                 +--> Interpreter (src/interp/interp.cpp)  -- run in-process
                 |       used by ijr-interpreter, REPL, notebook, embed
                 |
                 +--> Kernel (src/interp/kernel.cpp)      -- notebook protocol
                 |       stdin/stdout, one persistent session
                 |
                 +--> emit_gpu_kernels (codegen.cpp)      -- $kernel -> GCN ISA
                 |
                 +--> IjrEmbed C ABI (src/embed)          -- run from C/C++
```

### 1.3 Repository layout (top level)

| Path | What lives there |
|---|---|
| `src/` | The compiler, interpreter, notebook kernel, embedding API, Qt project generator and the `jip` package manager |
| `libraries/` | The Ijr++ standard library catalog: 89 packages, each a module plus a test |
| `sdk/` | IjrSDK (AI compute on CPU/GPU), memory helpers and the raw AMD GPU backend |
| `torch/` | A Torch-style tensor/autograd/optimizer layer written in Ijr++ |
| `torch_ijrsdk/` | Python/C++ PyTorch backend over the IjrSDK C ABI |
| `notebook/` | Qt/QML Ijr-Notebook front end and its kernel client |
| `teacher/` | Qt/QML Ijr-Teacher front end |
| `installer/` | The Ijr-Installer GUI and its Ijr++ core |
| `extension/` | VS Code language extension |
| `examples/` | Small example programs |
| `benchmarks/` | Ijr++ vs hand-written C++ benchmarks |
| `docs/` | Language docs, runtime docs, grammar and this map |
| `libs/registry/` | jip package registries (c, cpp, ijr) |
| `tests/` | Feature, grammar, interpreter, module, semantic and ABI tests |
| `.github/` | CI workflow |

---

## 2. `src/` - the compiler and tools

`src/` holds 25 tracked files: the C++17 front end (lexer, parser, sema,
codegen, module resolution), the interpreter, the notebook kernel, the
embedding API, the Qt project generator, the CLI driver and `jip`.

### src/main.cpp
- **Purpose:** the CLI driver - parses flags, reads/lexes/parses a file, then
  dispatches to check / dump-AST / emit-C++ / resolve / compile / test / run /
  REPL / kernel / GPU emit.
- **Defines:** `main()`, `print_usage()`, and in an anonymous namespace
  `CompileOpts` (all compile flags), `dir_of`, `base_name`, `strip_ext`,
  `shell_quote`, `fnv1a`, `hex64`, `file_exists`, `cache_root`, `emit_cpp`,
  `build_native_objects`, `run_sanitized`, `do_compile`, `parse_file`,
  `print_diagnostic`.
- **Uses:** every front-end module (`lexer/lexer.hpp`, `parser/parser.hpp`,
  `sema/sema.hpp`, `codegen/codegen.hpp`, `module/module.hpp`,
  `qt/qtproject.hpp`, `interp/interp.hpp`, `interp/kernel.hpp`, `diag.hpp`).
- **Used by:** nothing (the executable entry point; built by `Makefile`).
- **Inheritance:** none.
- **Plain language:** this is the "front door" program. It decides what the
  user asked for (`ijr-parse --emit-cpp`, `ijr-compile compile`, ...), turns
  the source file into a syntax tree, runs the requested stage, and for real
  compilation writes the generated C++ into a cache directory (keyed by a
  hash), calls `g++`, and copies the resulting binary next to the user. For
  native imports (`asm::`, `rust::`, `zig::`, `d::`, `go::`) it also builds the
  imported source into an object/archive and appends it to the link line, and
  it folds the native source text into the cache key.

### src/diag.hpp
- **Purpose:** the structured compiler error type.
- **Defines:** `Ijr::Diagnostic : std::runtime_error` with `line`, `col`,
  `hint`.
- **Uses:** `<stdexcept>`, `<string>`.
- **Used by:** `src/main.cpp` (`print_diagnostic`), the interpreter and any
  code that throws a located error.
- **Inheritance:** `Diagnostic` extends `std::runtime_error`.
- **Plain language:** an error that also remembers *where* it happened (line
  and column) and an optional hint, so the driver can print the offending
  source line with a caret under it.

### src/lexer/token.hpp
- **Purpose:** the token vocabulary shared by lexer and parser.
- **Defines:** `enum class TokenKind` (keywords, literals, operators,
  `NEWLINE`, `INDENT`, `DEDENT`, `EOF_TOK`) and `struct Token { kind, text,
  line, col }`.
- **Uses:** `<string>`.
- **Used by:** `lexer.hpp/.cpp`, `parser.hpp/.cpp`.
- **Inheritance:** none.
- **Plain language:** a token is one "word" of the language after splitting
  the raw text - a number, a name, a symbol, a keyword - tagged with what kind
  it is and where it came from.

### src/lexer/lexer.hpp
- **Purpose:** declaration of the tokenizer.
- **Defines:** `class Lexer` with `tokenize()` and private helpers
  (`peek`, `advance`, `eof`, `skip_inline_whitespace`, `make`, `lex_number`,
  `lex_ident`, `lex_string`, `lex_fstring`, `lex_op`).
- **Uses:** `token.hpp`, `<vector>`, `<string>`.
- **Used by:** `lexer.cpp`, `main.cpp`, `module.cpp`, `interp.cpp` (cell
  parsing), `embed/ijr_embed.cpp`.
- **Inheritance:** none.
- **Plain language:** the interface of the "splitter" that turns source
  characters into tokens.

### src/lexer/lexer.cpp
- **Purpose:** the actual tokenizer.
- **Defines:** the `KEYWORDS` lookup table and every `Lexer` method;
  `tokenize()` also inserts `INDENT`/`DEDENT` tokens Python-style.
- **Uses:** `lexer.hpp`, `<cctype>`, `<unordered_map>`, `<stdexcept>`.
- **Used by:** `main.cpp`, `module.cpp`, `embed/ijr_embed.cpp`,
  `interp.cpp`.
- **Inheritance:** none.
- **Plain language:** reads one character at a time. It knows backtick
  comments, decimal/hex/scientific numbers, identifiers (and whether they are
  keywords), strings and f-strings, all operators, and it watches leading
  spaces so the parser can see blocks begin and end.

### src/parser/ast.hpp
- **Purpose:** the abstract syntax tree - one node struct per language
  production.
- **Defines:** `TypeNode`, `ParamNode`/`ParamKind`, `BinOp`, `UnOp`,
  `EKind` + `Expr` and ~28 expression nodes (`IntLit`, `BinaryExpr`,
  `CallExpr`, `LambdaExpr`, `AwaitExpr`, ...), `SKind` + `Stmt` and statement
  nodes (`VarDecl`, `IfStmt`, `ForStmt`, ...), `BlockStmt` (a same-scope
  statement group), `ElseArm`, `ElseExpr`,
  `FuncDecl`, `FieldDecl`, `PropertyDecl`, `ClassDecl`, `ErrorClassDecl`,
  `DataDecl`, `ImportDecl`, `UsingDecl`, `IncludeDecl`, `TemplateParam`,
  `TypeConstraint`, `Access`, and `Program`.
- **Uses:** `<string>`, `<vector>`, `<memory>`, `<set>`, `<iostream>`.
- **Used by:** parser, sema, codegen, module, interpreter.
- **Inheritance:** `Expr` and `Stmt` are abstract bases; every concrete node
  derives from one of them (e.g. `VarDecl` is the base of `ScopedDecl` and
  `RefDecl`).
- **Plain language:** after parsing, a program is a tree of objects: "program
  containing a function, whose body is an if statement, whose condition is a
  binary expression...". Everything downstream walks this tree instead of the
  text.

### src/parser/ast.cpp
- **Purpose:** `dump()` implementations that pretty-print the AST as indented
  S-expressions, plus `TypeNode::to_str()`.
- **Defines:** `binop_str`, `indent`, every node's `dump` (including
  `BlockStmt::dump`), `TypeNode::to_str`, `Program::dump`.
- **Uses:** `ast.hpp`.
- **Used by:** `main.cpp` (`--dump-ast`).
- **Inheritance:** none.
- **Plain language:** turns the tree back into readable text so a developer
  can see what the parser understood (`--dump-ast`).

### src/parser/parser.hpp
- **Purpose:** declaration of the recursive-descent parser.
- **Defines:** `struct FatalParse : std::runtime_error` and `class Parser`
  with one method per grammar production (types, params, top level, class
  bodies, statements, all expression precedence levels), scope tracking for
  Python-like declarations, await-context tracking and template parameters.
- **Uses:** `lexer/token.hpp`, `ast.hpp`, `<vector>`, `<memory>`, `<utility>`,
  `<stdexcept>`.
- **Used by:** `parser.cpp`, `main.cpp`, `module.cpp`, `embed`, `interp`.
- **Inheritance:** none.
- **Plain language:** the "reader" that knows the language grammar: given
  tokens, it builds the tree one rule at a time.

### src/parser/parser.cpp
- **Purpose:** the full grammar implementation.
- **Defines:** every `Parser::` method - `parse_program`, `parse_import`,
  `parse_using`, `parse_top_decl` (decorators `@`/`$`/`Risk Try`/generics),
  `parse_class`, `parse_error_class`, `parse_data`, `parse_func`,
  `parse_field`, `parse_property`, `parse_statement_inner` (all `$`-statements,
  loops, declarations, await, threads...), and the precedence chain
  `parse_expr` -> ... -> `parse_primary`; plus the file-local `cloneType`
  (deep-copies a `TypeNode`, which holds `unique_ptr` generics).
- **Uses:** `parser.hpp`, `ast.hpp`, `lexer/token.hpp`.
- **Used by:** `main.cpp`.
- **Inheritance:** none.
- **Plain language:** the most detailed part of the front end. It reads
  tokens and decides "this is a class declaration", "this is a for loop", "this
  is `a + b * c` with multiplication first", and so on, producing the AST.
  Recent additions: a class scope so fields/properties are known inside method
  bodies, `int x, y` multi-name declarations (desugared to a same-scope
  `BlockStmt`), and type-first parameters (`func f(int x)`).

### src/sema/sema.hpp
- **Purpose:** declaration of the semantic checker.
- **Defines:** `class SemanticChecker` with `check(Program&)` and private
  per-node checks plus `loop_depth_`.
- **Uses:** `parser/ast.hpp`, `<stdexcept>`.
- **Used by:** `sema.cpp`, `main.cpp`.
- **Inheritance:** none.
- **Plain language:** the "rules checker" that runs after parsing, before
  generating code.

### src/sema/sema.cpp
- **Purpose:** implements the semantic rules: data bit widths, self-parameter
  policy, constructor return type, variadic placement, duplicate members,
  valid class kinds, `$alloc`/`$balloc` exclusivity, `break`/`continue` only
  inside loops, non-empty else arms, non-zero for-loop increments.
- **Defines:** all `SemanticChecker::` methods and `func_signature` (used for
  overload/redefinition detection).
- **Uses:** `sema/sema.hpp`, `<set>`, `<string>`.
- **Used by:** `main.cpp` (`--check`, compile, test).
- **Inheritance:** none.
- **Plain language:** catches programs that parse but make no sense - a
  duplicate method, a `break` outside a loop, a constructor with no return
  type - and reports the first one with a clear message.

### src/codegen/codegen.hpp
- **Purpose:** declaration of the C++ emitter.
- **Defines:** `class CodeGen` (emit, preamble includes/declarations,
  SIMD/QML settings, type/expression/statement emitters, coroutine helpers,
  runtime emitters for Dyn/Any/IjrBig/Signal/SIMD/Await, QML bridge) and the
  free `emit_gpu_kernels(Program&)`.
- **Uses:** `parser/ast.hpp`, `<string>`, `<sstream>`, `<vector>`, `<set>`,
  `<map>`.
- **Used by:** `codegen.cpp`, `main.cpp`.
- **Inheritance:** none.
- **Plain language:** the "translator" interface: AST in, C++ text out.

### src/codegen/codegen.cpp
- **Purpose:** the largest file in the repository - turns the checked AST into
  compilable C++.
- **Defines:** every `CodeGen::` method: `emit` (async-propagation fixpoint,
  variadic/template indexes, preamble, program-wide runtime selection),
  `set_preamble_declarations`, `emit_data`, `emit_class`, `emit_error_class`,
  `emit_func`, `stmts_str`, `expr_str`, `fstring_str`, `parseSubExpr`,
  `emit_dyn_runtime`, `emit_any_runtime`, `emit_big_runtime`,
  `emit_signal_runtime`, `emit_simd_runtime`, `emit_await_runtime`,
  `emit_qml_bridge`, plus `emit_gpu_kernels` (lowers `$kernel` functions to
  GCN/AMD GPU ISA).
- **Uses:** `codegen.hpp`, `parser/ast.hpp` (indirectly the lexer/parser for
  f-string sub-expressions).
- **Used by:** `main.cpp`.
- **Inheritance:** none.
- **Plain language:** writes the C++ equivalent of each Ijr++ construct. For
  example an Ijr++ class becomes a C++ struct, `else` arms become `try`/
  `catch`, and special features (`Dyn`, `Any`, big integers, signals, SIMD,
  `await`) get a small runtime prelude emitted only when the program uses
  them. `$kernel` functions can instead be lowered to raw GPU instructions.
  The emitted preamble also defines `operator<<` for `std::vector` and
  `std::pair` so `printl` prints containers readably, and it can contain
  `extern "C"` declarations extracted from imported native sources.

### src/module/module.hpp
- **Purpose:** declarations for import resolution and module merging.
- **Defines:** `enum class ImportRoot { Ijr, Cpp, C, Ext, Native }`,
  `ResolvedImport` (with `language` and `is_native()`), `NativeImportKind`,
  the native API (`native_import_kinds`, `find_native_import_kind`,
  `native_compiler_available`, `native_declarations`, `native_build_command`),
  `class ModuleResolver`, `class ModuleLoader`.
- **Uses:** `parser/ast.hpp`, `<set>`, `<string>`, `<vector>`.
- **Used by:** `module.cpp`, `main.cpp`, `interp/kernel.cpp`.
- **Inheritance:** none.
- **Plain language:** the interface of the "import system": find the file (or
  header) an import names, and glue imported modules into one program.

### src/module/module.cpp
- **Purpose:** resolves `ijr::`, `cpp::`, `c::`, `ext::` and native
  (`asm::`, `rust::`, `zig::`, `d::`, `go::`) imports and merges `ijr::`
  modules transitively (cycle-safe).
- **Defines:** `join_path`, the native-import table and helpers
  (`starts_with`, `ends_with`, `trim_str`, `shell_quote`, `have_command`,
  `native_import_kinds`, `find_native_import_kind`,
  `native_compiler_available`, `read_text_file`, `split_top_level`,
  `rust_type_to_cpp`/`parse_rust_sig`/`extract_rust`,
  `zig_type_to_cpp`/`extract_zig`, `d_type_to_cpp`/`extract_d`,
  `go_type_to_cpp`/`extract_go`, `native_declarations`,
  `native_build_command`), `ModuleResolver::resolve/_import/_ijr/_cpp/_ext/
  _native`, `file_exists`, `find_ijr_file`, `ModuleLoader::load`,
  `rename_decl`, `merge_file`, `merge_program`, `dir_of`.
- **Uses:** `module.hpp`, `lexer/lexer.hpp`, `parser/parser.hpp`,
  `<fstream>`, `<sstream>`, `<set>`, `<map>`, `<cstdio>`, `<cstdlib>`,
  `<cctype>`, `<stdexcept>`.
- **Used by:** `main.cpp`, `interp/kernel.cpp`.
- **Inheritance:** none.
- **Plain language:** when a program says `import ijr::json`, this searches
  `stdlib/`, `libs/ijr/`, the source directory and `--module-path` roots for
  `json.ijr`, parses it, and folds its declarations into the main program.
  `cpp::`/`c::` imports become `#include` lines; `ext::` imports become
  `.ijrh` binding headers. A native import finds e.g. `mathlib.rs`, reads its
  exported C functions and writes matching `extern "C"` declarations into the
  C++, then builds the file with `rustc` and links the object. The language
  table is data: adding a language is one row plus an optional extractor.

### src/interp/interp.hpp
- **Purpose:** public interface of the tree-walking interpreter.
- **Defines:** `ModuleLoaderFn`, `CellKind`, `CellResult`, `HostValue`,
  `FrameInfo`, `FrameValue`, `EvalResult`, `HostAwaitable`, `HostSourceFn`,
  `AwaitStep`, `CoopRun`, `Interpreter` (run, repl, sessions, cells,
  debugger surface, host await integration).
- **Uses:** `parser/ast.hpp`, `<functional>`, `<memory>`, `<string>`,
  `<vector>`.
- **Used by:** `interp.cpp`, `main.cpp`, `kernel.cpp`, `embed/ijr_embed.cpp`,
  and the notebook/teacher/etc. via the CLI.
- **Inheritance:** none (pimpl: holds `std::unique_ptr<Impl>`).
- **Plain language:** the "fast runner" interface - executes a program
  directly without C++ or g++, also powers the REPL, notebook cells and the
  debugger hooks.

### src/interp/interp.cpp
- **Purpose:** the interpreter implementation (~3.8k lines).
- **Defines:** `VK` value tags, `Value`/`ValuePayload`, `VarTable`, `Env`,
  `Object`, `AwaitState`, `FuncVal`, `Fiber`, `RuntimeErr`, `CoutCapture`,
  `InterpImpl` (index, cloning/coercion, `bindSelf`, statement & expression
  evaluation, operator overloading, l-values/assignment, calls, builtins,
  await/fibers, cooperative runs, kernel sessions), and the `Interpreter`/
  `CoopRun`/`HostAwaitable` method bodies behind the pimpl.
- **Uses:** `interp/interp.hpp`, `lexer/lexer.hpp`, `parser/parser.hpp`,
  `parser/ast.hpp`, standard library containers.
- **Used by:** `main.cpp`, `kernel.cpp`, `embed/ijr_embed.cpp`.
- **Inheritance:** none in Ijr terms; `Env`/`Object`/`Fiber` etc. are plain
  structs.
- **Plain language:** walks the syntax tree and performs each operation
  directly - adding numbers, calling functions, creating objects, suspending
  on `await` - so a program runs in milliseconds instead of waiting for g++.
  `bindSelf` makes a method's fields and class parameters visible by name
  (aliasing the real storage), so `value = 0` inside a method writes the field.

### src/interp/kernel.hpp
- **Purpose:** the in-process notebook kernel server.
- **Defines:** `class Kernel` (`exec`, `restart`, `serve`), with the
  length-prefixed stdin/stdout protocol documented in comments.
- **Uses:** `interp.hpp`, `<string>`, `<vector>`.
- **Used by:** `kernel.cpp`, `main.cpp` (`--kernel`).
- **Inheritance:** none.
- **Plain language:** the long-running process behind the notebook: it keeps
  one interpreter session alive, runs each cell, and talks to the UI over
  plain stdin/stdout.

### src/interp/kernel.cpp
- **Purpose:** kernel protocol implementation.
- **Defines:** `g_interrupt`/`onInterrupt`, `writeResult`, `envModulePaths`,
  `envCellTimeout`, and `Kernel::Kernel/exec/restart/serve`.
- **Uses:** `kernel.hpp`, `module/module.hpp`, `<csignal>`, `<cstdlib>`,
  `<iostream>`, `<sstream>`, `<unistd.h>`.
- **Used by:** `main.cpp`.
- **Inheritance:** none.
- **Plain language:** reads commands (`EXEC`, `RESTART`, `QUIT`) from the
  notebook, runs the cell, streams `OUTPUT` chunks, writes a `RESULT`, and
  survives errors and timeouts.

### src/embed/ijr_embed.h
- **Purpose:** the public C ABI for embedding Ijr++ in another program.
- **Defines:** `IJR_RUNTIME_ABI` (4), opaque `IjrEmbed`, `ijr_embed_new`,
  `ijr_embed_runtime_abi`, `ijr_embed_run`, `ijr_embed_last_error`,
  `ijr_embed_free`.
- **Uses:** nothing (C-compatible header).
- **Used by:** `ijr_embed.cpp`, `ijr_embed_test.cpp`, external hosts.
- **Inheritance:** none.
- **Plain language:** a tiny C interface so a game, plugin or tool can run Ijr
  source strings and read back an error message.

### src/embed/ijr_embed.cpp
- **Purpose:** implements the embedding ABI on top of lexer + parser +
  interpreter.
- **Defines:** `struct IjrEmbed { last_error }`, `trim`, `with_location`,
  `StderrCapture`, and the five `extern "C"` functions.
- **Uses:** `ijr_embed.h`, `lexer/lexer.hpp`, `parser/parser.hpp`,
  `interp/interp.hpp`, `<iostream>`, `<sstream>`, `<exception>`.
- **Used by:** hosts linking the embed library; `ijr_embed_test.cpp`.
- **Inheritance:** none.
- **Plain language:** catches every error (including stderr text from the
  interpreter) and returns it as a string instead of crashing the host.

### src/embed/ijr_embed_test.cpp
- **Purpose:** self-test of the embedding ABI (valid program, runtime error,
  parse error, reuse after errors, NULL inputs).
- **Defines:** `check`, `failures`, `main`.
- **Uses:** `ijr_embed.h`, `<cstdio>`, `<cstring>`.
- **Used by:** `make embed-test`.
- **Inheritance:** none.
- **Plain language:** proves the embedding API never crashes and reports
  errors correctly.

### src/qt/qtproject.hpp
- **Purpose:** interface of the native Qt project generator.
- **Defines:** `struct QtProjectOpts` and `write_qt_project`,
  `build_qt_project`.
- **Uses:** `<string>`.
- **Used by:** `qtproject.cpp`, `main.cpp`.
- **Inheritance:** none.
- **Plain language:** describes what a generated Qt project needs (name,
  generated C++, Qt install, debug/release, widgets/console/QML).

### src/qt/qtproject.cpp
- **Purpose:** writes a complete CMake Qt project around the transpiled code
  and can configure/build it.
- **Defines:** `shell_quote`, `ident`, `write_file`, `rename_entry`,
  `cmake_qt_find`, `write_qt_project`, `build_qt_project`.
- **Uses:** `qt/qtproject.hpp`, `<filesystem>`, `<fstream>`, `<iostream>`,
  `<sstream>`, `<cstdlib>`, `<cctype>`, `<stdexcept>`.
- **Used by:** `main.cpp` (`--qt-project`, `--inbuilt-qt`, `--outbuild-qt`,
  `--cmake`).
- **Inheritance:** none.
- **Plain language:** takes the generated C++ (renaming `main` to
  `ijr_main`), adds a Qt bootstrap `main.cpp`, a starter window or QML file, a
  `CMakeLists.txt`, and optionally runs CMake to produce a Qt application.

### src/jip/jip.ijr
- **Purpose:** the Ijr++ package manager, written in Ijr++ itself.
- **Defines:** 37 top-level functions including `IsWindows`, `NullDev`,
  `TempFile`, `Q`, `StartsWith`, `EndsWith`, `Error`, `Run`, `Have`,
  `ReadAll`, plus the install/registry/resolve logic and `main`.
- **Uses:** C++ headers via `import cpp::...` (filesystem/process/string
  helpers) and the Ijr++ standard library.
- **Used by:** `make jip`, `make jip-test`; end users run `jip install ...`.
- **Inheritance:** none declared in this file.
- **Plain language:** a package installer: reads a registry, downloads or
  copies a package (`cpp::`, `c::`, `ijr::`, `py::` or a URL), and puts it
  where imports will find it.

---

## 2b. `src/` deep dive - per function

The per-file entries above say what each file is for. This part goes one level
deeper: every function in the pipeline files, then a walkthrough and a
"where do I add X?" guide. `file:function` references are clickable by search.

### 2b.1 How a source file flows through the compiler

```
main.cpp:main
  -> main.cpp:parse_file
       -> Lexer::tokenize                      (src/lexer/lexer.cpp)
       -> Parser::parse_program                (src/parser/parser.cpp)
  -> ModuleLoader::load                        (src/module/module.cpp)
       -> ModuleResolver::resolve -> resolve_ijr / resolve_cpp / resolve_ext / resolve_native
       -> ModuleLoader::merge_file -> merge_program   (for every ijr:: module)
  -> SemanticChecker::check                    (src/sema/sema.cpp)
  -> main.cpp:emit_cpp
       -> ModuleResolver::resolve              (again, for includes/native declarations)
       -> CodeGen::emit                        (src/codegen/codegen.cpp)
            -> emit_class / emit_error_class / emit_data / emit_func
                 -> stmts_str -> expr_str
            -> emit_*_runtime (only for features the program uses)
  -> main.cpp:do_compile
       -> build_native_objects (for asm/rust/zig/d/go imports)
       -> std::system("g++ ...") -> cached native binary
```

Step by step:

1. **Entry.** `main.cpp:main` reads `argv`, decides an `Action`
   (`Parse`, `Check`, `EmitCpp`, `Resolve`, `Compile`, `Test`, `Run`, `Repl`,
   `Kernel`, `EmitGpu`), and notices whether it was invoked as
   `ijr-compile` / `ijr-interpreter` (same binary, different defaults).
2. **Read + lex + parse.** `main.cpp:parse_file` reads the file, constructs
   `Lexer` and calls `Lexer::tokenize`, which produces a `Token` vector with
   `INDENT`/`DEDENT` markers. `Parser::parse_program` consumes it into an
   `Ijr::Program`.
3. **Merge imports.** `ModuleLoader::load` resolves each `ijr::` import with
   `ModuleResolver::resolve` and recursively merges the imported programs
   (`merge_file` -> `merge_program`), so later stages see one program.
   `cpp::`/`c::` imports are recorded as includes; `ext::` as quoted binding
   headers; native imports as `ResolvedImport` rows with a language.
4. **Check.** `SemanticChecker::check` walks data/class/function declarations
   and bodies, throwing the first semantic error.
5. **Generate C++.** `CodeGen::emit` writes the preamble (includes, native
   `extern "C"` declarations, print helpers), then each declaration through
   `emit_class`/`emit_error_class`/`emit_data`/`emit_func`. Statements go
   through `stmts_str`, expressions through `expr_str`; feature-specific
   runtimes (`emit_await_runtime`, `emit_simd_runtime`, ...) are appended only
   when used.
6. **Compile + cache.** `main.cpp:do_compile` hashes the generated C++ plus
   flags plus native source text into a cache key, builds native objects,
   invokes `g++`, and atomically moves the binary into the cache and then to
   the requested output path.

The **interpreter** replaces steps 5-6: `main.cpp` `Action::Run` ->
`Interpreter::run` -> `InterpImpl::index` + `startCoop` -> `callFunc` ->
`execBlock`/`eval`. The **notebook** wraps that in `Kernel::serve` ->
`Kernel::exec` -> `Interpreter::execCell` -> `InterpImpl::runSnippet`.
The **embedding API** is `ijr_embed_run` -> lexer/parser -> `Interpreter::run`.

### 2b.2 Lexer (`src/lexer/lexer.cpp`)

- `Lexer::Lexer(source)` - stores the source text, position 0, line/col 1.
- `Lexer::peek(ahead)` - the character `ahead` positions on, or `'\0'` at EOF.
- `Lexer::advance()` - consumes one character, tracking line/column.
- `Lexer::eof()` - true when the position reached the end.
- `Lexer::make(kind, text, line, col)` - builds a `Token`.
- `Lexer::skip_inline_whitespace()` - skips spaces/tabs/`\r` and backtick
  comments (comment runs to end of line).
- `Lexer::lex_number()` - decimal, `0x` hex (normalized to decimal) and
  scientific notation; returns `INT_LIT` or `FLOAT_LIT`.
- `Lexer::lex_ident()` - an identifier/keyword; `b'` becomes `BIT_WIDTH`.
- `Lexer::lex_string()` - a `"..."` string with escapes.
- `Lexer::lex_fstring()` - an `f"..."` interpolated string.
- `Lexer::lex_op()` - every punctuation/operator token, including multi-char
  (`->&`, `::`, `<<`, `$alloc`, `#error`, ...).
- `Lexer::tokenize()` - the loop that dispatches to the above and then inserts
  `INDENT`/`DEDENT` around each newline by comparing indentation, ending with
  `EOF_TOK`.

### 2b.3 Parser (`src/parser/parser.cpp`)

**Token/scope helpers**
- `Parser::Parser(tokens)` - stores the token vector.
- `Parser::push_scope()` / `pop_scope()` - enter/leave a name scope.
- `Parser::is_declared(name)` - is a name known in any open scope?
- `Parser::declare(name)` - record a name in the current scope.
- `peek(ahead)`, `advance()`, `check(kind[, ahead])`, `match(kind)` -
  look at/consume tokens.
- `expect(kind, what)` / `expect_ident(what)` - consume or throw a syntax error.
- `skip_newlines()` - consume any `NEWLINE` tokens.

**Types and parameters**
- `parse_type_ref(allow_union)` - a type: `int`, `array[T]`, `Foo[a,b]`,
  pointers, C qualifiers, `$volatile`, unions.
- `parse_param()` / `parse_param_base()` - one parameter in all its forms
  (`int(x)`, `x : int`, `int x`, grouped `int@(a,b)`, `self`, `ref`, `out`,
  `$const`, variadic, default value).
- `parse_constraints(out)` - `where T: Base, U: Other`.
- `cloneType(t)` (file-local) - deep-copies a `TypeNode`.

**Top level**
- `parse_program()` - loop over declarations until EOF; creates `Program`.
- `parse_import()` - `import a::b <ext>` and `from a::b import x as y`.
- `parse_using()` - `using @std`.
- `parse_include()` - `include <x.h>` / `include "x.h"`.
- `parse_top_decl()` - decorators (`@name`, `$alloc`, `$balloc`, `$move`,
  `$SIMD`, `$QML`, `$kernel`, `$naked`, `$cc(...)`, `$export`, `$section(...)`,
  `$packed`, `$align(N)`, `Risk Try/Except`, generics) then dispatch to
  class/error/func/data.

**Classes and data**
- `parse_class(decors, template_params)` - class header, constraints, body;
  now pushes a class scope and declares parameters before the body.
- `parse_class_body(cls)` - members: functions, nested class placeholders,
  properties, fields (declared as they are parsed).
- `parse_error_class()` / `parse_error_body(cls)` - `ERROR class` form.
- `parse_field(acc)` - a field with type, name, `=` initializer, `signal`,
  `$align`, `$bits`, `$section`.
- `parse_property(cls)` - `property x: T get: ... set(v): ...`.
- `parse_data()` - `data Name(type@(fields)) $b'N -> out`.

**Functions and bodies**
- `parse_func(acc, decors, risk_try, risk_except)` - function header
  (generics, params, return type, named returns, constraints, body, await
  tracking).
- `parse_block()` - an indented block until `DEDENT`.
- `parse_block_or_inline()` - indented block *or* a same-line `;` list.
- `parse_inline_list()` - same-line statements separated by `;`.
- `parse_error_arm_list()` - statements inside `( ... )` after `else`.
- `parse_else_arm(el)` - the arm after `else`.
- `parse_statement()` / `parse_statement_inner()` - every statement:
  `$SIMD`, `$comptime`, `$volatile`, `$fence`, `$atomic`, `$thread`, `$join`,
  declarations, `if/while/for/foreach`, `return/break/continue`, `scoped`,
  `ref`, `emit`, `delete`, error calls...
- `parse_bit_suffix(v)` - `b'N` / `b'IDK` after an initializer.

**Expressions** (lowest to highest precedence)
- `parse_expr()` - full expression including `else` fallback.
- `parse_assign()` / `parse_compound(left)` - `=`, `:=`, `+=`, ...
- `parse_ternary()` - `cond ? a : b`.
- `parse_or()` / `parse_and()` - `or` / `and`.
- `parse_bitor()` / `parse_bitxor()` / `parse_bitand()` - `| ^ &`.
- `parse_shift()` - `<< >>`.
- `parse_equality()` - `== !=`.
- `parse_relational()` - `< > <= >=`.
- `parse_additive()` - `+ -`.
- `parse_multiplicative()` - `* / // %`.
- `parse_unary()` - `- not & ~ *` and `$`-intrinsics.
- `parse_postfix()` - calls, indexes, members `.`, `->`, `->&`.
- `parse_call_args(call)` - arguments and keyword arguments.
- `parse_callerr_args(args)` - the argument list of `call @ERROR ...`.
- `parse_primary()` - literals, identifiers, `self`, `(expr)`, tuples,
  lambdas, `alloc`, `new`, arrays, `$syscall`, `$insn`, `$typename`,
  `$fields`, `#error`, `await`.

### 2b.4 Semantic checker (`src/sema/sema.cpp`)

- `SemanticChecker::check(prog)` - runs every rule over data, classes, error
  classes and free functions.
- `check_data(d)` - data must have fields; `$b'` width must fit its kind.
- `check_func(f, in_class)` - constructor return type, self-parameter policy,
  variadic placement, walks the body.
- `check_class(c)` - valid class kind, known `$`-decorators,
  `$alloc`/`$balloc` exclusivity, duplicate functions/fields.
- `check_error_class(c)` - duplicate detection + function rules for
  `ERROR class`.
- `check_stmt(s)` - recurse statements; tracks loop depth for break/continue.
- `check_expr(e)` - recurse expressions; finds `ElseExpr`.
- `check_for(f)` - non-zero increment amount + recurse.
- `check_else(els)` - an else arm must contain a statement; recurse.
- `line_msg(line)` - formats " (line N)".
- `func_signature(f)` - name + parameter types, for overload detection.

### 2b.5 Code generator (`src/codegen/codegen.cpp`)

**Setup/output**
- `CodeGen::pad()` / `line(s)` - indentation and one output line.
- `set_preamble_includes(v)` / `set_preamble_quoted_includes(v)` /
  `set_preamble_declarations(v)` - configure the generated preamble.
- `set_simd_sdk(sdk)` / `set_qml_bridge(on)` - feature switches.

**Types and templates**
- `type_to_str(t)` - an Ijr type as its C++ spelling.
- `template_str(tps)` - `template<...>` header for generic declarations.
- `template_arg_str(e)` - one template argument as C++.
- `func_cname(f)` - the C++ name of a function (mangling/overloads).
- `param_list(f, with_defaults)` - the C++ parameter list.
- `func_return_type(f)` - return type, including coroutine `Task<T>`.
- `can_be_coroutine(f)` / `is_async_func(f)` - coroutine eligibility and async
  propagation.
- `emit_constraint_asserts(f)` and the constraint-vector overload - C++
  `static_assert`s for `where` clauses.

**Top-level emitters**
- `emit(prog)` - the whole program: async fixpoint, variadic/template
  indexes, preamble, runtimes, declarations.
- `emit_data(d)` - a `data` declaration (packed field struct).
- `emit_class(c)` / `emit_error_class(c)` - classes and error classes.
- `emit_func(f, classname)` - one function/method/constructor.
- `emit_qml_bridge(prog)` - the `$QML` object exposed to Qt Quick.

**Statements and expressions**
- `stmts_str(stmts)` - a list of statements as C++ (handles scoping,
  `BlockStmt` without braces, comptime, await...).
- `expr_str(e, as_stmt_position)` - one expression as C++.
- `exprs_csv(args)` - comma-separated call arguments.
- `fstring_str(text)` - lowers an f-string to C++ concatenation.
- `parseSubExpr(code)` - parses an embedded f-string expression.

**Runtime preludes** (emitted only when used)
- `emit_dyn_runtime()` - `ijr::Dyn` variant value.
- `emit_any_runtime()` - `ijr::Any` (`std::any`) value.
- `emit_big_runtime()` - `IjrBig` arbitrary-width integer.
- `emit_signal_runtime()` - `ijr::Signal<T>`.
- `emit_simd_runtime()` - the `SIMD<T>` lane type and operators.
- `emit_await_runtime()` - `Awaitable<T>`, `Task<T>`, `AwaitSource`.

**GPU lowering**
- `emit_gpu_kernels(prog)` - walks `$kernel` functions and emits AMD GCN ISA
  for the patterns it understands. Its helpers include `sameIdent`,
  `isFloatArray`/`isDoubleArray`/`isFloat`/`isDouble`/`isInt`, `inList`,
  `pname`, `isMulIdents`, `matchKernel`, `matchKernel64`, `matchMatmul`,
  `matchMatmul64`, `matchWorkgroup`, `isExpOf`, `isExp64Of`, `matchSoftmax`,
  `matchSoftmax64`, `matchReduce`, `matchReduce64`, `prologue`,
  `buildElementwise`, `emitExp64` and the `GpuAsm` assembler helpers.

### 2b.6 Module resolver/loader (`src/module/module.cpp`)

**Native import helpers** (one table + one extractor per language)
- `starts_with(s,p)` / `ends_with(s,p)` / `trim_str(s)` - small string helpers.
- `shell_quote(s)` - quotes a path for a shell command.
- `have_command(cmd)` - is a tool on `PATH`?
- `native_import_kinds()` - the language table (`asm`/`rust`/`zig`/`d`/`go`
  with extensions and required compiler).
- `find_native_import_kind(language)` - one table row.
- `native_compiler_available(language)` - checks the compiler (for D, `ldc2`
  or `dmd`).
- `read_text_file(path)` - loads a source file for extraction.
- `split_top_level(s, sep)` - splits on a separator outside `()[]{}<>` and
  strings (parameter lists).
- `rust_type_to_cpp(t)` - maps Rust types (`i32` -> `int32_t`, `&mut T` ->
  `T*`, ...).
- `parse_rust_sig(sig)` - turns `extern "C" fn` text into a C++ declaration.
- `extract_rust(text)` - finds `#[no_mangle]` exported functions.
- `zig_type_to_cpp(t)` / `extract_zig(text)` - the same for Zig `export fn`.
- `d_type_to_cpp(t)` / `extract_d(text)` - the same for D `extern (C)`.
- `go_type_to_cpp(t)` / `extract_go(text)` - the same for Go `//export`.
- `native_declarations(language, source_path)` - the `extern "C"` block for a
  native source (empty for asm).
- `native_build_command(language, source, object)` - the compiler command that
  produces an object/archive, or `""` when the compiler is missing.

**Resolution**
- `ModuleResolver::file_exists(path)` - does the file exist?
- `ModuleResolver::resolve(prog, source_dir, search_paths)` - resolves every
  import/using and stores `ResolvedImport` rows.
- `ModuleResolver::resolve_import(im)` - dispatches on the root
  (`ijr`/`cpp`/`c`/`ext`/native language).
- `ModuleResolver::resolve_native(im, kind)` - finds e.g. `mathlib.rs` by the
  same source-dir / `--module-path` rules, including nested paths and an
  explicit extension.
- `ModuleResolver::find_ijr_file(base, ext)` - `.ijr` then `.rsijr` (or an
  explicit extension).
- `ModuleResolver::resolve_ijr(im)` - searches `stdlib/`, `libs/ijr/`, source
  dir and module paths.
- `ModuleResolver::resolve_cpp(im)` - `cpp::`/`c::` -> `#include <...>`.
- `ModuleResolver::resolve_ext(im)` - `ext::` -> `bindings/<name>.ijrh`.

**Merging**
- `dir_of(path)` - the directory part of a path.
- `ModuleLoader::load(prog, source_dir, search_paths)` - merges every
  top-level `ijr::` import (and applies from-import aliases).
- `ModuleLoader::rename_decl(prog, from, to)` - renames a merged declaration
  for `from ... import x as y`.
- `ModuleLoader::merge_file(prog, path, dir)` - reads/parses a module,
  recurses into its imports, then merges it (cycle-safe via `visited_`).
- `ModuleLoader::merge_program(dst, src)` - moves declarations and ORs the
  feature flags.

### 2b.7 Interpreter (`src/interp/interp.cpp`)

**Value model and helpers**
- `as<T>(p)` - fast type-id checked cast (used instead of `dynamic_cast` in
  hot paths).
- `ValuePayload` / `Value` - a tagged runtime value (`VK`: Null, Int, Float,
  Bool, Str, Char, Array, Object, Func, Error, Ref, Await) with cheap copies.
- `VarTable` - a flat name -> cell table (linear search, faster than a hash
  map for small scopes).
- `Env` - a scope: variable table + parent.
- `FrameRecord` - one call-stack frame for the debugger.
- `Object` - a class instance (class name, fields).
- `AwaitState` - a pending awaitable.
- `FuncVal` - a callable (function/lambda, closure, self, template args).
- `Fiber` - a resumable execution stack for `await`.
- `BreakSig` / `ContinueSig` / `TimeoutSig` / `InterruptSig` / `RuntimeErr` -
  non-local control-flow and error carriers.
- `fiberEntry()` - starts a fiber.
- `Value` accessors (`payload`, `s`, `arr`, `obj`, `fn`, `ref`, `aw`) and the
  `VarTable`/`Env` container methods (`begin`, `end`, `size`, `clear`, `find`,
  `emplace`, `erase`, `declare`, `field`) - plumbing for the value model.
- `wrap32(v)` - 32-bit wrapping arithmetic (the language's `int`).
- `mkInt`, `mkFloat`, `mkBool`, `mkStr`, `mkChar`, `mkNull`, `mkArray`,
  `mkError`, `mkFunc` - value constructors.
- `decodeEscapes(raw)` - C-style string escapes.
- `valueTypeName(v)` - the Ijr type name of a value.
- `hostToValue(HostValue)` - converts a host callback result.
- `truthy(v)`, `asInt(v)`, `asFloat(v)`, `isNum(v)` - coercion helpers.
- `fmtFloat(d)` / `toStr(v)` - the language's value formatting.
- `defaultForType(t)` - a zero value for a type.
- `CoutCapture` - redirects stdout while a cell runs (also streams chunks).
- `joinLines`, `blankLine`, `indentedLine`, `parsesAsDecls` - cell parsing
  helpers.

**`InterpImpl` - state and indexing**
- `injectHostBindings()` - installs host awaitables as Ijr globals.
- `index(prog)` - builds the function/class/error/data lookup tables.
- `checkDeadline()` - aborts an over-time cell.
- `child(env)` - a nested scope.
- `getVar(env, name, line)` - variable lookup through scopes/globals.
- `debugEval(frame, code)` - evaluate an expression in a paused frame.

**Values and types**
- `cloneValue(v, depth)` - value-semantics copy (arrays/objects).
- `sliceTo(v, to)` - slices a derived object into a base type.
- `coerceToType(t, v)` / `sliceToHeld(held, v)` - implicit conversions.
- `fieldIsPointer(o, name)` - is a field declared as a pointer?
- `isOrInherits(have, want)` / `matchesConstraint(v, want)` /
  `matchesConstraintType(have, want)` / `checkConstraints(fn, args)` -
  `where`-constraint checks.

**Statements**
- `execBlock(body, env)` - runs statements in one scope until a non-local
  exit.
- `execScoped(body, env)` - runs them in a child scope.
- `execStmt(s, env)` - one statement (all `SKind`s, including `BlockStmt`).
- `execVarDecl(v, env)` - a declaration with initializer/coercion.
- `evalWithElse(e, env, els)` - evaluates an expression with an else arm.

**Await and fibers**
- `completeAwait(aw, v)` - marks an awaitable ready.
- `pruneAwaitables()` - drops dead handles.
- `awaitTurn()` - polls host sources for one turn.
- `driveAwait(aw)` - advances an awaitable.
- `callCallback(fn)` - calls a host/Ijr callback.
- `awaitWait(aw)` / `awaitValue(v)` - suspend until ready / await a value.
- `runFiber(body)` - runs a body on a resumable fiber.

**Cooperative (host-driven) runs**
- `findCoop(id)`, `unwindCoop(run)`, `closeCoop(id)`, `closeAllCoops()`,
  `finishCoop(run)`, `resumeCoop(run)`, `stepCoop(id, poll)` - lifecycle and
  stepping.
- `startFiber(run, fv, args)` / `startCoop(prog, args)` / `startCall(baseId,
  function, args)` - begin a run or a nested call.
- `bindCoop(id, name)` - bind an awaitable to an Ijr global of one run.

**Calls and objects**
- `callFunc(fv, args, kwargs, line)` - calls a function/lambda: binds
  parameters, runs the body on a fiber if it can await.
- `bindSelf(env, sv)` - binds `self` plus every field/class-param name
  (aliasing their real cells) so method bodies can use them bare.
- `prepareRefArgs(f, c, env, args)` - materializes lvalue arguments for
  `ref`/`out` parameters.
- `callValue(callee, args, kwargs, line)` - dispatches a call to a function,
  method, builtin or operator.
- `defaultMemberValue(t, env)` - a default field value.
- `inheritFields(o, base)` - copies base-class fields into an object.
- `typeArgNames(t)` / `exprTypeArg(e)` - template argument names.
- `runConstructor(o, args, line)` - runs `InMySelf`.
- `findMethod(cls, name)` / `findProp(cls, name)` - member lookup through the
  inheritance chain.
- `makeErrorValue(type, args, env, warning)` / `formatErrorObject(o, ov)` -
  `ERROR` values.
- `nativeMember(obj, name, args, hasArgs)` - built-in members (size, push_back,
  substr, ...).

**Builtins and expressions**
- `isBuiltin(n)` / `callBuiltin(n, args)` - the built-in function set
  (`printl`, `int`, `str`, `len`, `input`, ...).
- `parseSubExpr(code)` - parses an embedded expression (f-string holes).
- `evalFString(text, env)` - evaluates an f-string.
- `eval(e, env)` - evaluates any expression node.
- `evalBinary(b, env)` - a binary operator (with overload lookup).
- `overloadName(op)` - the Ijr method name for an operator symbol.
- `tryOperator(a, b, op, out)` - user-defined operator dispatch.
- `applyBinary(op, l, r)` - the built-in operator semantics.
- `equals(a,b)` / `less(a,b)` - comparisons.
- `ptrAddress(v, isPtr)` / `isElemPtr(v)` / `elemPtrShift(p, n)` - pointer
  arithmetic.
- `is_lvalue(e)` / `lvalueSlot(e, env)` - can an expression be assigned to,
  and where does it live?
- `strCharSlot(base, s, i)` - the writable slot of `s[i]`.
- `assignThrough(target, v)` / `readThrough(target)` - write/read a slot.
- `assign(target, v, env)` - assignment (plain and through fields/indexes).
- `compoundAssign(target, op, rhs, env)` - `+=` etc. with the target evaluated
  once.
- `compoundOp(op)` - the `BinOp` for a compound operator.
- `evalCall(c, env)` - a call expression.

**Persistent sessions**
- `parseProgram(src)` - lex+parse one snippet.
- `mergeDecls(sub, skipFunc)` - registers a cell's declarations and keeps the
  snippet alive.
- `cellLine(n)` / `adjustLineMentions(msg)` - map wrapped error lines back to
  what the user typed.
- `startSession(p)` / `restartSession()` - start/reset a session.
- `runSnippet(code, mainCell, capture, timeout, onOutput)` - the heart of a
  cell: split declarations from statements, merge, run, catch every error.

**Public `Interpreter` / `CoopRun` / `HostAwaitable` methods**
- `Interpreter()` / `~Interpreter()` - create/destroy (closes runs).
- `HostAwaitable::ready()` / `complete(v)` - host side of an awaitable.
- `create_host_awaitable(name)` / `release_host_awaitable(name)` /
  `add_host_source(poll)` - host integration.
- `run(prog, args)` - run `main`.
- `runCooperative(prog, args)` - start a host-driven run.
- `index(prog)` - pre-index a program.
- `callInRun(run, function, args)` - call a function inside a live run.
- `bindAwaitable(run, name)` - private run binding.
- `stepRun(id, poll)` / `runStatus(id)` / `runExitCode(id)` / `runError(id)` /
  `closeRun(id)` - private run backing.
- `CoopRun::bindAwaitable(name)` / `step()` / `resume()` / `status()` /
  `exitCode()` / `errorMessage()` / `close()` - the public handle.
- `repl(prog)` - persistent interactive session.
- `startSession(prog)` / `restartSession()` / `execCell(code, kind, timeout,
  onOutput)` - notebook session.
- `setModuleLoader(fn)` / `setModulePaths(paths)` - imports inside cells.
- `setInterruptCheck(fn)` - the Stop button hook.
- `setSourceName(name)` / `callStack()` / `frameLocals(frame)` /
  `evalInFrame(frame, expr)` / `setPauseHook(hook)` / `clearPauseHook()` -
  debugger surface.

### 2b.8 Where do I add X?

**A new keyword**
1. `src/lexer/token.hpp`: add the name to `TokenKind`.
2. `src/lexer/lexer.cpp`: add `{"word", TokenKind::WORD_KW}` to `KEYWORDS`.
3. `src/parser/parser.cpp`: use it in the production that should accept it
   (and in `parse_top_decl` if it starts a declaration).
4. `docs/LANG.md`: document it. Add a `tests/grammar/<feature>.ijr` (and an
   interpreter twin in `tests/interp/` when the interpreter supports it).
5. Update `docs/MAP.md` (token.hpp/lexer.cpp/parser.cpp entries + index).

**A new binary operator**
1. `src/lexer/token.hpp`: a `TokenKind` for the symbol.
2. `src/lexer/lexer.cpp`: `lex_op()` recognizes it (multi-char first).
3. `src/parser/ast.hpp`: add it to `enum class BinOp`.
4. `src/parser/parser.cpp`: add it at the right precedence level (e.g.
   `parse_additive` for `+`).
5. `src/parser/ast.cpp`: `binop_str()` for `--dump-ast`.
6. `src/sema/sema.cpp`: any static rule (`check_expr`).
7. `src/codegen/codegen.cpp`: `expr_str()` emits the C++ operator (or an
   overload call).
8. `src/interp/interp.cpp`: `applyBinary()`, `overloadName()`,
   `compoundOp()` if it supports `op=`.
9. Test it in `tests/grammar/` and `tests/interp/`, then update this map.

**A new builtin function**
1. `src/interp/interp.cpp`: `isBuiltin(name)` and `callBuiltin(name, args)`.
2. If compiled code must have it too: `src/codegen/codegen.cpp` (a helper in
   the preamble or a runtime emitter) and possibly a `Program::uses_*` flag
   in `src/parser/ast.hpp` set by the parser.
3. `docs/LANG.md` + a test. Update this map.

**A new runtime helper (emitted C++ prelude)**
1. `src/codegen/codegen.hpp`: declare `emit_<feature>_runtime()` and any
   `CodeGen` state.
2. `src/codegen/codegen.cpp`: implement it and call it from `emit()` when the
   feature is used.
3. `src/parser/ast.hpp`: add `Program::uses_<feature>`; set it in the parser
   where the construct is parsed.
4. `docs/runtime_abi.md`: bump `kRuntimeAbi` in `codegen.cpp` if the surface
   changes, and document the symbols; `tests/runtime_abi/main.ijr` +
   `check_runtime_abi.py` verify it.
5. Update this map.

**A new test**
1. Pick the suite: `tests/grammar/` (must compile+run), `tests/interp/`
   (interpreter), `tests/e2e/` (whole program), `tests/module/` (imports),
   `tests/sema/` (must be rejected), `tests/compile_fail/` (C++ rejects),
   `tests/tb/` (testbench), `tests/brute/` (feature coverage).
2. Add the file; if it needs a new Makefile target, add one.
3. For a standard-library test, put `<pkg>_test.ijr` next to the module.
4. Run `make test sema codegen module e2e` (or the matching target), then add
   the file's entry to this map and its declarations to the index.

**A new native import language** (bonus)
1. `src/module/module.cpp`: add one row to `native_import_kinds()` (language,
   extensions, compiler) plus, if it exports C functions, an extractor
   (`<lang>_type_to_cpp` / `extract_<lang>`) and a build command case in
   `native_build_command`.
2. Add `tests/module/native_<lang>.ijr` + a source file, and a Makefile check.
3. Document it in `docs/LANG.md` and here.

---

## 3. `sdk/` - IjrSDK, memory helpers and the raw AMD GPU backend

The SDK is the AI-compute layer: one backend-agnostic API (`Device`, `Tensor`,
`vecadd`, `matmul`, `softmax`, ...) with CPU and AMD GPU backends. The
`amd_*.ijr` files talk to the kernel driver directly (no Vulkan/ROCm/libdrm).

### sdk/sdk.ijr
- **Purpose:** the IjrSDK core: portable tensors and compute ops across backends.
- **Defines:** `ERROR class SdkError`, math helpers (`sdk_exp`, `sdk_sqrt`,
  `sdk_log`, `sdk_abs`, `sdk_floor`, `sdk_ceil`, `sdk_round` - floor-based,
  ties-to-even - `sdk_sin`, ...), the `Device`/`Tensor` API and the
  elementwise, matmul, reduction, softmax and relu operations (79 top-level
  declarations). `trunc` is no longer an SDK op: rounding toward zero falls
  back to the CPU kernels.
- **Uses:** no Ijr++ imports; it uses built-in C++ math/allocation.
- **Used by:** `sdk/sdk_test.ijr`, `sdk/ai_demo.ijr`, `sdk/ai_1k.ijr`,
  `torch/torch.ijr`, `torch_ijrsdk/bridge.ijr`, `sdk/amd_gpu.ijr`.
- **Inheritance:** `SdkError` is an `ERROR class`.
- **Plain language:** the "AI toolbox" - it stores numbers in tensors (grids
  of numbers) and provides the operations neural networks need, choosing a
  CPU or GPU backend underneath.

### sdk/sdk_test.ijr
- **Purpose:** core and CPU-backend test of IjrSDK.
- **Defines:** `near`, `near64`, `main`.
- **Uses:** `import ijr::sdk`.
- **Used by:** `make sdk-test`.
- **Inheritance:** none.
- **Plain language:** checks the tensor ops produce the expected numbers on
  the CPU backend.

### sdk/memory.ijr
- **Purpose:** explicit memory/cache control: where data lives, alignment,
  prefetch, fences, huge pages.
- **Defines:** `class MemSpace`, `class CachePolicy`, `CacheLineSize`,
  `PageSize`, `AlignUp`, `PageAlloc`, `PageFree`, `Prefetch`, `Fence`,
  `HugePages` (13 declarations).
- **Uses:** C++ headers for allocation and cache intrinsics.
- **Used by:** `sdk/memory_test.ijr`; any program that imports `ijr::memory`.
- **Inheritance:** none.
- **Plain language:** low-level tools for programmers who care exactly where
  bytes live and how the CPU caches them.

### sdk/memory_test.ijr
- **Purpose:** exercises the memory/cache controls.
- **Defines:** `main`.
- **Uses:** `import ijr::memory`.
- **Used by:** `make memory-test`.
- **Inheritance:** none.
- **Plain language:** verifies alignment, page allocation and prefetch work.

### sdk/amd_probe.ijr
- **Purpose:** first step of the from-scratch AMD backend: open the kernel
  render node and query device/memory info.
- **Defines:** `DevInfo`, `MemInfo`, `main`.
- **Uses:** the amdgpu kernel ABI header for struct layouts.
- **Used by:** `make amd-probe`.
- **Inheritance:** none.
- **Plain language:** asks the Linux GPU driver "what hardware is this and how
  much memory does it have?" using only Ijr++.

### sdk/amd_mem.ijr
- **Purpose:** allocate a GEM buffer through amdgpu, map it to CPU and GPU,
  round-trip data, then unmap/free.
- **Defines:** `main`.
- **Used by:** `make amd-mem`.
- **Inheritance:** none.
- **Plain language:** proves Ijr++ can get memory the GPU can read and write.

### sdk/amd_memspace.ijr
- **Purpose:** compare GTT (system RAM) vs VRAM (dedicated GPU memory) by
  allocating the same buffer in both and round-tripping a pattern.
- **Defines:** `RoundTrip`, `main`.
- **Used by:** `make amd-memspace`.
- **Inheritance:** none.
- **Plain language:** shows where GPU memory physically lives and that both
  kinds work.

### sdk/amd_cachepolicy.ijr
- **Purpose:** map one GTT buffer at several GPU virtual addresses with
  different cache policies and verify each mapping.
- **Defines:** `CheckPolicy`, `main`.
- **Used by:** `make amd-cachepolicy`.
- **Inheritance:** none.
- **Plain language:** tests how caching hints change what the GPU sees.

### sdk/amd_cs.ijr
- **Purpose:** command submission: create an amdgpu context, a BO list and an
  IB (a PM4 NOP), submit it to the compute ring, wait on a fence, read the
  fence sequence the GPU wrote.
- **Defines:** `IbDwords`, `main`.
- **Used by:** `make amd-cs`.
- **Inheritance:** none.
- **Plain language:** teaches the GPU to execute a tiny command buffer and
  signal when it is done.

### sdk/amd_dispatch.ijr
- **Purpose:** the first compute dispatch: build a PM4 stream that programs
  compute registers, dispatch one workgroup of a trivial shader, wait and read
  the fence.
- **Defines:** `Pkt3`, `EmitSetSh`, `EmitDispatch`, `IbMap`, `GemCreate`,
  `GemVa`, `main`.
- **Used by:** `make amd-compute`; its helper pattern is repeated in
  `amd_gpu.ijr` and `amd_vecadd.ijr`.
- **Inheritance:** none.
- **Plain language:** actually runs a (trivial) program on the GPU.

### sdk/amd_vecadd.ijr
- **Purpose:** vector addition on the GPU using the dispatch machinery.
- **Defines:** `Pkt3`, `EmitSetSh`, `EmitDispatch`, `IbMap`, `GemCreate`,
  `GemVa`, `main`.
- **Used by:** `make amd-vecadd`.
- **Inheritance:** none.
- **Plain language:** adds two arrays on the GPU and checks the result.

### sdk/amd_gpu.ijr
- **Purpose:** the full GPU backend (80 declarations): GEM allocation and VA
  mapping, PM4 command building, dispatch, and kernels for elementwise math,
  reductions and matmul.
- **Defines:** `Pkt3`, `EmitSetSh`, `EmitDispatch`, `IbMap`, `GemCreate`,
  `GemVa`, `GemUserptr`, `GemClose`, `IsPageAligned`, `UserptrMap`, and the
  `Gpu*` kernel entry points (`GpuMap`, `GpuMap64Args`, ...).
- **Uses:** `import ijr::sdk`, `import ijr::memory`, the amdgpu ABI header.
- **Used by:** `sdk/amd_gpu_test.ijr`, `sdk/amd_matmul_bench.ijr`,
  `sdk/amd_userptr_bench.ijr`, `torch_ijrsdk/bridge.ijr`.
- **Inheritance:** none.
- **Plain language:** the "GPU driver in Ijr++": allocates GPU memory, uploads
  hand-written machine-code kernels, launches them and reads results back.

### sdk/amd_gpu_test.ijr
- **Purpose:** runs every lowered kernel on the GPU and compares with
  tolerances (f32/f64).
- **Defines:** `Check`, `CheckD`, `CheckRaw64`, `CheckTol`, `CheckNear`,
  `ToArr64`, `ArrTensor64`, `ToArr`, `Sqrt64`, `Near`, `main`.
- **Uses:** `import ijr::amd_gpu`, `import ijr::sdk`.
- **Used by:** `make amd-gpu`.
- **Inheritance:** none.
- **Plain language:** the correctness test suite for the GPU backend.

### sdk/amd_matmul_bench.ijr
- **Purpose:** times 256x256 f32 and f64 matmul dispatches and reports FLOP/s.
- **Defines:** `NowNs`, `Near`, `main`.
- **Uses:** `import ijr::amd_gpu`.
- **Used by:** `make amd-matmul-bench`.
- **Inheritance:** none.
- **Plain language:** measures how fast the GPU multiplies matrices.

### sdk/amd_userptr_bench.ijr
- **Purpose:** compares the copy path against GEM userptr for a 4 MiB tensor
  input.
- **Defines:** `NowNs`, `Check`, `FillFloats`, `main`.
- **Uses:** `import ijr::amd_gpu`.
- **Used by:** `make amd-userptr`.
- **Inheritance:** none.
- **Plain language:** measures whether letting the GPU read caller memory
  directly is faster than copying it.

### sdk/gpu_regs.ijr
- **Purpose:** read the GPU's compute register block through the driver's
  `READ_MMR_REG` query.
- **Defines:** `Show`, `main`.
- **Used by:** `make amd-probe`-style manual runs.
- **Inheritance:** none.
- **Plain language:** inspects hardware registers to understand the GPU.

### sdk/ai_demo.ijr
- **Purpose:** a tiny AI demo: logistic regression on two clusters using
  Tensor, matmul, sum, scale and vecadd.
- **Defines:** `sigmoid`, `main`.
- **Uses:** `import ijr::sdk`.
- **Used by:** `make ai-demo` (sdk targets).
- **Inheritance:** none.
- **Plain language:** trains the simplest possible neural network.

### sdk/ai_1k.ijr
- **Purpose:** a ~1K-parameter neural net: train from scratch, fine-tune after
  growing the hidden layers, then evaluate.
- **Defines:** `sigmoid`, `randf`, `zeros`, `class Net`, `make_data`,
  `make_labels`, `main`.
- **Uses:** `import ijr::sdk`.
- **Used by:** `make ai-1k`.
- **Inheritance:** none.
- **Plain language:** a small end-to-end machine-learning example.

### sdk/README.md
- **Purpose:** documentation for the SDK (`sdk/`): API, backends, build/run targets.
- **Defines:** nothing (prose).
- **Used by:** humans.

---

## 4. `torch/` - Torch-style layers on IjrSDK (written in Ijr++)

### torch/torch.ijr
- **Purpose:** `ijr::torch`: a Torch-style tensor API over IjrSDK, with
  autograd graph tracking.
- **Defines:** `ERROR class TorchError`, `class TGraph`, `TLeaf`, `TNode`,
  `TGadd`, `TGrad`, `TReset`, `TopoVisit`, `TAddEl`, `TSubEl`, and 31
  top-level declarations total (elementwise ops, matmul, reductions, backward).
- **Uses:** `import ijr::sdk`.
- **Used by:** `torch/torch_test.ijr`, `torch/nn.ijr`, `torch/optim.ijr`,
  `torch/torch_train.ijr`, `torch/autograd_test.ijr`, `torch/nn_test.ijr`.
- **Inheritance:** `TorchError` is an `ERROR class`.
- **Plain language:** the "tensor math with automatic gradients" layer - the
  Ijr++ cousin of PyTorch.

### torch/torch_test.ijr
- **Purpose:** shapes, elementwise ops and device compute tests.
- **Defines:** `main`.
- **Uses:** `import ijr::torch`.
- **Used by:** `make torch-test`.
- **Inheritance:** none.
- **Plain language:** checks the tensor layer numerically.

### torch/nn.ijr
- **Purpose:** `ijr::nn`: dense layers, an MLP and losses.
- **Defines:** `class TLinear` (y = x @ w + b), `class TMLP`, `TMse`,
  `TCrossEntropy`.
- **Uses:** `import ijr::torch`.
- **Used by:** `torch/nn_test.ijr`, `torch/torch_train.ijr`.
- **Inheritance:** none.
- **Plain language:** ready-made neural-network building blocks.

### torch/nn_test.ijr
- **Purpose:** tests layers, losses and both optimizers by learning XOR.
- **Defines:** `TrainXor`, `main`.
- **Uses:** `import ijr::nn`, `import ijr::optim`.
- **Used by:** `make torch-test`.
- **Inheritance:** none.
- **Plain language:** proves the network can actually learn.

### torch/optim.ijr
- **Purpose:** `ijr::optim`: SGD (with momentum) and Adam.
- **Defines:** `class TSgd`, `class TAdam`, `TPow`, `TSqrt`.
- **Uses:** `import ijr::torch`.
- **Used by:** `torch/nn_test.ijr`.
- **Inheritance:** none.
- **Plain language:** the algorithms that update weights to reduce loss.

### torch/torch_train.ijr
- **Purpose:** train a 2 -> 8 -> 2 MLP on XOR.
- **Defines:** `main`.
- **Uses:** `torch`, `nn`, `optim`.
- **Used by:** manual/demo run.
- **Inheritance:** none.
- **Plain language:** a complete training demo.

### torch/autograd_test.ijr
- **Purpose:** numeric gradient check for every backward rule (central
  differences vs `backward()`).
- **Defines:** `GradCheck`, `TAbsVal`, `main`.
- **Uses:** `import ijr::torch`.
- **Used by:** `make torch-test`.
- **Inheritance:** none.
- **Plain language:** verifies the automatic differentiation is mathematically
  correct.

---

## 5. `torch_ijrsdk/` - Python/C++ PyTorch backend over IjrSDK

- **`torch_ijrsdk/__init__.py`** - package entry point: ctypes bindings to the
  IjrSDK shared library, tensor helpers and exports. Defines the low-level
  `_lib` calls and the public names used by the other modules; depends on
  `torch_ijrsdk/bridge.ijr`'s compiled `libijrsdk.so`.
- **`torch_ijrsdk/device.py`** - a pure-Python `ijrsdk` device via a
  `__torch_dispatch__` wrapper subclass (`IjrTensor`); routes aten ops to the
  SDK bridge. Used by `torch_ijrsdk/test_device.py`.
- **`torch_ijrsdk/real_device.py`** - the same device as a real PyTorch
  `PrivateUse1` backend (device registration, allocator, guards). Used by
  `torch_ijrsdk/test_real_device.py` and `torch_ijrsdk/bench_real_device.py`.
- **`torch_ijrsdk/torch_ext.py`** - registers the IjrSDK-backed Torch ops
  (including half-precision emulation). Used by `torch_ijrsdk/test_torch_ext.py`.
- **`torch_ijrsdk/nn.py`** - `Linear` and other layers built on the ops.
  Used by `torch_ijrsdk/train_demo.py`.
- **`torch_ijrsdk/bridge.ijr`** - `ijr::bridge`: the C ABI of IjrSDK for
  foreign runtimes. Defines `class Bridge` and the `Bridge*` functions
  (`BridgeDev`, `BridgeIn`, `BridgeOut`, `BridgeGpuElt`, `BridgeGpuMatmul`,
  `BridgeGpuSoftmax`, `BridgeGpuReduce`, `BridgeDevElt`, `BridgeDevMatmul`,
  ...). Uses `ijr::sdk`/`ijr::amd_gpu`; compiled as
  `torch_ijrsdk/libijrsdk.so`. Used by every Python module above and
  `torch_ijrsdk/test_bridge.py`. The GPU elementwise kinds are now 6-13
  (arithmetic, relu, exp/log/sqrt/abs/tanh/sigmoid); `div_` with a rounding
  mode divides natively and rounds through the CPU kernel.
- **`torch_ijrsdk/csrc/ijr_device.cpp`** - the C++ half of the device: a
  `c10::Allocator`, a `DeviceGuardImpl` and the PyTorch extension glue. Built
  into the `torch_ijrsdk` extension; used by `torch_ijrsdk/real_device.py`.
  The bulk-op helper no longer takes a rounding kernel, matching the ABI.
- **`torch_ijrsdk/test_bridge.py`** - tests the C ABI from Python (no torch).
- **`torch_ijrsdk/test_device.py`** - tests the wrapper-subclass device.
- **`torch_ijrsdk/test_real_device.py`** - tests the `PrivateUse1` device
  (updated for the CPU-side `div_` rounding).
- **`torch_ijrsdk/test_torch_ext.py`** - tests the registered extension ops.
- **`torch_ijrsdk/train_demo.py`** - trains a small MLP in Torch using IjrSDK
  compute.
- **`torch_ijrsdk/adam_demo.py`** - the Adam optimizer step through SDK ops.
- **`torch_ijrsdk/attention_demo.py`** - single-head attention forward and
  backward, end to end.
- **`torch_ijrsdk/bench_real_device.py`** - device vs CPU timings for routed
  ops.
- **`torch_ijrsdk/README.md`**, **`torch_ijrsdk/REAL_DEVICE.md`** - usage and design notes
  for the Python backend and the real-device integration.

All Python files are plain Python 3 (PyTorch optional for the device ones).
`ijr_device.cpp` is C++17.

---

## 6. `notebook/` - Ijr-Notebook (Qt Quick front end + kernel client)

### notebook/main.qml
- **Purpose:** the Qt Quick UI (window, cells, editor, output, toolbar).
- **Defines:** the `Window`, properties (colors, `streamChunkLimit`,
  `streamByteLimit`, `streamBytes`, `streamTruncated`), functions
  (`resetStream`, `appendStreamChunk`) and UI components. Streamed output is
  bounded: old chunks are dropped and a truncation marker is shown.
- **Uses:** `lib.ijr`'s `$QML` backend functions through the `ijr` bridge,
  including the streaming ANSI renderer (`ijr.AnsiStreamReset/Html`).
- **Used by:** `notebook/app.ijr` (loaded at runtime).
- **Inheritance:** QML `Window`.
- **Plain language:** the notebook window the user sees.

### notebook/app.ijr
- **Purpose:** Qt/QML entry point of the notebook.
- **Defines:** `main`.
- **Uses:** Qt/QML headers; `lib.ijr`.
- **Used by:** `make notebook`.
- **Inheritance:** none.
- **Plain language:** starts the application and shows `main.qml`.

### notebook/lib.ijr
- **Purpose:** the notebook backend: `$QML` functions for running cells,
  loading/saving notebooks, kernel restart, history.
- **Defines:** `CompilerPath`, `RunTo`, `ReadLine`, `DefinesMain` and the
  `$QML` functions called from QML (4 top-level declarations plus `$QML`
  members).
- **Uses:** `import ijr::kernel`, `ijr::ipynb`, `ijr::ansi`, `ijr::base64` (plus Qt/QML).
- **Used by:** `main.qml`, `notebook_test.ijr`.
- **Inheritance:** none.
- **Plain language:** the "glue" between the UI and the Python-like kernel
  process.

### notebook/kernel.ijr
- **Purpose:** the runtime layer: starts and talks to one long-lived
  `ijr-interpreter --kernel` process.
- **Defines:** `IsWindows`, `NullDev`, `TempDir`, `Q`, `Exists`, `ReadAll`,
  `WriteAll`, `InterpreterPath`, `KernelFields`, `class HistoryEntry`, ...
- **Uses:** the kernel protocol from `src/interp/kernel.cpp`.
- **Used by:** `lib.ijr`.
- **Inheritance:** none.
- **Plain language:** manages the background process that executes cells.

### notebook/kernel.json
- **Purpose:** the kernelspec (argv, display name, language info, version).
- **Defines:** JSON only.
- **Used by:** notebook UI and external Jupyter-style tooling.

### notebook/ipynb.ijr
- **Purpose:** Jupyter `.ipynb` nbformat 3/4 import/export, mapping cells,
  outputs and attachments. JSON `null` payloads are kept as real
  `application/json` output, markdown prose that looks like `---out---` /
  `---img---` markers stays text, and a missing MIME key is distinguished from
  a null value with `json_has`.
- **Defines:** `NbBlock`, `NbAttachment`, `NbCell`, `TrimSpace`, `SplitSpace`,
  `IpynbSourceText`, `IpynbSourceLines`, `IpynbMimeText`, `MimePayloadText`,
  `ParseNotebookCells`, ... (23 declarations).
- **Uses:** `import ijr::json`, `import ijr::kernel`.
- **Used by:** `lib.ijr`, `notebook_test.ijr`.
- **Inheritance:** none.
- **Plain language:** reads and writes the standard Jupyter notebook format.

### notebook/ansi.ijr
- **Purpose:** strip ANSI escape codes or render them as Qt rich-text colors.
- **Defines:** `AnsiEsc`, `AnsiFinal`, `StripAnsi`, `AnsiHtmlEscape`,
  `AnsiHex`, `AnsiColor`, `Ansi256`, `AnsiSplit`, `AnsiSgr`, `AnsiSpan`,
  `class AnsiStream` (carries the active SGR style across chunk boundaries and
  buffers a split escape sequence), `$QML` entry points `AnsiStreamReset`,
  `AnsiStreamHtml`, ...
- **Used by:** `lib.ijr` (output display); `main.qml` calls the streamed
  variants while a cell is running.
- **Inheritance:** none.
- **Plain language:** makes colored terminal output safe and pretty in the UI.

### notebook/notebook_test.ijr
- **Purpose:** headless test of the notebook backend and kernel, including
  streamed ANSI styling across chunks, split escape sequences, JSON-null
  outputs and markdown marker lines.
- **Defines:** `Has`, `Fail`, `IpynbFingerprint`, `main`.
- **Uses:** notebook modules + kernel process.
- **Used by:** `make notebook-test`.
- **Inheritance:** none.
- **Plain language:** checks the notebook logic without opening a window.

**Notebook data format:** cells are stored either as plain `---cell---`
separated text or as `.ipynb`; `main` cells are wrapped as the body of
`main()`, `normal` cells run at top level, and one interpreter session is
shared by all cells.

---

## 7. `teacher/` - Ijr-Teacher (Qt Quick)

### teacher/main.qml
- **Purpose:** the teacher UI (lessons, editor, output, hints).
- **Uses:** `lib.ijr` via the `ijr` bridge.
- **Used by:** `teacher/app.ijr`.
- **Inheritance:** QML `Window`.
- **Plain language:** an interactive teaching window.

### teacher/app.ijr
- **Purpose:** Qt/QML entry point of the teacher.
- **Defines:** `main`.
- **Used by:** `make teacher`.
- **Plain language:** starts the teacher app.

### teacher/lib.ijr
- **Purpose:** the teacher backend: `$QML` functions for running code,
  checking answers and SDK recommendations.
- **Defines:** `IsWindows`, `NullDev`, `TempDir`, `Q`, `Exists`, `ReadAll`,
  `WriteAll`, `RunTo`, `CompilerPath`, `SdkRecommendation`, ... (13
  declarations).
- **Used by:** `main.qml`, `teacher_test.ijr`.
- **Inheritance:** none.
- **Plain language:** runs the student's code and grades it.

### teacher/teacher_test.ijr
- **Purpose:** command-line test of the teacher backend (no GUI).
- **Defines:** `main`.
- **Used by:** `make teacher-test`.
- **Plain language:** checks grading logic headlessly.

---

## 8. `installer/` - Ijr-Installer

### installer/app.ijr
- **Purpose:** the Qt Widgets installer GUI (install + update + remove).
- **Defines:** `Style`, `StatusText`, `ReadProgress`, `RunInstall`, `Pick`,
  `RunWithProgress`, `main`.
- **Uses:** `core.ijr`.
- **Used by:** `make installer`.
- **Inheritance:** none.
- **Plain language:** the window with buttons that installs Ijr++.

### installer/core.ijr
- **Purpose:** the installer's platform-independent core (file ops, git/make
  shell-outs, install/update/remove).
- **Defines:** `IsWindows`, `Sep`, `Join`, `Q`, `Log`, `Step`, `Info`,
  `Exists`, `MakeDirs`, `NullDev`, `IjrInstall`, `IjrCheck`, ... (24
  declarations).
- **Uses:** C++ standard library via `import cpp::...`.
- **Used by:** `app.ijr`, `core_test.ijr`, `remove_test.ijr`.
- **Inheritance:** none.
- **Plain language:** the part that actually copies files and runs `git`/
  `make`, usable without a GUI.

### installer/core_test.ijr
- **Purpose:** end-to-end install test into `/tmp/ijr_installer_home`.
- **Defines:** `main`.
- **Uses:** `core.ijr`.
- **Used by:** `make installer-test`.
- **Plain language:** proves installation works.

### installer/remove_test.ijr
- **Purpose:** checks the uninstall path after `core_test.ijr`.
- **Defines:** `main`.
- **Uses:** `core.ijr`.
- **Used by:** `make installer-test`.
- **Plain language:** proves removal works.

---

## 9. `extension/` - VS Code language extension

- **`extension/src/extension.js`** - the extension host code (428 lines):
  syntax/completion/hover providers, diagnostics, run/check/compile commands
  and runtime configuration. Uses the VS Code API; loaded via `extension/package.json`
  `main`.
- **`extension/syntaxes/ijr.tmLanguage.json`** - TextMate grammar for syntax
  highlighting.
- **`extension/language-configuration.json`** - brackets, comments (backtick),
  indentation and folding rules.
- **`extension/snippets/ijr.json`** - snippet library (`main`, `mainargs`,
  `function`, ...).
- **`extension/package.json`** - extension manifest: languages, commands,
  configuration, activation events.
- **`extension/README.md`**, **`extension/CHANGELOG.md`**, **`extension/LICENSE`**,
  **`extension/.vscodeignore`**, **`extension/images/icon.png`** - docs, metadata, packaging
  ignore list and icon.

No inheritance; `extension.js` depends on the `vscode` module.

---

## 10. `examples/` - small example programs

Every example defines `main` and is meant to be compiled with
`./ijr-compile examples/<name>.ijr`.

- **`examples/hello.ijr`** - the smallest program (`printl`).
- **`examples/fizzbuzz.ijr`** - control flow, modulo, else-if.
- **`examples/input.ijr`** - read two numbers and add them.
- **`examples/generics.ijr`** - type and value generics.
- **`examples/simd.ijr`** - SIMD lane vectors, broadcast and elementwise math.
- **`examples/snake.ijr`** - a terminal Snake game; defines `class Game` and
  `main`, uses `cpp::cstdio`, `cpp::cstdlib`, `cpp::ctime` for raw-terminal
  input.

---

## 11. `benchmarks/` - Ijr++ vs hand-written C++

Each pair runs the *same algorithm* in Ijr++ and C++, built with `-O2`.

- **`benchmarks/fib_mod.ijr` / `benchmarks/fib_mod.cpp`** - iterative Fibonacci modulo a prime.
- **`benchmarks/prime_count.ijr` / `benchmarks/prime_count.cpp`** - trial division up to sqrt(n).
- **`benchmarks/sum_squares.ijr` / `benchmarks/sum_squares.cpp`** - tight integer loop, checksum.
- **`benchmarks/vk_tb.ijr` / `benchmarks/vk_tb.cpp`** - the same headless Vulkan bring-up testbench
  in both languages (`import cpp::vulkan.vulkan <h>`).
- **`benchmarks/run.sh`** - builds both sides and compares timings.

Plain language: these answer "is the generated C++ as fast as C++ a human
would write for the same algorithm?".

---

## 12. `docs/` - documentation

- **`docs/MAP.md`** - this file: the source map.
- **`docs/Ijr++.md`** - the Ijr++ language reference (305 lines).
- **`docs/await_design.md`** - design of non-blocking `await` in the compiled
  backend (coroutine transform, verdict, why a transform is needed).
- **`docs/ijr.ebnf`** - the formal grammar (EBNF) the parser follows.
- **`docs/runtime.md`** - the runtime model for `else`, `#error` and `@Risk`.
- **`docs/runtime_abi.md`** - the runtime ABI inventory and compatibility
  rules (referenced by `src/embed/ijr_embed.h`).
- **`docs/logo.png`**, **`docs/installer.png`** - README images.

---

## 13. `libs/` and root metadata

- **`libs/registry/c.txt`** - jip registry of popular C libraries
  (`c::<name> <github url> # description`).
- **`libs/registry/cpp.txt`** - jip registry of popular C++ libraries.
- **`libs/registry/ijr.txt`** - jip registry of Ijr++ packages.
  These are read by `src/jip/jip.ijr` (`jip install ... --registry ...`).
- **`registry.txt`** (root) - an example/template registry database with the
  `py::`/`cpp::`/`c::`/`ijr::` entry format.
- **`VERSION`** - `0.9.0`, embedded into the binaries via `IJR_VERSION`.
- **`LICENSE`** - GPL-3.0.
- **`.gitignore`** - build artifacts, caches, installed packages.
- **`Makefile`** - every build and test target (`all`, `jip`, `test`, `sema`,
  `codegen`, `module`, `e2e`, `brute`, `libraries-test`, `interpreter-test`,
  `notebook-test`, `sdk-test`, `qt-test`, `installer`, `teacher`, `embed-test`,
  ...). The `module` target also resolves/builds the native-language imports
  under `tests/module/native_*`. **`Makefile.e2e`** - a standalone e2e recipe
  used by the Makefile.
- **`README.md`**, **`CONTRIBUTING.md`**, **`CHANGELOG.md`**, **`NEW.md`**,
  **`LANG.md`**, **`CONTROL.md`** - project overview, contribution guide,
  history, recent changes, the full language reference and the language
  design contract. `LANG.md` also documents native imports
  (`asm::`/`rust::`/`zig::`/`d::`/`go::`) and how their exported C ABI
  functions become callable from Ijr++.
- **`test.cpp`**, **`test.py`**, **`test.ijr`** - a tiny "print 0..100000"
  comparison used to illustrate the speed difference between C++, Python and
  Ijr++; not part of the build.
- **`.github/workflows/ci.yml`** - CI: builds the compiler and runs the test
  targets on push/pull request.

---

## 14. `libraries/` - the Ijr++ standard library

89 packages, each a `<pkg>/<pkg>.ijr` module (imported as `ijr::<pkg>`) and a
`<pkg>_test.ijr` testbench. Most are clean-room ports of the pure-Python parts
of CPython 3.14; the catalog (`libraries/catalog.txt`) lists them all.

**Conventions used in this section**
- Modules are **self-contained**: none imports another Ijr++ module unless
  stated (`web_app/ijr`, `web_fuzz.ijr`, `web_load.ijr` import `ijr::web`).
- Every `<pkg>_test.ijr` imports `ijr::<pkg>`, defines `main`, has no
  inheritance, is run by `make libraries-test`, and asserts the module's
  documented behavior; its `main` returns 0 on success or a nonzero test id.
- Generic declarations are written `temp@type[T] func/class` ("temp" =
  template, T = a type filled in at the call site).
- Plain language: "a library" here is reusable Ijr++ code - you `import` it
  and call its functions or create its classes.

### libraries/catalog.txt
- **Purpose:** the catalog/index of the standard library.
- **Defines:** text rows `<name> <path> # description` plus usage notes.
- **Used by:** humans; `libraries-test` builds its package list from the tree.
- **Inheritance:** none. **Plain language:** the table of contents of this
  section.

### libraries/PORT_STATUS.md
- **Purpose:** status notes for the Python-3.14 porting effort (what is done,
  what is partial, known limitations).
- **Defines:** prose only. **Used by:** contributors.

### libraries/argparse/argparse.ijr
- **Purpose:** `ijr::argparse` - command-line option parsing (Python 3.14 port).
- **Defines:** `ArgparseArg`, `Argparse`, and `argparse_has_choice`,
  `argparse_dest`, `argparse_store`, `argparse_flag`, `argparse_int`,
  `argparse_count`, `argparse_append`, `argparse_positional`,
  `argparse_choice` (11 top-level declarations).
- **Uses:** no imports. **Used by:** `argparse_test.ijr`; user programs.
- **Inheritance:** none.
- **Plain language:** turns `--name value` / `-x` command-line text into named
  fields; it records errors instead of exiting so the caller decides.

### libraries/argparse/argparse_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::argparse`.
- **Uses:** `import ijr::argparse`. **Used by:** `make libraries-test`.
- **Inheritance:** none.
- **Plain language:** asserts parsed options/errors are what the docs promise.

### libraries/base64/base64.ijr
- **Purpose:** `ijr::base64` - RFC 4648 base64 (and URL-safe) encoding.
- **Defines:** `alphabet`, `urlsafe_alphabet`, `_byte`, `_encode`, `b64encode`,
  `urlsafe_b64encode`, `_index`, `_decode`, `b64decode`, `urlsafe_b64decode`.
- **Uses:** no imports. **Used by:** `base64_test.ijr`; `notebook/lib.ijr` (the notebook imports it).
- **Inheritance:** none.
- **Plain language:** converts arbitrary bytes to printable text (and back),
  the encoding used inside JSON, email and data URLs.

### libraries/base64/base64_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::base64`.
- **Uses:** `import ijr::base64`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks encodes/decodes,
  including empty input, padding and binary bytes.

### libraries/binascii/binascii.ijr
- **Purpose:** `ijr::binascii` - binary/text conversions (hex, base64, CRC).
- **Defines:** `binascii_hex`, `binascii_hexval`, `binascii_hexlify`,
  `binascii_is_hex`, `binascii_unhexlify`, `binascii_b64char`,
  `binascii_b64val`, `binascii_b2a_base64`, `binascii_a2b_base64`,
  `binascii_crc32`, `binascii_crc_hqx`.
- **Uses:** no imports. **Used by:** `binascii_test.ijr`.
- **Inheritance:** none.
- **Plain language:** tools for treating a string as raw bytes: hex dump,
  base64, checksums.

### libraries/binascii/binascii_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::binascii`.
- **Uses:** `import ijr::binascii`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks the conversions and CRCs.

### libraries/bisect/bisect.ijr
- **Purpose:** `ijr::bisect` - binary search/insertion on sorted arrays.
- **Defines:** generic `bisect_left`, `bisect_right`, `insort_left` (and the
  right variants) - declarations use the `temp@type[T]` generic form.
- **Uses:** no imports. **Used by:** `bisect_test.ijr`; any code needing an
  ordered insertion point.
- **Inheritance:** none.
- **Plain language:** finds where a value belongs in an already-sorted array
  in logarithmic time, like looking up a word in a dictionary.

### libraries/bisect/bisect_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::bisect`.
- **Uses:** `import ijr::bisect`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks search indices and sorted
  insertion.

### libraries/calendar/calendar.ijr
- **Purpose:** `ijr::calendar` - date helpers and month grids.
- **Defines:** `isleap`, `leapdays`, `month_length`, `weekday`, `monthrange`,
  `day_name`, `day_abbr`, `month_name`, `month_abbr`, `month`,
  `calendar_pad_left`, `calendar_rstrip`, `calendar_center`,
  `calendar_repeat`, `calendar_monthcalendar`, `calendar_formatday`,
  `calendar_formatweek`, `calendar_formatweekheader`,
  `calendar_formatmonth`, `calendar_prmonth`.
- **Uses:** no imports. **Used by:** `calendar_test.ijr`.
- **Inheritance:** none.
- **Plain language:** leap years, weekdays and printable month calendars.

### libraries/calendar/calendar_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::calendar`.
- **Uses:** `import ijr::calendar`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks leap years, weekday math
  and the month grid layout.

### libraries/cmath/cmath.ijr
- **Purpose:** `ijr::cmath` - complex-number arithmetic.
- **Defines:** `Complex`, `complex_make`, `cmath_fmt`, `cmath_abs`,
  `cmath_phase`, `cmath_polar`, `cmath_rect`, `cmath_exp`, `cmath_log`,
  `cmath_log10`, `cmath_sqrt`, `cmath_sin`, `cmath_cos`, `cmath_tan`,
  `cmath_sinh`, `cmath_cosh`, `cmath_isnan`, `cmath_isinf`, `cmath_is_finite`.
- **Uses:** no imports. **Used by:** `cmath_test.ijr`.
- **Inheritance:** none.
- **Plain language:** numbers with a real and imaginary part and their math
  functions.

### libraries/cmath/cmath_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::cmath`.
- **Uses:** `import ijr::cmath`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks complex results within
  tolerance.

### libraries/cmd/cmd.ijr
- **Purpose:** `ijr::cmd` - a line-oriented command interpreter (adapted).
- **Defines:** `cmd_split`, `cmd_strip`, `Cmd`.
- **Uses:** no imports. **Used by:** `cmd_test.ijr`.
- **Inheritance:** none.
- **Plain language:** a small shell-like loop: read a line, split it, look up
  a registered handler and call it.

### libraries/cmd/cmd_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::cmd`.
- **Uses:** `import ijr::cmd`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks line splitting and handler
  dispatch.

### libraries/codecs/codecs.ijr
- **Purpose:** `ijr::codecs` - codec-name registry, byte-order marks,
  hex/UTF-8/Punycode helpers (46 declarations).
- **Defines:** `CodecsResult`, `codecs_ok`, `codecs_err`, `codecs_isalnum`,
  `codecs_isascii`, `codecs_normalize_encoding`, `codecs_alias`,
  `codecs_is_known`, `codecs_lower`, `codecs_lookup`, `codecs_bytes`,
  the `codecs_BOM_*` constants, `codecs_starts`, `codecs_detect_bom`,
  `codecs_rot13`, `codecs_hex_encode`, `codecs_hexval`, `codecs_hex_decode`,
  `codecs_utf8_seqlen`, `codecs_utf8_valid`, `codecs_encode`, `codecs_decode`,
  `codecs_utf8_codepoints`, `codecs_codepoints_utf8`, `PunySegregated`,
  `puny_segregate`, `puny_selective_len`, `puny_selective_find`,
  `puny_insertion_unsort`, `puny_T`, `puny_digits`,
  `puny_generate_generalized_integer`, `puny_adapt`, `puny_generate_integers`,
  `punycode_encode`, `PunyDecoded`, `puny_decode_generalized_number`,
  `puny_insertion_sort`, `puny_upper`, `punycode_decode`,
  `codecs_punycode_encode`, `codecs_punycode_decode`.
- **Uses:** no imports. **Used by:** `codecs_test.ijr`.
- **Inheritance:** none.
- **Plain language:** knows the names of text encodings, detects the marker
  bytes at the start of a file that say which encoding it is, and converts
  between text and UTF-8/Punycode bytes.

### libraries/codecs/codecs_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::codecs`.
- **Uses:** `import ijr::codecs`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks BOM detection, UTF-8
  validation and Punycode round-trips.

### libraries/collections/collections.ijr
- **Purpose:** `ijr::collections` - generic containers and array helpers.
- **Defines:** generic `Stack`, `Queue`, `Deque` and array helper functions
  (declared with `temp@type[T]`).
- **Uses:** no imports. **Used by:** `collections_test.ijr`.
- **Inheritance:** none.
- **Plain language:** ready-made stack (last in, first out), queue (first in,
  first out) and double-ended queue data structures.

### libraries/collections/collections_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::collections`.
- **Uses:** `import ijr::collections`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** pushes/pops through each
  container and checks the order.

### libraries/colorsys/colorsys.ijr
- **Purpose:** `ijr::colorsys` - conversions between RGB, HSV, HLS and YIQ.
- **Defines:** `_clamp01`, `_v`, `rgb_to_yiq`, `yiq_to_rgb`, `rgb_to_hls`,
  `hls_to_rgb`, `rgb_to_hsv`, `hsv_to_rgb`.
- **Uses:** no imports. **Used by:** `colorsys_test.ijr`.
- **Inheritance:** none.
- **Plain language:** describes the same color in the coordinate systems
  screens, painting and video use.

### libraries/colorsys/colorsys_test.ijr
- **Purpose/defines:** testbench (`main`, helper `near`) for `ijr::colorsys`.
- **Uses:** `import ijr::colorsys`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** round-trips colors between the
  systems with a tolerance.

### libraries/configparser/configparser.ijr
- **Purpose:** `ijr::configparser` - INI-style configuration files.
- **Defines:** `cfg_strip`, `cfg_indent`, `ConfigParser`.
- **Uses:** no imports. **Used by:** `configparser_test.ijr`.
- **Inheritance:** none.
- **Plain language:** reads `[section]` / `key = value` text into sections and
  values.

### libraries/configparser/configparser_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::configparser`.
- **Uses:** `import ijr::configparser`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** parses sample INI text and checks
  sections, values and errors.

### libraries/contextlib/contextlib.ijr
- **Purpose:** `ijr::contextlib` - callback/context-stack helpers.
- **Defines:** `ContextlibCloser`, `ContextlibContext`, `ContextlibEntry`,
  `ContextlibExitStack`, `contextlib_nullcontext`.
- **Uses:** no imports. **Used by:** `contextlib_test.ijr`.
- **Inheritance:** none.
- **Plain language:** helpers that run setup code before a block and cleanup
  code after it, even if the block fails.

### libraries/contextlib/contextlib_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::contextlib`.
- **Uses:** `import ijr::contextlib`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks enter/exit ordering and
  exception-safe cleanup.

### libraries/copy/copy.ijr
- **Purpose:** `ijr::copy` - array copying helpers.
- **Defines:** `copy_array_int`, `copy_array_str`, `copy_array_float`,
  `copy_nested_int`.
- **Uses:** no imports. **Used by:** `copy_test.ijr`.
- **Inheritance:** none.
- **Plain language:** makes independent duplicates of arrays so changing one
  does not change the other.

### libraries/copy/copy_test.ijr
- **Purpose/defines:** testbench (`Point`, `main`) for `ijr::copy`.
- **Uses:** `import ijr::copy`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** proves copies are deep enough.

### libraries/csv/csv.ijr
- **Purpose:** `ijr::csv` - read/write CSV records with quoting.
- **Defines:** `csv_contains`, `csv_parse`, `csv_quote`, `csv_join`.
- **Uses:** no imports. **Used by:** `csv_test.ijr`.
- **Inheritance:** none.
- **Plain language:** splits a comma-separated line into fields respecting
  quotes, and joins fields back safely.

### libraries/csv/csv_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::csv`.
- **Uses:** `import ijr::csv`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks quoted fields, embedded
  commas/quotes/newlines and round-trips.

### libraries/datetime/datetime.ijr
- **Purpose:** `ijr::datetime` - dates, times, datetimes, timezones and
  durations (Python 3.14 port).
- **Defines:** `Timedelta`, `Date`, `Time`, `Timezone`, `DateTime`, plus 34
  helpers: `datetime_days_from_civil`, `datetime_civil_from_days`,
  `datetime_is_leap`, `datetime_days_in_month`, `datetime_days_in_year`,
  `datetime_two`, `datetime_int`, `datetime_byte`, `datetime_is_space`,
  `datetime_read_int`, `datetime_match_name`, `datetime_month_names`,
  `datetime_month_abbr`, `datetime_weekday_names`,
  `datetime_weekday_abbr`, `datetime_scan`, `timedelta_new`,
  `timedelta_seconds`, `timedelta_millis`, `timezone_utc`, `timezone_hours`,
  `timezone_seconds`, `datetime_parse_tz`, `datetime_epoch`, `datetime_min`,
  `datetime_max`, `datetime_make`, `datetime_time`, `datetime_now`,
  `datetime_utcnow`, `datetime_today`, `datetime_now_tz`,
  `datetime_from_timestamp`, `datetime_from_timestamp_tz`.
- **Uses:** no imports. **Used by:** `datetime_test.ijr`.
- **Inheritance:** none.
- **Plain language:** represents a moment in time and does calendar arithmetic
  on it (add days, compare, convert timezones).

### libraries/datetime/datetime_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::datetime`.
- **Uses:** `import ijr::datetime`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks parsing, arithmetic and
  timezone conversion.

### libraries/decimal/decimal.ijr
- **Purpose:** `ijr::decimal` - arbitrary-precision decimal arithmetic.
- **Defines:** `Decimal`, `Context`, `decimal_zero`, `decimal_ten_pow`,
  `decimal_is_digit`, `decimal_abs`, `decimal_digit_count`, `decimal_parse`,
  `decimal_int`, `decimal_sum`, `decimal_sqrt`, `decimal_round_down`,
  `decimal_round_up`, `decimal_round_floor`, `decimal_round_ceiling`,
  `decimal_round_half_up`, `decimal_round_half_down`, `decimal_round_half_even`,
  `decimal_round_default`, `decimal_round_name`, `decimal_reduce10`,
  `decimal_atanh`, `decimal_ln_m`, `decimal_work`, `decimal_exp`, `decimal_ln`,
  `decimal_log10`.
- **Uses:** no imports. **Used by:** `decimal_test.ijr`.
- **Inheritance:** none.
- **Plain language:** exact base-10 numbers (no binary rounding surprises),
  needed for money and scientific precision.

### libraries/decimal/decimal_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::decimal`.
- **Uses:** `import ijr::decimal`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks arithmetic, rounding modes
  and transcendental functions.

### libraries/dict/dict.ijr
- **Purpose:** `ijr::dict` - an associative container over parallel arrays
  (Ijr++ has no hash map primitive).
- **Defines:** `dict_from` and generic key/value helpers.
- **Uses:** no imports. **Used by:** `dict_test.ijr`.
- **Inheritance:** none.
- **Plain language:** a "map" from keys to values, implemented as two arrays
  searched together.

### libraries/dict/dict_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::dict`.
- **Uses:** `import ijr::dict`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks set/get/has/remove.

### libraries/difflib/difflib.ijr
- **Purpose:** `ijr::difflib` - sequence matching and text diffs.
- **Defines:** `DifflibOp`, `DifflibIntMap`, `DifflibSeqMatcher`,
  `difflib_splitlines`, `difflib_joinlines`, `DifflibLine`, `difflib_flatten`,
  `difflib_unified_diff`, `difflib_ndiff`, `difflib_get_close_matches`,
  `difflib_format_range_context`, `difflib_get_grouped_opcodes`,
  `difflib_context_diff`, `difflib_restore`.
- **Uses:** no imports. **Used by:** `difflib_test.ijr`.
- **Inheritance:** none.
- **Plain language:** compares two sequences and produces the familiar
  `+`/`-` diff output.

### libraries/difflib/difflib_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::difflib`.
- **Uses:** `import ijr::difflib`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks matching blocks and diff
  formatting.

### libraries/doctest/doctest.ijr
- **Purpose:** `ijr::doctest` - the pure core of Python's doctest: parse
  `>>>` examples, run them, compare output.
- **Defines:** `DtestOpt` and 33 declarations: flag helpers (`dtest_flag_by_name`,
  `dtest_flag_name`), line utilities (`dtest_split_lines`, `dtest_split_str`,
  `dtest_split_ws`, `dtest_join_range`, `dtest_join_ws`,
  `dtest_leading_spaces`, `dtest_is_blank`, `dtest_trim_right`,
  `dtest_expandtabs`, `dtest_min_indent`, `dtest_strip_indent`,
  `dtest_find_range`), `DtestExample`, `DtestPiece`, `Dtest`,
  `dtest_make_example`, `dtest_is_blank_or_comment`, `DtestParser`, `dtest_hex`,
  `dtest_to_ascii`, `dtest_ellipsis_match`, `dtest_apply_blankline`,
  `dtest_strip_blank_spaces`, `dtest_strip_exception_details`, `DtestChecker`,
  `dtest_comment_line`, `dtest_script_from_examples`.
- **Uses:** no imports. **Used by:** `doctest_test.ijr`.
- **Inheritance:** none.
- **Plain language:** extracts interactive examples from documentation and
  checks that their real output matches the documented output.

### libraries/doctest/doctest_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::doctest`.
- **Uses:** `import ijr::doctest`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks example parsing, ellipsis
  matching and failure reports.

### libraries/email/email.ijr
- **Purpose:** `ijr::email` - address utilities from `email.utils`.
- **Defines:** `email_strip`, `email_quote`, `email_unquote`, `email_parseaddr`,
  `email_formataddr`, `email_split_list`, `email_getaddresses`,
  `email_addresses`, `email_lower`, `email_parse_header`, `email_unfold`,
  `email_split_lines`, `email_header_items`, `email_header_value`.
- **Uses:** no imports. **Used by:** `email_test.ijr`.
- **Inheritance:** none.
- **Plain language:** parses `"Name" <user@host>` addresses and header lines.

### libraries/email/email_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::email`.
- **Uses:** `import ijr::email`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks address/header parsing.

### libraries/enum/enum.ijr
- **Purpose:** `ijr::enum` - named integer constants and flag sets.
- **Defines:** `Enum`, `EnumSet`.
- **Uses:** no imports. **Used by:** `enum_test.ijr`.
- **Inheritance:** none.
- **Plain language:** gives human names to numbers and supports combining them
  as bit flags.

### libraries/enum/enum_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::enum`.
- **Uses:** `import ijr::enum`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks name/value lookup and flags.

### libraries/errno/errno.ijr
- **Purpose:** `ijr::errno` - error-number constants and messages.
- **Defines:** 41 `errno_*` constants (`errno_eperm`, `errno_enoent`,
  `errno_esrch`, `errno_eintr`, `errno_eio`, `errno_enxio`, `errno_e2big`,
  `errno_enoexec`, `errno_ebadf`, `errno_echild`, `errno_eagain`,
  `errno_enomem`, `errno_eacces`, `errno_efault`, `errno_ebusy`, `errno_eexist`,
  `errno_exdev`, `errno_enodev`, `errno_enotdir`, `errno_eisdir`, `errno_einval`,
  `errno_enfile`, `errno_emfile`, `errno_enotty`, `errno_efbig`, `errno_enospc`,
  `errno_espipe`, `errno_erofs`, `errno_epipe`, `errno_edom`, `errno_erange`,
  `errno_enametoolong`, `errno_enosys`, `errno_enotempty`, `errno_eloop`,
  `errno_ewouldblock`, `errno_eaddrnotavail`, `errno_eaddrinuse`,
  `errno_econnrefused`, `errno_etimedout`), plus `errno_name`, `errno_str`,
  `errno_describe`.
- **Uses:** no imports. **Used by:** `errno_test.ijr`.
- **Inheritance:** none.
- **Plain language:** the standard operating-system error codes with readable
  names and messages.

### libraries/errno/errno_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::errno`.
- **Uses:** `import ijr::errno`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks names, strings and
  descriptions.

### libraries/fnmatch/fnmatch.ijr
- **Purpose:** `ijr::fnmatch` - Unix shell wildcard matching (`*`, `?`,
  `[seq]`, `[!seq]`).
- **Defines:** `_match`, `fnmatch`, `filter_str`.
- **Uses:** no imports. **Used by:** `fnmatch_test.ijr`.
- **Inheritance:** none.
- **Plain language:** answers "does this filename match `*.txt`?".

### libraries/fnmatch/fnmatch_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::fnmatch`.
- **Uses:** `import ijr::fnmatch`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks wildcard corner cases and
  filtering.

### libraries/fractions/fractions.ijr
- **Purpose:** `ijr::fractions` - rational arithmetic on
  `[numerator, denominator]` pairs.
- **Defines:** `_gcd`, `normalize`, `fadd`, `fsub`, `fmul`, `fdiv`, `fcmp`,
  `to_float`, `to_str`.
- **Uses:** no imports. **Used by:** `fractions_test.ijr`.
- **Inheritance:** none.
- **Plain language:** exact fractions like 1/3 that never lose precision.

### libraries/fractions/fractions_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::fractions`.
- **Uses:** `import ijr::fractions`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks normalization and
  arithmetic.

### libraries/functools/functools.ijr
- **Purpose:** `ijr::functools` - higher-order helpers.
- **Defines:** `ft_map_int`, `ft_map_str`, `ft_filter_int`, `ft_filter_str`,
  `ft_max_int`, `ft_min_int`, `ft_all_int`, `ft_any_int`, `FtCache`, `FtLru`.
- **Uses:** no imports. **Used by:** `functools_test.ijr` (which defines
  `add`, `dbl`, `is_even`, `shout`, `is_long`, `by_len`, `cmp_len` as inputs).
- **Inheritance:** none.
- **Plain language:** tools that take a function and use it on every element,
  plus memoization (remembering results) and least-recently-used caches.

### libraries/functools/functools_test.ijr
- **Purpose/defines:** testbench (`add`, `dbl`, `is_even`, `shout`, `is_long`,
  `by_len`, `cmp_len`, `main`) for `ijr::functools`.
- **Uses:** `import ijr::functools`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks map/filter/reduce and cache
  behavior using small helper functions.

### libraries/getopt/getopt.ijr
- **Purpose:** `ijr::getopt` - C-style short/long option parsing.
- **Defines:** `GetoptResult`, `getopt_short_takes_arg`, `getopt_long_spec`,
  `getopt_get`, `getopt_value`, `getopt_has`.
- **Uses:** no imports. **Used by:** `getopt_test.ijr`; `jip`-style tools.
- **Inheritance:** none.
- **Plain language:** the classic `-abc value --long=value` command-line
  parser.

### libraries/getopt/getopt_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::getopt`.
- **Uses:** `import ijr::getopt`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks combined short options,
  long options and missing arguments.

### libraries/gettext/gettext.ijr
- **Purpose:** `ijr::gettext` - read GNU gettext `.mo` translation catalogs.
- **Defines:** `gettext_word`, `Gettext`.
- **Uses:** no imports. **Used by:** `gettext_test.ijr`.
- **Inheritance:** none.
- **Plain language:** looks up translated strings so a program can show its
  messages in another language.

### libraries/gettext/gettext_test.ijr
- **Purpose/defines:** testbench (`push32`, `with_nul`, `ctx_id`, `make_mo`,
  `main`) for `ijr::gettext` - it builds a tiny `.mo` file in memory and reads
  it back.
- **Uses:** `import ijr::gettext`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks catalog parsing and lookup.

### libraries/glob/glob.ijr
- **Purpose:** `ijr::glob` - shell pathname pattern matching.
- **Defines:** `glob_has_magic`, `glob_escape`, `glob_ishidden`, `glob_isrecursive`, `glob_split`, `glob_seg`, `glob_seg_at`, `glob_parts`, `glob_match`, `glob_filter`.
- **Uses:** no imports. **Used by:** `glob_test.ijr`; `shutil`-style callers.
- **Inheritance:** none.
- **Plain language:** expands `src/*.cpp`-style patterns against a list of paths.

### libraries/glob/glob_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::glob`.
- **Uses:** `import ijr::glob`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks magic detection, splitting and matching.

### libraries/graphlib/graphlib.ijr
- **Purpose:** `ijr::graphlib` - topological sorting of dependency graphs.
- **Defines:** `graphlib_index`, `GraphlibTopo`.
- **Uses:** no imports. **Used by:** `graphlib_test.ijr`.
- **Inheritance:** none.
- **Plain language:** orders items so every dependency comes before the thing that needs it.

### libraries/graphlib/graphlib_test.ijr
- **Purpose/defines:** testbench (`pos`, `main`) for `ijr::graphlib`.
- **Uses:** `import ijr::graphlib`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks the sort order and cycle detection.

### libraries/hashlib/hashlib.ijr
- **Purpose:** `ijr::hashlib` - MD5, SHA-1 and SHA-256 hex digests.
- **Defines:** `hashlib_byte`, `hashlib_bytes`, `hashlib_rotl`, `hashlib_shr`, `hashlib_hex`, `hashlib_word`, `hashlib_pad`, `hashlib_words_hex`, `hashlib_md5`, `hashlib_sha1`, `hashlib_sha256`.
- **Uses:** no imports. **Used by:** `hashlib_test.ijr`.
- **Inheritance:** none.
- **Plain language:** fingerprints data so you can detect changes or verify downloads.

### libraries/hashlib/hashlib_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::hashlib`.
- **Uses:** `import ijr::hashlib`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** compares against known digest vectors.

### libraries/heapq/heapq.ijr
- **Purpose:** `ijr::heapq` - a min-heap on arrays.
- **Defines:** `_sift_up`, `_sift_down`, `heappush`, `heappop`, `heapify`, `heappushpop`, `heapreplace`, `nsmallest`, `nlargest`.
- **Uses:** no imports. **Used by:** `heapq_test.ijr`.
- **Inheritance:** none.
- **Plain language:** keeps the smallest item on top for fast priority handling.

### libraries/heapq/heapq_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::heapq`.
- **Uses:** `import ijr::heapq`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** pushes/pops and checks heap order.

### libraries/hmac/hmac.ijr
- **Purpose:** `ijr::hmac` - keyed-hashing (RFC 2104) over SHA-256.
- **Defines:** `hmac_byte`, `hmac_ch`, `hmac_rotl`, `hmac_shr`, `hmac_hex`, `hmac_sha256_digest`, `hmac_xor_pad`, `hmac_hexval`, `hmac_unhex`, `hmac_digest`, `hmac_sha256`, `hmac_compare_digest`.
- **Uses:** no imports. **Used by:** `hmac_test.ijr`.
- **Inheritance:** none.
- **Plain language:** proves a message came from someone who knows a secret key.

### libraries/hmac/hmac_test.ijr
- **Purpose/defines:** testbench (`ch`, `rep`, `main`) for `ijr::hmac`.
- **Uses:** `import ijr::hmac`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks digests against known values.

### libraries/html/html.ijr
- **Purpose:** `ijr::html` - escape/unescape HTML entities.
- **Defines:** `escape`, `unescape`.
- **Uses:** no imports. **Used by:** `html_test.ijr`.
- **Inheritance:** none.
- **Plain language:** makes user text safe to insert into a web page and reverses it.

### libraries/html/html_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::html`.
- **Uses:** `import ijr::html`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks entity escaping and round-trips.

### libraries/http/http.ijr
- **Purpose:** `ijr::http` - HTTP status codes and cookies.
- **Defines:** `http_status_text`, `http_status_line`, `http_is_informational`, `http_is_success`, `http_is_redirect`, `http_is_client_error`, `http_is_server_error`, `http_is_error`, `HttpCookie`, `http_clean`, `SimpleCookie`.
- **Uses:** no imports. **Used by:** `http_test.ijr`.
- **Inheritance:** none.
- **Plain language:** knows what `200 OK` / `404 Not Found` mean and parses `Set-Cookie` headers.

### libraries/http/http_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::http`.
- **Uses:** `import ijr::http`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks status classification and cookie parsing.

### libraries/ipaddress/ipaddress.ijr
- **Purpose:** `ijr::ipaddress` - IPv4/IPv6 parsing, formatting and network math.
- **Defines:** `IpV4Result`, `IpV6Result` and 43 functions: `ipaddress_hex`, `ipaddress_hexval`, `ipaddress_join`, `ipaddress_split_max`, `ipaddress_octet`, `ipaddress_ipv4_parse/_str/_valid/_netmask/_hostmask/_prefix_from_netmask/_netmask_prefix/_in/_network/_broadcast`, the `ipaddress_ipv4_is_*` classifiers (unspecified, loopback, multicast, link_local, reserved, private, global), `ipaddress_ipv4_reverse_pointer`, `ipaddress_hextet`, `ipaddress_ipv6_parse/_str/_exploded/_netmask/_in/_network/_broadcast/_prefix_from_netmask`, the `ipaddress_ipv6_is_*` classifiers, `ipaddress_ipv6_to_ipv4`, `ipaddress_ipv6_from_ipv4`.
- **Uses:** no imports. **Used by:** `ipaddress_test.ijr`.
- **Inheritance:** none.
- **Plain language:** understands internet addresses and which ones are local, public or special.

### libraries/ipaddress/ipaddress_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::ipaddress`.
- **Uses:** `import ijr::ipaddress`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks parsing, formatting and classification of many addresses.

### libraries/itertools/itertools.ijr
- **Purpose:** `ijr::itertools` - array-based versions of Python's iterators (Ijr++ has no generators, so results are materialized; infinite ones take a count).
- **Defines (generic):** `class ItGroup`, `it_accumulate`, `it_accumulate_fn`, `it_batched`, `it_chain`, `it_chain_all`, `_it_comb`, `it_combinations`, `_it_comb_rep`, `it_combinations_with_replacement`, `it_compress`, `it_count`, `it_cycle_n`, `it_dropwhile`, `it_filterfalse`, `it_groupby`, `it_islice`, `it_pairwise`, `_it_perm`, `it_permutations`, `it_product`, `it_repeat`, `it_starmap`, `it_takewhile`, `it_zip`, `it_zip_longest`.
- **Uses:** no imports. **Used by:** `itertools_test.ijr`.
- **Inheritance:** none.
- **Plain language:** building blocks for processing sequences (combinations, permutations, chunks, windows...).

### libraries/itertools/itertools_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::itertools`.
- **Uses:** `import ijr::itertools`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks each combinator on small arrays.

### libraries/json/json.ijr
- **Purpose:** `ijr::json` - JSON encoder/decoder on `JsonValue` trees.
- **Defines:** `JsonValue`, `JsonResult`, `json_byte`, `json_hex2`, `json_hexval`, `json_utf8`, `json_escape_code`, `JsonParser`, `json_fill_error`, `json_loads`, `json_raw_decode`, `json_escape`, `json_dumps`, `json_null`, `json_bool`, `json_string`, `json_number`, `json_int`, `json_float`, `json_array`, `json_object`, `json_put`, `json_has`, `json_get`, `json_size`, `json_as_int`, `json_as_float`.
- **Uses:** no imports. **Used by:** `json_test.ijr`; `notebook/ipynb.ijr` (the notebook parses JSON through it).
- **Inheritance:** none.
- **Plain language:** reads and writes the standard data format used by web APIs and config files.

### libraries/json/json_test.ijr
- **Purpose/defines:** testbench (`ch`, `main`) for `ijr::json`.
- **Uses:** `import ijr::json`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks parsing, escapes, numbers, errors and round-trips.

### libraries/keyword/keyword.ijr
- **Purpose:** `ijr::keyword` - keyword lists and predicates (ported from Python's keyword module).
- **Defines:** `Keyword`, `keyword_in`, `keyword_iskeyword`, `keyword_issoftkeyword`, `keyword_isidentifier`.
- **Uses:** no imports. **Used by:** `keyword_test.ijr`.
- **Inheritance:** none.
- **Plain language:** knows which words are reserved in the language.

### libraries/keyword/keyword_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::keyword`.
- **Uses:** `import ijr::keyword`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks membership of hard/soft keywords.

### libraries/locale/locale.ijr
- **Purpose:** `ijr::locale` - locale-aware number formatting and locale-name handling.
- **Defines:** `LocaleConv`, `locale_conv_c`, `LocaleGroupResult`, `locale_replace_all`, `locale_group`, `locale_strip_padding`, `locale_localize`, `locale_delocalize`, `locale_lower`, `locale_isalnum`, `locale_normalize_encoding`, `locale_alias_lookup`, `locale_encoding_lookup`, `locale_replace_encoding`, `locale_append_modifier`, `locale_normalize`.
- **Uses:** no imports. **Used by:** `locale_test.ijr`.
- **Inheritance:** none.
- **Plain language:** formats numbers the way a country/language expects (decimal comma, digit grouping).

### libraries/locale/locale_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::locale`.
- **Uses:** `import ijr::locale`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks grouping/localizing and name normalization.

### libraries/logging/logging.ijr
- **Purpose:** `ijr::logging` - the core of Python's logging (levels, records, formatters, handlers, loggers).
- **Defines:** `Logging`, `logging_get_level_name`, `logging_add_level_name`, `LogRecord`, `Formatter`, `Handler`, `Logger`, `logging_new_logger`.
- **Uses:** no imports. **Used by:** `logging_test.ijr`.
- **Inheritance:** none.
- **Plain language:** a structured way to print debug/info/warning/error messages with levels and formatting.

### libraries/logging/logging_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::logging`.
- **Uses:** `import ijr::logging`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks level filtering and formatting.

### libraries/math/math.ijr
- **Purpose:** `ijr::math` - integer/number helpers.
- **Defines:** `absi`, `absf`, `mini`, `maxi`, `minf`, `maxf`, `clampi`, `signi`, `gcd`, `lcm`, `isqrt`, `ipow`, `is_prime`, `gcd_all`.
- **Uses:** no imports. **Used by:** `math_test.ijr`.
- **Inheritance:** none.
- **Plain language:** greatest common divisor, square root, powers, primality and clamping.

### libraries/math/math_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::math`.
- **Uses:** `import ijr::math`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks each numeric helper on edge cases.

### libraries/mimetypes/mimetypes.ijr
- **Purpose:** `ijr::mimetypes` - filename extension <-> MIME type.
- **Defines:** `MimeTypes`, `MimeGuess`, `mimetypes_index_of`, `mimetypes_lower`, `mimetypes_ext`, `mimetypes_base`, `mimetypes_guess_type`, `mimetypes_guess_all_extensions`, `mimetypes_guess_extension`.
- **Uses:** no imports. **Used by:** `mimetypes_test.ijr`.
- **Inheritance:** none.
- **Plain language:** tells a server "`.png` means `image/png`".

### libraries/mimetypes/mimetypes_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::mimetypes`.
- **Uses:** `import ijr::mimetypes`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks extension/type guesses.

### libraries/netrc/netrc.ijr
- **Purpose:** `ijr::netrc` - parse `.netrc` credential files.
- **Defines:** `NetrcEntry`, `Netrc`, `netrc_is_space`, `NetrcLexer`, `netrc_parse`.
- **Uses:** no imports. **Used by:** `netrc_test.ijr`.
- **Inheritance:** none.
- **Plain language:** reads the file that stores machine/login/password entries.

### libraries/netrc/netrc_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::netrc`.
- **Uses:** `import ijr::netrc`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks lexing, defaults and errors.

### libraries/ntpath/ntpath.ijr
- **Purpose:** `ijr::ntpath` - Windows pathname manipulation.
- **Defines:** `npath_sep`, `npath_altsep`, `npath_is_sep`, `npath_splitdrive`, `npath_isabs`, `npath_join`, `npath_split`, `npath_basename`, `npath_dirname`, `npath_splitext`, `npath_normpath`, `npath_commonprefix`, `npath_segments`, `npath_relpath`, `npath_unquote`, `hexval`, `npath_url2pathname`, `npath_pathname2url`.
- **Uses:** no imports. **Used by:** `ntpath_test.ijr`.
- **Inheritance:** none.
- **Plain language:** understands `C:\dir\file.ext`-style paths.

### libraries/ntpath/ntpath_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::ntpath`.
- **Uses:** `import ijr::ntpath`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks drive splitting, joining and normalization.

### libraries/numbers/numbers.ijr
- **Purpose:** `ijr::numbers` - the numeric tower.
- **Defines:** `Number`, `NumberComplex`, `Real`, `Rational`, `Integral`, `Numbers`, `numbers_index`, `numbers_register`, `numbers_unregister`, `numbers_level`, `numbers_name`, `numbers_is_number`, `numbers_is_complex`, `numbers_is_real`, `numbers_is_rational`, `numbers_is_integral`, `numbers_conjugate_int`, `numbers_conjugate_float`, `numbers_real_int`, `numbers_imag_int`, `numbers_real_float`, `numbers_imag_float`, `numbers_numerator_int`, `numbers_denominator_int`, `numbers_floor`, `numbers_ceil`, `numbers_round`, `numbers_trunc`.
- **Uses:** no imports. **Used by:** `numbers_test.ijr`.
- **Inheritance:** `NumberComplex inherits Number`; `Real inherits NumberComplex`; `Rational inherits Real`; `Integral inherits Rational` (a chain from most general to most specific).
- **Plain language:** a classification of number kinds so generic code can ask "is this an integer?".

### libraries/numbers/numbers_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::numbers`.
- **Uses:** `import ijr::numbers`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks the classification of ints and floats.

### libraries/operator/operator.ijr
- **Purpose:** `ijr::operator` - function forms of the Ijr++ operators.
- **Defines:** `operator_not_`, `operator_truth_int`, `operator_truth_str`, `operator_abs_int`, `operator_abs_float`, `operator_index`, `operator_concat`.
- **Uses:** no imports. **Used by:** `operator_test.ijr`.
- **Inheritance:** none.
- **Plain language:** lets you pass "add" or "less than" as a value to another function.

### libraries/operator/operator_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::operator`.
- **Uses:** `import ijr::operator`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks each operator function.

### libraries/optparse/optparse.ijr
- **Purpose:** `ijr::optparse` - a command-line option parser.
- **Defines:** `OptAction`, `OptType`, `Option`, `OptionValues`, `ParseResult`, `optparse_to_int`, `optparse_is_int`, `optparse_is_float`, `optparse_store`, `optparse_int_option`, `optparse_float_option`, `optparse_choice`, `optparse_flag`, `optparse_count`, `optparse_append`, `OptionParser`.
- **Uses:** no imports. **Used by:** `optparse_test.ijr`.
- **Inheritance:** none.
- **Plain language:** an older-style variant of `argparse` with typed options.

### libraries/optparse/optparse_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::optparse`.
- **Uses:** `import ijr::optparse`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks option types, defaults and errors.

### libraries/pathlib/pathlib.ijr
- **Purpose:** `ijr::pathlib` - POSIX path objects.
- **Defines:** `pathlib_split`, `pathlib_join_parts`, `pathlib_normalize`, `Path`, `pathlib_path`, `pathlib_error`.
- **Uses:** no imports. **Used by:** `pathlib_test.ijr`; `installer`, `notebook`-style file code.
- **Inheritance:** none.
- **Plain language:** an object that represents a file path and has methods like join/dirname/exists.

### libraries/pathlib/pathlib_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::pathlib`.
- **Uses:** `import ijr::pathlib`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks joining, normalization and errors.

### libraries/pickle/pickle.ijr
- **Purpose:** `ijr::pickle` - the protocol-0 (text) pickle format.
- **Defines:** `PickleValue`, `PickleResult`, `PickleParser` and helpers: `pickle_ch`, `pickle_byte`, `pickle_hexval`, `pickle_utf8`, `pickle_hex`, `pickle_encode_v`, `pickle_decode_v`, `pickle_parse_string`, `pickle_float_str`, `pickle_dump_value`, `pickle_dumps`, `pickle_to_int`, `pickle_to_float`, `pickle_loads`, `pickle_none`, `pickle_bool`, `pickle_int`, `pickle_float`, `pickle_str`, `pickle_list`, `pickle_tuple`, `pickle_dict`, `pickle_put`, `pickle_get`, `pickle_as_int`, `pickle_as_float`, `pickle_as_str`, `pickle_size`.
- **Uses:** no imports. **Used by:** `pickle_test.ijr`; `pickletools`.
- **Inheritance:** none.
- **Plain language:** serializes values (numbers, strings, lists, dicts) to text and back.

### libraries/pickle/pickle_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::pickle`.
- **Uses:** `import ijr::pickle`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** round-trips each value type and checks errors.

### libraries/pickletools/pickletools.ijr
- **Purpose:** `ijr::pickletools` - symbolic disassembly of pickle streams.
- **Defines:** `pickletools_quote`, `pickletools_dis`.
- **Uses:** no imports. **Used by:** `pickletools_test.ijr`.
- **Inheritance:** none.
- **Plain language:** turns opaque pickle bytes into a readable list of operations.

### libraries/pickletools/pickletools_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::pickletools`.
- **Uses:** `import ijr::pickletools`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks the disassembly text.

### libraries/plistlib/plistlib.ijr
- **Purpose:** `ijr::plistlib` - XML property lists.
- **Defines:** `PlistValue`, `PlistResult`, `PlistTag`, `PlistParser`, `plist_ch`, `plist_byte`, `plist_hexval`, `plist_escape`, `plist_unescape`, `plist_b64digits`, `plist_b64encode`, `plist_b64val`, `plist_b64decode`, `plist_parse`, `plist_indent`, `plist_dump_value`, `plist_dumps`, `plist_string`, `plist_int`, `plist_real`, `plist_bool`, `plist_array`, `plist_dict`, `plist_data`, `plist_put`, `plist_get`, `plist_as_str`, `plist_as_int`, `plist_as_float`, `plist_as_bool`.
- **Uses:** no imports. **Used by:** `plistlib_test.ijr`.
- **Inheritance:** none.
- **Plain language:** reads/writes Apple-style XML property lists.

### libraries/plistlib/plistlib_test.ijr
- **Purpose/defines:** testbench (`ch`, `main`) for `ijr::plistlib`.
- **Uses:** `import ijr::plistlib`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks parsing, dumping and value access.

### libraries/posixpath/posixpath.ijr
- **Purpose:** `ijr::posixpath` - POSIX pathname manipulation.
- **Defines:** `PosixPath`, `PosixPathPair`, `PosixPathSplitRoot`, `posixpath_at`, `posixpath_repeat`, `posixpath_strip_trailing`, `posixpath_splitall`, `posixpath_join_parts`, `posixpath_cmp`, `posixpath_normcase`, `posixpath_isabs`, `posixpath_join`, `posixpath_split`, `posixpath_splitext`, `posixpath_splitdrive`, `posixpath_splitroot`, `posixpath_basename`, `posixpath_dirname`, `posixpath_normpath`, `posixpath_commonprefix`, `posixpath_commonpath`.
- **Uses:** no imports. **Used by:** `posixpath_test.ijr`.
- **Inheritance:** none.
- **Plain language:** understands `/usr/bin/x`-style paths.

### libraries/posixpath/posixpath_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::posixpath`.
- **Uses:** `import ijr::posixpath`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks split/join/normalize/commonpath.

### libraries/pprint/pprint.ijr
- **Purpose:** `ijr::pprint` - width-aware pretty printing of arrays.
- **Defines:** `PrettyPrinter`, `pprint_hex2`, `pprint_byte`, `pprint_quote`, `pprint_pformat_strs`, `pprint_pformat_ints`.
- **Uses:** no imports. **Used by:** `pprint_test.ijr`.
- **Inheritance:** none.
- **Plain language:** formats long nested arrays so they fit a line width and stay readable.

### libraries/pprint/pprint_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::pprint`.
- **Uses:** `import ijr::pprint`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks wrapping and indentation.

### libraries/pstats/pstats.ijr
- **Purpose:** `ijr::pstats` - statistics for profiled function calls.
- **Defines:** `PstatsFuncKey`, `PstatsCall`, `PstatsEntry`, `pstats_pad_left`, `pstats_pad_right`, `pstats_fixed3`, `pstats_f8`, `pstats_std_string`, `pstats_basename`, `pstats_same_key`, `pstats_add_callers`, `Pstats`.
- **Uses:** no imports. **Used by:** `pstats_test.ijr`.
- **Inheritance:** none.
- **Plain language:** turns profiler measurements into sorted tables of where time was spent.

### libraries/pstats/pstats_test.ijr
- **Purpose/defines:** testbench (`key`, `main`) for `ijr::pstats`.
- **Uses:** `import ijr::pstats`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks sorting and formatting.

### libraries/queue/queue.ijr
- **Purpose:** `ijr::queue` - FIFO, LIFO and priority queues.
- **Defines (generic):** `FifoQueue`, `LifoQueue`, `PriorityQueue` with `put`, `get`, `peek`, `peek_priority`, `compact`, `swap`, `size`, `empty`, `names`.
- **Uses:** no imports. **Used by:** `queue_test.ijr`.
- **Inheritance:** none.
- **Plain language:** containers that hand items back in first-in-first-out, last-in-first-out or priority order.

### libraries/queue/queue_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::queue`.
- **Uses:** `import ijr::queue`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks retrieval order for each queue.

### libraries/quopri/quopri.ijr
- **Purpose:** `ijr::quopri` - quoted-printable encoding/decoding (RFC 1521).
- **Defines:** `quopri_byte`, `quopri_hex`, `quopri_ishex`, `quopri_unhex`, `quopri_needsquoting`, `quopri_quote`, `quopri_write_line`, `quopri_encode_line`, `quopri_encode`, `quopri_encodestring`, `quopri_decode`, `quopri_decodestring`.
- **Uses:** no imports. **Used by:** `quopri_test.ijr`.
- **Inheritance:** none.
- **Plain language:** encodes mostly-text data so every byte is safe to send in email.

### libraries/quopri/quopri_test.ijr
- **Purpose/defines:** testbench (`ch`, `main`) for `ijr::quopri`.
- **Uses:** `import ijr::quopri`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks soft line breaks and round-trips.

### libraries/random/random.ijr
- **Purpose:** `ijr::random` - pseudo-random helpers.
- **Defines:** `Rng`, `seed`, `randrange`, `randint`, `random_float`, `uniform`, `choice`, `shuffle`, `sample`.
- **Uses:** no imports. **Used by:** `random_test.ijr`; `sdk/ai_1k` uses its own copy.
- **Inheritance:** none.
- **Plain language:** reproducible random numbers, choices and shuffles.

### libraries/random/random_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::random`.
- **Uses:** `import ijr::random`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks ranges, determinism after seeding and shuffles.

### libraries/re/re.ijr
- **Purpose:** `ijr::re` - a backtracking regular-expression engine.
- **Defines:** `Re`, `ReOp`, `ReNode`, `ReParser`, `ReInst`, `ReState`, `ReMatch`, `ReVm`, `Regex` and helpers `re_byte`, `re_ch`, `re_lower`, `re_upper`, `re_is_word`, `re_digit_ranges`, `re_word_ranges`, `re_space_ranges`, `re_complement_ranges`, `re_emit`, `re_compile_node`, `re_fail`, `re_expand`, `re_compile`, `re_match`, `re_search`, `re_fullmatch`, `re_findall`, `re_split`, `re_sub`.
- **Uses:** no imports. **Used by:** `re_test.ijr`.
- **Inheritance:** none.
- **Plain language:** the classic pattern matcher (`\d+`, `(a|b)*`, ...) with match/search/replace.

### libraries/re/re_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::re`.
- **Uses:** `import ijr::re`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks patterns, groups, anchors and substitutions.

### libraries/reprlib/reprlib.ijr
- **Purpose:** `ijr::reprlib` - size-limited textual representations.
- **Defines:** `Repr`, `reprlib_repeat`, `reprlib_byte`, `reprlib_hex2`, `reprlib_quote`, `reprlib_repr_str`, `reprlib_repr_int`, `reprlib_repr_str_list`, `reprlib_repr_int_list`.
- **Uses:** no imports. **Used by:** `reprlib_test.ijr`.
- **Inheritance:** none.
- **Plain language:** prints a value for debugging but truncates huge ones.

### libraries/reprlib/reprlib_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::reprlib`.
- **Uses:** `import ijr::reprlib`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks quoting and truncation limits.

### libraries/sched/sched.ijr
- **Purpose:** `ijr::sched` - an event scheduler driven by a caller-owned clock.
- **Defines:** `SchedEvent`, `Scheduler`.
- **Uses:** no imports. **Used by:** `sched_test.ijr`.
- **Inheritance:** none.
- **Plain language:** stores "run this at time T" events and returns the next one when asked.

### libraries/sched/sched_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::sched`.
- **Uses:** `import ijr::sched`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks ordering, cancellation and delays with a fake clock.

### libraries/shlex/shlex.ijr
- **Purpose:** `ijr::shlex` - shell-like tokenizing and quoting.
- **Defines:** `shlex_space`, `shlex_safe`, `shlex_split`, `shlex_quote`.
- **Uses:** no imports. **Used by:** `shlex_test.ijr`.
- **Inheritance:** none.
- **Plain language:** splits a command line the way a shell would, respecting quotes, and quotes arguments back.

### libraries/shlex/shlex_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::shlex`.
- **Uses:** `import ijr::shlex`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks quoting/escaping round-trips.

### libraries/shutil/shutil.ijr
- **Purpose:** `ijr::shutil` - pure archive/unpack format registries.
- **Defines:** `ShutilResult`, `ShutilArchiveFormat`, `ShutilUnpackFormat`, `shutil_archive`, `shutil_unpack`, `shutil_default_archive_formats`, `shutil_default_unpack_formats`, `ShutilFormats`, `shutil_find_archive`, `shutil_find_unpack`, `shutil_get_archive_formats`, `shutil_get_unpack_formats`, `shutil_valid_extra_args`, `shutil_register_archive_format`, `shutil_unregister_archive_format`, `shutil_extension_owner`, `shutil_register_unpack_format`, `shutil_unregister_unpack_format`.
- **Uses:** no imports. **Used by:** `shutil_test.ijr`; `tarfile`, `zipfile`.
- **Inheritance:** none.
- **Plain language:** the registry that says which archive formats exist and how to pack/unpack each.

### libraries/shutil/shutil_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::shutil`.
- **Uses:** `import ijr::shutil`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks registering/finding formats.

### libraries/sre/sre.ijr
- **Purpose:** `ijr::sre` - a standalone subset of Python's `sre_constants`/`sre_parse` API.
- **Defines:** `SreError`, `Sre`, `SreNode`, `SrePattern`, `SreParser`, `sre_to_int`, `sre_opname`, `sre_anchor_name`, `sre_category_name`, `sre_parse`.
- **Uses:** no imports. **Used by:** `sre_test.ijr`.
- **Inheritance:** none.
- **Plain language:** parses a regular expression into the operation tree a matcher executes.

### libraries/sre/sre_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::sre`.
- **Uses:** `import ijr::sre`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks parsed ops for sample patterns.

### libraries/stat/stat.ijr
- **Purpose:** `ijr::stat` - interpreting file-mode bits.
- **Defines:** 43 declarations: `stat_ST_MODE`, `stat_ST_INO`, `stat_ST_DEV`, `stat_ST_NLINK`, `stat_ST_UID`, `stat_ST_GID`, `stat_ST_SIZE`, `stat_ST_ATIME`, `stat_ST_MTIME`, `stat_ST_CTIME`, `stat_S_IFDIR`, `stat_S_IFCHR`, `stat_S_IFBLK`, `stat_S_IFREG`, `stat_S_IFIFO`, `stat_S_IFLNK`, `stat_S_IFSOCK`, `stat_S_IFDOOR`, `stat_S_IFPORT`, `stat_S_IFWHT`, `stat_S_IRUSR`, `stat_S_IWUSR`, `stat_S_IXUSR`, `stat_S_IRGRP`, `stat_S_IWGRP`, `stat_S_IXGRP`, `stat_S_IROTH`, `stat_S_IWOTH`, `stat_S_IXOTH`, `stat_S_ISUID`, `stat_S_ISGID`, `stat_S_ISVTX`, `stat_S_IMODE`, `stat_S_IFMT`, `stat_S_ISDIR`, `stat_S_ISCHR`, `stat_S_ISBLK`, `stat_S_ISREG`, `stat_S_ISFIFO`, `stat_S_ISLNK`, `stat_S_ISSOCK`, `stat_filetype`, `stat_filemode`.
- **Uses:** no imports. **Used by:** `stat_test.ijr`.
- **Inheritance:** none.
- **Plain language:** decodes the permission/type number the OS stores for a file into "directory", "readable by owner", etc.

### libraries/stat/stat_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::stat`.
- **Uses:** `import ijr::stat`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks type and permission predicates.

### libraries/statistics/statistics.ijr
- **Purpose:** `ijr::statistics` - mean/median/variance helpers.
- **Defines:** `mean`, `sorted_copy`, `median`, `mode`, `pvariance`, `variance`, `pstdev`, `stdev`, `harmonic_mean`, `geometric_mean`.
- **Uses:** no imports. **Used by:** `statistics_test.ijr`.
- **Inheritance:** none.
- **Plain language:** summarizes a list of numbers (average, middle, spread).

### libraries/statistics/statistics_test.ijr
- **Purpose/defines:** testbench (`near`, `main`) for `ijr::statistics`.
- **Uses:** `import ijr::statistics`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks each statistic against known values.

### libraries/str/str.ijr
- **Purpose:** `ijr::str` - string helpers.
- **Defines:** `repeat`, `starts_with`, `ends_with`, `is_space`, `trim_left`, `trim_right`, `trim`, `pad_left`, `pad_right`, `count_char`, `split`, `join`, `replace`, `to_upper`, `to_lower`.
- **Uses:** no imports. **Used by:** `str_test.ijr`.
- **Inheritance:** none.
- **Plain language:** common text operations missing from the core language.

### libraries/str/str_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::str`.
- **Uses:** `import ijr::str`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks every helper.

### libraries/string/string.ijr
- **Purpose:** `ijr::string` - character constants and `Template`.
- **Defines:** `StringConst`, `string_is`, `string_upper`, `string_lower`, `string_split`, `capwords`, `template_ident_char`, `template_lookup`, `Template`.
- **Uses:** no imports. **Used by:** `string_test.ijr`.
- **Inheritance:** none.
- **Plain language:** text utilities plus a `$name`/`${name}` substitution template.

### libraries/string/string_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::string`.
- **Uses:** `import ijr::string`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks constants, casing and template substitution.

### libraries/struct/struct.ijr
- **Purpose:** `ijr::struct` - pack/unpack binary records.
- **Defines:** `struct_big`, `struct_start`, `struct_native`, `struct_align_of`, `struct_align_off`, `struct_next`, `struct_size`, `struct_width`, `struct_push_int`, `struct_read_int`, `struct_signed`, `struct_bad_bytes`, `struct_bad_values`, `struct_calcsize`, `struct_pack`, `struct_unpack`.
- **Uses:** no imports. **Used by:** `struct_test.ijr`.
- **Inheritance:** none.
- **Plain language:** converts numbers to/from fixed-layout binary bytes (e.g. a 4-byte big-endian integer).

### libraries/struct/struct_test.ijr
- **Purpose/defines:** testbench (`tb_hex`, `tb_pack`, `tb_pack1`, `tb_pack2`, `tb_pack3`, `tb_pack6`, `main`) for `ijr::struct`.
- **Uses:** `import ijr::struct`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks layouts, endianness and errors.

### libraries/tabnanny/tabnanny.ijr
- **Purpose:** `ijr::tabnanny` - detect ambiguous indentation (tabs vs spaces).
- **Defines:** `TabnannyToken`, `TabnannyWitness`, `TabnannyWhitespace`, `TabnannyNag`, `tabnanny_format_witnesses`, `tabnanny_process_tokens`, `tabnanny_check_lines`.
- **Uses:** no imports. **Used by:** `tabnanny_test.ijr`.
- **Inheritance:** none.
- **Plain language:** warns when indentation is ambiguous, because that changes a Python-like program's meaning.

### libraries/tabnanny/tabnanny_test.ijr
- **Purpose/defines:** testbench (`tok`, `main`) for `ijr::tabnanny`.
- **Uses:** `import ijr::tabnanny`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks detection on tab/space mixtures.

### libraries/tarfile/tarfile.ijr
- **Purpose:** `ijr::tarfile` - tar archive headers and payloads.
- **Defines:** `tar_BLOCKSIZE`, `tar_RECORDSIZE`, the format constants (`tar_USTAR_FORMAT`, `tar_GNU_FORMAT`), type flags (`tar_REGTYPE`, `tar_LNKTYPE`, `tar_SYMTYPE`, `tar_CHRTYPE`, `tar_BLKTYPE`, `tar_DIRTYPE`, `tar_FIFOTYPE`, `tar_CONTTYPE`, `tar_GNUTYPE_LONGNAME`, `tar_GNUTYPE_LONGLINK`, `tar_XHDTYPE`, `tar_XGLTYPE`), `tar_append`, `tar_slice`, `tar_nts`, `tar_nti`, `tar_octal`, `tar_fits_octal`, `tar_itn`, `tar_stn`, `tar_calc_chksums`, `tar_zero_block`, `tar_chr`, `tar_frombuf`, `tar_split_name`, `tar_tobuf`, `tar_is_tarfile`, `tar_parse`, `tar_build` (33 declarations).
- **Uses:** no imports. **Used by:** `tarfile_test.ijr`.
- **Inheritance:** none.
- **Plain language:** reads/writes the classic `.tar` archive format.

### libraries/tarfile/tarfile_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::tarfile`.
- **Uses:** `import ijr::tarfile`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** builds and parses archives, checks members.

### libraries/templatelib/templatelib.ijr
- **Purpose:** `ijr::templatelib` - template-string (t-string) pieces.
- **Defines:** `TemplatelibInterpolation`, `TemplatelibPart`, `TemplatelibTemplate`, `TemplatelibConvertResult`, `templatelib_str_repr`, `templatelib_ascii`, `templatelib_convert_str`, `templatelib_convert`.
- **Uses:** no imports. **Used by:** `templatelib_test.ijr`.
- **Inheritance:** none.
- **Plain language:** represents a string with holes (`"hello {name}"`) as data so it can be processed before filling.

### libraries/templatelib/templatelib_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::templatelib`.
- **Uses:** `import ijr::templatelib`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks interpolation/conversion.

### libraries/textwrap/textwrap.ijr
- **Purpose:** `ijr::textwrap` - wrap/dedent/indent text.
- **Defines:** `tw_is_space`, `words`, `wrap`, `fill`, `dedent`, `_split_lines`, `indent`, `shorten`, `center`.
- **Uses:** no imports. **Used by:** `textwrap_test.ijr`.
- **Plain language:** reflows paragraphs to a width and fixes common indentation.

### libraries/textwrap/textwrap_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::textwrap`.
- **Uses:** `import ijr::textwrap`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks wrapping, dedenting and indenting.

### libraries/timeit/timeit.ijr
- **Purpose:** `ijr::timeit` - measure small code snippets.
- **Defines:** `timeit_default_number`, `timeit_default_repeat`, `timeit_reindent`, `timeit_timer`, `timeit_once`, `timeit`, `timeit_repeat`, `timeit_min`.
- **Uses:** C++ clock via builtins. **Used by:** `timeit_test.ijr`.
- **Inheritance:** none.
- **Plain language:** runs a piece of code many times and reports the fastest duration.

### libraries/timeit/timeit_test.ijr
- **Purpose/defines:** testbench (`next_time`, `main`) for `ijr::timeit`.
- **Uses:** `import ijr::timeit`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks timing/rounding logic with a fake clock.

### libraries/token/token.ijr
- **Purpose:** `ijr::token` - token constants and helpers.
- **Defines:** `token_all_names`, `token_N_TOKENS`, `token_NT_OFFSET`, `token_num`, `token_name`, `token_ISTERMINAL`, `token_ISNONTERMINAL`, `token_ISEOF`, `token_exact`.
- **Uses:** no imports. **Used by:** `token_test.ijr`.
- **Inheritance:** none.
- **Plain language:** the numeric vocabulary a Python-style tokenizer uses.

### libraries/token/token_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::token`.
- **Uses:** `import ijr::token`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks names and terminal/nonterminal predicates.

### libraries/tokenize/tokenize.ijr
- **Purpose:** `ijr::tokenize` - a Python-source tokenizer.
- **Defines:** `tokenize_ENDMARKER`, `tokenize_NAME`, `tokenize_NUMBER`, `tokenize_STRING`, `tokenize_NEWLINE`, `tokenize_INDENT`, `tokenize_DEDENT`, `tokenize_OP`, `tokenize_COMMENT`, `tokenize_NL`, `tokenize_ERRORTOKEN`, `tokenize_ENCODING`, `tokenize_is_name_start`, `tokenize_is_name_char`, `tokenize_is_digit`, `tokenize_is_quote`, `tokenize_is_string_prefix`, `tokenize`.
- **Uses:** no imports. **Used by:** `tokenize_test.ijr`.
- **Inheritance:** none.
- **Plain language:** splits Python text into tokens (the same idea as `src/lexer` does for Ijr++).

### libraries/tokenize/tokenize_test.ijr
- **Purpose/defines:** testbench (`types`, `main`) for `ijr::tokenize`.
- **Uses:** `import ijr::tokenize`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks token kinds on sample source.

### libraries/tomllib/tomllib.ijr
- **Purpose:** `ijr::tomllib` - a TOML parser.
- **Defines:** `toml_index_of`, `toml_split_on`, `toml_remove_underscores`, `toml_has_entry`, `toml_entry_kind`, `toml_frozen_prefix`, `toml_resolve`, `toml_utf8`, `toml_is_digit`, `toml_is_hex_digit`, `toml_hex_value`, `toml_is_bare_key_char`, `toml_is_value_run_char`, `toml_is_illegal_str_char`, `toml_valid_base`, `toml_is_number_tok`, `toml_parse_int`, `toml_parse_base_int`, `toml_parse_float`, `toml_parse`, `toml_find`, `toml_has`, `toml_get_str`, `toml_get_int`, `toml_get_float`, `toml_get_bool`, `toml_get_datetime`, `toml_array_size`, `toml_get_str_array`, `toml_get_int_array`.
- **Uses:** no imports. **Used by:** `tomllib_test.ijr`.
- **Inheritance:** none.
- **Plain language:** reads the configuration format used by `pyproject.toml`, Rust's `Cargo.toml`, etc.

### libraries/tomllib/tomllib_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::tomllib`.
- **Uses:** `import ijr::tomllib`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks parsing of tables, arrays, numbers, dates and errors.

### libraries/traceback/traceback.ijr
- **Purpose:** `ijr::traceback` - traceback formatting helpers.
- **Defines:** `traceback_format_frame`, `traceback_format_list`, `traceback_format_stack`, `traceback_frame_line`, `traceback_format_exception_only`, `traceback_format_exception`, `traceback_format_exc`, `traceback_print_exception`, `traceback_source_line`, `traceback_format_frame_source`, `traceback_format_short`, `traceback_cause_marker`, `traceback_context_marker`, `traceback_format_chain`, `traceback_print_stack`, `traceback_print_tb`, `traceback_print_exc`, `traceback_frames_from_text`.
- **Uses:** no imports. **Used by:** `traceback_test.ijr`.
- **Inheritance:** none.
- **Plain language:** turns an error plus its call stack into the familiar "Traceback (most recent call last)" text.

### libraries/traceback/traceback_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::traceback`.
- **Uses:** `import ijr::traceback`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks frame and exception formatting.

### libraries/types/types.ijr
- **Purpose:** `ijr::types` - a `SimpleNamespace`-like attribute bag.
- **Defines:** `SimpleNamespace` with `get`, `get_or`, `set`, `has`, `delitem`, `keys`, `values`, `size`, `str`, `copy`, `and`.
- **Uses:** no imports. **Used by:** `types_test.ijr`.
- **Inheritance:** none.
- **Plain language:** an object that holds arbitrary named values, like a mini record.

### libraries/types/types_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::types`.
- **Uses:** `import ijr::types`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks set/get/delete/copy.

### libraries/typing/typing.ijr
- **Purpose:** `ijr::typing` - light typing helpers.
- **Defines:** `typing_make`, `typing_get_origin`, `typing_get_args`, `typing_union`, `typing_is_union`, `typing_str`.
- **Uses:** no imports. **Used by:** `typing_test.ijr`.
- **Inheritance:** none.
- **Plain language:** builds and inspects type descriptions like `int | str`.

### libraries/typing/typing_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::typing`.
- **Uses:** `import ijr::typing`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks union construction/formatting.

### libraries/unittest/unittest.ijr
- **Purpose:** `ijr::unittest` - a tiny `TestCase` with assertions and a result report.
- **Defines:** `TestCase` with `assert_true`, `assert_false`, `assert_eq_int`, `assert_eq_str`, `assert_almost_eq`, `assert_greater`, `assert_less`, `assert_in_str`, `assert_not_in_str`, `fail`, `check`, `ok`, `report`.
- **Uses:** no imports. **Used by:** `unittest_test.ijr`; other test files.
- **Inheritance:** none.
- **Plain language:** a small framework for writing tests that count passes/failures.

### libraries/unittest/unittest_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::unittest`.
- **Uses:** `import ijr::unittest`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks assertions pass/fail as expected.

### libraries/urllib/urllib.ijr
- **Purpose:** `ijr::urllib` - URL parsing and percent-encoding.
- **Defines:** `url_unreserved`, `url_hexdigit`, `url_quote`, `url_quote_plus`, `url_hexval`, `url_unquote`, `url_unquote_plus`, `url_encode`, `url_parse_qsl`, `url_query_get`, `UrlParts`, `url_parse`, `url_unparse`, `url_normpath`, `url_join`, `url_path_segments`, `url_splitext`.
- **Uses:** no imports. **Used by:** `urllib_test.ijr`.
- **Inheritance:** none.
- **Plain language:** breaks `https://host/path?q=1` into its pieces and encodes special characters safely.

### libraries/urllib/urllib_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::urllib`.
- **Uses:** `import ijr::urllib`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks parsing, joining and quoting.

### libraries/uuid/uuid.ijr
- **Purpose:** `ijr::uuid` - RFC 4122/9562 UUIDs.
- **Defines:** `uuid_RESERVED_NCS`, `uuid_RFC_4122`, `uuid_RESERVED_MICROSOFT`, `uuid_RESERVED_FUTURE`, `uuid_is_hex`, `uuid_hex_value`, `uuid_hex`, `uuid_str`, `uuid_hexstr`, `uuid_urn`, `uuid_valid_str`, `uuid_parse_int`, `uuid_from_str`, `uuid_push_u16`, `uuid_push_u32`, `uuid_u16`, `uuid_u32`, `uuid_bytes`, `uuid_from_bytes`, `uuid_bytes_le`, `uuid_from_bytes_le`, `uuid_variant`, `uuid_version`, `uuid_nil`, `uuid_max`, `uuid4`, `uuid_from_hash`, `uuid_NAMESPACE_DNS`, `uuid_NAMESPACE_URL`, `uuid_NAMESPACE_OID`, `uuid_NAMESPACE_X500`.
- **Uses:** no imports. **Used by:** `uuid_test.ijr`.
- **Inheritance:** none.
- **Plain language:** generates and parses globally unique 128-bit identifiers.

### libraries/uuid/uuid_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::uuid`.
- **Uses:** `import ijr::uuid`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks formatting, parsing and version/variant.

### libraries/warnings/warnings.ijr
- **Purpose:** `ijr::warnings` - warning filters and formatting.
- **Defines:** `warnings_lower`, `warnings_prefix`, `warnings_actions`, `warnings_getaction`.
- **Uses:** no imports. **Used by:** `warnings_test.ijr`.
- **Inheritance:** none.
- **Plain language:** decides which warnings to show and how.

### libraries/warnings/warnings_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::warnings`.
- **Uses:** `import ijr::warnings`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks filter matching.

### libraries/wave/wave.ijr
- **Purpose:** `ijr::wave` - read/write WAV (RIFF/WAVE) audio.
- **Defines:** `wave_WAVE_FORMAT_PCM`, `wave_WAVE_FORMAT_EXTENSIBLE`, `wave_u16`, `wave_u32`, `wave_push_u16`, `wave_push_u32`, `wave_tag`, `wave_push_tag`, `wave_parse`, `wave_build`.
- **Uses:** no imports. **Used by:** `wave_test.ijr`.
- **Inheritance:** none.
- **Plain language:** reads and writes uncompressed sound files.

### libraries/wave/wave_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::wave`.
- **Uses:** `import ijr::wave`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** builds a WAV, parses it back and checks the samples.

### libraries/wsgiref/wsgiref.ijr
- **Purpose:** `ijr::wsgiref` - HTTP header handling and a minimal WSGI-style server.
- **Defines:** `wsgiref_tspecials`, `wsgiref_lower`, `wsgiref_replace`, `wsgiref_has_special`, `wsgiref_formatparam`, `wsgiref_split_on`, `wsgiref_normpath`, `wsgiref_util_is_hop_by_hop`, `wsgiref_util_guess_scheme`, `wsgiref_util_application_uri`, `wsgiref_util_request_uri`, `wsgiref_util_shift_path_info`, `wsgiref_util_setup_testing_defaults`, `wsgiref_sockaddr`, `wsgiref_server_bind`, `wsgiref_server_accept`, `wsgiref_server_close`, `wsgiref_recv`, `wsgiref_send`, `wsgiref_trim`, `wsgiref_split_lines`, `wsgiref_split_spaces`, `wsgiref_parse_request`, `wsgiref_build_response`, `wsgiref_demo_app`, `wsgiref_serve_one`, `wsgiref_serve`.
- **Uses:** no imports. **Used by:** `wsgiref_test.ijr`.
- **Inheritance:** none.
- **Plain language:** the small "web server glue" interface between an HTTP server and an application function.

### libraries/wsgiref/wsgiref_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::wsgiref`.
- **Uses:** `import ijr::wsgiref`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks request parsing and response building over a socket pair.

### libraries/xml/xml.ijr
- **Purpose:** `ijr::xml` - XML text helpers from `xml.sax.saxutils`.
- **Defines:** 56 declarations: `xml_replace`, `xml_escape`, `xml_escape_entities`, `xml_unescape`, `xml_unescape_entities`, `xml_quoteattr`, the DOM node-type constants (`xml_ELEMENT_NODE`, `xml_ATTRIBUTE_NODE`, `xml_TEXT_NODE`, `xml_CDATA_SECTION_NODE`, `xml_ENTITY_REFERENCE_NODE`, `xml_ENTITY_NODE`, `xml_PROCESSING_INSTRUCTION_NODE`, `xml_COMMENT_NODE`, `xml_DOCUMENT_NODE`, `xml_DOCUMENT_TYPE_NODE`, `xml_DOCUMENT_FRAGMENT_NODE`, `xml_NOTATION_NODE`), the exception constants (`xml_INDEX_SIZE_ERR` ... `xml_VALIDATION_ERR`), namespace constants (`xml_XML_NAMESPACE`, `xml_XMLNS_NAMESPACE`, `xml_XHTML_NAMESPACE`, `xml_EMPTY_NAMESPACE`, `xml_EMPTY_PREFIX`), node-event constants (`xml_NODE_CLONED`, `xml_NODE_IMPORTED`, `xml_NODE_DELETED`, `xml_NODE_RENAMED`), filter/show constants (`xml_FILTER_ACCEPT`, `xml_FILTER_REJECT`, `xml_FILTER_SKIP`, `xml_SHOW_ALL`, `xml_SHOW_ELEMENT`, `xml_SHOW_ATTRIBUTE`, `xml_SHOW_TEXT`), and parsing helpers `xml_split_qname`, `xml_join_qname`, `xml_trim`, `xml_unquote_val`, `xml_split_arg`, `xml_unescape_full`.
- **Uses:** no imports. **Used by:** `xml_test.ijr`.
- **Inheritance:** none.
- **Plain language:** escapes text for XML and provides the standard XML names/constants.

### libraries/xml/xml_test.ijr
- **Purpose/defines:** testbench (`main`) for `ijr::xml`.
- **Uses:** `import ijr::xml`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** checks escaping, unescaping and name splitting.

### libraries/zipfile/zipfile.ijr
- **Purpose:** `ijr::zipfile` - ZIP archives on byte buffers.
- **Defines:** `zip_ZIP_STORED`, `zip_ZIP_DEFLATED`, `zip_ZIP_BZIP2`, `zip_ZIP_LZMA`, `zip_append`, `zip_slice`, `zip_str_to_bytes`, `zip_bytes_to_str`, `zip_u16`, `zip_u32`, `zip_push_u16`, `zip_push_u32`, `zip_crc32`, `zip_dos_time`, `zip_dos_date`, `zip_decode_dos`, `zip_default_date`, `zip_find_end`, `zip_is_zipfile`, `zip_parse`, `zip_read_entry`, `zip_read`, `zip_index`, `zip_build`.
- **Uses:** no imports. **Used by:** `zipfile_test.ijr`.
- **Inheritance:** none.
- **Plain language:** reads and writes `.zip` files (the format behind `.docx`, `.jar`, etc.).

### libraries/zipfile/zipfile_test.ijr
- **Purpose/defines:** testbench (`tb_bytes`, `main`) for `ijr::zipfile`.
- **Uses:** `import ijr::zipfile`. **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** builds an archive, reads entries back and checks the end record.

### libraries/integration/integration_test.ijr
- **Purpose:** imports **every** standard-library module in one program, to prove they all parse/merge together without name clashes.
- **Defines:** `main`.
- **Uses:** all `ijr::*` modules (the long import list).
- **Used by:** `make libraries-test`.
- **Inheritance:** none. **Plain language:** the "everything at once" smoke test for the standard library.

### libraries/web/web.ijr
- **Purpose:** `ijr::web` - a small HTTP/1.1 + HTTP/2 server and router (Flask-like), with WebSocket, sessions, cookies, multipart, templates, HPACK, TLS/ALPN and static files.
- **Defines:** 227 declarations including `HttpRequest`, `HttpResponse`, `Route`, `WsRoute`, `Router`, `AlpnSlot`, `AlpnState`, `Server`, `Http2Frame`, `Http2Stream`, `HpackContext`, `Http2Conn`, `WebSocketFrame`, `WebSocket`, `Cookie`, `CookieOptions`, `Session`, `MultipartPart`, `TemplateContext`, plus the `web_*` free functions (string/byte helpers, SHA-1/base64, Huffman, URL/query parsing, HTTP parsing/formatting, routing, WebSocket handshake/frames, cookies/sessions, multipart, templates, HTTP/2 frames/HPACK/streams/priority/push, TLS accept/ALPN, bind/accept loop).
- **Uses:** no imports. **Used by:** `web_test.ijr`, `web_app.ijr`, `web_fuzz.ijr`, `web_load.ijr`.
- **Inheritance:** none declared (all classes are independent value types).
- **Plain language:** a complete miniature web framework - it accepts connections, understands HTTP/1.1 and HTTP/2, matches URLs to handlers, upgrades to WebSockets, and serves templated or static pages.

### libraries/web/web_app.ijr
- **Purpose:** a demo web application built on `ijr::web`.
- **Defines:** `Demo`, `ReadFile`, `ContentType`, `ServeStatic`, `StaticFile`, `Home`, `Assets`, `JsonEscape`, `ApiHello`, `ApiEcho`, `LogRequest`, `WsEcho`, `PrintHelp`, `main`.
- **Uses:** `import ijr::web`.
- **Used by:** manual demo (`make` target / run directly).
- **Inheritance:** none.
- **Plain language:** an example showing routes, static files, JSON APIs and a WebSocket echo.

### libraries/web/web_fuzz.ijr
- **Purpose:** fuzz-style robustness testing of the HTTP/2, HPACK, WebSocket, multipart, chunked and request parsers.
- **Defines:** `Fuzz`, `fz_seed`, `fz_next`, `fz_range`, `fz_repeat`, `fz_hex`, `fz_fail`, `fz_mutate`, `fz_check_request`, `fz_check_h2`, `fz_check_hpack`, `fz_check_ws`, `fz_check_multipart`, `fz_check_chunked`, `FuzzHome`, `fz_pair`, `fz_h2_conn`, `fz_ws_conn`, `fz_read_request`, `fz_run`, `main`.
- **Uses:** `import ijr::web`.
- **Used by:** manual/CI fuzz runs.
- **Inheritance:** none.
- **Plain language:** throws random malformed input at the parsers to make sure they never crash.

### libraries/web/web_load.ijr
- **Purpose:** load/performance client for the server (HTTP/1.1, HTTP/2, TLS, WebSocket).
- **Defines:** `Load`, `LoadHandler`, `LoadConnect`, `LoadReadResponse`, `LoadNowMs`, `LoadMakeCert`, `LoadSslConnect`, `LoadSslClose`, `LoadH2Tls`, `LoadWsEcho`, `LoadWsTls`, `LoadClient`, `main`.
- **Uses:** `import ijr::web`.
- **Used by:** manual benchmarking.
- **Inheritance:** none.
- **Plain language:** connects many times and measures how the server behaves under load.

### libraries/web/web_test.ijr
- **Purpose:** the full test suite for the web server: HTTP/1.1, HTTP/2 (flow control, priority, push, limits, headers), WebSocket, TLS/HTTPS with generated certificates, static files and routing.
- **Defines:** `HandleHome`, `HandleUser`, `HandleEcho`, `HandlePing`, `HandleChunked`, `HandleTrailer`, `HandleStyle`, `HandleConnect`, `HandleIndex`, `HandleA`, `HandleB`, `HandleC`, `HandleBig`, `WsEcho`, `NowMs`, `AlpnResult`, `HexBytes`, `BytesHex`, `GuardAdmin`, `Connect`, `ReadAll`, `ReadN`, `EchoListen`, `EchoServe`, `ReadResponse`, `HttpGet`, `H2Client`, `H2FlowClient`, `H2PriorityClient`, `H2PushClient`, `Repeat`, `H2StreamLimitClient`, `H2WindowClient`, `H2MaxFrameClient`, `H2ExpectClient`, `H2HeaderListClient`, `H2ConnectClient`, `H2StateClient`, `ContinueClient`, `H2NestedPushClient`, `H2PushPeerLimitClient`, `MakeCert`, `HttpsGet`, `WriteFile`, `ReadFile`, `MakeClientCerts`, `HttpsGetCert`, `H2TlsClient`, `main`.
- **Uses:** `import ijr::web`.
- **Used by:** `make libraries-test`.
- **Inheritance:** none.
- **Plain language:** starts a real server on localhost and talks to it with hand-written clients for each protocol feature.

### libraries/web/README.md
- **Purpose:** documentation of the web library (usage, routes, protocol support).
- **Defines:** prose. **Used by:** humans.

### libraries/web/static/app.js
- **Purpose:** browser-side JavaScript for the demo web app (fetches the API, updates the page).
- **Defines:** JavaScript functions only. **Uses:** the JSON endpoints of `web_app.ijr`.
- **Used by:** `libraries/web/static/index.html`. **Inheritance:** none (JS).
- **Plain language:** makes the demo page interactive.

### libraries/web/static/data.json
- **Purpose:** sample JSON data served by the demo app.
- **Defines:** JSON only. **Used by:** `web_app.ijr` / `app.js`. **Inheritance:** none.

### libraries/web/static/index.html
- **Purpose:** the demo app's HTML page.
- **Defines:** HTML markup. **Uses:** `style.css` and `app.js`. **Inheritance:** none.

### libraries/web/static/style.css
- **Purpose:** the demo app's stylesheet.
- **Defines:** CSS rules. **Used by:** `index.html`. **Inheritance:** none.
- **Plain language:** these four files are a tiny web site, served by the Ijr++ demo server.

---

## 15. `tests/` - the test suite

Format: one bullet per file with **purpose / defines / uses / inheritance /
plain language**. Unless noted, `Inherits: -` (no inheritance) and a `.ijr`
test defines `main`, returning 0 on success or a failing test id. The
directory determines the `make` target (`test`, `sema`, `codegen`, `module`,
`importmerge`, `e2e`, `compile`, `testbench`, `brute`, `leak-check`,
`clean-check`, `interpreter-test`, `runtime-abi-test`).

### tests/grammar - language features that must compile and run
- **`tests/grammar/01_pointers.ijr`** - pointer syntax; defines `class Chunk`; no `main` (a parse/codegen fragment). Plain: `T*`, `&x`, `->&` field access.
- **`tests/grammar/02_errors.ijr`** - `ERROR class NotFound(inherits: Exception)`; error values and `@Risk Try`. Inherits: `NotFound` extends `Exception`. Plain: how a function reports failure as a value.
- **`tests/grammar/03_data.ijr`** - `data` declarations (SIMD-style packed field groups).
- **`tests/grammar/abi.ijr`** - `$cc` / `$naked` calling conventions and prologue-free functions.
- **`tests/grammar/arrow_member.ijr`** - `array[T]()` in expression position; defines `class S`, `f`, `empty_list`, `main`.
- **`tests/grammar/atomic.ijr`** - `$fence` / `$atomic`; defines `class Counter`, `main`.
- **`tests/grammar/autovec.ijr`** - `array[auto]`, element type deduced from the initializer.
- **`tests/grammar/await.ijr`** - `await` marks a function resumable; `ijr::after` is the runtime awaitable; defines `step`, `main`.
- **`tests/grammar/bang_comment.ijr`** - `!` is `not`, and a comment-only body is an empty body.
- **`tests/grammar/bitwise.ijr`** - `& | ^ ~ << >>`.
- **`tests/grammar/c_types.ijr`** - C type words (`const unsigned char*`, multi-level pointers); defines `byte_at`, `first_len`, `main`.
- **`tests/grammar/compound_assign.ijr`** - `+= -= *= /= %= &= |= ^= <<= >>=`, target evaluated once; defines `class P`, `class Counter`, `next`, `bump`, `main`.
- **`tests/grammar/comptime.ijr`** - `$comptime` constants (constexpr).
- **`tests/grammar/comptime_block.ijr`** - `$comptime:` block: declarations are constexpr and stay visible.
- **`tests/grammar/comptime_if.ijr`** - `$comptime if` (compile-time branch).
- **`tests/grammar/export.ijr`** - `$export`: C linkage/default visibility.
- **`tests/grammar/fields.ijr`** - `$fields(T)` reflection; defines `class Point`, `main`.
- **`tests/grammar/float_literal.ijr`** - float literals keep full precision through C++.
- **`tests/grammar/funcref.ijr`** - function-value types `func(...) -> T`, lambdas, named functions; defines `square`, `Apply`, `main`.
- **`tests/grammar/generic_where.ijr`** - `where T: Base` constraints on generic funcs/classes; defines `Animal`, `Dog`, `Drawable`, `Kennel`, `Crate`, `describe`, `bump`, `main`; `Dog` inherits `Animal`.
- **`tests/grammar/hex.ijr`** - hex integer literals.
- **`tests/grammar/insn.ijr`** - `$insn` exact instruction intrinsics.
- **`tests/grammar/int32.ijr`** - `int` is 32-bit and wraps like C++ `int` in both backends.
- **`tests/grammar/kernel.ijr`** - `$kernel` GPU kernels (643 lines): a normal Ijr function on CPU, lowerable to GPU ISA; defines `abs`, `max`, `min`, `tanh`, `sigmoid`, `floor`, `ceil`, `round`, `sin`, `cos`, `pow`, the `*64` double variants and `main`.
- **`tests/grammar/layout.ijr`** - `$align` / `$packed` and `sizeof`/`alignof`/`offsetof`; defines `class FieldAlign`, `class Flags`, `main`.
- **`tests/grammar/member_order.ijr`** - class parameters are declared before fields and initialized in declaration order; defines `class Shape`, `class Nested`, `main`.
- **`tests/grammar/operator_overload.ijr`** - operator method names and class-parameter constructors; defines `class Vec`, `main`.
- **`tests/grammar/section.ijr`** - `$section`: functions/static data in named linker sections; defines `class Store`, `main`.
- **`tests/grammar/syscall.ijr`** - `$syscall` direct kernel syscall (e.g. getpid).
- **`tests/grammar/template_call.ijr`** - explicit template arguments `f[T1, T2](args)`; defines `oneval`, `main`.
- **`tests/grammar/thread.ijr`** - `$thread` / `$join` with shared state; defines `class Shared`, `Bump`, `main`.
- **`tests/grammar/typename.ijr`** - `$typename(T)` at compile time; defines `class Point`, `main`.
- **`tests/grammar/volatile.ijr`** - `$volatile` MMIO-style declarations; defines `peek`, `poke`, `main`.

### tests/e2e - whole programs compiled to C++ and run
- **`tests/e2e/alloc_ctrl.ijr`** - `$balloc` (eager, one shared instance) vs `$alloc` (lazy, per use); defines `class Config`, `class Registry`, `main`.
- **`tests/e2e/array.ijr`** - array parameters, indexing and mutation; defines `sum`, `main`.
- **`tests/e2e/await_suspend.ijr`** - compiled coroutine suspension/interleaving; defines `class G`, `probe`, `a`, `b`, `outer`, `class L`, `p1`, `p2`, `interleave`, `main`. Plain: proves an async call really pauses and another runs meanwhile.
- **`tests/e2e/const.ijr`** - `$const` parameters (const reference); defines `class Vec3`, `main`.
- **`tests/e2e/default_arg.ijr`** - default parameter values; defines `greet`, `main`.
- **`tests/e2e/delete.ijr`** - `alloc`/`delete` and pointer field access; defines `class Block`, `main`.
- **`tests/e2e/generic.ijr`** - generic classes `temp@type[T] class Box`; defines `Box`, `main`.
- **`tests/e2e/generic_func.ijr`** - generic functions; defines `identity`, `larger`, `main`.
- **`tests/e2e/main.ijr`** - many features at once (imports, ERROR class, `@Risk Try`, `else`, `new`, `->&`); defines `Fail`, `main`.
- **`tests/e2e/move.ijr`** - `$move` class (movable); defines `makeBuffer`, `main`.
- **`tests/e2e/multi_inherit.ijr`** - multiple inheritance; defines `A`, `B`, `C` (`C inherits A, B`), `main`.
- **`tests/e2e/operator.ijr`** - operator overloading `func +`; defines `class Vec3`, `main`.
- **`tests/e2e/overload.ijr`** - method overloading by parameter type; defines `class Greeter`, `main`.
- **`tests/e2e/raii.ijr`** - automatic cleanup (`Del` destructor); defines `class File`, `main`.
- **`tests/e2e/static_member.ijr`** - static fields/methods; defines `class Counter`, `main`.
- **`tests/e2e/vecmath.ijr`** - declares the `Math` class and `Vec3` data used by `tests/e2e/main.ijr`; no `main` (a library fragment).

### tests/brute - exhaustive feature coverage
- **`tests/brute/brute.ijr`** - a library exercising every Ijr++ feature (classes with inheritance, generics, refs/out, lambdas, tuples, unions, SIMD, signals, properties, variadics, value generics, foreach, errors, dyn/any/big integers, scoped/ref declarations...). Defines `Animal`, `Dog`, `Swimmer`, `Flyer`, `Duck`, `Box`, `identity`, `use_identity`, `Num`, `Dotter`, `Res`, `Counter`, `Boom`, `safe`, `collatz`, `sum_to`, `sum_array`, `maxi`, `pair_sum`, `scoped_val`, `decl_features`, `dyn_features`, `big_features`, `conv_features`, `lambda_features`, `inc_ref`, `ref_features`, `divmod`, `tuple_features`, `sq_expr`, `expr_features`, `pick_val`, `union_features`, `zero`, `out_features`, `class Btn`, `signal_features`, `sq_ann`, `ann_features`, `class Pt`, `prop_features`, `inc_features`, `simd_features`, `vsum`, `nret`, `variadic_features`, `Fixed`, `vget`, `value_generic_features`, `classify`, `elseif_features`, `loop_features`, `foreach_features`, `class UHolder`, `union_take`, `union_take2`, `union_pos_features`, `lambda_block_features`, `scoped_name_features`. Inherits: `Dog extends Animal`, `Duck extends Swimmer, Flyer`.
- **`tests/brute/brute_tb.rsijr`** - the testbench: imports `brute` and asserts every feature; defines `main`; returns 0 or a failing id.
- **`tests/brute/clean.ijr`** - allocates and frees (defines `safe_sum`); used by `tests/brute/clean_tb.rsijr`.
- **`tests/brute/clean_tb.rsijr`** - drives the clean code (defines `main`); used by `clean-check`.
- **`tests/brute/leak.ijr`** - intentionally leaks (defines `leaky`); used to prove the leak checker detects leaks.
- **`tests/brute/leak_main.ijr`** - the leak as a standalone program (defines `main`).
- **`tests/brute/leak_tb.rsijr`** - drives the leaky code so the sanitizer catches it (defines `main`).

### tests/interp - the interpreter backend (run without g++)
- **`tests/interp/await.ijr`** - resumable fibers: a function with `await` suspends and resumes; defines `AwaitError`, `later`, `inner`, `outer`, `maybe`, `main`.
- **`tests/interp/await_chain.ijr`** - async propagation through a call chain; defines `base`, `mid`, `top`, `shout`, `contexts`, `tail`, `stored`, `main`.
- **`tests/interp/await_else.ijr`** - `else`-guarded async calls; defines `Boom`, `risky`, `guarded_call`, `guarded_await`, `main`.
- **`tests/interp/await_prop.ijr`** - a non-awaiting caller still gets a value from an async call; defines `later`, `takes_int`, `ret`, `judge`, `main`.
- **`tests/interp/await_user.ijr`** - `await f()` on a user async function; defines `work`, `nested`, `outer`, `text`, `use_text`, `show`, `main`.
- **`tests/interp/bang_comment.ijr`** - `!` is `not`; comment-only bodies.
- **`tests/interp/basics.ijr`** - core expressions, loops, functions, f-strings, arrays; defines `fib`, `main`.
- **`tests/interp/classes.ijr`** - classes, inheritance, properties, generics, lambdas; defines `Counter`, `Doubler`, `Base`, `Derived`, `Sized`, `Inner`, `Holder`, `Plain`, `Temp`, `Box`, `main`. Inherits: `Derived extends Base` (and `Counter`-style classes are independent).
- **`tests/interp/compound_assign.ijr`** - compound assignment on variables, fields, indexes, pointer targets and `str`, index evaluated once; defines `class P`, `class Counter`, `next`, `bump`, `main`.
- **`tests/interp/div_zero.ijr`** - integer division/modulo by zero is a caught runtime error, not UB.
- **`tests/interp/else_value.ijr`** - the value of an else-guarded expression; defines `main`, `early`, `selfassign`, `arms`.
- **`tests/interp/errors.ijr`** - error values, `@Risk Try` and else arms; defines `Bad`, `main`.
- **`tests/interp/fstring.ijr`** - f-string interpolation/escapes/formatting match the compiled backend.
- **`tests/interp/generic_where.ijr`** - `where T: Base` constraints (mirror of the grammar test); defines `Animal`, `Dog`, `Drawable`, `Kennel`, `Crate`, `describe`, `bump`, `main`; `Dog` inherits `Animal`.
- **`tests/interp/int32.ijr`** - 32-bit wrapping `int` in the interpreter.
- **`tests/interp/object_semantics.ijr`** - class objects are value types: storing copies, methods mutate the receiver; defines `Inner`, `Outer`, `Counter`, `Holder`, `Node`, `takeByValue`, `takeByRef`, `main`.
- **`tests/interp/operator_index_write.ijr`** - writing through an overloaded `operator[]` (interpreter-only); defines `RefInts`, `main`.
- **`tests/interp/operators.ijr`** - operator methods dispatch like C++; defines `class Num`, `main`.
- **`tests/interp/ptr_arith.ijr`** - `p + n`, `p - n`, `p[i]`, `*p`, `p - q`, comparisons; defines `class P`, `second`, `main`.
- **`tests/interp/refs.ijr`** - `ref` parameters and pointers; defines `class Box`, `class Counter`, `bump`, `swap`, `main`.
- **`tests/interp/slicing.ijr`** - object slicing when a derived value is stored in a base slot; defines `class Shape`, `class Square`, `describe`, `make`, `main`; `Square inherits Shape`.
- **`tests/interp/string_char.ijr`** - `s[i]` is a C++ `char`: promotes in arithmetic, prints as a character, writes back.
- **`tests/interp/string_escapes.ijr`** - escapes decoded exactly like C++.
- **`tests/interp/template_call.ijr`** - explicit value-template arguments in a call; defines `vget`, `main`.
- **`tests/interp/value_semantics.ijr`** - arrays are value types (storing copies).
- **`tests/interp/host_await.cpp`** - C++ host test: a host completes an awaitable from its own code; uses the `HostAwaitable` API; run by `make host-await-test`.
- **`tests/interp/coop_await.cpp`** - C++ host test: cooperative await with the host owning the event loop (`CoopRun::step/resume`); run by `make coop-await-test`.
- **`tests/interp/call_in_run.cpp`** - C++ host test: calling functions inside a live run (`callInRun`); run by `make call-in-run-test`.
- **`tests/interp/debug_api.cpp`** - C++ host test: pause hook, call stack, frame locals, `evalInFrame`; run by `make debug-api-test`.

### tests/module - imports, includes and merging
- **`tests/module/imports.ijr`** - imports `ijr::Math`, `cpp::vector`, `ext::Qt` and `using @std`; defines `class TestModule`; no `main` (resolved by `make module`).
- **`tests/module/app.ijr`** - imports `ijr::Math` and calls `Math::absOf`; defines `main`.
- **`tests/module/mathlib.ijr`** - a local module defining `add`, `sub` (used by the from-import tests).
- **`stdlib/Math.ijr`** - a local `ijr::Math` module; defines `class Math`; imports `cpp::cmath`.
- **`tests/module/use_alias.ijr`** - `from ijr::mathlib import add as plus`; defines `main`.
- **`tests/module/use_alias2.ijr`** - `from ijr::mathlib import sub`; defines `main`.
- **`tests/module/usepkg.ijr`** - resolves `ijr::helper` through `--module-path`; defines `main`.
- **`pkg/helper/helper.ijr`** - a module found at `<pkg>/helper/helper.ijr`; defines `helper_twice`.
- **`tests/module/cycle_a.ijr`** / **`tests/module/cycle_b.ijr`** - mutually importing modules; define `class CycleA` / `class CycleB`.
- **`tests/module/cycle_main.ijr`** - imports the cycle and runs it; defines `main`.
- **`tests/module/header_local.h`** - a local C++ header used by `tests/module/header_local_include.ijr`.
- **`tests/module/header_local_include.ijr`** - quoted include resolved relative to the `.ijr` source; defines `main`.
- **`tests/module/header_include_system.ijr`** - a nested system include from `/usr/include`; defines `main`.
- **`tests/module/header_nested_sys_socket.ijr`** - `c::sys::socket <h>` -> `#include <sys/socket.h>`; defines `main`.
- **`tests/module/header_c_math.ijr`**, **`tests/module/header_c_stdio.ijr`**, **`tests/module/header_c_stdlib.ijr`**, **`tests/module/header_c_string.ijr`**, **`tests/module/header_c_time.ijr`** - C header interop (`math.h`, `stdio.h`, `stdlib.h`, `string.h`, `time.h`); each defines `main`.
- **`tests/module/header_cpp_algorithm.ijr`**, **`tests/module/header_cpp_cmath.ijr`**, **`tests/module/header_cpp_map.ijr`**, **`tests/module/header_cpp_memory.ijr`**, **`tests/module/header_cpp_string.ijr`**, **`tests/module/header_cpp_vector.ijr`**, **`tests/module/header_cpp_vector_using.ijr`** - C++ header interop (`std::sort`, `std::map`, `std::unique_ptr`, `std::vector`, `using @std`); each defines `main`.
- **`tests/module/header_ext_qt.ijr`** - `ext::Qt` resolves `bindings/Qt.ijrh`; defines `main`.
- **`tests/module/header_link_zlib.ijr`** - a system header whose symbols need `--link -lz`; defines `main`.
- **`tests/module/bindings/Qt.ijrh`** - the C++ binding header for `ext::Qt` (a `.ijrh` file is included as quoted C++).
- **`tests/module/native_asm.ijr`** - imports `asm::native_asm` plus an `ext::` binding; calls `asm_add(2, 3)`. Defines `main`.
- **`tests/module/native_asm.s`** - x86-64 System V assembly exporting `asm_add` (`movl %edi,%eax; addl %esi,%eax; ret`).
- **`tests/module/bindings/native_asm.ijrh`** - `extern "C" int asm_add(int, int);` - assembly has no declarations, so its ABI is declared by hand.
- **`tests/module/native_rust.ijr`** - imports `rust::native_rust`; calls `rust_add` and `rust_mul`. Defines `main`.
- **`tests/module/native_rust.rs`** - Rust source with `#[no_mangle] pub extern "C"` functions `rust_add` (i32) and `rust_mul` (i64), plus a non-exported `hidden`.
- **`tests/module/native_zig.ijr`** - imports `zig::native_zig`; calls `zig_add`. Defines `main`.
- **`tests/module/native_zig.zig`** - Zig `export fn zig_add`.
- **`tests/module/native_d.ijr`** - imports `d::native_d`; calls `d_add`. Defines `main`.
- **`tests/module/native_d.d`** - D `extern (C) int d_add(...)`.
- **`tests/module/native_go.ijr`** - imports `go::native_go`; calls `go_add`. Defines `main`.
- **`tests/module/native_go.go`** - Go `//export go_add` in a cgo file.
- **`tests/module/native_modpath.ijr`** - imports `rust::mod_helper`, found through `--module-path tests/module/native_pkg`; calls `path_add`. Defines `main`.
- **`tests/module/native_pkg/mod_helper.rs`** - the Rust module used by `native_modpath.ijr` (`path_add`).
- **`tests/module/native_missing.ijr`** - expects failure: `import rust::nope` has no source; `main` is never reached.
- **Used by:** all of the above are run by the Makefile's `module` target (`--resolve`, `--emit-cpp`, and `--compile` when the language's compiler is installed); each declares `main` except the fragments.

### tests/runtime_abi - generated runtime must match the docs
- **`tests/runtime_abi/main.ijr`** - a program using every runtime feature so the emitted C++ contains the whole documented surface; defines `class Btn`, `class Point`, `AbiError`, `main`.
- **`tests/runtime_abi/check_runtime_abi.py`** - Python checker: runs the compiler on `tests/runtime_abi/main.ijr` and verifies every symbol/version from `docs/runtime_abi.md` is present; run by `make runtime-abi-test`.

### tests/sema - programs that must be rejected
- **`tests/sema/array_declarator.ijr`** - a C-style `char buf[4]` declarator must be rejected with a clear error, not silently dropped; defines `main`.
- **`tests/sema/bad_float_width.ijr`** - `FLOAT data V(...) $b'8`: an invalid float bit width (must fail).
- **`tests/sema/free_self.ijr`** - a free function with a `self` parameter (must fail); defines `g`.
- **`tests/sema/no_self.ijr`** - a class method without `self` (must fail); defines `class A`.

### tests/compile_fail - must fail in C++ (constraints)
- **`tests/compile_fail/await_field_init.ijr`** - `await` in a class-field initializer must be rejected (no resumable frame); defines `class Holder`, `main`.
- **`tests/compile_fail/where_unsatisfied.ijr`** - `T: Animal` but a `Rock` is passed; defines `class Animal`, `class Rock`, `describe`, `main` - the C++ `static_assert` rejects it.
- **`tests/compile_fail/where_class_unsatisfied.ijr`** - the same for a class template argument; defines `class Shape`, `class Rock`, `Box`, `main`.

### tests/tb - testbench mode (`ijr-compile test dut.ijr tb.rsijr`)
- **`tests/tb/counter.ijr`** - the device under test; defines `Public class Counter` with `add`/`mul`.
- **`tests/tb/counter_tb.ijr`** - a testbench importing `counter`; defines `main`.
- **`tests/tb/counter_tb.rsijr`** - the same testbench with the `.rsijr` extension (the "runnable test" suffix); defines `main`. Both are run by `make testbench` (under sanitizers too).

### tests/codegen_stubs.hpp
- **Purpose:** companion stubs for codegen verification: the grammar fragments reference external types/functions (`Block`, ...), so `make codegen` prepends this header to the emitted C++ and checks it compiles with `g++ -fsyntax-only`.
- **Defines:** stub declarations. **Inheritance:** none. **Plain language:** fake stand-ins so the generated code can be syntax-checked in isolation.

---

## 16. Index

### 16.1 C++ side (`src/`)

| File | Classes / structs / enums | Key functions |
|---|---|---|
| `src/main.cpp` | `CompileOpts`, `Action` (local enum) | `main`, `print_usage`, `emit_cpp`, `run_sanitized`, `do_compile`, `parse_file`, `print_diagnostic` |
| `src/diag.hpp` | `Diagnostic` | - |
| `src/lexer/token.hpp` | `TokenKind`, `Token` | - |
| `src/lexer/lexer.hpp/.cpp` | `Lexer` | `tokenize`, `lex_number`, `lex_ident`, `lex_string`, `lex_fstring`, `lex_op` |
| `src/parser/ast.hpp/.cpp` | `TypeNode`, `ParamNode`, `ParamKind`, `Expr` + `IntLit`, `FloatLit`, `BoolLit`, `StrLit`, `NullLit`, `IdentExpr`, `SelfExpr`, `ErrorLit`, `BinaryExpr`, `TernaryExpr`, `UnaryExpr`, `AssignExpr`, `AwaitExpr`, `MemberExpr`, `DerefExpr`, `IndexExpr`, `CallExpr`, `AllocExpr`, `NewExpr`, `ArrayLit`, `CallErrExpr`, `TupleExpr`, `LambdaExpr`, `SyscallExpr`, `InsnExpr`, `TypeNameExpr`, `FieldNamesExpr`, `ElseExpr`; `Stmt` + `ReturnStmt`, `ExprStmt`, `CommentStmt`, `BindDecl`, `VarDecl`, `ScopedDecl`, `RefDecl`, `CallErrStmt`, `DeleteStmt`, `BreakStmt`, `ContinueStmt`, `FenceStmt`, `AtomicStmt`, `ThreadStmt`, `JoinStmt`, `ComptimeBlockStmt`, `BlockStmt`, `IfStmt`, `ForEachStmt`, `WhileStmt`, `ForStmt`; `ElseArm`, `FuncDecl`, `FieldDecl`, `PropertyDecl`, `ClassDecl`, `ErrorClassDecl`, `DataDecl`, `ImportDecl`, `UsingDecl`, `IncludeDecl`, `TemplateParam`, `TypeConstraint`, `Access`, `BinOp`, `UnOp`, `EKind`, `SKind`, `IncOp`, `Program` | every node's `dump`, `TypeNode::to_str` |
| `src/parser/parser.hpp/.cpp` | `Parser`, `FatalParse` | `parse_program`, `parse_top_decl`, `parse_class`, `parse_func`, `parse_statement`, `parse_expr` and the whole precedence chain |
| `src/sema/sema.hpp/.cpp` | `SemanticChecker` | `check`, `check_data`, `check_func`, `check_class`, `check_error_class`, `check_stmt`, `check_expr`, `check_for`, `check_else`, `func_signature` |
| `src/codegen/codegen.hpp/.cpp` | `CodeGen`; `GpuAsm` (local) | `emit`, `emit_data`, `emit_class`, `emit_error_class`, `emit_func`, `expr_str`, `stmts_str`, `emit_dyn_runtime`, `emit_any_runtime`, `emit_big_runtime`, `emit_signal_runtime`, `emit_simd_runtime`, `emit_await_runtime`, `emit_qml_bridge`, `emit_gpu_kernels` |
| `src/module/module.hpp/.cpp` | `ImportRoot`, `ResolvedImport`, `NativeImportKind`, `ModuleResolver`, `ModuleLoader` | `resolve`, `resolve_ijr`, `resolve_cpp`, `resolve_ext`, `resolve_native`, `native_import_kinds`, `find_native_import_kind`, `native_compiler_available`, `native_declarations`, `native_build_command`, `load`, `merge_file`, `merge_program`, `rename_decl` |
| `src/interp/interp.hpp/.cpp` | `Interpreter`, `CoopRun`, `HostAwaitable`, `HostValue`, `FrameInfo`, `FrameValue`, `EvalResult`, `CellKind`, `CellResult`, `AwaitStep`, `ModuleLoaderFn`, `HostSourceFn`; internal `InterpImpl`, `Value`, `ValuePayload`, `VarTable`, `Env`, `Object`, `FuncVal`, `Fiber`, `AwaitState`, `RuntimeErr`, `CoutCapture`, `VK` | the `Interpreter` methods (`run`, `repl`, `startSession`, `execCell`, `runCooperative`, `callInRun`, `callStack`, `frameLocals`, `evalInFrame`, ...) |
| `src/interp/kernel.hpp/.cpp` | `Kernel` | `exec`, `restart`, `serve` |
| `src/embed/ijr_embed.h/.cpp` | `IjrEmbed` (opaque), `StderrCapture` (local) | `ijr_embed_new`, `ijr_embed_runtime_abi`, `ijr_embed_run`, `ijr_embed_last_error`, `ijr_embed_free` |
| `src/qt/qtproject.hpp/.cpp` | `QtProjectOpts` | `write_qt_project`, `build_qt_project` |
| `src/jip/jip.ijr` | - | 37 top-level Ijr++ functions ending in `main` |

### 16.2 Ijr++ side (all `.ijr` / `.rsijr` files)

Every top-level `class`, `data`, `ERROR class` and `func` declaration, sorted by
name, with the file(s) that declare it. Methods (`Public func` inside a class)
are described in their class's file entry above. `main` is omitted: every test
and example declares one. Names appear once per declaring file.


- `A` - tests/e2e/multi_inherit.ijr, tests/sema/no_self.ijr
- `AbiError` - tests/runtime_abi/main.ijr
- `AddToPath` - installer/core.ijr
- `AlignUp` - sdk/memory.ijr
- `AlpnResult` - libraries/web/web_test.ijr
- `AlpnSelect` - libraries/web/web.ijr
- `AlpnSlot` - libraries/web/web.ijr
- `AlpnState` - libraries/web/web.ijr
- `Animal` - tests/brute/brute.ijr, tests/compile_fail/where_unsatisfied.ijr, tests/grammar/generic_where.ijr, tests/interp/generic_where.ijr
- `Ansi256` - notebook/ansi.ijr
- `AnsiColor` - notebook/ansi.ijr
- `AnsiEsc` - notebook/ansi.ijr
- `AnsiFinal` - notebook/ansi.ijr
- `AnsiHex` - notebook/ansi.ijr
- `AnsiHtmlEscape` - notebook/ansi.ijr
- `AnsiSgr` - notebook/ansi.ijr
- `AnsiSpan` - notebook/ansi.ijr
- `AnsiSplit` - notebook/ansi.ijr
- `AnsiStream` - notebook/ansi.ijr
- `AnsiToHtml` - notebook/ansi.ijr
- `ApiEcho` - libraries/web/web_app.ijr
- `ApiHello` - libraries/web/web_app.ijr
- `Apply` - tests/grammar/funcref.ijr
- `Argparse` - libraries/argparse/argparse.ijr
- `ArgparseArg` - libraries/argparse/argparse.ijr
- `ArrTensor64` - sdk/amd_gpu_test.ijr
- `Assets` - libraries/web/web_app.ijr
- `AwaitError` - tests/interp/await.ijr
- `B` - tests/e2e/multi_inherit.ijr
- `Bad` - tests/interp/errors.ijr
- `Base` - tests/interp/classes.ijr
- `Block` - tests/e2e/delete.ijr
- `Boom` - tests/brute/brute.ijr, tests/interp/await_else.ijr
- `Box` - examples/generics.ijr, tests/brute/brute.ijr, tests/compile_fail/where_class_unsatisfied.ijr, tests/e2e/generic.ijr, tests/interp/classes.ijr, tests/interp/refs.ijr
- `Bridge` - torch_ijrsdk/bridge.ijr
- `BridgeDev` - torch_ijrsdk/bridge.ijr
- `BridgeDevElt` - torch_ijrsdk/bridge.ijr
- `BridgeDevMatmul` - torch_ijrsdk/bridge.ijr
- `BridgeDevReduce` - torch_ijrsdk/bridge.ijr
- `BridgeDevSoftmax` - torch_ijrsdk/bridge.ijr
- `BridgeGpuElt` - torch_ijrsdk/bridge.ijr
- `BridgeGpuMap` - torch_ijrsdk/bridge.ijr
- `BridgeGpuMatmul` - torch_ijrsdk/bridge.ijr
- `BridgeGpuReduce` - torch_ijrsdk/bridge.ijr
- `BridgeGpuSoftmax` - torch_ijrsdk/bridge.ijr
- `BridgeIn` - torch_ijrsdk/bridge.ijr
- `BridgeIn64` - torch_ijrsdk/bridge.ijr
- `BridgeOut` - torch_ijrsdk/bridge.ijr
- `BridgeOut64` - torch_ijrsdk/bridge.ijr
- `Btn` - tests/brute/brute.ijr, tests/runtime_abi/main.ijr
- `Bump` - tests/grammar/thread.ijr
- `BytesHex` - libraries/web/web_test.ijr
- `C` - tests/e2e/multi_inherit.ijr
- `CacheLineSize` - sdk/memory.ijr
- `CachePolicy` - sdk/memory.ijr
- `CellsToNotebook` - notebook/ipynb.ijr
- `Check` - sdk/amd_gpu_test.ijr, sdk/amd_userptr_bench.ijr
- `CheckD` - sdk/amd_gpu_test.ijr
- `CheckNear` - sdk/amd_gpu_test.ijr
- `CheckPolicy` - sdk/amd_cachepolicy.ijr
- `CheckRaw64` - sdk/amd_gpu_test.ijr
- `CheckTol` - sdk/amd_gpu_test.ijr
- `CheckUpdate` - installer/core.ijr
- `Chunk` - tests/grammar/01_pointers.ijr
- `Cmd` - libraries/cmd/cmd.ijr
- `CodecsResult` - libraries/codecs/codecs.ijr
- `CompilerPath` - notebook/lib.ijr, teacher/lib.ijr
- `Complex` - libraries/cmath/cmath.ijr
- `ConfigParser` - libraries/configparser/configparser.ijr
- `Connect` - libraries/web/web_test.ijr
- `ContentType` - libraries/web/web_app.ijr
- `Context` - libraries/decimal/decimal.ijr
- `ContextlibCloser` - libraries/contextlib/contextlib.ijr
- `ContextlibContext` - libraries/contextlib/contextlib.ijr
- `ContextlibEntry` - libraries/contextlib/contextlib.ijr
- `ContextlibExitStack` - libraries/contextlib/contextlib.ijr
- `ContinueClient` - libraries/web/web_test.ijr
- `Cookie` - libraries/web/web.ijr
- `CookieOptions` - libraries/web/web.ijr
- `CopyFile` - installer/core.ijr
- `CopyTree` - installer/core.ijr
- `Counter` - tests/brute/brute.ijr, tests/e2e/static_member.ijr, tests/grammar/atomic.ijr, tests/grammar/compound_assign.ijr, tests/interp/classes.ijr, tests/interp/compound_assign.ijr, tests/interp/object_semantics.ijr, tests/interp/refs.ijr, tests/tb/counter.ijr
- `Cpu64Abs` - sdk/sdk.ijr
- `Cpu64Div` - sdk/sdk.ijr
- `Cpu64Dot` - sdk/sdk.ijr
- `Cpu64Exp` - sdk/sdk.ijr
- `Cpu64Log` - sdk/sdk.ijr
- `Cpu64Matmul` - sdk/sdk.ijr
- `Cpu64Max` - sdk/sdk.ijr
- `Cpu64Min` - sdk/sdk.ijr
- `Cpu64Mul` - sdk/sdk.ijr
- `Cpu64Neg` - sdk/sdk.ijr
- `Cpu64Relu` - sdk/sdk.ijr
- `Cpu64Scale` - sdk/sdk.ijr
- `Cpu64Softmax` - sdk/sdk.ijr
- `Cpu64Sqrt` - sdk/sdk.ijr
- `Cpu64Sub` - sdk/sdk.ijr
- `Cpu64Sum` - sdk/sdk.ijr
- `Cpu64Vecadd` - sdk/sdk.ijr
- `CpuDot` - sdk/sdk.ijr
- `CpuMatmul` - sdk/sdk.ijr
- `CpuRelu` - sdk/sdk.ijr
- `CpuScale` - sdk/sdk.ijr
- `CpuSoftmax` - sdk/sdk.ijr
- `CpuSum` - sdk/sdk.ijr
- `CpuVecadd` - sdk/sdk.ijr
- `Crate` - tests/grammar/generic_where.ijr, tests/interp/generic_where.ijr
- `CycleA` - tests/module/cycle_a.ijr
- `CycleB` - tests/module/cycle_b.ijr
- `CythonizePy` - src/jip/jip.ijr
- `Date` - libraries/datetime/datetime.ijr
- `DateTime` - libraries/datetime/datetime.ijr
- `Decimal` - libraries/decimal/decimal.ijr
- `DefaultDest` - src/jip/jip.ijr
- `DefinesMain` - notebook/lib.ijr
- `Demo` - libraries/web/web_app.ijr
- `Derived` - tests/interp/classes.ijr
- `DevInfo` - sdk/amd_probe.ijr
- `Device` - sdk/sdk.ijr
- `Device64` - sdk/sdk.ijr
- `Dict` - libraries/dict/dict.ijr
- `DifflibIntMap` - libraries/difflib/difflib.ijr
- `DifflibLine` - libraries/difflib/difflib.ijr
- `DifflibOp` - libraries/difflib/difflib.ijr
- `DifflibSeqMatcher` - libraries/difflib/difflib.ijr
- `Dog` - tests/brute/brute.ijr, tests/grammar/generic_where.ijr, tests/interp/generic_where.ijr
- `DomElement` - libraries/xml/xml.ijr
- `DomException` - libraries/xml/xml.ijr
- `Dotter` - tests/brute/brute.ijr
- `Doubler` - tests/interp/classes.ijr
- `Drawable` - tests/grammar/generic_where.ijr, tests/interp/generic_where.ijr
- `Dtest` - libraries/doctest/doctest.ijr
- `DtestChecker` - libraries/doctest/doctest.ijr
- `DtestExample` - libraries/doctest/doctest.ijr
- `DtestOpt` - libraries/doctest/doctest.ijr
- `DtestParser` - libraries/doctest/doctest.ijr
- `DtestPiece` - libraries/doctest/doctest.ijr
- `Duck` - tests/brute/brute.ijr
- `EchoListen` - libraries/web/web_test.ijr
- `EchoServe` - libraries/web/web_test.ijr
- `EmitDispatch` - sdk/amd_dispatch.ijr, sdk/amd_gpu.ijr, sdk/amd_vecadd.ijr
- `EmitSetSh` - sdk/amd_dispatch.ijr, sdk/amd_gpu.ijr, sdk/amd_vecadd.ijr
- `EndsWith` - src/jip/jip.ijr
- `Enum` - libraries/enum/enum.ijr
- `EnumSet` - libraries/enum/enum.ijr
- `Environ` - libraries/wsgiref/wsgiref.ijr
- `Error` - src/jip/jip.ijr
- `Exec` - teacher/lib.ijr
- `Exists` - installer/core.ijr, notebook/kernel.ijr, src/jip/jip.ijr, teacher/lib.ijr
- `Fail` - notebook/notebook_test.ijr, sdk/amd_gpu.ijr, tests/e2e/main.ijr
- `Fence` - sdk/memory.ijr
- `Fetch` - src/jip/jip.ijr
- `FieldAlign` - tests/grammar/layout.ijr
- `FifoQueue` - libraries/queue/queue.ijr
- `File` - tests/e2e/raii.ijr
- `FillFloats` - sdk/amd_userptr_bench.ijr
- `Fixed` - tests/brute/brute.ijr
- `Flags` - tests/grammar/layout.ijr
- `Flyer` - tests/brute/brute.ijr
- `Formatter` - libraries/logging/logging.ijr
- `FromSdk` - torch/torch.ijr
- `FtCache` - libraries/functools/functools.ijr
- `FtLru` - libraries/functools/functools.ijr
- `Fuzz` - libraries/web/web_fuzz.ijr
- `FuzzHome` - libraries/web/web_fuzz.ijr
- `G` - tests/e2e/await_suspend.ijr
- `Game` - examples/snake.ijr
- `GemClose` - sdk/amd_gpu.ijr
- `GemCreate` - sdk/amd_dispatch.ijr, sdk/amd_gpu.ijr, sdk/amd_vecadd.ijr
- `GemUserptr` - sdk/amd_gpu.ijr
- `GemVa` - sdk/amd_dispatch.ijr, sdk/amd_gpu.ijr, sdk/amd_vecadd.ijr
- `GetoptResult` - libraries/getopt/getopt.ijr
- `Gettext` - libraries/gettext/gettext.ijr
- `GpuAVa` - sdk/amd_gpu.ijr
- `GpuAbs64T` - sdk/amd_gpu.ijr
- `GpuAbsT` - sdk/amd_gpu.ijr
- `GpuAmax64T` - sdk/amd_gpu.ijr
- `GpuAmaxT` - sdk/amd_gpu.ijr
- `GpuBVa` - sdk/amd_gpu.ijr
- `GpuCeil64T` - sdk/amd_gpu.ijr
- `GpuCeilT` - sdk/amd_gpu.ijr
- `GpuClose` - sdk/amd_gpu.ijr
- `GpuCosT` - sdk/amd_gpu.ijr
- `GpuDiv64T` - sdk/amd_gpu.ijr
- `GpuDivT` - sdk/amd_gpu.ijr
- `GpuDot64T` - sdk/amd_gpu.ijr
- `GpuDotT` - sdk/amd_gpu.ijr
- `GpuEnsure` - sdk/amd_gpu.ijr
- `GpuExp64T` - sdk/amd_gpu.ijr
- `GpuExpT` - sdk/amd_gpu.ijr
- `GpuFloor64T` - sdk/amd_gpu.ijr
- `GpuFloorT` - sdk/amd_gpu.ijr
- `GpuLog64T` - sdk/amd_gpu.ijr
- `GpuLogT` - sdk/amd_gpu.ijr
- `GpuMap` - sdk/amd_gpu.ijr
- `GpuMap64` - sdk/amd_gpu.ijr
- `GpuMap64Args` - sdk/amd_gpu.ijr
- `GpuMapUserptr` - sdk/amd_gpu.ijr
- `GpuMatmul64T` - sdk/amd_gpu.ijr
- `GpuMatmulT` - sdk/amd_gpu.ijr
- `GpuMax64T` - sdk/amd_gpu.ijr
- `GpuMaxT` - sdk/amd_gpu.ijr
- `GpuMean64T` - sdk/amd_gpu.ijr
- `GpuMeanT` - sdk/amd_gpu.ijr
- `GpuMin64T` - sdk/amd_gpu.ijr
- `GpuMinT` - sdk/amd_gpu.ijr
- `GpuMul64T` - sdk/amd_gpu.ijr
- `GpuMulT` - sdk/amd_gpu.ijr
- `GpuNeg64T` - sdk/amd_gpu.ijr
- `GpuNegT` - sdk/amd_gpu.ijr
- `GpuOpen` - sdk/amd_gpu.ijr
- `GpuOutCount` - sdk/amd_gpu.ijr
- `GpuOutMap` - sdk/amd_gpu.ijr
- `GpuOutVa` - sdk/amd_gpu.ijr
- `GpuPowT` - sdk/amd_gpu.ijr
- `GpuRelu64T` - sdk/amd_gpu.ijr
- `GpuReluT` - sdk/amd_gpu.ijr
- `GpuRound64T` - sdk/amd_gpu.ijr
- `GpuRoundT` - sdk/amd_gpu.ijr
- `GpuScale64T` - sdk/amd_gpu.ijr
- `GpuScaleT` - sdk/amd_gpu.ijr
- `GpuShVa` - sdk/amd_gpu.ijr
- `GpuSigmoid64T` - sdk/amd_gpu.ijr
- `GpuSigmoidT` - sdk/amd_gpu.ijr
- `GpuSinT` - sdk/amd_gpu.ijr
- `GpuSoftmax64T` - sdk/amd_gpu.ijr
- `GpuSoftmaxT` - sdk/amd_gpu.ijr
- `GpuSqrt64T` - sdk/amd_gpu.ijr
- `GpuSqrtT` - sdk/amd_gpu.ijr
- `GpuState` - sdk/amd_gpu.ijr
- `GpuSub64T` - sdk/amd_gpu.ijr
- `GpuSubT` - sdk/amd_gpu.ijr
- `GpuSum64T` - sdk/amd_gpu.ijr
- `GpuSumT` - sdk/amd_gpu.ijr
- `GpuTanh64T` - sdk/amd_gpu.ijr
- `GpuTanhT` - sdk/amd_gpu.ijr
- `GpuVecadd64T` - sdk/amd_gpu.ijr
- `GpuVecaddT` - sdk/amd_gpu.ijr
- `GradCheck` - torch/autograd_test.ijr
- `GraphlibTopo` - libraries/graphlib/graphlib.ijr
- `Greeter` - tests/e2e/overload.ijr
- `GuardAdmin` - libraries/web/web_test.ijr
- `H2Client` - libraries/web/web_test.ijr
- `H2ConnectClient` - libraries/web/web_test.ijr
- `H2ExpectClient` - libraries/web/web_test.ijr
- `H2FlowClient` - libraries/web/web_test.ijr
- `H2HeaderListClient` - libraries/web/web_test.ijr
- `H2MaxFrameClient` - libraries/web/web_test.ijr
- `H2NestedPushClient` - libraries/web/web_test.ijr
- `H2PriorityClient` - libraries/web/web_test.ijr
- `H2PushClient` - libraries/web/web_test.ijr
- `H2PushPeerLimitClient` - libraries/web/web_test.ijr
- `H2StateClient` - libraries/web/web_test.ijr
- `H2StreamLimitClient` - libraries/web/web_test.ijr
- `H2TlsClient` - libraries/web/web_test.ijr
- `H2WindowClient` - libraries/web/web_test.ijr
- `HandleA` - libraries/web/web_test.ijr
- `HandleB` - libraries/web/web_test.ijr
- `HandleBig` - libraries/web/web_test.ijr
- `HandleC` - libraries/web/web_test.ijr
- `HandleChunked` - libraries/web/web_test.ijr
- `HandleConnect` - libraries/web/web_test.ijr
- `HandleEcho` - libraries/web/web_test.ijr
- `HandleHome` - libraries/web/web_test.ijr
- `HandleIndex` - libraries/web/web_test.ijr
- `HandlePing` - libraries/web/web_test.ijr
- `HandleStyle` - libraries/web/web_test.ijr
- `HandleTrailer` - libraries/web/web_test.ijr
- `HandleUser` - libraries/web/web_test.ijr
- `Handler` - libraries/logging/logging.ijr
- `Has` - notebook/notebook_test.ijr, teacher/lib.ijr
- `Have` - src/jip/jip.ijr
- `Headers` - libraries/wsgiref/wsgiref.ijr
- `HexBytes` - libraries/web/web_test.ijr
- `HistoryEntry` - notebook/kernel.ijr
- `Holder` - tests/compile_fail/await_field_init.ijr, tests/interp/classes.ijr, tests/interp/object_semantics.ijr
- `Home` - libraries/web/web_app.ijr
- `HpackContext` - libraries/web/web.ijr
- `Http2Conn` - libraries/web/web.ijr
- `Http2Frame` - libraries/web/web.ijr
- `Http2Stream` - libraries/web/web.ijr
- `HttpCookie` - libraries/http/http.ijr
- `HttpGet` - libraries/web/web_test.ijr
- `HttpRequest` - libraries/web/web.ijr
- `HttpResponse` - libraries/web/web.ijr
- `HttpsGet` - libraries/web/web_test.ijr
- `HttpsGetCert` - libraries/web/web_test.ijr
- `HugePages` - sdk/memory.ijr
- `IbDwords` - sdk/amd_cs.ijr
- `IbMap` - sdk/amd_dispatch.ijr, sdk/amd_gpu.ijr, sdk/amd_vecadd.ijr
- `IjrCheck` - installer/core.ijr
- `IjrInstall` - installer/core.ijr
- `IjrRemove` - installer/core.ijr
- `Info` - installer/core.ijr
- `Init` - src/jip/jip.ijr
- `Inner` - tests/interp/classes.ijr, tests/interp/object_semantics.ijr
- `Install` - src/jip/jip.ijr
- `Integral` - libraries/numbers/numbers.ijr
- `InterpreterPath` - notebook/kernel.ijr
- `IpV4Result` - libraries/ipaddress/ipaddress.ijr
- `IpV6Result` - libraries/ipaddress/ipaddress.ijr
- `IpynbCellAttachments` - notebook/ipynb.ijr
- `IpynbCellBlocks` - notebook/ipynb.ijr
- `IpynbCellExec` - notebook/ipynb.ijr
- `IpynbCellKind` - notebook/ipynb.ijr
- `IpynbCellSource` - notebook/ipynb.ijr
- `IpynbFingerprint` - notebook/notebook_test.ijr
- `IpynbMimeText` - notebook/ipynb.ijr
- `IpynbSourceLines` - notebook/ipynb.ijr
- `IpynbSourceText` - notebook/ipynb.ijr
- `IsDir` - src/jip/jip.ijr
- `IsF64Kind` - sdk/amd_gpu.ijr
- `IsF64ReduceKind` - sdk/amd_gpu.ijr
- `IsImageMime` - notebook/ipynb.ijr
- `IsPageAligned` - sdk/amd_gpu.ijr
- `IsWindows` - installer/core.ijr, notebook/kernel.ijr, src/jip/jip.ijr, teacher/lib.ijr
- `ItGroup` - libraries/itertools/itertools.ijr
- `Join` - installer/core.ijr
- `JsonEscape` - libraries/web/web_app.ijr
- `JsonParser` - libraries/json/json.ijr
- `JsonResult` - libraries/json/json.ijr
- `JsonRichMime` - notebook/ipynb.ijr
- `JsonValue` - libraries/json/json.ijr
- `Kennel` - tests/grammar/generic_where.ijr, tests/interp/generic_where.ijr
- `Kernel` - notebook/kernel.ijr
- `KernelFields` - notebook/kernel.ijr
- `Keyword` - libraries/keyword/keyword.ijr
- `KnownTextMime` - notebook/ipynb.ijr
- `L` - teacher/lib.ijr, tests/e2e/await_suspend.ijr
- `LdsRsrc2` - sdk/amd_gpu.ijr
- `LibsRemote` - src/jip/jip.ijr
- `LifoQueue` - libraries/queue/queue.ijr
- `ListPkgs` - src/jip/jip.ijr
- `Load` - libraries/web/web_load.ijr
- `LoadClient` - libraries/web/web_load.ijr
- `LoadConnect` - libraries/web/web_load.ijr
- `LoadDb` - src/jip/jip.ijr
- `LoadH2Tls` - libraries/web/web_load.ijr
- `LoadHandler` - libraries/web/web_load.ijr
- `LoadMakeCert` - libraries/web/web_load.ijr
- `LoadNowMs` - libraries/web/web_load.ijr
- `LoadReadResponse` - libraries/web/web_load.ijr
- `LoadRegistry` - src/jip/jip.ijr
- `LoadSslClose` - libraries/web/web_load.ijr
- `LoadSslConnect` - libraries/web/web_load.ijr
- `LoadWsEcho` - libraries/web/web_load.ijr
- `LoadWsTls` - libraries/web/web_load.ijr
- `LocaleConv` - libraries/locale/locale.ijr
- `LocaleGroupResult` - libraries/locale/locale.ijr
- `Lock` - sdk/memory.ijr
- `Log` - installer/core.ijr
- `LogRecord` - libraries/logging/logging.ijr
- `LogRequest` - libraries/web/web_app.ijr
- `Logger` - libraries/logging/logging.ijr
- `Logging` - libraries/logging/logging.ijr
- `MakeCert` - libraries/web/web_test.ijr
- `MakeClientCerts` - libraries/web/web_test.ijr
- `MakeDirs` - installer/core.ijr, src/jip/jip.ijr
- `MakeImageBlock` - notebook/ipynb.ijr
- `MakeSrc` - installer/core.ijr
- `Math` - tests/e2e/vecmath.ijr, tests/module/stdlib/Math.ijr
- `MemInfo` - sdk/amd_probe.ijr
- `MemSpace` - sdk/memory.ijr
- `MimeGuess` - libraries/mimetypes/mimetypes.ijr
- `MimePayloadText` - notebook/ipynb.ijr
- `MimeTypes` - libraries/mimetypes/mimetypes.ijr
- `MultipartPart` - libraries/web/web.ijr
- `NbAttachment` - notebook/ipynb.ijr
- `NbBlock` - notebook/ipynb.ijr
- `NbCell` - notebook/ipynb.ijr
- `Near` - sdk/amd_gpu_test.ijr, sdk/amd_matmul_bench.ijr
- `Need` - src/jip/jip.ijr
- `Nested` - tests/grammar/member_order.ijr
- `Net` - sdk/ai_1k.ijr
- `Netrc` - libraries/netrc/netrc.ijr
- `NetrcEntry` - libraries/netrc/netrc.ijr
- `NetrcLexer` - libraries/netrc/netrc.ijr
- `NoGpu` - sdk/sdk.ijr
- `Node` - tests/interp/object_semantics.ijr
- `NotFound` - tests/grammar/02_errors.ijr
- `NowMs` - libraries/web/web_test.ijr
- `NowNs` - sdk/amd_matmul_bench.ijr, sdk/amd_userptr_bench.ijr
- `NullDev` - installer/core.ijr, notebook/kernel.ijr, src/jip/jip.ijr, teacher/lib.ijr
- `Num` - tests/brute/brute.ijr, tests/interp/operators.ijr
- `Number` - libraries/numbers/numbers.ijr
- `NumberComplex` - libraries/numbers/numbers.ijr
- `Numbers` - libraries/numbers/numbers.ijr
- `OptAction` - libraries/optparse/optparse.ijr
- `OptType` - libraries/optparse/optparse.ijr
- `Option` - libraries/optparse/optparse.ijr
- `OptionParser` - libraries/optparse/optparse.ijr
- `OptionValues` - libraries/optparse/optparse.ijr
- `Opts` - src/jip/jip.ijr
- `Outer` - tests/interp/object_semantics.ijr
- `P` - tests/grammar/compound_assign.ijr, tests/interp/compound_assign.ijr, tests/interp/ptr_arith.ijr
- `PageAlloc` - sdk/memory.ijr
- `PageFree` - sdk/memory.ijr
- `PageSize` - sdk/memory.ijr
- `ParseNotebookCells` - notebook/ipynb.ijr
- `ParseResult` - libraries/optparse/optparse.ijr
- `ParseSpec` - src/jip/jip.ijr
- `Path` - libraries/pathlib/pathlib.ijr
- `Pick` - installer/app.ijr
- `PickleDis` - libraries/pickletools/pickletools.ijr
- `PickleOp` - libraries/pickletools/pickletools.ijr
- `PickleParser` - libraries/pickle/pickle.ijr
- `PickleResult` - libraries/pickle/pickle.ijr
- `PickleValue` - libraries/pickle/pickle.ijr
- `Pkg` - src/jip/jip.ijr
- `Pkt3` - sdk/amd_dispatch.ijr, sdk/amd_gpu.ijr, sdk/amd_vecadd.ijr
- `Plain` - tests/interp/classes.ijr
- `PlistParser` - libraries/plistlib/plistlib.ijr
- `PlistResult` - libraries/plistlib/plistlib.ijr
- `PlistTag` - libraries/plistlib/plistlib.ijr
- `PlistValue` - libraries/plistlib/plistlib.ijr
- `Point` - libraries/copy/copy_test.ijr, tests/grammar/fields.ijr, tests/grammar/typename.ijr, tests/runtime_abi/main.ijr
- `PosixPath` - libraries/posixpath/posixpath.ijr
- `PosixPathPair` - libraries/posixpath/posixpath.ijr
- `PosixPathSplitRoot` - libraries/posixpath/posixpath.ijr
- `Prefetch` - sdk/memory.ijr
- `PrettyPrinter` - libraries/pprint/pprint.ijr
- `PrintHelp` - libraries/web/web_app.ijr
- `PriorityQueue` - libraries/queue/queue.ijr
- `Pstats` - libraries/pstats/pstats.ijr
- `PstatsCall` - libraries/pstats/pstats.ijr
- `PstatsEntry` - libraries/pstats/pstats.ijr
- `PstatsFuncKey` - libraries/pstats/pstats.ijr
- `Pt` - tests/brute/brute.ijr
- `PunyDecoded` - libraries/codecs/codecs.ijr
- `PunySegregated` - libraries/codecs/codecs.ijr
- `PushImageBlock` - notebook/ipynb.ijr
- `PushRichBlock` - notebook/ipynb.ijr
- `PushTextBlock` - notebook/ipynb.ijr
- `Q` - installer/core.ijr, notebook/kernel.ijr, src/jip/jip.ijr, teacher/lib.ijr
- `Queue` - libraries/collections/collections.ijr
- `Rational` - libraries/numbers/numbers.ijr
- `Re` - libraries/re/re.ijr
- `ReInst` - libraries/re/re.ijr
- `ReMatch` - libraries/re/re.ijr
- `ReNode` - libraries/re/re.ijr
- `ReOp` - libraries/re/re.ijr
- `ReParser` - libraries/re/re.ijr
- `ReState` - libraries/re/re.ijr
- `ReVm` - libraries/re/re.ijr
- `ReadAll` - libraries/web/web_test.ijr, notebook/kernel.ijr, src/jip/jip.ijr, teacher/lib.ijr
- `ReadFile` - libraries/web/web_app.ijr, libraries/web/web_test.ijr
- `ReadLine` - installer/core.ijr, notebook/lib.ijr
- `ReadLock` - src/jip/jip.ijr
- `ReadN` - libraries/web/web_test.ijr
- `ReadProgress` - installer/app.ijr
- `ReadResponse` - libraries/web/web_test.ijr
- `ReadSource` - src/jip/jip.ijr
- `Real` - libraries/numbers/numbers.ijr
- `RefInts` - tests/interp/operator_index_write.ijr
- `Regex` - libraries/re/re.ijr
- `RemovePkg` - src/jip/jip.ijr
- `Repeat` - libraries/web/web_test.ijr
- `Repr` - libraries/reprlib/reprlib.ijr
- `Res` - tests/brute/brute.ijr
- `ResetLog` - installer/core.ijr
- `Rng` - libraries/random/random.ijr
- `Rock` - tests/compile_fail/where_class_unsatisfied.ijr, tests/compile_fail/where_unsatisfied.ijr
- `RoundTrip` - sdk/amd_memspace.ijr
- `Route` - libraries/web/web.ijr
- `Router` - libraries/web/web.ijr
- `Run` - installer/core.ijr, src/jip/jip.ijr
- `RunInstall` - installer/app.ijr
- `RunTo` - notebook/lib.ijr, teacher/lib.ijr
- `RunWithProgress` - installer/app.ijr
- `S` - tests/grammar/arrow_member.ijr
- `SchedEvent` - libraries/sched/sched.ijr
- `Scheduler` - libraries/sched/sched.ijr
- `SdkError` - sdk/sdk.ijr
- `SdkRecommendation` - teacher/lib.ijr
- `Search` - src/jip/jip.ijr
- `Sep` - installer/core.ijr
- `ServeStatic` - libraries/web/web_app.ijr
- `Server` - libraries/web/web.ijr
- `Session` - libraries/web/web.ijr
- `Shape` - tests/compile_fail/where_class_unsatisfied.ijr, tests/grammar/member_order.ijr, tests/interp/slicing.ijr
- `Shared` - tests/grammar/thread.ijr
- `Show` - sdk/gpu_regs.ijr
- `ShutilArchiveFormat` - libraries/shutil/shutil.ijr
- `ShutilFormats` - libraries/shutil/shutil.ijr
- `ShutilResult` - libraries/shutil/shutil.ijr
- `ShutilUnpackFormat` - libraries/shutil/shutil.ijr
- `Simd64Abs` - sdk/sdk.ijr
- `Simd64Binary` - sdk/sdk.ijr
- `Simd64Div` - sdk/sdk.ijr
- `Simd64Dot` - sdk/sdk.ijr
- `Simd64Exp` - sdk/sdk.ijr
- `Simd64Log` - sdk/sdk.ijr
- `Simd64Matmul` - sdk/sdk.ijr
- `Simd64Max` - sdk/sdk.ijr
- `Simd64Min` - sdk/sdk.ijr
- `Simd64Mul` - sdk/sdk.ijr
- `Simd64Neg` - sdk/sdk.ijr
- `Simd64Relu` - sdk/sdk.ijr
- `Simd64Scale` - sdk/sdk.ijr
- `Simd64Softmax` - sdk/sdk.ijr
- `Simd64Sqrt` - sdk/sdk.ijr
- `Simd64Sub` - sdk/sdk.ijr
- `Simd64Sum` - sdk/sdk.ijr
- `Simd64Unary` - sdk/sdk.ijr
- `Simd64Vecadd` - sdk/sdk.ijr
- `SimdDot` - sdk/sdk.ijr
- `SimdMatmul` - sdk/sdk.ijr
- `SimdRelu` - sdk/sdk.ijr
- `SimdScale` - sdk/sdk.ijr
- `SimdSum` - sdk/sdk.ijr
- `SimdVecadd` - sdk/sdk.ijr
- `SimpleCookie` - libraries/http/http.ijr
- `SimpleNamespace` - libraries/types/types.ijr
- `Sized` - tests/interp/classes.ijr
- `Spec` - src/jip/jip.ijr
- `SplitSpace` - notebook/ipynb.ijr
- `SplitWords` - src/jip/jip.ijr
- `Sqrt64` - sdk/amd_gpu_test.ijr
- `Square` - tests/interp/slicing.ijr
- `Sre` - libraries/sre/sre.ijr
- `SreError` - libraries/sre/sre.ijr
- `SreNode` - libraries/sre/sre.ijr
- `SreParser` - libraries/sre/sre.ijr
- `SrePattern` - libraries/sre/sre.ijr
- `Stack` - libraries/collections/collections.ijr
- `StartsWith` - src/jip/jip.ijr
- `StaticFile` - libraries/web/web_app.ijr
- `StatusText` - installer/app.ijr
- `Step` - installer/core.ijr
- `Store` - tests/grammar/section.ijr
- `StringConst` - libraries/string/string.ijr
- `StripAnsi` - notebook/ansi.ijr
- `Style` - installer/app.ijr
- `Swimmer` - tests/brute/brute.ijr
- `TAbsVal` - torch/autograd_test.ijr
- `TAdam` - torch/optim.ijr
- `TAddEl` - torch/torch.ijr
- `TCrossEntropy` - torch/nn.ijr
- `TDivEl` - torch/torch.ijr
- `TDot` - torch/torch.ijr
- `TFillOf` - torch/torch.ijr
- `TFromData` - torch/torch.ijr
- `TFull` - torch/torch.ijr
- `TGadd` - torch/torch.ijr
- `TGrad` - torch/torch.ijr
- `TGraph` - torch/torch.ijr
- `TLeaf` - torch/torch.ijr
- `TLinear` - torch/nn.ijr
- `TLog` - torch/torch.ijr
- `TMLP` - torch/nn.ijr
- `TMatmul` - torch/torch.ijr
- `TMm` - torch/torch.ijr
- `TMse` - torch/nn.ijr
- `TMulEl` - torch/torch.ijr
- `TNegEl` - torch/torch.ijr
- `TNode` - torch/torch.ijr
- `TOnes` - torch/torch.ijr
- `TPow` - torch/optim.ijr
- `TProp` - torch/torch.ijr
- `TRand` - torch/torch.ijr
- `TRelu` - torch/torch.ijr
- `TReset` - torch/torch.ijr
- `TSgd` - torch/optim.ijr
- `TSoftmax` - torch/torch.ijr
- `TSqrt` - torch/optim.ijr
- `TSubEl` - torch/torch.ijr
- `TSum` - torch/torch.ijr
- `TTensor` - torch/torch.ijr
- `TTrans` - torch/torch.ijr
- `TZeros` - torch/torch.ijr
- `TabnannyNag` - libraries/tabnanny/tabnanny.ijr
- `TabnannyToken` - libraries/tabnanny/tabnanny.ijr
- `TabnannyWhitespace` - libraries/tabnanny/tabnanny.ijr
- `TabnannyWitness` - libraries/tabnanny/tabnanny.ijr
- `TarEntry` - libraries/tarfile/tarfile.ijr
- `TarInfo` - libraries/tarfile/tarfile.ijr
- `Temp` - tests/interp/classes.ijr
- `TempDir` - notebook/kernel.ijr, teacher/lib.ijr
- `TempFile` - src/jip/jip.ijr
- `Template` - libraries/string/string.ijr
- `TemplateContext` - libraries/web/web.ijr
- `TemplatelibConvertResult` - libraries/templatelib/templatelib.ijr
- `TemplatelibInterpolation` - libraries/templatelib/templatelib.ijr
- `TemplatelibPart` - libraries/templatelib/templatelib.ijr
- `TemplatelibTemplate` - libraries/templatelib/templatelib.ijr
- `Tensor` - sdk/sdk.ijr
- `Tensor64` - sdk/sdk.ijr
- `TestCase` - libraries/unittest/unittest.ijr
- `TestModule` - tests/module/imports.ijr
- `Time` - libraries/datetime/datetime.ijr
- `Timedelta` - libraries/datetime/datetime.ijr
- `Timezone` - libraries/datetime/datetime.ijr
- `ToArr` - sdk/amd_gpu_test.ijr
- `ToArr64` - sdk/amd_gpu_test.ijr
- `ToSdk` - torch/torch.ijr
- `TokenInfo` - libraries/tokenize/tokenize.ijr
- `Tokenizer` - libraries/tokenize/tokenize.ijr
- `TomlDoc` - libraries/tomllib/tomllib.ijr
- `TomlEntry` - libraries/tomllib/tomllib.ijr
- `TomlParser` - libraries/tomllib/tomllib.ijr
- `TopoVisit` - torch/torch.ijr
- `TorchError` - torch/torch.ijr
- `TraceFrame` - libraries/traceback/traceback.ijr
- `TraceSummary` - libraries/traceback/traceback.ijr
- `TrainXor` - torch/nn_test.ijr
- `TrimSpace` - notebook/ipynb.ijr
- `TypeRef` - libraries/typing/typing.ijr
- `UHolder` - tests/brute/brute.ijr
- `UUID` - libraries/uuid/uuid.ijr
- `Unlock` - sdk/memory.ijr
- `UrlName` - src/jip/jip.ijr
- `UrlParts` - libraries/urllib/urllib.ijr
- `Usage` - src/jip/jip.ijr
- `UserptrMap` - sdk/amd_gpu.ijr
- `UserptrUnmap` - sdk/amd_gpu.ijr
- `Vec` - tests/grammar/operator_overload.ijr
- `Vec3` - tests/e2e/const.ijr, tests/e2e/operator.ijr
- `VersionDir` - installer/core.ijr
- `WSGIRequest` - libraries/wsgiref/wsgiref.ijr
- `WSGIResponse` - libraries/wsgiref/wsgiref.ijr
- `WSGIServer` - libraries/wsgiref/wsgiref.ijr
- `WarningMessage` - libraries/warnings/warnings.ijr
- `Warnings` - libraries/warnings/warnings.ijr
- `Wave` - libraries/wave/wave.ijr
- `WebSocket` - libraries/web/web.ijr
- `WebSocketFrame` - libraries/web/web.ijr
- `WriteAll` - notebook/kernel.ijr, src/jip/jip.ijr, teacher/lib.ijr
- `WriteEnv` - installer/core.ijr
- `WriteFile` - libraries/web/web_test.ijr
- `WriteLock` - src/jip/jip.ijr
- `WriteVer` - installer/core.ijr
- `WsEcho` - libraries/web/web_app.ijr, libraries/web/web_test.ijr
- `WsRoute` - libraries/web/web.ijr
- `XmlNamespaces` - libraries/xml/xml.ijr
- `XmlNode` - libraries/xml/xml.ijr
- `XmlStep` - libraries/xml/xml.ijr
- `XmlTree` - libraries/xml/xml.ijr
- `Zero` - sdk/memory.ijr
- `ZipEntry` - libraries/zipfile/zipfile.ijr
- `ZipInfo` - libraries/zipfile/zipfile.ijr
- `_byte` - libraries/base64/base64.ijr
- `_clamp01` - libraries/colorsys/colorsys.ijr
- `_decode` - libraries/base64/base64.ijr
- `_encode` - libraries/base64/base64.ijr
- `_gcd` - libraries/fractions/fractions.ijr
- `_index` - libraries/base64/base64.ijr
- `_it_comb` - libraries/itertools/itertools.ijr
- `_it_comb_rep` - libraries/itertools/itertools.ijr
- `_it_perm` - libraries/itertools/itertools.ijr
- `_match` - libraries/fnmatch/fnmatch.ijr
- `_sift_down` - libraries/heapq/heapq.ijr
- `_sift_up` - libraries/heapq/heapq.ijr
- `_split_lines` - libraries/textwrap/textwrap.ijr
- `_v` - libraries/colorsys/colorsys.ijr
- `a` - tests/e2e/await_suspend.ijr
- `abs` - tests/grammar/kernel.ijr
- `abs64` - tests/grammar/kernel.ijr
- `absf` - libraries/math/math.ijr
- `absi` - libraries/math/math.ijr
- `add` - libraries/functools/functools_test.ijr, tests/module/mathlib.ijr
- `alphabet` - libraries/base64/base64.ijr
- `ann_features` - tests/brute/brute.ijr
- `argparse_append` - libraries/argparse/argparse.ijr
- `argparse_choice` - libraries/argparse/argparse.ijr
- `argparse_count` - libraries/argparse/argparse.ijr
- `argparse_dest` - libraries/argparse/argparse.ijr
- `argparse_flag` - libraries/argparse/argparse.ijr
- `argparse_has_choice` - libraries/argparse/argparse.ijr
- `argparse_int` - libraries/argparse/argparse.ijr
- `argparse_positional` - libraries/argparse/argparse.ijr
- `argparse_store` - libraries/argparse/argparse.ijr
- `arms` - tests/interp/else_value.ijr
- `b` - tests/e2e/await_suspend.ijr
- `b64decode` - libraries/base64/base64.ijr
- `b64encode` - libraries/base64/base64.ijr
- `base` - tests/interp/await_chain.ijr
- `big_features` - tests/brute/brute.ijr
- `binascii_a2b_base64` - libraries/binascii/binascii.ijr
- `binascii_b2a_base64` - libraries/binascii/binascii.ijr
- `binascii_b64char` - libraries/binascii/binascii.ijr
- `binascii_b64val` - libraries/binascii/binascii.ijr
- `binascii_crc32` - libraries/binascii/binascii.ijr
- `binascii_crc_hqx` - libraries/binascii/binascii.ijr
- `binascii_hex` - libraries/binascii/binascii.ijr
- `binascii_hexlify` - libraries/binascii/binascii.ijr
- `binascii_hexval` - libraries/binascii/binascii.ijr
- `binascii_is_hex` - libraries/binascii/binascii.ijr
- `binascii_unhexlify` - libraries/binascii/binascii.ijr
- `bisect_left` - libraries/bisect/bisect.ijr
- `bisect_right` - libraries/bisect/bisect.ijr
- `bump` - tests/grammar/compound_assign.ijr, tests/grammar/generic_where.ijr, tests/interp/compound_assign.ijr, tests/interp/generic_where.ijr, tests/interp/refs.ijr
- `by_len` - libraries/functools/functools_test.ijr
- `byte_at` - tests/grammar/c_types.ijr
- `calendar_center` - libraries/calendar/calendar.ijr
- `calendar_formatday` - libraries/calendar/calendar.ijr
- `calendar_formatmonth` - libraries/calendar/calendar.ijr
- `calendar_formatweek` - libraries/calendar/calendar.ijr
- `calendar_formatweekheader` - libraries/calendar/calendar.ijr
- `calendar_monthcalendar` - libraries/calendar/calendar.ijr
- `calendar_pad_left` - libraries/calendar/calendar.ijr
- `calendar_prmonth` - libraries/calendar/calendar.ijr
- `calendar_repeat` - libraries/calendar/calendar.ijr
- `calendar_rstrip` - libraries/calendar/calendar.ijr
- `capwords` - libraries/string/string.ijr
- `ceil` - tests/grammar/kernel.ijr
- `ceil64` - tests/grammar/kernel.ijr
- `center` - libraries/textwrap/textwrap.ijr
- `cfg_indent` - libraries/configparser/configparser.ijr
- `cfg_strip` - libraries/configparser/configparser.ijr
- `ch` - libraries/hmac/hmac_test.ijr, libraries/json/json_test.ijr, libraries/plistlib/plistlib_test.ijr, libraries/quopri/quopri_test.ijr
- `choice` - libraries/random/random.ijr
- `clampi` - libraries/math/math.ijr
- `classify` - tests/brute/brute.ijr
- `cmath_abs` - libraries/cmath/cmath.ijr
- `cmath_cos` - libraries/cmath/cmath.ijr
- `cmath_cosh` - libraries/cmath/cmath.ijr
- `cmath_exp` - libraries/cmath/cmath.ijr
- `cmath_fmt` - libraries/cmath/cmath.ijr
- `cmath_is_finite` - libraries/cmath/cmath.ijr
- `cmath_isinf` - libraries/cmath/cmath.ijr
- `cmath_isnan` - libraries/cmath/cmath.ijr
- `cmath_log` - libraries/cmath/cmath.ijr
- `cmath_log10` - libraries/cmath/cmath.ijr
- `cmath_phase` - libraries/cmath/cmath.ijr
- `cmath_polar` - libraries/cmath/cmath.ijr
- `cmath_rect` - libraries/cmath/cmath.ijr
- `cmath_sin` - libraries/cmath/cmath.ijr
- `cmath_sinh` - libraries/cmath/cmath.ijr
- `cmath_sqrt` - libraries/cmath/cmath.ijr
- `cmath_tan` - libraries/cmath/cmath.ijr
- `cmd_split` - libraries/cmd/cmd.ijr
- `cmd_strip` - libraries/cmd/cmd.ijr
- `cmp_len` - libraries/functools/functools_test.ijr
- `codecs_BOM_UTF16_BE` - libraries/codecs/codecs.ijr
- `codecs_BOM_UTF16_LE` - libraries/codecs/codecs.ijr
- `codecs_BOM_UTF32_BE` - libraries/codecs/codecs.ijr
- `codecs_BOM_UTF32_LE` - libraries/codecs/codecs.ijr
- `codecs_BOM_UTF8` - libraries/codecs/codecs.ijr
- `codecs_alias` - libraries/codecs/codecs.ijr
- `codecs_bytes` - libraries/codecs/codecs.ijr
- `codecs_codepoints_utf8` - libraries/codecs/codecs.ijr
- `codecs_decode` - libraries/codecs/codecs.ijr
- `codecs_detect_bom` - libraries/codecs/codecs.ijr
- `codecs_encode` - libraries/codecs/codecs.ijr
- `codecs_err` - libraries/codecs/codecs.ijr
- `codecs_hex_decode` - libraries/codecs/codecs.ijr
- `codecs_hex_encode` - libraries/codecs/codecs.ijr
- `codecs_hexval` - libraries/codecs/codecs.ijr
- `codecs_is_known` - libraries/codecs/codecs.ijr
- `codecs_isalnum` - libraries/codecs/codecs.ijr
- `codecs_isascii` - libraries/codecs/codecs.ijr
- `codecs_lookup` - libraries/codecs/codecs.ijr
- `codecs_lower` - libraries/codecs/codecs.ijr
- `codecs_normalize_encoding` - libraries/codecs/codecs.ijr
- `codecs_ok` - libraries/codecs/codecs.ijr
- `codecs_punycode_decode` - libraries/codecs/codecs.ijr
- `codecs_punycode_encode` - libraries/codecs/codecs.ijr
- `codecs_rot13` - libraries/codecs/codecs.ijr
- `codecs_starts` - libraries/codecs/codecs.ijr
- `codecs_utf8_codepoints` - libraries/codecs/codecs.ijr
- `codecs_utf8_seqlen` - libraries/codecs/codecs.ijr
- `codecs_utf8_valid` - libraries/codecs/codecs.ijr
- `collatz` - tests/brute/brute.ijr
- `complex_make` - libraries/cmath/cmath.ijr
- `contains` - libraries/collections/collections.ijr
- `contextlib_nullcontext` - libraries/contextlib/contextlib.ijr
- `contexts` - tests/interp/await_chain.ijr
- `conv_features` - tests/brute/brute.ijr
- `copy_array_float` - libraries/copy/copy.ijr
- `copy_array_int` - libraries/copy/copy.ijr
- `copy_array_str` - libraries/copy/copy.ijr
- `copy_deep` - libraries/copy/copy.ijr
- `copy_nested_int` - libraries/copy/copy.ijr
- `copy_shallow` - libraries/copy/copy.ijr
- `cos` - tests/grammar/kernel.ijr
- `count_char` - libraries/str/str.ijr
- `csv_contains` - libraries/csv/csv.ijr
- `csv_join` - libraries/csv/csv.ijr
- `csv_parse` - libraries/csv/csv.ijr
- `csv_quote` - libraries/csv/csv.ijr
- `ctx_id` - libraries/gettext/gettext_test.ijr
- `datetime_byte` - libraries/datetime/datetime.ijr
- `datetime_civil_from_days` - libraries/datetime/datetime.ijr
- `datetime_days_from_civil` - libraries/datetime/datetime.ijr
- `datetime_days_in_month` - libraries/datetime/datetime.ijr
- `datetime_days_in_year` - libraries/datetime/datetime.ijr
- `datetime_epoch` - libraries/datetime/datetime.ijr
- `datetime_from_timestamp` - libraries/datetime/datetime.ijr
- `datetime_from_timestamp_tz` - libraries/datetime/datetime.ijr
- `datetime_int` - libraries/datetime/datetime.ijr
- `datetime_is_leap` - libraries/datetime/datetime.ijr
- `datetime_is_space` - libraries/datetime/datetime.ijr
- `datetime_make` - libraries/datetime/datetime.ijr
- `datetime_match_name` - libraries/datetime/datetime.ijr
- `datetime_max` - libraries/datetime/datetime.ijr
- `datetime_min` - libraries/datetime/datetime.ijr
- `datetime_month_abbr` - libraries/datetime/datetime.ijr
- `datetime_month_names` - libraries/datetime/datetime.ijr
- `datetime_now` - libraries/datetime/datetime.ijr
- `datetime_now_tz` - libraries/datetime/datetime.ijr
- `datetime_parse_tz` - libraries/datetime/datetime.ijr
- `datetime_read_int` - libraries/datetime/datetime.ijr
- `datetime_scan` - libraries/datetime/datetime.ijr
- `datetime_time` - libraries/datetime/datetime.ijr
- `datetime_today` - libraries/datetime/datetime.ijr
- `datetime_two` - libraries/datetime/datetime.ijr
- `datetime_utcnow` - libraries/datetime/datetime.ijr
- `datetime_weekday_abbr` - libraries/datetime/datetime.ijr
- `datetime_weekday_names` - libraries/datetime/datetime.ijr
- `day_abbr` - libraries/calendar/calendar.ijr
- `day_name` - libraries/calendar/calendar.ijr
- `dbl` - libraries/functools/functools_test.ijr
- `decimal_abs` - libraries/decimal/decimal.ijr
- `decimal_atanh` - libraries/decimal/decimal.ijr
- `decimal_digit_count` - libraries/decimal/decimal.ijr
- `decimal_exp` - libraries/decimal/decimal.ijr
- `decimal_int` - libraries/decimal/decimal.ijr
- `decimal_is_digit` - libraries/decimal/decimal.ijr
- `decimal_ln` - libraries/decimal/decimal.ijr
- `decimal_ln_m` - libraries/decimal/decimal.ijr
- `decimal_log10` - libraries/decimal/decimal.ijr
- `decimal_parse` - libraries/decimal/decimal.ijr
- `decimal_reduce10` - libraries/decimal/decimal.ijr
- `decimal_round_ceiling` - libraries/decimal/decimal.ijr
- `decimal_round_default` - libraries/decimal/decimal.ijr
- `decimal_round_down` - libraries/decimal/decimal.ijr
- `decimal_round_floor` - libraries/decimal/decimal.ijr
- `decimal_round_half_down` - libraries/decimal/decimal.ijr
- `decimal_round_half_even` - libraries/decimal/decimal.ijr
- `decimal_round_half_up` - libraries/decimal/decimal.ijr
- `decimal_round_name` - libraries/decimal/decimal.ijr
- `decimal_round_up` - libraries/decimal/decimal.ijr
- `decimal_sqrt` - libraries/decimal/decimal.ijr
- `decimal_sum` - libraries/decimal/decimal.ijr
- `decimal_ten_pow` - libraries/decimal/decimal.ijr
- `decimal_work` - libraries/decimal/decimal.ijr
- `decimal_zero` - libraries/decimal/decimal.ijr
- `decl_features` - tests/brute/brute.ijr
- `dedent` - libraries/textwrap/textwrap.ijr
- `describe` - tests/compile_fail/where_unsatisfied.ijr, tests/grammar/generic_where.ijr, tests/interp/generic_where.ijr, tests/interp/slicing.ijr
- `dict_from` - libraries/dict/dict.ijr
- `difflib_context_diff` - libraries/difflib/difflib.ijr
- `difflib_flatten` - libraries/difflib/difflib.ijr
- `difflib_format_range_context` - libraries/difflib/difflib.ijr
- `difflib_get_close_matches` - libraries/difflib/difflib.ijr
- `difflib_get_grouped_opcodes` - libraries/difflib/difflib.ijr
- `difflib_joinlines` - libraries/difflib/difflib.ijr
- `difflib_ndiff` - libraries/difflib/difflib.ijr
- `difflib_restore` - libraries/difflib/difflib.ijr
- `difflib_splitlines` - libraries/difflib/difflib.ijr
- `difflib_unified_diff` - libraries/difflib/difflib.ijr
- `divmod` - tests/brute/brute.ijr
- `dtest_apply_blankline` - libraries/doctest/doctest.ijr
- `dtest_comment_line` - libraries/doctest/doctest.ijr
- `dtest_ellipsis_match` - libraries/doctest/doctest.ijr
- `dtest_ends_with` - libraries/doctest/doctest.ijr
- `dtest_expandtabs` - libraries/doctest/doctest.ijr
- `dtest_find_range` - libraries/doctest/doctest.ijr
- `dtest_flag_by_name` - libraries/doctest/doctest.ijr
- `dtest_flag_name` - libraries/doctest/doctest.ijr
- `dtest_hex` - libraries/doctest/doctest.ijr
- `dtest_is_blank` - libraries/doctest/doctest.ijr
- `dtest_is_blank_or_comment` - libraries/doctest/doctest.ijr
- `dtest_join_range` - libraries/doctest/doctest.ijr
- `dtest_join_ws` - libraries/doctest/doctest.ijr
- `dtest_leading_spaces` - libraries/doctest/doctest.ijr
- `dtest_make_example` - libraries/doctest/doctest.ijr
- `dtest_min_indent` - libraries/doctest/doctest.ijr
- `dtest_repeat` - libraries/doctest/doctest.ijr
- `dtest_script_from_examples` - libraries/doctest/doctest.ijr
- `dtest_split_lines` - libraries/doctest/doctest.ijr
- `dtest_split_str` - libraries/doctest/doctest.ijr
- `dtest_split_ws` - libraries/doctest/doctest.ijr
- `dtest_starts_with` - libraries/doctest/doctest.ijr
- `dtest_strip_blank_spaces` - libraries/doctest/doctest.ijr
- `dtest_strip_exception_details` - libraries/doctest/doctest.ijr
- `dtest_strip_indent` - libraries/doctest/doctest.ijr
- `dtest_to_ascii` - libraries/doctest/doctest.ijr
- `dtest_trim_right` - libraries/doctest/doctest.ijr
- `dyn_features` - tests/brute/brute.ijr
- `early` - tests/interp/else_value.ijr
- `elseif_features` - tests/brute/brute.ijr
- `email_addresses` - libraries/email/email.ijr
- `email_formataddr` - libraries/email/email.ijr
- `email_getaddresses` - libraries/email/email.ijr
- `email_header_items` - libraries/email/email.ijr
- `email_header_value` - libraries/email/email.ijr
- `email_lower` - libraries/email/email.ijr
- `email_parse_header` - libraries/email/email.ijr
- `email_parseaddr` - libraries/email/email.ijr
- `email_quote` - libraries/email/email.ijr
- `email_split_lines` - libraries/email/email.ijr
- `email_split_list` - libraries/email/email.ijr
- `email_strip` - libraries/email/email.ijr
- `email_unfold` - libraries/email/email.ijr
- `email_unquote` - libraries/email/email.ijr
- `empty_list` - tests/grammar/arrow_member.ijr
- `ends_with` - libraries/str/str.ijr
- `errno_describe` - libraries/errno/errno.ijr
- `errno_e2big` - libraries/errno/errno.ijr
- `errno_eacces` - libraries/errno/errno.ijr
- `errno_eaddrinuse` - libraries/errno/errno.ijr
- `errno_eaddrnotavail` - libraries/errno/errno.ijr
- `errno_eagain` - libraries/errno/errno.ijr
- `errno_ebadf` - libraries/errno/errno.ijr
- `errno_ebusy` - libraries/errno/errno.ijr
- `errno_echild` - libraries/errno/errno.ijr
- `errno_econnrefused` - libraries/errno/errno.ijr
- `errno_edom` - libraries/errno/errno.ijr
- `errno_eexist` - libraries/errno/errno.ijr
- `errno_efault` - libraries/errno/errno.ijr
- `errno_efbig` - libraries/errno/errno.ijr
- `errno_eintr` - libraries/errno/errno.ijr
- `errno_einval` - libraries/errno/errno.ijr
- `errno_eio` - libraries/errno/errno.ijr
- `errno_eisdir` - libraries/errno/errno.ijr
- `errno_eloop` - libraries/errno/errno.ijr
- `errno_emfile` - libraries/errno/errno.ijr
- `errno_enametoolong` - libraries/errno/errno.ijr
- `errno_enfile` - libraries/errno/errno.ijr
- `errno_enodev` - libraries/errno/errno.ijr
- `errno_enoent` - libraries/errno/errno.ijr
- `errno_enoexec` - libraries/errno/errno.ijr
- `errno_enomem` - libraries/errno/errno.ijr
- `errno_enospc` - libraries/errno/errno.ijr
- `errno_enosys` - libraries/errno/errno.ijr
- `errno_enotdir` - libraries/errno/errno.ijr
- `errno_enotempty` - libraries/errno/errno.ijr
- `errno_enotty` - libraries/errno/errno.ijr
- `errno_enxio` - libraries/errno/errno.ijr
- `errno_eperm` - libraries/errno/errno.ijr
- `errno_epipe` - libraries/errno/errno.ijr
- `errno_erange` - libraries/errno/errno.ijr
- `errno_erofs` - libraries/errno/errno.ijr
- `errno_espipe` - libraries/errno/errno.ijr
- `errno_esrch` - libraries/errno/errno.ijr
- `errno_etimedout` - libraries/errno/errno.ijr
- `errno_ewouldblock` - libraries/errno/errno.ijr
- `errno_exdev` - libraries/errno/errno.ijr
- `errno_name` - libraries/errno/errno.ijr
- `errno_str` - libraries/errno/errno.ijr
- `escape` - libraries/html/html.ijr
- `exp64` - tests/grammar/kernel.ijr
- `expr_features` - tests/brute/brute.ijr
- `f` - tests/grammar/arrow_member.ijr
- `fadd` - libraries/fractions/fractions.ijr
- `fcmp` - libraries/fractions/fractions.ijr
- `fdiv` - libraries/fractions/fractions.ijr
- `fib` - tests/interp/basics.ijr
- `fill` - libraries/textwrap/textwrap.ijr
- `filter_str` - libraries/fnmatch/fnmatch.ijr
- `first_len` - tests/grammar/c_types.ijr
- `floor` - tests/grammar/kernel.ijr
- `floor64` - tests/grammar/kernel.ijr
- `fmul` - libraries/fractions/fractions.ijr
- `fnmatch` - libraries/fnmatch/fnmatch.ijr
- `foreach_features` - tests/brute/brute.ijr
- `fsub` - libraries/fractions/fractions.ijr
- `ft_all_int` - libraries/functools/functools.ijr
- `ft_any_int` - libraries/functools/functools.ijr
- `ft_filter_int` - libraries/functools/functools.ijr
- `ft_filter_str` - libraries/functools/functools.ijr
- `ft_map_int` - libraries/functools/functools.ijr
- `ft_map_str` - libraries/functools/functools.ijr
- `ft_max_int` - libraries/functools/functools.ijr
- `ft_min_int` - libraries/functools/functools.ijr
- `ft_reduce` - libraries/functools/functools.ijr
- `ft_reduce_init` - libraries/functools/functools.ijr
- `ft_sorted_cmp` - libraries/functools/functools.ijr
- `ft_sorted_key` - libraries/functools/functools.ijr
- `fz_check_chunked` - libraries/web/web_fuzz.ijr
- `fz_check_h2` - libraries/web/web_fuzz.ijr
- `fz_check_hpack` - libraries/web/web_fuzz.ijr
- `fz_check_multipart` - libraries/web/web_fuzz.ijr
- `fz_check_request` - libraries/web/web_fuzz.ijr
- `fz_check_ws` - libraries/web/web_fuzz.ijr
- `fz_fail` - libraries/web/web_fuzz.ijr
- `fz_h2_conn` - libraries/web/web_fuzz.ijr
- `fz_hex` - libraries/web/web_fuzz.ijr
- `fz_mutate` - libraries/web/web_fuzz.ijr
- `fz_next` - libraries/web/web_fuzz.ijr
- `fz_pair` - libraries/web/web_fuzz.ijr
- `fz_range` - libraries/web/web_fuzz.ijr
- `fz_read_request` - libraries/web/web_fuzz.ijr
- `fz_repeat` - libraries/web/web_fuzz.ijr
- `fz_run` - libraries/web/web_fuzz.ijr
- `fz_seed` - libraries/web/web_fuzz.ijr
- `fz_ws_conn` - libraries/web/web_fuzz.ijr
- `g` - tests/sema/free_self.ijr
- `gcd` - libraries/math/math.ijr
- `gcd_all` - libraries/math/math.ijr
- `geometric_mean` - libraries/statistics/statistics.ijr
- `getopt_get` - libraries/getopt/getopt.ijr
- `getopt_has` - libraries/getopt/getopt.ijr
- `getopt_long_spec` - libraries/getopt/getopt.ijr
- `getopt_short_takes_arg` - libraries/getopt/getopt.ijr
- `getopt_value` - libraries/getopt/getopt.ijr
- `gettext_word` - libraries/gettext/gettext.ijr
- `glob_escape` - libraries/glob/glob.ijr
- `glob_filter` - libraries/glob/glob.ijr
- `glob_has_magic` - libraries/glob/glob.ijr
- `glob_ishidden` - libraries/glob/glob.ijr
- `glob_isrecursive` - libraries/glob/glob.ijr
- `glob_match` - libraries/glob/glob.ijr
- `glob_parts` - libraries/glob/glob.ijr
- `glob_seg` - libraries/glob/glob.ijr
- `glob_seg_at` - libraries/glob/glob.ijr
- `glob_split` - libraries/glob/glob.ijr
- `graphlib_index` - libraries/graphlib/graphlib.ijr
- `greet` - tests/e2e/default_arg.ijr
- `guarded_await` - tests/interp/await_else.ijr
- `guarded_call` - tests/interp/await_else.ijr
- `harmonic_mean` - libraries/statistics/statistics.ijr
- `hashlib_byte` - libraries/hashlib/hashlib.ijr
- `hashlib_bytes` - libraries/hashlib/hashlib.ijr
- `hashlib_hex` - libraries/hashlib/hashlib.ijr
- `hashlib_md5` - libraries/hashlib/hashlib.ijr
- `hashlib_pad` - libraries/hashlib/hashlib.ijr
- `hashlib_rotl` - libraries/hashlib/hashlib.ijr
- `hashlib_sha1` - libraries/hashlib/hashlib.ijr
- `hashlib_sha256` - libraries/hashlib/hashlib.ijr
- `hashlib_shr` - libraries/hashlib/hashlib.ijr
- `hashlib_word` - libraries/hashlib/hashlib.ijr
- `hashlib_words_hex` - libraries/hashlib/hashlib.ijr
- `heapify` - libraries/heapq/heapq.ijr
- `heappop` - libraries/heapq/heapq.ijr
- `heappush` - libraries/heapq/heapq.ijr
- `heappushpop` - libraries/heapq/heapq.ijr
- `heapreplace` - libraries/heapq/heapq.ijr
- `helper_twice` - tests/module/pkg/helper/helper.ijr
- `hexval` - libraries/ntpath/ntpath.ijr
- `hls_to_rgb` - libraries/colorsys/colorsys.ijr
- `hmac_byte` - libraries/hmac/hmac.ijr
- `hmac_ch` - libraries/hmac/hmac.ijr
- `hmac_compare_digest` - libraries/hmac/hmac.ijr
- `hmac_digest` - libraries/hmac/hmac.ijr
- `hmac_hex` - libraries/hmac/hmac.ijr
- `hmac_hexval` - libraries/hmac/hmac.ijr
- `hmac_rotl` - libraries/hmac/hmac.ijr
- `hmac_sha256` - libraries/hmac/hmac.ijr
- `hmac_sha256_digest` - libraries/hmac/hmac.ijr
- `hmac_shr` - libraries/hmac/hmac.ijr
- `hmac_unhex` - libraries/hmac/hmac.ijr
- `hmac_xor_pad` - libraries/hmac/hmac.ijr
- `hsv_to_rgb` - libraries/colorsys/colorsys.ijr
- `http_clean` - libraries/http/http.ijr
- `http_is_client_error` - libraries/http/http.ijr
- `http_is_error` - libraries/http/http.ijr
- `http_is_informational` - libraries/http/http.ijr
- `http_is_redirect` - libraries/http/http.ijr
- `http_is_server_error` - libraries/http/http.ijr
- `http_is_success` - libraries/http/http.ijr
- `http_status_line` - libraries/http/http.ijr
- `http_status_text` - libraries/http/http.ijr
- `identity` - tests/brute/brute.ijr, tests/e2e/generic_func.ijr
- `inc_features` - tests/brute/brute.ijr
- `inc_ref` - tests/brute/brute.ijr
- `indent` - libraries/textwrap/textwrap.ijr
- `index_of` - libraries/collections/collections.ijr
- `inner` - tests/interp/await.ijr
- `insort_left` - libraries/bisect/bisect.ijr
- `insort_right` - libraries/bisect/bisect.ijr
- `interleave` - tests/e2e/await_suspend.ijr
- `ipaddress_hex` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_hextet` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_hexval` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_ipv4_broadcast` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_ipv4_hostmask` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_ipv4_in` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_ipv4_is_global` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_ipv4_is_link_local` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_ipv4_is_loopback` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_ipv4_is_multicast` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_ipv4_is_private` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_ipv4_is_reserved` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_ipv4_is_unspecified` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_ipv4_netmask` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_ipv4_netmask_prefix` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_ipv4_network` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_ipv4_parse` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_ipv4_prefix_from_netmask` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_ipv4_reverse_pointer` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_ipv4_str` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_ipv4_valid` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_ipv6_broadcast` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_ipv6_exploded` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_ipv6_from_ipv4` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_ipv6_in` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_ipv6_is_global` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_ipv6_is_ipv4_mapped` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_ipv6_is_link_local` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_ipv6_is_loopback` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_ipv6_is_multicast` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_ipv6_is_private` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_ipv6_is_reserved` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_ipv6_is_site_local` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_ipv6_is_unspecified` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_ipv6_netmask` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_ipv6_network` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_ipv6_parse` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_ipv6_prefix_from_netmask` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_ipv6_str` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_ipv6_to_ipv4` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_join` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_octet` - libraries/ipaddress/ipaddress.ijr
- `ipaddress_split_max` - libraries/ipaddress/ipaddress.ijr
- `ipow` - libraries/math/math.ijr
- `is_even` - libraries/functools/functools_test.ijr
- `is_long` - libraries/functools/functools_test.ijr
- `is_prime` - libraries/math/math.ijr
- `is_space` - libraries/str/str.ijr
- `isleap` - libraries/calendar/calendar.ijr
- `isqrt` - libraries/math/math.ijr
- `it_accumulate` - libraries/itertools/itertools.ijr
- `it_accumulate_fn` - libraries/itertools/itertools.ijr
- `it_batched` - libraries/itertools/itertools.ijr
- `it_chain` - libraries/itertools/itertools.ijr
- `it_chain_all` - libraries/itertools/itertools.ijr
- `it_combinations` - libraries/itertools/itertools.ijr
- `it_combinations_with_replacement` - libraries/itertools/itertools.ijr
- `it_compress` - libraries/itertools/itertools.ijr
- `it_count` - libraries/itertools/itertools.ijr
- `it_cycle_n` - libraries/itertools/itertools.ijr
- `it_dropwhile` - libraries/itertools/itertools.ijr
- `it_filterfalse` - libraries/itertools/itertools.ijr
- `it_groupby` - libraries/itertools/itertools.ijr
- `it_islice` - libraries/itertools/itertools.ijr
- `it_pairwise` - libraries/itertools/itertools.ijr
- `it_permutations` - libraries/itertools/itertools.ijr
- `it_product` - libraries/itertools/itertools.ijr
- `it_repeat` - libraries/itertools/itertools.ijr
- `it_starmap` - libraries/itertools/itertools.ijr
- `it_takewhile` - libraries/itertools/itertools.ijr
- `it_zip` - libraries/itertools/itertools.ijr
- `it_zip_longest` - libraries/itertools/itertools.ijr
- `join` - libraries/str/str.ijr
- `json_array` - libraries/json/json.ijr
- `json_as_float` - libraries/json/json.ijr
- `json_as_int` - libraries/json/json.ijr
- `json_bool` - libraries/json/json.ijr
- `json_byte` - libraries/json/json.ijr
- `json_dumps` - libraries/json/json.ijr
- `json_escape` - libraries/json/json.ijr
- `json_escape_code` - libraries/json/json.ijr
- `json_fill_error` - libraries/json/json.ijr
- `json_float` - libraries/json/json.ijr
- `json_get` - libraries/json/json.ijr
- `json_has` - libraries/json/json.ijr
- `json_hex2` - libraries/json/json.ijr
- `json_hexval` - libraries/json/json.ijr
- `json_int` - libraries/json/json.ijr
- `json_loads` - libraries/json/json.ijr
- `json_null` - libraries/json/json.ijr
- `json_number` - libraries/json/json.ijr
- `json_object` - libraries/json/json.ijr
- `json_put` - libraries/json/json.ijr
- `json_raw_decode` - libraries/json/json.ijr
- `json_size` - libraries/json/json.ijr
- `json_string` - libraries/json/json.ijr
- `json_utf8` - libraries/json/json.ijr
- `judge` - tests/interp/await_prop.ijr
- `key` - libraries/pstats/pstats_test.ijr
- `keyword_in` - libraries/keyword/keyword.ijr
- `keyword_isidentifier` - libraries/keyword/keyword.ijr
- `keyword_iskeyword` - libraries/keyword/keyword.ijr
- `keyword_issoftkeyword` - libraries/keyword/keyword.ijr
- `lambda_block_features` - tests/brute/brute.ijr
- `lambda_features` - tests/brute/brute.ijr
- `larger` - tests/e2e/generic_func.ijr
- `later` - tests/interp/await.ijr, tests/interp/await_prop.ijr
- `lcm` - libraries/math/math.ijr
- `leaky` - tests/brute/leak.ijr
- `leapdays` - libraries/calendar/calendar.ijr
- `locale_alias_lookup` - libraries/locale/locale.ijr
- `locale_append_modifier` - libraries/locale/locale.ijr
- `locale_conv_c` - libraries/locale/locale.ijr
- `locale_delocalize` - libraries/locale/locale.ijr
- `locale_encoding_lookup` - libraries/locale/locale.ijr
- `locale_group` - libraries/locale/locale.ijr
- `locale_isalnum` - libraries/locale/locale.ijr
- `locale_localize` - libraries/locale/locale.ijr
- `locale_lower` - libraries/locale/locale.ijr
- `locale_normalize` - libraries/locale/locale.ijr
- `locale_normalize_encoding` - libraries/locale/locale.ijr
- `locale_replace_all` - libraries/locale/locale.ijr
- `locale_replace_encoding` - libraries/locale/locale.ijr
- `locale_strip_padding` - libraries/locale/locale.ijr
- `log64` - tests/grammar/kernel.ijr
- `logging_add_level_name` - libraries/logging/logging.ijr
- `logging_get_level_name` - libraries/logging/logging.ijr
- `logging_new_logger` - libraries/logging/logging.ijr
- `loop_features` - tests/brute/brute.ijr
- `make` - tests/interp/slicing.ijr
- `makeBuffer` - tests/e2e/move.ijr
- `make_data` - sdk/ai_1k.ijr
- `make_labels` - sdk/ai_1k.ijr
- `make_mo` - libraries/gettext/gettext_test.ijr
- `max` - tests/grammar/kernel.ijr
- `max64` - tests/grammar/kernel.ijr
- `maxf` - libraries/math/math.ijr
- `maxi` - libraries/math/math.ijr, tests/brute/brute.ijr
- `maybe` - tests/interp/await.ijr
- `mean` - libraries/statistics/statistics.ijr
- `median` - libraries/statistics/statistics.ijr
- `mid` - tests/interp/await_chain.ijr
- `mimetypes_base` - libraries/mimetypes/mimetypes.ijr
- `mimetypes_ext` - libraries/mimetypes/mimetypes.ijr
- `mimetypes_guess_all_extensions` - libraries/mimetypes/mimetypes.ijr
- `mimetypes_guess_extension` - libraries/mimetypes/mimetypes.ijr
- `mimetypes_guess_type` - libraries/mimetypes/mimetypes.ijr
- `mimetypes_index_of` - libraries/mimetypes/mimetypes.ijr
- `mimetypes_lower` - libraries/mimetypes/mimetypes.ijr
- `min` - tests/grammar/kernel.ijr
- `min64` - tests/grammar/kernel.ijr
- `minf` - libraries/math/math.ijr
- `mini` - libraries/math/math.ijr
- `mode` - libraries/statistics/statistics.ijr
- `month` - libraries/calendar/calendar.ijr
- `month_abbr` - libraries/calendar/calendar.ijr
- `month_length` - libraries/calendar/calendar.ijr
- `month_name` - libraries/calendar/calendar.ijr
- `monthrange` - libraries/calendar/calendar.ijr
- `near` - libraries/colorsys/colorsys_test.ijr, libraries/statistics/statistics_test.ijr, sdk/sdk_test.ijr
- `near64` - sdk/sdk_test.ijr
- `nested` - tests/interp/await_user.ijr
- `netrc_is_space` - libraries/netrc/netrc.ijr
- `netrc_parse` - libraries/netrc/netrc.ijr
- `next` - tests/grammar/compound_assign.ijr, tests/interp/compound_assign.ijr
- `next_time` - libraries/timeit/timeit_test.ijr
- `nlargest` - libraries/heapq/heapq.ijr
- `normalize` - libraries/fractions/fractions.ijr
- `npath_altsep` - libraries/ntpath/ntpath.ijr
- `npath_basename` - libraries/ntpath/ntpath.ijr
- `npath_commonprefix` - libraries/ntpath/ntpath.ijr
- `npath_dirname` - libraries/ntpath/ntpath.ijr
- `npath_is_sep` - libraries/ntpath/ntpath.ijr
- `npath_isabs` - libraries/ntpath/ntpath.ijr
- `npath_join` - libraries/ntpath/ntpath.ijr
- `npath_normpath` - libraries/ntpath/ntpath.ijr
- `npath_pathname2url` - libraries/ntpath/ntpath.ijr
- `npath_relpath` - libraries/ntpath/ntpath.ijr
- `npath_segments` - libraries/ntpath/ntpath.ijr
- `npath_sep` - libraries/ntpath/ntpath.ijr
- `npath_split` - libraries/ntpath/ntpath.ijr
- `npath_splitdrive` - libraries/ntpath/ntpath.ijr
- `npath_splitext` - libraries/ntpath/ntpath.ijr
- `npath_unquote` - libraries/ntpath/ntpath.ijr
- `npath_url2pathname` - libraries/ntpath/ntpath.ijr
- `nret` - tests/brute/brute.ijr
- `nsmallest` - libraries/heapq/heapq.ijr
- `numbers_ceil` - libraries/numbers/numbers.ijr
- `numbers_conjugate_float` - libraries/numbers/numbers.ijr
- `numbers_conjugate_int` - libraries/numbers/numbers.ijr
- `numbers_denominator_int` - libraries/numbers/numbers.ijr
- `numbers_floor` - libraries/numbers/numbers.ijr
- `numbers_imag_float` - libraries/numbers/numbers.ijr
- `numbers_imag_int` - libraries/numbers/numbers.ijr
- `numbers_index` - libraries/numbers/numbers.ijr
- `numbers_is_complex` - libraries/numbers/numbers.ijr
- `numbers_is_integral` - libraries/numbers/numbers.ijr
- `numbers_is_number` - libraries/numbers/numbers.ijr
- `numbers_is_rational` - libraries/numbers/numbers.ijr
- `numbers_is_real` - libraries/numbers/numbers.ijr
- `numbers_level` - libraries/numbers/numbers.ijr
- `numbers_name` - libraries/numbers/numbers.ijr
- `numbers_numerator_int` - libraries/numbers/numbers.ijr
- `numbers_real_float` - libraries/numbers/numbers.ijr
- `numbers_real_int` - libraries/numbers/numbers.ijr
- `numbers_register` - libraries/numbers/numbers.ijr
- `numbers_round` - libraries/numbers/numbers.ijr
- `numbers_trunc` - libraries/numbers/numbers.ijr
- `numbers_unregister` - libraries/numbers/numbers.ijr
- `oneval` - tests/grammar/template_call.ijr
- `operator_abs_float` - libraries/operator/operator.ijr
- `operator_abs_int` - libraries/operator/operator.ijr
- `operator_add` - libraries/operator/operator.ijr
- `operator_and` - libraries/operator/operator.ijr
- `operator_concat` - libraries/operator/operator.ijr
- `operator_contains` - libraries/operator/operator.ijr
- `operator_count_of` - libraries/operator/operator.ijr
- `operator_delitem` - libraries/operator/operator.ijr
- `operator_eq` - libraries/operator/operator.ijr
- `operator_floordiv` - libraries/operator/operator.ijr
- `operator_ge` - libraries/operator/operator.ijr
- `operator_getitem` - libraries/operator/operator.ijr
- `operator_gt` - libraries/operator/operator.ijr
- `operator_index` - libraries/operator/operator.ijr
- `operator_index_of` - libraries/operator/operator.ijr
- `operator_inv` - libraries/operator/operator.ijr
- `operator_le` - libraries/operator/operator.ijr
- `operator_length_hint` - libraries/operator/operator.ijr
- `operator_lshift` - libraries/operator/operator.ijr
- `operator_lt` - libraries/operator/operator.ijr
- `operator_mod` - libraries/operator/operator.ijr
- `operator_mul` - libraries/operator/operator.ijr
- `operator_ne` - libraries/operator/operator.ijr
- `operator_neg` - libraries/operator/operator.ijr
- `operator_not_` - libraries/operator/operator.ijr
- `operator_or` - libraries/operator/operator.ijr
- `operator_pos` - libraries/operator/operator.ijr
- `operator_rshift` - libraries/operator/operator.ijr
- `operator_setitem` - libraries/operator/operator.ijr
- `operator_sub` - libraries/operator/operator.ijr
- `operator_truth_int` - libraries/operator/operator.ijr
- `operator_truth_str` - libraries/operator/operator.ijr
- `operator_xor` - libraries/operator/operator.ijr
- `optparse_append` - libraries/optparse/optparse.ijr
- `optparse_choice` - libraries/optparse/optparse.ijr
- `optparse_count` - libraries/optparse/optparse.ijr
- `optparse_flag` - libraries/optparse/optparse.ijr
- `optparse_float_option` - libraries/optparse/optparse.ijr
- `optparse_int_option` - libraries/optparse/optparse.ijr
- `optparse_is_float` - libraries/optparse/optparse.ijr
- `optparse_is_int` - libraries/optparse/optparse.ijr
- `optparse_store` - libraries/optparse/optparse.ijr
- `optparse_to_int` - libraries/optparse/optparse.ijr
- `out_features` - tests/brute/brute.ijr
- `outer` - tests/e2e/await_suspend.ijr, tests/interp/await.ijr, tests/interp/await_user.ijr
- `p1` - tests/e2e/await_suspend.ijr
- `p2` - tests/e2e/await_suspend.ijr
- `pad_left` - libraries/str/str.ijr
- `pad_right` - libraries/str/str.ijr
- `pair_sum` - tests/brute/brute.ijr
- `pathlib_error` - libraries/pathlib/pathlib.ijr
- `pathlib_join_parts` - libraries/pathlib/pathlib.ijr
- `pathlib_normalize` - libraries/pathlib/pathlib.ijr
- `pathlib_path` - libraries/pathlib/pathlib.ijr
- `pathlib_split` - libraries/pathlib/pathlib.ijr
- `peek` - tests/grammar/volatile.ijr
- `pick_val` - tests/brute/brute.ijr
- `pickle_as_float` - libraries/pickle/pickle.ijr
- `pickle_as_int` - libraries/pickle/pickle.ijr
- `pickle_as_str` - libraries/pickle/pickle.ijr
- `pickle_bool` - libraries/pickle/pickle.ijr
- `pickle_byte` - libraries/pickle/pickle.ijr
- `pickle_ch` - libraries/pickle/pickle.ijr
- `pickle_decode_v` - libraries/pickle/pickle.ijr
- `pickle_dict` - libraries/pickle/pickle.ijr
- `pickle_dump_value` - libraries/pickle/pickle.ijr
- `pickle_dumps` - libraries/pickle/pickle.ijr
- `pickle_encode_v` - libraries/pickle/pickle.ijr
- `pickle_float` - libraries/pickle/pickle.ijr
- `pickle_float_str` - libraries/pickle/pickle.ijr
- `pickle_get` - libraries/pickle/pickle.ijr
- `pickle_hex` - libraries/pickle/pickle.ijr
- `pickle_hexval` - libraries/pickle/pickle.ijr
- `pickle_int` - libraries/pickle/pickle.ijr
- `pickle_list` - libraries/pickle/pickle.ijr
- `pickle_loads` - libraries/pickle/pickle.ijr
- `pickle_none` - libraries/pickle/pickle.ijr
- `pickle_parse_string` - libraries/pickle/pickle.ijr
- `pickle_put` - libraries/pickle/pickle.ijr
- `pickle_size` - libraries/pickle/pickle.ijr
- `pickle_str` - libraries/pickle/pickle.ijr
- `pickle_to_float` - libraries/pickle/pickle.ijr
- `pickle_to_int` - libraries/pickle/pickle.ijr
- `pickle_tuple` - libraries/pickle/pickle.ijr
- `pickle_utf8` - libraries/pickle/pickle.ijr
- `pickletools_dis` - libraries/pickletools/pickletools.ijr
- `pickletools_quote` - libraries/pickletools/pickletools.ijr
- `plist_array` - libraries/plistlib/plistlib.ijr
- `plist_as_bool` - libraries/plistlib/plistlib.ijr
- `plist_as_float` - libraries/plistlib/plistlib.ijr
- `plist_as_int` - libraries/plistlib/plistlib.ijr
- `plist_as_str` - libraries/plistlib/plistlib.ijr
- `plist_b64decode` - libraries/plistlib/plistlib.ijr
- `plist_b64digits` - libraries/plistlib/plistlib.ijr
- `plist_b64encode` - libraries/plistlib/plistlib.ijr
- `plist_b64val` - libraries/plistlib/plistlib.ijr
- `plist_bool` - libraries/plistlib/plistlib.ijr
- `plist_byte` - libraries/plistlib/plistlib.ijr
- `plist_ch` - libraries/plistlib/plistlib.ijr
- `plist_data` - libraries/plistlib/plistlib.ijr
- `plist_dict` - libraries/plistlib/plistlib.ijr
- `plist_dump_value` - libraries/plistlib/plistlib.ijr
- `plist_dumps` - libraries/plistlib/plistlib.ijr
- `plist_escape` - libraries/plistlib/plistlib.ijr
- `plist_get` - libraries/plistlib/plistlib.ijr
- `plist_hexval` - libraries/plistlib/plistlib.ijr
- `plist_indent` - libraries/plistlib/plistlib.ijr
- `plist_int` - libraries/plistlib/plistlib.ijr
- `plist_parse` - libraries/plistlib/plistlib.ijr
- `plist_put` - libraries/plistlib/plistlib.ijr
- `plist_real` - libraries/plistlib/plistlib.ijr
- `plist_string` - libraries/plistlib/plistlib.ijr
- `plist_unescape` - libraries/plistlib/plistlib.ijr
- `poke` - tests/grammar/volatile.ijr
- `pos` - libraries/graphlib/graphlib_test.ijr
- `posixpath_at` - libraries/posixpath/posixpath.ijr
- `posixpath_basename` - libraries/posixpath/posixpath.ijr
- `posixpath_cmp` - libraries/posixpath/posixpath.ijr
- `posixpath_commonpath` - libraries/posixpath/posixpath.ijr
- `posixpath_commonprefix` - libraries/posixpath/posixpath.ijr
- `posixpath_dirname` - libraries/posixpath/posixpath.ijr
- `posixpath_isabs` - libraries/posixpath/posixpath.ijr
- `posixpath_join` - libraries/posixpath/posixpath.ijr
- `posixpath_join_parts` - libraries/posixpath/posixpath.ijr
- `posixpath_normcase` - libraries/posixpath/posixpath.ijr
- `posixpath_normpath` - libraries/posixpath/posixpath.ijr
- `posixpath_repeat` - libraries/posixpath/posixpath.ijr
- `posixpath_split` - libraries/posixpath/posixpath.ijr
- `posixpath_splitall` - libraries/posixpath/posixpath.ijr
- `posixpath_splitdrive` - libraries/posixpath/posixpath.ijr
- `posixpath_splitext` - libraries/posixpath/posixpath.ijr
- `posixpath_splitroot` - libraries/posixpath/posixpath.ijr
- `posixpath_strip_trailing` - libraries/posixpath/posixpath.ijr
- `pow` - tests/grammar/kernel.ijr
- `pprint_byte` - libraries/pprint/pprint.ijr
- `pprint_hex2` - libraries/pprint/pprint.ijr
- `pprint_pformat_ints` - libraries/pprint/pprint.ijr
- `pprint_pformat_strs` - libraries/pprint/pprint.ijr
- `pprint_quote` - libraries/pprint/pprint.ijr
- `probe` - tests/e2e/await_suspend.ijr
- `prop_features` - tests/brute/brute.ijr
- `pstats_add_callers` - libraries/pstats/pstats.ijr
- `pstats_basename` - libraries/pstats/pstats.ijr
- `pstats_f8` - libraries/pstats/pstats.ijr
- `pstats_fixed3` - libraries/pstats/pstats.ijr
- `pstats_pad_left` - libraries/pstats/pstats.ijr
- `pstats_pad_right` - libraries/pstats/pstats.ijr
- `pstats_same_key` - libraries/pstats/pstats.ijr
- `pstats_std_string` - libraries/pstats/pstats.ijr
- `pstdev` - libraries/statistics/statistics.ijr
- `puny_T` - libraries/codecs/codecs.ijr
- `puny_adapt` - libraries/codecs/codecs.ijr
- `puny_decode_generalized_number` - libraries/codecs/codecs.ijr
- `puny_digits` - libraries/codecs/codecs.ijr
- `puny_generate_generalized_integer` - libraries/codecs/codecs.ijr
- `puny_generate_integers` - libraries/codecs/codecs.ijr
- `puny_insertion_sort` - libraries/codecs/codecs.ijr
- `puny_insertion_unsort` - libraries/codecs/codecs.ijr
- `puny_segregate` - libraries/codecs/codecs.ijr
- `puny_selective_find` - libraries/codecs/codecs.ijr
- `puny_selective_len` - libraries/codecs/codecs.ijr
- `puny_upper` - libraries/codecs/codecs.ijr
- `punycode_decode` - libraries/codecs/codecs.ijr
- `punycode_encode` - libraries/codecs/codecs.ijr
- `push32` - libraries/gettext/gettext_test.ijr
- `pvariance` - libraries/statistics/statistics.ijr
- `quopri_byte` - libraries/quopri/quopri.ijr
- `quopri_decode` - libraries/quopri/quopri.ijr
- `quopri_decodestring` - libraries/quopri/quopri.ijr
- `quopri_encode` - libraries/quopri/quopri.ijr
- `quopri_encode_line` - libraries/quopri/quopri.ijr
- `quopri_encodestring` - libraries/quopri/quopri.ijr
- `quopri_hex` - libraries/quopri/quopri.ijr
- `quopri_ishex` - libraries/quopri/quopri.ijr
- `quopri_needsquoting` - libraries/quopri/quopri.ijr
- `quopri_quote` - libraries/quopri/quopri.ijr
- `quopri_unhex` - libraries/quopri/quopri.ijr
- `quopri_write_line` - libraries/quopri/quopri.ijr
- `randf` - sdk/ai_1k.ijr
- `randint` - libraries/random/random.ijr
- `random_float` - libraries/random/random.ijr
- `randrange` - libraries/random/random.ijr
- `re_byte` - libraries/re/re.ijr
- `re_ch` - libraries/re/re.ijr
- `re_compile` - libraries/re/re.ijr
- `re_compile_node` - libraries/re/re.ijr
- `re_complement_ranges` - libraries/re/re.ijr
- `re_digit_ranges` - libraries/re/re.ijr
- `re_emit` - libraries/re/re.ijr
- `re_expand` - libraries/re/re.ijr
- `re_fail` - libraries/re/re.ijr
- `re_findall` - libraries/re/re.ijr
- `re_fullmatch` - libraries/re/re.ijr
- `re_is_word` - libraries/re/re.ijr
- `re_lower` - libraries/re/re.ijr
- `re_match` - libraries/re/re.ijr
- `re_search` - libraries/re/re.ijr
- `re_space_ranges` - libraries/re/re.ijr
- `re_split` - libraries/re/re.ijr
- `re_sub` - libraries/re/re.ijr
- `re_upper` - libraries/re/re.ijr
- `re_word_ranges` - libraries/re/re.ijr
- `ref_features` - tests/brute/brute.ijr
- `rep` - libraries/hmac/hmac_test.ijr
- `repeat` - libraries/str/str.ijr
- `replace` - libraries/str/str.ijr
- `reprlib_byte` - libraries/reprlib/reprlib.ijr
- `reprlib_hex2` - libraries/reprlib/reprlib.ijr
- `reprlib_quote` - libraries/reprlib/reprlib.ijr
- `reprlib_repeat` - libraries/reprlib/reprlib.ijr
- `reprlib_repr_int` - libraries/reprlib/reprlib.ijr
- `reprlib_repr_int_list` - libraries/reprlib/reprlib.ijr
- `reprlib_repr_str` - libraries/reprlib/reprlib.ijr
- `reprlib_repr_str_list` - libraries/reprlib/reprlib.ijr
- `ret` - tests/interp/await_prop.ijr
- `reverse` - libraries/collections/collections.ijr
- `rgb_to_hls` - libraries/colorsys/colorsys.ijr
- `rgb_to_hsv` - libraries/colorsys/colorsys.ijr
- `rgb_to_yiq` - libraries/colorsys/colorsys.ijr
- `risky` - tests/interp/await_else.ijr
- `round` - tests/grammar/kernel.ijr
- `round64` - tests/grammar/kernel.ijr
- `safe` - tests/brute/brute.ijr
- `safe_sum` - tests/brute/clean.ijr
- `sample` - libraries/random/random.ijr
- `scoped_name_features` - tests/brute/brute.ijr
- `scoped_val` - tests/brute/brute.ijr
- `sdk_abs` - sdk/sdk.ijr
- `sdk_abs64` - sdk/sdk.ijr
- `sdk_ceil` - sdk/sdk.ijr
- `sdk_ceil64` - sdk/sdk.ijr
- `sdk_cos` - sdk/sdk.ijr
- `sdk_cos64` - sdk/sdk.ijr
- `sdk_exp` - sdk/sdk.ijr
- `sdk_exp64` - sdk/sdk.ijr
- `sdk_floor` - sdk/sdk.ijr
- `sdk_floor64` - sdk/sdk.ijr
- `sdk_log` - sdk/sdk.ijr
- `sdk_log64` - sdk/sdk.ijr
- `sdk_pow` - sdk/sdk.ijr
- `sdk_pow64` - sdk/sdk.ijr
- `sdk_round` - sdk/sdk.ijr
- `sdk_round64` - sdk/sdk.ijr
- `sdk_sigmoid64` - sdk/sdk.ijr
- `sdk_sin` - sdk/sdk.ijr
- `sdk_sin64` - sdk/sdk.ijr
- `sdk_sqrt` - sdk/sdk.ijr
- `sdk_sqrt64` - sdk/sdk.ijr
- `sdk_tanh64` - sdk/sdk.ijr
- `second` - tests/interp/ptr_arith.ijr
- `seed` - libraries/random/random.ijr
- `selfassign` - tests/interp/else_value.ijr
- `shlex_quote` - libraries/shlex/shlex.ijr
- `shlex_safe` - libraries/shlex/shlex.ijr
- `shlex_space` - libraries/shlex/shlex.ijr
- `shlex_split` - libraries/shlex/shlex.ijr
- `shorten` - libraries/textwrap/textwrap.ijr
- `shout` - libraries/functools/functools_test.ijr, tests/interp/await_chain.ijr
- `show` - tests/interp/await_user.ijr
- `shuffle` - libraries/random/random.ijr
- `shutil_archive` - libraries/shutil/shutil.ijr
- `shutil_default_archive_formats` - libraries/shutil/shutil.ijr
- `shutil_default_unpack_formats` - libraries/shutil/shutil.ijr
- `shutil_extension_owner` - libraries/shutil/shutil.ijr
- `shutil_find_archive` - libraries/shutil/shutil.ijr
- `shutil_find_unpack` - libraries/shutil/shutil.ijr
- `shutil_get_archive_formats` - libraries/shutil/shutil.ijr
- `shutil_get_unpack_formats` - libraries/shutil/shutil.ijr
- `shutil_register_archive_format` - libraries/shutil/shutil.ijr
- `shutil_register_unpack_format` - libraries/shutil/shutil.ijr
- `shutil_unpack` - libraries/shutil/shutil.ijr
- `shutil_unregister_archive_format` - libraries/shutil/shutil.ijr
- `shutil_unregister_unpack_format` - libraries/shutil/shutil.ijr
- `shutil_valid_extra_args` - libraries/shutil/shutil.ijr
- `sigmoid` - sdk/ai_1k.ijr, sdk/ai_demo.ijr, tests/grammar/kernel.ijr
- `sigmoid64` - tests/grammar/kernel.ijr
- `signal_features` - tests/brute/brute.ijr
- `signi` - libraries/math/math.ijr
- `simd_features` - tests/brute/brute.ijr
- `sin` - tests/grammar/kernel.ijr
- `sorted_copy` - libraries/statistics/statistics.ijr
- `split` - libraries/str/str.ijr
- `sq_ann` - tests/brute/brute.ijr
- `sq_expr` - tests/brute/brute.ijr
- `sqrt64` - tests/grammar/kernel.ijr
- `square` - tests/grammar/funcref.ijr
- `sre_anchor_name` - libraries/sre/sre.ijr
- `sre_category_name` - libraries/sre/sre.ijr
- `sre_opname` - libraries/sre/sre.ijr
- `sre_parse` - libraries/sre/sre.ijr
- `sre_to_int` - libraries/sre/sre.ijr
- `starts_with` - libraries/str/str.ijr
- `stat_ST_ATIME` - libraries/stat/stat.ijr
- `stat_ST_CTIME` - libraries/stat/stat.ijr
- `stat_ST_DEV` - libraries/stat/stat.ijr
- `stat_ST_GID` - libraries/stat/stat.ijr
- `stat_ST_INO` - libraries/stat/stat.ijr
- `stat_ST_MODE` - libraries/stat/stat.ijr
- `stat_ST_MTIME` - libraries/stat/stat.ijr
- `stat_ST_NLINK` - libraries/stat/stat.ijr
- `stat_ST_SIZE` - libraries/stat/stat.ijr
- `stat_ST_UID` - libraries/stat/stat.ijr
- `stat_S_IFBLK` - libraries/stat/stat.ijr
- `stat_S_IFCHR` - libraries/stat/stat.ijr
- `stat_S_IFDIR` - libraries/stat/stat.ijr
- `stat_S_IFDOOR` - libraries/stat/stat.ijr
- `stat_S_IFIFO` - libraries/stat/stat.ijr
- `stat_S_IFLNK` - libraries/stat/stat.ijr
- `stat_S_IFMT` - libraries/stat/stat.ijr
- `stat_S_IFPORT` - libraries/stat/stat.ijr
- `stat_S_IFREG` - libraries/stat/stat.ijr
- `stat_S_IFSOCK` - libraries/stat/stat.ijr
- `stat_S_IFWHT` - libraries/stat/stat.ijr
- `stat_S_IMODE` - libraries/stat/stat.ijr
- `stat_S_IRGRP` - libraries/stat/stat.ijr
- `stat_S_IROTH` - libraries/stat/stat.ijr
- `stat_S_IRUSR` - libraries/stat/stat.ijr
- `stat_S_ISBLK` - libraries/stat/stat.ijr
- `stat_S_ISCHR` - libraries/stat/stat.ijr
- `stat_S_ISDIR` - libraries/stat/stat.ijr
- `stat_S_ISFIFO` - libraries/stat/stat.ijr
- `stat_S_ISGID` - libraries/stat/stat.ijr
- `stat_S_ISLNK` - libraries/stat/stat.ijr
- `stat_S_ISREG` - libraries/stat/stat.ijr
- `stat_S_ISSOCK` - libraries/stat/stat.ijr
- `stat_S_ISUID` - libraries/stat/stat.ijr
- `stat_S_ISVTX` - libraries/stat/stat.ijr
- `stat_S_IWGRP` - libraries/stat/stat.ijr
- `stat_S_IWOTH` - libraries/stat/stat.ijr
- `stat_S_IWUSR` - libraries/stat/stat.ijr
- `stat_S_IXGRP` - libraries/stat/stat.ijr
- `stat_S_IXOTH` - libraries/stat/stat.ijr
- `stat_S_IXUSR` - libraries/stat/stat.ijr
- `stat_filemode` - libraries/stat/stat.ijr
- `stat_filetype` - libraries/stat/stat.ijr
- `stdev` - libraries/statistics/statistics.ijr
- `step` - tests/grammar/await.ijr
- `stored` - tests/interp/await_chain.ijr
- `string_is` - libraries/string/string.ijr
- `string_lower` - libraries/string/string.ijr
- `string_split` - libraries/string/string.ijr
- `string_upper` - libraries/string/string.ijr
- `struct_align_of` - libraries/struct/struct.ijr
- `struct_align_off` - libraries/struct/struct.ijr
- `struct_bad_bytes` - libraries/struct/struct.ijr
- `struct_bad_values` - libraries/struct/struct.ijr
- `struct_big` - libraries/struct/struct.ijr
- `struct_calcsize` - libraries/struct/struct.ijr
- `struct_native` - libraries/struct/struct.ijr
- `struct_next` - libraries/struct/struct.ijr
- `struct_pack` - libraries/struct/struct.ijr
- `struct_push_int` - libraries/struct/struct.ijr
- `struct_read_int` - libraries/struct/struct.ijr
- `struct_signed` - libraries/struct/struct.ijr
- `struct_size` - libraries/struct/struct.ijr
- `struct_start` - libraries/struct/struct.ijr
- `struct_unpack` - libraries/struct/struct.ijr
- `struct_width` - libraries/struct/struct.ijr
- `sub` - tests/module/mathlib.ijr
- `sum` - tests/e2e/array.ijr
- `sum_array` - tests/brute/brute.ijr
- `sum_to` - tests/brute/brute.ijr
- `swap` - tests/interp/refs.ijr
- `tabnanny_check_lines` - libraries/tabnanny/tabnanny.ijr
- `tabnanny_format_witnesses` - libraries/tabnanny/tabnanny.ijr
- `tabnanny_process_tokens` - libraries/tabnanny/tabnanny.ijr
- `tail` - tests/interp/await_chain.ijr
- `takeByRef` - tests/interp/object_semantics.ijr
- `takeByValue` - tests/interp/object_semantics.ijr
- `takes_int` - tests/interp/await_prop.ijr
- `tanh` - tests/grammar/kernel.ijr
- `tanh64` - tests/grammar/kernel.ijr
- `tar_BLKTYPE` - libraries/tarfile/tarfile.ijr
- `tar_BLOCKSIZE` - libraries/tarfile/tarfile.ijr
- `tar_CHRTYPE` - libraries/tarfile/tarfile.ijr
- `tar_CONTTYPE` - libraries/tarfile/tarfile.ijr
- `tar_DIRTYPE` - libraries/tarfile/tarfile.ijr
- `tar_FIFOTYPE` - libraries/tarfile/tarfile.ijr
- `tar_GNUTYPE_LONGLINK` - libraries/tarfile/tarfile.ijr
- `tar_GNUTYPE_LONGNAME` - libraries/tarfile/tarfile.ijr
- `tar_GNU_FORMAT` - libraries/tarfile/tarfile.ijr
- `tar_LNKTYPE` - libraries/tarfile/tarfile.ijr
- `tar_RECORDSIZE` - libraries/tarfile/tarfile.ijr
- `tar_REGTYPE` - libraries/tarfile/tarfile.ijr
- `tar_SYMTYPE` - libraries/tarfile/tarfile.ijr
- `tar_USTAR_FORMAT` - libraries/tarfile/tarfile.ijr
- `tar_XGLTYPE` - libraries/tarfile/tarfile.ijr
- `tar_XHDTYPE` - libraries/tarfile/tarfile.ijr
- `tar_append` - libraries/tarfile/tarfile.ijr
- `tar_build` - libraries/tarfile/tarfile.ijr
- `tar_calc_chksums` - libraries/tarfile/tarfile.ijr
- `tar_chr` - libraries/tarfile/tarfile.ijr
- `tar_fits_octal` - libraries/tarfile/tarfile.ijr
- `tar_frombuf` - libraries/tarfile/tarfile.ijr
- `tar_is_tarfile` - libraries/tarfile/tarfile.ijr
- `tar_itn` - libraries/tarfile/tarfile.ijr
- `tar_nti` - libraries/tarfile/tarfile.ijr
- `tar_nts` - libraries/tarfile/tarfile.ijr
- `tar_octal` - libraries/tarfile/tarfile.ijr
- `tar_parse` - libraries/tarfile/tarfile.ijr
- `tar_slice` - libraries/tarfile/tarfile.ijr
- `tar_split_name` - libraries/tarfile/tarfile.ijr
- `tar_stn` - libraries/tarfile/tarfile.ijr
- `tar_tobuf` - libraries/tarfile/tarfile.ijr
- `tar_zero_block` - libraries/tarfile/tarfile.ijr
- `tb_bytes` - libraries/zipfile/zipfile_test.ijr
- `tb_hex` - libraries/struct/struct_test.ijr
- `tb_pack` - libraries/struct/struct_test.ijr
- `tb_pack1` - libraries/struct/struct_test.ijr
- `tb_pack2` - libraries/struct/struct_test.ijr
- `tb_pack3` - libraries/struct/struct_test.ijr
- `tb_pack6` - libraries/struct/struct_test.ijr
- `template_ident_char` - libraries/string/string.ijr
- `template_lookup` - libraries/string/string.ijr
- `templatelib_ascii` - libraries/templatelib/templatelib.ijr
- `templatelib_convert` - libraries/templatelib/templatelib.ijr
- `templatelib_convert_str` - libraries/templatelib/templatelib.ijr
- `templatelib_str_repr` - libraries/templatelib/templatelib.ijr
- `text` - tests/interp/await_user.ijr
- `timedelta_millis` - libraries/datetime/datetime.ijr
- `timedelta_new` - libraries/datetime/datetime.ijr
- `timedelta_seconds` - libraries/datetime/datetime.ijr
- `timeit` - libraries/timeit/timeit.ijr
- `timeit_default_number` - libraries/timeit/timeit.ijr
- `timeit_default_repeat` - libraries/timeit/timeit.ijr
- `timeit_min` - libraries/timeit/timeit.ijr
- `timeit_once` - libraries/timeit/timeit.ijr
- `timeit_reindent` - libraries/timeit/timeit.ijr
- `timeit_repeat` - libraries/timeit/timeit.ijr
- `timeit_timer` - libraries/timeit/timeit.ijr
- `timezone_hours` - libraries/datetime/datetime.ijr
- `timezone_seconds` - libraries/datetime/datetime.ijr
- `timezone_utc` - libraries/datetime/datetime.ijr
- `to_float` - libraries/fractions/fractions.ijr
- `to_lower` - libraries/str/str.ijr
- `to_str` - libraries/fractions/fractions.ijr
- `to_upper` - libraries/str/str.ijr
- `tok` - libraries/tabnanny/tabnanny_test.ijr
- `token_ISEOF` - libraries/token/token.ijr
- `token_ISNONTERMINAL` - libraries/token/token.ijr
- `token_ISTERMINAL` - libraries/token/token.ijr
- `token_NT_OFFSET` - libraries/token/token.ijr
- `token_N_TOKENS` - libraries/token/token.ijr
- `token_all_names` - libraries/token/token.ijr
- `token_exact` - libraries/token/token.ijr
- `token_name` - libraries/token/token.ijr
- `token_num` - libraries/token/token.ijr
- `tokenize` - libraries/tokenize/tokenize.ijr
- `tokenize_COMMENT` - libraries/tokenize/tokenize.ijr
- `tokenize_DEDENT` - libraries/tokenize/tokenize.ijr
- `tokenize_ENCODING` - libraries/tokenize/tokenize.ijr
- `tokenize_ENDMARKER` - libraries/tokenize/tokenize.ijr
- `tokenize_ERRORTOKEN` - libraries/tokenize/tokenize.ijr
- `tokenize_INDENT` - libraries/tokenize/tokenize.ijr
- `tokenize_NAME` - libraries/tokenize/tokenize.ijr
- `tokenize_NEWLINE` - libraries/tokenize/tokenize.ijr
- `tokenize_NL` - libraries/tokenize/tokenize.ijr
- `tokenize_NUMBER` - libraries/tokenize/tokenize.ijr
- `tokenize_OP` - libraries/tokenize/tokenize.ijr
- `tokenize_STRING` - libraries/tokenize/tokenize.ijr
- `tokenize_is_digit` - libraries/tokenize/tokenize.ijr
- `tokenize_is_name_char` - libraries/tokenize/tokenize.ijr
- `tokenize_is_name_start` - libraries/tokenize/tokenize.ijr
- `tokenize_is_quote` - libraries/tokenize/tokenize.ijr
- `tokenize_is_string_prefix` - libraries/tokenize/tokenize.ijr
- `toml_array_size` - libraries/tomllib/tomllib.ijr
- `toml_entry_kind` - libraries/tomllib/tomllib.ijr
- `toml_find` - libraries/tomllib/tomllib.ijr
- `toml_frozen_prefix` - libraries/tomllib/tomllib.ijr
- `toml_get_bool` - libraries/tomllib/tomllib.ijr
- `toml_get_datetime` - libraries/tomllib/tomllib.ijr
- `toml_get_float` - libraries/tomllib/tomllib.ijr
- `toml_get_int` - libraries/tomllib/tomllib.ijr
- `toml_get_int_array` - libraries/tomllib/tomllib.ijr
- `toml_get_str` - libraries/tomllib/tomllib.ijr
- `toml_get_str_array` - libraries/tomllib/tomllib.ijr
- `toml_has` - libraries/tomllib/tomllib.ijr
- `toml_has_entry` - libraries/tomllib/tomllib.ijr
- `toml_hex_value` - libraries/tomllib/tomllib.ijr
- `toml_index_of` - libraries/tomllib/tomllib.ijr
- `toml_is_bare_key_char` - libraries/tomllib/tomllib.ijr
- `toml_is_digit` - libraries/tomllib/tomllib.ijr
- `toml_is_hex_digit` - libraries/tomllib/tomllib.ijr
- `toml_is_illegal_str_char` - libraries/tomllib/tomllib.ijr
- `toml_is_number_tok` - libraries/tomllib/tomllib.ijr
- `toml_is_value_run_char` - libraries/tomllib/tomllib.ijr
- `toml_parse` - libraries/tomllib/tomllib.ijr
- `toml_parse_base_int` - libraries/tomllib/tomllib.ijr
- `toml_parse_float` - libraries/tomllib/tomllib.ijr
- `toml_parse_int` - libraries/tomllib/tomllib.ijr
- `toml_remove_underscores` - libraries/tomllib/tomllib.ijr
- `toml_resolve` - libraries/tomllib/tomllib.ijr
- `toml_split_on` - libraries/tomllib/tomllib.ijr
- `toml_utf8` - libraries/tomllib/tomllib.ijr
- `toml_valid_base` - libraries/tomllib/tomllib.ijr
- `top` - tests/interp/await_chain.ijr
- `traceback_cause_marker` - libraries/traceback/traceback.ijr
- `traceback_context_marker` - libraries/traceback/traceback.ijr
- `traceback_format_chain` - libraries/traceback/traceback.ijr
- `traceback_format_exc` - libraries/traceback/traceback.ijr
- `traceback_format_exception` - libraries/traceback/traceback.ijr
- `traceback_format_exception_only` - libraries/traceback/traceback.ijr
- `traceback_format_frame` - libraries/traceback/traceback.ijr
- `traceback_format_frame_source` - libraries/traceback/traceback.ijr
- `traceback_format_list` - libraries/traceback/traceback.ijr
- `traceback_format_short` - libraries/traceback/traceback.ijr
- `traceback_format_stack` - libraries/traceback/traceback.ijr
- `traceback_frame_line` - libraries/traceback/traceback.ijr
- `traceback_frames_from_text` - libraries/traceback/traceback.ijr
- `traceback_print_exc` - libraries/traceback/traceback.ijr
- `traceback_print_exception` - libraries/traceback/traceback.ijr
- `traceback_print_stack` - libraries/traceback/traceback.ijr
- `traceback_print_tb` - libraries/traceback/traceback.ijr
- `traceback_source_line` - libraries/traceback/traceback.ijr
- `trim` - libraries/str/str.ijr
- `trim_left` - libraries/str/str.ijr
- `trim_right` - libraries/str/str.ijr
- `triple` - examples/generics.ijr
- `tuple_features` - tests/brute/brute.ijr
- `tw_is_space` - libraries/textwrap/textwrap.ijr
- `types` - libraries/tokenize/tokenize_test.ijr
- `typing_assert_type` - libraries/typing/typing.ijr
- `typing_cast` - libraries/typing/typing.ijr
- `typing_get_args` - libraries/typing/typing.ijr
- `typing_get_origin` - libraries/typing/typing.ijr
- `typing_is_union` - libraries/typing/typing.ijr
- `typing_make` - libraries/typing/typing.ijr
- `typing_str` - libraries/typing/typing.ijr
- `typing_union` - libraries/typing/typing.ijr
- `unescape` - libraries/html/html.ijr
- `uniform` - libraries/random/random.ijr
- `union_features` - tests/brute/brute.ijr
- `union_pos_features` - tests/brute/brute.ijr
- `union_take` - tests/brute/brute.ijr
- `union_take2` - tests/brute/brute.ijr
- `url_encode` - libraries/urllib/urllib.ijr
- `url_hexdigit` - libraries/urllib/urllib.ijr
- `url_hexval` - libraries/urllib/urllib.ijr
- `url_join` - libraries/urllib/urllib.ijr
- `url_normpath` - libraries/urllib/urllib.ijr
- `url_parse` - libraries/urllib/urllib.ijr
- `url_parse_qsl` - libraries/urllib/urllib.ijr
- `url_path_segments` - libraries/urllib/urllib.ijr
- `url_query_get` - libraries/urllib/urllib.ijr
- `url_quote` - libraries/urllib/urllib.ijr
- `url_quote_plus` - libraries/urllib/urllib.ijr
- `url_splitext` - libraries/urllib/urllib.ijr
- `url_unparse` - libraries/urllib/urllib.ijr
- `url_unquote` - libraries/urllib/urllib.ijr
- `url_unquote_plus` - libraries/urllib/urllib.ijr
- `url_unreserved` - libraries/urllib/urllib.ijr
- `urlsafe_alphabet` - libraries/base64/base64.ijr
- `urlsafe_b64decode` - libraries/base64/base64.ijr
- `urlsafe_b64encode` - libraries/base64/base64.ijr
- `use_identity` - tests/brute/brute.ijr
- `use_text` - tests/interp/await_user.ijr
- `uuid4` - libraries/uuid/uuid.ijr
- `uuid_NAMESPACE_DNS` - libraries/uuid/uuid.ijr
- `uuid_NAMESPACE_OID` - libraries/uuid/uuid.ijr
- `uuid_NAMESPACE_URL` - libraries/uuid/uuid.ijr
- `uuid_NAMESPACE_X500` - libraries/uuid/uuid.ijr
- `uuid_RESERVED_FUTURE` - libraries/uuid/uuid.ijr
- `uuid_RESERVED_MICROSOFT` - libraries/uuid/uuid.ijr
- `uuid_RESERVED_NCS` - libraries/uuid/uuid.ijr
- `uuid_RFC_4122` - libraries/uuid/uuid.ijr
- `uuid_bytes` - libraries/uuid/uuid.ijr
- `uuid_bytes_le` - libraries/uuid/uuid.ijr
- `uuid_from_bytes` - libraries/uuid/uuid.ijr
- `uuid_from_bytes_le` - libraries/uuid/uuid.ijr
- `uuid_from_hash` - libraries/uuid/uuid.ijr
- `uuid_from_str` - libraries/uuid/uuid.ijr
- `uuid_hex` - libraries/uuid/uuid.ijr
- `uuid_hex_value` - libraries/uuid/uuid.ijr
- `uuid_hexstr` - libraries/uuid/uuid.ijr
- `uuid_is_hex` - libraries/uuid/uuid.ijr
- `uuid_max` - libraries/uuid/uuid.ijr
- `uuid_nil` - libraries/uuid/uuid.ijr
- `uuid_parse_int` - libraries/uuid/uuid.ijr
- `uuid_push_u16` - libraries/uuid/uuid.ijr
- `uuid_push_u32` - libraries/uuid/uuid.ijr
- `uuid_str` - libraries/uuid/uuid.ijr
- `uuid_u16` - libraries/uuid/uuid.ijr
- `uuid_u32` - libraries/uuid/uuid.ijr
- `uuid_urn` - libraries/uuid/uuid.ijr
- `uuid_valid_str` - libraries/uuid/uuid.ijr
- `uuid_variant` - libraries/uuid/uuid.ijr
- `uuid_version` - libraries/uuid/uuid.ijr
- `value_generic_features` - tests/brute/brute.ijr
- `variadic_features` - tests/brute/brute.ijr
- `variance` - libraries/statistics/statistics.ijr
- `vget` - tests/brute/brute.ijr, tests/interp/template_call.ijr
- `vsum` - tests/brute/brute.ijr
- `warnings_actions` - libraries/warnings/warnings.ijr
- `warnings_getaction` - libraries/warnings/warnings.ijr
- `warnings_lower` - libraries/warnings/warnings.ijr
- `warnings_prefix` - libraries/warnings/warnings.ijr
- `wave_WAVE_FORMAT_EXTENSIBLE` - libraries/wave/wave.ijr
- `wave_WAVE_FORMAT_PCM` - libraries/wave/wave.ijr
- `wave_build` - libraries/wave/wave.ijr
- `wave_parse` - libraries/wave/wave.ijr
- `wave_push_tag` - libraries/wave/wave.ijr
- `wave_push_u16` - libraries/wave/wave.ijr
- `wave_push_u32` - libraries/wave/wave.ijr
- `wave_tag` - libraries/wave/wave.ijr
- `wave_u16` - libraries/wave/wave.ijr
- `wave_u32` - libraries/wave/wave.ijr
- `web_accept_loop` - libraries/web/web.ijr
- `web_add32` - libraries/web/web.ijr
- `web_allowed` - libraries/web/web.ijr
- `web_alpn_selected` - libraries/web/web.ijr
- `web_base64_encode` - libraries/web/web.ijr
- `web_base64url` - libraries/web/web.ijr
- `web_before` - libraries/web/web.ijr
- `web_bind` - libraries/web/web.ijr
- `web_byte_at` - libraries/web/web.ijr
- `web_byte_str` - libraries/web/web.ijr
- `web_bytes` - libraries/web/web.ijr
- `web_chunk` - libraries/web/web.ijr
- `web_chunk_end` - libraries/web/web.ijr
- `web_chunked` - libraries/web/web.ijr
- `web_chunked_scan` - libraries/web/web.ijr
- `web_close` - libraries/web/web.ijr
- `web_connect_client` - libraries/web/web.ijr
- `web_constant_eq` - libraries/web/web.ijr
- `web_contains_str` - libraries/web/web.ijr
- `web_content_length` - libraries/web/web.ijr
- `web_cookie` - libraries/web/web.ijr
- `web_cookie_decode` - libraries/web/web.ijr
- `web_cookie_encode` - libraries/web/web.ijr
- `web_cookie_header` - libraries/web/web.ijr
- `web_dechunk` - libraries/web/web.ijr
- `web_delete_cookie` - libraries/web/web.ijr
- `web_dispatch` - libraries/web/web.ijr
- `web_ends_with` - libraries/web/web.ijr
- `web_find` - libraries/web/web.ijr
- `web_find_from` - libraries/web/web.ijr
- `web_format_head` - libraries/web/web.ijr
- `web_format_headers` - libraries/web/web.ijr
- `web_format_response` - libraries/web/web.ijr
- `web_h2_apply_headers` - libraries/web/web.ijr
- `web_h2_apply_priority` - libraries/web/web.ijr
- `web_h2_credit` - libraries/web/web.ijr
- `web_h2_drain` - libraries/web/web.ijr
- `web_h2_find` - libraries/web/web.ijr
- `web_h2_finish_headers` - libraries/web/web.ijr
- `web_h2_flush` - libraries/web/web.ijr
- `web_h2_frame` - libraries/web/web.ijr
- `web_h2_frame_len` - libraries/web/web.ijr
- `web_h2_goaway` - libraries/web/web.ijr
- `web_h2_header_block` - libraries/web/web.ijr
- `web_h2_parse` - libraries/web/web.ijr
- `web_h2_peer_streams` - libraries/web/web.ijr
- `web_h2_pick` - libraries/web/web.ijr
- `web_h2_priority_dep` - libraries/web/web.ijr
- `web_h2_priority_of` - libraries/web/web.ijr
- `web_h2_priority_weight` - libraries/web/web.ijr
- `web_h2_push` - libraries/web/web.ijr
- `web_h2_push_streams` - libraries/web/web.ijr
- `web_h2_read_frame` - libraries/web/web.ijr
- `web_h2_request` - libraries/web/web.ijr
- `web_h2_respond` - libraries/web/web.ijr
- `web_h2_send_response` - libraries/web/web.ijr
- `web_h2_serve_stream` - libraries/web/web.ijr
- `web_h2_step` - libraries/web/web.ijr
- `web_h2_stream` - libraries/web/web.ijr
- `web_h2_window` - libraries/web/web.ijr
- `web_handle` - libraries/web/web.ijr
- `web_handle_h2` - libraries/web/web.ijr
- `web_has_data` - libraries/web/web.ijr
- `web_header` - libraries/web/web.ijr
- `web_header_add` - libraries/web/web.ijr
- `web_header_param` - libraries/web/web.ijr
- `web_header_set` - libraries/web/web.ijr
- `web_hex_to_int` - libraries/web/web.ijr
- `web_hex_value` - libraries/web/web.ijr
- `web_hmac_sha1` - libraries/web/web.ijr
- `web_hpack_ctx_find` - libraries/web/web.ijr
- `web_hpack_ctx_name` - libraries/web/web.ijr
- `web_hpack_ctx_value` - libraries/web/web.ijr
- `web_hpack_decode` - libraries/web/web.ijr
- `web_hpack_decode_ctx` - libraries/web/web.ijr
- `web_hpack_decode_ctx_size` - libraries/web/web.ijr
- `web_hpack_encode_push` - libraries/web/web.ijr
- `web_hpack_encode_response` - libraries/web/web.ijr
- `web_hpack_encode_response_ctx` - libraries/web/web.ijr
- `web_hpack_evict` - libraries/web/web.ijr
- `web_hpack_fields` - libraries/web/web.ijr
- `web_hpack_fields_ctx` - libraries/web/web.ijr
- `web_hpack_indexed` - libraries/web/web.ijr
- `web_hpack_insert` - libraries/web/web.ijr
- `web_hpack_int` - libraries/web/web.ijr
- `web_hpack_int_rest` - libraries/web/web.ijr
- `web_hpack_literal` - libraries/web/web.ijr
- `web_hpack_literal_inc` - libraries/web/web.ijr
- `web_hpack_literal_inc_name` - libraries/web/web.ijr
- `web_hpack_literal_name` - libraries/web/web.ijr
- `web_hpack_name_index` - libraries/web/web.ijr
- `web_hpack_resize` - libraries/web/web.ijr
- `web_hpack_set_limit` - libraries/web/web.ijr
- `web_hpack_size_update` - libraries/web/web.ijr
- `web_hpack_static_name` - libraries/web/web.ijr
- `web_hpack_static_value` - libraries/web/web.ijr
- `web_hpack_status_index` - libraries/web/web.ijr
- `web_hpack_str` - libraries/web/web.ijr
- `web_hpack_string` - libraries/web/web.ijr
- `web_hpack_string_best` - libraries/web/web.ijr
- `web_hpack_string_huff` - libraries/web/web.ijr
- `web_html_escape` - libraries/web/web.ijr
- `web_huff_codes` - libraries/web/web.ijr
- `web_huff_lens` - libraries/web/web.ijr
- `web_huffman_decode` - libraries/web/web.ijr
- `web_huffman_encode` - libraries/web/web.ijr
- `web_is_chunked` - libraries/web/web.ijr
- `web_is_websocket` - libraries/web/web.ijr
- `web_join` - libraries/web/web.ijr
- `web_json` - libraries/web/web.ijr
- `web_keep_alive` - libraries/web/web.ijr
- `web_lower` - libraries/web/web.ijr
- `web_match` - libraries/web/web.ijr
- `web_multipart_boundary` - libraries/web/web.ijr
- `web_multipart_file` - libraries/web/web.ijr
- `web_multipart_parse` - libraries/web/web.ijr
- `web_multipart_part` - libraries/web/web.ijr
- `web_multipart_parts` - libraries/web/web.ijr
- `web_normalize_path` - libraries/web/web.ijr
- `web_pad` - libraries/web/web.ijr
- `web_param` - libraries/web/web.ijr
- `web_parse_cookies` - libraries/web/web.ijr
- `web_parse_request` - libraries/web/web.ijr
- `web_push_route` - libraries/web/web.ijr
- `web_query_param` - libraries/web/web.ijr
- `web_read_request` - libraries/web/web.ijr
- `web_read_until` - libraries/web/web.ijr
- `web_reason` - libraries/web/web.ijr
- `web_recv_exact` - libraries/web/web.ijr
- `web_recv_str` - libraries/web/web.ijr
- `web_render` - libraries/web/web.ijr
- `web_render_list` - libraries/web/web.ijr
- `web_render_scope` - libraries/web/web.ijr
- `web_render_vars` - libraries/web/web.ijr
- `web_replace` - libraries/web/web.ijr
- `web_request_end` - libraries/web/web.ijr
- `web_response_header` - libraries/web/web.ijr
- `web_rotl` - libraries/web/web.ijr
- `web_route` - libraries/web/web.ijr
- `web_route_count` - libraries/web/web.ijr
- `web_route_find` - libraries/web/web.ijr
- `web_run` - libraries/web/web.ijr
- `web_run_n` - libraries/web/web.ijr
- `web_send` - libraries/web/web.ijr
- `web_session` - libraries/web/web.ijr
- `web_session_clear` - libraries/web/web.ijr
- `web_session_cookie` - libraries/web/web.ijr
- `web_session_cookie_opts` - libraries/web/web.ijr
- `web_session_get` - libraries/web/web.ijr
- `web_session_remove` - libraries/web/web.ijr
- `web_session_set` - libraries/web/web.ijr
- `web_session_value` - libraries/web/web.ijr
- `web_set_cookie` - libraries/web/web.ijr
- `web_set_cookie_opts` - libraries/web/web.ijr
- `web_sha1` - libraries/web/web.ijr
- `web_sockaddr` - libraries/web/web.ijr
- `web_split` - libraries/web/web.ijr
- `web_split_authority` - libraries/web/web.ijr
- `web_split_ws` - libraries/web/web.ijr
- `web_starts_with` - libraries/web/web.ijr
- `web_status` - libraries/web/web.ijr
- `web_stop` - libraries/web/web.ijr
- `web_template_child` - libraries/web/web.ijr
- `web_template_endfor` - libraries/web/web.ijr
- `web_template_get` - libraries/web/web.ijr
- `web_template_items` - libraries/web/web.ijr
- `web_template_list` - libraries/web/web.ijr
- `web_template_set` - libraries/web/web.ijr
- `web_text` - libraries/web/web.ijr
- `web_tls_accept` - libraries/web/web.ijr
- `web_tls_ctx` - libraries/web/web.ijr
- `web_to_int` - libraries/web/web.ijr
- `web_trim` - libraries/web/web.ijr
- `web_tunnel` - libraries/web/web.ijr
- `web_tunnel_connect` - libraries/web/web.ijr
- `web_tunnel_route` - libraries/web/web.ijr
- `web_tunnel_route_find` - libraries/web/web.ijr
- `web_upper` - libraries/web/web.ijr
- `web_url_decode` - libraries/web/web.ijr
- `web_url_encode` - libraries/web/web.ijr
- `web_word` - libraries/web/web.ijr
- `web_ws_accept_key` - libraries/web/web.ijr
- `web_ws_client_frame` - libraries/web/web.ijr
- `web_ws_close` - libraries/web/web.ijr
- `web_ws_connect` - libraries/web/web.ijr
- `web_ws_connect_protocols` - libraries/web/web.ijr
- `web_ws_fill` - libraries/web/web.ijr
- `web_ws_find` - libraries/web/web.ijr
- `web_ws_frame` - libraries/web/web.ijr
- `web_ws_frame_len` - libraries/web/web.ijr
- `web_ws_handshake` - libraries/web/web.ijr
- `web_ws_header_len` - libraries/web/web.ijr
- `web_ws_key` - libraries/web/web.ijr
- `web_ws_mask` - libraries/web/web.ijr
- `web_ws_offers_deflate` - libraries/web/web.ijr
- `web_ws_parse` - libraries/web/web.ijr
- `web_ws_payload_len` - libraries/web/web.ijr
- `web_ws_pick_protocol` - libraries/web/web.ijr
- `web_ws_read` - libraries/web/web.ijr
- `web_ws_read_raw` - libraries/web/web.ijr
- `web_ws_route` - libraries/web/web.ijr
- `web_ws_route_protocols` - libraries/web/web.ijr
- `web_ws_send` - libraries/web/web.ijr
- `web_ws_send_text` - libraries/web/web.ijr
- `web_ws_serve` - libraries/web/web.ijr
- `web_ws_url` - libraries/web/web.ijr
- `web_xor_byte` - libraries/web/web.ijr
- `weekday` - libraries/calendar/calendar.ijr
- `with_nul` - libraries/gettext/gettext_test.ijr
- `words` - libraries/textwrap/textwrap.ijr
- `work` - tests/interp/await_user.ijr
- `wrap` - libraries/textwrap/textwrap.ijr
- `wsgiref_build_response` - libraries/wsgiref/wsgiref.ijr
- `wsgiref_demo_app` - libraries/wsgiref/wsgiref.ijr
- `wsgiref_formatparam` - libraries/wsgiref/wsgiref.ijr
- `wsgiref_has_special` - libraries/wsgiref/wsgiref.ijr
- `wsgiref_lower` - libraries/wsgiref/wsgiref.ijr
- `wsgiref_normpath` - libraries/wsgiref/wsgiref.ijr
- `wsgiref_parse_request` - libraries/wsgiref/wsgiref.ijr
- `wsgiref_recv` - libraries/wsgiref/wsgiref.ijr
- `wsgiref_replace` - libraries/wsgiref/wsgiref.ijr
- `wsgiref_send` - libraries/wsgiref/wsgiref.ijr
- `wsgiref_serve` - libraries/wsgiref/wsgiref.ijr
- `wsgiref_serve_one` - libraries/wsgiref/wsgiref.ijr
- `wsgiref_server_accept` - libraries/wsgiref/wsgiref.ijr
- `wsgiref_server_bind` - libraries/wsgiref/wsgiref.ijr
- `wsgiref_server_close` - libraries/wsgiref/wsgiref.ijr
- `wsgiref_sockaddr` - libraries/wsgiref/wsgiref.ijr
- `wsgiref_split_lines` - libraries/wsgiref/wsgiref.ijr
- `wsgiref_split_on` - libraries/wsgiref/wsgiref.ijr
- `wsgiref_split_spaces` - libraries/wsgiref/wsgiref.ijr
- `wsgiref_trim` - libraries/wsgiref/wsgiref.ijr
- `wsgiref_tspecials` - libraries/wsgiref/wsgiref.ijr
- `wsgiref_util_application_uri` - libraries/wsgiref/wsgiref.ijr
- `wsgiref_util_guess_scheme` - libraries/wsgiref/wsgiref.ijr
- `wsgiref_util_is_hop_by_hop` - libraries/wsgiref/wsgiref.ijr
- `wsgiref_util_request_uri` - libraries/wsgiref/wsgiref.ijr
- `wsgiref_util_setup_testing_defaults` - libraries/wsgiref/wsgiref.ijr
- `wsgiref_util_shift_path_info` - libraries/wsgiref/wsgiref.ijr
- `xml_ATTRIBUTE_NODE` - libraries/xml/xml.ijr
- `xml_CDATA_SECTION_NODE` - libraries/xml/xml.ijr
- `xml_COMMENT_NODE` - libraries/xml/xml.ijr
- `xml_DOCUMENT_FRAGMENT_NODE` - libraries/xml/xml.ijr
- `xml_DOCUMENT_NODE` - libraries/xml/xml.ijr
- `xml_DOCUMENT_TYPE_NODE` - libraries/xml/xml.ijr
- `xml_DOMSTRING_SIZE_ERR` - libraries/xml/xml.ijr
- `xml_ELEMENT_NODE` - libraries/xml/xml.ijr
- `xml_EMPTY_NAMESPACE` - libraries/xml/xml.ijr
- `xml_EMPTY_PREFIX` - libraries/xml/xml.ijr
- `xml_ENTITY_NODE` - libraries/xml/xml.ijr
- `xml_ENTITY_REFERENCE_NODE` - libraries/xml/xml.ijr
- `xml_FILTER_ACCEPT` - libraries/xml/xml.ijr
- `xml_FILTER_REJECT` - libraries/xml/xml.ijr
- `xml_FILTER_SKIP` - libraries/xml/xml.ijr
- `xml_HIERARCHY_REQUEST_ERR` - libraries/xml/xml.ijr
- `xml_INDEX_SIZE_ERR` - libraries/xml/xml.ijr
- `xml_INUSE_ATTRIBUTE_ERR` - libraries/xml/xml.ijr
- `xml_INVALID_ACCESS_ERR` - libraries/xml/xml.ijr
- `xml_INVALID_CHARACTER_ERR` - libraries/xml/xml.ijr
- `xml_INVALID_MODIFICATION_ERR` - libraries/xml/xml.ijr
- `xml_INVALID_STATE_ERR` - libraries/xml/xml.ijr
- `xml_NAMESPACE_ERR` - libraries/xml/xml.ijr
- `xml_NODE_CLONED` - libraries/xml/xml.ijr
- `xml_NODE_DELETED` - libraries/xml/xml.ijr
- `xml_NODE_IMPORTED` - libraries/xml/xml.ijr
- `xml_NODE_RENAMED` - libraries/xml/xml.ijr
- `xml_NOTATION_NODE` - libraries/xml/xml.ijr
- `xml_NOT_FOUND_ERR` - libraries/xml/xml.ijr
- `xml_NOT_SUPPORTED_ERR` - libraries/xml/xml.ijr
- `xml_NO_DATA_ALLOWED_ERR` - libraries/xml/xml.ijr
- `xml_NO_MODIFICATION_ALLOWED_ERR` - libraries/xml/xml.ijr
- `xml_PROCESSING_INSTRUCTION_NODE` - libraries/xml/xml.ijr
- `xml_SHOW_ALL` - libraries/xml/xml.ijr
- `xml_SHOW_ATTRIBUTE` - libraries/xml/xml.ijr
- `xml_SHOW_ELEMENT` - libraries/xml/xml.ijr
- `xml_SHOW_TEXT` - libraries/xml/xml.ijr
- `xml_SYNTAX_ERR` - libraries/xml/xml.ijr
- `xml_TEXT_NODE` - libraries/xml/xml.ijr
- `xml_VALIDATION_ERR` - libraries/xml/xml.ijr
- `xml_WRONG_DOCUMENT_ERR` - libraries/xml/xml.ijr
- `xml_XHTML_NAMESPACE` - libraries/xml/xml.ijr
- `xml_XMLNS_NAMESPACE` - libraries/xml/xml.ijr
- `xml_XML_NAMESPACE` - libraries/xml/xml.ijr
- `xml_escape` - libraries/xml/xml.ijr
- `xml_escape_entities` - libraries/xml/xml.ijr
- `xml_join_qname` - libraries/xml/xml.ijr
- `xml_quoteattr` - libraries/xml/xml.ijr
- `xml_replace` - libraries/xml/xml.ijr
- `xml_split_arg` - libraries/xml/xml.ijr
- `xml_split_qname` - libraries/xml/xml.ijr
- `xml_trim` - libraries/xml/xml.ijr
- `xml_unescape` - libraries/xml/xml.ijr
- `xml_unescape_entities` - libraries/xml/xml.ijr
- `xml_unescape_full` - libraries/xml/xml.ijr
- `xml_unquote_val` - libraries/xml/xml.ijr
- `yiq_to_rgb` - libraries/colorsys/colorsys.ijr
- `zero` - tests/brute/brute.ijr
- `zeros` - sdk/ai_1k.ijr
- `zip_ZIP_BZIP2` - libraries/zipfile/zipfile.ijr
- `zip_ZIP_DEFLATED` - libraries/zipfile/zipfile.ijr
- `zip_ZIP_LZMA` - libraries/zipfile/zipfile.ijr
- `zip_ZIP_STORED` - libraries/zipfile/zipfile.ijr
- `zip_append` - libraries/zipfile/zipfile.ijr
- `zip_build` - libraries/zipfile/zipfile.ijr
- `zip_bytes_to_str` - libraries/zipfile/zipfile.ijr
- `zip_crc32` - libraries/zipfile/zipfile.ijr
- `zip_decode_dos` - libraries/zipfile/zipfile.ijr
- `zip_default_date` - libraries/zipfile/zipfile.ijr
- `zip_dos_date` - libraries/zipfile/zipfile.ijr
- `zip_dos_time` - libraries/zipfile/zipfile.ijr
- `zip_find_end` - libraries/zipfile/zipfile.ijr
- `zip_index` - libraries/zipfile/zipfile.ijr
- `zip_is_zipfile` - libraries/zipfile/zipfile.ijr
- `zip_parse` - libraries/zipfile/zipfile.ijr
- `zip_push_u16` - libraries/zipfile/zipfile.ijr
- `zip_push_u32` - libraries/zipfile/zipfile.ijr
- `zip_read` - libraries/zipfile/zipfile.ijr
- `zip_read_entry` - libraries/zipfile/zipfile.ijr
- `zip_slice` - libraries/zipfile/zipfile.ijr
- `zip_str_to_bytes` - libraries/zipfile/zipfile.ijr
- `zip_u16` - libraries/zipfile/zipfile.ijr
- `zip_u32` - libraries/zipfile/zipfile.ijr
