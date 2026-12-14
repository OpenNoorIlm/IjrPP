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

class Interpreter {
public:
    Interpreter();
    ~Interpreter();

    // ---- host integration for await ----
    // Create an awaitable completed by the host and bind it to the Ijr global
    // `name` (the program can `await name`). Call before run()/startSession().
    HostAwaitable create_host_awaitable(const std::string& name);
    // Register the host event loop; it runs each turn an await is pending.
    void add_host_source(HostSourceFn poll);

    // ---- cooperative (host-driven) await ----
    // Start main(args) on a fiber owned by the interpreter and return once it
    // suspends on an await (or finishes). Unlike run(), a suspended program
    // survives between calls: the host runs its own event loop (completing
    // host awaitables from callbacks) and then calls stepAwait() - poll one
    // await turn, then resume - or resume() - resume without polling. Keep
    // going until either returns AwaitStep::Completed. exitCode() is then the
    // process exit code and errorMessage() is set if the program failed.
    AwaitStep runCooperative(Program& prog, const std::vector<std::string>& args = {});
    AwaitStep stepAwait();
    AwaitStep resume();
    int exitCode() const;
    const std::string& errorMessage() const;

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
    CellResult execCell(const std::string& code, CellKind kind, int timeoutMs = 0);
    // Clear everything the session declared and start again from the base
    // program (a "restart kernel").
    void restartSession();

    // Module resolution for `import` inside cells: the host provides the
    // loader and the extra search roots (source dir is the working dir).
    void setModuleLoader(ModuleLoaderFn fn);
    void setModulePaths(const std::vector<std::string>& paths);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace Ijr
