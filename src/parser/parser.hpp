#pragma once
#include "lexer/token.hpp"
#include "ast.hpp"
#include <vector>
#include <memory>
#include <utility>
#include <stdexcept>

// A syntax error the declaration fallback must not swallow and reparse
// as an expression.
struct FatalParse : std::runtime_error {
    explicit FatalParse(const std::string& m) : std::runtime_error(m) {}
};

// Recursive-descent parser. One method per production in ijr.ebnf.
// parse_program() returns the AST or throws on a syntax error.
class Parser {
public:
    explicit Parser(std::vector<Token> tokens);
    std::unique_ptr<Ijr::Program> parse_program();
    void allow_bare_await() { allow_bare_await_ = true; }
private:
    std::vector<Token> tokens;
    size_t pos = 0;
    std::unique_ptr<Ijr::Program> prog;

    // ---- $kernel context: the int index parameter, for $lane ----
    std::string cur_index_param;

    // ---- await context: one entry per func/lambda body being parsed; a
    // lambda containing await makes its enclosing function resumable too.
    // `unsupported` records an await the compiled coroutine transform can't
    // rewrite (inside a lambda or an else/Except handler).
    struct AwaitScope { bool seen = false; bool unsupported = false; };
    std::vector<AwaitScope> await_scope_;
    int handler_depth_ = 0;
    int await_count_ = 0;   // awaits parsed so far (scopes a guarded expression)
    // Async propagation: every call in the function being parsed (lambdas are
    // separate), classified as discarded or not once the statement is built.
    Ijr::FuncDecl* cur_func_ = nullptr;
    std::vector<std::pair<Ijr::FuncDecl*, Ijr::CallExpr*>> call_nodes_;
    // Sub-expressions (f-string {expr}) are parsed standalone; their await
    // belongs to the enclosing body, checked by the caller.
    bool allow_bare_await_ = false;

    // ---- scope tracking (for Python-like `x = ...` declarations) ----
    std::vector<std::vector<std::string>> scopes_;
    void push_scope();
    void pop_scope();
    bool is_declared(const std::string& name) const;
    void declare(const std::string& name);

    // ---- token helpers ----
    Token const& peek(int ahead = 0) const;
    Token const& advance();
    bool check(TokenKind k) const;
    bool check(TokenKind k, int ahead) const;
    bool match(TokenKind k);
    Token const& expect(TokenKind k, const char* what);
    Token const& expect_ident(const char* what);
    void skip_newlines();

    // ---- types / params ----
    Ijr::TypeNode parse_type_ref(bool allow_union = false);
    Ijr::ParamNode parse_param();
    Ijr::ParamNode parse_param_base();
    // `where T: Base, U: Other` (after a func return type or a class header).
    void parse_constraints(std::vector<Ijr::TypeConstraint>& out);

    // ---- top level ----
    void parse_import();
    void parse_using();
    std::unique_ptr<Ijr::IncludeDecl> parse_include();
    void parse_top_decl();
    std::unique_ptr<Ijr::ClassDecl> parse_class(std::vector<std::string> decors = {},
                                            std::vector<Ijr::TemplateParam> template_params = {});
    std::unique_ptr<Ijr::ErrorClassDecl> parse_error_class();
    std::unique_ptr<Ijr::DataDecl> parse_data();
    std::unique_ptr<Ijr::FuncDecl> parse_func(Ijr::Access acc,
                                              std::vector<std::string> decors,
                                              bool risk_try, bool risk_except);

    // ---- members / bodies ----
    void parse_class_body(Ijr::ClassDecl& cls);
    void parse_error_body(Ijr::ErrorClassDecl& cls);
    std::unique_ptr<Ijr::FieldDecl> parse_field(Ijr::Access acc);
    std::unique_ptr<Ijr::PropertyDecl> parse_property(Ijr::ClassDecl& cls);
    std::vector<Ijr::StmtPtr> parse_block();          // INDENT .. DEDENT
    std::vector<Ijr::StmtPtr> parse_block_or_inline();// indented OR same-line `;` list
    Ijr::StmtPtr parse_statement();
    Ijr::StmtPtr parse_statement_inner();
    void parse_else_arm(Ijr::ElseExpr& el);           // after `else` already consumed
    std::vector<Ijr::StmtPtr> parse_error_arm_list(); // inside ( ... ) until )
    std::vector<Ijr::StmtPtr> parse_inline_list();    // same-line `;`-separated

    // ---- expressions ----
    Ijr::ExprPtr parse_expr();       // full precedence, incl. `else` fallback
    void parse_bit_suffix(Ijr::VarDecl& v); // b'N / b'IDK after an initializer
    Ijr::ExprPtr parse_assign();
    Ijr::ExprPtr parse_compound(Ijr::ExprPtr left);  // x op= e when the next tokens are op =
    Ijr::ExprPtr parse_ternary();
    Ijr::ExprPtr parse_or();
    Ijr::ExprPtr parse_and();
    Ijr::ExprPtr parse_bitor();
    Ijr::ExprPtr parse_bitxor();
    Ijr::ExprPtr parse_bitand();
    Ijr::ExprPtr parse_shift();
    Ijr::ExprPtr parse_equality();
    Ijr::ExprPtr parse_relational();
    Ijr::ExprPtr parse_additive();
    Ijr::ExprPtr parse_multiplicative();
    Ijr::ExprPtr parse_unary();
    Ijr::ExprPtr parse_postfix();
    Ijr::ExprPtr parse_primary();
    void parse_call_args(Ijr::CallExpr& call);
    void parse_callerr_args(std::vector<Ijr::ExprPtr>& args);
};