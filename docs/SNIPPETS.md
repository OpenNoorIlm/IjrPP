# Ijr++ Snippet Index

A lookup table from language feature to a minimal example. Every entry was
compiled with `ijr-compile` as part of the full program linked in the last
column; the result shown is the checked output (or the value the expression
produces). The short snippets are excerpts, so paste them into a `main` rather
than compiling them alone.

The complete runnable programs live in [GUIDE.md](GUIDE.md), which also
explains each concept in plain language.

---

## Starting a program

- **Hello, world** - `func main() -> int:` / `printl("Hello, Ijr++!")` /
  `return 0` → prints `Hello, Ijr++!`. The `main` function is the entry point.
  [§1](GUIDE.md#1-your-first-program)
- **Comment** - `` ` text to the end of the line `` → ignored by the compiler.
  `#` is not a comment. [§3](GUIDE.md#3-comments-lines-and-indentation)
- **Indented block** - a line ending in `:` is followed by a more-indented
  block; that indentation is grammar, not style.
  [§3](GUIDE.md#3-comments-lines-and-indentation)

## Variables and types

- **Infer a type** - `a := 10` → `a` is an `int`.
  [§4](GUIDE.md#4-variables-and-types)
- **Explicit type after the name** - `b : int = 20` → `b` is an `int` equal to 20.
  [§4](GUIDE.md#4-variables-and-types)
- **Type first** - `int c = 30` → the same as `c : int = 30`.
  [§4](GUIDE.md#4-variables-and-types)
- **Default value** - `int d` → `d` is 0.
  [§4](GUIDE.md#4-variables-and-types)
- **Several at once** - `int x = 1, y = 2` or `str a, b` → same type, one line.
  [§4](GUIDE.md#4-variables-and-types)
- **Assign** - `a = a + 5`.
  [§4](GUIDE.md#4-variables-and-types)
- **Compound assign** - `a += 5` → the same as `a = a + 5`; also `-= *= /= %=
  &= |= ^= <<= >>=`. Works on fields (`p.x += 5`), array elements
  (`a[next(j)] += 7`, target evaluated once), pointer targets (`*p += 10`) and
  strings (`s += "cd"`). [§5](GUIDE.md#5-expressions-and-operators)
- **int** - `int n = 7` → a 32-bit whole number.
  [§4](GUIDE.md#4-variables-and-types)
- **float** - `float f = 2.5` → a number with a fractional part.
  [§4](GUIDE.md#4-variables-and-types)
- **str** - `str s = "text"` → text.
  [§4](GUIDE.md#4-variables-and-types)
- **bool** - `bool b = true` → a truth value; `printl(b)` shows `1`.
  [§4](GUIDE.md#4-variables-and-types)
- **Convert** - `int(2.9)` → `2`; `float(3)` → `3`; `str(42)` → `"42"`;
  `bool(0)` → `false`. [§4](GUIDE.md#4-variables-and-types)
- **Exact width** - `a := 3 b'8` → an 8-bit integer; `b := 300 b'64` → 64-bit.
  [§4](GUIDE.md#4-variables-and-types)
- **Arbitrary width** - `c := 1 b'IDK` → an `IjrBig`, which grows as needed.
  [§4](GUIDE.md#4-variables-and-types)
- **Boolean to text** - `f"{true} {false}"` → `true false`; a ternary
  `yes ? "yes" : "no"` also works.
  [§4](GUIDE.md#4-variables-and-types)
- **Type union** - `func pick(bool(flag)) -> int|str:` may return either type.
  [§4](GUIDE.md#4-variables-and-types)
- **Dyn** - `Dyn a = pick(true)` holds an int, double, string or bool.
  [§4](GUIDE.md#4-variables-and-types)
- **Any** - `Any c = "anything"` holds any type, including classes.
  [§4](GUIDE.md#4-variables-and-types)
- **Force dynamic** - `$DYN d = 1`, `$ANY a = "text"`.
  [§4](GUIDE.md#4-variables-and-types)
- **Dyn arithmetic** - `a + 1`, `b * 2`, `c + "y"`; numbers are stored as
  double, so they print with decimals (`4.000000`).
  [§4](GUIDE.md#4-variables-and-types)

## Expressions and operators

- **Arithmetic** - `a + b`, `a - b`, `a * b`, `a / b`, `a % b`.
  [§5](GUIDE.md#5-expressions-and-operators)
- **Precedence** - `1 + 2 * 3` → `7`; `(1 + 2) * 3` → `9`.
  [§5](GUIDE.md#5-expressions-and-operators)
- **Integer division** - `7 / 2` → `3`; `7.0 / 2.0` → `3.5`.
  [§5](GUIDE.md#5-expressions-and-operators)
- **Remainder** - `7 % 2` → `1`.
  [§5](GUIDE.md#5-expressions-and-operators)
- **Comparison** - `a == b`, `a != b`, `a < b`, `a > b`, `a <= b`, `a >= b` →
  a `bool`. [§5](GUIDE.md#5-expressions-and-operators)
- **Logic** - `t and f`, `t or f`, `not t`, `!f`.
  [§5](GUIDE.md#5-expressions-and-operators)
- **Ternary** - `t ? "yes" : "no"` → `yes`.
  [§5](GUIDE.md#5-expressions-and-operators)
- **Bitwise** - `a & b`, `a | b`, `a ^ b`, `~a`, `a << 2`, `a >> 2`.
  [§5](GUIDE.md#5-expressions-and-operators)
- **Hex literal** - `int h = 0xDEAD` → `57005`.
  [§5](GUIDE.md#5-expressions-and-operators)
- **Scientific notation** - `float a = 1.5e3` → 1500; `2.5e-2` → 0.025;
  `int c = 1e9` → 1000000000.
  [§5](GUIDE.md#5-expressions-and-operators)

## Text

- **Concatenate** - `"Hello" + ", world"` → `Hello, world`.
  [§6](GUIDE.md#6-text-and-f-strings)
- **Length** - `s.size()`.
  [§6](GUIDE.md#6-text-and-f-strings)
- **Character** - `s[0]` → the first character (indexes start at 0).
  [§6](GUIDE.md#6-text-and-f-strings)
- **Substring** - `s.substr(7, 5)` → 5 characters starting at index 7.
  [§6](GUIDE.md#6-text-and-f-strings)
- **Compare** - `s == "Hello"`, `s != "hello"`.
  [§6](GUIDE.md#6-text-and-f-strings)
- **Escape sequences** - `"a\nb\t\"c\""` → newline, tab and quote; `.size()` is 7.
  [§6](GUIDE.md#6-text-and-f-strings)
- **f-string** - `f"code={code} next={code + 1}"` → `code=7 next=8`.
  [§6](GUIDE.md#6-text-and-f-strings)
- **Literal braces in an f-string** - `f"{{x}}"` → `{x}`.
  [§6](GUIDE.md#6-text-and-f-strings)
- **Find** - `s.find("ell")` → the index of the first match.
  [§6](GUIDE.md#6-text-and-f-strings)
- **Print without a newline** - `print("hi ")`.
  [§6](GUIDE.md#6-text-and-f-strings)
- **Read a line** - `str name = inputl("name: ")`.
  [§6](GUIDE.md#6-text-and-f-strings)
- **Read a number** - `int a = input_int("a = ")`; `input_float` for floats.
  [§6](GUIDE.md#6-text-and-f-strings)

## Arrays

- **Literal** - `array[int] xs = [10, 20, 30]`.
  [§7](GUIDE.md#7-arrays)
- **Index** - `xs[0]` → the first element.
  [§7](GUIDE.md#7-arrays)
- **Size** - `xs.size()`.
  [§7](GUIDE.md#7-arrays)
- **Append / remove** - `xs.push_back(40)`, `xs.pop_back()`.
  [§7](GUIDE.md#7-arrays)
- **Grow** - `xs.resize(4)` → new elements are 0.
  [§7](GUIDE.md#7-arrays)
- **Ends** - `xs.front()`, `xs.back()`.
  [§7](GUIDE.md#7-arrays)
- **Infer the element type** - `array[auto] names = ["a", "b"]`.
  [§7](GUIDE.md#7-arrays)
- **Nested** - `array[array[int]] grid = [[1, 2], [3, 4]]`; `grid[1][0]` → `3`.
  [§7](GUIDE.md#7-arrays)
- **Print a container** - `printl([1, 2, 3])` → `[1, 2, 3]`; works for nested
  arrays and `std::vector` too. `std::map` and user classes are not printable.
  [§7](GUIDE.md#7-arrays)
- **Iterate** - `for x in xs:`.
  [§7](GUIDE.md#7-arrays)

## Decisions

- **if** - `if n < 0:` followed by an indented block.
  [§8](GUIDE.md#8-making-decisions)
- **else / else if** - `else:` and `else if cond:` chain alternatives.
  [§8](GUIDE.md#8-making-decisions)

## Loops

- **while** - `while i < 3:` ... `i = i + 1`.
  [§9](GUIDE.md#9-loops)
- **C-style for** - `for (int i = 0; i < 3; i++):`.
  [§9](GUIDE.md#9-loops)
- **Step forms** - `i++`, `i--`, `i+2`, `i-5`, `i*2`, `i//2`, `i\2` (which
  means `i = 2 / i`). `j = j - 5` is not allowed in the header.
  [§9](GUIDE.md#9-loops)
- **Range for** - `for name in names:` or `for (x in xs):`.
  [§9](GUIDE.md#9-loops)
- **Skip** - `continue` → jump to the next iteration.
  [§9](GUIDE.md#9-loops)
- **Stop** - `break` → leave the loop.
  [§9](GUIDE.md#9-loops)

## Functions

- **Define and call** - `func add(int(a), int(b)) -> int:` ... `add(2, 3)`.
  [§10](GUIDE.md#10-functions)
- **Type after the name** - `func sum(xs : array[int]) -> int:`.
  [§10](GUIDE.md#10-functions)
- **One-line body** - `func square(int(x)) -> int: x * x`.
  [§10](GUIDE.md#10-functions)
- **No return value** - `func greet(str(name)) -> nothing:`.
  [§10](GUIDE.md#10-functions)
- **Several returns** - `-> auto` with `return q, r`, consumed by
  `(q, r) := divmod(17, 5)`.
  [§10](GUIDE.md#10-functions)
- **Named returns** - `-> (int(lo), int(hi))`; a bare `return` yields both.
  [§10](GUIDE.md#10-functions)
- **Default argument** - `func power(int(base), int(exp = 2))` → `power(3)`
  uses `exp = 2`.
  [§10](GUIDE.md#10-functions)
- **Variadic tail** - `func total(int(xs)...)` → extra arguments arrive as
  `array[int]`; must be last.
  [§10](GUIDE.md#10-functions)
- **Lambda** - `dbl := |n| n * 2`.
  [§10](GUIDE.md#10-functions)
- **Closure** - `bump := |v| v + base` captures `base`.
  [§10](GUIDE.md#10-functions)
- **Block lambda** - `block := |x|: return x + 1`.
  [§10](GUIDE.md#10-functions)
- **Function type** - `func(int) -> int twice = |x| x * 2`; a named function
  fits too (`func(int) -> int sq = square`).
  [§10](GUIDE.md#10-functions)
- **Function value as argument** - `Apply(5, |x| x + 1)`.
  [§10](GUIDE.md#10-functions)
- **Command-line arguments** - `func main(args : array[str]) -> int:`; run
  `./args_main one two` → prints `one`, `two`, exits `2`.
  [§10](GUIDE.md#10-functions)

## Scope and parameter modes

- **Scoped declaration** - `scoped int a = 5` → lifetime tied to the block.
  [§11](GUIDE.md#11-scope-references-and-parameter-modes)
- **Reference** - `ref int r = x` → `r` is another name for `x`;
  `r = 7` changes `x`.
  [§11](GUIDE.md#11-scope-references-and-parameter-modes)
- **ref parameter** - `func bump(ref int(n))` → the callee changes the caller's value.
  [§11](GUIDE.md#11-scope-references-and-parameter-modes)
- **out parameter** - `func show($const str(name), out int(n))` → `n` is written back.
  [§11](GUIDE.md#11-scope-references-and-parameter-modes)

## Classes

- **Declare** - `class Animal(int(legs)):` → `legs` becomes a field.
  [§12](GUIDE.md#12-classes-and-objects)
- **Field** - `Public str name = "animal"`.
  [§12](GUIDE.md#12-classes-and-objects)
- **Method** - `Public func speak(child: self) -> str:` → `self` is implicit at
  the call site.
  [§12](GUIDE.md#12-classes-and-objects)
- **Create** - `Dog d`; assign `d.legs = 4`; call `d.speak()`.
  [§12](GUIDE.md#12-classes-and-objects)
- **Inherit** - `class Dog(inherits: Animal):`.
  [§12](GUIDE.md#12-classes-and-objects)
- **Call a base method** - `Base::name()` inside the override; `super()` is
  parsed but not lowered by the compiled backend.
  [§12](GUIDE.md#12-classes-and-objects)
- **Parameterized constructor** - `class Point(int(x), int(y), int(z = 0))` →
  `Point(1, 2)`, `Point(1, 2, 3)`.
  [§12](GUIDE.md#12-classes-and-objects)
- **Default constructor** - `Point a` → all parameters use their defaults.
  [§12](GUIDE.md#12-classes-and-objects)
- **Slicing** - `Animal a = d` copies only the `Animal` part; `a.speak()` then
  uses `Animal`'s method.
  [§12](GUIDE.md#12-classes-and-objects)
- **Static field** - `Public static int total = 0`, read as `Counter::total`.
  [§12](GUIDE.md#12-classes-and-objects)
- **Static method** - `Public static func add(int(n)) -> nothing:` → no `self`.
  [§12](GUIDE.md#12-classes-and-objects)
- **Property** - `property x: int get: return _x set(v): _x = v` → `p.x` reads
  and `p.x = 17` writes through the methods. Both `get` and `set` are required;
  use a plain method for read-only access.
  [§12](GUIDE.md#12-classes-and-objects)
- **Signal** - `signal clicked: int`; `b.clicked.connect(|v| ...)`; `emit clicked(x)`.
  [§12](GUIDE.md#12-classes-and-objects)
- **Signal with a class payload** - `signal clicked: Payload` → carries one
  value; use a class to send several fields.
  [§12](GUIDE.md#12-classes-and-objects)
- **Operator overload** - name a method `+`, `==`, `[]`, ...:
  `Public func +(child: self, Vec(o)) -> Vec:`.
  [§12](GUIDE.md#12-classes-and-objects)
- **Multiple inheritance** - `class C(inherits: A, B):`.
  [§12](GUIDE.md#12-classes-and-objects)
- **Access modifiers** - `Public`, `Private`, `Protected` (and `Custom`).
  [§12](GUIDE.md#12-classes-and-objects)
- **$balloc / $alloc / $move** - `$balloc class Config():` → one at program
  start; `$alloc` → lazy singleton; `$move` → move semantics.
  [§12](GUIDE.md#12-classes-and-objects)

## Generics

- **Generic class** - `temp@type[T] class Box(T(value)):` then `Box[int]`.
  [§13](GUIDE.md#13-generics)
- **Generic function** - `temp@type[T] func identity(T(x)) -> T:`.
  [§13](GUIDE.md#13-generics)
- **Value generic** - `temp@int[N]` → `Fixed[7]`, `triple[3]()`.
  [§13](GUIDE.md#13-generics)
- **Constraint** - `... -> str where T: Animal` → `T` must be `Animal` or inherit.
  [§13](GUIDE.md#13-generics)
- **Class constraint** - `temp@type[T] class Kennel(int(capacity)) where T: Animal:`
  → checked when the class is instantiated.
  [§13](GUIDE.md#13-generics)
- **Explicit template arguments at a call** - `f[T1, T2](args)`, e.g.
  `addvals[5, 6]()` or `std::map[int, str]()`.
  [§13](GUIDE.md#13-generics)

## Errors

- **Error class** - `ERROR class Boom(int(code)) -> str:` with an `InMySelf`
  method returning the message.
  [§14](GUIDE.md#14-errors)
- **Raise** - `call @ERROR Boom(code)`.
  [§14](GUIDE.md#14-errors)
- **Mark a raiser** - `@Risk` before `Try func risky(int(code)) -> int:`.
  [§14](GUIDE.md#14-errors)
- **Catch** - `risky(code) else (return -1)`.
  [§14](GUIDE.md#14-errors)
- **The caught message** - `#error` inside the `else` arm.
  [§14](GUIDE.md#14-errors)
- **Catch as a value** - `int a = risky(4) else (0)`.
  [§14](GUIDE.md#14-errors)
- **Handler function** - `@Risk Except func guarded(int(n)) -> int:`.
  [§14](GUIDE.md#14-errors)
- **Catch a runtime error** - `7 / z else (...)` catches division by zero.
  [§14](GUIDE.md#14-errors)

## Pointers and memory

- **Address and dereference** - `int* p = &x`, `*p = 42`.
  [§15](GUIDE.md#15-pointers-and-memory)
- **Pointer parameter** - `func bump(int*(p))`; call `bump(&x)`.
  [§15](GUIDE.md#15-pointers-and-memory)
- **Allocate an object** - `Pair* p = new Pair()`.
  [§15](GUIDE.md#15-pointers-and-memory)
- **Member through a pointer** - `p->&a = 5` (or `p->a`).
  [§15](GUIDE.md#15-pointers-and-memory)
- **Dereference to a value** - `Pair copy = *p`.
  [§15](GUIDE.md#15-pointers-and-memory)
- **Free an object** - `delete p`.
  [§15](GUIDE.md#15-pointers-and-memory)
- **Raw allocation with fallback** - `int* p = alloc(int) else (...)`.
  [§15](GUIDE.md#15-pointers-and-memory)
- **Null** - `int* p = null`; test `p == null`.
  [§15](GUIDE.md#15-pointers-and-memory)
- **Pointer arithmetic** - `*(p + 1)`, `p[2]` move by elements.
  [§15](GUIDE.md#15-pointers-and-memory)
- **C allocation** - `malloc(4)` ... `free b` (statement) or `free(b)` (function).
  [§15](GUIDE.md#15-pointers-and-memory)

## Modules and imports

- **Ijr module** - `import ijr::greet` → merges `greet.ijr` into the program;
  search roots include `stdlib/`, `libs/ijr/` and `--module-path <dir>`.
  [§16](GUIDE.md#16-modules-and-imports)
- **Subdirectory module** - `import ijr::pkg::util` → finds `pkg/util.ijr`.
  [§16](GUIDE.md#16-modules-and-imports)
- **C++ header** - `import cpp::vector` → `#include <vector>`.
  [§16](GUIDE.md#16-modules-and-imports)
- **C header** - `import c::stdio <h>` → `#include <stdio.h>`;
  `import c::sys::socket <h>` → `#include <sys/socket.h>`.
  [§16](GUIDE.md#16-modules-and-imports)
- **Any header** - `include <cstdlib>` passes it through.
  [§16](GUIDE.md#16-modules-and-imports)
- **Namespace shortcut** - `using @std` → `using namespace std;`.
  [§16](GUIDE.md#16-modules-and-imports)
- **Native asm source** - `import asm::fast_add` → compiles `fast_add.s`; declare
  its C ABI with `import ext::fast_add` and a `bindings/fast_add.ijrh`.
  [§16](GUIDE.md#16-modules-and-imports)
- **Native rust source** - `import rust::mathlib` → builds `mathlib.rs` with
  `rustc` and exposes its `#[no_mangle] pub extern "C"` functions.
  [§16](GUIDE.md#16-modules-and-imports)

## C and C++ interop

- **Call C** - `import c::stdio <h>` then `printf("from C: %d\n", 42)`.
  [§17](GUIDE.md#17-talking-to-c-and-c)
- **C type words** - `func byte_at(const unsigned char*(p), int(i)) -> int:`,
  `unsigned int`, `long long`, `char**` → exact C types, no cast.
  [§17](GUIDE.md#17-talking-to-c-and-c)
- **C heap** - `int* p = malloc(4)` ... `free(p)`.
  [§17](GUIDE.md#17-talking-to-c-and-c)
- **C++ container** - `import cpp::vector` + `using @std` then
  `vector[int] v` and `v.push_back(3)`.
  [§17](GUIDE.md#17-talking-to-c-and-c)
- **Link a library** - `--link -lz` (or another `-l` flag) when the header's
  code lives in a separate library.
  [§17](GUIDE.md#17-talking-to-c-and-c)

## SIMD

- **Lane vector** - `a : SIMD::int = 2` broadcasts 2 into every lane.
  [§18](GUIDE.md#18-simd)
- **Elementwise** - `c := a + b`.
  [§18](GUIDE.md#18-simd)
- **One lane** - `c[0] = 10`.
  [§18](GUIDE.md#18-simd)
- **Binding** - `$SIMD d := 7`.
  [§18](GUIDE.md#18-simd)

## Await

- **Wait for a value** - `int v = await ijr::after(2, 40)` → 40 after 2 turns.
  [§19](GUIDE.md#19-await-and-asynchronous-code)
- **Resumable function** - any function whose body contains `await` keeps its
  locals across the wait.
  [§19](GUIDE.md#19-await-and-asynchronous-code)
- **Async propagation** - a function that calls an async function for a value
  becomes async too: `func mid(int(n)) -> int: return base(n) + 1`.
  [§19](GUIDE.md#19-await-and-asynchronous-code)
- **Stored task** - `auto task = base(3)` keeps the handle; `await task`
  consumes it later.
  [§19](GUIDE.md#19-await-and-asynchronous-code)
- **Await inside an else-guarded call** - `int x = risky(4) else (7)` works when
  `risky` awaits internally.
  [§19](GUIDE.md#19-await-and-asynchronous-code)

## Kernels

- **Kernel** - `$kernel func vecadd(array[float](a), array[float](b), ref array[float](c), int(i)) -> nothing:`
  with body `c[i] = a[i] + b[i]`.
  [§20](GUIDE.md#20-kernels-and-the-gpu)
- **Lane id** - `float($lane)` → `i % 64` on the CPU.
  [§20](GUIDE.md#20-kernels-and-the-gpu)
- **Shared memory** - `local[float] tile`; `tile.resize(64)`.
  [§20](GUIDE.md#20-kernels-and-the-gpu)
- **Barrier** - `barrier()` synchronizes lanes on the GPU, no-op on the CPU.
  [§20](GUIDE.md#20-kernels-and-the-gpu)

## Low-level controls

- **Compile-time constant** - `$comptime int N = 4 * 1024`.
  [§21](GUIDE.md#21-low-level-controls)
- **Compile-time branch** - `$comptime if N > 1024:`.
  [§21](GUIDE.md#21-low-level-controls)
- **Volatile** - `$volatile int reg = 3`; `$volatile int* p = &reg`.
  [§21](GUIDE.md#21-low-level-controls)
- **Atomic** - `$atomic x += 5`.
  [§21](GUIDE.md#21-low-level-controls)
- **Fence** - `$fence(seq_cst)`; also `acquire`, `release`, `acq_rel`.
  [§21](GUIDE.md#21-low-level-controls)
- **Thread** - `$thread a = Bump(1000)` ... `$join a`.
  [§21](GUIDE.md#21-low-level-controls)
- **Syscall** - `$syscall(39)` → `getpid` on x86-64 Linux.
  [§21](GUIDE.md#21-low-level-controls)
- **Instruction** - `$insn(popcnt, 0xF0)` → 4; also `clz`, `ctz`, `bswap`,
  `pause`, `nop`, `rdtsc`.
  [§21](GUIDE.md#21-low-level-controls)
- **Type name** - `$typename(array[float])` → `"array[float]"`.
  [§21](GUIDE.md#21-low-level-controls)
- **Sizes** - `sizeof(T)`, `alignof(T)`, `offsetof(T, field)`.
  [§21](GUIDE.md#21-low-level-controls)
- **Packing and alignment** - `$packed class Header():`; `$align(16) class
  Aligned():`; `$align(64) int line = 0` on a field.
  [§21](GUIDE.md#21-low-level-controls)
- **Bitfield** - `Public $bits(3) int mode = 0`.
  [§21](GUIDE.md#21-low-level-controls)
- **Data record** - `INT data Flags(int@(read, write, exec)) $b'8 -> nothing`;
  fields are `f.read`, `f.write`, ...
  [§21](GUIDE.md#21-low-level-controls)
- **Export** - `$export func ExportedAdd(int(a), int(b)) -> int:`.
  [§21](GUIDE.md#21-low-level-controls)
- **Section** - `$section(".name") func F():`; `Public static $section(".d") int counter = 0`.
  [§21](GUIDE.md#21-low-level-controls)
- **Calling convention** - `$cc(sysv) func SysvAdd(...)`; also `ms`, `fast`,
  `std`, `cdecl`.
  [§21](GUIDE.md#21-low-level-controls)
- **Naked function** - `$naked func NakedStub() -> nothing:` with an
  instruction-only body.
  [§21](GUIDE.md#21-low-level-controls)

## The SDK

- **Open a device** - `Device d = Device::open()` → the CPU backend in this build.
  [§22](GUIDE.md#22-the-ijrsdk)
- **Allocate a tensor** - `Tensor a = d.tensor(3)`.
  [§22](GUIDE.md#22-the-ijrsdk)
- **Element access** - `a.set(0, 1.0)`, `a.get(0)`.
  [§22](GUIDE.md#22-the-ijrsdk)
- **Compute** - `d.vecadd(a, b, c)`, `d.dot(a, b)`, `d.sum(a)`,
  `d.scale(a, 2.5, c)`, `d.matmul(a, b, rows, inner, cols)`, `d.softmax(a)`.
  [§22](GUIDE.md#22-the-ijrsdk)

## Not available (and what to use instead)

Checked against the current compiler; these have no Ijr++ syntax yet.

- **`match` / `when`** - use `if` / `else if`.
- **`switch` / language-level `enum`** - use `if` / `else if`; the `enum`
  helper library lives in `libraries/enum`.
- **`defer`** - use `scoped` (RAII) or explicit cleanup.
- **`goto` / labels** - use `while` / `for` with `break` and `continue`.
- **Inline `$asm`** - use `$insn(...)`, C interop, or `import asm::name`.
- **`virtual` / `const` methods** - static dispatch and value semantics; call
  a base method as `Base::method()`.
- **Bare type-name parameters** - always name the parameter: `int(x)` or
  `x : int`.
- **Multi-value signals** - a signal carries one payload type; use a class.
- **Read-only properties** - `property` requires both `get` and `set`; use a
  method instead.
- **`printl` of user classes or `std::map`** - add a method that returns a
  string, or print the fields with an f-string.

## Testing

- **Testbench** - a `.rsijr` file with `main` that returns nonzero on failure;
  run `./ijr-compile test lib.ijr tb.rsijr`.
  [§24](GUIDE.md#24-testing-your-code)
- **Sanitizers** - add `--internal-error` or `--external-error` to check memory
  and undefined behavior.
  [§24](GUIDE.md#24-testing-your-code)
