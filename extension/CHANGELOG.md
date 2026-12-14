# Changelog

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
