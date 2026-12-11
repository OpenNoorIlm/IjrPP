#pragma once
// ============================================================
//  Ijr++ Semantic Analyzer - Phase 4
//  Walks the AST produced by the parser and reports the first
//  semantic error it finds by throwing std::runtime_error.
// ============================================================
#include "parser/ast.hpp"
#include <stdexcept>

namespace Ijr {

class SemanticChecker {
public:
    // Runs the full semantic pass over the program. Throws
    // std::runtime_error on the first semantic error found.
    void check(Program& prog);

private:
    // ---- per-node checks ----
    void check_data(DataDecl& d);                 // Rule 1: $b' width validation
    void check_func(FuncDecl& f, bool in_class);  // Rules 2 & 3
    void check_class(ClassDecl& c);               // Rules 4 & 6
    void check_error_class(ErrorClassDecl& c);    // Rules 3 & 6
    void check_stmt(Stmt& s);                     // recurse statements
    void check_expr(Expr& e);                     // recurse expressions
    void check_for(ForStmt& f);                   // Rule 7
    void check_else(ElseArm& els);                // Rule 5

    int loop_depth_ = 0;   // break/continue must be inside a loop

    // ---- helpers ----
    static std::string line_msg(int line);                // "(line N)" when known
    static std::string func_signature(const FuncDecl& f); // name + param types (for overloading)
};

} // namespace Ijr