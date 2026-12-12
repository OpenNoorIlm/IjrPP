# Contributing to Ijr++

Thanks for helping! Ijr++ is a small language that transpiles to C++17, so
changes usually touch one or more of: the lexer, the parser/AST, the semantic
checker, the code generator, or the runtime emitted by the code generator.

## Build

    make          # ./ijr-parse and the ./ijr-compile symlink
    make jip      # the package manager (written in Ijr++)

## Test

    make test sema codegen module importmerge e2e internal-error external-error \
         compile testbench fromimport brute leak-check leak-check-internal \
         clean-check jip-test libraries-test
    make qt-test installer-test   # if Qt5 Widgets/Quick dev packages are installed

`tests/brute/brute.ijr` + `tests/brute/brute_tb.rsijr` is the feature-coverage
suite: add a numbered assertion for anything new (keep ids < 256, since process
exit codes are modulo 256).

## Adding a language feature

1. `src/lexer` - a token/keyword if needed.
2. `src/parser` - parse it into a node (`ast.hpp`), add a `dump()` in `ast.cpp`.
3. `src/sema` - validate the rules that don't need types resolved.
4. `src/codegen` - lower it to C++.
5. `tests/brute` - cover it, then run the full suite above.
6. `docs/Ijr++.md` - describe the syntax.

Keep generated C++ readable: prefer small helper functions in the runtime
(`emit_*_runtime`) over inlining giant expressions.

## Style

- C++17, no external compiler dependencies (the front end is plain C++).
- Ijr++ source style: indentation blocks, backtick comments, `Type(name)` or
  `name : Type` parameters.
- Error messages should be short and say where: `... at line N` (semantic
  errors use `line_msg`).

## Submitting

- Keep commits focused; the subject line describes the change.
- Include the test you added or the reason no test is needed.
- Open an issue first for large language changes so the design can be
  discussed.

## Reporting bugs

Please include: the `.ijr` snippet, the command you ran, the expected vs.
actual output, and `./ijr-compile --version` / your OS.
