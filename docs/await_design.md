# Non-blocking `await` in the compiled backend - design

Status: **stage 1 landed on the C++20 coroutine path, propagation included**.
A function that has to be async - because it awaits, or because it calls an
async function for a value - and returns a scalar type is emitted as a C++20
coroutine returning `ijr::Task<T>`: `await e` becomes `co_await e` and
`return e` becomes `co_return e`. Inside a coroutine every await is a
`co_await`, including awaits in `if`/`while`/`for` bodies and conditions, in a
ternary, in a `return` of another coroutine call, and of a stored `Task<T>`
awaited later; `await_wait` is only left in non-coroutine code. Programs that
use `await` are compiled with `-std=c++20`; everything else stays C++17. Where
propagation stops, a `Task<T>` used as a plain value converts with
`operator T()`, which drives the scheduler to completion. The interpreter
already suspends and resumes for real (stackful fibers,
`src/interp/interp.cpp`). What remains is listed at the end.

## Why a transform is needed

`await` is an expression in the middle of ordinary code. A blocking wait keeps
the C++ stack; a non-blocking one must *return* from the function at the
suspension point and later continue exactly where it stopped. That requires the
function's locals and program counter to live outside the stack - i.e. the
function becomes a state machine (or a coroutine).

It also changes the function's type: an async function no longer produces `T`
synchronously, it produces `ijr::Task<T>`. Every caller that wants the value
must await the task, which makes the caller async too. This propagation is the
part that touches the whole program.

## Step 1 - async propagation (sema)

1. Seed: `FuncDecl::has_await` / `LambdaExpr::has_await` from the parser (a
   body that syntactically contains `await`).
2. Build the call graph. A call to an async function must be awaited to yield
   its value; a bare `f()` statement (result discarded) may stay
   fire-and-forget. Mark a caller async when it contains `await f(...)` for an
   async `f`.
3. Iterate to a fixpoint. Error on `await` in a non-async context and on using
   an async call's value without awaiting: "async call must be awaited".
4. For every async function `f -> R`, the C++ signature becomes
   `ijr::Task<R> f(...)`; `main` stays `int main()` and runs a root task on the
   driver.

## Step 2 - lower each async body to a resume switch

For one async function:

1. **Hoist the frame.** Every parameter, local (`VarDecl`/`BindDecl`/loop var),
   named return and compiler temporary becomes a member of a generated state
   struct; the original names are rewritten to `self->name`. Add `int pc`,
   a `Task<T>::Promise* promise`, and a handler stack for `else`/`@Risk`.
2. **Flatten control flow.** Assign each basic block a resume label
   `R0, R1, ...`:
   - `if c:` -> `if (c) goto then; else goto else_;` with `then/else_/after`
     blocks; only the block containing an await needs a pc case.
   - `while c:` / `for (...)` / `for x in xs:` -> condition, body, increment and
     after labels; `break`/`continue` jump to after/increment. `for-in` lowers
     to an index loop over the hoisted iterable, as in the interpreter.
   - `return e` -> evaluate `e` (see step 3), `promise->return_value(e);
     pc = DONE; goto end;`.
3. **Lower `await e` inside an expression** (innermost first):
   - evaluate `e` (it may itself suspend) into `tmp = e`;
   - `pc = N; tmp.on_complete([this] { promise->resume(); });
    return promise->suspend();` then `case N: v = tmp.get();` and continue the
   surrounding expression with `v` substituted.
   - The temporary and the partially evaluated subexpressions are frame
   members, so evaluation order and side effects are preserved exactly once.
4. **Exceptions.** `v = tmp.get()` may throw (the awaitable failed). Route it
   to the innermost active handler label (`else` arm / `@Risk Except`),
   restoring the pc/handler stack recorded when the await started; otherwise
   `promise->unhandled_exception()`.
5. **Resume entry.**
   ```cpp
   void resume() {
       switch (pc) {
           case 0: goto R0;
           case 1: goto R1;
           ...
       }
       R0: ...
   }
   ```
   A computed-goto table is an optional optimisation; the switch is portable.

## Step 3 - the task/awaitable types

```cpp
namespace ijr {
template<class T> struct Task {
    struct Promise {
        std::function<void()> resume_cb;
        T value{};
        std::exception_ptr error;
        void resume() { resume_cb(); }
        void suspend() {}
        void return_value(T v) { value = std::move(v); }
        void unhandled_exception() { error = std::current_exception(); }
    };
    // ready()/get()/on_complete(std::function<void()>) like Awaitable<T>
};
}
```
`await_wait` on a `Task` starts/resumes the state machine and pumps
`AwaitScheduler` sources until the task completes (the same loop as today, but
the awaiting caller is a state machine too, so nothing blocks).

## C++20 alternative (smaller transform) - the path that landed

Await-using programs are compiled with `-std=c++20` (`ijr-compile` picks it
when the program uses `await`; the rest of the generated code stays C++17), so
the compiler generates the state machine:

1. Emit `ijr::Task<T>` with a `promise_type`
   (`get_return_object`, `initial_suspend`, `final_suspend`,
   `return_value`, `unhandled_exception`).
2. Give `Awaitable<T>` an `operator co_await` whose awaiter has
   `await_ready() { return ready(); }`,
   `await_suspend(h) { on_complete([h] { h.resume(); }); }`,
   `await_resume() { return get(); }`.
3. Codegen changes: async return type `Task<T>`; `return e` -> `co_return e`;
   `await e` -> `co_await e`; nothing else. Propagation (step 1) is identical.

This is the recommended path once the generated code can move to C++20: it
removes the hand-written state machine (step 2) entirely. It is now the landed
path for the supported subset (see the status at the top).

## Constraints found while scoping the C++20 path

These make even the coroutine path larger than it looks, and shape the subset
that is landed:

- **Lambdas**: an Ijr lambda has no declared return type. A C++ lambda
  coroutine needs an explicit coroutine return type (`ijr::Task<T>`), so
  `await` in a lambda needs a codegen decision about the lambda's task type
  (or a clear rejection).
- **Handlers**: `co_await` is ill-formed in a `catch` handler, so `await` in an
  `else` arm or a `@Risk Except` body cannot be transformed by the coroutine
  path; those functions have to stay on the blocking fallback.
- **`main`**: a coroutine cannot be `main`; an async `main` becomes
  `int main() { return ijr::run_task(__ijr_main_async(...)); }`.
- **Constructors/destructors**: `InMySelf`/`Del` cannot be coroutines; `await`
  there must stay blocking (or be rejected).
- **Non-awaited async calls**: dropping a suspended `Task` destroys its frame.
  Either the task owns itself until completion or the compiler diagnoses
  "async call must be awaited".
- **Compile mode**: the transform needs `-std=c++20` for await-using programs
  only (the rest of the generated code stays C++17).

## What is left after this run

- Step 1 (propagation) is implemented for the coroutine-capable subset:
  - The parser records the functions each function calls in a value context.
    Codegen seeds the async set with the direct awaits and closes over callers
    to a fixpoint: if `f` calls an async `g` for a value, `f` is async too
    (`tests/interp/await_chain.ijr`).
  - Propagation stops at functions that cannot be coroutines (`main`,
    constructors/destructors, `@Risk Except` bodies, lambdas, kernels,
    non-scalar returns, named returns). Those keep the blocking fallback.
  - Inside a coroutine, an *unawaited* call to an async function is awaited at
    the call site (`co_await (ijr::await_or(call))`), so template contexts that
    cannot deduce through `Task<T>` (`printl(f())`, `str(f())`, array
    literals, ...) work. Contexts where an inserted `co_await` would be
    ill-formed are excluded: a lambda body, an else arm (a catch), and
    `auto x = f()` (which keeps the task so it can be awaited later).
  - An else-guarded call in a coroutine is awaited too: the else lowering
    becomes a coroutine lambda (`ijr::Task<T>`) whose guarded region may
    `co_await`, while its arm stays in the catch. An explicit `await` in the
    guarded value still blocks: the value type would have to be spelled with
    `decltype`, and a `co_await` in `decltype` is ill-formed
    (`tests/interp/await_else.ijr`).
  - Where propagation stopped, an unawaited async call relies on
    `Task<T>::operator T()` at the call site (the compiled backend drives the
    task, the interpreter already ran it on its fiber). That conversion covers
    the contexts the compiler emits for scalar `T`: declaration/assignment,
    arithmetic and comparison, argument passing, return, ternary and a
    discarded call (`tests/interp/await_prop.ijr`). It does **not** cover:
  - template argument deduction, so `printl(f())`, `str(f())`, `fmt(f())` and
    container literals such as `[f(), 1]` do not compile;
  - `auto x = f()`, which stores a `Task<T>` (it must then be awaited, and a
    later member access or compound assignment on `x` does not see `T`);
  - member access or indexing on the task itself (`f().field`, `f()[0]`);
  - a function reference to an async function.
  A call site that cannot convert is a compile-time error, not silent
  misbehaviour. Making the stopping functions themselves coroutines (e.g. a
  coroutine `main`, or a lambda with a declared task type) would remove these.
- A lambda containing `await` still forces its enclosing function onto the
  blocking path: a C++ lambda coroutine needs a fixed coroutine return type,
  and an Ijr lambda's return type is deduced from its body - codegen has no
  type information to spell `ijr::Task<T>` (and callers would then have to
  await the lambda's task, which they cannot name either). Its awaits lower to
  `await_wait`, which is correct, just blocking.
- Propagation matches callers to callees by name; a call to a locally declared
  name is not counted (it shadows the function), but overloads sharing a name
  are treated together: if one overload is async, every caller of that name is
  made async (harmless: a plain value goes through `ijr::await_or`).
- The coroutine path is disabled per function for `main`, constructors and
  destructors, `@Risk Except` bodies, lambdas, and kernels; those keep the
  blocking fallback. `await` in a lambda or handler makes the whole enclosing
  function fall back. It is also limited to scalar return types: a `Task<T>`
  for a class/string `T` does not convert in every expression context (e.g.
  `f() != "x"` or `f().field`), so those functions stay blocking. An
  else-guarded async call is driven by `ijr::await_value` inside the try, so
  its exception still reaches the else arm.
- `await` in a coroutine goes through `ijr::await_or`: a real handle
  (`Task<T>`/`Awaitable<T>`) suspends, and any other value - e.g. the result of
  a call that stayed on the blocking path, or `await f()` - is delivered by a
  `Ready<T>` awaiter that never suspends. The interpreter's `await` yields a
  non-handle value unchanged for the same reason, so both backends agree.
- At a stopping point (a non-coroutine) a `Task<T>` is never silently lost:
  using it as a value converts it (`operator T()`, which drives the scheduler),
  and dropping it - a discarded statement or a stored task that goes out of
  scope - is driven to completion by the destructor (the blocking fallback).
  A task that cannot finish (a source that never completes) is leaked rather
  than freed under a pending completion callback. The one place a coroutine
  can still block internally is an else-guarded call (`ijr::await_value`),
  because `co_await` is ill-formed in the generated lambda/catch.
- Compiled `await` in `main` still blocks; the interpreter is already
  non-blocking (fiber suspension) and supports callback-driven sources
  (`ijr::after_fn`, `on_complete`, `complete`) and host-completed awaitables
  (`Interpreter::create_host_awaitable`, `add_host_source`). A host that owns
  its event loop can drive the interpreter instead of blocking it:
  `Interpreter::runCooperative` creates a run on an interpreter-owned fiber and
  the returned `CoopRun`'s `step()` / `resume()` advance it across host calls,
  so a suspended program survives between them. Several runs can be
  interleaved, each with its own Ijr globals and `bindAwaitable()` host handles
  (a nested run cannot see another run's awaitables); they share the
  interpreter's program index, class statics and event loop
  (`tests/interp/coop_await.cpp`).
