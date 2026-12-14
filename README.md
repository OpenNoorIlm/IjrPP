<p align="center"><img src="docs/logo.png" alt="Ijr++" width="112"></p>

# Ijr++

[![CI](https://github.com/OpenNoorIlm/IjrPP/actions/workflows/ci.yml/badge.svg)](https://github.com/OpenNoorIlm/IjrPP/actions/workflows/ci.yml)
[![Release](https://img.shields.io/github/v/release/OpenNoorIlm/IjrPP)](https://github.com/OpenNoorIlm/IjrPP/releases)
[![License: GPL-3.0](https://img.shields.io/badge/license-GPL--3.0-blue)](LICENSE)

**A small, statically typed language that compiles to modern C++17.**
It interops with C++ and Qt directly, and the generated code stays readable.

![Ijr++ Installer](docs/installer.png)

## Quick start

    make
    ./ijr-compile examples/hello.ijr && ./hello
    make jip && ./jip --help

Or install it with the Ijr-Installer (`installer/`, itself written in Ijr++).

## How it works

`ijr-parse` (also installed as the `ijr-compile` symlink) lexes and parses
`.ijr` sources, resolves imports, runs semantic checks, emits C++, and hands
that to `g++`.

## Build

    make          # builds ./ijr-parse and the ./ijr-compile symlink
    make jip      # builds the jip package manager

## Test

    make test sema codegen module importmerge e2e internal-error external-error \
         compile testbench fromimport brute leak-check leak-check-internal \
         clean-check jip-test
    make libraries-test   # the Ijr++ standard library catalog
    make interpreter-test # ijr-interpreter (fast debug runs + REPL)
    make notebook-test    # the Ijr-Notebook backend
    make sdk-test         # IjrSDK (AI compute, CPU backend)

`brute` is the feature-coverage suite: `tests/brute/brute.ijr` exercises every
language feature and `tests/brute/brute_tb.rsijr` asserts each one.

## Compile and run

    ./ijr-compile hello.ijr            # -> ./hello
    ./ijr-compile hello.ijr -o hi      # explicit output name
    ./ijr-compile hello.ijr --fast     # -O3 + -march=native
    ./ijr-compile lib.ijr tb.rsijr     # run a .rsijr testbench against a library

Useful flags: `-O0..-O3`, `--debug`, `--native`, `--no-cache`, `--keep-cpp`,
`-Xcc <g++ flag>`, `--link <linker flag>`, `--simd-sdk amd|intel|riscv|arm|none`,
`--internal-error`, `--external-error` (run under ASan/UBSan/leak detection;
`--link` flags are forwarded to the sanitizer build too, so C-library
testbenches work in that mode).

The front end can also be used on its own:

    ./ijr-parse --dump-ast file.ijr
    ./ijr-parse --check file.ijr
    ./ijr-parse --emit-cpp file.ijr
    ./ijr-parse --resolve file.ijr

## Interpret and notebook (fast debugging)

    ./ijr-interpreter --run hello.ijr    # run without g++ (milliseconds)
    ./ijr-interpreter --repl            # interactive session, declarations persist
    ./ijr-interpreter --kernel          # notebook kernel (plain stdin/stdout protocol)
    ./ijr-interpreter hello.ijr         # same as --run
    ./ijr-notebook                      # Qt Quick notebook: Jupyter-style cells

`ijr-interpreter` is a tree-walking interpreter for quick edit-run cycles while
debugging; `ijr-compile` remains the release path (and the full language).
The notebook keeps ONE interpreter session for every cell - a kernel process
defined by `notebook/kernel.json` and driven by `notebook/kernel.ijr` - so
declarations made in one cell are visible in the next. A **Normal** cell is
top-level code (class/function declarations, imports); a **Main** cell is the
body of `main()` and is indented into it automatically. `import` inside a cell
resolves like in a file program, from the kernel's working directory plus
`IJR_MODULE_PATH`. Output is prefixed with the cell's execution count, errors do
not kill the session, a cell that runs too long is interrupted
(`IJR_CELL_TIMEOUT_MS`, default 60000, `0` disables it), and "Restart" clears
every declaration. Legacy notebooks (no cell kinds) load as Normal cells; a cell
that declares its own `main()` is flagged in the UI.
Files are either the plain `---cell---` format or Jupyter `.ipynb`: nbformat 4
is read and written (the cell kind lives in `metadata.ijr_kind`, code outputs
and execution counts are kept) and nbformat 3 is imported. Markdown cells are
rendered by the Qt preview and never executed; outputs (text, html, json, latex,
png/jpeg/svg images) and markdown attachments are shown in order, and ANSI
colors in stream text are rendered.

## A taste of the language

See `LANG.md` for the full language reference. Indentation-based blocks,
backtick comments (`#` is not a comment):

```
` fizzbuzz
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

Functions and types use either `Type(name)` or `name : Type`:

```
func add(int(a), int(b)) -> int:
    return a + b

func sum(xs : array[int]) -> int:
    int s = 0
    for (int i = 0; i < xs.size(); i++):
        s = s + xs[i]
    return s
```

Classes, generics, properties, signals, error classes:

```
Public class Animal(int(legs)):
    Public str name = "animal"
    Public func speak(child: self) -> str:
        return "..."

temp@type[T] class Box(int(value)):
    Public func get(child: self) -> T:
        return self.value

class Pt:
    int _x
    property x: int get: return _x set(v): _x = v

class Btn:
    signal clicked: int
    func press(child: self, int(x)) -> nothing:
        emit clicked(x)

ERROR class Boom(int(code)) -> str:
    Public func InMySelf(child: self, int(code)) -> str:
        return f"boom"
```

`@Risk Try` marks a function body as guarded; `expr else (arm)` supplies a
fallback. `Dyn` / `Any` hold dynamic values, `IjrBig` (`b'IDK`) is an
arbitrary-width integer.

Loops come in C-style (`for (int i = 0; i < n; i++):`), range-based
(`for x in xs:` or `for (x in xs):`), and `while` forms, with `break` and
`continue` available inside any loop.

More recent features:

```
` variadic tail: collected into array[T]
func total(int(xs)...) -> int:
    int s = 0
    for (int i = 0; i < xs.size(); i++):
        s = s + xs[i]
    return s

` named returns: bare `return` yields them
func divmod(int(a), int(b)) -> (int(q), int(r)):
    q = a / b
    r = a - q * b
    return

` value generics
temp@int[N] class Fixed():
    Public func val(child: self) -> int:
        return N

` SIMD lane vectors ($SIMD marks SIMD-oriented decls)
func vec() -> int:
    a : SIMD::int = 2
    b : SIMD::int = 3
    c := a + b
    $SIMD d := 7
    return c[0] + d[0]
```

`SIMD::T` is a lane vector of `T` (also `SIMD::IDK` for a dynamic element type):
it broadcasts scalars, supports elementwise `+ - * /`, and indexes lanes with
`x[i]`. `$SIMD x := e` declares a SIMD binding; `$SIMD` can also qualify a class
or function. `--simd-sdk` picks the target: `intel`/`amd` (8 lanes, x86
intrinsics header), `arm` (4 lanes, NEON header), `riscv` (4 lanes, vector
header), or `none` (4 portable lanes, the default).

## Qt projects

Native Qt support turns an Ijr++ program into a Qt application:

    ./ijr-compile app.ijr --qt-project -o MyApp        # emit a Qt Creator project
    ./ijr-compile app.ijr --outbuild-qt -o MyApp       # same, explicit
    ./ijr-compile app.ijr --inbuilt-qt --qt-folder /opt/Qt/6.7.0/gcc_64

- `--outbuild-qt` writes C++ sources, headers, `CMakeLists.txt` and a starter
  `MainWindow` into the output directory; open it in Qt Creator.
- `--inbuilt-qt` writes the same project into the cache, configures and builds
  it with CMake against the Qt installation given by `--qt-folder`, then copies
  the binary to the output path.
- `--qt-project` picks inbuilt when `--qt-folder` is given, outbuild otherwise.

Extra flags: `--qt-version 5|6`, `--qt-name <name>`, `--qt-console`
(`QCoreApplication` instead of `QApplication`), `--qt-qml` (Qt Quick
application with a QML window instead of widgets), and `--release` (default) /
`--debug`. The generated Qt `main()` calls the Ijr++ entry point as
`ijr_main()`.

Outside Qt mode, `--cmake` writes a plain CMake project (`CMakeLists.txt`,
`main.cpp`, `README.md`) to the output directory instead of compiling.

### $QML functions

In Qt Quick projects, functions marked `$QML` are exposed to QML as methods of
the `ijr` context object:

```ijr
$QML func greet(str(name)) -> str:
    return "Hello, " + name + "!"

$QML func add(int(a), int(b)) -> int:
    return a + b
```

```qml
Text { text: ijr.greet("QML") + " " + ijr.add(2, 3) }
```

Supported types are `str` (`QString`), `int`, `bool`, `float` (`double`) and
`array[str]` (`QStringList`). The compiler emits the bridge (`IjrQmlBridge`)
and the Qt project wires it up as the `ijr` context property.

### Ijr-Teacher

`teacher/` is a learning app built exactly this way: the backend (lessons,
code execution through the compiler, recommendations) is Ijr++ in
`teacher/lib.ijr`, and the UI is QML in `teacher/main.qml`.

    make teacher        # builds ./ijr-teacher
    make teacher-test   # backend tests

## Standard library

`libraries/` is the Ijr++ standard library catalog (see
`libraries/catalog.txt`): `math`, `str`, and `collections`. Each package is a
directory of `.ijr` modules with a `<name>_test.ijr`; `make libraries-test`
compiles and runs all of them.

## Packages

`jip` (itself written in Ijr++: `src/jip/jip.ijr`) installs packages by root:
`ijr` (Ijr++ sources into `libs/ijr/`), `cpp` and `c` (into `libs/cpp/` and
`libs/c/`), and `py` (pip). Registries live in `libs/registry/`.

    ./jip init
    ./jip install ijr::math
    ./jip install url::cpp::https://github.com/fmtlib/fmt.git   # ad-hoc URL
    ./jip list
    ./jip search json
    ./jip remove ijr::math

`url::<cpp|py|c|ijr>::<url>` (optionally `url::<root>::<name>::<url>`) skips the
registry: git URLs are cloned, `.tar.gz`/`.zip` are fetched and unpacked, other
URLs are downloaded, and `py` URLs go through pip.

## Ijr-Installer

`installer/` is the Ijr++ installer, written in Ijr++ itself (Qt Widgets GUI;
the Qt glue is generated by the compiler). It obtains an Ijr++ checkout
(clone/update from GitHub, or the current checkout), builds the compiler, and
installs:

    <prefix>/bin             ijr, ijr-compile, ijr-parse, jip
    <prefix>/libraries       the Ijr++ standard library
    <prefix>/libs/registry   jip registries
    <prefix>/stdlib          reserved for stdlib modules
    <prefix>/env.sh          IJR_HOME + PATH
    <prefix>/install.log     installer log

Build and run it:

    make installer        # builds ./ijr-installer (needs Qt Widgets)
    ./ijr-installer

The GUI has three actions: **Install** (build and copy everything, using the
clone checkbox or the current checkout), **Update** (compares
`<prefix>/.ver/commit` with GitHub and only reinstalls when a newer commit
exists; with no internet it leaves the installation untouched), and **Remove**
(deletes the managed binaries, libraries, registries, metadata and logs,
keeping the folder if it still has other files). `<prefix>/.ver/` stores the
installed `version` and `commit`.

`IJR_INSTALLER_AUTORUN=<prefix>` runs the install headless, and
`make installer-test` exercises the core (install, `.ver`, remove) and the GUI
end to end. The installer targets Linux and Windows: file operations use the
C++ standard library, and Windows uses `env.bat`, `xcopy` and a `mingw32-make`
fallback (Linux writes `env.sh`, uses `cp` and configures `~/.bashrc`).

## Layout

    src/lexer  src/parser  src/sema  src/codegen  src/module  src/jip  src/main.cpp
    tests/     unit / grammar / sema / codegen / module / e2e / brute / tb
    libraries/ the Ijr++ standard library catalog
    installer/ the Ijr++ installer (written in Ijr++, Qt Widgets)
    libs/      package registries
    benchmarks examples Programs
