#include "parser.hpp"
#include <stdexcept>
#include <cstdlib>

using namespace Ijr;

Parser::Parser(std::vector<Token> t) : tokens(std::move(t)) {}

void Parser::push_scope() { scopes_.push_back({}); }
void Parser::pop_scope()  { if (!scopes_.empty()) scopes_.pop_back(); }
bool Parser::is_declared(const std::string& name) const {
    for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it)
        for (auto& n : *it) if (n == name) return true;
    return false;
}
void Parser::declare(const std::string& name) {
    if (!name.empty() && !scopes_.empty()) scopes_.back().push_back(name);
}

Token const& Parser::peek(int ahead) const {
    size_t i = pos + ahead;
    return (i >= tokens.size()) ? tokens.back() : tokens[i];
}
Token const& Parser::advance() {
    if (pos >= tokens.size()) return tokens.back();
    return tokens[pos++];
}
bool Parser::check(TokenKind k) const { return peek().kind == k; }
bool Parser::check(TokenKind k, int ahead) const { return peek(ahead).kind == k; }
bool Parser::match(TokenKind k) { if (check(k)) { advance(); return true; } return false; }
Token const& Parser::expect(TokenKind k, const char* what) {
    if (!check(k))
        throw std::runtime_error(std::string("expected ") + what + " at line " + std::to_string(peek().line));
    return advance();
}
Token const& Parser::expect_ident(const char* what) {
    if (!check(TokenKind::IDENT))
        throw std::runtime_error(std::string("expected ") + what + " at line " + std::to_string(peek().line));
    return advance();
}
void Parser::skip_newlines() { while (match(TokenKind::NEWLINE)) {} }

// ---------------- types / params ----------------

TypeNode Parser::parse_type_ref(bool allow_union) {
    // $volatile T - volatile memory (MMIO registers, driver state, DMA rings).
    if (check(TokenKind::DOLLAR) && check(TokenKind::IDENT, 1) && peek(1).text == "volatile") {
        advance(); advance();
        TypeNode t = parse_type_ref(allow_union);
        t.is_volatile = true;
        return t;
    }
    // func(int, float) -> int - the type of a function value.
    if (match(TokenKind::FUNC_KW)) {
        TypeNode t;
        t.names.push_back("func");
        auto ret = std::make_unique<TypeNode>();
        ret->names.push_back("void");
        t.generics.push_back(std::move(ret));
        expect(TokenKind::LPAREN, "(");
        if (!check(TokenKind::RPAREN)) {
            do { t.generics.push_back(std::make_unique<TypeNode>(parse_type_ref())); }
            while (match(TokenKind::COMMA));
        }
        expect(TokenKind::RPAREN, ")");
        if (match(TokenKind::ARROW))
            t.generics[0] = std::make_unique<TypeNode>(parse_type_ref());
        return t;
    }
    TypeNode t;
    // C-style words before the base type, in any order: const unsigned
    // char*, long long, signed short. Only the leading words are qualifiers -
    // the LAST word of the run stays as the base type (so `long long x`
    // keeps one `long` as the base, not both).
    {
        auto isCWord = [&](int ahead) {
            if (!check(TokenKind::IDENT, ahead)) return false;
            const std::string& w = peek(ahead).text;
            return w == "const" || w == "unsigned" || w == "signed" ||
                   w == "short" || w == "long" || w == "char" || w == "int" ||
                   w == "float" || w == "double" || w == "void" || w == "bool";
        };
        int run = 0;
        while (isCWord(run)) run++;
        for (int k = 1; k < run; ++k) t.quals.push_back(advance().text);
    }
    // Compile-time value argument in a generic list: Fixed[3], Flag[true].
    if (check(TokenKind::INT_LIT) || check(TokenKind::TRUE_KW) || check(TokenKind::FALSE_KW)) {
        t.names.push_back(advance().text);
        return t;
    }
    // `SIMD` (uppercase form) is a plain identifier, `simd` a keyword: both
    // introduce a SIMD type: SIMD::int, SIMD::IDK, ...
    if (check(TokenKind::SIMD_KW) || (check(TokenKind::IDENT) && peek(0).text == "SIMD")) {
        advance();
        // SIMD type: SIMD::int, SIMD::IDK, etc.
        t.names.push_back("SIMD");
        if (prog) prog->uses_simd = true;
        if (match(TokenKind::COLON_COLON)) {
            if (check(TokenKind::IDENT)) {
                t.generics.push_back(std::make_unique<TypeNode>(parse_type_ref()));
                // SIMD::IDK -> element type is dynamic (ijr::Dyn).
                if (!t.generics.empty() && !t.generics[0]->names.empty() &&
                    t.generics[0]->names[0] == "IDK" && prog)
                    prog->uses_dyn = true;
            }
        }
        while (match(TokenKind::STAR) || check(TokenKind::POW_STAR)) {
            if (check(TokenKind::POW_STAR)) { advance(); t.ptr_depth += 2; } else t.ptr_depth++;
        }
        t.pointer = t.ptr_depth > 0;
        return t;
    }
    if (match(TokenKind::ARRAY_KW)) {
        // array[T] -> a growable array (maps to std::vector<T> in codegen).
        t.names.push_back("array");
        if (match(TokenKind::LBRACKET)) {
            do { t.generics.push_back(std::make_unique<TypeNode>(parse_type_ref(allow_union))); }
            while (match(TokenKind::COMMA));
            expect(TokenKind::RBRACKET, "]");
        }
        while (match(TokenKind::STAR) || check(TokenKind::POW_STAR)) {
            if (check(TokenKind::POW_STAR)) { advance(); t.ptr_depth += 2; } else t.ptr_depth++;
        }
        t.pointer = t.ptr_depth > 0;
        return t;
    }
    if (check(TokenKind::IDENT)) {
        t.names.push_back(advance().text);
        if (t.names[0] == "Dyn" && prog) prog->uses_dyn = true;
        if (t.names[0] == "Any" && prog) prog->uses_any = true;
        if (t.names[0] == "IjrBig" && prog) prog->uses_big = true;
        while (match(TokenKind::COLON_COLON)) t.names.push_back(expect_ident("module component").text);
        if (match(TokenKind::LBRACKET)) {
            do { t.generics.push_back(std::make_unique<TypeNode>(parse_type_ref(allow_union))); }
            while (match(TokenKind::COMMA));
            expect(TokenKind::RBRACKET, "]");
        }
        if (allow_union && match(TokenKind::PIPE)) {
            t.type_union = true;
            if (prog) prog->uses_dyn = true;   // type unions use Dyn runtime
            while (check(TokenKind::IDENT)) { parse_type_ref(allow_union); if (!match(TokenKind::PIPE)) break; }
        }
    }
    while (match(TokenKind::STAR) || check(TokenKind::POW_STAR)) {
        if (check(TokenKind::POW_STAR)) { advance(); t.ptr_depth += 2; } else t.ptr_depth++;
    }
    t.pointer = t.ptr_depth > 0;
    return t;
}

ParamNode Parser::parse_param() {
    ParamNode p = parse_param_base();
    p.is_variadic = match(TokenKind::ELLIPSIS);   // trailing ... (variadic)
    return p;
}

// Generic constraints: `where T: Base, U: Other`, shared by funcs and classes.
void Parser::parse_constraints(std::vector<Ijr::TypeConstraint>& out) {
    if (!(check(TokenKind::IDENT) && peek().text == "where")) return;
    advance();
    do {
        TypeConstraint tc;
        tc.param = expect_ident("constraint parameter").text;
        expect(TokenKind::COLON, ":");
        tc.type = parse_type_ref();
        out.push_back(std::move(tc));
    } while (match(TokenKind::COMMA));
}

// Deep copy of a type (it holds unique_ptr generics, so it is not copyable).
static TypeNode cloneType(const TypeNode& t) {
    TypeNode c;
    c.names = t.names;
    c.quals = t.quals;
    c.pointer = t.pointer;
    c.ptr_depth = t.ptr_depth;
    c.is_volatile = t.is_volatile;
    c.type_union = t.type_union;
    for (auto& g : t.generics) c.generics.push_back(std::make_unique<TypeNode>(cloneType(*g)));
    return c;
}

ParamNode Parser::parse_param_base() {
    ParamNode p;
    if (match(TokenKind::DOLLAR_CONST)) p.is_const = true; // $const param
    if (match(TokenKind::REF_KW)) p.is_ref = true;         // ref param -> T&
    if (match(TokenKind::OUT_KW)) p.is_ref = true;         // out param -> T&
    if (check(TokenKind::IDENT) && check(TokenKind::COLON, 1)) {
        p.name = advance().text;
        expect(TokenKind::COLON, ":");
        if (match(TokenKind::SELF_KW)) { p.kind = ParamKind::Self; return p; }
        p.type = parse_type_ref(true);   // allow type unions (int|str)
        p.kind = (p.type.pointer) ? ParamKind::Pointer : ParamKind::Simple;
        if (match(TokenKind::EQ)) p.default_value = parse_expr(); // default arg
        return p;
    }
    if (check(TokenKind::IDENT)) {
        if (check(TokenKind::AT, 1) || check(TokenKind::LPAREN, 1) ||
            check(TokenKind::COLON_COLON, 1)) {   // Type@(group) / Type(x) / Mod::Type(x)
            p.type = parse_type_ref(true);
            p.simd = match(TokenKind::AT);
            expect(TokenKind::LPAREN, "(");
            while (!check(TokenKind::RPAREN) && !check(TokenKind::EOF_TOK)) {
                p.group.push_back(expect_ident("field name").text);
                if (match(TokenKind::EQ)) p.default_value = parse_expr(); // grouped default
                if (!match(TokenKind::COMMA)) break;
            }
            expect(TokenKind::RPAREN, ")");
            p.kind = ParamKind::Grouped;
            return p;
        }
    }
    // General type-first form: int|str(v), Foo[int](x), ...
    {
        size_t save = pos;
        size_t save_decl = pos;
        TypeNode ty = parse_type_ref(true);
        if (!ty.names.empty() && match(TokenKind::LPAREN)) {
            p.type = std::move(ty);
            p.name = expect_ident("param name").text;
            expect(TokenKind::RPAREN, ")");
            p.kind = (p.type.pointer) ? ParamKind::Pointer : ParamKind::Simple;
            if (match(TokenKind::EQ)) p.default_value = parse_expr();
            return p;
        }
        // Type name (no parens): func f(int x), func f(array[int] xs)
        if (!ty.names.empty() && check(TokenKind::IDENT)) {
            p.type = std::move(ty);
            p.name = advance().text;
            p.kind = (p.type.pointer) ? ParamKind::Pointer : ParamKind::Simple;
            if (match(TokenKind::EQ)) p.default_value = parse_expr();
            return p;
        }
        pos = save_decl;
    }
    throw std::runtime_error("bad parameter at line " + std::to_string(peek().line));
}

// ---------------- top level ----------------

std::unique_ptr<Program> Parser::parse_program() {
    prog = std::make_unique<Program>();
    while (!check(TokenKind::EOF_TOK)) {
        skip_newlines();
        if (check(TokenKind::EOF_TOK)) break;
        if (check(TokenKind::IMPORT_KW) || check(TokenKind::FROM_KW)) parse_import();
        else if (match(TokenKind::USING_KW)) parse_using();
        else if (match(TokenKind::INCLUDE_KW)) prog->includes.push_back(std::move(parse_include()));
        else parse_top_decl();
    }
    for (auto& cn : call_nodes_) {
        if (cn.second->discarded) continue;
        std::string name;
        if (auto* id = dynamic_cast<IdentExpr*>(cn.second->callee.get())) name = id->name;
        else if (auto* m = dynamic_cast<MemberExpr*>(cn.second->callee.get())) name = m->member;
        if (!name.empty()) cn.first->calls.insert(name);
    }
    return std::move(prog);
}

void Parser::parse_import() {
    ImportDecl im;
    if (match(TokenKind::FROM_KW)) {
        // from <root>::<module> import name [as alias], ...
        im.is_from = true;
        im.path.push_back(expect_ident("module").text);
        while (match(TokenKind::COLON_COLON) || match(TokenKind::DOT))
            im.path.push_back(expect_ident("module component").text);
        expect(TokenKind::IMPORT_KW, "import");
        do {
            std::string nm = expect_ident("imported name").text;
            std::string al = nm;
            if (match(TokenKind::AS_KW)) al = expect_ident("alias").text;
            im.from_names.push_back(nm);
            im.from_aliases.push_back(al);
        } while (match(TokenKind::COMMA));
        while (!check(TokenKind::NEWLINE) && !check(TokenKind::EOF_TOK)) advance();
        prog->imports.push_back(std::move(im));
        return;
    }
    expect(TokenKind::IMPORT_KW, "import");
    im.path.push_back(expect_ident("module").text);
    while (match(TokenKind::COLON_COLON) || match(TokenKind::DOT))
        im.path.push_back(expect_ident("module component").text);
    if (match(TokenKind::LT)) {
        im.extension = expect_ident("extension").text;
        expect(TokenKind::GT, ">");
    }
    while (!check(TokenKind::NEWLINE) && !check(TokenKind::EOF_TOK)) advance();
    prog->imports.push_back(std::move(im));
}
void Parser::parse_using() {
    UsingDecl us;
    expect(TokenKind::AT, "@");
    us.ns = advance().text;
    while (!check(TokenKind::NEWLINE) && !check(TokenKind::EOF_TOK)) advance();
    prog->usings.push_back(std::move(us));
}

void Parser::parse_top_decl() {
    std::vector<std::string> decors;
    bool risk_try = false, risk_except = false;
    while (true) {
        if (match(TokenKind::AT)) {
            if (check(TokenKind::RISK_KW)) {
                advance();
                skip_newlines();
                if (match(TokenKind::TRY_KW)) risk_try = true;
                else if (match(TokenKind::EXCEPT_KW)) risk_except = true;
                else throw std::runtime_error("expected Try or Except after Risk at line " + std::to_string(peek().line));
            } else {
                decors.push_back(advance().text);
            }
        } else if (match(TokenKind::RISK_KW)) {
            skip_newlines();
            if (match(TokenKind::TRY_KW)) risk_try = true;
            else if (match(TokenKind::EXCEPT_KW)) risk_except = true;
            else throw std::runtime_error("expected Try or Except after Risk at line " + std::to_string(peek().line));
        } else if (match(TokenKind::DOLLAR_DOLLAR)) {
            // $$ : mark this declaration as $-decorated.
            decors.push_back("$");
        } else if (match(TokenKind::DOLLAR_BALLOC)) {
            // $balloc : eager/static allocation at program start.
            decors.push_back("balloc");
        } else if (match(TokenKind::DOLLAR_ALLOC)) {
            // $alloc : lazy allocation on first use, optional (end="del").
            if (check(TokenKind::LPAREN)) {
                advance(); // (
                std::string arg;
                if (check(TokenKind::IDENT)) arg = advance().text;
                if (match(TokenKind::EQ)) arg += "=" + expect(TokenKind::STRING_LIT, "string").text;
                expect(TokenKind::RPAREN, ")");
                decors.push_back(arg.empty() ? "alloc" : "alloc(" + arg + ")");
            } else {
                decors.push_back("alloc");
            }
        } else if (match(TokenKind::DOLLAR_MOVE)) {
            // $move : class is movable (C++ move semantics).
            decors.push_back("move");
        } else if (check(TokenKind::DOLLAR) && check(TokenKind::IDENT, 1) &&
                   peek(1).text == "SIMD") {
            // $SIMD : declaration is SIMD-oriented (vectorized codegen hints).
            advance(); advance();
            if (prog) prog->uses_simd = true;
            decors.push_back("simd");
        } else if (check(TokenKind::DOLLAR) && check(TokenKind::IDENT, 1) &&
                   peek(1).text == "QML") {
            // $QML : expose this function to QML (Qt Quick projects).
            advance(); advance();
            decors.push_back("qml");
        } else if (check(TokenKind::DOLLAR) && check(TokenKind::IDENT, 1) &&
                   peek(1).text == "kernel") {
            // $kernel : mark a function as a GPU kernel. It stays a normal
            // Ijr function for the CPU/SIMD backends; the GPU backend can
            // lower it to ISA (see sdk/).
            advance(); advance();
            decors.push_back("kernel");
        } else if (check(TokenKind::DOLLAR) && check(TokenKind::IDENT, 1) &&
                   peek(1).text == "naked") {
            // $naked: no prologue/epilogue (entry stubs, hand-written bodies).
            advance(); advance();
            decors.push_back("naked");
        } else if (check(TokenKind::DOLLAR) && check(TokenKind::IDENT, 1) &&
                   peek(1).text == "cc") {
            // $cc(sysv|ms|fast|std|cdecl): calling convention.
            advance(); advance();
            expect(TokenKind::LPAREN, "(");
            std::string cc = expect_ident("calling convention").text;
            expect(TokenKind::RPAREN, ")");
            decors.push_back("cc(" + cc + ")");
        } else if (check(TokenKind::DOLLAR) && check(TokenKind::IDENT, 1) &&
                   peek(1).text == "export") {
            // $export func f(): C linkage, default visibility (ABI surface).
            advance(); advance();
            decors.push_back("export");
        } else if (check(TokenKind::DOLLAR) && check(TokenKind::IDENT, 1) &&
                   peek(1).text == "section") {
            // $section("name") func f(): place the symbol in a linker section.
            advance(); advance();
            expect(TokenKind::LPAREN, "(");
            std::string sec = expect(TokenKind::STRING_LIT, "section name").text;
            expect(TokenKind::RPAREN, ")");
            decors.push_back("section(" + sec + ")");
        } else if (check(TokenKind::DOLLAR) && check(TokenKind::IDENT, 1) &&
                   peek(1).text == "packed") {
            // $packed class C(): no padding between members.
            advance(); advance();
            decors.push_back("packed");
        } else if (check(TokenKind::DOLLAR) && check(TokenKind::IDENT, 1) &&
                   peek(1).text == "align") {
            // $align(N) class C(): align the whole object to N bytes.
            advance(); advance();
            expect(TokenKind::LPAREN, "(");
            std::string n = expect(TokenKind::INT_LIT, "alignment").text;
            expect(TokenKind::RPAREN, ")");
            decors.push_back("align(" + n + ")");
        } else break;
        skip_newlines();
    }

    if (check(TokenKind::ERROR_KW)) {
        prog->error_classes.push_back(parse_error_class());
    } else if (check(TokenKind::DATA_KW) || check(TokenKind::FLOAT_KW) ||
               check(TokenKind::INT_KW) || check(TokenKind::BOOL_KW)) {
        prog->datas.push_back(parse_data());
    } else if (check(TokenKind::FUNC_KW)) {
        prog->free_funcs.push_back(parse_func(Access::None, std::move(decors), risk_try, risk_except));
    } else {
        // access modifier may precede class or func
        size_t ahead = 0;
        if (check(TokenKind::PUBLIC_KW, 0) || check(TokenKind::PRIVATE_KW, 0) ||
            check(TokenKind::PROTECTED_KW, 0) || check(TokenKind::CUSTOM_KW, 0)) ahead = 1;
        // Generic prefix: temp@type[T] (type params) or temp@int[N] /
        // temp@bool[B] / temp@value[V] (compile-time value params).
        std::vector<TemplateParam> tparams;
        if (check(TokenKind::IDENT, 0) && peek(0).text == "temp" &&
            check(TokenKind::AT, 1) && check(TokenKind::IDENT, 2) &&
            (peek(2).text == "type" || peek(2).text == "int" ||
             peek(2).text == "bool" || peek(2).text == "value")) {
            std::string kind = peek(2).text;
            advance(); advance(); advance(); // temp @ kind
            expect(TokenKind::LBRACKET, "[");
            while (!check(TokenKind::RBRACKET) && !check(TokenKind::EOF_TOK)) {
                TemplateParam tp;
                tp.kind = kind;
                tp.name = expect_ident("generic param").text;
                tparams.push_back(std::move(tp));
                if (!match(TokenKind::COMMA)) break;
            }
            expect(TokenKind::RBRACKET, "]");
        }
        if (check(TokenKind::CLASS_KW, ahead)) {
            prog->classes.push_back(parse_class(std::move(decors), std::move(tparams)));
        } else if (check(TokenKind::FUNC_KW, ahead)) {
            Access acc = Access::None;
            if (match(TokenKind::PUBLIC_KW)) acc = Access::Public;
            else if (match(TokenKind::PRIVATE_KW)) acc = Access::Private;
            else if (match(TokenKind::PROTECTED_KW)) acc = Access::Protected;
            auto fn = parse_func(acc, std::move(decors), risk_try, risk_except);
            fn->template_params = std::move(tparams); // temp@... func -> template
            prog->free_funcs.push_back(std::move(fn));
        } else {
            throw std::runtime_error("unexpected '" + peek().text + "' at line " + std::to_string(peek().line));
        }
    }
}

// ---------------- class / error class / data ----------------

std::unique_ptr<ClassDecl> Parser::parse_class(std::vector<std::string> decors,
                                                std::vector<TemplateParam> template_params) {
    auto cls = std::make_unique<ClassDecl>();
    cls->decorators = std::move(decors);
    for (auto& d : cls->decorators) {
        if (d == "packed") cls->packed = true;
        else if (d.rfind("align(", 0) == 0) cls->align = std::stoi(d.substr(6));
    }
    cls->template_params = std::move(template_params);
    if (match(TokenKind::PUBLIC_KW)) cls->kind = "Public";
    else if (match(TokenKind::PRIVATE_KW)) cls->kind = "Private";
    else if (match(TokenKind::CUSTOM_KW)) cls->kind = "Custom";
    expect(TokenKind::CLASS_KW, "class");
    cls->name = expect_ident("class name").text;
    if (match(TokenKind::LPAREN)) {
        while (!check(TokenKind::RPAREN) && !check(TokenKind::EOF_TOK)) {
            if (check(TokenKind::INHERITS_KW)) {
                advance();
                expect(TokenKind::COLON, ":");
                cls->inherits.push_back(expect_ident("inherited type").text);
                while (match(TokenKind::COMMA))
                    cls->inherits.push_back(expect_ident("inherited type").text);
            } else {
                cls->params.push_back(parse_param());
            }
            if (!match(TokenKind::COMMA)) break;
        }
        expect(TokenKind::RPAREN, ")");
    }
    if (match(TokenKind::ARROW)) cls->output = parse_type_ref();
    parse_constraints(cls->constraints);   // where T: Base, U: Other
    expect(TokenKind::COLON, ":");
    skip_newlines();
    // A class scope so members are known inside methods: without it a body
    // statement like `_value = 0` looked like a new local declaration and
    // silently shadowed the field.
    push_scope();
    for (auto& prm : cls->params) {
        if (prm.kind == ParamKind::Grouped) { for (auto& g : prm.group) declare(g); }
        else if (!prm.name.empty()) declare(prm.name);
    }
    parse_class_body(*cls);
    pop_scope();
    return cls;
}

void Parser::parse_class_body(ClassDecl& cls) {
    expect(TokenKind::INDENT, "INDENT");
    skip_newlines();
    while (!check(TokenKind::DEDENT) && !check(TokenKind::EOF_TOK)) {
        Access acc = Access::None;
        if (match(TokenKind::PUBLIC_KW)) acc = Access::Public;
        else if (match(TokenKind::PRIVATE_KW)) acc = Access::Private;
        else if (match(TokenKind::PROTECTED_KW)) acc = Access::Protected;
        bool is_static = match(TokenKind::STATIC_KW);
        if (check(TokenKind::FUNC_KW) && !check(TokenKind::LPAREN, 1)) {
            auto fn = parse_func(acc, {}, false, false);
            fn->is_static = is_static;
            cls.funcs.push_back(std::move(fn));
        } else if (check(TokenKind::CLASS_KW)) {
            cls.funcs.push_back(parse_func(acc, {}, false, false)); // nested class placeholder
        } else if (match(TokenKind::PROPERTY_KW)) {
            cls.props.push_back(parse_property(cls));
            declare(cls.props.back()->name);
        } else {
            auto fd = parse_field(acc);
            fd->is_static = is_static;
            declare(fd->name);
            cls.fields.push_back(std::move(fd));
        }
        skip_newlines();
    }
    expect(TokenKind::DEDENT, "DEDENT");
}

std::unique_ptr<ErrorClassDecl> Parser::parse_error_class() {
    expect(TokenKind::ERROR_KW, "ERROR");
    expect(TokenKind::CLASS_KW, "class");
    auto cls = std::make_unique<ErrorClassDecl>();
    cls->name = expect_ident("class name").text;
    if (match(TokenKind::LPAREN)) {
        while (!check(TokenKind::RPAREN) && !check(TokenKind::EOF_TOK)) {
            if (check(TokenKind::INHERITS_KW)) {
                advance();
                expect(TokenKind::COLON, ":");
                cls->inherits.push_back(expect_ident("inherited type").text);
                while (match(TokenKind::COMMA))
                    cls->inherits.push_back(expect_ident("inherited type").text);
            } else {
                cls->params.push_back(parse_param());
            }
            if (!match(TokenKind::COMMA)) break;
        }
        expect(TokenKind::RPAREN, ")");
    }
    if (match(TokenKind::ARROW)) cls->output = parse_type_ref();
    expect(TokenKind::COLON, ":");
    skip_newlines();
    parse_error_body(*cls);
    return cls;
}

void Parser::parse_error_body(ErrorClassDecl& cls) {
    expect(TokenKind::INDENT, "INDENT");
    skip_newlines();
    while (!check(TokenKind::DEDENT) && !check(TokenKind::EOF_TOK)) {
        Access acc = Access::None;
        if (match(TokenKind::PUBLIC_KW)) acc = Access::Public;
        else if (match(TokenKind::PRIVATE_KW)) acc = Access::Private;
        else if (match(TokenKind::PROTECTED_KW)) acc = Access::Protected;
        bool is_static = match(TokenKind::STATIC_KW);
        if (check(TokenKind::FUNC_KW) && !check(TokenKind::LPAREN, 1)) {
            auto fn = parse_func(acc, {}, false, false);
            fn->is_static = is_static;
            cls.funcs.push_back(std::move(fn));
        } else {
            auto fd = parse_field(acc);
            fd->is_static = is_static;
            cls.fields.push_back(std::move(fd));
        }
        skip_newlines();
    }
    expect(TokenKind::DEDENT, "DEDENT");
}

std::unique_ptr<FieldDecl> Parser::parse_field(Access acc) {
    auto f = std::make_unique<FieldDecl>();
    f->access = acc;
    // $align(N): explicit member alignment (SIMD vectors, DMA descriptors,
    // hardware register blocks).
    if (check(TokenKind::DOLLAR) && check(TokenKind::IDENT, 1) && peek(1).text == "align") {
        advance(); advance();
        expect(TokenKind::LPAREN, "(");
        f->align = std::stoi(expect(TokenKind::INT_LIT, "alignment").text);
        expect(TokenKind::RPAREN, ")");
    }
    // $bits(N): bitfield of N bits (hardware registers, packed flags).
    if (check(TokenKind::DOLLAR) && check(TokenKind::IDENT, 1) && peek(1).text == "bits") {
        advance(); advance();
        expect(TokenKind::LPAREN, "(");
        f->bits = std::stoi(expect(TokenKind::INT_LIT, "bit width").text);
        expect(TokenKind::RPAREN, ")");
    }
    // $section("name"): place this member in a linker section.
    if (check(TokenKind::DOLLAR) && check(TokenKind::IDENT, 1) && peek(1).text == "section") {
        advance(); advance();
        expect(TokenKind::LPAREN, "(");
        f->section = expect(TokenKind::STRING_LIT, "section name").text;
        expect(TokenKind::RPAREN, ")");
    }
    if (match(TokenKind::SIGNAL_KW)) {          // signal name: Type
        f->is_signal = true;
        f->name = expect_ident("signal name").text;
        if (match(TokenKind::COLON)) f->type = parse_type_ref(true);
        return f;
    }
    f->type = parse_type_ref(true);
    f->name = expect_ident("field name").text;
    if (match(TokenKind::EQ)) f->init = parse_expr();
    return f;
}

std::unique_ptr<PropertyDecl> Parser::parse_property(ClassDecl& cls) {
    auto pr = std::make_unique<PropertyDecl>();
    pr->name = expect_ident("property name").text;
    expect(TokenKind::COLON, ":");
    pr->type = parse_type_ref(true);
    if (!(check(TokenKind::IDENT) && peek().text == "get"))
        throw std::runtime_error("property needs a getter at line " + std::to_string(peek().line));
    advance(); // get
    expect(TokenKind::COLON, ":");
    push_scope();
    // Make class fields visible in getter/setter
    for (auto& f : cls.fields) declare(f->name);
    pr->get_body.push_back(parse_statement());
    if (!(check(TokenKind::IDENT) && peek().text == "set"))
        throw std::runtime_error("property needs a setter at line " + std::to_string(peek().line));
    advance(); // set
    expect(TokenKind::LPAREN, "(");
    pr->set_param = expect_ident("setter parameter").text;
    declare(pr->set_param);
    expect(TokenKind::RPAREN, ")");
    expect(TokenKind::COLON, ":");
    pr->set_body.push_back(parse_statement());
    pop_scope();
    return pr;
}

std::unique_ptr<IncludeDecl> Parser::parse_include() {
    auto inc = std::make_unique<IncludeDecl>();
    if (match(TokenKind::LT)) {           // include <foo.h>
        inc->system = true;
        std::string p;
        while (!check(TokenKind::GT) && !check(TokenKind::NEWLINE) && !check(TokenKind::EOF_TOK)) {
            p += advance().text;
        }
        expect(TokenKind::GT, ">");
        inc->path = p;
    } else if (check(TokenKind::STRING_LIT)) {
        inc->system = false;
        inc->path = advance().text;
    } else {
        throw std::runtime_error("expected <header> or \"header\" after include at line " + std::to_string(peek().line));
    }
    return inc;
}

std::unique_ptr<DataDecl> Parser::parse_data() {
    auto d = std::make_unique<DataDecl>();
    if (match(TokenKind::FLOAT_KW)) d->kind = "FLOAT";
    else if (match(TokenKind::INT_KW)) d->kind = "INT";
    else if (match(TokenKind::BOOL_KW)) d->kind = "BOOL";
    expect(TokenKind::DATA_KW, "data");
    d->name = expect_ident("data name").text;
    if (match(TokenKind::LPAREN)) {
        d->field_type = parse_type_ref();
        d->simd = match(TokenKind::AT);
        expect(TokenKind::LPAREN, "(");
        while (!check(TokenKind::RPAREN) && !check(TokenKind::EOF_TOK)) {
            d->fields.push_back(expect_ident("field name").text);
            if (!match(TokenKind::COMMA)) break;
        }
        expect(TokenKind::RPAREN, ")");
        expect(TokenKind::RPAREN, ")");
    }
    if (match(TokenKind::BIT_WIDTH)) {
        if (check(TokenKind::IDENT)) { advance(); d->bit_width_idk = true; }
        else if (check(TokenKind::INT_LIT)) { d->bit_width = std::stoi(advance().text); }
        else throw std::runtime_error("bad bit width at line " + std::to_string(peek().line));
    }
    if (match(TokenKind::ARROW)) d->output = parse_type_ref();
    match(TokenKind::COLON);
    return d;
}

std::unique_ptr<FuncDecl> Parser::parse_func(Access acc, std::vector<std::string> decors,
                                             bool risk_try, bool risk_except) {
    FuncDecl* saved_func = cur_func_;
    expect(TokenKind::FUNC_KW, "func");
    auto f = std::make_unique<FuncDecl>();
    cur_func_ = f.get();
    f->access = acc;
    f->decorators = std::move(decors);
    f->risk_try = risk_try;
    f->risk_except = risk_except;
    if (check(TokenKind::IDENT)) f->name = advance().text;
    else {
        // operator-overload method name: one of + - * / // == != < > <= >= [] etc.
        switch (peek().kind) {
            case TokenKind::PLUS: case TokenKind::MINUS: case TokenKind::STAR:
            case TokenKind::SLASH: case TokenKind::SLASH_SLASH:
            case TokenKind::EQ_EQ: case TokenKind::NOT_EQ:
            case TokenKind::LT: case TokenKind::GT: case TokenKind::LE: case TokenKind::GE:
                f->name = advance().text; break;
            case TokenKind::LBRACKET: // operator[] : func []()
                advance(); expect(TokenKind::RBRACKET, "]"); f->name = "[]"; break;
            default:
                throw std::runtime_error("expected function name or operator at line " + std::to_string(peek().line));
        }
    }
    f->is_constructor = (f->name == "InMySelf");
    push_scope();
    if (match(TokenKind::LPAREN)) {
        while (!check(TokenKind::RPAREN) && !check(TokenKind::EOF_TOK)) {
            f->params.push_back(parse_param());
            if (!match(TokenKind::COMMA)) break;
        }
        expect(TokenKind::RPAREN, ")");
    }
    cur_index_param.clear();
    for (auto& p : f->params) {
        if (p.kind == ParamKind::Grouped) { for (auto& g : p.group) declare(g); }
        else if (p.kind != ParamKind::Self) declare(p.name);
        if (p.type.names.size() == 1 && p.type.names[0] == "int") {
            std::string n = (!p.name.empty() || p.group.empty()) ? p.name : p.group[0];
            if (cur_index_param.empty()) cur_index_param = n;
            else cur_index_param = "$many";   // ambiguous: $lane is an error
        }
    }
    if (match(TokenKind::ARROW)) {
        if (check(TokenKind::LPAREN)) {
            // Named returns: -> (int(q), int(r))  or  -> (q: int, r: int)
            advance();
            while (!check(TokenKind::RPAREN) && !check(TokenKind::EOF_TOK)) {
                ParamNode p = parse_param();
                if (p.name.empty() && p.kind == ParamKind::Grouped && p.group.size() == 1)
                    p.name = p.group[0];
                if (p.name.empty())
                    throw std::runtime_error("named return needs a name at line " + std::to_string(peek().line));
                f->named_rets.push_back(std::move(p));
                if (!match(TokenKind::COMMA)) break;
            }
            expect(TokenKind::RPAREN, ")");
            f->ret.names = {"auto"};   // codegen derives the real type from named_rets
            for (auto& p : f->named_rets) declare(p.name);
        } else {
            f->ret = parse_type_ref(true);
            if (f->ret.type_union) prog->uses_dyn = true;
        }
    }
    parse_constraints(f->constraints);   // where T: Base, U: Other
    expect(TokenKind::COLON, ":");
    skip_newlines();
    await_scope_.push_back({});
    if (risk_except) handler_depth_++;
    bool inline_body = !check(TokenKind::INDENT);
    f->body = inline_body ? parse_inline_list() : parse_block();
    if (risk_except) handler_depth_--;
    f->has_await = await_scope_.back().seen;
    f->await_unsupported = await_scope_.back().unsupported;
    await_scope_.pop_back();
    bool nonvoid = !f->ret.names.empty() && f->ret.names[0] != "void" && f->ret.names[0] != "nothing";
    if (inline_body && nonvoid && f->body.size() == 1) {
        if (auto* es = dynamic_cast<ExprStmt*>(f->body[0].get())) {
            if (!es->els.has) {
                auto r = std::make_unique<ReturnStmt>();
                r->line = es->line;
                r->value = std::move(es->expr);
                // `func f() -> int: g()` is a value now, not a dropped call.
                if (auto* c = dynamic_cast<CallExpr*>(r->value.get())) c->discarded = false;
                f->body[0] = std::move(r);
            }
        }
    }
    pop_scope();
    cur_func_ = saved_func;
    return f;
}

// ---------------- statements ----------------

std::vector<StmtPtr> Parser::parse_block() {
    expect(TokenKind::INDENT, "INDENT");
    push_scope();
    std::vector<StmtPtr> stmts;
    skip_newlines();
    while (!check(TokenKind::DEDENT) && !check(TokenKind::EOF_TOK)) {
        stmts.push_back(parse_statement());
        skip_newlines();
    }
    expect(TokenKind::DEDENT, "DEDENT");
    pop_scope();
    return stmts;
}

std::vector<StmtPtr> Parser::parse_block_or_inline() {
    skip_newlines();
    if (check(TokenKind::INDENT)) return parse_block();
    // A comment-only body lexes away entirely: the next line's `else` (or a
    // dedent) must not be parsed as the body statement.
    if (check(TokenKind::ELSE_KW) || check(TokenKind::DEDENT) ||
        check(TokenKind::EOF_TOK) || check(TokenKind::NEWLINE))
        return {};
    return parse_inline_list();
}

std::vector<StmtPtr> Parser::parse_inline_list() {
    std::vector<StmtPtr> stmts;
    while (!check(TokenKind::NEWLINE) && !check(TokenKind::DEDENT) &&
           !check(TokenKind::RPAREN) && !check(TokenKind::EOF_TOK)) {
        stmts.push_back(parse_statement());
        if (!match(TokenKind::SEMICOLON)) break;
    }
    return stmts;
}

std::vector<StmtPtr> Parser::parse_error_arm_list() {
    expect(TokenKind::LPAREN, "(");
    auto stmts = parse_inline_list();
    expect(TokenKind::RPAREN, ")");
    return stmts;
}

void Parser::parse_else_arm(ElseExpr& el) {
    el.els.has = true;
    handler_depth_++;   // a C++ coroutine cannot co_await inside catch
    if (check(TokenKind::LPAREN)) {
        el.els.stmts = parse_error_arm_list();
    } else {
        el.els.stmts.push_back(parse_statement());
    }
    handler_depth_--;
}

StmtPtr Parser::parse_statement() {
    // Record the source line on every statement: the interpreter's debugger
    // surface and its error messages report it.
    int line = peek().line;
    StmtPtr s = parse_statement_inner();
    if (s && s->line == 0) s->line = line;
    return s;
}

StmtPtr Parser::parse_statement_inner() {
    // $SIMD x := e   (SIMD vector bind; scalar initializers broadcast)
    if (check(TokenKind::DOLLAR) && check(TokenKind::IDENT, 1) && peek(1).text == "SIMD") {
        advance(); advance();             // $ SIMD
        prog->uses_simd = true;
        auto v = std::make_unique<VarDecl>();
        v->is_simd = true;
        v->name = expect_ident("variable name").text;
        if (check(TokenKind::COLON) && !check(TokenKind::EQ, 1)) {
            advance();                    // :
            v->type = parse_type_ref();
            expect(TokenKind::EQ, "=");
        } else {
            if (match(TokenKind::COLON)) expect(TokenKind::EQ, ":=");
            else expect(TokenKind::EQ, "=");
            v->inferred = true;
        }
        v->init = parse_expr();
        declare(v->name);
        return v;
    }
    // $comptime T x = e   (compile-time constant)
    // $comptime if ...    (compile-time branch -> if constexpr)
    if (check(TokenKind::DOLLAR) && check(TokenKind::IDENT, 1) && peek(1).text == "comptime") {
        advance(); advance();
        if (check(TokenKind::IF_KW)) {
            auto s = parse_statement();
            if (auto* i = dynamic_cast<IfStmt*>(s.get())) i->is_comptime = true;
            return s;
        }
        // $comptime:  block - declarations become constexpr and stay visible
        if (check(TokenKind::COLON)) {
            advance();
            auto blk = std::make_unique<ComptimeBlockStmt>();
            blk->body = parse_block_or_inline();
            for (auto& st : blk->body)
                if (auto* v = dynamic_cast<VarDecl*>(st.get())) v->is_comptime = true;
            return blk;
        }
        auto v = std::make_unique<VarDecl>();
        v->is_comptime = true;
        v->type = parse_type_ref(true);
        v->name = expect_ident("variable name").text;
        expect(TokenKind::EQ, "=");
        v->init = parse_expr();
        declare(v->name);
        return v;
    }
    // $volatile T x [= e]   (volatile declaration)
    if (check(TokenKind::DOLLAR) && check(TokenKind::IDENT, 1) && peek(1).text == "volatile") {
        advance(); advance();
        auto v = std::make_unique<VarDecl>();
        v->type = parse_type_ref(true);
        v->type.is_volatile = true;
        v->name = expect_ident("variable name").text;
        if (match(TokenKind::EQ)) v->init = parse_expr();
        declare(v->name);
        return v;
    }
    // $fence           full (seq_cst) fence
    // $fence(acquire)  acquire | release | acq_rel | seq_cst
    if (check(TokenKind::DOLLAR) && check(TokenKind::IDENT, 1) && peek(1).text == "fence") {
        advance(); advance();
        auto f = std::make_unique<FenceStmt>();
        if (match(TokenKind::LPAREN)) {
            f->order = expect_ident("fence order").text;
            expect(TokenKind::RPAREN, ")");
        }
        return f;
    }
    // $atomic x += n   /   $atomic x -= n   /   $atomic x = n
    if (check(TokenKind::DOLLAR) && check(TokenKind::IDENT, 1) && peek(1).text == "atomic") {
        advance(); advance();
        auto a = std::make_unique<AtomicStmt>();
        a->target = parse_unary();
        if (match(TokenKind::PLUS)) { expect(TokenKind::EQ, "="); a->op = "+="; }
        else if (match(TokenKind::MINUS)) { expect(TokenKind::EQ, "="); a->op = "-="; }
        else if (match(TokenKind::EQ)) a->op = "=";
        else throw std::runtime_error("$atomic needs +=, -= or = at line " + std::to_string(peek().line));
        a->value = parse_expr();
        return a;
    }
    // $thread t = f(args)   start a thread
    // $join t               wait for it
    if (check(TokenKind::DOLLAR) && check(TokenKind::IDENT, 1) && peek(1).text == "thread") {
        advance(); advance();
        prog->uses_thread = true;
        auto t = std::make_unique<ThreadStmt>();
        t->name = expect_ident("thread name").text;
        expect(TokenKind::EQ, "=");
        t->call = parse_expr();
        return t;
    }
    if (check(TokenKind::DOLLAR) && check(TokenKind::IDENT, 1) && peek(1).text == "join") {
        advance(); advance();
        auto j = std::make_unique<JoinStmt>();
        j->name = expect_ident("thread name").text;
        return j;
    }
    // $DYN x = e  /  $ANY x = e   (explicit dynamic flavor)
    if (check(TokenKind::DOLLAR) && check(TokenKind::IDENT, 1) &&
        (peek(1).text == "DYN" || peek(1).text == "ANY")) {
        advance();                       // $
        std::string flavor = advance().text;
        auto v = std::make_unique<VarDecl>();
        v->name = expect_ident("variable name").text;
        expect(TokenKind::EQ, "=");
        v->type.names = { flavor == "ANY" ? "Any" : "Dyn" };
        if (flavor == "ANY") prog->uses_any = true; else prog->uses_dyn = true;
        v->init = parse_expr();
        declare(v->name);
        return v;
    }
    // Destructuring bind: (a, b) := expr
    if (check(TokenKind::LPAREN)) {
        size_t save = pos;
        advance(); // (
        std::vector<std::string> names;
        bool good = check(TokenKind::IDENT);
        if (good) {
            names.push_back(advance().text);
            while (match(TokenKind::COMMA)) {
                if (!check(TokenKind::IDENT)) { good = false; break; }
                names.push_back(advance().text);
            }
        }
        if (good && match(TokenKind::RPAREN) &&
            check(TokenKind::COLON) && check(TokenKind::EQ, 1)) {
            advance(); advance(); // :=
            auto v = std::make_unique<BindDecl>();
            v->names = names;
            v->init = parse_expr();
            for (auto& nm : names) declare(nm);
            return v;
        }
        pos = save;
    }
    if (match(TokenKind::EMIT_KW)) {              // emit sig(args) -> sig.emit(args)
        auto e = parse_expr();
        auto* call = dynamic_cast<CallExpr*>(e.get());
        if (!call) throw std::runtime_error("emit needs a signal call at line " + std::to_string(peek().line));
        auto member = std::make_unique<MemberExpr>();
        member->obj = std::move(call->callee);
        member->member = "emit";
        auto nc = std::make_unique<CallExpr>();
        nc->callee = std::move(member);
        nc->args = std::move(call->args);
        auto st = std::make_unique<ExprStmt>();
        st->expr = std::move(nc);
        return st;
    }
    if (match(TokenKind::RETURN_KW)) {
        auto r = std::make_unique<ReturnStmt>();
        if (!check(TokenKind::NEWLINE) && !check(TokenKind::DEDENT) &&
            !check(TokenKind::SEMICOLON) && !check(TokenKind::RPAREN) &&
            !check(TokenKind::EOF_TOK)) {
            r->value = parse_expr();
            if (match(TokenKind::COMMA)) {          // return a, b, ... -> tuple
                auto tup = std::make_unique<TupleExpr>();
                tup->items.push_back(std::move(r->value));
                do { tup->items.push_back(parse_expr()); } while (match(TokenKind::COMMA));
                r->value = std::move(tup);
            }
        }
        return r;
    }
    if (match(TokenKind::BREAK_KW)) return std::make_unique<BreakStmt>();
    if (match(TokenKind::CONTINUE_KW)) return std::make_unique<ContinueStmt>();
    if (check(TokenKind::IF_KW)) {
        advance();
        auto s = std::make_unique<IfStmt>();
        s->cond = parse_expr();
        expect(TokenKind::COLON, ":");
        s->then_body = parse_block_or_inline();
        if (match(TokenKind::ELSE_KW)) {
            if (check(TokenKind::IF_KW)) {
                // `else if` -> nested if in the else branch
                s->else_body.push_back(parse_statement());
            } else {
                expect(TokenKind::COLON, ":");
                s->else_body = parse_block_or_inline();
            }
        }
        return s;
    }
    if (check(TokenKind::WHILE_KW)) {
        advance();
        auto s = std::make_unique<WhileStmt>();
        s->cond = parse_expr();
        expect(TokenKind::COLON, ":");
        s->body = parse_block_or_inline();
        return s;
    }
    if (check(TokenKind::FOR_KW)) {
        advance();
        bool paren = match(TokenKind::LPAREN);
        // for x in xs:  /  for (x in xs):   -> range-based loop
        if (check(TokenKind::IDENT) && check(TokenKind::IDENT, 1) && peek(1).text == "in") {
            auto fe = std::make_unique<ForEachStmt>();
            fe->name = advance().text;
            advance(); // in
            fe->iterable = parse_expr();
            if (paren) expect(TokenKind::RPAREN, ")");
            expect(TokenKind::COLON, ":");
            declare(fe->name);
            fe->body = parse_block_or_inline();
            return fe;
        }
        auto s = std::make_unique<ForStmt>();
        if (!paren) expect(TokenKind::LPAREN, "(");
        s->init = std::make_unique<VarDecl>();
        s->init->type = parse_type_ref();
        s->init->name = expect_ident("loop variable").text;
        if (match(TokenKind::EQ)) s->init->init = parse_expr();
        declare(s->init->name);
        expect(TokenKind::SEMICOLON, ";");
        s->cond = parse_expr();
        expect(TokenKind::SEMICOLON, ";");
        if (check(TokenKind::IDENT)) {
            advance(); // loop variable name
            if (match(TokenKind::INC)) s->inc_op = IncOp::Inc;
            else if (match(TokenKind::DEC)) s->inc_op = IncOp::Dec;
            else if (match(TokenKind::POW_STAR)) s->inc_op = IncOp::Double;
            else if (match(TokenKind::PLUS)) { s->inc_op = IncOp::AddN; s->inc_n = std::stoll(expect(TokenKind::INT_LIT, "number").text); }
            else if (match(TokenKind::MINUS)) { s->inc_op = IncOp::SubN; s->inc_n = std::stoll(expect(TokenKind::INT_LIT, "number").text); }
            else if (match(TokenKind::STAR)) { s->inc_op = IncOp::MulN; s->inc_n = std::stoll(expect(TokenKind::INT_LIT, "number").text); }
            else if (match(TokenKind::SLASH_SLASH)) { s->inc_op = IncOp::IntDivN; s->inc_n = std::stoll(expect(TokenKind::INT_LIT, "number").text); }
            else if (match(TokenKind::BACKSLASH)) { s->inc_op = IncOp::RevDivN; s->inc_n = std::stoll(expect(TokenKind::INT_LIT, "number").text); }
            else throw std::runtime_error("bad increment at line " + std::to_string(peek().line));
        }
        expect(TokenKind::RPAREN, ")");
        expect(TokenKind::COLON, ":");
        s->body = parse_block_or_inline();
        return s;
    }
    if (match(TokenKind::SCOPED_KW)) {
        auto v = std::make_unique<ScopedDecl>();
        v->type = parse_type_ref();
        v->name = expect_ident("variable name").text;
        if (match(TokenKind::EQ)) v->init = parse_expr();
        declare(v->name);
        return v;
    }
    if (match(TokenKind::REF_KW)) {
        auto v = std::make_unique<RefDecl>();
        v->type = parse_type_ref();
        v->name = expect_ident("variable name").text;
        if (match(TokenKind::EQ)) v->init = parse_expr();
        declare(v->name);
        return v;
    }
    // `delete x` / `free x` is the Ijr statement; `free(p)` / `delete(p)` is
    // an ordinary call to the C/C++ function of that name (header interop).
    if ((check(TokenKind::DELETE_KW) || check(TokenKind::FREE_KW)) &&
        !check(TokenKind::LPAREN, 1)) {
        advance();
        auto s = std::make_unique<DeleteStmt>();
        s->operand = parse_expr();
        return s;
    }
    if (check(TokenKind::CALL_KW)) {
        advance();
        auto s = std::make_unique<CallErrStmt>();
        expect(TokenKind::AT, "@");
        if (match(TokenKind::ERROR_KW)) s->warning = false;
        else if (check(TokenKind::IDENT) && peek().text == "WARNING") { advance(); s->warning = true; }
        else throw std::runtime_error("expected ERROR or WARNING at line " + std::to_string(peek().line));
        s->type = parse_type_ref();
        parse_callerr_args(s->args);
        return s;
    }
    if (check(TokenKind::IDENT) || check(TokenKind::ARRAY_KW) ||
        (check(TokenKind::FUNC_KW) && check(TokenKind::LPAREN, 1))) {
        // x = e   (first use in scope -> dynamic declaration, Python-like)
        if (check(TokenKind::IDENT) && check(TokenKind::EQ, 1) && !is_declared(peek(0).text)) {
            auto v = std::make_unique<VarDecl>();
            v->name = advance().text;
            advance(); // =
            v->type.names = { "Dyn" };
            prog->uses_dyn = true;
            v->init = parse_expr();
            declare(v->name);
            return v;
        }
        // x := e   /   x : = e     (static, type inferred from the initializer)
        if (check(TokenKind::IDENT) && check(TokenKind::COLON, 1) && check(TokenKind::EQ, 2)) {
            auto v = std::make_unique<VarDecl>();
            v->name = advance().text;
            advance(); // :
            advance(); // =
            v->inferred = true;
            v->init = parse_expr();
            parse_bit_suffix(*v);
            declare(v->name);
            return v;
        }
        // x : Type [= e]           (static, explicit type)
        if (check(TokenKind::IDENT) && check(TokenKind::COLON, 1)) {
            auto v = std::make_unique<VarDecl>();
            v->name = advance().text;
            advance(); // :
            v->type = parse_type_ref(true);  // allow type unions
            if (match(TokenKind::EQ)) v->init = parse_expr();
            parse_bit_suffix(*v);
            declare(v->name);
            return v;
        }
        size_t save = pos;
        try {
            TypeNode t = parse_type_ref(true);  // allow type unions
            // `x * x` is ambiguous with a pointer declaration `x* x`; if the base
            // name is a known value, prefer the multiplication interpretation.
            bool ambiguous_mul = t.pointer && !t.names.empty() && is_declared(t.names[0]);
            // The parenthesized name form is only taken for pointer types:
            // `close(fd)` must stay a call, not become `close fd;`.
            if (!t.names.empty() && !ambiguous_mul &&
                (check(TokenKind::IDENT) || (t.pointer && check(TokenKind::LPAREN)))) {
                auto v = std::make_unique<VarDecl>();
                v->type = std::move(t);
                // Type name   or   Type(name) - the parenthesized form lets a
                // C-style type end in '*' without swallowing the name.
                if (match(TokenKind::LPAREN)) {
                    v->name = expect_ident("variable name").text;
                    expect(TokenKind::RPAREN, ")");
                } else {
                    v->name = advance().text;
                }
                if (check(TokenKind::LBRACKET) && check(TokenKind::INT_LIT, 1) &&
                    check(TokenKind::RBRACKET, 2))
                    throw FatalParse("C-style array declarators are not supported: use array[T] at line " + std::to_string(peek().line));
                if (match(TokenKind::EQ)) v->init = parse_expr();
                parse_bit_suffix(*v);
                declare(v->name);
                if (!check(TokenKind::COMMA)) return v;
                // int x, y - more names share the type; same scope via BlockStmt.
                auto blk = std::make_unique<BlockStmt>();
                blk->body.push_back(std::move(v));
                while (match(TokenKind::COMMA)) {
                    auto more = std::make_unique<VarDecl>();
                    more->type = cloneType(blk->body[0]->kind() == SKind::VarDecl ? static_cast<VarDecl*>(blk->body[0].get())->type : t);
                    more->name = expect_ident("variable name").text;
                    if (match(TokenKind::EQ)) more->init = parse_expr();
                    declare(more->name);
                    blk->body.push_back(std::move(more));
                }
                return blk;
            }
        } catch (const FatalParse&) {
            throw;   // a real syntax error, not "this was an expression"
        } catch (const std::exception&) {
            // Not a declaration after all (e.g. `xs[0] = ...`); reparse as expr.
        }
        pos = save;
    }
    auto e = std::make_unique<ExprStmt>();
    e->expr = parse_expr();
    if (auto* c = dynamic_cast<CallExpr*>(e->expr.get())) c->discarded = true;
    return e;
}

void Parser::parse_bit_suffix(VarDecl& v) {
    if (!match(TokenKind::BIT_WIDTH)) return;
    if (check(TokenKind::INT_LIT)) v.bit_width = std::stoi(advance().text);
    else if (check(TokenKind::IDENT)) { advance(); v.bit_width = -1; } // b'IDK -> dynamic width
    else throw std::runtime_error("expected bit width after b' at line " + std::to_string(peek().line));
    if ((v.bit_width == -1 || v.bit_width > 64) && prog) prog->uses_big = true;
}

// ---------------- expressions ----------------

ExprPtr Parser::parse_expr() {
    int awaits = await_count_;
    auto value = parse_assign();
    if (check(TokenKind::ELSE_KW)) {
        advance();
        // An await there is lowered inside that try (or a lambda for an
        // expression else), where co_await is not allowed: blocking path too.
        if (await_count_ > awaits && !await_scope_.empty())
            await_scope_.back().unsupported = true;
        auto el = std::make_unique<ElseExpr>();
        el->value = std::move(value);
        parse_else_arm(*el);
        return el;
    }
    return value;
}

ExprPtr Parser::parse_assign() {
    auto left = parse_ternary();
    if (match(TokenKind::EQ)) {
        auto a = std::make_unique<AssignExpr>();
        a->target = std::move(left);
        a->value = parse_assign();
        return a;
    }
    return left;
}

// x op= e - the target is kept whole in the AST so codegen can emit a C++
// compound assignment and the interpreter can evaluate it exactly once.
ExprPtr Parser::parse_compound(ExprPtr left) {
    auto a = std::make_unique<AssignExpr>();
    a->target = std::move(left);
    switch (advance().kind) {
        case TokenKind::PLUS:   a->op = "+=";  break;
        case TokenKind::MINUS:  a->op = "-=";  break;
        case TokenKind::STAR:   a->op = "*=";  break;
        case TokenKind::SLASH:  a->op = "/=";  break;
        case TokenKind::PERCENT: a->op = "%="; break;
        case TokenKind::AMP:    a->op = "&=";  break;
        case TokenKind::PIPE:   a->op = "|=";  break;
        case TokenKind::CARET:  a->op = "^=";  break;
        case TokenKind::SHL:    a->op = "<<="; break;
        case TokenKind::SHR:    a->op = ">>="; break;
        default: throw std::runtime_error("bad compound assignment at line " + std::to_string(peek().line));
    }
    expect(TokenKind::EQ, "=");
    a->value = parse_assign();
    return a;
}

ExprPtr Parser::parse_ternary() {
    auto cond = parse_or();
    if (match(TokenKind::QUESTION)) {
        auto t = std::make_unique<TernaryExpr>();
        t->cond = std::move(cond);
        t->then_e = parse_expr();
        expect(TokenKind::COLON, ":");
        t->else_e = parse_ternary();   // right-associative
        return t;
    }
    return cond;
}

ExprPtr Parser::parse_or() {
    auto e = parse_and();
    while (match(TokenKind::OR_KW)) {
        auto b = std::make_unique<BinaryExpr>();
        b->op = BinOp::Or; b->l = std::move(e);
        b->r = parse_and();
        e = std::move(b);
    }
    return e;
}

ExprPtr Parser::parse_and() {
    auto e = parse_bitor();
    while (match(TokenKind::AND_KW)) {
        auto b = std::make_unique<BinaryExpr>();
        b->op = BinOp::And;
        b->l = std::move(e);
        b->r = parse_bitor();
        e = std::move(b);
    }
    return e;
}

ExprPtr Parser::parse_bitor() {
    auto e = parse_bitxor();
    while (true) {
        if (check(TokenKind::PIPE) && check(TokenKind::EQ, 1)) return parse_compound(std::move(e));
        if (!match(TokenKind::PIPE)) break;
        auto b = std::make_unique<BinaryExpr>();
        b->op = BinOp::BitOr; b->l = std::move(e); b->r = parse_bitxor(); e = std::move(b);
    }
    return e;
}

ExprPtr Parser::parse_bitxor() {
    auto e = parse_bitand();
    while (true) {
        if (check(TokenKind::CARET) && check(TokenKind::EQ, 1)) return parse_compound(std::move(e));
        if (!match(TokenKind::CARET)) break;
        auto b = std::make_unique<BinaryExpr>();
        b->op = BinOp::BitXor; b->l = std::move(e); b->r = parse_bitand(); e = std::move(b);
    }
    return e;
}

ExprPtr Parser::parse_bitand() {
    auto e = parse_equality();
    while (true) {
        if (check(TokenKind::AMP) && check(TokenKind::EQ, 1)) return parse_compound(std::move(e));
        if (!match(TokenKind::AMP)) break;
        auto b = std::make_unique<BinaryExpr>();
        b->op = BinOp::BitAnd; b->l = std::move(e); b->r = parse_equality(); e = std::move(b);
    }
    return e;
}

ExprPtr Parser::parse_equality() {
    auto e = parse_relational();
    while (true) {
        if (match(TokenKind::EQ_EQ)) {
            auto b = std::make_unique<BinaryExpr>(); b->op = BinOp::Eq;
            b->l = std::move(e); b->r = parse_relational(); e = std::move(b);
        } else if (match(TokenKind::NOT_EQ)) {
            auto b = std::make_unique<BinaryExpr>(); b->op = BinOp::Ne;
            b->l = std::move(e); b->r = parse_relational(); e = std::move(b);
        } else break;
    }
    return e;
}

ExprPtr Parser::parse_relational() {
    auto e = parse_shift();
    while (true) {
        BinOp op;
        if (match(TokenKind::LT)) op = BinOp::Lt;
        else if (match(TokenKind::GT)) op = BinOp::Gt;
        else if (match(TokenKind::LE)) op = BinOp::Le;
        else if (match(TokenKind::GE)) op = BinOp::Ge;
        else break;
        auto b = std::make_unique<BinaryExpr>();
        b->op = op; b->l = std::move(e); b->r = parse_shift(); e = std::move(b);
    }
    return e;
}

ExprPtr Parser::parse_shift() {
    auto e = parse_additive();
    while (true) {
        if ((check(TokenKind::SHL) || check(TokenKind::SHR)) && check(TokenKind::EQ, 1))
            return parse_compound(std::move(e));
        BinOp op;
        if (match(TokenKind::SHL)) op = BinOp::Shl;
        else if (match(TokenKind::SHR)) op = BinOp::Shr;
        else break;
        auto b = std::make_unique<BinaryExpr>();
        b->op = op; b->l = std::move(e); b->r = parse_additive(); e = std::move(b);
    }
    return e;
}

ExprPtr Parser::parse_additive() {
    auto e = parse_multiplicative();
    while (true) {
        if ((check(TokenKind::PLUS) || check(TokenKind::MINUS)) && check(TokenKind::EQ, 1))
            return parse_compound(std::move(e));
        BinOp op;
        if (match(TokenKind::PLUS)) op = BinOp::Add;
        else if (match(TokenKind::MINUS)) op = BinOp::Sub;
        else break;
        auto b = std::make_unique<BinaryExpr>();
        b->op = op; b->l = std::move(e); b->r = parse_multiplicative(); e = std::move(b);
    }
    return e;
}

ExprPtr Parser::parse_multiplicative() {
    auto e = parse_unary();
    while (true) {
        if ((check(TokenKind::STAR) || check(TokenKind::SLASH) || check(TokenKind::PERCENT)) &&
            check(TokenKind::EQ, 1))
            return parse_compound(std::move(e));
        BinOp op;
        if (match(TokenKind::STAR)) op = BinOp::Mul;
        else if (match(TokenKind::SLASH)) op = BinOp::Div;
        else if (match(TokenKind::SLASH_SLASH)) op = BinOp::IntDiv;
        else if (match(TokenKind::PERCENT)) op = BinOp::Mod;
        else break;
        auto b = std::make_unique<BinaryExpr>();
        b->op = op; b->l = std::move(e); b->r = parse_unary(); e = std::move(b);
    }
    return e;
}

ExprPtr Parser::parse_unary() {
    if (check(TokenKind::AWAIT_KW)) {
        // await only means something inside a function/lambda body: there a
        // suspension point exists. A field initializer, a parameter default or
        // a property body has no resumable frame of its own.
        if (await_scope_.empty() && !allow_bare_await_)
            throw std::runtime_error("await is only allowed inside a function or lambda body at line " +
                                     std::to_string(peek().line));
        advance();
        auto aw = std::make_unique<AwaitExpr>();
        aw->value = parse_unary();
        prog->uses_await = true;
        await_scope_.back().seen = true;
        ++await_count_;
        if (handler_depth_ > 0) await_scope_.back().unsupported = true;
        return aw;
    }
    if (match(TokenKind::MINUS)) {
        auto u = std::make_unique<UnaryExpr>(); u->op = UnOp::Neg; u->operand = parse_unary(); return u;
    }
    if (match(TokenKind::NOT_KW)) {
        auto u = std::make_unique<UnaryExpr>(); u->op = UnOp::Not; u->operand = parse_unary(); return u;
    }
    if (match(TokenKind::AMP)) {
        auto u = std::make_unique<UnaryExpr>(); u->op = UnOp::AddrOf; u->operand = parse_unary(); return u;
    }
    if (match(TokenKind::TILDE)) {
        auto u = std::make_unique<UnaryExpr>(); u->op = UnOp::BitNot; u->operand = parse_unary(); return u;
    }
    if (match(TokenKind::STAR)) {
        auto u = std::make_unique<DerefExpr>(); u->operand = parse_unary(); return u;
    }
    return parse_postfix();
}

ExprPtr Parser::parse_postfix() {
    auto e = parse_primary();
    while (true) {
        if (match(TokenKind::DOT)) {
            auto m = std::make_unique<MemberExpr>();
            m->obj = std::move(e); m->through_pointer = false;
            m->member = expect_ident("member name").text;
            e = std::move(m);
        } else if (match(TokenKind::ARROW_AMP)) {
            auto m = std::make_unique<MemberExpr>();
            m->obj = std::move(e); m->through_pointer = true;
            m->member = expect_ident("member name").text;
            e = std::move(m);
        } else if (match(TokenKind::ARROW)) {
            // p->field: member access through a pointer (C style). With no
            // member name it stays a plain dereference: p-> = (*p).
            if (check(TokenKind::IDENT)) {
                auto m = std::make_unique<MemberExpr>();
                m->obj = std::move(e); m->through_pointer = true;
                m->member = advance().text;
                e = std::move(m);
            } else {
                auto d = std::make_unique<DerefExpr>();
                d->operand = std::move(e);
                e = std::move(d);
            }
        } else if (check(TokenKind::LPAREN)) {
            auto c = std::make_unique<CallExpr>();
            c->callee = std::move(e);
            parse_call_args(*c);
            if (cur_func_) {
                // Record the callee by name, unless a local of that name
                // shadows the function (then it is not a call to it).
                if (auto* id = dynamic_cast<IdentExpr*>(c->callee.get())) {
                    if (!is_declared(id->name)) call_nodes_.push_back({cur_func_, c.get()});
                } else if (dynamic_cast<MemberExpr*>(c->callee.get())) {
                    call_nodes_.push_back({cur_func_, c.get()});
                }
            }
            e = std::move(c);
        } else if (match(TokenKind::LBRACKET)) {
            auto ix = std::make_unique<IndexExpr>();
            ix->obj = std::move(e);
            // One expr is ordinary indexing; a comma list is the explicit
            // template-argument form: f[T1, T2](...) / std::map[int, str]().
            do { ix->args.push_back(parse_expr()); } while (match(TokenKind::COMMA));
            expect(TokenKind::RBRACKET, "]");
            e = std::move(ix);
        } else break;
    }
    return e;
}

void Parser::parse_call_args(CallExpr& call) {
    expect(TokenKind::LPAREN, "(");
    if (!check(TokenKind::RPAREN)) {
        while (true) {
            if (match(TokenKind::DOT_DOT)) { call.forward = true; }
            else if (check(TokenKind::IDENT) && check(TokenKind::EQ, 1)) {
                call.kwargs.push_back(advance().text);
                expect(TokenKind::EQ, "=");
                call.args.push_back(parse_expr());
            } else {
                call.args.push_back(parse_expr());
            }
            if (!match(TokenKind::COMMA)) break;
        }
    }
    expect(TokenKind::RPAREN, ")");
}

void Parser::parse_callerr_args(std::vector<ExprPtr>& args) {
    expect(TokenKind::LPAREN, "(");
    if (!check(TokenKind::RPAREN)) {
        while (true) {
            args.push_back(parse_expr());
            if (!match(TokenKind::COMMA)) break;
        }
    }
    expect(TokenKind::RPAREN, ")");
}

ExprPtr Parser::parse_primary() {
    // $fields(T) - the field names of a class, as array[str].
    if (check(TokenKind::DOLLAR) && check(TokenKind::IDENT, 1) && peek(1).text == "fields") {
        advance(); advance();
        expect(TokenKind::LPAREN, "(");
        auto e = std::make_unique<FieldNamesExpr>();
        e->type = parse_type_ref(true);
        expect(TokenKind::RPAREN, ")");
        return e;
    }
    // $typename(T) - the type's Ijr name, as a string.
    if (check(TokenKind::DOLLAR) && check(TokenKind::IDENT, 1) && peek(1).text == "typename") {
        advance(); advance();
        expect(TokenKind::LPAREN, "(");
        auto e = std::make_unique<TypeNameExpr>();
        e->type = parse_type_ref(true);
        expect(TokenKind::RPAREN, ")");
        return e;
    }
    // $insn(name[, arg]) - an exact instruction intrinsic (popcnt, pause...).
    if (check(TokenKind::DOLLAR) && check(TokenKind::IDENT, 1) && peek(1).text == "insn") {
        advance(); advance();
        prog->uses_insn = true;
        auto e = std::make_unique<InsnExpr>();
        expect(TokenKind::LPAREN, "(");
        e->name = expect_ident("instruction name").text;
        if (match(TokenKind::COMMA)) e->arg = parse_expr();
        expect(TokenKind::RPAREN, ")");
        return e;
    }
    // $syscall(n, args...) - a direct kernel syscall.
    if (check(TokenKind::DOLLAR) && check(TokenKind::IDENT, 1) && peek(1).text == "syscall") {
        advance(); advance();
        prog->uses_syscall = true;
        auto e = std::make_unique<SyscallExpr>();
        expect(TokenKind::LPAREN, "(");
        if (!check(TokenKind::RPAREN)) {
            while (true) {
                e->args.push_back(parse_expr());
                if (!match(TokenKind::COMMA)) break;
            }
        }
        expect(TokenKind::RPAREN, ")");
        return e;
    }
    // $lane - the wave64 lane id: i % 64 for the kernel's index parameter.
    if (check(TokenKind::DOLLAR) && check(TokenKind::IDENT, 1) && peek(1).text == "lane") {
        advance(); advance();
        if (cur_index_param.empty() || cur_index_param == "$many")
            throw std::runtime_error("$lane needs exactly one int index parameter at line " + std::to_string(peek().line));
        auto e = std::make_unique<BinaryExpr>();
        e->op = BinOp::Mod;
        auto id = std::make_unique<IdentExpr>();
        id->name = cur_index_param;
        e->l = std::move(id);
        auto lit = std::make_unique<IntLit>();
        lit->value = 64;
        e->r = std::move(lit);
        return e;
    }
    if (check(TokenKind::INT_LIT)) {
        auto e = std::make_unique<IntLit>();
        e->value = std::stoll(advance().text);
        return e;
    }
    if (check(TokenKind::FLOAT_LIT)) {
        auto e = std::make_unique<FloatLit>();
        e->value = std::stod(advance().text);
        return e;
    }
    if (match(TokenKind::TRUE_KW)) { auto e = std::make_unique<BoolLit>(); e->value = true; return e; }
    if (match(TokenKind::FALSE_KW)) { auto e = std::make_unique<BoolLit>(); e->value = false; return e; }
    if (match(TokenKind::NULL_KW)) { return std::make_unique<NullLit>(); }
    if (check(TokenKind::STRING_LIT)) {
        auto e = std::make_unique<StrLit>();
        e->value = advance().text; e->is_fstring = false;
        return e;
    }
    if (check(TokenKind::FSTRING_LIT)) {
        auto e = std::make_unique<StrLit>();
        e->value = advance().text; e->is_fstring = true;
        return e;
    }
    if (match(TokenKind::HASH_ERROR)) { return std::make_unique<ErrorLit>(); }
    if (match(TokenKind::SELF_KW)) { return std::make_unique<SelfExpr>(); }
    if (match(TokenKind::SUPER_KW)) { auto e = std::make_unique<IdentExpr>(); e->name = "super"; return e; }
    // `free(p)` / `delete(p)` in expression position: the C/C++ functions,
    // not the Ijr delete statement (see parse_statement).
    if ((check(TokenKind::FREE_KW) || check(TokenKind::DELETE_KW)) &&
        check(TokenKind::LPAREN, 1)) {
        auto e = std::make_unique<IdentExpr>();
        e->name = advance().text;
        return e;
    }
    if (check(TokenKind::IDENT)) {
        auto e = std::make_unique<IdentExpr>();
        e->name = advance().text;
        // Scoped names in expressions: QObject::connect, std::filesystem::exists
        while (match(TokenKind::COLON_COLON))
            e->name += "::" + expect_ident("scope member").text;
        return e;
    }
    // `array` in an expression is only the template-argument spelling
    // array[T] (the type name); postfix parsing turns it into array[T].
    if (check(TokenKind::ARRAY_KW)) {
        auto e = std::make_unique<IdentExpr>();
        e->name = advance().text;
        return e;
    }
    if (match(TokenKind::LPAREN)) {
        auto first = parse_expr();
        if (match(TokenKind::COMMA)) {              // (a, b, ...) -> tuple
            auto tup = std::make_unique<TupleExpr>();
            tup->items.push_back(std::move(first));
            do { tup->items.push_back(parse_expr()); } while (match(TokenKind::COMMA));
            expect(TokenKind::RPAREN, ")");
            return tup;
        }
        expect(TokenKind::RPAREN, ")");
        return first;
    }
    if (match(TokenKind::PIPE)) {
        // lambda: |x, y| expr   or   |x|: <block>
        auto lam = std::make_unique<LambdaExpr>();
        // parse parameters
        while (check(TokenKind::IDENT)) {
            lam->params.push_back(expect_ident("lambda parameter").text);
            if (!match(TokenKind::COMMA)) break;
        }
        expect(TokenKind::PIPE, "|");
        FuncDecl* saved_func = cur_func_;
        cur_func_ = nullptr;
        await_scope_.push_back({});
        if (match(TokenKind::COLON)) {
            lam->body = parse_block_or_inline();
        } else {
            auto r = std::make_unique<ReturnStmt>();
            r->value = parse_expr();
            lam->body.push_back(std::move(r));
        }
        lam->has_await = await_scope_.back().seen;
        await_scope_.pop_back();
        cur_func_ = saved_func;
        // The lambda runs synchronously inside its enclosing function, and it
        // has no declared coroutine return type: the compiled transform can't
        // rewrite it, so the enclosing function stays on the blocking path.
        if (lam->has_await && !await_scope_.empty()) {
            await_scope_.back().seen = true;
            await_scope_.back().unsupported = true;
        }
        return lam;
    }
    if (match(TokenKind::LBRACKET)) {
        // array literal: [a, b, c] (element types inferred by the C++ compiler).
        auto e = std::make_unique<ArrayLit>();
        if (!check(TokenKind::RBRACKET)) {
            while (true) {
                e->items.push_back(parse_expr());
                if (!match(TokenKind::COMMA)) break;
            }
        }
        expect(TokenKind::RBRACKET, "]");
        return e;
    }
    if (check(TokenKind::ALLOC_KW)) {
        advance();
        auto e = std::make_unique<AllocExpr>();
        expect(TokenKind::LPAREN, "(");
        e->type = parse_type_ref();
        expect(TokenKind::RPAREN, ")");
        return e;
    }
    if (check(TokenKind::NEW_KW)) {
        advance();
        auto e = std::make_unique<NewExpr>();
        e->type = parse_type_ref();
        if (match(TokenKind::LPAREN)) {
            while (!check(TokenKind::RPAREN) && !check(TokenKind::EOF_TOK)) {
                e->args.push_back(parse_expr());
                if (!match(TokenKind::COMMA)) break;
            }
            expect(TokenKind::RPAREN, ")");
        }
        return e;
    }
    if (check(TokenKind::CALL_KW)) {
        advance();
        auto e = std::make_unique<CallErrExpr>();
        expect(TokenKind::AT, "@");
        if (match(TokenKind::ERROR_KW)) e->warning = false;
        else if (check(TokenKind::IDENT) && peek().text == "WARNING") { advance(); e->warning = true; }
        else throw std::runtime_error("expected ERROR or WARNING at line " + std::to_string(peek().line));
        e->type = parse_type_ref();
        parse_callerr_args(e->args);
        return e;
    }
    throw std::runtime_error("unexpected token '" + peek().text + "' at line " + std::to_string(peek().line));
}
