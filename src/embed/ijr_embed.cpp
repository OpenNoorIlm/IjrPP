// ============================================================
//  Ijr++ embedding API - the C ABI from ijr_embed.h.
//  Wraps lexer + parser + Interpreter so a host can run Ijr
//  source at runtime, with errors reported instead of thrown.
// ============================================================
#include "ijr_embed.h"

#include "lexer/lexer.hpp"
#include "parser/parser.hpp"
#include "interp/interp.hpp"

#include <exception>
#include <iostream>
#include <sstream>
#include <string>

struct IjrEmbed {
    std::string last_error;
};

namespace {

std::string trim(std::string s) {
    size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

std::string with_location(const char* filename, const std::string& msg) {
    if (!filename || !*filename) return msg;
    return std::string(filename) + ": " + msg;
}

// The interpreter prints runtime errors on stderr and returns an exit code.
// Capture that text so the embed API can hand it back through last_error().
class StderrCapture {
public:
    StderrCapture() : old_(std::cerr.rdbuf(buf_.rdbuf())) {}
    ~StderrCapture() { std::cerr.rdbuf(old_); }
    std::string str() { return buf_.str(); }

private:
    std::ostringstream buf_;
    std::streambuf* old_;
};

} // namespace

extern "C" {

IjrEmbed* ijr_embed_new(void) {
    try {
        return new IjrEmbed();
    } catch (...) {
        return nullptr;
    }
}

int ijr_embed_runtime_abi(void) {
    return IJR_RUNTIME_ABI;
}

int ijr_embed_run(IjrEmbed* ctx, const char* source, const char* filename) {
    if (!ctx) return 1;
    ctx->last_error.clear();
    if (!source) {
        ctx->last_error = "null source";
        return 1;
    }

    try {
        Lexer lex(source);
        Parser parser(lex.tokenize());
        std::unique_ptr<Ijr::Program> prog = parser.parse_program();

        Ijr::Interpreter interp;
        int rc = 0;
        std::string captured;
        {
            StderrCapture cap;
            rc = interp.run(*prog);
            captured = trim(cap.str());
        }
        if (!captured.empty()) {
            ctx->last_error = with_location(filename, captured);
            return rc != 0 ? rc : 1;
        }
        return rc;
    } catch (const std::exception& e) {
        ctx->last_error = with_location(filename, e.what());
        return 1;
    } catch (...) {
        ctx->last_error = with_location(filename, "unknown error");
        return 1;
    }
}

const char* ijr_embed_last_error(IjrEmbed* ctx) {
    return ctx ? ctx->last_error.c_str() : "";
}

void ijr_embed_free(IjrEmbed* ctx) {
    delete ctx;
}

} // extern "C"
