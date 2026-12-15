# Control without compromise

Ijr++ should be the union of C, C++ and assembly - every capability of those
three, in human syntax, with nothing slower or less controllable because it is
easier to read.

## The contract

These five rules decide every feature question for the language:

1. **Easy by default, exact on demand.** The readable form is the default;
   the exact form is always reachable (a type, a sigil, an attribute).
2. **Zero-cost or not done.** An abstraction ships only when it compiles to
   code as good as the hand-written equivalent. `ijr-compile --emit-gpu`
   (and the generated C++) is the judge, not the syntax.
3. **Nothing hidden.** Every abstraction can be inspected: the C++ and the
   GPU ISA are compiler output you can read.
4. **Every abstraction has an escape hatch.** If a high-level feature can't
   express what you need, a lower-level construct takes over - and both
   compose in the same function.
5. **Native syntax only.** A new capability is expressed in Ijr++ (a `$`
   sigil, a keyword, a type) - never by pasting another language into a file.

## Where Ijr++ stands

### C pillar

| capability | status |
|---|---|
| manual memory: `new`, `delete`, `alloc` | have |
| pointers, `*p`, `p->&m`, `&x` | have (arithmetic on array-element pointers: `p + n`, `p[i]`, `p - q`; the interpreter bounds-checks) |
| unions | have (`data`) |
| structs | have (classes) |
| `volatile` memory (MMIO, rings) | have (`$volatile`) |
| fixed-width integers, big integers | have (`b'8..64`, `IjrBig`) |
| function pointers | have (`func(int) -> int`) |
| variadic user functions | planned |
| bitfields | done (`$bits(n)` on fields) |
| atomics, fences | done (`$atomic x += n`, `$fence[(order)]`) |
| `restrict` / noalias | planned (`$restrict`) |
| alignment, packing, offsetof | done (`$align(n)` on classes/fields, `$packed`, `sizeof`/`alignof`/`offsetof`) |
| `goto` / computed goto | planned (`$goto`) |
| preprocessor | replaced by modules (by design) |
| `setjmp`/`longjmp` | replaced by error values (by design) |

### C++ pillar

| capability | status |
|---|---|
| classes, inheritance | have |
| generics / templates | have (`temp@type[T]`) |
| operator overloading | have |
| lambdas, closures | have |
| default arguments, named returns | have |
| namespaces (`::`), modules | have (import cycle support planned) |
| exceptions | replaced by error values (`@ERROR`, `@Risk Try/Except`) |
| RAII, destructors | planned (`defer`, destructors) |
| move semantics | planned (`$move`) |
| compile-time evaluation | planned (`$comptime`) |
| smart pointers | planned (`shared[T]`, `unique[T]`) |
| virtual dispatch polish | verify + planned |

### Assembly pillar

| capability | status |
|---|---|
| exact GPU instructions | have (`$kernel` lowers to GCN ISA) |
| bit-level operations | have (`& | ^ ~ << >>`, `b'` widths) |
| intrinsics / exact CPU instructions | planned (`$insn("...", ...)` mapped per backend) |
| sections, linkage, exports | done (`$section("...")`, `$export` = C linkage + default visibility) |
| calling conventions, naked functions | done (`$cc(...)`, `$naked`) |
| memory / execution fences | done (`$fence[(acquire\|release\|acq_rel\|seq_cst)]`) |
| direct syscalls | done (`$syscall(n, args...)`, raw `syscall` on x86-64 Linux) |
| register-aware code | via `$kernel` lowering today |

## The route

Phases are ordered by what unblocks the most real work (IjrSDK first).

**P1 - first-class functions.** `func(...) -> T` types, lambdas, named
functions as values, function values in arrays and fields. *Started: the type
and both backends work (tests/grammar/funcref.ijr).* Enables backend
registration in IjrSDK and callbacks everywhere.

**P2 - memory and layout control.** Pointer arithmetic and casts, `$align`,
`$packed`, `alignof`/`offsetof`, bitfields, `$section`, `$export`. This is
what drivers, allocators and binary formats need. *Done: `$align(n)`,
`$packed`, `$bits(n)` bitfields, `sizeof`/`alignof`/`offsetof`,
`$section("...")` and `$export` (tests/grammar/layout.ijr, section.ijr,
export.ijr).*

**P3 - concurrency and hardware.** `$atomic` operations, `$fence`, `$thread`,
direct `$syscall`. The primitive set an OS or driver needs. *Done:
`$atomic x += n`, `$fence[(order)]`, `$thread t = f(args)` / `$join t`
(std::thread; the interpreter runs it synchronously), and
`$syscall(n, args...)` (raw `syscall` on x86-64 Linux, libc elsewhere).*

**P4 - exact instruction control.** `$insn` intrinsics with a per-backend
mapping (CPU: C++ intrinsic / builtin; GPU: ISA dword), naked functions,
calling conventions. The assembly pillar, in Ijr syntax. *Done: `$insn`
with popcnt, clz, ctz, bswap, pause, nop, rdtsc (CPU builtins; the
interpreter emulates them). Inside `$kernel`s, popcnt/clz/ctz lower to
GCN ISA (`v_bcnt_u32_b32`, `v_ffbh_u32` + 32, `v_ffbl_b32`).*

**P5 - meta and compile time.** `$comptime` blocks and values, richer
generics (value templates exist), reflection over types. *Started:
`$comptime T x = e` declarations are `constexpr` on the compiled backend,
`$comptime if` is `if constexpr` (the branch is resolved at compile time),
and `$typename(T)` gives a type's Ijr name as a string. Generic
constraints `where T: Base` are enforced by a `static_assert` in the
compiled backend and a runtime check in the interpreter.*

**P6 - ABI and ecosystem.** Import cycles, header interop polish, stable ABI
for the runtime, package catalog growth (the Python 3.14 stdlib port).
*Import cycles done: mutual imports merge into one program
(tests/module/cycle_*).*

## The rule for every change

When a feature lands, three things land with it:

1. a test that the easy form and the exact form agree,
2. a check that the emitted C++/ISA is not worse than the manual version,
3. a line in LANG.md saying where the escape hatch is.
