// ============================================================
//  Embedding API self test: a valid program, a runtime error,
//  a parse error, and reuse after errors. Nothing may crash.
// ============================================================
#include "ijr_embed.h"

#include <cstdio>
#include <cstring>

static int failures = 0;

static void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++failures;
}

int main() {
    IjrEmbed* ctx = ijr_embed_new();
    check(ctx != nullptr, "ijr_embed_new returns a context");
    check(IJR_RUNTIME_ABI >= 1 && ijr_embed_runtime_abi() == IJR_RUNTIME_ABI,
          "the runtime ABI version is exposed");

    const char* good =
        "func main() -> int:\n"
        "    printl(\"hello from embedded Ijr++\")\n"
        "    return 0\n";
    int rc = ijr_embed_run(ctx, good, "good.ijr");
    check(rc == 0, "valid program returns 0");
    check(ijr_embed_last_error(ctx)[0] == '\0', "valid program leaves last_error empty");

    const char* runtime_bad =
        "func main() -> int:\n"
        "    int x = 10 / 0\n"
        "    return x\n";
    rc = ijr_embed_run(ctx, runtime_bad, "runtime_bad.ijr");
    check(rc != 0, "runtime error returns nonzero");
    const char* rerr = ijr_embed_last_error(ctx);
    check(std::strlen(rerr) > 0, "runtime error sets last_error");
    check(std::strstr(rerr, "division by zero") != nullptr, "runtime error keeps the interpreter message");
    check(std::strstr(rerr, "runtime_bad.ijr") != nullptr, "runtime error names the file");
    std::printf("     last_error: %s\n", rerr);

    const char* parse_bad =
        "func main() -> int\n"
        "    return 0\n";
    rc = ijr_embed_run(ctx, parse_bad, "parse_bad.ijr");
    check(rc != 0, "parse error returns nonzero");
    const char* perr = ijr_embed_last_error(ctx);
    check(std::strlen(perr) > 0, "parse error sets last_error");
    check(std::strstr(perr, "parse_bad.ijr") != nullptr, "parse error names the file");
    std::printf("     last_error: %s\n", perr);

    // Errors must leave the context usable and last_error must reset.
    rc = ijr_embed_run(ctx, good, "good.ijr");
    check(rc == 0 && ijr_embed_last_error(ctx)[0] == '\0', "context is reusable after errors");

    // Hostile input from a host application must not crash either.
    check(ijr_embed_run(ctx, nullptr, "null.ijr") != 0, "NULL source returns nonzero");
    check(ijr_embed_run(nullptr, good, "null.ijr") != 0, "NULL context returns nonzero");
    check(ijr_embed_last_error(nullptr)[0] == '\0', "last_error(NULL) is empty");

    ijr_embed_free(ctx);
    ijr_embed_free(nullptr);
    check(true, "ijr_embed_free does not crash");

    if (failures) {
        std::printf("%d check(s) FAILED\n", failures);
        return 1;
    }
    std::printf("ALL EMBED TESTS PASSED\n");
    return 0;
}
