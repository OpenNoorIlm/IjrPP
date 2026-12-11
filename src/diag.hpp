#pragma once
// Structured compiler diagnostic: a message (for beginners) plus an optional
// hint (what to do) and a source location (for the caret excerpt).
#include <stdexcept>
#include <string>

namespace Ijr {

struct Diagnostic : std::runtime_error {
    int line = 0;
    int col  = 0;
    std::string hint;
    Diagnostic(std::string msg, int line = 0, int col = 0, std::string hint = "")
        : std::runtime_error(std::move(msg)), line(line), col(col), hint(std::move(hint)) {}
};

} // namespace Ijr
