#pragma once
// ============================================================
//  Ijr++ notebook kernel - the runtime behind `ijr-interpreter --kernel`.
//
//  One Kernel owns ONE persistent interpreter session:
//    - cells run in order and share declarations,
//    - execution counts are tracked,
//    - errors are returned, never thrown out (the session lives on),
//    - restart() clears the session.
//
//  serve() speaks a tiny length-prefixed protocol over stdin/stdout
//  (no network, no ZMQ):
//
//      READY 1                                  (written once at startup)
//      EXEC <id> <main|normal> <len>\n<len bytes of source>
//      RESTART <id>
//      QUIT
//
//  and answers each request with
//
//      RESULT <id> <count> <ok|error> <len>\n<len bytes>\nEND\n
//
//  notebook/kernel.ijr is the client half; notebook/kernel.json is the
//  kernelspec (language + display name, like Jupyter's kernel definition).
// ============================================================
#include "interp.hpp"

#include <string>

namespace Ijr {

class Kernel {
public:
    explicit Kernel(Program& base);

    // Run one cell in the shared session (never throws for cell errors).
    CellResult exec(const std::string& code, CellKind kind);
    // Drop every declaration and start again from the base program.
    void restart();

    // Read requests from stdin until QUIT/EOF and answer on stdout.
    int serve();

private:
    Interpreter interp_;
};

} // namespace Ijr
