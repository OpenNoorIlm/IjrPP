#pragma once
#include "token.hpp"
#include <vector>
#include <string>

class Lexer {
public:
    explicit Lexer(std::string source);
    std::vector<Token> tokenize();
private:
    std::string src;
    size_t pos = 0;
    int line = 1;
    int col = 1;

    char peek(int ahead = 0) const;
    char advance();
    bool eof() const;

    void skip_inline_whitespace();
    Token make(TokenKind k, std::string t, int ln, int cl);
    Token lex_number();
    Token lex_ident();
    Token lex_string();
    Token lex_fstring();
    Token lex_op();
};
