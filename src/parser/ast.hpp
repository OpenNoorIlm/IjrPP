#pragma once
// ============================================================
//  Ijr++ AST - one node struct per production in ijr.ebnf
//  Phase 3 deliverable. Feeds semantic analysis + codegen.
//  Children owned via std::unique_ptr; vectors own their items.
// ============================================================
#include <string>
#include <vector>
#include <memory>
#include <iostream>

namespace Ijr {

// ---------- Types ----------
struct TypeNode {
    std::vector<std::string> names;                 // Chunk | ijr :: Math
    std::vector<std::unique_ptr<TypeNode>> generics; // Foo[int, str]
    bool pointer = false;                           // trailing *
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
    std::unique_ptr<Expr> default_value; // = expr default arg
};

// ---------- Expressions ----------
struct Expr;
using ExprPtr = std::unique_ptr<Expr>;

enum class BinOp { Add, Sub, Mul, Div, IntDiv, Mod, Eq, Ne, Lt, Gt, Le, Ge, And, Or };
enum class UnOp  { Neg, Not, AddrOf };

struct Expr {
    int line = 0;
    virtual ~Expr() = default;
    virtual void dump(int d = 0) const = 0;
};

struct IntLit    : Expr { long long value = 0;   void dump(int d) const override; };
struct FloatLit  : Expr { double value = 0.0;    void dump(int d) const override; };
struct BoolLit   : Expr { bool value = false;    void dump(int d) const override; };
struct StrLit    : Expr { std::string value; bool is_fstring = false; void dump(int d) const override; };
struct NullLit   : Expr { void dump(int d) const override; };
struct IdentExpr : Expr { std::string name;      void dump(int d) const override; };
struct SelfExpr  : Expr { void dump(int d) const override; };
struct ErrorLit  : Expr { void dump(int d) const override; };   // #error

struct BinaryExpr : Expr { BinOp op; ExprPtr l, r;  void dump(int d) const override; };
struct TernaryExpr: Expr { ExprPtr cond, then_e, else_e; void dump(int d) const override; };
struct UnaryExpr  : Expr { UnOp op; ExprPtr operand; void dump(int d) const override; };
struct AssignExpr : Expr { ExprPtr target, value;   void dump(int d) const override; };

struct MemberExpr : Expr { ExprPtr obj; std::string member; bool through_pointer = false; void dump(int d) const override; };
struct DerefExpr  : Expr { ExprPtr operand;         void dump(int d) const override; };  // -> pointee
struct IndexExpr  : Expr { ExprPtr obj, index;      void dump(int d) const override; };
struct CallExpr   : Expr { ExprPtr callee; std::vector<ExprPtr> args; std::vector<std::string> kwargs; bool forward = false; void dump(int d) const override; };

struct AllocExpr  : Expr { TypeNode type;           void dump(int d) const override; };
struct NewExpr    : Expr { TypeNode type; std::vector<ExprPtr> args; void dump(int d) const override; };
struct ArrayLit   : Expr { std::vector<TypeNode> types; std::vector<ExprPtr> items; void dump(int d) const override; };
struct CallErrExpr: Expr { bool warning = false; TypeNode type; std::vector<ExprPtr> args; void dump(int d) const override; }; // call @ERROR/@WARNING

// ---------- Statements ----------
struct Stmt;
using StmtPtr = std::unique_ptr<Stmt>;

struct Stmt {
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
struct ElseExpr : Expr {
    ExprPtr value;
    ElseArm els;
    void dump(int d) const override;
};

struct ReturnStmt : Stmt { ExprPtr value; ElseArm els;  void dump(int d) const override; };
struct ExprStmt   : Stmt { ExprPtr expr; ElseArm els;   void dump(int d) const override; };
struct CommentStmt: Stmt { std::string text;            void dump(int d) const override; };

struct VarDecl : Stmt { TypeNode type; std::string name; ExprPtr init;
                        bool inferred = false;   // x := e  (type from initializer)
                        int  bit_width = 0;      // 0 none, -1 b'IDK, N b'N
                        void dump(int d) const override; };
struct ScopedDecl : VarDecl { void dump(int d) const override; };
struct RefDecl    : VarDecl { void dump(int d) const override; };
struct CallErrStmt: Stmt { bool warning = false; TypeNode type; std::vector<ExprPtr> args; void dump(int d) const override; };
struct DeleteStmt : Stmt { ExprPtr operand;                 void dump(int d) const override; };

struct IfStmt : Stmt {
    ExprPtr cond;
    std::vector<StmtPtr> then_body;
    std::vector<StmtPtr> else_body;
    void dump(int d) const override;
};

struct WhileStmt : Stmt {
    ExprPtr cond;
    std::vector<StmtPtr> body;
    void dump(int d) const override;
};

// increment clause:  j++ | j-- | j** | j+N | j-N | j*N | j//N | j\N
enum class IncOp { Inc, Dec, Double, AddN, SubN, MulN, IntDivN, RevDivN };
struct ForStmt : Stmt {
    std::unique_ptr<VarDecl> init;   // for (int i = 0; cond; inc)
    ExprPtr cond;
    IncOp inc_op = IncOp::Inc;
    long long inc_n = 1;             // used when AddN/SubN/MulN/IntDivN/RevDivN
    std::vector<StmtPtr> body;
    void dump(int d) const override;
};

// ---------- Functions ----------
enum class Access { None, Public, Private, Protected };

struct FuncDecl {
    Access access = Access::None;
    std::vector<std::string> decorators;
    bool risk_try = false;
    bool risk_except = false;
    bool is_static = false;          // static func -> C++ static method
    std::vector<std::string> type_params; // temp@type[T] generic function params
    std::string name;
    bool is_constructor = false;     // name == "InMySelf"
    std::vector<ParamNode> params;
    TypeNode ret;
    std::vector<StmtPtr> body;
    void dump(int d) const;
};

struct FieldDecl {
    Access access = Access::None;
    bool is_static = false;          // static field -> C++ inline static member
    TypeNode type;
    std::string name;
    ExprPtr init;
    void dump(int d) const;
};

// ---------- Top-level ----------
struct ClassDecl {
    std::string kind;                 // Public | Private | Custom | ERROR | ""
    std::string name;
    std::vector<ParamNode> params;
    std::vector<std::string> inherits; // inherits: A, B (multiple base types)
    TypeNode output;                  // -> type (optional)
    std::vector<std::string> decorators; // $alloc / $balloc / $ (from $$)
    std::vector<std::string> type_params; // temp@type[T] generic params
    std::vector<std::unique_ptr<FuncDecl>> funcs;
    std::vector<std::unique_ptr<FieldDecl>> fields;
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

// ---------- Program ----------
struct Program {
    std::vector<ImportDecl> imports;
    std::vector<UsingDecl> usings;
    std::vector<std::unique_ptr<ClassDecl>> classes;
    std::vector<std::unique_ptr<ErrorClassDecl>> error_classes;
    std::vector<std::unique_ptr<DataDecl>> datas;
    std::vector<std::unique_ptr<FuncDecl>> free_funcs;   // top-level funcs
    bool uses_dyn = false;   // any Dyn (variant) dynamic value in the program
    bool uses_any = false;   // any Any (std::any) dynamic value in the program
    bool uses_big = false;   // any IjrBig (arbitrary-width integer)
    void dump() const;
};

} // namespace Ijr