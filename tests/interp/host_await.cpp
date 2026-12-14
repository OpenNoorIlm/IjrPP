// ============================================================
//  Host integration test for the interpreter's await: a C++ host
//  creates awaitables, completes them from its event loop while
//  the Ijr program is suspended, and the values flow back.
// ============================================================
#include "interp/interp.hpp"
#include "lexer/lexer.hpp"
#include "parser/parser.hpp"

#include <cstdio>
#include <memory>

static int failures = 0;

static void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++failures;
}

int main() {
    const char* src =
        "func double(int(x)) -> int:\n"
        "    int v = await ready\n"
        "    return v * x\n"
        "func main() -> int:\n"
        "    int x = await ready\n"
        "    if x != 42: return 1\n"
        "    int y = await later\n"
        "    if y != 7: return 2\n"
        "    if double(2) != 84: return 3\n"
        "    return 0\n";

    Ijr::Interpreter interp;
    Ijr::HostAwaitable ready = interp.create_host_awaitable("ready");
    Ijr::HostAwaitable later = interp.create_host_awaitable("later");
    check(!ready.ready(), "host awaitable starts pending");

    int turns = 0;
    interp.add_host_source([&] {
        ++turns;
        if (turns == 2) ready.complete(42);
        if (turns == 4) later.complete(Ijr::HostValue(7));
    });

    Lexer lex(src);
    Parser parser(lex.tokenize());
    auto prog = parser.parse_program();
    int rc = interp.run(*prog);
    check(rc == 0, "host-completed awaits resume the program");
    check(ready.ready() && later.ready(), "host awaitables report completion");
    check(turns == 4, "the host source ran each turn (4 await turns)");

    if (failures) {
        std::printf("%d check(s) FAILED\n", failures);
        return 1;
    }
    std::printf("HOST AWAIT OK\n");
    return 0;
}
