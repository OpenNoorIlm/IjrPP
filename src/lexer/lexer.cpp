#include "lexer.hpp"
#include <cctype>
#include <unordered_map>
#include <stdexcept>

static const std::unordered_map<std::string, TokenKind> KEYWORDS = {
    {"import",TokenKind::IMPORT_KW},{"using",TokenKind::USING_KW},
    {"class",TokenKind::CLASS_KW},{"data",TokenKind::DATA_KW},
    {"func",TokenKind::FUNC_KW},{"return",TokenKind::RETURN_KW},
    {"for",TokenKind::FOR_KW},{"while",TokenKind::WHILE_KW},
    {"if",TokenKind::IF_KW},{"else",TokenKind::ELSE_KW},
    {"inherits",TokenKind::INHERITS_KW},{"self",TokenKind::SELF_KW},
    {"SELF",TokenKind::SELF_UPPER_KW},
    {"Public",TokenKind::PUBLIC_KW},{"Private",TokenKind::PRIVATE_KW},
    {"Protected",TokenKind::PROTECTED_KW},{"Custom",TokenKind::CUSTOM_KW},
    {"static",TokenKind::STATIC_KW},
    {"scoped",TokenKind::SCOPED_KW},{"ref",TokenKind::REF_KW},{"out",TokenKind::OUT_KW},{"signal",TokenKind::SIGNAL_KW},{"emit",TokenKind::EMIT_KW},{"property",TokenKind::PROPERTY_KW},{"include",TokenKind::INCLUDE_KW},{"simd",TokenKind::SIMD_KW},
    {"from",TokenKind::FROM_KW},{"as",TokenKind::AS_KW},
    {"alloc",TokenKind::ALLOC_KW},{"new",TokenKind::NEW_KW},
    {"free",TokenKind::FREE_KW},{"delete",TokenKind::DELETE_KW},
    {"array",TokenKind::ARRAY_KW},
    {"FLOAT",TokenKind::FLOAT_KW},{"INT",TokenKind::INT_KW},{"BOOL",TokenKind::BOOL_KW},
    {"ERROR",TokenKind::ERROR_KW},{"call",TokenKind::CALL_KW},
    {"Risk",TokenKind::RISK_KW},{"Try",TokenKind::TRY_KW},{"Except",TokenKind::EXCEPT_KW},
    {"not",TokenKind::NOT_KW},{"and",TokenKind::AND_KW},{"or",TokenKind::OR_KW},
    {"break",TokenKind::BREAK_KW},{"continue",TokenKind::CONTINUE_KW},
    {"super",TokenKind::SUPER_KW},
    {"true",TokenKind::TRUE_KW},{"false",TokenKind::FALSE_KW},{"null",TokenKind::NULL_KW},
};

Lexer::Lexer(std::string s) : src(std::move(s)) {}

char Lexer::peek(int ahead) const {
    if (pos + ahead >= src.size()) return '\0';
    return src[pos + ahead];
}
char Lexer::advance() {
    char c = src[pos++];
    if (c == '\n') { line++; col = 1; } else { col++; }
    return c;
}
bool Lexer::eof() const { return pos >= src.size(); }

Token Lexer::make(TokenKind k, std::string t, int ln, int cl) {
    return Token{k, std::move(t), ln, cl};
}

void Lexer::skip_inline_whitespace() {
    while (!eof()) {
        char c = peek();
        if (c == ' ' || c == '\t' || c == '\r') advance();
        else if (c == '`') { while (!eof() && peek() != '\n') advance(); }
        else break;
    }
}

Token Lexer::lex_number() {
    int ln = line, cl = col;
    std::string s;
    // 0x... hex literal: normalized to decimal for every consumer.
    if (!eof() && peek() == '0' && peek(1) == 'x' && isxdigit((unsigned char)peek(2))) {
        s += advance();
        s += advance();
        while (!eof() && isxdigit((unsigned char)peek())) s += advance();
        long long v = std::strtoll(s.c_str(), nullptr, 16);
        return make(TokenKind::INT_LIT, std::to_string(v), ln, cl);
    }
    while (!eof() && isdigit((unsigned char)peek())) s += advance();
    if (!eof() && peek() == '.' && isdigit((unsigned char)peek(1))) {
        s += advance();
        while (!eof() && isdigit((unsigned char)peek())) s += advance();
        return make(TokenKind::FLOAT_LIT, s, ln, cl);
    }
    return make(TokenKind::INT_LIT, s, ln, cl);
}

Token Lexer::lex_ident() {
    int ln = line, cl = col;
    std::string s;
    while (!eof() && (isalnum((unsigned char)peek()) || peek() == '_')) s += advance();
    // bare bit-width suffix: b'64 / b'IDK  (same token as $b')
    if (s == "b" && peek() == '\'') { advance(); return make(TokenKind::BIT_WIDTH, "b'", ln, cl); }
    auto it = KEYWORDS.find(s);
    TokenKind k = (it != KEYWORDS.end()) ? it->second : TokenKind::IDENT;
    return make(k, s, ln, cl);
}

Token Lexer::lex_string() {
    int ln = line, cl = col;
    advance();
    std::string s;
    while (!eof() && peek() != '"') {
        if (peek() == '\\') { s += advance(); if (!eof()) s += advance(); }
        else s += advance();
    }
    if (eof()) throw std::runtime_error("unterminated string at line " + std::to_string(ln));
    advance();
    return make(TokenKind::STRING_LIT, s, ln, cl);
}

Token Lexer::lex_fstring() {
    int ln = line, cl = col;
    advance(); // 'f'
    advance(); // '"'
    std::string s;
    while (!eof() && peek() != '"') {
        if (peek() == '\\') { s += advance(); s += advance(); }
        else s += advance();
    }
    if (eof()) throw std::runtime_error("unterminated fstring at line " + std::to_string(ln));
    advance();
    return make(TokenKind::FSTRING_LIT, s, ln, cl);
}

Token Lexer::lex_op() {
    int ln = line, cl = col;
    char c = advance();
    char n = peek();
    switch (c) {
        case '(': return make(TokenKind::LPAREN,"(",ln,cl);
        case ')': return make(TokenKind::RPAREN,")",ln,cl);
        case '{': return make(TokenKind::LBRACE,"{",ln,cl);
        case '}': return make(TokenKind::RBRACE,"}",ln,cl);
        case '[': return make(TokenKind::LBRACKET,"[",ln,cl);
        case ']': return make(TokenKind::RBRACKET,"]",ln,cl);
        case ',': return make(TokenKind::COMMA,",",ln,cl);
        case ';': return make(TokenKind::SEMICOLON,";",ln,cl);
        case '.':
            if (n == '.') {
                advance();
                if (peek() == '.') { advance(); return make(TokenKind::ELLIPSIS,"...",ln,cl); }
                return make(TokenKind::DOT_DOT,"..",ln,cl);
            }
            return make(TokenKind::DOT,".",ln,cl);
        case '@': return make(TokenKind::AT,"@",ln,cl);
        case '$':
            if (n == '$') { advance(); return make(TokenKind::DOLLAR_DOLLAR,"$$",ln,cl); }
            if (n == 'b' && peek(1) == '\'') {
                advance(); advance();
                return make(TokenKind::BIT_WIDTH,"$b'",ln,cl);
            }
            if (n == 'b' && isalpha((unsigned char)peek(1))) {
                // $balloc
                std::string w; w += advance(); w += advance(); // 'b'
                while (!eof() && isalpha((unsigned char)peek())) w += advance();
                if (w == "balloc") return make(TokenKind::DOLLAR_BALLOC,"$balloc",ln,cl);
                return make(TokenKind::DOLLAR,"$",ln,cl);
            }
            if (n == 'a' && isalpha((unsigned char)peek(1))) {
                // $alloc
                std::string w; w += advance(); w += advance(); // 'a'
                while (!eof() && isalpha((unsigned char)peek())) w += advance();
                if (w == "alloc") return make(TokenKind::DOLLAR_ALLOC,"$alloc",ln,cl);
                return make(TokenKind::DOLLAR,"$",ln,cl);
            }
            if (n == 'm') {
                // $move
                std::string w; w += advance(); w += advance(); // 'm'
                while (!eof() && isalpha((unsigned char)peek())) w += advance();
                if (w == "move") return make(TokenKind::DOLLAR_MOVE,"$move",ln,cl);
                return make(TokenKind::DOLLAR,"$",ln,cl);
            }
            if (n == 'c') {
                // $const
                std::string w; w += advance(); w += advance(); // 'c'
                while (!eof() && isalpha((unsigned char)peek())) w += advance();
                if (w == "const") return make(TokenKind::DOLLAR_CONST,"$const",ln,cl);
                return make(TokenKind::DOLLAR,"$",ln,cl);
            }
            return make(TokenKind::DOLLAR,"$",ln,cl);
        case '#':
            if (n == 'e') {
                advance(); std::string w = "e";
                while (!eof() && isalpha((unsigned char)peek())) w += advance();
                if (w == "error") return make(TokenKind::HASH_ERROR,"#error",ln,cl);
            }
            throw std::runtime_error("bad # at line " + std::to_string(ln));
        case ':':
            if (n == ':') { advance(); return make(TokenKind::COLON_COLON,"::",ln,cl); }
            return make(TokenKind::COLON,":",ln,cl);
        case '+':
            if (n == '+') { advance(); return make(TokenKind::INC,"++",ln,cl); }
            return make(TokenKind::PLUS,"+",ln,cl);
        case '-':
            if (n == '-') { advance(); return make(TokenKind::DEC,"--",ln,cl); }
            if (n == '>') {
                advance();
                if (peek() == '&') { advance(); return make(TokenKind::ARROW_AMP,"->&",ln,cl); }
                return make(TokenKind::ARROW,"->",ln,cl);
            }
            return make(TokenKind::MINUS,"-",ln,cl);
        case '*':
            if (n == '*') { advance(); return make(TokenKind::POW_STAR,"**",ln,cl); }
            return make(TokenKind::STAR,"*",ln,cl);
        case '/':
            if (n == '/') { advance(); return make(TokenKind::SLASH_SLASH,"//",ln,cl); }
            return make(TokenKind::SLASH,"/",ln,cl);
        case '\\': return make(TokenKind::BACKSLASH,"\\",ln,cl);
        case '%': return make(TokenKind::PERCENT,"%",ln,cl);
        case '=':
            if (n == '=') { advance(); return make(TokenKind::EQ_EQ,"==",ln,cl); }
            return make(TokenKind::EQ,"=",ln,cl);
        case '!':
            if (n == '=') { advance(); return make(TokenKind::NOT_EQ,"!=",ln,cl); }
            throw std::runtime_error("bad ! at line " + std::to_string(ln));
        case '<':
            if (n == '=') { advance(); return make(TokenKind::LE,"<=",ln,cl); }
            if (n == '<') { advance(); return make(TokenKind::SHL,"<<",ln,cl); }
            return make(TokenKind::LT,"<",ln,cl);
        case '>':
            if (n == '=') { advance(); return make(TokenKind::GE,">=",ln,cl); }
            if (n == '>') { advance(); return make(TokenKind::SHR,">>",ln,cl); }
            return make(TokenKind::GT,">",ln,cl);
        case '^': return make(TokenKind::CARET,"^",ln,cl);
        case '~': return make(TokenKind::TILDE,"~",ln,cl);
        case '&': return make(TokenKind::AMP,"&",ln,cl);
        case '|': return make(TokenKind::PIPE,"|",ln,cl);
        case '?': return make(TokenKind::QUESTION,"?",ln,cl);
    }
    throw std::runtime_error("bad char '" + std::string(1,c) + "' at line " + std::to_string(ln));
}

std::vector<Token> Lexer::tokenize() {
    std::vector<Token> raw;
    while (!eof()) {
        skip_inline_whitespace();
        if (eof()) break;
        char c = peek();
        if (c == '\n') {
            int ln = line, cl = col;
            advance();
            raw.push_back(make(TokenKind::NEWLINE,"\n",ln,cl));
            continue;
        }
        if (isdigit((unsigned char)c)) { raw.push_back(lex_number()); continue; }
        if (isalpha((unsigned char)c) || c == '_') {
            if ((c=='f'||c=='F') && peek(1)=='"') { raw.push_back(lex_fstring()); continue; }
            raw.push_back(lex_ident());
            continue;
        }
        if (c == '"') { raw.push_back(lex_string()); continue; }
        raw.push_back(lex_op());
    }

    // Insert INDENT/DEDENT after each NEWLINE (Python-style)
    std::vector<Token> out;
    std::vector<int> stack = {0};
    for (size_t i = 0; i < raw.size(); ++i) {
        if (raw[i].kind == TokenKind::NEWLINE) {
            size_t j = i + 1;
            while (j < raw.size() && raw[j].kind == TokenKind::NEWLINE) j++;
            if (j >= raw.size()) continue;
            int ni = raw[j].col - 1;
            int cur = stack.back();
            if (ni > cur) {
                out.push_back(raw[i]);
                stack.push_back(ni);
                out.push_back(Token{TokenKind::INDENT,"",raw[i].line,0});
            } else if (ni < cur) {
                out.push_back(raw[i]);
                while (stack.size() > 1 && stack.back() > ni) {
                    stack.pop_back();
                    out.push_back(Token{TokenKind::DEDENT,"",raw[i].line,0});
                }
                if (stack.back() != ni)
                    throw std::runtime_error("inconsistent indentation at line " + std::to_string(raw[i].line));
            } else {
                out.push_back(raw[i]);
            }
        } else {
            out.push_back(raw[i]);
        }
    }
    while (stack.size() > 1) {
        stack.pop_back();
        out.push_back(Token{TokenKind::DEDENT,"",line,0});
    }
    out.push_back(Token{TokenKind::EOF_TOK,"",line,0});
    return out;
}
