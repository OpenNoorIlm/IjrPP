// ============================================================
//  Ijr++ notebook kernel - implementation (see kernel.hpp).
//  The protocol is deliberately plain: a header line with a byte
//  length, then exactly that many bytes. That keeps cell source
//  and output containing newlines (or even "END") intact.
// ============================================================
#include "kernel.hpp"
#include "module/module.hpp"

#include <csignal>
#include <cstdlib>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#ifdef _WIN32
#include <process.h>
#define IJR_KERNEL_GETPID _getpid
#else
#include <unistd.h>
#define IJR_KERNEL_GETPID getpid
#endif

namespace Ijr {

namespace {

// SIGINT (the notebook's Stop button) asks the running cell to stop at its
// next statement or loop iteration. A flag keeps the handler minimal.
volatile sig_atomic_t g_interrupt = 0;

void onInterrupt(int) { g_interrupt = 1; }

void writeResult(int id, const CellResult& r) {
    const std::string& payload = r.ok ? r.output : r.error;
    std::cout << "RESULT " << id << " " << r.count << " "
              << (r.ok ? "ok" : "error") << " " << payload.size() << "\n";
    std::cout.write(payload.data(), (std::streamsize)payload.size());
    std::cout << "\nEND\n";
    std::cout.flush();
}

// IJR_MODULE_PATH is a list of extra module roots, ':' separated (';' on
// Windows) - the notebook's equivalent of repeated --module-path flags.
std::vector<std::string> envModulePaths() {
    std::vector<std::string> out;
    const char* raw = std::getenv("IJR_MODULE_PATH");
    if (!raw || !*raw) return out;
    std::string s(raw);
    size_t b = 0;
    while (b <= s.size()) {
        size_t e = s.find_first_of(":;", b);
        if (e == std::string::npos) e = s.size();
        if (e > b) out.push_back(s.substr(b, e - b));
        b = e + 1;
    }
    return out;
}

int envCellTimeout() {
    const char* raw = std::getenv("IJR_CELL_TIMEOUT_MS");
    if (!raw || !*raw) return 60000;
    return std::atoi(raw);
}

} // namespace

Kernel::Kernel(Program& base, std::vector<std::string> modulePaths) {
    for (auto& p : envModulePaths()) modulePaths.push_back(p);
    interp_.setModuleLoader(
        [](Program& p, const std::string& dir, const std::vector<std::string>& paths) {
            ModuleLoader().load(p, dir, paths);
        });
    interp_.setModulePaths(modulePaths);
    interp_.setInterruptCheck([]() {
        if (g_interrupt) {
            g_interrupt = 0;
            return true;
        }
        return false;
    });
    interp_.startSession(base);
    timeoutMs_ = envCellTimeout();
}

CellResult Kernel::exec(const std::string& code, CellKind kind, int requestId) {
    // The interpreter redirects std::cout while the cell runs; keep the real
    // stream so streamed OUTPUT messages bypass that capture.
    std::streambuf* realOut = std::cout.rdbuf();
    auto emit = [realOut, requestId](const std::string& chunk) {
        if (!realOut || chunk.empty()) return;
        std::string header = "OUTPUT " + std::to_string(requestId) + " " +
                             std::to_string(chunk.size()) + "\n";
        realOut->sputn(header.data(), (std::streamsize)header.size());
        realOut->sputn(chunk.data(), (std::streamsize)chunk.size());
        realOut->pubsync();
    };
    return interp_.execCell(code, kind, timeoutMs_, emit);
}

void Kernel::restart() {
    interp_.restartSession();
}

int Kernel::serve() {
    // The notebook's Stop button sends SIGINT: interrupt the cell, not us.
    std::signal(SIGINT, onInterrupt);
    // The client waits for this line before sending the first request: a
    // missing interpreter or a broken pipe is reported right away instead
    // of showing up as a timeout. The pid lets the client kill a wedged
    // kernel instead of blocking in pclose().
    std::cout << "READY 1 " << (long)IJR_KERNEL_GETPID() << "\n";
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
            g_interrupt = 0;   // a Stop pressed while idle is not for this cell
            writeResult(id, exec(code, k, id));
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
