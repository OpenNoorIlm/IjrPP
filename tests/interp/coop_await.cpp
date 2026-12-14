// ============================================================
//  Host integration test for cooperative await: the host owns the
//  event loop. runCooperative() creates a run on a fiber that the
//  Interpreter keeps alive; step()/resume() advance it across host
//  calls. Several runs can be interleaved, each with its own Ijr
//  globals and host awaitables.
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
    Ijr::Interpreter interp;

    // ---- two interleaved runs, each with its own "gate" awaitable ----
    // Both programs bind the same Ijr name. If bindings were global, the
    // second would overwrite the first and completing one would affect both.
    auto pa = parse("func main() -> int:\n    return await gate\n");
    auto pb = parse("func main() -> int:\n    int x = await gate\n    return x + 10\n");
    Ijr::CoopRun ra = interp.runCooperative(*pa);
    Ijr::CoopRun rb = interp.runCooperative(*pb);
    check(ra.valid() && rb.valid() && ra.id() != rb.id(), "two runs get distinct handles");
    Ijr::HostAwaitable ga = ra.bindAwaitable("gate");
    Ijr::HostAwaitable gb = rb.bindAwaitable("gate");

    check(ra.status() == Ijr::AwaitStep::NotReady, "a new run has not started yet");
    check(ra.step() == Ijr::AwaitStep::NotReady, "run A suspends at its await");
    check(rb.step() == Ijr::AwaitStep::NotReady, "run B suspends at its await");

    ga.complete(Ijr::HostValue(1));
    check(ra.resume() == Ijr::AwaitStep::Completed, "run A completes when its awaitable does");
    check(ra.exitCode() == 1, "run A saw its own value");
    check(rb.status() == Ijr::AwaitStep::NotReady, "run B is untouched by run A's awaitable");

    gb.complete(Ijr::HostValue(2));
    check(rb.resume() == Ijr::AwaitStep::Completed, "run B completes when its awaitable does");
    check(rb.exitCode() == 12, "run B saw its own value");
    check(ra.errorMessage().empty() && rb.errorMessage().empty(), "no errors");

    // ---- a run can be closed while suspended ----
    Ijr::CoopRun rc = interp.runCooperative(*pa);
    Ijr::HostAwaitable gc = rc.bindAwaitable("gate");
    check(rc.step() == Ijr::AwaitStep::NotReady, "third run suspends");
    rc.close();
    check(!rc.valid(), "close() invalidates the handle");

    // ---- the host polls a source across several steps ----
    const char* src =
        "func main() -> int:\n"
        "    int x = await later\n"
        "    if x != 42: return 1\n"
        "    int y = await later2\n"
        "    if y != 7: return 2\n"
        "    return 0\n";
    int turns = 0;
    Ijr::HostAwaitable later, later2;
    interp.add_host_source([&] {
        ++turns;
        if (turns == 2) later.complete(42);
        if (turns == 5) later2.complete(Ijr::HostValue(7));
    });
    auto ps = parse(src);   // the run keeps pointers into the program: keep it alive
    Ijr::CoopRun rs = interp.runCooperative(*ps);
    later = rs.bindAwaitable("later");
    later2 = rs.bindAwaitable("later2");
    check(turns == 0, "creating a run does not poll the host source");
    Ijr::AwaitStep st = rs.step();
    check(st == Ijr::AwaitStep::NotReady, "the program suspends at its first await");
    int steps = 0;
    while (st == Ijr::AwaitStep::NotReady && steps < 20) {
        if (turns == 1) check(!later.ready(), "still pending after one turn");
        ++steps;
        st = rs.step();
        if (turns == 2) check(later.ready(), "the value completed in between is visible");
    }
    check(st == Ijr::AwaitStep::Completed, "the program completes across steps");
    check(rs.exitCode() == 0, "exit code is main's result");
    check(turns == 5, "the host source ran once per step() (5 turns)");

    // ---- global bindings can be released ----
    interp.create_host_awaitable("global_gate");
    check(interp.release_host_awaitable("global_gate"), "a global awaitable binding is released");
    check(!interp.release_host_awaitable("global_gate"), "releasing it again is a no-op");

    // ---- a program without await completes on its first step ----
    auto pn = parse("func main() -> int:\n    return 4\n");
    Ijr::CoopRun rn = interp.runCooperative(*pn);
    check(rn.step() == Ijr::AwaitStep::Completed, "no-await program completes at once");
    check(rn.exitCode() == 4, "no-await exit code");

    if (failures) {
        std::printf("%d check(s) FAILED\n", failures);
        return 1;
    }
    std::printf("COOP AWAIT OK\n");
    return 0;
}
