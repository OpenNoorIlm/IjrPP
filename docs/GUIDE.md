# The Ijr++ Guide

A complete, from-zero tutorial for Ijr++. You do not need to know any other
programming language to read it: every term is explained the first time it is
used.

Ijr++ is a **programming language**: a way to write instructions in text that a
computer can execute. A program written in Ijr++ lives in a file whose name
ends in `.ijr`. A program called the **compiler** (`ijr-compile`) reads that
file and translates it into machine code - the actual instructions the
processor runs.

```
hello.ijr   --(ijr-compile)-->   ./hello   --(the operating system)-->  output
source code                     executable program
```

The rest of this guide follows that path: first a program, then the pieces a
program is made of, then the bigger tools (classes, modules, errors, pointers,
generics, kernels, the SDK).

> Every code example in this guide was compiled with `ijr-compile` and its
> output was checked. When an example prints something, the expected output is
> shown right after it.

---

## Contents

1. [Your first program](#1-your-first-program)
2. [Compiling and running](#2-compiling-and-running)
3. [Comments, lines and indentation](#3-comments-lines-and-indentation)
4. [Variables and types](#4-variables-and-types)
5. [Expressions and operators](#5-expressions-and-operators)
6. [Text and f-strings](#6-text-and-f-strings)
7. [Arrays](#7-arrays)
8. [Making decisions](#8-making-decisions)
9. [Loops](#9-loops)
10. [Functions](#10-functions)
11. [Scope, references and parameter modes](#11-scope-references-and-parameter-modes)
12. [Classes and objects](#12-classes-and-objects)
13. [Generics](#13-generics)
14. [Errors](#14-errors)
15. [Pointers and memory](#15-pointers-and-memory)
16. [Modules and imports](#16-modules-and-imports)
17. [Talking to C and C++](#17-talking-to-c-and-c)
18. [SIMD](#18-simd)
19. [Await and asynchronous code](#19-await-and-asynchronous-code)
20. [Kernels and the GPU](#20-kernels-and-the-gpu)
21. [Low-level controls](#21-low-level-controls)
22. [The IjrSDK](#22-the-ijrsdk)
23. [The standard library and jip](#23-the-standard-library-and-jip)
24. [Testing your code](#24-testing-your-code)
25. [Gotchas](#25-gotchas)

---

## 1. Your first program

Create a file named `hello.ijr` containing exactly this:

```ijr
func main() -> int:
    printl("Hello, Ijr++!")
    return 0
```

Run it (see [§2](#2-compiling-and-running)) and it prints:

```
Hello, Ijr++!
```

Let us take that program apart line by line.

- `func` is a **keyword** - a word with a fixed meaning in the language. `func`
  starts the definition of a **function**, which is a named block of
  instructions.
- `main` is the name of this function. The operating system always starts a
  program by running the function called `main`; it is the **entry point**.
- `()` is the **parameter list** - the inputs the function accepts. Here it is
  empty, so `main` needs no input.
- `-> int` is the **return type**: the kind of value `main` gives back when it
  finishes. `int` means **integer** (a whole number such as `-2`, `0`, `7`).
- `:` at the end of the line means "a block follows".
- The next lines are **indented** by four spaces. Indentation is how Ijr++
  knows which lines belong to the block. It is not decoration: it is grammar.
- `printl("Hello, Ijr++!")` is a **statement** - one complete instruction. It
  calls `printl`, a built-in function that prints its arguments followed by a
  newline. `"Hello, Ijr++!"` is a **string literal**: text between double
  quotes.
- `return 0` ends the function and hands back the integer `0`. For `main`, that
  number is the **exit code** the operating system sees. `0` conventionally
  means "everything went fine"; any other number means "something went wrong".

So `main` is a function that takes nothing, prints a line, and reports success.

---

## 2. Compiling and running

The compiler is one program, `ijr-compile` (the same binary is also installed
as `ijr-parse`). From the directory that contains `hello.ijr`:

```sh
./ijr-compile hello.ijr     # translates hello.ijr into an executable named hello
./hello                     # runs it
```

`ijr-compile` first produces C++ (another programming language) and then asks
the C++ compiler `g++` to turn that into a native executable. You do not have to
care about the C++ step, but you *can* look at it, which is useful when
something surprises you.

Useful options:

```sh
./ijr-compile hello.ijr -o hi        # name the output "hi" instead of "hello"
./ijr-compile hello.ijr --fast      # optimize for speed (-O3, tuned for this CPU)
./ijr-compile hello.ijr --debug     # no optimization plus debug information
./ijr-compile hello.ijr --keep-cpp  # keep the generated C++ for inspection
./ijr-compile hello.ijr --check     # only parse and type-check, do not build
```

There is also a fast **interpreter** for quick experiments. An interpreter
executes the source directly instead of producing a native program:

```sh
./ijr-interpreter --run hello.ijr   # run immediately, no g++ involved
./ijr-interpreter --repl           # interactive prompt
```

The interpreter is convenient while learning; `ijr-compile` is the release
path and supports the full language.

---

## 3. Comments, lines and indentation

A **comment** is text for humans that the compiler ignores. In Ijr++ a comment
starts with a backtick `` ` `` and runs to the end of the line:

```ijr
` this whole line is a comment
func main() -> int:
    int x = 1      ` and this part of the line is a comment
    return 0
```

Notice: `#` is **not** a comment in Ijr++. The hash appears only in special
forms such as `#error` (the current error value, [§14](#14-errors)).

The layout rules:

- One **statement** per line.
- There is no `;` at the end of statements (unlike C or Java).
- A line ending in `:` opens a block; the block's lines are indented more than
  the line that opened it.
- An expression cannot continue on the next line (except inside parentheses).

```ijr
func main() -> int:
    int a = 1
    int b = 2
    printl(a + b)
    return 0
```

Output:

```
3
```

---

## 4. Variables and types

A **variable** is a named box that stores a value. You create a variable with a
**declaration**; you change it later with an **assignment** (`=`).

A **type** is the kind of value a box can hold. Ijr++ checks types before the
program runs, so a box declared to hold an integer cannot silently hold text.

```ijr
func main() -> int:
    a := 10              ` inferred: a is an int because 10 is an int
    b : int = 20         ` explicit type after the name
    int c = 30           ` type first
    int d                ` no value: int defaults to 0
    printl(a, " ", b, " ", c, " ", d)
    a = a + 5            ` assignment
    a += 5               ` same as a = a + 5
    printl(a)
    return 0
```

Output:

```
10 20 30 0
20
```

The three declaration forms mean the same thing:

| Form | Meaning |
|---|---|
| `a := 10` | "make `a`, and let the type be inferred (guessed) from the value" |
| `b : int = 20` | "make `b` of type `int`, starting at 20" |
| `int c = 30` | same, with the type written first |

Several variables of one type can share a declaration:

```ijr
func main() -> int:
    int x = 1, y = 2
    str a, b
    a = "hi"
    b = "there"
    printl(x, " ", y, " ", a, " ", b)
    return 0
```

Output:

```
1 2 hi there
```

`printl` accepts several values separated by commas and prints them one after
another. `" "` is a one-space string, used above to separate the numbers.

### The basic types

```ijr
func main() -> int:
    int n = 7
    float f = 2.5
    str s = "text"
    bool b = true
    printl(n, " ", f, " ", s, " ", b)      ` bool prints as 1 (true) or 0 (false)
    printl(int(2.9), " ", float(3), " ", str(42), " ", bool(0))
    return 0
```

Output:

```
7 2.5 text 1
2 3 42 0
```

| Type | What it holds | Examples |
|---|---|---|
| `int` | whole number (32-bit) | `0`, `42`, `-7` |
| `float` | number with a fractional part | `2.5`, `-0.25` |
| `str` | text | `"hello"` |
| `bool` | a truth value | `true`, `false` |

`int(x)`, `float(x)`, `str(x)` and `bool(x)` are **conversions**: they build a
value of one type from another. `int(2.9)` throws away the fraction, giving
`2`. `bool(0)` is `false`; every nonzero number is `true`.

`printl` prints a `bool` as `1` or `0`, because that is how the underlying C++
stream formats it. To print the words, use an f-string or a choice
([§6](#6-text-and-f-strings)):

```ijr
func main() -> int:
    bool yes = true
    bool no = false
    printl(f"{yes} {no}")     ` f-strings spell booleans out
    printl(yes ? "yes" : "no")
    return 0
```

Output:

```
true false
yes
```

### Exact-width numbers and big integers

An ordinary `int` is 32 bits wide. You can ask for an exact width with the
`b'` suffix:

```ijr
func main() -> int:
    a := 3 b'8          ` int8_t: 8-bit integer
    b := 300 b'64       ` int64_t: 64-bit integer
    c := 1 b'IDK        ` arbitrary-width integer (IjrBig)
    printl(int(a), " ", b, " ", c)
    return 0
```

Output:

```
3 300 1
```

`b'IDK` means "I don't know how big this needs to be": the value becomes an
`IjrBig`, an arbitrary-width integer that grows as needed. Narrow integer types
print as characters through `printl`, which is why the example wraps `a` in
`int(...)`.

### Dynamic values: `Dyn`, `Any` and type unions

Sometimes a value's type is only known while the program runs. A **type
union** such as `int|str` says "an int or a str". At runtime it is a `Dyn`, a
variant that holds an `int`, a `double`, a `std::string` or a `bool`:

```ijr
func pick(bool(flag)) -> int|str:
    if flag:
        return 7
    return "seven"

func main() -> int:
    Dyn a = pick(true)
    Dyn b = pick(false)
    Any c = "anything"
    printl(a, " ", b, " ", c)
    printl(str(a) + str(b))
    return 0
```

Output:

```
7 seven anything
7seven
```

`Any` is even more permissive: it can hold any type at all, including your
own classes. You can also force a declaration to be dynamic with `$DYN` or
`$ANY`:

```ijr
func main() -> int:
    $DYN d = 1
    $ANY a = "text"
    d = "now a string"
    printl(d, " ", a)
    return 0
```

Output:

```
now a string text
```

`Dyn` supports arithmetic, comparisons and `str()`, but its numbers are stored
as `double`, so arithmetic results print with decimals:

```ijr
func main() -> int:
    Dyn a = 3
    Dyn b = 4.5
    Dyn c = "x"
    printl(a + 1, " ", b * 2, " ", c + "y")
    printl(a == 3, " ", a < 4)
    return 0
```

Output:

```
4.000000 9.000000 xy
1 1
```

---

## 5. Expressions and operators

An **expression** is a piece of code that produces a value: `2 + 3`, `x`,
`"hi"`. An **operator** is a symbol that combines values:

| Operator | Meaning |
|---|---|
| `+ - * /` | add, subtract, multiply, divide |
| `//` | integer division (same as `/` on integers) |
| `%` | remainder (modulo) |
| `== != < > <= >=` | compare: equal, not equal, less, greater, at most, at least |
| `and or not` | logic on `bool` values (`!` also means not) |
| `& \| ^ ~ << >>` | bit operations on integers |
| `cond ? a : b` | if `cond` then `a`, else `b` |

```ijr
func main() -> int:
    int a = 7
    int b = 2
    printl(a + b, " ", a - b, " ", a * b, " ", a / b, " ", a % b)
    printl(1 + 2 * 3, " ", (1 + 2) * 3)
    float x = 1.5
    printl(x + 2.0, " ", x * 4.0)
    return 0
```

Output:

```
9 5 14 3 1
7 9
3.5 6
```

Two things to notice:

- `*` and `/` bind more tightly than `+` and `-`, so `1 + 2 * 3` is `7`.
  Parentheses override that: `(1 + 2) * 3` is `9`.
- `7 / 2` is `3`, not `3.5`: dividing two integers gives an integer. If either
  side is a `float`, you get a float:

```ijr
func main() -> int:
    printl(7 / 2, " ", 7.0 / 2.0, " ", 7 % 2)
    printl(1.5 + 2, " ", float(7) / 2.0)
    return 0
```

Output:

```
3 3.5 1
3.5 3.5
```

`%` is the remainder: `7 % 2` is `1`, because 7 = 3 × 2 + 1. It only works on
integers.

### Logic

```ijr
func main() -> int:
    bool t = true
    bool f = false
    printl(t and f, " ", t or f, " ", not t, " ", !f)
    printl(t ? "yes" : "no")
    return 0
```

Output:

```
0 1 0 1
yes
```

`and` is true only when both sides are true; `or` is true when at least one
side is; `not` flips a truth value. (Again, `printl` shows booleans as `1`/`0`.)

### Bits

Integers are stored as binary digits (**bits**). `&` (and), `|` (or), `^`
(exclusive or), `~` (not), `<<` (shift left) and `>>` (shift right) work on
those bits directly. This matters for flags, hardware registers and hashing;
[§21](#21-low-level-controls) uses them.

### Scientific notation

Floats can be written with an exponent, which is handy for very large or very
small numbers: `1.5e3` means 1.5 × 10³.

```ijr
func main() -> int:
    float a = 1.5e3
    float b = 2.5e-2
    int c = 1e9
    printl(a, " ", b, " ", c)
    return 0
```

Output:

```
1500 0.025 1000000000
```

### Compound assignment

`+= -= *= /= %= &= |= ^= <<= >>=` update a value in place. They work on
variables, fields, array elements and pointer targets, and the target is
evaluated exactly once:

```ijr
class P:
    int x = 0

func next(ref int(n)) -> int:
    int v = n
    n = n + 1
    return v

func main() -> int:
    int i = 1
    i += 2
    i *= 3
    i -= 1
    i /= 2
    i %= 3
    printl(i)
    P p
    p.x += 5
    array[int] a = [10, 20]
    int j = 0
    a[next(j)] += 7
    printl(p.x, " ", a[1], " ", j)
    int q = 4
    int* ptr = &q
    *ptr += 10
    str s = "ab"
    s += "cd"
    printl(q, " ", s)
    return 0
```

Output:

```
1
5 20 1
14 abcd
```

The line `a[next(j)] += 7` calls `next(j)` one time, which bumps `j` to 1 - so
`j` is `1` afterwards, exactly like C++ compound assignment.

---

## 6. Text and f-strings

Strings are text. `+` joins (concatenates) them, `.size()` counts characters,
`s[i]` reads the character at position `i` (positions start at 0), and
`.substr(start, count)` extracts a piece:

```ijr
func main() -> int:
    str s = "Hello"
    str t = s + ", world"
    printl(t)
    printl(t.size(), " ", t[0], " ", t.substr(7, 5))
    printl(s == "Hello", " ", s != "hello")
    return 0
```

Output:

```
Hello, world
12 H world
1 1
```

An **f-string** is a string prefixed with `f` in which `{...}` is replaced by
the value of an expression. It is the easiest way to build a message:

```ijr
func main() -> int:
    int code = 7
    str s = "ab"
    printl(f"code={code} next={code + 1}")
    printl(f"letter={s[0]} braces={{x}}")
    return 0
```

Output:

```
code=7 next=8
letter=a braces={x}
```

Inside `{...}` you can put any expression. Use `{{` and `}}` when you want
literal braces.

### Reading input

`printl` writes a line; `print` writes without a newline. `inputl(prompt)`
prints a prompt and reads one line as a `str`; `input_int(prompt)` and
`input_float(prompt)` read a line and convert it to a number:

```ijr
func main() -> int:
    str name = inputl("name: ")
    int a = input_int("a = ")
    int b = input_int("b = ")
    print("hi ")
    printl(name, ", sum ", a + b)
    return 0
```

Given the input lines `ada`, `2`, `3`, the session looks like this:

```
name: a = b = hi ada, sum 5
```

The prompts appear on one line because the input was piped in, not typed
interactively.

---

## 7. Arrays

An **array** is an ordered collection of values, all of the same type. The type
`array[int]` means "an array of integers".

```ijr
func main() -> int:
    array[int] xs = [10, 20, 30]
    xs.push_back(40)              ` append 40 at the end
    printl(xs.size(), " ", xs[0], " ", xs[3])
    int total = 0
    for x in xs:
        total = total + x
    printl(total)
    return 0
```

Output:

```
4 10 40
100
```

`[10, 20, 30]` is an **array literal**. `xs[0]` is the first element
(**indexing** starts at 0), and `xs.size()` is the number of elements.
`push_back` adds one at the end.

Handy array methods:

```ijr
func main() -> int:
    array[int] xs = [3, 1]
    xs.push_back(4)
    xs.pop_back()
    xs.resize(4)                 ` grow to 4 elements; new ones are 0
    printl(xs.size(), " ", xs[3], " ", xs.back(), " ", xs.front())
    array[auto] names = ["a", "b"]   ` element type inferred from the literal
    printl(names[1])
    return 0
```

Output:

```
4 0 0 3
b
```

Arrays can hold anything, including other arrays:

```ijr
func main() -> int:
    array[array[int]] grid = [[1, 2], [3, 4]]
    grid[0].push_back(9)
    printl(grid.size(), " ", grid[0].size(), " ", grid[1][0])
    return 0
```

Output:

```
2 3 3
```

### Printing containers

`printl` can print whole containers - arrays, nested arrays and C++ vectors -
as long as their elements are printable:

```ijr
import cpp::vector
using @std

func main() -> int:
    array[int] xs = [1, 2, 3]
    printl(xs)
    array[str] ss = ["a", "b"]
    printl(ss)
    array[array[int]] grid = [[1], [2, 3]]
    printl(grid)
    vector[int] v
    v.push_back(9)
    printl(v)
    return 0
```

Output:

```
[1, 2, 3]
[a, b]
[[1], [2, 3]]
[9]
```

Not every type is printable this way: `std::map` and your own classes need
their own formatting (a method, or an f-string that prints their fields).

---

## 8. Making decisions

`if` runs a block only when a condition is true. `else` runs when it is false;
`else if` chains more choices:

```ijr
func classify(int(n)) -> str:
    if n < 0:
        return "negative"
    else if n == 0:
        return "zero"
    else:
        return "positive"

func main() -> int:
    printl(classify(-5), " ", classify(0), " ", classify(8))
    return 0
```

Output:

```
negative zero positive
```

A **condition** is any expression of type `bool`. `n < 0` is a comparison
producing `true` or `false`. The `<`, `==` etc. from [§5](#5-expressions-and-operators)
are the usual way to build conditions.

---

## 9. Loops

A **loop** repeats a block. Ijr++ has three common shapes.

### `while`

```ijr
func main() -> int:
    int i = 0
    while i < 3:
        printl("tick ", i)
        i = i + 1
    return 0
```

Output:

```
tick 0
tick 1
tick 2
```

`while condition:` repeats while the condition stays true. Something inside
the block must eventually change it, or the loop runs forever.

### C-style `for`

```ijr
func main() -> int:
    for (int i = 0; i < 3; i++):
        printl("i = ", i)
    for (int j = 10; j > 0; j-5):
        printl("j = ", j)
    return 0
```

Output:

```
i = 0
i = 1
i = 2
j = 10
j = 5
```

The header has three parts separated by `;`: setup, condition, and **step**.
`i++` means "add one to i". The step can also be `--` (subtract one), `+n`,
`-n`, `*n`, `//n`, or `\n`. Note that it is a *step form*, not an arbitrary
statement: `j-5` is correct, while `j = j - 5` is a syntax error there.

### Range `for`

```ijr
func main() -> int:
    array[str] names = ["ada", "bob"]
    for name in names:
        printl(name)
    for (int i = 0; i < names.size(); i++):
        printl(i, ": ", names[i])
    return 0
```

Output:

```
ada
bob
0: ada
1: bob
```

`for name in names:` visits each element. When you also need the position,
use an index loop.

### `break` and `continue`

```ijr
func main() -> int:
    for (int i = 0; i < 10; i++):
        if i == 2:
            continue      ` skip the rest of this turn
        if i == 5:
            break         ` leave the loop
        printl(i)
    return 0
```

Output:

```
0
1
3
4
```

`continue` jumps to the next iteration; `break` exits the loop entirely.

---

## 10. Functions

A **function** is a reusable named block. You **call** it by writing its name
and arguments in parentheses. The values you pass are **arguments**; the names
inside the definition are **parameters**.

```ijr
func add(int(a), int(b)) -> int:
    return a + b

func square(int(x)) -> int: x * x     ` one-line body

func greet(str(name)) -> nothing:
    printl("Hi, ", name)

func main() -> int:
    printl(add(2, 3), " ", square(5))
    greet("Ada")
    return 0
```

Output:

```
5 25
Hi, Ada
```

- `int(a)` declares a parameter `a` of type `int`. The equivalent spelling is
  `a : int`.
- `-> int` is the return type; `return a + b` hands the value back.
- `-> nothing` means the function returns no value (also written `void`).
- A body may be a single expression after the colon (`x * x`), which is
  shorthand for `return x * x`.
- `main` is special only in being the entry point; otherwise it is an
  ordinary function.

### Several return values

```ijr
func divmod(int(a), int(b)) -> auto:
    int q = a / b
    int r = a - q * b
    return q, r

func main() -> int:
    (q, r) := divmod(17, 5)
    printl(q, " remainder ", r)
    return 0
```

Output:

```
3 remainder 2
```

`-> auto` lets the compiler deduce the return type. `return q, r` returns a
**tuple** (a small fixed group of values), and `(q, r) := ...` **destructures**
it into two new variables.

Named return values are also supported: declare them in the return type and a
bare `return` yields them.

```ijr
func minmax(int(a), int(b)) -> (int(lo), int(hi)):
    if a < b:
        lo = a
        hi = b
    else:
        lo = b
        hi = a
    return          ` a bare return yields lo and hi

func main() -> int:
    (lo, hi) := minmax(4, 9)
    printl(lo, " ", hi)
    return 0
```

Output:

```
4 9
```

### Default arguments and variadic tails

```ijr
func power(int(base), int(exp = 2)) -> int:
    int r = 1
    for (int i = 0; i < exp; i++):
        r = r * base
    return r

func main() -> int:
    printl(power(3), " ", power(3, 3))
    return 0
```

Output:

```
9 27
```

`exp = 2` is a **default argument**: if the caller leaves it out, `2` is used.

```ijr
func total(int(xs)...) -> int:
    int s = 0
    for x in xs:
        s = s + x
    return s

func main() -> int:
    printl(total(1, 2, 3), " ", total(10, 20), " ", total())
    return 0
```

Output:

```
6 30 0
```

`int(xs)...` is a **variadic tail**: it accepts any number of extra `int`
arguments and collects them into one `array[int]`. It must be the last
parameter.

### Lambdas

A **lambda** is a function written inline as a value, without a name:

```ijr
func main() -> int:
    dbl := |n| n * 2
    add := |a, b| a + b
    int base = 3
    bump := |v| v + base          ` captures base
    block := |x|: return x + 1   ` block body
    printl(dbl(5), " ", add(3, 4), " ", bump(1), " ", block(41))
    return 0
```

Output:

```
10 7 4 42
```

`|n| n * 2` reads "given `n`, produce `n * 2`". A lambda can use variables
from the surrounding function - that is called a **closure** or **capture**.

Functions are values too, so they can be stored in variables and arrays and
passed to other functions:

```ijr
func square(int(x)) -> int:
    return x * x

func Apply(int(n), f: func(int) -> int) -> int:
    return f(n)

func main() -> int:
    func(int) -> int twice = |x| x * 2
    array[func(int) -> int] fs = [twice, square]
    printl(fs[0](3), " ", fs[1](3), " ", Apply(5, |x| x + 1))
    return 0
```

Output:

```
6 9 6
```

`func(int) -> int` is the **type** "a function taking an int and returning an
int"; `f: func(int) -> int` is a parameter of that type.

### Command-line arguments

If `main` takes one `array[str]` parameter, it receives the program's
command-line arguments (everything after the program name):

```ijr
func main(args : array[str]) -> int:
    for a in args:
        printl(a)
    return args.size()
```

```sh
$ ./args_main one two
one
two
$ echo $?
2
```

The exit code is `2` because the program returned `args.size()` (two
arguments).

---

## 11. Scope, references and parameter modes

The **scope** of a variable is the region of the program where its name is
usable. A variable declared inside a function exists from its declaration to
the end of the block that contains it. `scoped` makes that lifetime explicit
(and ties cleanup to the end of the scope, which is what C++ calls RAII):

```ijr
func main() -> int:
    scoped int a = 5
    printl(a)
    return 0
```

Output:

```
5
```

By default, passing a value to a function copies it. Sometimes you want the
function to work on the caller's original variable. A **reference** is another
name for an existing variable. `ref T` and `out T` parameters are references;
`$const T` is a read-only reference:

```ijr
func show($const str(name), out int(n)) -> nothing:
    n = name.size()

func main() -> int:
    int len = 0
    show("hello", len)
    printl(len)
    return 0
```

Output:

```
5
```

- `$const str(name)` receives the string without copying it and promises not
  to change it.
- `out int(n)` writes into the caller's `len`. `ref` is the same mechanism,
  for values you both read and write.
- `ref int r = x` creates a local reference `r` that aliases `x`:

```ijr
func bump(ref int(n)) -> nothing:
    n = n + 1

func main() -> int:
    int x = 5
    ref int r = x
    r = 7
    bump(x)
    printl(x)
    return 0
```

Output:

```
8
```

`r = 7` changes `x`, because `r` is `x` under another name.

---

## 12. Classes and objects

A **class** is a blueprint for a new type. An **object** (or **instance**) is a
value built from that blueprint. A class can hold **fields** (named values) and
**methods** (functions that belong to the class).

```ijr
class Animal(int(legs)):
    Public str name = "animal"
    Public func speak(child: self) -> str:
        return "..."

class Dog(inherits: Animal):
    Public func speak(child: self) -> str:
        return "woof"

func main() -> int:
    Dog d
    d.legs = 4
    d.name = "rex"
    printl(d.name, " has ", d.legs, " legs and says ", d.speak())
    return 0
```

Output:

```
rex has 4 legs and says woof
```

The pieces:

- `class Animal(int(legs))` declares a class named `Animal` with one **class
  parameter**, `legs`. Class parameters become fields, so every `Animal` has a
  `legs` member.
- `Public str name = "animal"` is a field with an initial value. `Public` is
  an **access modifier**: it means code outside the class may use the member.
  The others are `Private` and `Protected`.
- `Public func speak(child: self) -> str:` is a method. The `child: self`
  parameter is special: it names the object the method was called on, and is
  implicit at the call site. Inside the method you write `self.name`.
- `class Dog(inherits: Animal)` means "Dog is an Animal plus its own extras" -
  this is **inheritance**. `Dog` gets `legs` and `name` from `Animal`.
- `Dog d` declares a `Dog`; `d.legs = 4` assigns a field; `d.speak()` calls a
  method.

A class with parameters also gets a **constructor** - the `Class(args)` call
that builds a value. Omitted arguments use defaults:

```ijr
class Point(int(x), int(y), int(z = 0)):
    Public func show(child: self) -> str:
        return f"({self.x}, {self.y}, {self.z})"

func main() -> int:
    Point a
    Point b = Point(1, 2)
    Point c = Point(1, 2, 3)
    printl(a.show(), " ", b.show(), " ", c.show())
    return 0
```

Output:

```
(0, 0, 0) (1, 2, 0) (1, 2, 3)
```

`Point a` uses the all-default constructor; `Point(1, 2)` supplies the first
two arguments and lets `z` default to `0`.

### Calling a base-class method

When a class overrides a method, the base version is still reachable by naming
the base class:

```ijr
class Base:
    Public func name(child: self) -> str:
        return "base"

class Child(inherits: Base):
    Public func name(child: self) -> str:
        return Base::name() + "-child"

func main() -> int:
    Child c
    printl(c.name())
    return 0
```

Output:

```
base-child
```

(There is a `super` keyword in the grammar, but the compiled backend does not
currently turn it into a base call; `Base::method()` is the form that works.)

### Value semantics

Class objects behave like ordinary values: assigning one **copies** it. A
`Dog` stored in a variable of type `Animal` is sliced down to its `Animal`
part, and method calls on it use `Animal`'s methods. This is C++ value
semantics. If you need the derived object to stay derived, keep it as a
`Dog`, or store a pointer (`Dog*`).

```ijr
class Animal:
    Public func speak(child: self) -> str:
        return "..."

class Dog(inherits: Animal):
    Public func speak(child: self) -> str:
        return "woof"

func main() -> int:
    Dog d
    Animal a = d          ` sliced: only the Animal part is copied
    printl(d.speak(), " ", a.speak())
    return 0
```

Output:

```
woof ...
```

### Static members

`static` means "belongs to the class itself, not to one object". There is one
copy shared by everything:

```ijr
class Counter():
    Public static int total = 0
    Public static func add(int(n)) -> nothing:
        Counter::total = Counter::total + n

func main() -> int:
    Counter::add(5)
    Counter::add(7)
    printl(Counter::total)
    return 0
```

Output:

```
12
```

`Counter::total` is the shared field. Static methods have no `self`.

### Properties

A **property** looks like a field from outside but runs code when read or
written. This lets a class compute a value (`f` from `c`) instead of storing it:

```ijr
class Temp(int(c)):
    property f: int get: return self.c * 9 / 5 + 32 set(v): self.c = (v - 32) * 5 / 9

func main() -> int:
    Temp t
    t.c = 100
    printl(t.f)        ` 212
    t.f = 32
    printl(t.c)        ` 0
    return 0
```

Output:

```
212
0
```

`get` is the code that runs when `t.f` is read; `set(v)` runs when `t.f` is
assigned. Inside them, `self` is the object. A property always has both parts:
the parser requires `get` and `set` (a read-only property is written as a
plain method).

### Signals

A **signal** is an event a class can announce. Other code **connects** a
function (a **slot**) to it, and the function runs whenever the signal is
**emitted**:

```ijr
class Button():
    signal clicked: int
    func press(child: self, int(x)) -> nothing:
        emit clicked(x)

func main() -> int:
    Button b
    int total = 0
    b.clicked.connect(|v| total = total + v)
    b.press(5)
    b.press(7)
    printl(total)
    return 0
```

Output:

```
12
```

`signal clicked: int` declares an event carrying one `int`. `connect` attaches
a lambda; `emit clicked(x)` fires it with `x`. This is how the Qt bindings wire
widgets to your code.

A signal carries exactly one payload type. To send several values, make them a
class:

```ijr
class Payload(int(a), int(b)):
    Public func sum(child: self) -> int:
        return self.a + self.b

class Button():
    signal clicked: Payload
    func press(child: self, Payload p) -> nothing:
        emit clicked(p)

func main() -> int:
    Button b
    int total = 0
    b.clicked.connect(|p| total = p.sum())
    Payload p = Payload(3, 4)
    b.press(p)
    printl(total)
    return 0
```

Output:

```
7
```

### Operator overloading

You can teach a class what `+`, `==`, `[]` and friends mean by naming methods
after the operator:

```ijr
class Vec(int(x), int(y)):
    Public func +(child: self, Vec(o)) -> Vec:
        Vec r = Vec(self.x + o.x, self.y + o.y)
        return r
    Public func ==(child: self, Vec(o)) -> bool:
        return self.x == o.x and self.y == o.y

func main() -> int:
    Vec a = Vec(1, 2)
    Vec b = Vec(3, 4)
    Vec c = a + b
    printl(c.x, " ", c.y, " ", a == b, " ", a == Vec(1, 2))
    return 0
```

Output:

```
4 6 0 1
```

### Multiple inheritance and access control

```ijr
class A():
    Public int a = 1
class B():
    Public int b = 2
class C(inherits: A, B):
    Public int c = 3

func main() -> int:
    C x
    printl(x.a + x.b + x.c)
    return 0
```

Output:

```
6
```

```ijr
class Secret():
    Public int shown = 1
    Private int hidden = 2
    Public func reveal(child: self) -> int:
        return self.hidden

func main() -> int:
    Secret s
    printl(s.shown, " ", s.reveal())
    return 0
```

Output:

```
1 2
```

`Private` members are usable only inside the class, `Public` ones everywhere.

### Class decorators

A decorator is a `$` marker before a declaration that changes how it is
generated:

```ijr
$balloc class Config():
    Public int level = 3

func main() -> int:
    Config c
    printl(c.level)
    return 0
```

Output:

```
3
```

- `$balloc` - one instance, allocated at program start.
- `$alloc` - lazy singleton, created on first use.
- `$move` - emit move constructor/assignment.
- `$packed`, `$align(N)`, `$SIMD` - layout/vector hints ([§21](#21-low-level-controls)).

---

## 13. Generics

A **generic** is code written once that works for many types. The type is a
parameter, written in square brackets. `temp@type[T]` means "this declaration
has a type parameter named `T`":

```ijr
temp@type[T] class Box(T(value)):
    Public func get(child: self) -> T:
        return self.value

temp@type[T] func identity(T(x)) -> T:
    return x

func main() -> int:
    Box[int] b = Box[int](14)
    Box[str] s = Box[str]("hi")
    printl(b.get(), " ", s.get(), " ", identity(9))
    return 0
```

Output:

```
14 hi 9
```

`Box[int]` is a `Box` whose `T` is `int`; `Box[str]` is another instantiation
with `T` as `str`. The compiler generates the right version for each.

Generics can also take **values**, not just types, using `temp@int[N]`:

```ijr
temp@int[N] class Fixed():
    Public func val(child: self) -> int:
        return N

temp@int[N] func triple() -> int:
    return N * 3

func main() -> int:
    Fixed[7] f
    printl(f.val(), " ", triple[3]())
    return 0
```

Output:

```
7 9
```

A call can also pass several template arguments explicitly, mixing types and
values, and the same syntax reaches C++ templates:

```ijr
import cpp::map

temp@type[T, U] class Pair(int(a), int(b)):
    Public func sum(child: self) -> int:
        return self.a + self.b

temp@value[V, W] func addvals() -> int:
    return V + W

func main() -> int:
    std::map[int, str] m = std::map[int, str]()
    m[1] = "one"
    Pair[int, str] p = Pair[int, str]()
    p.a = 3
    p.b = 4
    printl(m[1], " ", p.sum(), " ", addvals[5, 6]())
    return 0
```

Output:

```
one 7 11
```

`temp@value[V, W]` declares two value parameters; `addvals[5, 6]()` supplies
both. `std::map[int, str]()` shows the same bracket syntax working for a C++
template.

Finally, a `where` clause limits which types are allowed. `where T: Animal`
means `T` must be `Animal` or inherit from it:

```ijr
class Animal():
    func speak(child: self) -> str:
        return "..."

class Dog(inherits: Animal):
    func speak(child: self) -> str:
        return "woof"

temp@type[T] func describe(a: T) -> str where T: Animal:
    return a.speak()

func main() -> int:
    Dog d
    printl(describe(d))
    return 0
```

Output:

```
woof
```

The same constraint works on a class, written after the class header and
before the colon:

```ijr
class Animal():
    func speak(child: self) -> str:
        return "..."

class Dog(inherits: Animal):
    func speak(child: self) -> str:
        return "woof"

temp@type[T] class Kennel(int(capacity)) where T: Animal:
    Public func resident(child: self) -> str:
        return "animal"

temp@type[T] class Crate(T(item)) where T: Animal:
    Public func pet(child: self) -> T:
        return self.item

func main() -> int:
    Dog d
    Kennel[Dog] k
    k.capacity = 2
    Crate[Dog] c
    c.item = d
    printl(k.resident(), " ", c.pet().speak())
    return 0
```

Output:

```
animal woof
```

---

## 14. Errors

Ijr++ has no exceptions that you throw and forget: errors are values that
travel through explicit `else` arms. The pieces:

- `ERROR class` declares an error type.
- `call @ERROR E(args)` raises it (in C++: throws it).
- `@Risk Try` marks a function that may raise.
- `expr else (arm)` runs `arm` if `expr` raised.
- `#error` is the text of the error that was caught.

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
    return risky(code) else (printl("caught: ", #error); return -1)

func main() -> int:
    printl(safe(5), " ", safe(-1))
    return 0
```

Output:

```
caught: boom -1
5 -1
```

`ERROR class Boom(int(code)) -> str` is an error type carrying a code. Its
`InMySelf` method builds the human-readable message. `risky` raises with
`call @ERROR Boom(code)` when the code is negative. At the call site,
`risky(code) else (arm)` catches it: the arm runs instead, and `#error` is
available there.

The `else` arm can also produce a value, which becomes the value of the whole
expression:

```ijr
ERROR class Bad(int(code)) -> str:
    Public func InMySelf(child: self, int(code)) -> str:
        return f"bad {code}"

@Risk
Try func risky(int(n)) -> int:
    if n < 0:
        call @ERROR Bad(n)
    return n

func main() -> int:
    int a = risky(4) else (0)
    int b = risky(-4) else (0)
    printl(a, " ", b)
    int c = risky(-9) else (#error.size() > 0 ? 7 : 0)
    printl(c)
    return 0
```

Output:

```
4 0
7
```

`@Risk Except` marks a handler-shaped function: its body runs inside a
`try`/`catch`, and `#error` is set if something escapes. In practice the `else`
arm is the tool you will use most:

```ijr
ERROR class Oops(int(code)) -> str:
    Public func InMySelf(child: self, int(code)) -> str:
        return f"oops {code}"

@Risk
Try func may_fail(int(n)) -> int:
    if n < 0:
        call @ERROR Oops(n)
    return n

@Risk
Except func guarded(int(n)) -> int:
    int v = may_fail(n) else (printl("handler saw: ", #error); return -1)
    return v

func main() -> int:
    printl(guarded(7))
    printl(guarded(-5))
    return 0
```

Output:

```
7
handler saw: oops -5
-1
```

Other error sources use the same `else` mechanism. `alloc(T)` can fail, and
even dividing by zero raises a catchable error:

```ijr
func main() -> int:
    int z = 0
    int q = 7 / z else (printl("caught: ", #error); return 0)
    printl(q)
    return 1
```

Output:

```
caught: division by zero
```

---

## 15. Pointers and memory

Every variable lives somewhere in the computer's **memory** (a huge array of
bytes). A **pointer** is a value that stores a memory address - "where
something lives" rather than the thing itself.

- `&x` means **address of** `x`.
- `*p` means **dereference** `p`: the value at the address.
- `T*` is the type "pointer to T".

```ijr
func main() -> int:
    int x = 41
    int* p = &x          ` p points at x
    *p = 42             ` write through p: changes x
    printl(x)
    return 0
```

Output:

```
42
```

Pointers are passed to functions the same way:

```ijr
func bump(int*(p)) -> nothing:
    *p += 1

func main() -> int:
    int x = 41
    int* q = &x
    bump(q)
    printl(x)
    return 0
```

Output:

```
42
```

`int*(p)` declares a parameter that is a pointer to int.

### Objects on the heap

Local variables are freed automatically when their function ends. The **heap**
is memory you control explicitly: `new T(args)` creates an object there and
returns a pointer; `delete p` frees it.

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

Output:

```
5 7 12
```

`p->&a` accesses field `a` through a pointer (`p->a` also works).
`*p` dereferences the pointer to get the object, which is then copied into
`copy`. Always `delete` what you `new`.

`alloc(T)` allocates raw memory for a `T`, and takes an `else` arm if it fails:

```ijr
func main() -> int:
    int* p = alloc(int) else (printl("no memory: ", #error); return 1)
    *p = 7
    printl(*p)
    delete p
    return 0
```

Output:

```
7
```

`null` is the pointer that points nowhere:

```ijr
func main() -> int:
    int* p = null
    printl(p == null)
    if p != null:
        return 1
    return 0
```

Output:

```
1
```

Pointer arithmetic moves by elements, not bytes:

```ijr
func main() -> int:
    array[int] xs = [10, 20, 30]
    int* p = &xs[0]
    printl(*p, " ", *(p + 1), " ", p[2])
    p = p + 1
    printl(*p)
    return 0
```

Output:

```
10 20 30
20
```

`p + 1` points at the next `int`, and `p[i]` is shorthand for `*(p + i)`.

C-style allocation functions work too when you include their header:

```ijr
include <cstdlib>

func main() -> int:
    int* a = alloc(int)
    *a = 5
    delete a
    int* b = malloc(4)
    *b = 6
    free b
    printl("freed")
    return 0
```

Output:

```
freed
```

`free b` (no parentheses) is the Ijr deallocation statement for memory from
`malloc`; `free(b)` with parentheses calls the C function. Ijr++ has no garbage
collector, so every `new`/`alloc`/`malloc` needs a matching `delete`/`free`.

---

## 16. Modules and imports

A **module** is a `.ijr` file full of declarations that another file can use.
`import` brings a module into your program. Code in a module is merged into
the program; it is not a separately running process.

Suppose `stdlib/greet.ijr` contains:

```ijr
func greet(str(name)) -> str:
    return "Hello, " + name + "!"
```

Then `main.ijr` can use it:

```ijr
import ijr::greet

func main() -> int:
    printl(greet("module"))
    return 0
```

Output:

```
Hello, module!
```

`import ijr::greet` looks for `greet.ijr` in the module search roots: a
`stdlib/` directory, a `libs/ijr/` directory, the source directory, and any
directory added with `--module-path <dir>`. Given `--module-path libraries`,
the standard library package `libraries/math/math.ijr` is found as
`ijr::math`:

```ijr
import ijr::math

func main() -> int:
    printl(gcd(12, 18), " ", isqrt(49), " ", ipow(2, 10))
    return 0
```

Output (compiled with `--module-path libraries`):

```
6 7 1024
```

Besides `ijr::` modules, there are roots for C and C++ headers:

```ijr
import cpp::vector             ` #include <vector>
import c::stdio <h>            ` #include <stdio.h>
import c::sys::socket <h>      ` #include <sys/socket.h>
include <cstdlib>              ` pass any header straight through
using @std                    ` using namespace std

func main() -> int:
    vector[int] v
    v.push_back(1)
    printf("%d\n", v[0])
    return 0
```

- `cpp::X` includes the C++ header `<X>`.
- `c::X <h>` includes the C header `<X.h>`.
- `include <...>` is the escape hatch for any header at all.
- `using @std` lets you write `vector[int]` instead of `std::vector[int]`.

### Native sources: asm, rust, zig, d, go

`import` can also pull in a source file written in another language and link it
into the program. The roots are `asm`, `rust`, `zig`, `d` and `go`, each with its
own toolchain (`g++`/`nasm`, `rustc`, `zig`, `ldc2`/`dmd`, `go`).

For assembly, write the `.s` file and declare its C ABI with an `ext::`
binding header:

```asm
# fast_add.s - int fast_add(int a, int b), x86-64 System V
.global fast_add
.type fast_add, @function
fast_add:
    movl %edi, %eax
    addl %esi, %eax
    ret
```

```cpp
// bindings/fast_add.ijrh
extern "C" int fast_add(int a, int b);
```

```ijr
import asm::fast_add
import ext::fast_add

func main() -> int:
    printl(fast_add(2, 3))
    return 0
```

Output (compiled with `./ijr-compile ./asm_import.ijr`):

```
5
```

For Rust, only `#[no_mangle] pub extern "C"` functions are exported; the
compiler reads their signatures and builds the file with `rustc`:

```rust
// mathlib.rs
#[no_mangle]
pub extern "C" fn rust_add(a: i32, b: i32) -> i32 { a + b }

#[no_mangle]
pub extern "C" fn rust_mul(a: i64, b: i64) -> i64 { a * b }
```

```ijr
import rust::mathlib

func main() -> int:
    printl(rust_add(2, 3), " ", rust_mul(4, 5))
    return 0
```

Output:

```
5 20
```

The source file is found with the same rules as Ijr modules: next to the source
file first, then in every `--module-path` root. A nested import joins its parts:
`import rust::math::vec` looks for `math/vec.rs`. If a toolchain is missing,
the declarations are still emitted with a warning so you can build the object
yourself and pass it with `--link`.

---

## 17. Talking to C and C++

Because Ijr++ compiles to C++, it can call C and C++ directly. Include the
header, then call the functions as usual:

```ijr
import c::stdio <h>
include <cstdlib>

func main() -> int:
    printf("from C: %d\n", 42)
    int* p = malloc(4)
    *p = 7
    printf("heap: %d\n", *p)
    free(p)
    return 0
```

Output:

```
from C: 42
heap: 7
```

`printf` and `malloc` are ordinary C functions. The one rule to remember is
that `free p` / `delete p` without parentheses are Ijr deallocation
statements, while `free(p)` / `delete(p)` call the C/C++ functions.

C type words work anywhere a type does, in any C order and with several pointer
levels. The leading words are qualifiers and the last word is the base type:

```ijr
import c::string <h>

func byte_at(const unsigned char*(p), int(i)) -> int:
    return int(p[i])

func first_len(const char*(s)) -> int:
    return int(strlen(s))

func main() -> int:
    array[unsigned char] buf
    buf.push_back(65)
    buf.push_back(66)
    buf.push_back(0)
    unsigned int big = 4000000000
    long long wide = 123456789
    char** argv_like = null
    const unsigned char* q = &buf[0]
    printl(byte_at(q, 1), " ", first_len("hello"), " ", big < 0, " ", wide, " ", argv_like == null)
    return 0
```

Output:

```
66 5 0 123456789 1
```

`const unsigned char*` is exactly the C parameter type, so no cast is needed.
`unsigned int` wraps past the signed maximum (`4000000000` is positive, so
`big < 0` is false/`0`). When a type ends in `*`, the parenthesized name form
`const unsigned char*(raw)` keeps the `*` attached to the type.

C++ containers work too:

```ijr
import cpp::vector
using @std

func main() -> int:
    vector[int] v
    v.push_back(3)
    v.push_back(4)
    printl(v.size(), " ", v[1])
    return 0
```

Output:

```
2 4
```

`vector[int]` is `std::vector<int>`. The compiler emits this as real C++,
so the whole C++ standard library and Qt are reachable. If a header needs a
separate link library, pass it: `--link -lz` for zlib, for example.

Qt projects get an extra mode that generates a full Qt application skeleton;
`--outbuild-qt` writes a Qt Creator project and `--inbuilt-qt --qt-folder
/path/to/Qt` builds it. See `LANG.md` §16 for the flags.

---

## 18. SIMD

**SIMD** means "single instruction, multiple data": one operation applied to
several values at once. Ijr++'s `SIMD::T` is a **lane vector** - a fixed
bundle of `T` values called lanes.

```ijr
func main() -> int:
    a : SIMD::int = 2            ` broadcast 2 over every lane
    b : SIMD::int = 3
    c := a + b                  ` elementwise
    c[0] = 10                   ` lane access
    $SIMD d := 7
    printl(c[0], " ", d[0])
    return 0
```

Output:

```
10 7
```

Assigning a plain number to a `SIMD::int` **broadcasts** it into every lane.
`a + b` adds lane by lane. `c[0]` reads or writes one lane. `$SIMD d := 7` is
the same as `d : SIMD::int = 7`, just shorter.

On the CPU, lanes are just ordinary values processed in a loop or with CPU
vector instructions; on a GPU they map to hardware lanes. `--simd-sdk
intel|amd|arm|riscv|none` chooses which native instruction set to target.

---

## 19. Await and asynchronous code

Some work takes time: reading a file, waiting on a network reply, waiting for a
GPU. An **awaitable** is a value that says "I may not be ready yet". `await`
waits for one and yields its result.

```ijr
func later(int(n)) -> int:
    int x = await ijr::after(3, 42)   ` completes after 3 scheduler turns
    return x + n

func main() -> int:
    int v = await ijr::after(2, 40)
    printl(v)
    printl(later(1))
    return 0
```

Output:

```
40
43
```

`ijr::after(turns, value)` is a built-in awaitable that becomes ready after a
number of scheduler turns and then produces `value`. A function whose body
contains `await` is **resumable**: the runtime can suspend it and continue it
later without losing its local variables.

In compiled code, `await` is a blocking wait that pumps the runtime's await
sources, except in a function that awaits directly and returns a scalar - that
becomes a C++20 coroutine (`ijr::Task<T>`). In the interpreter it runs on a
small fiber stack that is resumed by the scheduler. You do not need to know
those details to use it: write `await expr` where you need the value.

Asyncness **propagates**: a function that calls an async function for a value
becomes async itself, and an unawaited async call is awaited at the call site
when a value is needed. `main` is where the chain stops.

```ijr
func base(int(n)) -> int:
    return await ijr::after(1, n)

func mid(int(n)) -> int:
    return base(n) + 1      ` calls an async function: becomes async too

func main() -> int:
    printl(mid(4))
    auto task = base(3)     ` keep the handle...
    printl(await task)      ` ...and consume it later
    return 0
```

Output:

```
5
3
```

An `else` arm works around an async call too:

```ijr
ERROR class Boom(str(text)) -> str:
    Public func InMySelf(child: self, str(text)) -> str:
        return text

func risky(int(n)) -> int:
    int v = await ijr::after(1, n)
    if v < 0:
        call @ERROR Boom("negative")
    return v

func main() -> int:
    int x = risky(4) else (7)
    int y = risky(-1) else (7)
    printl(x, " ", y)
    return 0
```

Output:

```
4 7
```

---

## 20. Kernels and the GPU

A **kernel** is a function meant to run once per data element, in parallel.
`$kernel` marks it. The same source runs on the CPU (as a plain loop) and can
be lowered to GPU instructions by the GPU backend.

```ijr
$kernel func vecadd(array[float](a), array[float](b), ref array[float](c), int(i)) -> nothing:
    c[i] = a[i] + b[i]

func main() -> int:
    array[float] a = [1.0, 2.0, 3.0]
    array[float] b = [10.0, 20.0, 30.0]
    array[float] c
    c.resize(3)
    for (int i = 0; i < 3; i++):
        vecadd(a, b, c, i)      ` on the CPU the kernel is a normal function
    printl(c[0], " ", c[1], " ", c[2])
    return 0
```

Output:

```
11 22 33
```

The `int(i)` parameter is the element index; the kernel body handles one element.
On a GPU, thousands of copies of the body run at once, one per lane.

`$lane` is the current lane number, and `local[T]` is workgroup-shared memory:

```ijr
$kernel func laneid(ref array[float](c), int(i)) -> nothing:
    c[i] = float($lane)        ` lane index: i % 64 on the CPU

func main() -> int:
    array[float] res
    res.resize(3)
    for (int i = 0; i < 3; i++):
        laneid(res, i)
    printl(res[0], " ", res[1], " ", res[2])
    return 0
```

Output:

```
0 1 2
```

```ijr
$kernel func reverse(array[float](a), ref array[float](c), int(i)) -> nothing:
    local[float] tile            ` workgroup-shared on the GPU
    tile.resize(64)
    tile[$lane] = a[i]
    barrier()                    ` no-op on the CPU
    c[i] = tile[63 - $lane]

func main() -> int:
    array[float] a
    a.resize(3)
    a[0] = 1.0
    array[float] c
    c.resize(3)
    reverse(a, c, 0)
    printl(c[0])                 ` CPU: cross-lane reads see the default (0.0)
    return 0
```

Output:

```
0
```

`barrier()` synchronizes lanes on the GPU. On the CPU lanes run one after
another, so `local` is per-invocation scratch and a cross-lane read sees the
default value - that is why this CPU run prints `0`. The GPU backend is where
lanes really exchange data.

To emit GPU code, `ijr-compile` has GPU output modes (see `CONTROL.md` and the
AMD backend files in `sdk/`). The IjrSDK in [§22](#22-the-ijrsdk) wraps all of
this in a friendlier API.

---

## 21. Low-level controls

The `$` sigil marks features that talk directly to the compiler, the CPU or
the operating system. You do not need them for everyday programs, but they are
what makes Ijr++ usable for drivers, games and AI compute.

### Compile-time values: `$comptime`

`$comptime` asks the compiler to compute something while compiling, not while
running. The result is a constant baked into the program.

```ijr
func main() -> int:
    $comptime int N = 4 * 1024      ` a compile-time constant
    int r = 0
    $comptime if N > 1024:          ` this branch is chosen while compiling
        r = 1
    else:
        r = 2
    printl(N, " ", r)
    return 0
```

Output:

```
4096 1
```

### Volatile memory: `$volatile`

Normally the compiler may cache a value in a register. `$volatile` forbids
that: every read and write must really touch memory. This is required when
memory can change behind your back, such as hardware registers (MMIO).

```ijr
func main() -> int:
    $volatile int reg = 3        ` a value the compiler must not optimize away
    reg = reg + 1
    $volatile int* p = &reg
    *p = 9
    printl(reg)
    return 0
```

Output:

```
9
```

### Atomics and fences

An **atomic** operation happens as one indivisible step, even if another
thread runs at the same time. A **fence** orders memory operations so threads
see them in a predictable order.

```ijr
func main() -> int:
    int x = 0
    $atomic x += 5              ` one indivisible read-modify-write
    $atomic x -= 2
    $fence(seq_cst)             ` ordering barrier for threads
    printl(x)
    return 0
```

Output:

```
3
```

### Threads

`$thread t = f(args)` starts a function on another operating-system thread;
`$join t` waits for it to finish.

```ijr
class Shared():
    Public static int hits = 0

func Bump(int(n)) -> nothing:
    for (int i = 0; i < n; i++):
        $atomic Shared::hits += 1

func main() -> int:
    $thread a = Bump(1000)
    $thread b = Bump(1000)
    $join a
    $join b
    printl(Shared::hits)
    return 0
```

Output:

```
2000
```

Two threads each add 1000 to the same counter; `$atomic` makes sure no update is
lost.

### Direct system calls

A **system call** is how a program asks the operating system kernel to do
something (read a file, allocate memory, get the process id). `$syscall(n,
args...)` issues one directly, using the platform's convention:

```ijr
func main() -> int:
    int pid = $syscall(39)     ` 39 = getpid on x86-64 Linux
    printl(pid > 0)
    return 0
```

Output:

```
1
```

### Exact CPU instructions: `$insn`

`$insn(name, ...)` asks for one specific processor instruction instead of
whatever the compiler would pick:

```ijr
func main() -> int:
    printl($insn(popcnt, 0xF0))     ` count set bits: 4
    printl($insn(clz, 1))           ` leading zeros in 64 bits: 63
    printl($insn(ctz, 8))           ` trailing zeros: 3
    return 0
```

Output:

```
4
63
3
```

Supported names include `popcnt`, `clz`, `ctz`, `bswap`, `pause`, `nop` and
`rdtsc`.

### Reflection: `$typename`

`$typename(T)` gives the Ijr++ name of a type as a string, at compile time:

```ijr
class Point():
    Public int x = 0

func main() -> int:
    printl($typename(int), " ", $typename(array[float]), " ", $typename(Point), " ", $typename(int*))
    return 0
```

Output:

```
int array[float] Point int*
```

### Memory layout

`sizeof(T)` is how many bytes a `T` occupies, `alignof(T)` is how strictly its
address must be aligned, and `offsetof(T, field)` is where a field sits inside
its class. `$packed` removes padding, `$align(N)` forces alignment, and
`$bits(N)` makes a field exactly N bits wide:

```ijr
$packed class Header():
    Public bool flag = false
    Public int value = 0

$align(16) class Aligned():
    Public int x = 0

class Flags():
    Public $bits(3) int mode = 0
    Public $bits(5) int code = 0

func main() -> int:
    printl(offsetof(Header, value), " ", sizeof(Header), " ", alignof(Aligned))
    Flags f
    f.mode = 3
    f.code = 10
    printl(f.mode, " ", f.code, " ", sizeof(Flags))
    return 0
```

Output:

```
1 5 16
3 10 4
```

Without `$packed`, `Header` would be padded; with it, `value` starts at byte 1
and the whole class is 5 bytes. `Aligned` is forced to 16-byte alignment.
`Flags` packs two bitfields into one 4-byte int.

### `data` records

`data` declares a compact record type with `@`-grouped fields. The kind word
(`INT`, `FLOAT`, `BOOL`) and `$b'` choose the scalar type of every field:

```ijr
INT data Flags(int@(read, write, exec)) $b'8 -> nothing
FLOAT data Vec3(float@(x, y, z)) $b'32 -> nothing

func main() -> int:
    Flags f
    f.read = 1
    f.write = 2
    f.exec = 4
    Vec3 v
    v.x = 1.5
    v.y = 2.5
    v.z = 3.5
    printl(int(f.read), " ", int(f.write), " ", int(f.exec), " size=", sizeof(Flags))
    printl(v.x, " ", v.y, " ", v.z, " size=", sizeof(Vec3))
    return 0
```

Output:

```
1 2 4 size=3
1.5 2.5 3.5 size=12
```

`$b'8` gives 8-bit fields (3 bytes total), `$b'32` gives 32-bit floats
(12 bytes). `$b'IDK` leaves the width to the backend (32 bits). Note that
8-bit integers print as characters, hence the `int(...)` conversions.

### Linker and ABI controls

- `$export` gives a function C linkage and default visibility, making it a
  stable entry point for C code or `dlsym`.
- `$section("name")` places a function or static field in a named linker
  section.
- `$cc(sysv|ms|fast|std|cdecl)` selects a calling convention.
- `$naked` removes the function prologue/epilogue; the body must contain only
  instructions.

```ijr
$export func ExportedAdd(int(a), int(b)) -> int:
    return a + b

func main() -> int:
    printl(ExportedAdd(20, 22))
    return 0
```

Output:

```
42
```

```ijr
$section(".ijr_test_text") func InTestSection() -> int:
    return 7

class Store():
    Public static $section(".ijr_test_data") int counter = 0

func main() -> int:
    Store::counter = InTestSection()
    printl(Store::counter)
    return 0
```

Output:

```
7
```

```ijr
$cc(sysv) func SysvAdd(int(a), int(b)) -> int:
    return a + b

$naked func NakedStub() -> nothing:
    $insn(nop)

func main() -> int:
    printl(SysvAdd(20, 22))
    return 0
```

Output:

```
42
```

---

## 22. The IjrSDK

The **IjrSDK** (`sdk/`) is a portable AI-compute library written in Ijr++.
It gives you a `Device` (where computation happens), `Tensor`s (flat arrays of
floats), and operations such as `vecadd`, `dot`, `sum`, `matmul`, `softmax`
and `relu`. Backends (CPU, SIMD, GPU) hide behind the same interface.

```ijr
import ijr::sdk

func main() -> int:
    Device d = Device::open()          ` the CPU backend
    Tensor a = d.tensor(3)
    a.set(0, 1.0)
    a.set(1, 2.0)
    a.set(2, 3.0)
    Tensor b = d.tensor(3)
    b.set(0, 10.0)
    b.set(1, 20.0)
    b.set(2, 30.0)
    Tensor c = d.tensor(0)
    d.vecadd(a, b, c)
    printl(d.name(), " ", c.get(0), " ", c.get(2), " dot=", d.dot(a, b), " sum=", d.sum(a))
    return 0
```

Output (compiled with `--module-path sdk`):

```
cpu 11 33 dot=140 sum=6
```

`d.tensor(n)` allocates space for `n` floats; `set(i, v)` and `get(i)` read and
write elements. `d.vecadd(a, b, c)` computes `c = a + b`, `dot` is the dot
product, `sum` adds all elements. See `sdk/README.md` for the full API, the
double-precision `Tensor64` variants, and the GPU backends.

---

## 23. The standard library and jip

`libraries/` is the Ijr++ standard library catalog. Each package is a
directory of `.ijr` modules with tests, imported as `ijr::<name>`:

- `ijr::math` - `gcd`, `isqrt`, `ipow`, `is_prime`, `min`, `max`, ...
- `ijr::str` - `trim`, `split`, `join`, `replace`, `to_upper`, ...
- `ijr::collections` - generic `Stack[T]`, `Queue[T]`, `contains`, ...

```ijr
import ijr::math

func main() -> int:
    printl(gcd(12, 18), " ", isqrt(49), " ", ipow(2, 10))
    return 0
```

Output:

```
6 7 1024
```

Many more packages are ported from the Python standard library: `json`, `csv`,
`datetime`, `heapq`, `fractions`, `hashlib`, `pathlib` and so on. See
`libraries/catalog.txt`.

`jip` is the package manager. It installs packages into `libs/ijr/` (Ijr++),
`libs/cpp/` and `libs/c/` (C/C++), or through `pip` (Python):

```sh
./jip init
./jip install ijr::math
./jip install cpp::fmt
./jip list
./jip search json
./jip remove ijr::math
```

Ad-hoc URLs skip the registry:

```sh
./jip install url::cpp::https://github.com/fmtlib/fmt.git
```

---

## 24. Testing your code

A `.rsijr` file is a **testbench**: an ordinary Ijr++ program that imports a
library and checks it, usually by returning a nonzero code on failure. Run it
with `ijr-compile test`:

```ijr
` lib.ijr
func twice(int(x)) -> int:
    return x * 2
```

```ijr
` tb.rsijr
import ijr::lib

func main() -> int:
    if twice(21) != 42:
        return 1
    printl("testbench ok")
    return 0
```

```sh
./ijr-compile test ./lib.ijr ./tb.rsijr
```

Output:

```
[external-error] running under ASan+UBSan...
testbench ok
[external-error] exit code: 0
```

Exit code 0 means success. Add `--internal-error` or `--external-error` to run
under address/undefined-behavior sanitizers, which catch memory bugs and leaks.
The repository's own suite is `make test sema codegen module e2e ...`.

---

## 25. Gotchas

- **No semicolons.** One statement per line, and expressions cannot span
  lines (except inside parentheses).
- **Indentation is grammar.** Four spaces is the convention; be consistent.
- **Backtick comments.** `#` is not a comment.
- **`printl(bool)` prints `1`/`0`.** Use an f-string or a ternary for words.
- **Narrow integers print as characters.** `b'8` values need `int(x)` in
  `printl`.
- **`int` is 32-bit** and wraps on overflow (guaranteed, not undefined).
  Use `b'64` or `IjrBig` when you need more.
- **Integer division truncates.** `7 / 2` is `3`; use a float for `3.5`.
- **`else if` exists; `elif` does not.**
- **Generics use square brackets:** `Box[int]`, not `Box<int>`.
- **Some names are reserved.** `from`, `out`, `in`, `new`, `self`, `ref`,
  `array`, `alloc` and others are keywords; `double` is a C++ keyword and
  cannot be an Ijr identifier either.
- **No garbage collector.** `new`/`alloc`/`malloc` memory must be `delete`d or
  `free`d.
- **Class values are copied.** Storing a derived object in a base variable
  slices it; use a pointer to keep the derived type.
- **`super()` is parsed but not lowered** by the compiled backend; use
  `Base::method()`.
- **Default arguments are safest in the outer parameter list:**
  `int(exp = 2)` works, while nesting a grouped parameter around it can
  confuse the parser.
- **The C++ step is visible.** Use `--keep-cpp` when you need to see what was
  generated.
