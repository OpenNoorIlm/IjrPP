// ============================================================
//  Host integration test for callInRun(): a host that owns a
//  long-lived cooperative run can call functions in it repeatedly
//  without the re-indexing (and fiber setup) runCooperative does
//  per call. The test times both patterns for 1000 calls.
// ============================================================
#include "interp/interp.hpp"
#include "lexer/lexer.hpp"
#include "parser/parser.hpp"

#include <chrono>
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

using Clock = std::chrono::steady_clock;
static double ms_since(Clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
}

int main() {
    Ijr::Interpreter interp;

    // Each runCooperative() call re-indexes the program and puts main on a
    // fresh 512 KiB fiber - the per-call cost callInRun() avoids.
    auto pcall = parse("class State:\n"
                       "    Public static int counter = 0\n"
                       "func work() -> int:\n"
                       "    State::counter = State::counter + 1\n"
                       "    return State::counter\n"
                       "func main() -> int:\n"
                       "    return work()\n");

    // A long-lived run: main parks on a host awaitable, so the run stays
    // alive (with its globals) while the host makes calls into it.
    auto plive = parse("class State:\n"
                       "    Public static int counter = 0\n"
                       "func work() -> int:\n"
                       "    State::counter = State::counter + 1\n"
                       "    return State::counter\n"
                       "func echo(str(s)) -> int:\n"
                       "    return s.size()\n"
                       "func main() -> int:\n"
                       "    await gate\n"
                       "    return 0\n");

    const int N = 1000;

    // ---- baseline: one runCooperative per call ----
    auto t0 = Clock::now();
    int last = 0;
    for (int i = 0; i < N; ++i) {
        Ijr::CoopRun r = interp.runCooperative(*pcall);
        while (r.step() != Ijr::AwaitStep::Completed) {}
        last = r.exitCode();
        r.close();
    }
    double slow = ms_since(t0);
    check(last == N, "runCooperative call ran work() N times");
    int before = last;

    // ---- callInRun: one live run, N calls, no re-indexing ----
    Ijr::CoopRun base = interp.runCooperative(*plive);
    Ijr::HostAwaitable gate = base.bindAwaitable("gate");
    check(base.step() == Ijr::AwaitStep::NotReady, "the long-lived run parks on its awaitable");

    auto t1 = Clock::now();
    int lastCall = 0;
    bool allDone = true;
    for (int i = 0; i < N; ++i) {
        Ijr::CoopRun c = interp.callInRun(base, "work");
        // work() cannot await, so the call is already complete.
        allDone = allDone && c.status() == Ijr::AwaitStep::Completed;
        lastCall = c.exitCode();
        c.close();
    }
    double fast = ms_since(t1);
    check(allDone, "a non-awaiting call is complete when callInRun returns");
    check(lastCall == before + N, "the calls share one environment (counter grew by N)");

    // An unknown function reports through the run instead of throwing.
    Ijr::CoopRun bad = interp.callInRun(base, "no_such_function");
    check(bad.status() == Ijr::AwaitStep::Completed && !bad.errorMessage().empty(),
          "an unknown function reports an error run");
    bad.close();

    Ijr::CoopRun echo = interp.callInRun(base, "echo", {"hello"});
    check(echo.exitCode() == 5, "string arguments reach the function");
    echo.close();

    base.close();
    (void)gate;

    std::printf("runCooperative x%d: %.1f ms\ncallInRun      x%d: %.1f ms\nspeedup: %.1fx\n",
                N, slow, N, fast, fast > 0 ? slow / fast : 0.0);
    check(fast < slow, "callInRun is faster than a fresh runCooperative per call");
    std::printf(failures ? "CALL-IN-RUN TESTS FAILED\n" : "CALL-IN-RUN TESTS PASSED\n");
    return failures ? 1 : 0;
}
