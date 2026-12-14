// ============================================================
//  Ijr++ notebook kernel - implementation (see kernel.hpp).
//  The protocol is deliberately plain: a header line with a byte
//  length, then exactly that many bytes. That keeps cell source
//  and output containing newlines (or even "END") intact.
// ============================================================
#include "kernel.hpp"

#include <iostream>
#include <sstream>
#include <string>

namespace Ijr {

namespace {

void writeResult(int id, const CellResult& r) {
    const std::string& payload = r.ok ? r.output : r.error;
    std::cout << "RESULT " << id << " " << r.count << " "
              << (r.ok ? "ok" : "error") << " " << payload.size() << "\n";
    std::cout.write(payload.data(), (std::streamsize)payload.size());
    std::cout << "\nEND\n";
    std::cout.flush();
}

} // namespace

Kernel::Kernel(Program& base) {
    interp_.startSession(base);
}

CellResult Kernel::exec(const std::string& code, CellKind kind) {
    return interp_.execCell(code, kind);
}

void Kernel::restart() {
    interp_.restartSession();
}

int Kernel::serve() {
    // The client waits for this line before sending the first request: a
    // missing interpreter or a broken pipe is reported right away instead
    // of showing up as a timeout.
    std::cout << "READY 1\n";
    std::cout.flush();
    std::string line;
    while (std::getline(std::cin, line)) {
        std::istringstream hs(line);
        std::string cmd;
        hs >> cmd;
        if (cmd == "EXEC") {
            int id = 0;
            std::string kind;
            size_t len = 0;
            hs >> id >> kind >> len;
            std::string code(len, '\0');
            if (len > 0 && !std::cin.read(&code[0], (std::streamsize)len)) break;
            CellKind k = (kind == "main") ? CellKind::Main : CellKind::Normal;
            writeResult(id, exec(code, k));
        } else if (cmd == "RESTART") {
            int id = 0;
            hs >> id;
            restart();
            CellResult r;
            r.count = 0;
            r.output = "kernel restarted - all declarations cleared";
            writeResult(id, r);
        } else if (cmd == "QUIT") {
            break;
        }
        // Blank lines and unknown commands are ignored.
    }
    return 0;
}

} // namespace Ijr
