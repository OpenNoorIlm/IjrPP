# Python 3.14 standard library port status

## Verdict

This port covers the **pure-logic** part of the Python 3.14 standard library
in Ijr++: 84 of the 186 modules in `stdlib_python3_14.jsonl` are ported
(each with a `*_test.ijr`), 102 are skipped for an explicit reason, and
0 are left unreasoned.  It is complete for that scope.

"Ported" means the module's pure algorithms are rewritten in Ijr++ with no
CPython, Cython or C extension behind them.  Modules that are only partly
pure are judged as a whole: when the non-pure part is what the module is for
(a runner, an OS binding, an interpreter hook), the module is skipped, and
any pure piece worth extracting was put in a neighbouring package
(`encodings` aliases in `codecs`, `pstats` reports, `email` header parsing,
`genericpath` helpers in `posixpath`).  GUI, network, threading, process and
filesystem bindings are out of scope; so are modules that need CPython's
dynamic object model or its `unicodedata` tables.

Six packages are not lines of the module list: `dict`, `str` and `web` are
Ijr++-specific libraries, `integration` is a test-only cross-package check,
`templatelib` is `string.templatelib`, and `sre` covers `sre_constants` and
`sre_parse`.

## Module table

| module | status | package / reason |
|---|---|---|
| `abc` | skipped | metaclass machinery; Ijr++ classes are static (numbers ports the numeric tower) |
| `annotationlib` | skipped | runtime annotation introspection |
| `argparse` | ported | ijr::argparse |
| `array` | skipped | C extension (array.array) |
| `ast` | skipped | CPython AST and parser |
| `asyncio` | skipped | event loop and OS I/O |
| `atexit` | skipped | interpreter shutdown hooks |
| `base64` | ported | ijr::base64 |
| `bdb` | skipped | debugger hooks into the interpreter |
| `binascii` | ported | ijr::binascii |
| `bisect` | ported | ijr::bisect |
| `builtins` | skipped | interpreter builtin namespace |
| `bz2` | skipped | C extension (libbz2) |
| `cProfile` | skipped | C profiler (pstats covers the report side) |
| `calendar` | ported | ijr::calendar |
| `cmath` | ported | ijr::cmath |
| `cmd` | ported | ijr::cmd |
| `code` | skipped | interpreter code objects |
| `codecs` | ported | ijr::codecs |
| `codeop` | skipped | compiles Python source |
| `collections` | ported | ijr::collections |
| `colorsys` | ported | ijr::colorsys |
| `compileall` | skipped | bytecode compiler |
| `compression` | skipped | gzip/bz2/lzma are C-backed |
| `concurrent` | skipped | threads and processes |
| `configparser` | ported | ijr::configparser |
| `contextlib` | ported | ijr::contextlib |
| `contextvars` | skipped | interpreter context state |
| `copy` | ported | ijr::copy |
| `copyreg` | skipped | registry over the Python object model (pickle covers protocol-0 values) |
| `csv` | ported | ijr::csv |
| `ctypes` | skipped | C FFI |
| `curses` | skipped | terminal C library |
| `dataclasses` | skipped | runtime class creation and introspection |
| `datetime` | ported | ijr::datetime |
| `dbm` | skipped | OS database files |
| `decimal` | ported | ijr::decimal |
| `difflib` | ported | ijr::difflib |
| `dis` | skipped | CPython bytecode disassembly |
| `doctest` | skipped | runs examples through the interpreter (needs exec); its pure parser/checker are in ijr::doctest |
| `email` | ported | ijr::email |
| `encodings` | skipped | codec modules are C-backed or duplicate codecs/base64/quopri; the pure registry part is in codecs |
| `ensurepip` | skipped | bundles pip wheels |
| `enum` | ported | ijr::enum |
| `errno` | ported | ijr::errno |
| `faulthandler` | skipped | C signal handler |
| `fcntl` | skipped | OS file descriptors |
| `filecmp` | skipped | filesystem stat and file IO |
| `fileinput` | skipped | file/stdin IO |
| `fnmatch` | ported | ijr::fnmatch |
| `fractions` | ported | ijr::fractions |
| `ftplib` | skipped | network |
| `functools` | ported | ijr::functools |
| `gc` | skipped | interpreter garbage collector |
| `genericpath` | skipped | OS stat/path existence; its pure helpers live in posixpath/ntpath |
| `getopt` | ported | ijr::getopt |
| `getpass` | skipped | terminal/OS input |
| `gettext` | ported | ijr::gettext |
| `glob` | ported | ijr::glob |
| `graphlib` | ported | ijr::graphlib |
| `grp` | skipped | C extension (group database) |
| `gzip` | skipped | zlib compression plus file IO |
| `hashlib` | ported | ijr::hashlib |
| `heapq` | ported | ijr::heapq |
| `hmac` | ported | ijr::hmac |
| `html` | ported | ijr::html |
| `http` | ported | ijr::http |
| `imaplib` | skipped | network |
| `importlib` | skipped | import machinery |
| `inspect` | skipped | interpreter introspection |
| `io` | skipped | OS streams and C IO |
| `ipaddress` | ported | ijr::ipaddress |
| `itertools` | ported | ijr::itertools |
| `json` | ported | ijr::json |
| `keyword` | ported | ijr::keyword |
| `linecache` | skipped | file IO |
| `locale` | ported | ijr::locale |
| `logging` | ported | ijr::logging |
| `lzma` | skipped | C extension (liblzma) |
| `mailbox` | skipped | mailbox/maildir file IO (email covers header parsing) |
| `marshal` | skipped | CPython serialization |
| `math` | ported | ijr::math |
| `mimetypes` | ported | ijr::mimetypes |
| `mmap` | skipped | OS memory mapping |
| `modulefinder` | skipped | import machinery |
| `multiprocessing` | skipped | processes and threads |
| `netrc` | ported | ijr::netrc |
| `ntpath` | ported | ijr::ntpath |
| `nturl2path` | skipped | deprecated in 3.14; urllib.parse plus Windows paths |
| `numbers` | ported | ijr::numbers |
| `opcode` | skipped | CPython bytecode tables |
| `operator` | ported | ijr::operator |
| `optparse` | ported | ijr::optparse |
| `os` | skipped | OS interface |
| `pathlib` | ported | ijr::pathlib |
| `pdb` | skipped | interactive debugger |
| `pickle` | ported | ijr::pickle |
| `pickletools` | ported | ijr::pickletools |
| `pkgutil` | skipped | import machinery |
| `platform` | skipped | OS/CPU introspection |
| `plistlib` | ported | ijr::plistlib |
| `poplib` | skipped | network |
| `posix` | skipped | OS interface (C) |
| `posixpath` | ported | ijr::posixpath |
| `pprint` | ported | ijr::pprint |
| `profile` | skipped | interpreter profiler (pstats covers reports) |
| `pstats` | ported | ijr::pstats |
| `pty` | skipped | OS pseudo-terminals |
| `pwd` | skipped | C extension (password database) |
| `py_compile` | skipped | bytecode compiler |
| `pyclbr` | skipped | Python-source class browser; needs import machinery |
| `pydoc` | skipped | documentation generator tied to imports |
| `pydoc_data` | skipped | documentation text tables for pydoc |
| `pyexpat` | skipped | C extension (expat) |
| `queue` | ported | ijr::queue |
| `quopri` | ported | ijr::quopri |
| `random` | ported | ijr::random |
| `re` | ported | ijr::re |
| `readline` | skipped | GNU readline C extension |
| `reprlib` | ported | ijr::reprlib |
| `resource` | skipped | OS resource limits |
| `rlcompleter` | skipped | readline-based completion |
| `runpy` | skipped | runs Python modules |
| `sched` | ported | ijr::sched |
| `secrets` | skipped | needs OS entropy (random covers the generator) |
| `select` | skipped | OS I/O multiplexing |
| `selectors` | skipped | OS I/O multiplexing |
| `shelve` | skipped | dbm-backed persistence |
| `shlex` | ported | ijr::shlex |
| `shutil` | ported | ijr::shutil |
| `signal` | skipped | OS signals |
| `site` | skipped | interpreter startup paths |
| `smtplib` | skipped | network |
| `socket` | skipped | OS network |
| `socketserver` | skipped | network |
| `sqlite3` | skipped | C extension (SQLite) |
| `sre_compile` | skipped | compiler half of sre; the sre package covers constants and parsing |
| `sre_constants` | ported | ijr::sre (opcode/category constants) |
| `sre_parse` | ported | ijr::sre (pattern parser subset) |
| `ssl` | skipped | C extension (OpenSSL) |
| `stat` | ported | ijr::stat |
| `statistics` | ported | ijr::statistics |
| `string` | ported | ijr::string |
| `stringprep` | skipped | Unicode 3.2 tables plus unicodedata categories/normalization/bidi |
| `struct` | ported | ijr::struct |
| `subprocess` | skipped | processes and OS |
| `symtable` | skipped | C extension and interpreter |
| `sys` | skipped | interpreter |
| `sysconfig` | skipped | OS/build paths |
| `syslog` | skipped | C system logger |
| `tabnanny` | ported | ijr::tabnanny |
| `tarfile` | ported | ijr::tarfile |
| `tempfile` | skipped | OS temporary files |
| `termios` | skipped | C terminal control |
| `textwrap` | ported | ijr::textwrap |
| `threading` | skipped | OS threads |
| `time` | skipped | C/OS clock |
| `timeit` | ported | ijr::timeit |
| `tkinter` | skipped | GUI toolkit |
| `token` | ported | ijr::token |
| `tokenize` | ported | ijr::tokenize |
| `tomllib` | ported | ijr::tomllib |
| `trace` | skipped | interpreter tracing |
| `traceback` | ported | ijr::traceback |
| `tracemalloc` | skipped | interpreter memory tracing |
| `tty` | skipped | OS terminal modes |
| `turtle` | skipped | tkinter GUI |
| `types` | ported | ijr::types |
| `typing` | ported | ijr::typing |
| `unicodedata` | skipped | C extension (Unicode database) |
| `unittest` | ported | ijr::unittest |
| `urllib` | ported | ijr::urllib |
| `uuid` | ported | ijr::uuid |
| `venv` | skipped | creates environments on disk |
| `warnings` | ported | ijr::warnings |
| `wave` | ported | ijr::wave |
| `weakref` | skipped | interpreter object model |
| `webbrowser` | skipped | launches OS browsers |
| `wsgiref` | ported | ijr::wsgiref |
| `xml` | ported | ijr::xml |
| `xmlrpc` | skipped | network RPC |
| `zipapp` | skipped | packaging built on zipfile plus filesystem |
| `zipfile` | ported | ijr::zipfile |
| `zipimport` | skipped | import machinery |
| `zlib` | skipped | C extension (zlib) |
| `zoneinfo` | skipped | OS time-zone database plus datetime |

## Language limitations found while porting

These are Ijr++ language issues (not library bugs) hit by the ports, each
with a minimal repro.  They feed the Ijr++ work.

- `str.find` returns an unsigned `size_t` npos, so `>= 0` is always true:

      func main() -> int:
          str s = "abc"
          if s.find("z") >= 0: return 1   ` returns 1, but "z" is not there
          return 0

  `== -1` works; or assign the result to an `int` first (`int hit = s.find(...)`).

- An empty array literal has no element type to infer at a typed parameter:

      func size_of(array[int](xs)) -> int:
          return xs.size()
      func main() -> int:
          return size_of([])   ` std::vector{} deduction fails

  Declare a typed empty array first.

- `int` is 32-bit and wraps: a 64-bit value silently truncates.

      func main() -> int:
          int x = 281474976710655   ` becomes -1
          printl(x)
          return 0

  This is why `struct` has no `q/Q`, `UUID` splits the 48-bit node into
  `node_hi`/`node_lo`, and TOML integers outside the range wrap.

- An inline `if` body cannot be followed by `else:`:

      func f(int(z)) -> int:
          if z > 0: return 1
          else: return 2

  Fails with "unexpected token 'else'"; use a block `if`.

- `array[T]` parameters are passed by value (a copy), so a read-only helper
  called in a loop over a large array is quadratic.  Use `ref array[T]`:

      func count(array[int](xs)) -> int:   ` copies xs on every call
          return xs.size()

- Function arguments are not evaluated left-to-right (observed right-to-left
  on this backend), so side effects in one argument list differ from Python:

      class Ctr():
          Public int n = 0
          Public func bump(child: self) -> int:
              self.n += 1
              return self.n

      func main() -> int:
          Ctr c
          printl(c.bump(), " ", c.bump(), " ", c.bump())   ` prints 3 2 1
          return 0

  Python prints `1 2 3`.  Split the calls into separate statements when the
  order matters.
