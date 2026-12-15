#pragma once
// ============================================================
//  Ijr++ AST - one node struct per production in ijr.ebnf
//  Phase 3 deliverable. Feeds semantic analysis + codegen.
//  Children owned via std::unique_ptr; vectors own their items.
// ============================================================
#include <string>
#include <vector>
#include <memory>
#include <set>
#include <iostream>

namespace Ijr {

// ---------- Types ----------
struct TypeNode {
    std::vector<std::string> names;                 // Chunk | ijr :: Math
    std::vector<std::unique_ptr<TypeNode>> generics; // Foo[int, str]
    bool pointer = false;                           // trailing * (any level)
    int ptr_depth = 0;                             // number of trailing * (char** = 2)
    std::vector<std::string> quals;                 // C qualifiers: const, unsigned, long, ...
    bool is_volatile = false;                       // $volatile T (MMIO, driver state)
    bool type_union = false;                        // int|str|bool (array[...])
    std::string to_str() const;
};

// ---------- Parameters ----------
enum class ParamKind { Simple, Pointer, Grouped, Self };

struct Expr;
struct ParamNode {
    ParamKind kind = ParamKind::Simple;
    std::string name;              // primary name
    TypeNode type;
    std::vector<std::string> group; // Grouped: extra field names
    bool simd = false;             // Grouped with @ packing
    bool is_const = false;           // $const param -> const T&
    bool is_ref = false;             // ref/out param -> T&
    bool is_variadic = false;         // trailing ... -> collects into array[T]
    std::unique_ptr<Expr> default_value; // = expr default arg
};

// ---------- Expressions ----------
struct Expr;
struct Stmt;
using ExprPtr = std::unique_ptr<Expr>;
using StmtPtr = std::unique_ptr<Stmt>;

enum class BinOp { Add, Sub, Mul, Div, IntDiv, Mod, Eq, Ne, Lt, Gt, Le, Ge, And, Or,
                   BitAnd, BitOr, BitXor, Shl, Shr };
enum class UnOp  { Neg, Not, AddrOf, BitNot };

// AST node tags: one value per concrete node type, so a walker can
// dispatch with a switch instead of a chain of dynamic_cast checks.
enum class EKind {
    IntLit,
    FloatLit,
    BoolLit,
    StrLit,
    NullLit,
    IdentExpr,
    SelfExpr,
    ErrorLit,
    BinaryExpr,
    TernaryExpr,
    UnaryExpr,
    AssignExpr,
    AwaitExpr,
    MemberExpr,
    DerefExpr,
    IndexExpr,
    CallExpr,
    AllocExpr,
    NewExpr,
    ArrayLit,
    CallErrExpr,
    TupleExpr,
    LambdaExpr,
    SyscallExpr,
    InsnExpr,
    TypeNameExpr,
    FieldNamesExpr,
    ElseExpr
};

struct Expr {
    virtual EKind kind() const = 0;   // O(1) dispatch tag
    int line = 0;
    virtual ~Expr() = default;
    virtual void dump(int d = 0) const = 0;
};

struct IntLit    : Expr { EKind kind() const override { return EKind::IntLit; } long long value = 0;   void dump(int d) const override; };
struct FloatLit  : Expr { EKind kind() const override { return EKind::FloatLit; } double value = 0.0;    void dump(int d) const override; };
struct BoolLit   : Expr { EKind kind() const override { return EKind::BoolLit; } bool value = false;    void dump(int d) const override; };
struct StrLit    : Expr { EKind kind() const override { return EKind::StrLit; } std::string value; bool is_fstring = false; void dump(int d) const override; };
struct NullLit   : Expr { EKind kind() const override { return EKind::NullLit; } void dump(int d) const override; };
struct IdentExpr : Expr { EKind kind() const override { return EKind::IdentExpr; } std::string name;      void dump(int d) const override; };
struct SelfExpr  : Expr { EKind kind() const override { return EKind::SelfExpr; } void dump(int d) const override; };
struct ErrorLit  : Expr { EKind kind() const override { return EKind::ErrorLit; } void dump(int d) const override; };   // #error

struct BinaryExpr : Expr { EKind kind() const override { return EKind::BinaryExpr; } BinOp op; ExprPtr l, r;  void dump(int d) const override; };
struct TernaryExpr: Expr { EKind kind() const override { return EKind::TernaryExpr; } ExprPtr cond, then_e, else_e; void dump(int d) const override; };
struct UnaryExpr  : Expr { EKind kind() const override { return EKind::UnaryExpr; } UnOp op; ExprPtr operand; void dump(int d) const override; };
// op is empty for `target = value`; for compound assignment it is the
// operator text: "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<=", ">>=".
struct AssignExpr : Expr { EKind kind() const override { return EKind::AssignExpr; } ExprPtr target, value; std::string op; void dump(int d) const override; };

struct AwaitExpr  : Expr { EKind kind() const override { return EKind::AwaitExpr; } ExprPtr value;                 void dump(int d) const override; };  // await e -> resumable
struct MemberExpr : Expr { EKind kind() const override { return EKind::MemberExpr; } ExprPtr obj; std::string member; bool through_pointer = false; void dump(int d) const override; };
struct DerefExpr  : Expr { EKind kind() const override { return EKind::DerefExpr; } ExprPtr operand;         void dump(int d) const override; };  // -> pointee
// args is one element for ordinary indexing (a[i]); several for explicit
// template arguments (f[T1, T2] - bound left to right at a call).
struct IndexExpr  : Expr { EKind kind() const override { return EKind::IndexExpr; } ExprPtr obj; std::vector<ExprPtr> args; void dump(int d) const override; };
struct CallExpr   : Expr { EKind kind() const override { return EKind::CallExpr; } ExprPtr callee; std::vector<ExprPtr> args; std::vector<std::string> kwargs; bool forward = false;
                          bool discarded = false;  // statement position: the result is dropped
                          void dump(int d) const override; };

struct AllocExpr  : Expr { EKind kind() const override { return EKind::AllocExpr; } TypeNode type;           void dump(int d) const override; };
struct NewExpr    : Expr { EKind kind() const override { return EKind::NewExpr; } TypeNode type; std::vector<ExprPtr> args; void dump(int d) const override; };
struct ArrayLit   : Expr { EKind kind() const override { return EKind::ArrayLit; } std::vector<TypeNode> types; std::vector<ExprPtr> items; void dump(int d) const override; };
struct CallErrExpr: Expr { EKind kind() const override { return EKind::CallErrExpr; } bool warning = false; TypeNode type; std::vector<ExprPtr> args; void dump(int d) const override; }; // call @ERROR/@WARNING

struct TupleExpr  : Expr { EKind kind() const override { return EKind::TupleExpr; } std::vector<ExprPtr> items; void dump(int d) const override; };  // (a, b, ...) -> std::make_tuple
struct LambdaExpr : Expr { EKind kind() const override { return EKind::LambdaExpr; } std::vector<std::string> params; std::vector<StmtPtr> body; bool has_await = false; void dump(int d) const override; };  // |x, y| expr or |x|: block
struct SyscallExpr : Expr { EKind kind() const override { return EKind::SyscallExpr; } std::vector<ExprPtr> args; void dump(int d) const override; };  // $syscall(n, args...)
struct InsnExpr : Expr { EKind kind() const override { return EKind::InsnExpr; } std::string name; ExprPtr arg; void dump(int d) const override; };  // $insn(name[, arg])
struct TypeNameExpr : Expr { EKind kind() const override { return EKind::TypeNameExpr; } TypeNode type; void dump(int d) const override; };  // $typename(T)
struct FieldNamesExpr : Expr { EKind kind() const override { return EKind::FieldNamesExpr; } TypeNode type; void dump(int d) const override; };  // $fields(T)

// ---------- Statements ----------
struct Stmt;
using StmtPtr = std::unique_ptr<Stmt>;

enum class SKind {
    ReturnStmt,
    ExprStmt,
    CommentStmt,
    BindDecl,
    VarDecl,
    ScopedDecl,
    RefDecl,
    CallErrStmt,
    DeleteStmt,
    BreakStmt,
    ContinueStmt,
    FenceStmt,
    AtomicStmt,
    ThreadStmt,
    JoinStmt,
    ComptimeBlockStmt,
    BlockStmt,
    IfStmt,
    ForEachStmt,
    WhileStmt,
    ForStmt
};

struct Stmt {
    virtual SKind kind() const = 0;   // O(1) dispatch tag
    int line = 0;
    virtual ~Stmt() = default;
    virtual void dump(int d = 0) const = 0;
};

// else-fallback:  else printl(#error)  OR  else (call @ERROR ...; return null)
struct ElseArm {
    bool has = false;
    std::vector<StmtPtr> stmts;
    void dump(int d) const;
};

// expr with else fallback:  alloc(Block) else printl(#error)  |  find(id) else (call @ERROR ...; return null)
struct ElseExpr : Expr { EKind kind() const override { return EKind::ElseExpr; }
    ExprPtr value;
    ElseArm els;
    void dump(int d) const override;
};

struct ReturnStmt : Stmt { SKind kind() const override { return SKind::ReturnStmt; } ExprPtr value; ElseArm els;  void dump(int d) const override; };
struct ExprStmt   : Stmt { SKind kind() const override { return SKind::ExprStmt; } ExprPtr expr; ElseArm els;   void dump(int d) const override; };
struct CommentStmt: Stmt { SKind kind() const override { return SKind::CommentStmt; } std::string text;            void dump(int d) const override; };
struct BindDecl   : Stmt { SKind kind() const override { return SKind::BindDecl; } std::vector<std::string> names; ExprPtr init; void dump(int d) const override; };  // (a, b) := e
struct VarDecl : Stmt { SKind kind() const override { return SKind::VarDecl; } TypeNode type; std::string name; ExprPtr init;
                        bool inferred = false;   // x := e  (type from initializer)
                        bool is_simd = false;    // $SIMD x := e (broadcast/vector bind)
                        bool is_comptime = false; // $comptime: constexpr (compile-time value)
                        int  bit_width = 0;      // 0 none, -1 b'IDK, N b'N
                        void dump(int d) const override; };
struct ScopedDecl : VarDecl { SKind kind() const override { return SKind::ScopedDecl; } void dump(int d) const override; };
struct RefDecl    : VarDecl { SKind kind() const override { return SKind::RefDecl; } void dump(int d) const override; };
struct CallErrStmt: Stmt { SKind kind() const override { return SKind::CallErrStmt; } bool warning = false; TypeNode type; std::vector<ExprPtr> args; void dump(int d) const override; };
struct DeleteStmt : Stmt { SKind kind() const override { return SKind::DeleteStmt; } ExprPtr operand;                 void dump(int d) const override; };
struct BreakStmt    : Stmt { SKind kind() const override { return SKind::BreakStmt; }                                   void dump(int d) const override; };
struct ContinueStmt : Stmt { SKind kind() const override { return SKind::ContinueStmt; }                                   void dump(int d) const override; };
// $fence[(order)] - memory fence; $atomic x += n / x -= n / x = n.
struct FenceStmt  : Stmt { SKind kind() const override { return SKind::FenceStmt; } std::string order = "seq_cst";      void dump(int d) const override; };
struct AtomicStmt : Stmt { SKind kind() const override { return SKind::AtomicStmt; } ExprPtr target; std::string op; ExprPtr value; void dump(int d) const override; };
// $thread t = f(args)  /  $join t
struct ThreadStmt : Stmt { SKind kind() const override { return SKind::ThreadStmt; } std::string name; ExprPtr call;   void dump(int d) const override; };
struct JoinStmt   : Stmt { SKind kind() const override { return SKind::JoinStmt; } std::string name;                  void dump(int d) const override; };

// A group of statements in the SAME scope (no braces): `int x, y` desugars
// to two declarations that must both stay visible.
struct BlockStmt : Stmt { SKind kind() const override { return SKind::BlockStmt; } std::vector<StmtPtr> body; void dump(int d) const override; };
struct ComptimeBlockStmt : Stmt { SKind kind() const override { return SKind::ComptimeBlockStmt; } std::vector<StmtPtr> body; void dump(int d) const override; };

struct IfStmt : Stmt { SKind kind() const override { return SKind::IfStmt; }
    ExprPtr cond;
    std::vector<StmtPtr> then_body;
    std::vector<StmtPtr> else_body;
    bool is_comptime = false;   // $comptime if: if constexpr
    void dump(int d) const override;
};

struct ForEachStmt : Stmt { SKind kind() const override { return SKind::ForEachStmt; }
    std::string name;
    ExprPtr iterable;
    std::vector<StmtPtr> body;
    void dump(int d) const override;
};

struct WhileStmt : Stmt { SKind kind() const override { return SKind::WhileStmt; }
    ExprPtr cond;
    std::vector<StmtPtr> body;
    void dump(int d) const override;
};

// increment clause:  j++ | j-- | j** | j+N | j-N | j*N | j//N | j\N
enum class IncOp { Inc, Dec, Double, AddN, SubN, MulN, IntDivN, RevDivN };
struct ForStmt : Stmt { SKind kind() const override { return SKind::ForStmt; }
    std::unique_ptr<VarDecl> init;   // for (int i = 0; cond; inc)
    ExprPtr cond;
    IncOp inc_op = IncOp::Inc;
    long long inc_n = 1;             // used when AddN/SubN/MulN/IntDivN/RevDivN
    std::vector<StmtPtr> body;
    void dump(int d) const override;
};

// ---------- Functions ----------
enum class Access { None, Public, Private, Protected };

// Generic parameter: a type (`temp@type[T]`) or a compile-time value
// (`temp@int[N]`, `temp@bool[B]`, `temp@value[V]` -> auto).
struct TemplateParam {
    std::string kind = "type";   // type | int | bool | value
    std::string name;
};

// A generic constraint: `where T: Base` - the type bound to T must be Base
// (or inherit from it; for primitives, be exactly it).
struct TypeConstraint {
    std::string param;
    TypeNode type;
};

struct FuncDecl {
    Access access = Access::None;
    std::vector<std::string> decorators;
    std::vector<TypeConstraint> constraints; // where T: Base, U: Other
    bool risk_try = false;
    bool risk_except = false;
    bool is_static = false;          // static func -> C++ static method
    std::vector<TemplateParam> template_params; // temp@type[T] / temp@int[N]
    std::string name;
    bool is_constructor = false;     // name == "InMySelf"
    std::vector<ParamNode> params;
    TypeNode ret;
    std::vector<ParamNode> named_rets;  // -> (int(q), int(r)): named result vars
    std::vector<StmtPtr> body;
    bool has_await = false;         // body contains await: runs on a resumable fiber
    bool await_unsupported = false; // await only inside a lambda/handler: no coroutine transform
    // Names called in a value context (not a discarded statement, not inside
    // a nested lambda): async propagation makes the caller async when one of
    // them is.
    std::set<std::string> calls;
    void dump(int d) const;
};

struct FieldDecl {
    Access access = Access::None;
    bool is_static = false;          // static field -> C++ inline static member
    TypeNode type;
    std::string name;
    ExprPtr init;
    bool is_signal = false;         // signal field -> ijr::Signal<T>
    int align = 0;                  // $align(N): alignment in bytes (0 = natural)
    int bits = 0;                   // $bits(N): bitfield width (0 = full field)
    std::string section;            // $section("..."): linker section
    void dump(int d) const;
};

struct PropertyDecl {
    TypeNode type;
    std::string name;
    std::vector<StmtPtr> get_body;
    std::string set_param;
    std::vector<StmtPtr> set_body;
    void dump(int d) const;
};

struct ClassDecl {
    std::string kind;                 // Public | Private | Custom | ERROR | ""
    std::string name;
    std::vector<ParamNode> params;
    std::vector<std::string> inherits; // inherits: A, B (multiple base types)
    TypeNode output;                  // -> type (optional)
    std::vector<std::string> decorators; // $alloc / $balloc / $ (from $$)
    bool packed = false;              // $packed: no padding between members
    int align = 0;                    // $align(N): class alignment in bytes
    std::vector<TemplateParam> template_params; // temp@type[T] / temp@int[N]
    std::vector<TypeConstraint> constraints; // where T: Base, U: Other
    std::vector<std::unique_ptr<FuncDecl>> funcs;
    std::vector<std::unique_ptr<FieldDecl>> fields;
    std::vector<std::unique_ptr<PropertyDecl>> props;
    void dump(int d) const;
};

struct ErrorClassDecl {
    std::string name;
    std::vector<ParamNode> params;
    std::vector<std::string> inherits; // inherits: A, B (multiple base types)
    TypeNode output;
    std::vector<std::unique_ptr<FuncDecl>> funcs;
    std::vector<std::unique_ptr<FieldDecl>> fields;
    void dump(int d) const;
};

struct DataDecl {
    std::string kind;                 // FLOAT | INT | BOOL | ""
    std::string name;
    TypeNode field_type;
    std::vector<std::string> fields;
    bool simd = false;                // @ packing
    int bit_width = 0;
    bool bit_width_idk = false;       // $b'IDK
    TypeNode output;                  // -> type
    void dump(int d) const;
};

struct ImportDecl {
    std::vector<std::string> path;    // ijr :: Math
    std::string extension;           // optional <rsijr> / <h> / <hpp> suffix
    bool is_from = false;            // from <path> import ...
    std::vector<std::string> from_names;   // imported symbols
    std::vector<std::string> from_aliases; // their local aliases (name as alias)
    void dump(int d) const;
};
struct UsingDecl {
    std::string ns;                   // using @std
    void dump(int d) const;
};

struct IncludeDecl {
    std::string path;                 // include <foo.h>  or  include "foo.h"
    bool system = false;              // true = <...>, false = "..."
    void dump(int d) const;
};

// ---------- Program ----------
struct Program {
    std::vector<ImportDecl> imports;
    std::vector<UsingDecl> usings;
    std::vector<std::unique_ptr<IncludeDecl>> includes;
    std::vector<std::unique_ptr<ClassDecl>> classes;
    std::vector<std::unique_ptr<ErrorClassDecl>> error_classes;
    std::vector<std::unique_ptr<DataDecl>> datas;
    std::vector<std::unique_ptr<FuncDecl>> free_funcs;   // top-level funcs
    bool uses_dyn = false;   // any Dyn (variant) dynamic value in the program
    bool uses_any = false;   // any Any (std::any) dynamic value in the program
    bool uses_big = false;   // any IjrBig (arbitrary-width integer)
    bool uses_simd = false;  // any SIMD type / $SIMD declaration
    bool uses_await = false; // any await expression (emits the await runtime)
    bool uses_thread = false; // any $thread statement
    bool uses_syscall = false; // any $syscall expression
    bool uses_insn = false;    // any $insn intrinsic
    void dump() const;
};

} // namespace Ijr