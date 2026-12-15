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
#include <map>

namespace Ijr {

class CodeGen {
public:
    // Emits the full C++ program as a string.
    std::string emit(Program& prog);

    // Add extra #include <...> lines to the generated preamble
    // (used for cpp:: imports). Each entry is e.g. "vector".
    void set_preamble_includes(const std::vector<std::string>& includes);

    // Add extra #include "..." lines (used for ext:: bindings, .ijrh files).
    void set_preamble_quoted_includes(const std::vector<std::string>& includes);

    // Add raw declarations to the preamble (used for `extern "C"` blocks
    // extracted from imported Rust/Zig/D/Go sources).
    void set_preamble_declarations(const std::vector<std::string>& decls);

    // Set the SIMD SDK target (amd, intel, riscv, arm, none)
    void set_simd_sdk(const std::string& simd_sdk);

    // Expose $QML functions to QML (Qt Quick projects).
    void set_qml_bridge(bool on);
private:
    std::ostringstream out;
    std::string simd_sdk;  // --simd-sdk target (amd, intel, riscv, arm, none)
    int indent = 0;
    std::vector<std::string> preamble_includes;
    std::vector<std::string> preamble_quoted_includes;
    std::vector<std::string> preamble_declarations;
    std::set<std::string> singletons_; // classes with $balloc / $alloc
    bool async_func_ = false;       // emitting a coroutine body (co_return/co_await)
    bool no_auto_await_ = false;     // context where an inserted co_await is illegal
    std::set<std::string> async_calls_;  // names of functions emitted as coroutines
    // Variadic functions: callee name -> (fixed param count, variadic param).
    std::map<std::string, std::pair<size_t, const ParamNode*>> variadic_params_;
    std::set<std::string> template_funcs_;   // funcs callable as f[Args...](...)
    // Named returns of the function currently being emitted (bare `return`).
    const std::vector<ParamNode>* named_rets_ = nullptr;
    bool simd_func_ = false;   // current function is $SIMD (hint loop vectorization)
    bool qml_bridge_ = false;  // emit the QML bridge for $QML functions
    Program* prog_ = nullptr;  // the program being emitted (for reflection)

    void pad();
    void line(const std::string& s);

    std::string type_to_str(const TypeNode& t);
    std::string template_str(const std::vector<TemplateParam>& tps);
    std::string template_arg_str(const Expr& e);
    std::string expr_str(Expr& e, bool as_stmt_position);
    // f"text {expr}" lowering and the standalone parse of an embedded expr.
    std::string fstring_str(const std::string& text);
    ExprPtr parseSubExpr(const std::string& code);
    // await -> C++20 coroutine transform
    bool can_be_coroutine(const FuncDecl& f);
    bool is_async_func(const FuncDecl& f);
    std::string func_return_type(FuncDecl& f);
    std::string stmts_str(std::vector<StmtPtr>& stmts);
    std::string exprs_csv(std::vector<ExprPtr>& args);

    void emit_data(DataDecl& d);
    void emit_class(ClassDecl& c);
    void emit_error_class(ErrorClassDecl& c);
    void emit_func(FuncDecl& f, const std::string& classname);
    void emit_constraint_asserts(const FuncDecl& f);
    void emit_constraint_asserts(const std::vector<TypeConstraint>& constraints,
                                 const std::vector<TemplateParam>& template_params);
    std::string func_cname(FuncDecl& f);
    std::string param_list(FuncDecl& f, bool with_defaults);
    void emit_dyn_runtime();
    void emit_any_runtime();
    void emit_big_runtime();
    void emit_signal_runtime();
    void emit_simd_runtime();
    void emit_await_runtime();
    void emit_qml_bridge(Program& prog);
};

// GPU lowering for $kernel functions: emits the backend ISA for the
// kernel patterns the compiler understands (currently vecadd -> GCN ISA).
std::string emit_gpu_kernels(Program& prog);

} // namespace Ijr
