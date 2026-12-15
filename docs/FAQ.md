# Ijr++ FAQ

Short answers to the questions that come up first. Each answer points to the
full explanation in [GUIDE.md](GUIDE.md) when there is one.

---

## Getting started

### What is Ijr++?

A small, statically typed programming language that compiles to C++17. You
write `.ijr` files; `ijr-compile` turns them into native programs. "Statically
typed" means every value's type is known before the program runs.

### Do I need to know C++ to use it?

No. You write Ijr++. The compiler emits C++, which is why Ijr++ can also call C
and C++ libraries directly - but you only need that when you want it.
[§1](GUIDE.md#1-your-first-program)

### How do I run my first program?

```ijr
func main() -> int:
    printl("Hello, Ijr++!")
    return 0
```

```sh
./ijr-compile hello.ijr
./hello
```

[§1](GUIDE.md#1-your-first-program) [§2](GUIDE.md#2-compiling-and-running)

### Why does `main` return an `int`?

It is the program's **exit code**. `0` means success; anything else means
failure. The operating system and shell can read it (`echo $?` in a shell).
[§1](GUIDE.md#1-your-first-program)

### How do I run something quickly without waiting for the C++ compiler?

Use the interpreter:

```sh
./ijr-interpreter --run hello.ijr
./ijr-interpreter --repl
```

[§2](GUIDE.md#2-compiling-and-running)

### Why did I get a "module not found" error for a file next to my program?

The module search roots are `stdlib/`, `libs/ijr/`, `--module-path` roots, and
the directory part of the source path. A bare filename has no directory part,
so `import ijr::lib` in `tb.rsijr` does not find `./lib.ijr`. Compile with
`./` paths, or put the module in `stdlib/`:

```sh
./ijr-compile test ./lib.ijr ./tb.rsijr
```

[§16](GUIDE.md#16-modules-and-imports) [§24](GUIDE.md#24-testing-your-code)

---

## Values and output

### Why does `printl(true)` print `1` instead of `true`?

`printl` streams the value through C++, where a `bool` prints as `1`/`0`. For
words, use an f-string or a ternary:

```ijr
printl(f"{true}")          ` true
printl(true ? "yes" : "no") ` yes
```

[§4](GUIDE.md#4-variables-and-types)

### Why does `printl` print a strange character for a `b'8` value?

`b'8` is an 8-bit integer, which the C++ stream treats as a character. Convert
it first: `printl(int(x))`. The same applies to the fields of a `data` record
built with small `$b'` widths.
[§4](GUIDE.md#4-variables-and-types) [§21](GUIDE.md#21-low-level-controls)

### Can I print a whole array?

Yes - `printl` prints arrays, nested arrays and C++ vectors:

```ijr
array[int] xs = [1, 2, 3]
printl(xs)                  ` [1, 2, 3]
```

It does not print `std::map` or your own classes; give a class a method that
builds a string instead.
[§7](GUIDE.md#7-arrays)

### Can I declare several variables at once?

Yes, when they share a type:

```ijr
int x = 1, y = 2
str a, b
```

[§4](GUIDE.md#4-variables-and-types)

### Why is `7 / 2` equal to `3`?

Both operands are integers, so you get integer division (the fraction is
discarded). Use a float: `7.0 / 2.0` is `3.5`.
[§5](GUIDE.md#5-expressions-and-operators)

### Why did my `int` become negative after adding two large numbers?

An `int` is 32 bits and wraps around on overflow, like C++ `int`. For wider
values use `b'64` or `IjrBig` (`b'IDK`).
[§4](GUIDE.md#4-variables-and-types) [§25](GUIDE.md#25-gotchas)

### What is `b'IDK`?

An arbitrary-width integer (`IjrBig`): "I don't know how big this needs to be".
It grows as needed, at the cost of being slower than a fixed-width int.
[§4](GUIDE.md#4-variables-and-types)

### What is the difference between `Dyn` and `Any`?

`Dyn` is a variant of `int`, `double`, `str` and `bool` (also the runtime form of
a type union like `int|str`). `Any` can hold any type at all, including your
classes. `Dyn` supports arithmetic and comparisons directly; numbers inside it
are doubles, so they print with decimals.
[§4](GUIDE.md#4-variables-and-types)

---

## Functions, classes and memory

### Why does passing an `array[T]` to a function not change the caller's array?

Like every Ijr value, an array is passed by value: the parameter is a copy (a
`std::vector` copy). Use a reference when the function should change the
original:

```ijr
func add_one(ref array[int](xs)) -> nothing:
    xs.push_back(1)
```

`ref` is a writable alias, `out` is a write-only one, and `$const` is a
read-only one that avoids copying.
[§11](GUIDE.md#11-scope-references-and-parameter-modes)

### When should I use `ref`, `out`, `$const` or a pointer?

- `$const T(x)` - big read-only input; avoids a copy.
- `ref T(x)` - the function reads and writes the caller's value.
- `out T(x)` - the function only writes it.
- `T*(p)` / `new` - the value must outlive the call or be shared; you manage
  its lifetime explicitly.

[§11](GUIDE.md#11-scope-references-and-parameter-modes)
[§15](GUIDE.md#15-pointers-and-memory)

### Why is my `Dog` behaving like an `Animal`?

Class values have C++ **value semantics**: `Animal a = d` copies only the
`Animal` part ("slices" it), and method calls dispatch statically on the
variable's type. Keep the `Dog` type, or use a pointer (`Dog*`).
[§12](GUIDE.md#12-classes-and-objects)

### Why doesn't `super()` work?

It is parsed but the compiled backend does not currently lower it to a base
call. Name the base class instead:

```ijr
Public func name(child: self) -> str:
    return Base::name() + "-child"
```

[§12](GUIDE.md#12-classes-and-objects)

### Who frees the memory from `new` / `alloc` / `malloc`?

You do. Ijr++ has no garbage collector. Every `new`/`alloc`/`malloc` needs a
matching `delete`/`free`. `array`, `str` and classes own their contents
automatically (C++ RAII), so ordinary values need no manual cleanup.
[§15](GUIDE.md#15-pointers-and-memory)

### What does `p->&a` mean?

It accesses member `a` through pointer `p`. The `&` is optional:
`p->a` is the same. `*p` dereferences the pointer to the object itself.
[§15](GUIDE.md#15-pointers-and-memory)

---

## Errors

### How do I throw an error?

Declare an `ERROR class`, mark the raiser `@Risk Try`, and use
`call @ERROR E(args)`:

```ijr
ERROR class Boom(int(code)) -> str:
    Public func InMySelf(child: self, int(code)) -> str:
        return f"boom {code}"

@Risk
Try func risky(int(code)) -> int:
    if code < 0:
        call @ERROR Boom(code)
    return code
```

[§14](GUIDE.md#14-errors)

### How do I catch it?

With an `else` arm at the call site. `#error` is the caught message text:

```ijr
int x = risky(-1) else (printl(#error); 0)
```

[§14](GUIDE.md#14-errors)

### Why does my error kill the program anyway?

The error was not caught: every call that can raise needs an `else` arm (or a
`@Risk Except` handler). A `@Risk Try` function does not swallow its own error;
it propagates it to the caller.
[§14](GUIDE.md#14-errors)

### Can I catch division by zero?

Yes, it is raised like any other error:

```ijr
int q = 7 / z else (0)
```

[§14](GUIDE.md#14-errors)

---

## Language features

### Does Ijr++ have `match` / `when`, `switch` or `enum`?

There is no `match`/`when` or `switch` statement, and no language-level `enum`.
Use `if` / `else if` chains for choices. An `enum` helper library exists in
`libraries/enum`.
[§8](GUIDE.md#8-making-decisions)

### Does Ijr++ have `defer`?

No `defer` statement. Use a `scoped` declaration (RAII: the value is destroyed
at the end of the block), or write the cleanup explicitly.
[§11](GUIDE.md#11-scope-references-and-parameter-modes)

### Does Ijr++ have `goto` and labels?

No. Use `while`/`for` with `break` and `continue`.
[§9](GUIDE.md#9-loops)

### Can I write inline assembly with `$asm`?

There is no inline `$asm`. You can:
- use `$insn(...)` for exact CPU instructions (`popcnt`, `clz`, `ctz`, ...),
- call C/C++ through `include`/`import c::...`,
- write a `.s` file and `import asm::name` with an `ext::` binding.

[§21](GUIDE.md#21-low-level-controls) [§16](GUIDE.md#16-modules-and-imports)

### Can a method be `virtual` or `const`?

Methods do not take `virtual`/`const` qualifiers. Ijr++ uses C++ value
semantics and static dispatch; for the base implementation use
`Base::method()`. `$const` is a parameter mode, not a method mode.
[§12](GUIDE.md#12-classes-and-objects)

### Can I write a parameter with just a type, like `func f(int)`?

No - every parameter needs a name: `func f(int(x))` or `func f(x : int)`.
[§10](GUIDE.md#10-functions)

### Can a signal carry several values?

A signal has exactly one payload type. Use a class with several fields as the
payload:

```ijr
class Payload(int(a), int(b)):
    Public func sum(child: self) -> int:
        return self.a + self.b

class Button():
    signal clicked: Payload
```

[§12](GUIDE.md#12-classes-and-objects)

### Can a property be read-only?

A property is always a getter plus a setter (`get` and `set(v)` are both
required). For read-only access, write a plain method.
[§12](GUIDE.md#12-classes-and-objects)

### Why square brackets for generics (`Box[int]`) instead of angle brackets?

`<` and `>` are comparison operators in Ijr++, so `[]` is unambiguous:
`Box[int]` is a type, `a < b` is a comparison.
[§13](GUIDE.md#13-generics)

### Can a generic be constrained on a class?

Yes - put `where T: Base` after the class header, before the colon:

```ijr
temp@type[T] class Kennel(int(capacity)) where T: Animal:
```

[§13](GUIDE.md#13-generics)

### Can I pass more than one explicit template argument at a call?

Yes: `f[T1, T2](args)`, including C++ templates such as
`std::map[int, str]()`.
[§13](GUIDE.md#13-generics)

### Why doesn't `#` start a comment?

Comments are backticks in Ijr++:

```ijr
` this is a comment
int x = 1   ` and so is this
```

`#` is reserved for forms such as `#error`.
[§3](GUIDE.md#3-comments-lines-and-indentation)

### Why can't I use a semicolon or split an expression across lines?

Ijr++ uses one statement per line and indentation for blocks; there is no `;`
separator. Expressions may span lines only inside parentheses.
[§3](GUIDE.md#3-comments-lines-and-indentation)

### Why can't I name a variable `from`, `out`, `in` or `double`?

They are reserved: `from`, `out`, `in`, `new`, `self`, `ref`, `array` and
others are Ijr keywords, and `double` is a C++ keyword that the generated code
cannot use as an identifier.
[§25](GUIDE.md#25-gotchas)

---

## Where to go next

- [GUIDE.md](GUIDE.md) - the full tutorial.
- [SNIPPETS.md](SNIPPETS.md) - feature-to-example index.
- `LANG.md` - the reference.
- `examples/` and `tests/` - real, runnable programs.
