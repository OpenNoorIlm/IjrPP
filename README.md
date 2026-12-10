# Ijr++ — Phase 2 scaffold

## Build
    make

## Test (parses the three grammar samples)
    make test

## Run manually
    ./ijr-parse tests/grammar/01_pointers.ijr

## What works
- Full lexer: keywords, sigils (`@`, `$b'`, `#error`), indentation (INDENT/DEDENT), backtick comments, f-strings.
- Minimal parser: verifies top-level structure of imports, usings, classes, data, error classes, decorated funcs, funcs. Skips bodies/params/returns.

## What is next
- Parser should build a real AST (new file `src/parser/ast.hpp`).
- Then Phase 3 semantic analysis (`$b'` validation, `child: self` binding, access checks).
- Then Phase 4 module system.
