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

class Interpreter {
public:
    Interpreter();
    ~Interpreter();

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
