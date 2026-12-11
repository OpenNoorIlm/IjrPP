# Ijr++ Language Reference

This is a reference for the Ijr++ grammar as implemented by the compiler in
this repository. Ijr++ transpiles to C++17: `ijr-parse` builds the AST,
resolves imports, runs semantic checks, and emits C++; `ijr-compile` then calls
`g++` and runs the binary.

## Source form

- Blocks are indentation-based (spaces), like Python. A line ending in `:`
  opens a block.
- Comments start with a backtick and run to the end of the line:

      ` this is a comment
      x := 1   ` and so is this

  `#` is not a comment (it is the `#error` sigil).
- Newlines are significant outside of parenthesised expressions.

## Lexical elements

- Identifiers: letters, digits, `_`, starting with a letter or `_`.
  Case-sensitive: `Public` is a keyword, `public` is an identifier.
- Keywords include: `import using class data func return for while if else
  inherits self SELF static scoped ref out signal emit property include simd
  from as alloc new free delete array FLOAT INT BOOL ERROR call Risk Try Except
  not and or break continue`.
- String literals are double quoted; f-strings are prefixed with `f` and embed
  expressions in braces: `f"Not found: {id}"`.
- Backtick comments, `$b'` bit widths, and `@` packing are handled by the
  lexer as special forms.

## Types

| Ijr++                 | C++                          |
|-----------------------|------------------------------|
| `int`                 | `int`                        |
| `float`               | `float` / `double`           |
| `str`                 | `std::string`                |
| `bool`                | `bool`                       |
| `void`, `nothing`     | `void`                       |
| `T*`                  | `T*`                         |
| `array[T]`            | `std::vector<T>`             |
| `Foo[int, str]`       | `Foo<int, std::string>`      |
| `int|str`             | `ijr::Dyn` (type union)       |
| `Dyn`                 | `ijr::Dyn`                   |
| `Any`                 | `ijr::Any`                   |
| `IjrBig`              | `ijr::IjrBig` (big integer)   |
| `SIMD::T`             | `ijr::SIMD<T>`               |

Type unions (`int|str|bool`) are dynamic values at runtime and can appear in
return types, variable declarations, parameters (both `T(v)` and `v : T`),
fields, properties, and generic arguments such as `array[int|str]`. `Dyn`
holds
`int`, `double`, `std::string`, or `bool`; `Any` wraps `std::any` and can hold
anything, including user classes.

## Declarations

### Imports and namespaces

    import ijr::math                 ` Ijr++ module (searched in stdlib/, libs/ijr/, ...)
    import cpp::vector               ` C++ #include <vector>
    import c::stdio <h>             ` C header: #include <stdio.h>
    using @std                      ` namespace shortcut

`ijr::` modules are merged into the program. `cpp::`/`c::` imports pass
through as C++ includes. A module can be imported from a subdirectory:
`import ijr::pkg::util`.

### Functions

    func add(int(a), int(b)) -> int:
        return a + b

    func sum(xs : array[int]) -> int:
        return 0

    func sq(int(x)) -> int: x * x       ` expression body

Parameters may be written `Type(name)` or `name : Type`. A parameter can be:

- `$const T(x)`   -> `const T&`
- `ref T(x)`      -> `T&`
- `out T(x)`      -> `T&`
- `T@(a, b)`      -> grouped (packed) fields, e.g. `int@(x,y,z)`
- `T(xs)...`      -> variadic tail, collected into `array[T]`; must be last
- `T(x = expr)`   -> default argument

Return types can be `-> T`, `-> int|str` (union), `-> auto` (multiple returns),
or named results:

    func divmod(int(a), int(b)) -> (int(q), int(r)):
        q = a / b
        r = a - q * b
        return                     ` bare return yields q, r as a tuple

Multiple values are returned with `return a, b` and destructured with
`(x, y) := f()`.

### Classes

    Public class Animal(int(legs)):
        Public str name = "animal"
        Public func speak(child: self) -> str:
            return "..."

    Public class Dog(inherits: Animal):
        Public func speak(child: self) -> str:
            return "woof"

- Access modifiers: `Public`, `Private`, `Protected`, `Custom`.
- `inherits: A, B` supports multiple bases.
- Class parameters become members; methods take exactly one `child: self`
  parameter (static methods take none).
- Constructors are named `InMySelf`, destructors `Del`; `super()` calls the
  base implementation.
- Fields can be `static`, have initializers, and signals:

      class Btn:
          signal clicked: int
          func press(child: self, int(x)) -> nothing:
              emit clicked(x)

- Properties generate a getter/setter pair:

      class Pt:
          int _x
          property x: int get: return _x set(v): _x = v

      Pt p = Pt()
      p.x = 17

### Generics

    temp@type[T] class Box(int(value)):
        Public func get(child: self) -> T:
            return self.value

    temp@type[T] func identity(x : T) -> T:
        return x

    Box[int] b
    identity(9)

Value generics are supported too:

    temp@int[N] class Fixed():
        Public func val(child: self) -> int:
            return N

    temp@value[V] func vget() -> int:
        return V

    Fixed[7] f
    vget[3]()

### Data declarations

    FLOAT data Vec3(float@(x,y,z)) $b'32 -> nothing
    INT   data Pair(int@(a,b))     $b'4  -> nothing
    BOOL  data Flags(bool@(on,off)) $b'1 -> nothing

`$b'N` selects the field width; `$b'IDK` leaves it dynamic. `@` marks the
field group as SIMD packing.

### Error classes

    ERROR class NotFound(int(id), inherits: Exception) -> str:
        Public func InMySelf(child: self, int(id)) -> str:
            super().InMySelf(..)
            self.message = f"Not found: {id}"

## Statements

    name := expr                   ` inferred type
    name : Type = expr
    Type name = expr
    Type name                      ` default-initialized
    scoped Type name = expr        ` RAII-scoped
    ref Type name = lvalue         ` reference
    a = b                          ` assignment
    if cond: ... else: ...
    if cond: ... else if cond: ...
    while cond: ...
    for (int i = 0; i < n; i++): ...
    for x in xs: ...
    for (x in xs): ...
    break
    continue
    return
    return expr
    return expr else (fallback)    ` exception fallback
    call @ERROR E(args)            ` throw
    delete ptr
    $DYN x = expr                  ` force Dyn
    $ANY x = expr                  ` force Any
    $SIMD x := expr                ` SIMD binding (scalars broadcast)

Loop increments include `++`, `--`, `**` (double), `+n`, `-n`, `*n`, `//n`,
and `\n` (`i\n` means `i = n / i`).

## Expressions

- Literals: integers, floats, strings, f-strings, `true`, `false`, `null`.
- Arithmetic: `+ - * / // %`; comparisons `== != < > <= >=`; logic
  `and or not`; ternary `cond ? a : b`.
- Calls `f(a, b)`, indexing `a[i]`, member access `a.b`, pointer member access
  `p->&m`, dereference `*p`, address-of `&x`, lambdas `|x| x * 2` (closures
  capture by reference; `|x|:` takes a full block), array literals
  `[1, 2, 3]`, and tuple expressions `(a, b)`.
- Scoped names are expressions too: `Type::member` (`QObject::connect`,
  `std::filesystem::exists`, `Qt::AlignCenter`).
- Allocation: `alloc(T)` (with `else` fallback), `new T(args)`, `delete p`.
- `str(x)`, `int(x)`, `float(x)`, `bool(x)` conversions and `x.bits()`.
- `#error` is the current error value inside an `else` arm.

## Error handling

`@Risk Try` marks the guarded region and `@Risk Except` the handler:

    @Risk
    Try func risky(int(code)) -> int:
        if code < 0:
            call @ERROR Boom(code)
        return code

    func safe(int(code)) -> int:
        return risky(code) else (return -1)

`return X else (arm)` compiles to a try/catch around `X`; the arm runs when an
exception escapes. `#error` inside the arm is the caught message. The
sanitizer modes (`--internal-error`, `--external-error`) run programs under
ASan/UBSan/leak detection.

## SIMD

`SIMD::T` is a portable lane vector of `T`; `SIMD::IDK` uses a dynamic element
type. `$SIMD` marks SIMD-oriented bindings, classes, and functions.

    func vec() -> int:
        a : SIMD::int = 2          ` broadcast
        b : SIMD::int = 3
        c := a + b                ` elementwise
        c[0] = 10                 ` lane access
        $SIMD d := 7
        return c[0] + d[0]

`--simd-sdk` selects the target: `intel`/`amd` (8 lanes, x86 intrinsics
header), `arm` (4 lanes, NEON header), `riscv` (4 lanes, RISC-V vector
header), `none` (4 portable lanes, the default). Native headers are only
included when compiling for the matching architecture.

## Qt projects

`ijr-compile` can package a program as a Qt application. Two modes:

- **outbuild** (`--outbuild-qt`): write a complete CMake project so you can
  keep working in Qt Creator. The output directory (from `-o`, or
  `<source>_qt`) contains:

      CMakeLists.txt
      README.md
      include/generated.hpp    entry point of the Ijr++ program
      include/mainwindow.hpp   starter QMainWindow (widgets mode)
      src/generated.cpp        the transpiled program (main -> ijr_main)
      src/main.cpp             Qt bootstrap (QApplication)
      src/mainwindow.cpp

- **inbuilt** (`--inbuilt-qt`): write the same project into the cache,
  configure and build it with CMake against an installed Qt, and copy the
  resulting binary to the output path. Requires `--qt-folder <Qt root>`
  (the value is passed as `CMAKE_PREFIX_PATH`).

`--qt-project` chooses inbuilt when `--qt-folder` is given, outbuild
otherwise. Additional flags:

| flag | meaning |
|------|---------|
| `--qt-folder <dir>` | Qt installation root (e.g. `/opt/Qt/6.7.0/gcc_64`) |
| `--qt-version 5\|6` | force a Qt major version (default: auto) |
| `--qt-name <name>` | project/executable name (default: source stem) |
| `--qt-console` | `QCoreApplication` instead of `QApplication` |
| `--qt-qml` | Qt Quick application (QML window) instead of widgets |
| `--release` / `--debug` | CMake build type (Release by default) |

With `--qt-qml` the project uses Qt Quick: `qml/main.qml` and
`resources.qrc` are generated and the bootstrap uses `QGuiApplication` +
`QQmlApplicationEngine` (requires the Qt Quick development package).

Outside Qt mode, `--cmake` emits a plain CMake project (`CMakeLists.txt`,
`main.cpp`, `README.md`) into the output directory instead of building.

The generated bootstrap owns `main()` and calls the Ijr++ `main` as
`ijr_main()` declared in `generated.hpp`.

## Runtime mapping notes

- Signals map to `ijr::Signal<Args...>` (a list of `std::function` slots).
- Properties map to `_get_`/`_set_` methods plus a proxy member.
- `$balloc`/`$alloc` classes become shared singletons (`Class_get()`).
- `@inline`, `@nodiscard`, `@deprecated`, `@noexcept`, `@pure`, `@constexpr`
  are accepted as meta annotations and recorded on the declaration.
- `temp@type[T]` becomes `template<typename T>`; `temp@int[N]` becomes
  `template<int N>`; `temp@value[V]` becomes `template<auto V>`.
