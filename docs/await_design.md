# Non-blocking `await` in the compiled backend - design

## Verdict

**Complete.**
- The interpreter is fully non-blocking: `await` suspends a stackful fiber,
  and a host that owns its event loop drives it cooperatively
  (`Interpreter::runCooperative` -> `CoopRun::step()` / `resume()`), with
  several interleaved runs and per-run awaitable bindings.
- Compiled code is non-blocking in every coroutine context. A function that
  awaits - directly, or through a call it needs the value of - becomes a C++20
  coroutine (`ijr::Task<T>`); `await` is `co_await` in `if`/`while`/`for`
  conditions and bodies, ternaries, returns of coroutine calls, stored tasks
  awaited later and else-guarded calls. Propagation closes over the call graph
  to a fixpoint, and await-using programs are compiled with `-std=c++20`.
- `Task<T>` is never silently dropped: a value use converts it, and a dropped
  or stored task is driven to completion by its destructor.

**Structurally blocked** (each one is explained under *Remaining limits*):
- `main` cannot be a coroutine, so the process root always runs the event
  loop.
- `co_await` is ill-formed in a handler, so awaits in `else` arms and
  `@Risk Except` bodies stay blocking.
- A lambda coroutine needs a fixed coroutine return type; an Ijr lambda has
  none.
- `co_await` cannot appear in an unevaluated operand, so an explicit `await`
  in an else-guarded value cannot be given a type.
- Class/string and named-return functions stay on the blocking path because
  `Task<T>` does not convert in every C++ context.
- Codegen has no types, so propagation matches by name.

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
path for the supported subset (see the verdict at the top).

## Remaining limits

Each is a precise statement of what is not transformed, why, and what to do
instead.

### The process root (`main`)

`main` is emitted as an ordinary `int main()`, so its awaits use the blocking
`ijr::await_wait` and task conversions call `Task::get()`, which pumps
`AwaitScheduler` until they complete. The C++ standard forbids `main` from
being a coroutine ([basic.start.main]: "The function main shall not be a
coroutine"), and a wrapper `int main() { return ijr::run_task(async_main()); }`
would only move the pump one frame down - something at the root must run the
event loop. Workaround: run the program from a host that owns the loop (the
interpreter's cooperative API, or an embedder that drives the runtime). For a
single-threaded event loop the observable behaviour is the same, since all
sources still advance during the pump.

### `await` in a lambda

A lambda containing `await` lowers its awaits to `await_wait` and forces the
enclosing function onto the blocking path (the parser marks
`await_unsupported`). A C++ lambda is a coroutine only if its call operator has
a coroutine return type, and an Ijr lambda has no declared return type - T is
the awaited value's type, and codegen has no type information to spell
`ijr::Task<T>` (and the caller, which sees a plain value today, would have to
await the lambda's task, whose type it cannot name either). Workaround: move
the awaited code into a named function, which can be a coroutine.

### Explicit `await` in an else-guarded value

`x = await f() else (arm)` keeps the blocking lowering. An else expression is
emitted as a lambda; inside a coroutine that lambda is a coroutine whose return
type must be spelled, and the type is derived as
`ijr::AwaitResultT<decltype(ijr::await_or(v))>`. A `co_await` may not appear in
an unevaluated operand ([expr.await]: it must be in a potentially-evaluated
expression), so `decltype` of a value containing `co_await` is ill-formed. The
parser therefore marks the function blocking. Workaround: drop the explicit
`await` - `x = f() else (arm)` is awaited inside the coroutine lambda - or
restructure with an `if`.

### `await` in an else arm or `@Risk Except` body

These awaits stay blocking. An else arm is a C++ `catch` handler and
`@Risk Except` wraps the body in `try { } catch (...)`, and [expr.await]
requires an await-expression to appear "outside of a handler". `co_await`
there is ill-formed C++, so the parser marks the function blocking and the
await lowers to `await_wait` (correct, just blocking). Workaround: await before
the guarded call, or keep the arm free of awaits and handle the error after it.

### Stopping points (functions that cannot become coroutines)

- **Non-scalar returns.** `Task<T>::operator T()` only participates where a
  `T` is required: template argument deduction (`g(f())`), member access
  (`f().field`) and overload resolution on `Task<T>` itself do not see through
  it. Inside a coroutine these contexts are fine (the call is awaited at the
  call site), but a stopping point would fail to compile, so class/string
  returns keep the blocking path. Workaround: assign to a typed variable first
  (`str s = f(); printl(s)`) or await it in a coroutine.
- **Named returns.** The usual call is a destructuring bind,
  `(q, r) := f()`, lowered to `auto [q, r] = f();`. A `Task<std::tuple<...>>`
  has no tuple protocol (structured bindings need `std::tuple_size`), so the
  call site could not consume a task. Workaround: `await f()` in a coroutine
  yields the value (the call is delivered through `ijr::await_or`).
- **Constructors and destructors.** They have no return type, so they cannot
  be coroutines (a coroutine's `promise_type` comes from its return type), and
  `await` in them stays blocking. Workaround: do the async work in a factory
  function and construct from its result.
- **Kernels.** `$kernel` functions are lowered to GPU ISA, where there are no
  coroutine frames or heap-backed continuations; they never use the transform.
  There is no workaround on device.
- **`@Risk Except`.** Excluded besides the handler issue above because its
  error protocol returns the error value instead of throwing; an await there
  is marked unsupported. Workaround: `@Risk Try`, or catch at the call site.

### `auto x = f()` stores the task

Deliberate: `auto` is the only way to keep a `Task<T>` for a later `await`, so
auto initializers are excluded from the inserted await. Consequences:
`x.field` or `x += 1` do not see `T` (only `await x` does). Workaround: declare
the type (`int x = f()`) if no later await is needed, or await it immediately.

### Name-based propagation

The parser records callee names, since codegen has no semantic types to resolve
overloads. Calls to a locally declared name are not counted (it shadows the
function), but functions sharing a name are treated together: if one overload
is async, every caller of that name becomes async. This is harmless for
correctness - a plain value goes through `ijr::await_or` - and costs a
coroutine frame at most. Workaround: unique function names.

### Function references

A reference to an async function still works when the target type is a
`std::function<T(...)>`: `Task<T>` converts to `T`, which satisfies
`is_invocable_r`. It converts at each call, so it blocks; no further limit
applies today.

