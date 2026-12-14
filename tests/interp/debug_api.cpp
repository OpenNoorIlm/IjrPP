// ============================================================
//  Host test for the interpreter's debugger surface: a pause hook
//  inspects the call stack, a frame's locals and evaluates an
//  expression in a frame - all through the public Interpreter API
//  (the environment itself stays private).
// ============================================================
#include "interp/interp.hpp"
#include "lexer/lexer.hpp"
#include "parser/parser.hpp"

#include <cstdio>
#include <memory>
#include <string>
#include <vector>

static int failures = 0;

static void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++failures;
}

static bool contains(const std::string& hay, const std::string& needle) {
    return hay.find(needle) != std::string::npos;
}

int main() {
    // line 3 is `int y = x + 1`
    const char* src =
        "func inner(int(n)) -> int:\n"      // 1
        "    int x = n * 10\n"              // 2
        "    int y = x + 1\n"               // 3
        "    return y\n"                   // 4
        "\n"                               // 5
        "func outer(int(n)) -> int:\n"      // 6
        "    int r = inner(n)\n"            // 7
        "    return r\n"                   // 8
        "\n"                               // 9
        "func main() -> int:\n"             // 10
        "    return outer(2)\n";            // 11

    Lexer lex(src);
    Parser parser(lex.tokenize());
    auto prog = parser.parse_program();

    Ijr::Interpreter interp;
    interp.setSourceName("debug_test.ijr");

    bool inspected = false;
    int hook_lines = 0;
    std::vector<Ijr::FrameInfo> stack;
    std::vector<Ijr::FrameValue> locals0, locals1;
    Ijr::EvalResult eval0, eval1, eval_bad;

    interp.setPauseHook([&](const Ijr::FrameInfo& fi) {
        ++hook_lines;
        if (fi.line != 3 || inspected) return;
        inspected = true;
        stack = interp.callStack();
        locals0 = interp.frameLocals(0);   // inner
        locals1 = interp.frameLocals(1);   // outer
        eval0 = interp.evalInFrame(0, "x + n");
        eval1 = interp.evalInFrame(1, "n * 3");
        eval_bad = interp.evalInFrame(0, "nope + 1");
    });

    int rc = interp.run(*prog);
    check(rc == 21, "the program ran to its value");
    check(inspected, "the pause hook fired at the target line");
    check(hook_lines >= 3, "the hook fires once per new source line");

    check(stack.size() == 3, "the stack has inner, outer and main");
    if (stack.size() == 3) {
        check(stack[0].function == "inner" && stack[0].index == 0, "innermost frame is inner");
        check(stack[0].line == 3, "innermost frame reports line 3");
        check(stack[0].file == "debug_test.ijr", "frame reports the source name");
        check(stack[1].function == "outer", "second frame is outer");
        check(stack[2].function == "main", "third frame is main");
    }

    auto find = [](const std::vector<Ijr::FrameValue>& vs, const std::string& name) -> std::string {
        for (auto& v : vs) if (v.name == name) return v.text;
        return "<missing>";
    };
    check(find(locals0, "n") == "2", "inner's n is 2");
    check(find(locals0, "x") == "20", "inner's x is 20");
    check(find(locals0, "y") == "<missing>", "y is not declared yet");
    check(find(locals1, "n") == "2", "outer's n is 2");

    check(eval0.ok && eval0.text == "22" && eval0.type == "int", "eval in inner: x + n");
    check(eval0.value.kind == Ijr::HostValue::Kind::Int && eval0.value.i == 22,
          "the eval result carries a HostValue");
    check(eval1.ok && eval1.text == "6", "eval in outer: n * 3");
    check(!eval_bad.ok && contains(eval_bad.error, "nope"), "eval errors are reported");

    check(interp.callStack().empty(), "the stack is empty once the program returned");

    if (failures) {
        std::printf("%d check(s) FAILED\n", failures);
        return 1;
    }
    std::printf("DEBUG API OK\n");
    return 0;
}
