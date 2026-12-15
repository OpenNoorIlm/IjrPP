# The Ijr++ Language

Everything about Ijr++ in one place: the syntax, the standard snippets, how to
compile, and the tools that ship with it.

Ijr++ is a small, statically typed language that transpiles to C++17. The
compiler is `ijr-parse` (also installed as `ijr-compile`): it parses `.ijr`
sources, resolves imports, checks them, emits C++, and `g++` turns that into a
native binary. Because the output is ordinary C++, Ijr++ programs can include
and call C and C++ headers, Qt classes, and the standard library directly.

- Version: see [`VERSION`](VERSION)
- License: GPL-3.0 (see [`LICENSE`](LICENSE))
- Reference index: this file, the [README](README.md), [`docs/runtime.md`](docs/runtime.md)

---

## 1. Getting Ijr++

Build from source:

```sh
make          # ./ijr-parse and the ./ijr-compile symlink
make jip      # the package manager
```

Or install with the Ijr-Installer:

```sh
./ijr-installer                      # GUI (Install / Update / Remove)
source ~/IjrPP/env.sh                 # afterwards, to get ijr/jip on PATH
```

Prebuilt binaries are on the GitHub releases page.

---

## 2. Hello, world

Create `hello.ijr`:

```ijr
func main() -> int:
    printl("Hello, Ijr++!")
    return 0
```

Compile and run:

```sh
./ijr-compile hello.ijr     # produces ./hello
./hello
```

`main` is the entry point. It may also take the command-line arguments:

```ijr
func main(args : array[str]) -> int:
    for a in args:
        printl(a)
    return args.size()
```

which becomes a real `int main(int argc, char** argv)` in C++.

---

## 3. Program anatomy

- Blocks are indentation-based (spaces). A line ending in `:` opens a block.
- Comments start with a backtick and run to the end of the line:

      ` this is a comment
      x := 1   ` and so is this

  `#` is **not** a comment (`#error` is a sigil).
- Statements are one per line. There is no `;` statement separator and
  expressions cannot continue on the next line.
- A program is a sequence of top-level declarations: `import`, `using`,
  `include`, `class`, `data`, `ERROR class`, `func`, plus statements only
  inside functions.
- Top-level code does not run by itself; put it in `main` (or any function).

A `.ijr` file can also be a library: just declarations, no `main`. A `.rsijr`
file is a testbench: it imports a library and asserts things (see §19).

Keywords are reserved, including `from`, `to` is not, `new`, `in` is not,
`self`, `ref`, `out`, `signal`, `emit`, `property`, `include`, `simd`,
`array`, `alloc`, `free`, `delete`, `Risk`, `Try`, `Except`, `call`, `not`,
`and`, `or`, `break`, `continue`, `import`, `using`, `class`, `data`, `func`,
`return`, `for`, `while`, `if`, `else`, `inherits`, `static`, `scoped`,
`Public`, `Private`, `Protected`, `Custom`, `FLOAT`, `INT`, `BOOL`, `ERROR`.

---

## 4. Values and types

| Ijr++ | Meaning | C++ |
|---|---|---|
| `int` | integer | `int` |
| `float` | floating point | `float`/`double` |
| `str` | text | `std::string` |
| `bool` | `true` / `false` | `bool` |
| `void`, `nothing` | no value | `void` |
| `T*` | pointer | `T*` |
| `array[T]` | growable array | `std::vector<T>` |
| `Foo[int, str]` | generic | `Foo<int, std::string>` |
| `int\|str` | type union | `ijr::Dyn` |
| `Dyn` | dynamic value | `ijr::Dyn` |
| `Any` | anything | `ijr::Any` |
| `IjrBig` | arbitrary-width integer | `ijr::IjrBig` |
| `SIMD::T` | SIMD lane vector | `ijr::SIMD<T>` |
| `func(int) -> int` | function value | `std::function<int(int)>` |
| `const T`, `unsigned int`, `long long`, `char**` | C-style type words | the same C++ type |

Literals: `42`, `3.14`, `"text"`, `f"text {expr}"`, `true`, `false`, `null`.

C type words work anywhere a type does, in any C order, with multiple
pointer levels: `const unsigned char*`, `unsigned long long`, `signed short`,
`char**`. The leading words are qualifiers and the last word is the base
type. This lets an Ijr function name an exact C parameter type (no cast):
`func len(const char*(s)) -> int: return int(strlen(s))`
(`tests/grammar/c_types.ijr`). In a declaration, `Type(name)` works for
these too - useful when the type ends in `*`:
`const unsigned char*(raw) = sqlite3_column_text(stmt, 0)`.

Fixed-width numbers use the `$b'` sigil after a value:

```ijr
func main() -> int:
    a := 3 b'8          ` int8_t
    b := 300 b'64       ` int64_t
    c := 1 b'IDK        ` arbitrary-width IjrBig
    printl(a, " ", b, " ", c)
    return 0
```

Function values are first class: lambdas and named functions can be stored,
passed and returned:

```ijr
func Apply(int(n), f: func(int) -> int) -> int:
    return f(n)

func main() -> int:
    func(int) -> int twice = |x| x * 2
    array[func(int) -> int] fs = [twice]
    return Apply(3, fs[0])
```

`Dyn` is a variant of `int`, `double`, `std::string` and `bool`; it supports
`+ - * / %`, comparisons and `str()`. `Any` wraps `std::any` and can hold any
type, including your classes.

Type unions are allowed in return types, variables, parameters, fields,
properties and generic arguments. At runtime they are `Dyn`:

```ijr
func pick(bool(flag)) -> int|str:
    if flag:
        return 7
    return "seven"

func main() -> int:
    Dyn a = pick(true)
    Dyn b = pick(false)
    printl(a, " ", b)
    return 0
```

---

## 5. Variables

```ijr
func main() -> int:
    a := 10              ` inferred
    b : int = 20         ` explicit
    int c = 30           ` type first
    int d                ` default-initialized
    scoped int e = 5     ` scoped (RAII) declaration
    ref int r = a        ` a reference
    r = 99
    $DYN x = 1           ` force Dyn
    $ANY y = "anything"  ` force Any
    $SIMD v := 7         ` SIMD binding (scalar broadcasts)
    $comptime int N = 4096  ` compile-time constant (constexpr)
    $comptime if N > 1024:  ` compile-time branch (if constexpr on the compiled backend)
        N = N / 2
    $volatile int reg = 0  ` volatile memory (MMIO, driver state)
    $volatile int* mmio = &reg
    $atomic reg += 1     ` lock-free read-modify-write (integer/pointer)
    $fence(acquire)      ` memory fence: acquire | release | acq_rel | seq_cst
    $thread t = Work(1)  ` start a thread running Work(1)
    $join t              ` wait for it
    int pid = $syscall(39)  ` direct kernel syscall (x86-64 Linux: getpid)
    int n = $insn(popcnt, 0xF0)  ` exact instruction: popcnt, clz, ctz, bswap, pause, nop, rdtsc
    str t = $typename(array[int])  ` reflection: the type's Ijr name ("array[int]")

    array[int] xs = [1, 2, 3]
    array[str] names = ["a", "b"]
    printl(a, " ", b, " ", c, " ", d, " ", e, " ", x, " ", y, " ", v[0])
    printl(xs.size(), " ", names[1])
    return 0
```

`$`-sigils in expressions:

```ijr
$kernel func laneid(ref array[float](c), int(i)) -> nothing:
    c[i] = float($lane)   ` wave64 lane id: the hardware lane on the GPU,
                          ` (i % 64) on the CPU/SIMD/interpreter
```

`$lane` needs a function with exactly one `int` index parameter.

Workgroup-shared memory and synchronisation:

```ijr
$kernel func reverse(array[float](a), ref array[float](c), int(i)) -> nothing:
    local[float] tile     ` workgroup-shared: LDS on the GPU
    tile.resize(64)
    tile[$lane] = a[i]
    barrier()             ` s_barrier on the GPU, no-op on the CPU
    c[i] = tile[63 - $lane]
```

On the CPU lanes run sequentially and `local[T]` is per-invocation scratch,
so cross-lane reads only see the default value; the GPU backend is where
lanes really exchange data.

`float($lane)` can also be a term in elementwise kernels
(`c[i] = a[i] + float($lane)`, `c[i] = a[i] * float($lane)`) - the GPU
lowering computes the lane id in a register instead of a constant.

Reassignment uses `=`; `+= -= *= /= %= &= |= ^= <<= >>=` update in place:

```ijr
func main() -> int:
    int n = 10
    n = n + 5
    n += 5               ` same as n = n + 5
    n *= 2
    n -= 1
    str s = "a"
    s += "bc"            ` str appends
    int flags = 1
    flags <<= 3          ` 8
    flags |= 1           ` 9
    printl(n, " ", s, " ", flags)
    return 0
```

The target is evaluated once, exactly like C++ compound assignment:
`a[next()] += 3` calls `next()` one time. It works on variables, fields,
indexes and pointer targets (`*p += 1`).

---

## 6. Operators

- Arithmetic: `+ - * / // %`
- Compound assignment: `+= -= *= /= %= &= |= ^= <<= >>=`
- Bitwise: `& | ^ ~ << >>` (on integers; `&` is also address-of in prefix position)
- Comparison: `== != < > <= >=`
- Logic: `and or not`
- Ternary: `cond ? a : b`
- Member access: `a.b`, pointer member access `p->&m`, dereference `*p`,
  address-of `&x`
- Indexing `a[i]`, calls `f(a, b)`, lambdas `|x| x * 2`
- Scoped names: `std::atoi`, `Qt::AlignCenter`, `QObject::connect`
- Array literals `[1, 2, 3]`, tuples `(a, b)`

`/` on integers is C++ integer division; `//` is the same. `%` is modulo,
for integers only: C++ has no floating-point `%`, so `7.0 % 4.0` is a compile
error in the compiled backend and a runtime error
(`modulo needs integer operands`) in the interpreter. A zero divisor is a
runtime error, not undefined behavior: `ijr::idiv`/`ijr::imod` throw, so an
`else` arm catches it (the interpreter reports `division by zero` /
`modulo by zero`).
`int` is 32-bit in both backends (compiled and interpreted): arithmetic
wraps two's-complement on overflow. The compiled backend passes `-fwrapv`
to g++ so this is guaranteed, not C++ undefined behavior
(`tests/grammar/int32.ijr` pins this; `IjrBig` is the arbitrary-width type).

---

## 7. Control flow

```ijr
func classify(int(n)) -> str:
    if n < 0:
        return "negative"
    else if n == 0:
        return "zero"
    else if n < 10:
        return "small"
    else:
        return "large"

func main() -> int:
    printl(classify(-5), " ", classify(0), " ", classify(5), " ", classify(50))

    int i = 0
    while i < 3:
        printl("while ", i)
        i = i + 1

    ` C-style for
    for (int j = 0; j < 3; j++):
        printl("for ", j)

    ` range-based for
    array[int] xs = [10, 20, 30]
    for x in xs:
        printl("in ", x)

    ` break / continue
    for (int k = 0; k < 10; k++):
        if k == 2:
            continue
        if k == 5:
            break
        printl("k ", k)

    ` ternary
    return i > 0 ? 0 : 1
```

Loop increment forms in the C-style header: `i++`, `i--`, `i**` (double),
`i+2`, `i-2`, `i*2`, `i//2`, and `i\2` (which means `i = 2 / i`).

---

## 8. Functions

```ijr
func add(int(a), int(b)) -> int:
    return a + b

func add2(a : int, b : int) -> int:
    return a + b

` expression body
func square(int(x)) -> int: x * x

func main() -> int:
    printl(add(1, 2), " ", add2(3, 4), " ", square(5))
    return 0
```

Parameter forms:

```ijr
func demo($const str(name), ref int(r), out int(o), int@(x, y), int(z = 5), int(rest)...) -> nothing:
    o = x + y + z
```

- `$const T(x)` -> `const T&`
- `ref T(x)` / `out T(x)` -> `T&`
- `T@(a, b)` -> grouped fields
- `T(x = expr)` -> default argument
- `T(xs)...` -> variadic tail, collected as `array[T]`, must be last

Multiple return values and destructuring:

```ijr
func divmod(int(a), int(b)) -> auto:
    int q = a / b
    int r = a - q * b
    return q, r

func main() -> int:
    (q, r) := divmod(17, 5)
    printl(q, " ", r)
    return 0
```

Named returns (a bare `return` yields them):

```ijr
func minmax(int(a), int(b)) -> (int(lo), int(hi)):
    if a < b:
        lo = a
        hi = b
    else:
        lo = b
        hi = a
    return

func main() -> int:
    (lo, hi) := minmax(4, 9)
    printl(lo, " ", hi)
    return 0
```

### Await and resumable functions

`await expr` waits for an awaitable handle to complete and yields its value.
Awaiting anything else yields it unchanged - most usefully `await f()` for a
call to an async function, which has already run and produced its value. A
function whose body contains `await` (directly, or in a lambda it calls) is
*resumable*: the interpreter keeps its stack alive across the wait instead of
restarting it.

```ijr
func later(int(n)) -> int:
    int x = await ijr::after(3, 42)   ` completes after 3 scheduler turns
    return x + n

func main() -> int:
    int v = await ijr::after(2, 40)
    printl(v, " ", later(1))
    return 0
```

- In the interpreter a resumable call runs on a fiber (a 512 KiB stack,
  two context switches per await); nested calls share that stack. A host that
  owns its event loop can drive a suspended program itself: the `CoopRun`
  returned by `Interpreter::runCooperative` exposes `step()` / `resume()`
  (and per-run `bindAwaitable()`), and several runs can be interleaved instead
  of blocking in `run()`.
- In compiled code `await` is a blocking wait, `ijr::await_wait(x)`, that pumps
  the runtime's await sources - except in a function that awaits directly and
  returns a scalar, which becomes a C++20 coroutine (`ijr::Task<T>`,
  `co_await`/`co_return`); such programs compile with `-std=c++20`. The
  awaitable runtime (`ijr::Awaitable<T>`,
  `ijr::AwaitSource`, `ijr::AwaitScheduler`) is part of the runtime ABI
  (`docs/runtime_abi.md`): a host such as Godot implements `poll()` or calls
  `complete()` from its event loop.
- Async propagation: a function that calls an async function for a value
  becomes async too (transitively), and inside a coroutine an unawaited async
  call is awaited at the call site, so even template contexts (`printl(f())`,
  `str(f())`, containers) work there. Propagation stops at `main`, handlers,
  lambdas, constructors/destructors and non-scalar returns; there an unawaited
  async call converts `Task<T>` to `T` at the call site. That works where a
  `T` is expected (declaration, assignment, arithmetic/comparison, argument,
  return, ternary, `await f()`), but not in templates that deduce a type,
  `auto`, or member access on the task. See `docs/await_design.md`.

---

## 9. Classes and objects

```ijr
Public class Animal(int(legs)):
    Public str name = "animal"
    Public func speak(child: self) -> str:
        return "..."

Public class Dog(inherits: Animal):
    Public func speak(child: self) -> str:
        return "woof"

func main() -> int:
    Dog d
    d.legs = 4
    d.name = "rex"
    printl(d.speak(), " ", d.name, " ", d.legs)
    return 0
```

- Class parameters become members (`int(legs)` -> `d.legs`).
- Methods take exactly one `child: self` parameter (skipped in C++: it becomes
  `this`); static methods take none.
- `inherits: A, B` supports multiple inheritance.
- Class values have C++ value semantics: a derived object stored in a
  base-typed variable, parameter, field, return or array is **sliced** - only
  the base part is copied - and a method call on it dispatches statically on
  the base class. There is no polymorphic container: to keep the derived
  behaviour, store a pointer (`Shape*`) or use the derived type.
- Constructors are `func InMySelf(child: self, ...)`, destructors
  `func Del(child: self)`, and `super()` calls the base implementation.
- Members can have access modifiers `Public`, `Private`, `Protected`,
  `Custom`; a class-level modifier sets the default.
- Static members: `Public static int total = 0`, `Public static func add(int(a), int(b)) -> int:`.
- Operator overloading: name a method `+`, `-`, `*`, `/`, `==`, `<`, `[]`, ...

```ijr
class Num():
    Public int v = 0
    Public func +(child: self, Num(other)) -> Num:
        Num r
        r.v = self.v + other.v
        return r

func main() -> int:
    Num a
    Num b
    a.v = 3
    b.v = 4
    Num c = a + b
    printl(c.v)
    return 0
```

### Properties

```ijr
class Pt:
    int _x
    property x: int get: return _x set(v): _x = v

func main() -> int:
    Pt p
    p.x = 17
    printl(p.x)
    return 0
```

### Signals

```ijr
class Btn:
    signal clicked: int
    func press(child: self, int(x)) -> nothing:
        emit clicked(x)

func main() -> int:
    Btn b
    int total = 0
    b.clicked.connect(|v| total = total + v)
    b.press(5)
    b.press(7)
    printl(total)          ` 12
    return 0
```

### `$` decorators

```ijr
$balloc class Config():
    Public int v = 0

$alloc class Registry():
    Public int n = 0

$move class Buffer():
    Public int size = 0
```

- `$balloc` - one instance, allocated at program start
- `$alloc` - lazy singleton; `$alloc(end="del")` deletes it at exit
- `$move` - emits default move constructor/assignment
- `$SIMD` - marks a class/function as SIMD-oriented
- `$packed` - no padding between class members (binary formats, hardware descriptors)
- `$align(N)` - align a class (whole object) or a field to N bytes (SIMD vectors, DMA, cache lines)
- `$bits(N)` - a bitfield of N bits; the declared type gives the signedness
  (an `int` 3-bit field holds -4..3), and the initializer is applied by the
  generated constructor
- `$section("name")` - place a function or static field in a linker section
- `$export` - C linkage and default visibility for a free function (a stable
  ABI surface, e.g. for dlsym or C callers)
- `$cc(sysv|ms|fast|std|cdecl)` - calling convention of a function
- `$naked` - no prologue/epilogue; the body must be instruction-only
  (`$insn`/`$syscall`) or the behavior is undefined

Layout queries are compile-time, matching the compiled representation:
`sizeof(T)`, `alignof(T)`, `offsetof(T, field)`.

```ijr
$packed class Header():
    Public int magic = 0
    Public bool flag = false

$align(64) class CacheLine():
    Public int value = 0
    $align(16) int vector = 0
```

Meta annotations such as `@inline`, `@nodiscard`, `@deprecated`, `@noexcept`,
`@pure`, `@constexpr` are accepted on declarations.

---

## 10. Error handling

```ijr
ERROR class Boom(int(code)) -> str:
    Public func InMySelf(child: self, int(code)) -> str:
        return f"boom {code}"

@Risk
Try func risky(int(code)) -> int:
    if code < 0:
        call @ERROR Boom(code)
    return code

func safe(int(code)) -> int:
    return risky(code) else (return -1)

func main() -> int:
    printl(safe(5), " ", safe(-1))
    return 0
```

- `ERROR class` declares an exception type (`inherits: Exception` by default,
  or `inherits: SomeBase`).
- `call @ERROR E(args)` throws it; `@Risk Try` marks the guarded function.
- `expr else (arm)` catches and runs the fallback arm.
- `#error` inside the arm is the caught error value.
- `@Risk Except` marks a handler function.

---

## 11. Lambdas and closures

```ijr
func main() -> int:
    dbl := |n| n * 2
    add := |a, b| a + b
    int base = 3
    bump := |v| v + base               ` captures base by reference
    blocklam := |x|: return x + 1      ` block body
    printl(dbl(5), " ", add(3, 4), " ", bump(1), " ", blocklam(41))
    return 0
```

Generated as C++ generic lambdas (`[&](auto ...)`).

---

## 12. Input and output

```ijr
func main() -> int:
    str name = inputl("name: ")          ` prompt + read a line
    int a = input_int("a = ")            ` read a line as int
    int b = input_int("b = ")
    float f = input_float("f = ")        ` read a line as float
    print("sum: ")                      ` no newline
    printl(a + b, " ", f, " ", name)     ` with newline
    return 0
```

- `input()` / `input(prompt)` - read one line as `str`
- `inputl(prompt)` - the labelled form (prompt printed first)
- `input_int(prompt)` / `input_float(prompt)` - read and convert (0 on bad input)
- `print(...)` / `printl(...)` - write values to stdout, variadic
- Conversions: `str(x)`, `int(x)`, `float(x)`, `bool(x)`, and `x.bits()`

Example session:

```sh
$ printf '2\n3\n' | ./input
a = b = a + b = 5
```

---

## 13. Pointers and memory

```ijr
class Pair(int(a), int(b)):
    Public func sum(child: self) -> int:
        return self.a + self.b

func main() -> int:
    Pair* p = new Pair()
    p->&a = 5
    p->&b = 7
    Pair copy = *p
    printl(copy.a, " ", copy.b, " ", copy.sum())
    delete p
    return 0
```

- `alloc(T)` allocates a `T`, with an `else` fallback: `alloc(T) else printl(#error)`
- `new T(args)` allocates and constructs
- `delete p` frees
- `p->&member` accesses a member through a pointer, `*p` dereferences
  (`p->member` is accepted too; `&` is optional)
- `null` is the null pointer

---

## 14. Modules and imports

```ijr
import ijr::math                 ` Ijr++ module (merged into the program)
import cpp::vector               ` C++ header: #include <vector>
import c::stdio <h>             ` C header: #include <stdio.h>
import c::sys::socket <h>       ` nested C header: #include <sys/socket.h>
include <sys/utsname.h>          ` any header, passed straight through
using @std                      ` namespace shortcut: using namespace std;
```

- `ijr::` modules are searched in `stdlib/`, `libs/ijr/`, the source
  directory, and installed packages. A module can live in a subdirectory:
  `import ijr::pkg::util` looks for `pkg/util.ijr`.
- `--module-path <dir>` adds extra module roots (repeatable): for
  `import ijr::X` each root tries `<dir>/X` and `<dir>/X/X`. This is how a
  project in another directory imports a module, e.g.
  `ijr-compile torch/torch_test.ijr --module-path .`.
- `cpp::` / `c::` imports become C++ includes. The path is joined with `/`,
  and `<h>` appends `.h`: `import c::sys::socket <h>` is
  `#include <sys/socket.h>`, while `import cpp::sys::socket` is
  `#include <sys/socket>` (a C++-style header). Use `c::... <h>` for C
  headers in subdirectories.
- `ext::` is a root for external bindings: `import ext::Qt` finds
  `bindings/Qt.ijrh` (or `Qt.ijrh`) next to the source and includes it as a
  quoted C++ header in the generated program.
- `include <header>` / `include "header"` at top level passes the include
  straight through to the generated C++ - use it to reach the standard
  library, Qt, and so on:
  
      include <QApplication>
      include <cstdio>
- `using @std` emits `using namespace std;`, so after
  `import cpp::vector` you can write `vector[int]` instead of
  `std::vector[int]`.
- Native sources can be imported as well:

      import asm::fast_add          ` fast_add.s (or .asm)
      import rust::mathlib          ` mathlib.rs
      import zig::helpers           ` helpers.zig
      import d::mathlib             ` mathlib.d
      import go::bridge             ` bridge.go

  The file is found with the same rules as Ijr modules: next to the source
  file first, then in every `--module-path` root (as `<root>/<file>.<ext>`).
  A nested import joins its components: `import rust::math::vec` looks for
  `math/vec.rs`. `import rust::vec.rs` and `import rust::vec <rs>` also work.
  A missing file reports the same `module not found: import ...` error and
  lists every path it tried.
- A native import is compiled and linked into the binary. The C ABI
  functions it exports are added to the generated C++ as `extern "C"`
  declarations, so Ijr calls them like ordinary functions:

      import rust::mathlib

      func main() -> int:
          int x = rust_add(2, 3)
          return x - 5

  - `asm`: `.s` / `.S` files are passed to `g++` (GNU as); `.asm` uses
    `nasm` when installed and `g++ -x assembler` otherwise. Assembly has no
    declarations, so declare its symbols with an `ext::` header or `include`.
  - `rust`: every `#[no_mangle] pub extern "C" fn` signature is extracted
    (`i32` -> `int32_t`, `f64` -> `double`, `*mut T` -> `T*`, ...) and the
    file is built with `rustc --emit=obj`. If `rustc` is not installed the
    declarations are still emitted, with a warning: build the object
    yourself and pass it with `--link <object>`.
  - `zig`, `d`, `go`: the same pattern, using `zig build-obj`,
    `ldc2`/`dmd -c` and `go build -buildmode=c-archive`. Exported functions
    are extracted from `export fn`, `extern (C)` and `//export` declarations.
    When the compiler is missing you get the same warning and can supply the
    object yourself.
- The import kinds live in one table in `src/module/module.cpp`
  (`native_import_kinds`): language, source extensions, compiler, declaration
  extractor and build command. Supporting a new language means adding one
  table row (plus an extractor if its declarations can be generated).
- Header functions are ordinary calls (`printf(...)`, `std::sort(...)`).
  `free(p)` / `delete(p)` with parentheses call the C/C++ function; without
  parentheses `free p` / `delete p` is the Ijr deallocation statement.
  A pointer declaration casts its initializer to the declared pointer type,
  so `int* p = malloc(8)` works even though C++ has no implicit
  `void*` -> `T*` conversion.
- A header whose symbols live in a separate library needs the linker flag:
  `ijr-compile prog.ijr --link -lz` for `<zlib.h>`, `--link -lpthread` for
  threads, and so on. `-Xcc <flag>` passes a compiler flag through.
- Template calls take explicit arguments in brackets, one or more:
  `std::make_unique[int](7)` becomes `std::make_unique<int>(7)` and
  `std::map[int, str]()` becomes `std::map<int, std::string>()`. The same
  syntax passes value generics: `triple[3]()` for `temp@int[N] func triple()`.

---
## 15. SIMD

```ijr
func main() -> int:
    a : SIMD::int = 2            ` broadcast 2 over every lane
    b : SIMD::int = 3
    c := a + b                  ` elementwise
    c[0] = 10                   ` lane access
    $SIMD d := 7                ` SIMD binding
    s : SIMD::IDK = "hi"        ` dynamic element type
    printl(c, " ", d, " ", s)
    return 0
```

`--simd-sdk` selects the target:

```sh
./ijr-compile prog.ijr --simd-sdk intel   # 8 lanes, x86 intrinsics header
./ijr-compile prog.ijr --simd-sdk amd
./ijr-compile prog.ijr --simd-sdk arm     # 4 lanes, NEON header
./ijr-compile prog.ijr --simd-sdk riscv   # 4 lanes, RISC-V vector header
./ijr-compile prog.ijr --simd-sdk none    # portable (default)
```

Native headers are only included when compiling for the matching
architecture. On x86 hosts, `--simd-sdk intel`/`amd` also pass `-mavx2` (pick
the one matching your CPU vendor), so `SIMD::int` arithmetic lowers to real
256-bit AVX2 instructions (`vpaddd`, `vpmulld`, ...); without an SDK it still
vectorizes to SSE2 where possible. `--native` additionally tunes for the exact
CPU. `$SIMD` on a function also hints loop vectorization.

---

## 16. Compiling

The compiler is one binary with two faces:

```sh
./ijr-compile file.ijr                    # compile to ./file
./ijr-compile file.ijr -o out             # explicit output
./ijr-compile file.ijr -O3 --native       # optimization
./ijr-compile file.ijr --fast             # -O3 + -march=native
./ijr-compile file.ijr --debug            # -O0 -g
./ijr-compile file.ijr --no-cache          # rebuild
./ijr-compile file.ijr --keep-cpp          # keep the generated C++
./ijr-compile file.ijr -Xcc -std=c++20     # extra g++ flags
./ijr-compile file.ijr --link -lvulkan     # extra linker flags
./ijr-compile file.ijr --simd-sdk intel    # SIMD target
./ijr-compile lib.ijr tb.rsijr             # run a testbench
./ijr-compile lib.ijr tb.rsijr --internal-error
./ijr-compile file.ijr --internal-error    # run under ASan+UBSan+leak check
```

Front-end actions (via `ijr-parse` or the symlink):

```sh
./ijr-parse --dump-ast file.ijr
./ijr-parse --check file.ijr
./ijr-parse --emit-cpp file.ijr
./ijr-parse --resolve file.ijr
./ijr-parse --help
./ijr-parse --version
```

### Qt projects

```sh
./ijr-compile app.ijr --qt-project -o MyApp        # emit a Qt Creator project
./ijr-compile app.ijr --outbuild-qt -o MyApp
./ijr-compile app.ijr --inbuilt-qt --qt-folder /opt/Qt/6.7.0/gcc_64
./ijr-compile app.ijr --inbuilt-qt --qt-folder /usr --qt-version 5
```

`--outbuild-qt` writes C++ sources, headers, `CMakeLists.txt`, a Qt Designer
form (`ui/mainwindow.ui`) and a starter window; `--inbuilt-qt` builds it with
CMake against the Qt installation given by `--qt-folder`. Extra flags:
`--qt-version 5|6`, `--qt-name <name>`, `--qt-console`, `--qt-qml`,
`--release` / `--debug`.

A minimal Qt program (widgets):

```ijr
include <QLabel>

func main() -> int:
    QLabel* l = new QLabel("Hello, Qt!")
    l->&show()
    return 0
```

```sh
./ijr-compile qt_hello.ijr --inbuilt-qt --qt-folder /usr
```

`--cmake` emits a plain CMake project instead of building:

```sh
./ijr-compile app.ijr --cmake -o build/app
```

In Qt Quick projects (`--qt-qml`), functions marked `$QML` are callable from
the QML side as methods of the `ijr` object:

```ijr
$QML func greet(str(name)) -> str:
    return "Hello, " + name + "!"
```

```qml
Text { text: ijr.greet("QML") }
```

Supported types are `str` (`QString`), `int`, `bool`, `float` (`double`) and
`array[str]` (`QStringList`). The compiler generates the `IjrQmlBridge` class
and the Qt bootstrap installs it as the `ijr` context property. See
`teacher/` for a complete app built this way (Ijr++ backend + QML UI).

---

## 17. Package manager: jip

`jip` (written in Ijr++) installs packages by root:

```sh
./jip init
./jip install ijr::math
./jip install cpp::fmt
./jip install py::numpy --index-url https://pypi.org/simple
./jip list
./jip search json
./jip remove ijr::math
```

Ad-hoc URLs (no registry entry needed):

```sh
./jip install url::cpp::https://github.com/fmtlib/fmt.git
./jip install url::cpp::mylib::https://example.com/lib.tar.gz
./jip install url::ijr::https://github.com/you/ijrlib.git
./jip install url::py::https://example.com/pkg.whl
```

- git/GitHub URLs are cloned, `.tar.gz`/`.zip` are unpacked, other URLs are
  downloaded, `py` URLs go through pip.
- `ijr::` packages install into `libs/ijr/`, `cpp`/`c` into `libs/cpp/` and
  `libs/c/`, `py` via pip.
- Registries live in `libs/registry/{c,cpp,ijr}.txt`; override with
  `--registry FILE`. `--target DIR` selects the project.

---

## 18. Standard library catalog

`libraries/` (see `libraries/catalog.txt`): each package is a directory of
`.ijr` modules with a `<name>_test.ijr`.

- `ijr::math` - `absi`, `absf`, `mini`, `maxi`, `minf`, `maxf`, `clampi`,
  `signi`, `gcd`, `lcm`, `isqrt`, `ipow`, `is_prime`, `gcd_all`
- `ijr::str` - `repeat`, `starts_with`, `ends_with`, `trim`, `trim_left`,
  `trim_right`, `pad_left`, `pad_right`, `count_char`, `split`, `join`,
  `replace`, `to_upper`, `to_lower`
- `ijr::collections` - generic `Stack[T]`, `Queue[T]`, `contains`,
  `index_of`, `reverse`

```ijr
import ijr::math

func main() -> int:
    printl(gcd(12, 18))     ` 6
    return 0
```

Run the library tests with `make libraries-test`.

---

## 19. Testing

`tests/` has the suite: grammar/sema/codegen/module unit tests, e2e programs,
`brute` (every feature), and testbenches.

A `.rsijr` testbench is an ordinary Ijr program that imports a library and
asserts (it just runs under `ijr-compile lib.ijr tb.rsijr`):

```ijr
import ijr::math

func main() -> int:
    if gcd(12, 18) != 6:
        return 1
    return 0
```

```sh
./ijr-compile lib.ijr tb.rsijr              ` run
./ijr-compile lib.ijr tb.rsijr --internal-error
```

Exit code 0 means success; a nonzero code identifies the failing assertion.

Run the full suite:

```sh
make test sema codegen module importmerge e2e internal-error external-error \
     compile testbench fromimport brute leak-check leak-check-internal \
     clean-check jip-test libraries-test
make qt-test installer-test       # needs Qt dev packages
```

---

## 20. Classic programs

### Add two numbers typed by the user

```ijr
func main() -> int:
    int a = input_int("First number: ")
    int b = input_int("Second number: ")
    printl(a, " + ", b, " = ", a + b)
    return 0
```

```sh
$ printf '2\n3\n' | ./add
First number: Second number: 2 + 3 = 5
```

### FizzBuzz

```ijr
func main() -> int:
    for (int i = 1; i <= 15; i++):
        if i % 15 == 0:
            printl("FizzBuzz")
        else if i % 3 == 0:
            printl("Fizz")
        else if i % 5 == 0:
            printl("Buzz")
        else:
            printl(i)
    return 0
```

### Factorial

```ijr
func factorial(int(n)) -> int:
    int r = 1
    for (int i = 2; i <= n; i++):
        r = r * i
    return r

func main() -> int:
    printl(factorial(6))       ` 720
    return 0
```

### Fibonacci

```ijr
func fib(int(n)) -> int:
    int a = 0
    int b = 1
    for (int i = 0; i < n; i++):
        int t = a + b
        a = b
        b = t
    return a

func main() -> int:
    for (int i = 0; i < 10; i++):
        print(fib(i), " ")
    printl("")
    return 0
```

### GCD

```ijr
func gcd(int(a), int(b)) -> int:
    while b != 0:
        int t = b
        b = a % b
        a = t
    return a

func main() -> int:
    printl(gcd(48, 18))        ` 6
    return 0
```

### Prime check

```ijr
func is_prime(int(n)) -> bool:
    if n < 2:
        return false
    int d = 2
    while d * d <= n:
        if n % d == 0:
            return false
        d = d + 1
    return true

func main() -> int:
    for (int i = 1; i <= 20; i++):
        if is_prime(i):
            print(i, " ")
    printl("")
    return 0
```

### Sum and max of an array

```ijr
func main() -> int:
    array[int] xs = [4, 8, 1, 9, 3]
    int s = 0
    int m = xs[0]
    for x in xs:
        s = s + x
        if x > m:
            m = x
    printl("sum ", s, " max ", m)
    return 0
```

### Reverse a string and check a palindrome

```ijr
func reverse(str(s)) -> str:
    str r = ""
    for (int i = s.size() - 1; i >= 0; i--):
        r = r + s.substr(i, 1)
    return r

func is_palindrome(str(s)) -> bool:
    return s == reverse(s)

func main() -> int:
    printl(reverse("hello"))
    printl(is_palindrome("racecar"), " ", is_palindrome("ijr"))
    return 0
```

### A class: a stack

```ijr
class Stack():
    Private array[int] items

    Public func push(child: self, int(v)) -> nothing:
        self.items.push_back(v)

    Public func pop(child: self) -> int:
        int v = self.items[self.items.size() - 1]
        self.items.pop_back()
        return v

    Public func size(child: self) -> int:
        return self.items.size()

func main() -> int:
    Stack st
    st.push(3)
    st.push(4)
    printl(st.pop(), " ", st.size())
    return 0
```

### Generics

```ijr
temp@type[T] class Box(int(value)):
    Public func get(child: self) -> T:
        return self.value

temp@int[N] func triple() -> int:
    return N * 3

func main() -> int:
    Box[int] b
    b.value = 14
    printl(b.get(), " ", triple[3]())
    return 0
```

Explicit template arguments also work at a call, for both type and value
parameters, with as many arguments as the template takes:
`f[T1, T2](args)` becomes `f<T1, T2>(args)`. This is how multi-argument C++
templates are used too: `std::map[int, str]()` becomes
`std::map<int, std::string>()` (`tests/grammar/template_call.ijr`).

Constraints on a generic parameter: `where T: Base` after the return type
of a function, or after a class header (before the body colon).
`T` must be `Base` or inherit from it; for a primitive constraint
(`where T: int`) the type must match exactly. Multiple constraints are
comma-separated (`where T: Animal, U: Drawable`). The compiled backend
enforces them with a `static_assert` (`std::is_base_of_v` or
`std::is_same_v`) in the function body or in the class body, the
interpreter with a runtime check on the argument bound to `T` (functions)
or on the class template argument at instantiation (classes). Method-level
constraints inside a generic class keep working
(`tests/grammar/generic_where.ijr`, `tests/compile_fail/where_unsatisfied.ijr`,
`tests/compile_fail/where_class_unsatisfied.ijr`, `tests/interp/generic_where.ijr`).

```ijr
temp@type[T] func describe(T a) -> str where T: Animal:
    return a.speak()

temp@type[T] class Box(int(value)) where T: Shape:
    Public func get(child: self) -> int:
        return self.value

func main() -> int:
    Box[Shape] b
    b.value = 14
    return b.get()
```

### SIMD

```ijr
func main() -> int:
    a : SIMD::int = 2
    b : SIMD::int = 40
    c := a + b
    printl(c)
    return c[0] - 42
```

### Errors

```ijr
ERROR class Bad(int(code)) -> str:
    Public func InMySelf(child: self, int(code)) -> str:
        return f"bad {code}"

@Risk
Try func parse(int(n)) -> int:
    if n < 0:
        call @ERROR Bad(n)
    return n

func main() -> int:
    printl(parse(3) else (return -1))
    return parse(-3) else (return 0)
```

---

## 21. Gotchas and limitations

- No `;`: one statement per line, and expressions cannot span lines.
- No character literals (`'a'`); use `s.substr(i, 1)` or numeric codes.
- `else if` works, but there is no `elif` keyword.
- Square brackets for generics: `Foo[int]`, not `Foo<int>`.
- `from` is a keyword, so it can't be a parameter or variable name; `double`
  is a C++ keyword and can't be an Ijr identifier either.
- Forward declarations only cover single-name types; external template types
  (`std::map`, `QList`) are fine as long as you include their header.
- The C++ runtime is emitted into each program, so generated files are
  self-contained but not tiny.
- No garbage collector: `array`, `str`, classes use C++ ownership; pointers
  from `alloc`/`new` must be `delete`d.

---

## 22. Where things live

```
src/lexer     tokens + lexer
src/parser    AST + parser (ast.hpp, parser.cpp)
src/sema      semantic checks (the Ijr++ rules)
src/codegen   AST -> C++ (the runtime helpers are emitted here)
src/module    import resolution + merging
src/jip       jip, the package manager (jip.ijr)
src/qt        Qt project generation
src/main.cpp  the CLI driver
tests/        grammar, sema, codegen, module, e2e, brute, tb
libraries/    the Ijr++ standard library catalog
installer/    the Ijr-Installer (written in Ijr++)
teacher/      the Ijr-Teacher (Ijr++ backend + QML UI)
libs/         package registries
benchmarks/   Ijr++ vs hand-written C++ benchmarks
examples/     small sample programs
```
