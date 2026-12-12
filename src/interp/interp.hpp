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

class Interpreter {
public:
    Interpreter();
    ~Interpreter();

    // Execute `main(args)` from a parsed (and merged) program.
    // Returns the process exit code.
    int run(Program& prog, const std::vector<std::string>& args = {});

    // Persistent REPL: declarations survive between inputs.
    int repl(Program& prog);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace Ijr
