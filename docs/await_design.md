# Non-blocking `await` in the compiled backend - design

Status: **not landed**. The compiled backend still lowers `await e` to
`ijr::await_wait(e)`, a blocking wait that pumps the await sources. The
interpreter already suspends and resumes for real (stackful fibers,
`src/interp/interp.cpp`). This document is the exact transform needed to make
the compiled backend non-blocking as well.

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

## C++20 alternative (smaller transform)

If await-using programs are compiled with `-std=c++20` (the compiler currently
uses `-std=c++17`), the compiler generates the state machine:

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
removes the hand-written state machine (step 2) entirely.

## Constraints found while scoping the C++20 path

These make even the coroutine path larger than it looks, and are the reason
stage 1 is not landed yet:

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

- Step 1 (propagation) is not implemented; no subset of the return-type
  change is landed, because changing async returns to `Task<T>` changes every
  call site in both backends at once. The blocking fallback is retained.
- Compiled `await` still blocks; all `await` tests pass because the blocked
  thread is the one pumping the sources.
- The interpreter is already non-blocking (fiber suspension) and supports
  callback-driven sources (`ijr::after_fn`, `on_complete`, `complete`) and
  host-completed awaitables (`Interpreter::create_host_awaitable`,
  `add_host_source`).
