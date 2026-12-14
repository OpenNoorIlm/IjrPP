// ============================================================
//  Ijr++ Semantic Analyzer - Phase 4 (implementation)
//  Implements the Ijr++ semantic rules documented in the spec.
//  Throws std::runtime_error on the first semantic error found.
// ============================================================
#include "sema/sema.hpp"
#include <set>
#include <string>

namespace Ijr {

std::string SemanticChecker::line_msg(int line) {
    return line > 0 ? " (line " + std::to_string(line) + ")" : "";
}

// Overload signature: name + comma-joined param types (self params excluded).
// Two funcs with the same signature are a redefinition; differing signatures
// with the same name are overloads.
std::string SemanticChecker::func_signature(const FuncDecl& f) {
    std::string s = f.name + "(";
    bool first = true;
    for (auto& p : f.params) {
        if (p.kind == ParamKind::Self) continue;
        if (!first) s += ",";
        first = false;
        s += p.type.to_str();
    }
    s += ")";
    return s;
}

void SemanticChecker::check(Program& prog) {
    // Rule 1: data declarations
    for (auto& d : prog.datas)
        check_data(*d);

    // Rules 4 & 6: classes and error classes
    for (auto& c : prog.classes)
        check_class(*c);
    for (auto& c : prog.error_classes)
        check_error_class(*c);

    // Rules 2 & 4: free (top-level) functions
    for (auto& f : prog.free_funcs) {
        if (f->access != Access::None)
            throw std::runtime_error("top-level function cannot have an access modifier");
        check_func(*f, /*in_class=*/false);
    }
}

// ---------------- Rule 1: $b' width validation (DataDecl) ----------------
void SemanticChecker::check_data(DataDecl& d) {
    // All data declarations must declare at least one field.
    if (d.fields.empty())
        throw std::runtime_error("data must have fields");

    // Determine the effective kind (explicit prefix, or inferred).
    std::string kind = d.kind;
    if (kind.empty()) {
        // No prefix (e.g. `data Packed(...)`): infer from the field type.
        if (d.field_type.names.empty())
            throw std::runtime_error("cannot infer data kind");
        const std::string& n = d.field_type.names[0];
        if (n == "float")            kind = "FLOAT";
        else if (n == "int")         kind = "INT";
        else if (n == "bool")        kind = "BOOL";
        else if (n == "BlockID")     kind = "INT"; // known SIMD integer compound
        else                         throw std::runtime_error("cannot infer data kind");
    }

    // $b'IDK is always legal (no explicit numeric width).
    if (d.bit_width_idk)
        return;

    // Only validate when an explicit numeric width was given.
    if (d.bit_width != 0) {
        if (kind == "FLOAT") {
            if (d.bit_width != 16 && d.bit_width != 32 && d.bit_width != 64)
                throw std::runtime_error("FLOAT data bit width must be 16, 32, or 64");
        } else if (kind == "INT" || kind == "BOOL") {
            if (d.bit_width <= 0)
                throw std::runtime_error("bit width must be positive");
        }
    }
}

// ---------------- Rules 2 & 3: methods / free funcs ----------------
void SemanticChecker::check_func(FuncDecl& f, bool in_class) {
    // Rule 3: an InMySelf constructor must declare a return type.
    if (f.is_constructor && f.ret.names.empty())
        throw std::runtime_error("InMySelf must declare a return type");

    // Rule 2: self-parameter policy.
    int self_count = 0;
    for (auto& p : f.params)
        if (p.kind == ParamKind::Self) ++self_count;

    if (in_class) {
        if (f.is_static) {
            if (self_count != 0)
                throw std::runtime_error("static method cannot have a self param");
        } else if (self_count != 1) {
            throw std::runtime_error("class method must have exactly one self param");
        }
    } else {
        if (self_count != 0)
            throw std::runtime_error("free function cannot have a self param");
    }

    // Variadic tail parameter: must be last and passed by value.
    for (size_t i = 0; i < f.params.size(); ++i) {
        auto& p = f.params[i];
        if (!p.is_variadic) continue;
        if (i + 1 != f.params.size())
            throw std::runtime_error("variadic parameter must be last in '" + f.name + "'");
        if (p.kind == ParamKind::Self)
            throw std::runtime_error("self cannot be variadic");
        if (p.is_ref || p.is_const)
            throw std::runtime_error("variadic parameter cannot be ref/$const");
        if (p.type.names.empty())
            throw std::runtime_error("variadic parameter needs a type");
    }
    for (auto& p : f.named_rets)
        if (p.is_variadic)
            throw std::runtime_error("named return cannot be variadic");

    // Walk the body for nested Rules 5 & 7.
    for (auto& s : f.body)
        check_stmt(*s);
}

// ---------------- Rule 6: duplicate members in a class ----------------
void SemanticChecker::check_class(ClassDecl& c) {
    // Rule 4: class kind must be one of the allowed values.
    if (c.kind != "" && c.kind != "Public" && c.kind != "Private" && c.kind != "Custom")
        throw std::runtime_error("invalid class kind");

    // $-decorator validation: $balloc and $alloc are mutually exclusive.
    bool has_balloc = false, has_alloc = false;
    for (auto& d : c.decorators) {
        if (d == "balloc") has_balloc = true;
        else if (d == "alloc" || d.rfind("alloc(", 0) == 0) has_alloc = true;
        else if (d != "$" && d != "move" && d != "simd" && d != "packed" && d.rfind("align(", 0) != 0) throw std::runtime_error("unknown $-decorator on class '" + c.name + "'");
    }
    if (has_balloc && has_alloc)
        throw std::runtime_error("$balloc and $alloc are mutually exclusive on class '" + c.name + "'");

    std::set<std::string> fn, fd;
    for (auto& m : c.funcs) {
        if (!fn.insert(func_signature(*m)).second)
            throw std::runtime_error("duplicate function '" + m->name + "' in class");
        check_func(*m, /*in_class=*/true);
    }
    for (auto& m : c.fields) {
        if (!fd.insert(m->name).second)
            throw std::runtime_error("duplicate field '" + m->name + "' in class");
    }
}

void SemanticChecker::check_error_class(ErrorClassDecl& c) {
    std::set<std::string> fn, fd;
    for (auto& m : c.funcs) {
        if (!fn.insert(func_signature(*m)).second)
            throw std::runtime_error("duplicate function '" + m->name + "' in class");
        check_func(*m, /*in_class=*/true);
    }
    for (auto& m : c.fields) {
        if (!fd.insert(m->name).second)
            throw std::runtime_error("duplicate field '" + m->name + "' in class");
    }
}

// ---------------- statement walker ----------------
void SemanticChecker::check_stmt(Stmt& s) {
    if (auto* f = dynamic_cast<ForStmt*>(&s)) { loop_depth_++; check_for(*f); loop_depth_--; return; }
    if (auto* fe = dynamic_cast<ForEachStmt*>(&s)) {
        if (fe->iterable) check_expr(*fe->iterable);
        loop_depth_++;
        for (auto& st : fe->body) check_stmt(*st);
        loop_depth_--;
        return;
    }

    if (dynamic_cast<BreakStmt*>(&s) || dynamic_cast<ContinueStmt*>(&s)) {
        if (loop_depth_ == 0)
            throw std::runtime_error(std::string(dynamic_cast<BreakStmt*>(&s) ? "break" : "continue") +
                                     " outside loop" + line_msg(s.line));
        return;
    }

    if (auto* r = dynamic_cast<ReturnStmt*>(&s)) {
        if (r->value) check_expr(*r->value);
        if (r->els.has) check_else(r->els);
        return;
    }
    if (auto* e = dynamic_cast<ExprStmt*>(&s)) {
        if (e->expr) check_expr(*e->expr);
        if (e->els.has) check_else(e->els);
        return;
    }
    if (auto* bd = dynamic_cast<BindDecl*>(&s)) {
        if (bd->init) check_expr(*bd->init);
        return;
    }
    if (auto* bd = dynamic_cast<BindDecl*>(&s)) {
        if (bd->init) check_expr(*bd->init);
        return;
    }
    if (auto* v = dynamic_cast<VarDecl*>(&s)) {  // covers ScopedDecl & RefDecl
        if (v->init) check_expr(*v->init);
        return;
    }
    if (auto* i = dynamic_cast<IfStmt*>(&s)) {
        if (i->cond) check_expr(*i->cond);
        for (auto& st : i->then_body) check_stmt(*st);
        for (auto& st : i->else_body) check_stmt(*st);
        return;
    }
    if (auto* cb = dynamic_cast<ComptimeBlockStmt*>(&s)) {
        for (auto& st : cb->body) check_stmt(*st);
        return;
    }
    if (auto* w = dynamic_cast<WhileStmt*>(&s)) {
        if (w->cond) check_expr(*w->cond);
        loop_depth_++;
        for (auto& st : w->body) check_stmt(*st);
        loop_depth_--;
        return;
    }
    if (auto* ce = dynamic_cast<CallErrStmt*>(&s)) {
        for (auto& a : ce->args) check_expr(*a);
        return;
    }
    // CommentStmt: nothing to check.
}

// ---------------- expression walker (finds ElseExpr / Rule 5) ----------------
void SemanticChecker::check_expr(Expr& e) {
    if (auto* el = dynamic_cast<ElseExpr*>(&e)) {
        check_else(el->els);
        if (el->value) check_expr(*el->value);
        return;
    }
    if (auto* b = dynamic_cast<BinaryExpr*>(&e)) {
        check_expr(*b->l); check_expr(*b->r);
        return;
    }
    if (auto* u = dynamic_cast<UnaryExpr*>(&e)) {
        if (u->operand) check_expr(*u->operand);
        return;
    }
    if (auto* aw = dynamic_cast<AwaitExpr*>(&e)) {
        if (aw->value) check_expr(*aw->value);
        return;
    }
    if (auto* a = dynamic_cast<AssignExpr*>(&e)) {
        check_expr(*a->target); check_expr(*a->value);
        return;
    }
    if (auto* m = dynamic_cast<MemberExpr*>(&e)) {
        if (m->obj) check_expr(*m->obj);
        return;
    }
    if (auto* d = dynamic_cast<DerefExpr*>(&e)) {
        if (d->operand) check_expr(*d->operand);
        return;
    }
    if (auto* ix = dynamic_cast<IndexExpr*>(&e)) {
        check_expr(*ix->obj);
        for (auto& a : ix->args) if (a) check_expr(*a);
        return;
    }
    if (auto* c = dynamic_cast<CallExpr*>(&e)) {
        if (c->callee) check_expr(*c->callee);
        for (auto& a : c->args) check_expr(*a);
        return;
    }
    if (auto* n = dynamic_cast<NewExpr*>(&e)) {
        for (auto& a : n->args) check_expr(*a);
        return;
    }
    if (auto* tp = dynamic_cast<TupleExpr*>(&e)) {
        for (auto& it : tp->items) check_expr(*it);
        return;
    }
    if (auto* tp = dynamic_cast<TupleExpr*>(&e)) {
        for (auto& it : tp->items) check_expr(*it);
        return;
    }
    if (auto* ar = dynamic_cast<ArrayLit*>(&e)) {
        for (auto& it : ar->items) check_expr(*it);
        return;
    }
    if (auto* ce = dynamic_cast<CallErrExpr*>(&e)) {
        for (auto& a : ce->args) check_expr(*a);
        return;
    }
    // Literals, IdentExpr, SelfExpr, ErrorLit, NullLit, AllocExpr: leaves.
}

// ---------------- Rule 7: for-loop increment sanity ----------------
void SemanticChecker::check_for(ForStmt& f) {
    switch (f.inc_op) {
        case IncOp::AddN:
        case IncOp::SubN:
        case IncOp::MulN:
        case IncOp::IntDivN:
        case IncOp::RevDivN:
            if (f.inc_n == 0)
                throw std::runtime_error("for-loop increment amount must be nonzero" + line_msg(f.line));
            break;
        default:
            break; // Inc / Dec / Double always fine
    }
    if (f.init && f.init->init) check_expr(*f.init->init);
    if (f.cond) check_expr(*f.cond);
    for (auto& st : f.body) check_stmt(*st);
}

// ---------------- Rule 5: else fallback consistency ----------------
void SemanticChecker::check_else(ElseArm& els) {
    if (!els.has || els.stmts.empty())
        throw std::runtime_error("else arm must contain at least one statement");
    for (auto& s : els.stmts)
        check_stmt(*s);
}

} // namespace Ijr