#include "ast.hpp"
namespace Ijr {
static void indent(int d) { for (int i = 0; i < d; ++i) std::cout << "  "; }
static const char* binop_str(BinOp op) {
    switch (op) {
        case BinOp::Add: return "+";     case BinOp::Sub: return "-";
        case BinOp::Mul: return "*";     case BinOp::Div: return "/";
        case BinOp::IntDiv: return "//"; case BinOp::Mod: return "%"; case BinOp::Eq: return "==";
        case BinOp::Ne: return "!=";     case BinOp::Lt: return "<";
        case BinOp::Gt: return ">";      case BinOp::Le: return "<=";
        case BinOp::Ge: return ">=";     case BinOp::And: return "and";
        case BinOp::Or: return "or";
        case BinOp::BitAnd: return "&";  case BinOp::BitOr: return "|";
        case BinOp::BitXor: return "^";  case BinOp::Shl: return "<<";
        case BinOp::Shr: return ">>";
    }
    return "?";
}
std::string TypeNode::to_str() const {
    std::string s;
    if (is_volatile) s += "volatile ";
    for (size_t i = 0; i < names.size(); ++i) { if (i) s += "::"; s += names[i]; }
    if (!generics.empty()) {
        s += "[";
        for (size_t i = 0; i < generics.size(); ++i) { if (i) s += ","; s += generics[i]->to_str(); }
        s += "]";
    }
    if (pointer) s += "*";
    return s;
}
void Expr::dump(int) const {}
void IntLit::dump(int d) const   { indent(d); std::cout << "(int " << value << ")\n"; }
void FloatLit::dump(int d) const { indent(d); std::cout << "(float " << value << ")\n"; }
void BoolLit::dump(int d) const  { indent(d); std::cout << "(bool " << (value ? "true" : "false") << ")\n"; }
void StrLit::dump(int d) const   { indent(d); std::cout << (is_fstring ? "(fstring " : "(string ") << '"' << value << "\")\n"; }
void NullLit::dump(int d) const  { indent(d); std::cout << "(null)\n"; }
void IdentExpr::dump(int d) const{ indent(d); std::cout << "(ident " << name << ")\n"; }
void SelfExpr::dump(int d) const { indent(d); std::cout << "(self)\n"; }
void ErrorLit::dump(int d) const { indent(d); std::cout << "(#error)\n"; }
void BinaryExpr::dump(int d) const {
    indent(d); std::cout << "(binop " << binop_str(op) << "\n";
    if (l) l->dump(d + 1);
    if (r) r->dump(d + 1);
    indent(d); std::cout << ")\n";
}
void TernaryExpr::dump(int d) const {
    indent(d); std::cout << "(ternary\n";
    if (cond) cond->dump(d + 1);
    if (then_e) then_e->dump(d + 1);
    if (else_e) else_e->dump(d + 1);
    indent(d); std::cout << ")\n";
}
void UnaryExpr::dump(int d) const {
    indent(d); std::cout << "(unop " << (op == UnOp::Neg ? "-" : op == UnOp::Not ? "not" : op == UnOp::AddrOf ? "&" : "~") << "\n";
    if (operand) operand->dump(d + 1);
    indent(d); std::cout << ")\n";
}
void AssignExpr::dump(int d) const {
    indent(d); std::cout << "(assign " << (op.empty() ? "=" : op) << "\n";
    if (target) target->dump(d + 1);
    if (value) value->dump(d + 1);
    indent(d); std::cout << ")\n";
}
void MemberExpr::dump(int d) const {
    indent(d); std::cout << (through_pointer ? "(member->& " : "(member . ") << member << "\n";
    if (obj) obj->dump(d + 1);
    indent(d); std::cout << ")\n";
}
void AwaitExpr::dump(int d) const {
    indent(d); std::cout << "(await\n";
    if (value) value->dump(d + 1);
    indent(d); std::cout << ")\n";
}
void DerefExpr::dump(int d) const {
    indent(d); std::cout << "(deref ->\n";
    if (operand) operand->dump(d + 1);
    indent(d); std::cout << ")\n";
}
void IndexExpr::dump(int d) const {
    indent(d); std::cout << "(index\n";
    if (obj) obj->dump(d + 1);
    for (auto& a : args) if (a) a->dump(d + 1);
    indent(d); std::cout << ")\n";
}
void CallExpr::dump(int d) const {
    indent(d); std::cout << (forward ? "(call ..\n" : "(call\n");
    if (callee) callee->dump(d + 1);
    for (size_t i = 0; i < args.size(); ++i) {
        if (i < kwargs.size() && !kwargs[i].empty())
            { indent(d + 1); std::cout << "(kw " << kwargs[i] << ")\n"; }
        args[i]->dump(d + 1);
    }
    indent(d); std::cout << ")\n";
}
void AllocExpr::dump(int d) const { indent(d); std::cout << "(alloc " << type.to_str() << ")\n"; }
void NewExpr::dump(int d) const {
    indent(d); std::cout << "(new " << type.to_str() << "\n";
    for (auto& a : args) a->dump(d + 1);
    indent(d); std::cout << ")\n";
}
void ArrayLit::dump(int d) const {
    indent(d); std::cout << "(array[";
    for (size_t i = 0; i < types.size(); ++i) { if (i) std::cout << "|"; std::cout << types[i].to_str(); }
    std::cout << "]\n";
    for (auto& it : items) it->dump(d + 1);
    indent(d); std::cout << ")\n";
}
void CallErrExpr::dump(int d) const {
    indent(d); std::cout << (warning ? "(call @WARNING " : "(call @ERROR ") << type.to_str() << "\n";
    for (auto& a : args) a->dump(d + 1);
    indent(d); std::cout << ")\n";
}

void SyscallExpr::dump(int d) const {
    indent(d); std::cout << "(syscall\n";
    for (auto& a : args) if (a) a->dump(d + 1);
    indent(d); std::cout << ")\n";
}
void FieldNamesExpr::dump(int d) const { indent(d); std::cout << "(fields " << type.to_str() << ")\n"; }
void TypeNameExpr::dump(int d) const { indent(d); std::cout << "(typename " << type.to_str() << ")\n"; }
void InsnExpr::dump(int d) const {
    indent(d); std::cout << "(insn " << name;
    if (arg) { std::cout << "\n"; arg->dump(d + 1); indent(d); }
    std::cout << ")\n";
}
void LambdaExpr::dump(int d) const {
    indent(d); std::cout << "(lambda |";
    for (size_t i = 0; i < params.size(); ++i) { if (i) std::cout << ", "; std::cout << params[i]; }
    std::cout << "|\n";
    for (auto& s : body) s->dump(d + 1);
    indent(d); std::cout << ")\n";
}

void TupleExpr::dump(int d) const {
    indent(d); std::cout << "(tuple\n";
    for (auto& it : items) it->dump(d + 1);
    indent(d); std::cout << ")\n";
}

void BindDecl::dump(int d) const {
    indent(d); std::cout << "(bind [";
    for (size_t i = 0; i < names.size(); ++i) { if (i) std::cout << " "; std::cout << names[i]; }
    std::cout << "]\n";
    if (init) init->dump(d + 1);
    indent(d); std::cout << ")\n";
}

void ElseExpr::dump(int d) const {
    indent(d); std::cout << "(else\n";
    if (value) value->dump(d + 1);
    els.dump(d + 1);
    indent(d); std::cout << ")\n";
}
void ElseArm::dump(int d) const {
    if (!has) return;
    indent(d); std::cout << "(else-arm\n";
    for (auto& s : stmts) s->dump(d + 1);
    indent(d); std::cout << ")\n";
}
void ReturnStmt::dump(int d) const {
    indent(d); std::cout << "(return\n";
    if (value) value->dump(d + 1);
    els.dump(d + 1);
    indent(d); std::cout << ")\n";
}
void ExprStmt::dump(int d) const {
    indent(d); std::cout << "(exprstmt\n";
    if (expr) expr->dump(d + 1);
    els.dump(d + 1);
    indent(d); std::cout << ")\n";
}
void CommentStmt::dump(int d) const { indent(d); std::cout << "(comment `" << text << "`)\n"; }
void VarDecl::dump(int d) const {
    indent(d); std::cout << "(var " << type.to_str() << " " << name << "\n";
    if (init) init->dump(d + 1);
    indent(d); std::cout << ")\n";
}
void ScopedDecl::dump(int d) const {
    indent(d); std::cout << "(scoped " << type.to_str() << " " << name << "\n";
    if (init) init->dump(d + 1);
    indent(d); std::cout << ")\n";
}
void RefDecl::dump(int d) const {
    indent(d); std::cout << "(ref " << type.to_str() << " " << name << "\n";
    if (init) init->dump(d + 1);
    indent(d); std::cout << ")\n";
}
void CallErrStmt::dump(int d) const {
    indent(d); std::cout << (warning ? "(call @WARNING " : "(call @ERROR ") << type.to_str() << "\n";
    for (auto& a : args) a->dump(d + 1);
    indent(d); std::cout << ")\n";
}
void DeleteStmt::dump(int d) const {
    indent(d); std::cout << "(delete\n";
    if (operand) operand->dump(d + 1);
    indent(d); std::cout << ")\n";
}
void BreakStmt::dump(int d) const { indent(d); std::cout << "(break)\n"; }
void FenceStmt::dump(int d) const { indent(d); std::cout << "(fence " << order << ")\n"; }
void ThreadStmt::dump(int d) const {
    indent(d); std::cout << "(thread " << name << "\n";
    if (call) call->dump(d + 1);
    indent(d); std::cout << ")\n";
}
void JoinStmt::dump(int d) const { indent(d); std::cout << "(join " << name << ")\n"; }
void AtomicStmt::dump(int d) const {
    indent(d); std::cout << "(atomic " << op << "\n";
    if (target) target->dump(d + 1);
    if (value) value->dump(d + 1);
    indent(d); std::cout << ")\n";
}
void ContinueStmt::dump(int d) const { indent(d); std::cout << "(continue)\n"; }
void BlockStmt::dump(int d) const {
    indent(d); std::cout << "(block\n";
    for (auto& s : body) s->dump(d + 1);
    indent(d); std::cout << ")\n";
}

void ComptimeBlockStmt::dump(int d) const {
    indent(d); std::cout << "(comptime-block)\n";
    for (auto& s : body) s->dump(d + 1);
}
void IfStmt::dump(int d) const {
    indent(d); std::cout << "(if\n";
    if (cond) cond->dump(d + 1);
    indent(d); std::cout << "(then\n";
    for (auto& s : then_body) s->dump(d + 1);
    indent(d); std::cout << ")\n";
    if (!else_body.empty()) {
        indent(d); std::cout << "(else\n";
        for (auto& s : else_body) s->dump(d + 1);
        indent(d); std::cout << ")\n";
    }
    indent(d); std::cout << ")\n";
}
void ForEachStmt::dump(int d) const {
    indent(d); std::cout << "(foreach " << name << "\n";
    if (iterable) iterable->dump(d + 1);
    for (auto& s : body) s->dump(d + 1);
    indent(d); std::cout << ")\n";
}
void WhileStmt::dump(int d) const {
    indent(d); std::cout << "(while\n";
    if (cond) cond->dump(d + 1);
    for (auto& s : body) s->dump(d + 1);
    indent(d); std::cout << ")\n";
}
void ForStmt::dump(int d) const {
    indent(d); std::cout << "(for\n";
    if (init) init->dump(d + 1);
    if (cond) cond->dump(d + 1);
    indent(d); std::cout << "(inc ";
    switch (inc_op) {
        case IncOp::Inc: std::cout << "++"; break;
        case IncOp::Dec: std::cout << "--"; break;
        case IncOp::Double: std::cout << "**"; break;
        default: std::cout << "op" << inc_n; break;
    }
    std::cout << ")\n";
    for (auto& s : body) s->dump(d + 1);
    indent(d); std::cout << ")\n";
}
void FieldDecl::dump(int d) const {
    indent(d); std::cout << "(field";
    if (is_static) std::cout << " static";
    switch (access) {
        case Access::Public: std::cout << " Public"; break;
        case Access::Private: std::cout << " Private"; break;
        case Access::Protected: std::cout << " Protected"; break;
        case Access::None: break;
    }
    std::cout << " " << type.to_str() << " " << name;
    if (init) { std::cout << " =\n"; init->dump(d + 1); }
    else std::cout << ")\n";
}
static void dump_param(const ParamNode& p, int d) {
    indent(d);
    switch (p.kind) {
        case ParamKind::Self: std::cout << "(param self " << p.name << ")\n"; return;
        case ParamKind::Pointer: std::cout << "(param " << p.type.to_str() << "* " << p.name << ")\n"; return;
        case ParamKind::Grouped: {
            std::cout << "(param " << p.type.to_str() << (p.simd ? "@" : "") << "(";
            for (size_t i = 0; i < p.group.size(); ++i) { if (i) std::cout << ","; std::cout << p.group[i]; }
            std::cout << "))\n";
            return;
        }
        case ParamKind::Simple: std::cout << "(param " << p.type.to_str() << " " << p.name << ")\n"; return;
    }
}
void FuncDecl::dump(int d) const {
    indent(d); std::cout << "(func";
    switch (access) {
        case Access::Public: std::cout << " Public"; break;
        case Access::Private: std::cout << " Private"; break;
        case Access::Protected: std::cout << " Protected"; break;
        case Access::None: break;
    }
    for (auto& dec : decorators) std::cout << " @" << dec;
    if (is_static) std::cout << " static";
    if (risk_try) std::cout << " @Risk Try";
    if (risk_except) std::cout << " @Risk Except";
    if (is_constructor) std::cout << " InMySelf";
    std::cout << " " << name << " -> " << ret.to_str() << "\n";
    for (auto& p : params) dump_param(p, d + 1);
    for (auto& s : body) s->dump(d + 1);
    indent(d); std::cout << ")\n";
}
void ClassDecl::dump(int d) const {
    indent(d); std::cout << "(class " << (kind.empty() ? "" : kind + " ") << name;
    if (!inherits.empty()) { std::cout << " inherits: "; for (size_t i = 0; i < inherits.size(); ++i) { if (i) std::cout << ", "; std::cout << inherits[i]; } }
    if (!output.names.empty()) std::cout << " -> " << output.to_str();
    std::cout << "\n";
    for (auto& p : params) dump_param(p, d + 1);
    for (auto& f : fields) f->dump(d + 1);
    for (auto& f : funcs) f->dump(d + 1);
    indent(d); std::cout << ")\n";
}
void ErrorClassDecl::dump(int d) const {
    indent(d); std::cout << "(ERROR class " << name;
    if (!inherits.empty()) { std::cout << " inherits: "; for (size_t i = 0; i < inherits.size(); ++i) { if (i) std::cout << ", "; std::cout << inherits[i]; } }
    if (!output.names.empty()) std::cout << " -> " << output.to_str();
    std::cout << "\n";
    for (auto& p : params) dump_param(p, d + 1);
    for (auto& f : fields) f->dump(d + 1);
    for (auto& f : funcs) f->dump(d + 1);
    indent(d); std::cout << ")\n";
}
void DataDecl::dump(int d) const {
    indent(d); std::cout << "(data " << (kind.empty() ? "" : kind + " ") << name << " ";
    std::cout << field_type.to_str() << (simd ? "@" : "") << "(";
    for (size_t i = 0; i < fields.size(); ++i) { if (i) std::cout << ","; std::cout << fields[i]; }
    std::cout << ")";
    if (bit_width_idk) std::cout << " $b'IDK";
    else if (bit_width) std::cout << " $b'" << bit_width;
    if (!output.names.empty()) std::cout << " -> " << output.to_str();
    std::cout << ")\n";
}
void ImportDecl::dump(int d) const {
    indent(d);
    if (is_from) {
        std::cout << "(from ";
        for (size_t i = 0; i < path.size(); ++i) { if (i) std::cout << "::"; std::cout << path[i]; }
        std::cout << " import ";
        for (size_t i = 0; i < from_names.size(); ++i) {
            if (i) std::cout << ", ";
            std::cout << from_names[i];
            if (i < from_aliases.size() && from_aliases[i] != from_names[i])
                std::cout << " as " << from_aliases[i];
        }
        std::cout << ")\n";
        return;
    }
    std::cout << "(import ";
    for (size_t i = 0; i < path.size(); ++i) { if (i) std::cout << "::"; std::cout << path[i]; }
    if (!extension.empty()) std::cout << " <" << extension << ">";
    std::cout << ")\n";
}
void UsingDecl::dump(int d) const {
    indent(d);
    std::cout << "(using @" << ns << "\n";
}

void IncludeDecl::dump(int d) const {
    indent(d); std::cout << "(include " << (system ? "<" : "\"") << path << (system ? ">" : "\"") << "\n";
}

void Program::dump() const {
    for (auto& im : imports) im.dump(0);
    for (auto& us : usings) us.dump(0);
    for (auto& c : classes) c->dump(0);
    for (auto& e : error_classes) e->dump(0);
    for (auto& d : datas) d->dump(0);
    for (auto& f : free_funcs) f->dump(0);
}
} // namespace Ijr
