// ============================================================
//  Host integration test for cooperative await: the host owns the
//  event loop. runCooperative() starts the program on a fiber that
//  the Interpreter keeps alive, and stepAwait() advances it across
//  several calls while the host completes awaitables in between.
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

static std::unique_ptr<Ijr::Program> parse(const char* src) {
    Lexer lex(src);
    Parser parser(lex.tokenize());
    return parser.parse_program();
}

int main() {
    // ---- the host polls a source across several stepAwait() calls ----
    const char* src =
        "func main() -> int:\n"
        "    int x = await later\n"
        "    if x != 42: return 1\n"
        "    int y = await later2\n"
        "    if y != 7: return 2\n"
        "    return 0\n";

    Ijr::Interpreter interp;
    Ijr::HostAwaitable later = interp.create_host_awaitable("later");
    Ijr::HostAwaitable later2 = interp.create_host_awaitable("later2");
    check(!later.ready() && !later2.ready(), "host awaitables start pending");

    int turns = 0;
    interp.add_host_source([&] {
        ++turns;
        if (turns == 2) later.complete(42);
        if (turns == 5) later2.complete(Ijr::HostValue(7));
    });

    auto prog = parse(src);
    Ijr::AwaitStep st = interp.runCooperative(*prog);
    check(st == Ijr::AwaitStep::NotReady, "the program suspends at its first await");
    check(turns == 0, "starting the program does not poll the host source");

    int steps = 0;
    while (st == Ijr::AwaitStep::NotReady && steps < 20) {
        if (turns == 1) check(!later.ready(), "still pending after one turn");
        ++steps;
        st = interp.stepAwait();
        if (turns == 2) check(later.ready(), "the value completed in between is visible");
    }
    check(st == Ijr::AwaitStep::Completed, "the program completes across steps");
    check(interp.exitCode() == 0, "exit code is main's result");
    check(turns == 5, "the host source ran once per stepAwait() (5 turns)");
    check(interp.errorMessage().empty(), "no error");

    // ---- resume() after the host completes the handle itself ----
    const char* src2 =
        "func main() -> int:\n"
        "    int x = await gate\n"
        "    return x == 9 ? 0 : 3\n";
    Ijr::HostAwaitable gate = interp.create_host_awaitable("gate");
    auto prog2 = parse(src2);
    st = interp.runCooperative(*prog2);
    check(st == Ijr::AwaitStep::NotReady, "second program suspends too");
    gate.complete(Ijr::HostValue(9));
    st = interp.resume();
    check(st == Ijr::AwaitStep::Completed, "resume() finishes once the host completed the handle");
    check(interp.exitCode() == 0, "second exit code");

    // ---- a program without await completes immediately ----
    auto prog3 = parse("func main() -> int:\n    return 4\n");
    st = interp.runCooperative(*prog3);
    check(st == Ijr::AwaitStep::Completed, "no-await program completes at once");
    check(interp.exitCode() == 4, "no-await exit code");

    if (failures) {
        std::printf("%d check(s) FAILED\n", failures);
        return 1;
    }
    std::printf("COOP AWAIT OK\n");
    return 0;
}
