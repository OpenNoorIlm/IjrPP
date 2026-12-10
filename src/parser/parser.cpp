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
    TypeNode t;
    if (match(TokenKind::ARRAY_KW)) {
        // array[T] -> a growable array (maps to std::vector<T> in codegen).
        t.names.push_back("array");
        if (match(TokenKind::LBRACKET)) {
            do { t.generics.push_back(std::make_unique<TypeNode>(parse_type_ref())); }
            while (match(TokenKind::COMMA));
            expect(TokenKind::RBRACKET, "]");
        }
        if (match(TokenKind::STAR)) t.pointer = true;
        return t;
    }
    if (check(TokenKind::IDENT)) {
        t.names.push_back(advance().text);
        if (t.names[0] == "Dyn" && prog) prog->uses_dyn = true;
        if (t.names[0] == "Any" && prog) prog->uses_any = true;
        if (t.names[0] == "IjrBig" && prog) prog->uses_big = true;
        while (match(TokenKind::COLON_COLON)) t.names.push_back(expect_ident("module component").text);
        if (match(TokenKind::LBRACKET)) {
            do { t.generics.push_back(std::make_unique<TypeNode>(parse_type_ref())); }
            while (match(TokenKind::COMMA));
            expect(TokenKind::RBRACKET, "]");
        }
        if (allow_union && match(TokenKind::PIPE)) {
            t.type_union = true;
            while (check(TokenKind::IDENT)) { parse_type_ref(); if (!match(TokenKind::PIPE)) break; }
        }
    }
    if (match(TokenKind::STAR)) t.pointer = true;
    return t;
}

ParamNode Parser::parse_param() {
    ParamNode p;
    if (match(TokenKind::DOLLAR_CONST)) p.is_const = true; // $const param
    if (check(TokenKind::IDENT) && check(TokenKind::COLON, 1)) {
        p.name = advance().text;
        expect(TokenKind::COLON, ":");
        if (match(TokenKind::SELF_KW)) { p.kind = ParamKind::Self; return p; }
        p.type = parse_type_ref();
        p.kind = (p.type.pointer) ? ParamKind::Pointer : ParamKind::Simple;
        if (match(TokenKind::EQ)) p.default_value = parse_expr(); // default arg
        return p;
    }
    if (check(TokenKind::IDENT)) {
        if (check(TokenKind::AT, 1) || check(TokenKind::LPAREN, 1)) {
            p.type = parse_type_ref();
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
        else parse_top_decl();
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
        // Generic prefix: temp@type[T] class Name(...) -> a generic class.
        std::vector<std::string> type_params;
        if (check(TokenKind::IDENT, 0) && peek(0).text == "temp" &&
            check(TokenKind::AT, 1) && check(TokenKind::IDENT, 2) && peek(2).text == "type") {
            advance(); advance(); advance(); // temp @ type
            expect(TokenKind::LBRACKET, "[");
            while (!check(TokenKind::RBRACKET) && !check(TokenKind::EOF_TOK)) {
                type_params.push_back(expect_ident("type param").text);
                if (!match(TokenKind::COMMA)) break;
            }
            expect(TokenKind::RBRACKET, "]");
        }
        if (check(TokenKind::CLASS_KW, ahead)) {
            prog->classes.push_back(parse_class(std::move(decors), std::move(type_params)));
        } else if (check(TokenKind::FUNC_KW, ahead)) {
            Access acc = Access::None;
            if (match(TokenKind::PUBLIC_KW)) acc = Access::Public;
            else if (match(TokenKind::PRIVATE_KW)) acc = Access::Private;
            else if (match(TokenKind::PROTECTED_KW)) acc = Access::Protected;
            auto fn = parse_func(acc, std::move(decors), risk_try, risk_except);
            fn->type_params = std::move(type_params); // temp@type[T] func -> template
            prog->free_funcs.push_back(std::move(fn));
        } else {
            throw std::runtime_error("unexpected '" + peek().text + "' at line " + std::to_string(peek().line));
        }
    }
}

// ---------------- class / error class / data ----------------

std::unique_ptr<ClassDecl> Parser::parse_class(std::vector<std::string> decors,
                                                std::vector<std::string> type_params) {
    auto cls = std::make_unique<ClassDecl>();
    cls->decorators = std::move(decors);
    cls->type_params = std::move(type_params);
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
    expect(TokenKind::COLON, ":");
    skip_newlines();
    parse_class_body(*cls);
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
        if (check(TokenKind::FUNC_KW)) {
            auto fn = parse_func(acc, {}, false, false);
            fn->is_static = is_static;
            cls.funcs.push_back(std::move(fn));
        } else if (check(TokenKind::CLASS_KW)) {
            cls.funcs.push_back(parse_func(acc, {}, false, false)); // nested class placeholder
        } else {
            auto fd = parse_field(acc);
            fd->is_static = is_static;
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
        if (check(TokenKind::FUNC_KW)) {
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
    f->type = parse_type_ref();
    f->name = expect_ident("field name").text;
    if (match(TokenKind::EQ)) f->init = parse_expr();
    return f;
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
    expect(TokenKind::FUNC_KW, "func");
    auto f = std::make_unique<FuncDecl>();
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
    for (auto& p : f->params) {
        if (p.kind == ParamKind::Grouped) { for (auto& g : p.group) declare(g); }
        else if (p.kind != ParamKind::Self) declare(p.name);
    }
    if (match(TokenKind::ARROW)) f->ret = parse_type_ref();
    expect(TokenKind::COLON, ":");
    f->body = parse_block_or_inline();
    pop_scope();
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
    if (check(TokenKind::LPAREN)) {
        el.els.stmts = parse_error_arm_list();
    } else {
        el.els.stmts.push_back(parse_statement());
    }
}

StmtPtr Parser::parse_statement() {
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
    if (match(TokenKind::RETURN_KW)) {
        auto r = std::make_unique<ReturnStmt>();
        if (!check(TokenKind::NEWLINE) && !check(TokenKind::DEDENT) &&
            !check(TokenKind::SEMICOLON) && !check(TokenKind::RPAREN) &&
            !check(TokenKind::EOF_TOK))
            r->value = parse_expr();
        return r;
    }
    if (check(TokenKind::IF_KW)) {
        advance();
        auto s = std::make_unique<IfStmt>();
        s->cond = parse_expr();
        expect(TokenKind::COLON, ":");
        s->then_body = parse_block_or_inline();
        if (match(TokenKind::ELSE_KW)) {
            expect(TokenKind::COLON, ":");
            s->else_body = parse_block_or_inline();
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
        auto s = std::make_unique<ForStmt>();
        expect(TokenKind::LPAREN, "(");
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
        return v;
    }
    if (match(TokenKind::REF_KW)) {
        auto v = std::make_unique<RefDecl>();
        v->type = parse_type_ref();
        v->name = expect_ident("variable name").text;
        if (match(TokenKind::EQ)) v->init = parse_expr();
        return v;
    }
    if (match(TokenKind::DELETE_KW) || match(TokenKind::FREE_KW)) {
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
    if (check(TokenKind::IDENT) || check(TokenKind::ARRAY_KW)) {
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
            v->type = parse_type_ref();
            if (match(TokenKind::EQ)) v->init = parse_expr();
            parse_bit_suffix(*v);
            declare(v->name);
            return v;
        }
        size_t save = pos;
        try {
            TypeNode t = parse_type_ref();
            if (!t.names.empty() && check(TokenKind::IDENT)) {
                auto v = std::make_unique<VarDecl>();
                v->type = std::move(t);
                v->name = advance().text;
                if (match(TokenKind::EQ)) v->init = parse_expr();
                parse_bit_suffix(*v);
                declare(v->name);
                return v;
            }
        } catch (const std::exception&) {
            // Not a declaration after all (e.g. `xs[0] = ...`); reparse as expr.
        }
        pos = save;
    }
    auto e = std::make_unique<ExprStmt>();
    e->expr = parse_expr();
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
    auto value = parse_assign();
    if (check(TokenKind::ELSE_KW)) {
        advance();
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
    auto e = parse_equality();
    while (match(TokenKind::AND_KW)) {
        auto b = std::make_unique<BinaryExpr>();
        b->op = BinOp::And;
        b->l = std::move(e);
        b->r = parse_equality();
        e = std::move(b);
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
    auto e = parse_additive();
    while (true) {
        BinOp op;
        if (match(TokenKind::LT)) op = BinOp::Lt;
        else if (match(TokenKind::GT)) op = BinOp::Gt;
        else if (match(TokenKind::LE)) op = BinOp::Le;
        else if (match(TokenKind::GE)) op = BinOp::Ge;
        else break;
        auto b = std::make_unique<BinaryExpr>();
        b->op = op; b->l = std::move(e); b->r = parse_additive(); e = std::move(b);
    }
    return e;
}

ExprPtr Parser::parse_additive() {
    auto e = parse_multiplicative();
    while (true) {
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
    if (match(TokenKind::MINUS)) {
        auto u = std::make_unique<UnaryExpr>(); u->op = UnOp::Neg; u->operand = parse_unary(); return u;
    }
    if (match(TokenKind::NOT_KW)) {
        auto u = std::make_unique<UnaryExpr>(); u->op = UnOp::Not; u->operand = parse_unary(); return u;
    }
    if (match(TokenKind::AMP)) {
        auto u = std::make_unique<UnaryExpr>(); u->op = UnOp::AddrOf; u->operand = parse_unary(); return u;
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
            auto d = std::make_unique<DerefExpr>();
            d->operand = std::move(e);
            e = std::move(d);
        } else if (check(TokenKind::LPAREN)) {
            auto c = std::make_unique<CallExpr>();
            c->callee = std::move(e);
            parse_call_args(*c);
            e = std::move(c);
        } else if (match(TokenKind::LBRACKET)) {
            auto ix = std::make_unique<IndexExpr>();
            ix->obj = std::move(e);
            ix->index = parse_expr();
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
    if (check(TokenKind::IDENT)) {
        auto e = std::make_unique<IdentExpr>();
        e->name = advance().text;
        return e;
    }
    if (match(TokenKind::LPAREN)) {
        auto e = parse_expr();
        expect(TokenKind::RPAREN, ")");
        return e;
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
