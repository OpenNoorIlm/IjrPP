# Ijr++ — Runtime Model for `else`, `#error`, and `@Risk`

This document is the normative runtime spec for Ijr++'s error-handling
constructs, mirroring `ijr.ebnf`. When prose here disagrees with the grammar,
the grammar wins; when the implementation disagrees with this spec, this file
wins.

## 1. The error model (in the C++ transpiler target)

An Ijr++ expression that "can fail" — an `alloc`, a function call that may
return an error, a `new`, an operation that raises via `call @ERROR` — is
compiled against C++ exceptions. The transpiled `else` fallback and the
`@Risk Try` / `@Risk Except` decorators are built on `try`/`catch`.

There is exactly one notion of "the current error": the exception object most
recently caught by an `else`-arm or a `@Risk Except` handler. In the
transpiled C++ this is bound to a `std::exception`-derived object.

## 2. `#error`

`#error` is a *value expression* that yields the current error.

- **Inside an `else` arm** (`expr else arm`, or `return expr else arm`): it
  resolves to the exception that triggered the arm — i.e. what went wrong.
- **Outside any error context**: it yields a sentinel denoting "no error
  currently" (in the C++ target, an empty `std::string` from `ijr::error()`).

Transpilation: the `catch` in an else-arm binds the thrown object, and `#error`
in the arm emits a call to a runtime helper `ijr::error()` that returns the
bound error's message. Outside an error context, `ijr::error()` returns the
empty string sentinel.

## 3. `expr else arm`

`expr else arm` evaluates `expr`; if it *throws*, runs `arm` instead of
propagating.

- `arm` may be a single statement (`else printl(#error)`) or a parenthesized
  statement list (`else (call @ERROR NotFound(id); return null)`).
- After `arm` runs, control continues as if the whole `expr else arm` had
  evaluated to the arm's outcome. If `arm` does not `return`/`throw`, the
  expression's value is the default-initialized value of `expr`'s type (so the
  whole construct is still a well-typed expression).

Transpilation (expression position): a lambda
`[&]() -> decltype(expr) { try { return expr; } catch (...) { arm; return {}; } }()`.
Inside `arm`, `#error` resolves to the caught error.

Transpilation (statement position, e.g. `return expr else arm`):
`try { return expr; } catch (...) { arm }`.

## 4. `call @ERROR T(args)` and `call @WARNING T(args)`

- `call @ERROR T(args)` constructs error type `T` with `args` and *raises* it
  (in C++: `throw T(args);`). Execution does not continue past it.
- `call @WARNING T(args)` signals a non-fatal warning. In the C++ target it is
  a no-op diagnostic hook; it must not terminate the program. (Reference
  implementation emits a comment / optionally a `fprintf(stderr, ...)`.)

## 5. `@Risk Try` and `@Risk Except`

- `@Risk Try func f(...)` — the function body is the *guarded* region; any
  error that escapes it is the risk being handled.
- `@Risk Except func g(...)` — the handler that runs on a caught risk.

Transpilation:
- `Try` body  -> `try { <body> } catch (...) { /* risk handled */ }`
- `Except` body -> wrapped so it can observe the caught error (a normal
  function with a `catch`).

Together they form the Ijr++ "risk" block: `Try` establishes the guarded
scope, `Except` is where control lands when a risk (`@ERROR`) escapes.

## 6. Type rules (non-normative guidance)

- `expr else arm` requires `expr` to be a possibly-failing value (pointer,
  `alloc`, `new`, or a `@Risk Try` call). The arm must be able to supply or
  divert that value (`return`, `throw`, or the default-value fallback).
- `#error` in an `else` arm is typed as the error message (`str`-like); in the
  C++ target it is the error's message string.
- A function whose body uses `return X else (...)` is implicitly a
  risk-returning function.

## 7. Runtime header

The transpiler emits (or the user includes) `stdlib/runtime.h`, providing:

```cpp
namespace ijr {
  // Current error message, thread-local. Set when an else-arm / Except catch
  // fires; `#error` reads it.
  std::string& error();                 // `#error`
  void set_error(const std::string& s); // called by generated catch handlers
}
```

Generated `catch` handlers call `ijr::set_error(e.what())` before running the
arm, so `#error` always observes the triggering error.
