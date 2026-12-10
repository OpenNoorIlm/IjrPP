#pragma once
// ============================================================
//  Ijr++ Code Generator - Phase 5
//  Walks the AST and emits C++ source. The transpiler target.
// ============================================================
#include "parser/ast.hpp"
#include <string>
#include <sstream>
#include <vector>
#include <set>

namespace Ijr {

class CodeGen {
public:
    // Emits the full C++ program as a string.
    std::string emit(Program& prog);

    // Add extra #include <...> lines to the generated preamble
    // (used for cpp:: imports). Each entry is e.g. "vector".
    void set_preamble_includes(const std::vector<std::string>& includes);
private:
    std::ostringstream out;
    int indent = 0;
    std::vector<std::string> preamble_includes;
    std::set<std::string> singletons_; // classes with $balloc / $alloc

    void pad();
    void line(const std::string& s);

    std::string type_to_str(const TypeNode& t);
    std::string expr_str(Expr& e, bool as_stmt_position);
    std::string stmts_str(std::vector<StmtPtr>& stmts);
    std::string exprs_csv(std::vector<ExprPtr>& args);

    void emit_data(DataDecl& d);
    void emit_class(ClassDecl& c);
    void emit_error_class(ErrorClassDecl& c);
    void emit_func(FuncDecl& f, const std::string& classname);
    std::string func_cname(FuncDecl& f);
    std::string param_list(FuncDecl& f, bool with_defaults);
    void emit_dyn_runtime();
    void emit_any_runtime();
    void emit_big_runtime();
};

} // namespace Ijr
