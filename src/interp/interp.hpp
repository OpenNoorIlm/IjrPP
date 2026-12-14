#pragma once
// ============================================================
//  Ijr++ tree-walking interpreter (ijr-interpreter).
//  Fast debug runs and a REPL without invoking g++.
//  Supports the core language plus classes, arrays, strings,
//  error values / else arms and the common builtins.
// ============================================================
#include "parser/ast.hpp"
#include <memory>
#include <string>
#include <vector>

namespace Ijr {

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
    // never escape, so the session survives them.
    CellResult execCell(const std::string& code, CellKind kind);
    // Clear everything the session declared and start again from the base
    // program (a "restart kernel").
    void restartSession();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace Ijr
