#pragma once
// ============================================================
//  Ijr++ tree-walking interpreter (ijr-interpreter).
//  Fast debug runs and a REPL without invoking g++.
//  Supports the core language plus classes, arrays, strings,
//  error values / else arms and the common builtins.
// ============================================================
#include "parser/ast.hpp"
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace Ijr {

// Resolves `import` declarations inside a cell (the interpreter core does not
// depend on the module resolver; the host supplies it).
using ModuleLoaderFn =
    std::function<void(Program&, const std::string& sourceDir,
                       const std::vector<std::string>& searchPaths)>;

// How one notebook cell is wrapped before it runs:
//   Main   - the code is the body of `func main() -> int:`
//   Normal - the code runs at top level (outside main), e.g. class or
//            function declarations.
// Every cell of a session shares one interpreter state either way.
enum class CellKind { Normal, Main };

struct CellResult {
    bool ok = true;
    int count = 0;          // execution count of this cell (1-based, reset by restart)
    std::string output;     // captured stdout plus the value of a trailing expression
    std::string error;      // error text when ok is false
};

// A value a host callback completes an awaitable with (the Ijr values a host
// can produce). Single-threaded, like the interpreter itself.
struct HostValue {
    enum class Kind { Null, Int, Float, Bool, Str };
    Kind kind = Kind::Null;
    long long i = 0;
    double f = 0;
    bool b = false;
    std::string s;
    HostValue() = default;
    HostValue(int v) : kind(Kind::Int), i(v) {}
    HostValue(long long v) : kind(Kind::Int), i(v) {}
    HostValue(double v) : kind(Kind::Float), f(v) {}
    HostValue(bool v) : kind(Kind::Bool), b(v) {}
    HostValue(const char* v) : kind(Kind::Str), s(v) {}
    HostValue(std::string v) : kind(Kind::Str), s(std::move(v)) {}
};

// ---- debugger surface ----
// One frame of the interpreter's call stack, innermost first (index 0).
struct FrameInfo {
    int index = 0;             // 0 = innermost
    std::string function;      // function or "lambda"
    std::string file;          // setSourceName(), empty when unknown
    int line = 0;              // source line currently executing in it
};

// A local variable of a frame, as data (the interpreter's environment stays
// private).
struct FrameValue {
    std::string name;
    std::string type;          // "int", "str", "array", "Point", ...
    std::string text;          // debugger rendering (the language's toStr)
};

// The result of Interpreter::evalInFrame.
struct EvalResult {
    bool ok = true;
    std::string error;         // when !ok
    std::string type;
    std::string text;
    HostValue value;           // set when the value maps to a HostValue
};

// Handle to an awaitable the host completes from its own callback/event loop.
// Not thread-safe: complete() runs on the interpreter thread (e.g. inside a
// host source poll while the Ijr program is suspended in `await`).
class HostAwaitable {
public:
    bool ready() const;
    void complete(const HostValue& v);
private:
    friend class Interpreter;
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

// The host's event-loop turn: polled once per await turn while an Ijr program
// is suspended. Complete host awaitables from here.
using HostSourceFn = std::function<void()>;

// Result of driving a cooperative (host-driven) run: NotReady means the
// program is suspended on an await - run the host event loop, then call
// again; Completed means main returned (exitCode() is valid).
enum class AwaitStep { NotReady, Completed };

class Interpreter;

// Handle to one cooperative (host-driven) run. Several runs can be live at
// once; each has its own suspended fiber, Ijr globals and host awaitables.
// A handle is a value: copies refer to the same run. It stays valid until
// close() or until its Interpreter is destroyed, and must not outlive the
// Interpreter.
class CoopRun {
public:
    CoopRun() = default;
    bool valid() const { return owner_ && id_ > 0; }
    int id() const { return id_; }

    // Bind a host awaitable to this run's Ijr global `name`. Only this run
    // sees it (a nested run gets its own globals); it is released with the
    // run.
    HostAwaitable bindAwaitable(const std::string& name);

    // One step: poll the await sources once, then resume if the awaited handle
    // is ready. Returns NotReady while the program is suspended, Completed
    // when main returned.
    AwaitStep step();
    // Resume without polling: the host already completed the handle.
    AwaitStep resume();
    AwaitStep status() const;         // result of the last step
    int exitCode() const;             // valid once status() == Completed
    const std::string& errorMessage() const;

    // Abandon (if suspended) and release the run. Other copies of the handle
    // become invalid.
    void close();

private:
    friend class Interpreter;
    CoopRun(Interpreter* owner, int id) : owner_(owner), id_(id) {}
    Interpreter* owner_ = nullptr;
    int id_ = -1;
};

class Interpreter {
public:
    Interpreter();
    ~Interpreter();

    // ---- host integration for await ----
    // Create an awaitable completed by the host and bind it to the Ijr global
    // `name` (the program can `await name`). Call before run()/startSession().
    // The binding lives until release_host_awaitable() or the Interpreter's
    // destruction; cooperative runs use CoopRun::bindAwaitable instead, so
    // nested runs stay isolated.
    HostAwaitable create_host_awaitable(const std::string& name);
    // Unbind a name created by create_host_awaitable(). Other bindings stay.
    bool release_host_awaitable(const std::string& name);
    // Register the host event loop; it runs each turn an await is pending.
    void add_host_source(HostSourceFn poll);

    // ---- cooperative (host-driven) await ----
    // Create a run of main(args) on a fiber owned by the interpreter. It does
    // not execute until step()/resume() is called, so host awaitables can be
    // bound first. Unlike run(), a suspended program survives between calls:
    // the host runs its own event loop (completing awaitables from callbacks)
    // and then steps the run - poll one await turn, then resume - or resumes
    // it directly. Several runs may be interleaved; each keeps its own globals
    // and bindings. They share one interpreter instance, so a nested run must
    // use the same program index (the same module set) as the runs around it,
    // and `prog` must outlive the run.
    CoopRun runCooperative(Program& prog, const std::vector<std::string>& args = {});

    // Index (or re-index) a program's functions and classes. run() and
    // runCooperative() do this themselves; a host that calls functions
    // repeatedly through callInRun() can index once and skip the re-index.
    void index(Program& prog);

    // Call `function(args)` in the environment of a live cooperative run,
    // reusing its globals and the current program index (no re-indexing). A
    // function that cannot await runs to completion before returning (the
    // returned handle is already Completed); one that can await gets a fiber
    // driven with step()/resume() like a runCooperative() handle.
    CoopRun callInRun(CoopRun& run, const std::string& function,
                      const std::vector<std::string>& args = {});

    // Execute `main(args)` from a parsed (and merged) program.
    // Returns the process exit code.
    int run(Program& prog, const std::vector<std::string>& args = {});

    // Persistent REPL: declarations survive between inputs.
    int repl(Program& prog);

    // ---- persistent kernel session ----
    // Start (or reset) one session on top of `prog`: declarations made by
    // execCell() are kept until restartSession().
    void startSession(Program& prog);
    // Run one cell in the session. Errors are reported in the result and
    // never escape, so the session survives them. timeoutMs > 0 aborts a
    // cell that runs longer than that (state is kept, like an interrupt).
    // onOutput (when set) receives captured stdout as it is produced, so a
    // host can stream it before the cell finishes.
    CellResult execCell(const std::string& code, CellKind kind, int timeoutMs = 0,
                        const std::function<void(const std::string&)>& onOutput = {});
    // Clear everything the session declared and start again from the base
    // program (a "restart kernel").
    void restartSession();

    // Module resolution for `import` inside cells: the host provides the
    // loader and the extra search roots (source dir is the working dir).
    void setModuleLoader(ModuleLoaderFn fn);
    void setModulePaths(const std::vector<std::string>& paths);

    // Called per statement (and loop iteration) while a cell runs: returning
    // true aborts it like an interrupt. The session survives, declarations
    // made so far are kept.
    void setInterruptCheck(std::function<bool()> fn);

    // ---- debugger surface ----
    // Source name reported in FrameInfo::file (e.g. the file being run).
    void setSourceName(const std::string& name);
    // The call stack of the currently executing program, innermost first.
    // Empty when nothing runs. Safe to call from a pause hook.
    std::vector<FrameInfo> callStack() const;
    // Locals declared in `frame` (0 = innermost, as in callStack()).
    std::vector<FrameValue> frameLocals(int frame) const;
    // Evaluate one expression in `frame`'s scope (may have side effects;
    // meant for debugger input). Errors come back in EvalResult::error.
    EvalResult evalInFrame(int frame, const std::string& expr);
    // Called on every new source line while a program runs, before the line
    // executes. The host may inspect frames and eval from it. Empty disables.
    using PauseHook = std::function<void(const FrameInfo&)>;
    void setPauseHook(PauseHook hook);
    void clearPauseHook();

private:
    friend class CoopRun;
    // Cooperative-run backing used by CoopRun (see interp.cpp).
    HostAwaitable bindAwaitable(CoopRun& run, const std::string& name);
    AwaitStep stepRun(int id, bool poll);
    AwaitStep runStatus(int id) const;
    int runExitCode(int id) const;
    const std::string& runError(int id) const;
    void closeRun(int id);

    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace Ijr
