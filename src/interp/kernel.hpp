#pragma once
// ============================================================
//  Ijr++ notebook kernel - the runtime behind `ijr-interpreter --kernel`.
//
//  One Kernel owns ONE persistent interpreter session:
//    - cells run in order and share declarations,
//    - imports inside cells resolve like a file program's,
//    - execution counts are tracked,
//    - errors are returned, never thrown out (the session lives on),
//    - a cell that never returns is aborted at its deadline,
//    - restart() clears the session.
//
//  serve() speaks a tiny length-prefixed protocol over stdin/stdout
//  (no network, no ZMQ):
//
//      READY 1 <pid>                            (written once at startup)
//      EXEC <id> <main|normal> <len>\n<len bytes of source>
//      RESTART <id>
//      QUIT
//
//  and answers each request with
//
//      OUTPUT <id> <len>\n<len bytes>            (zero or more, as it runs)
//      RESULT <id> <count> <ok|error> <len>\n<len bytes>\nEND\n
//
//  OUTPUT carries captured stdout as the cell produces it; the client can
//  show it while the cell runs, then replace it with the RESULT.
//
//  notebook/kernel.ijr is the client half; notebook/kernel.json is the
//  kernelspec (language + display name, like Jupyter's kernel definition).
// ============================================================
#include "interp.hpp"

#include <string>
#include <vector>

namespace Ijr {

class Kernel {
public:
    // `modulePaths` are extra roots for cell imports (like --module-path);
    // IJR_MODULE_PATH in the environment is appended to them.
    explicit Kernel(Program& base, std::vector<std::string> modulePaths = {});

    // Run one cell in the shared session (never throws for cell errors).
    // `requestId` is the protocol id used for its OUTPUT/RESULT messages.
    CellResult exec(const std::string& code, CellKind kind, int requestId = 0);
    // Drop every declaration and start again from the base program.
    void restart();

    // Read requests from stdin until QUIT/EOF and answer on stdout.
    int serve();

private:
    Interpreter interp_;
    int timeoutMs_ = 60000;   // IJR_CELL_TIMEOUT_MS overrides; 0 disables
};

} // namespace Ijr
