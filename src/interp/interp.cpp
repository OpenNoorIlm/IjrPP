// ============================================================
//  Ijr++ tree-walking interpreter - the engine behind
//  `ijr-interpreter --run` and `ijr-interpreter --repl`.
//  It is meant for fast debugging before a release build:
//  no C++ compiler is invoked, so small programs start in
//  milliseconds instead of seconds.
// ============================================================
#include "interp.hpp"
#include "diag.hpp"
#include "lexer/lexer.hpp"
#include "parser/parser.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <exception>
#include <ucontext.h>   // stackful suspension for await (POSIX; the project is Linux/unix)
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <unistd.h>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>
#include <type_traits>

namespace {

using namespace Ijr;

// Exact-type downcast for the flat Expr/Stmt hierarchies: one typeid compare
// plus a static_cast, instead of dynamic_cast's RTTI walk. Dispatch happens
// millions of times per run, so this is the interpreter's hottest helper.
// Only use it where an exact type match is what the dynamic_cast meant (the
// node is a leaf, or derived kinds are checked first).
template <class T, class B>
auto as(B* p) -> std::conditional_t<std::is_const_v<B>, const T, T>* {
    using R = std::conditional_t<std::is_const_v<B>, const T, T>;
    if (!p) return nullptr;
    return typeid(*p) == typeid(T) ? static_cast<R*>(p) : nullptr;
}

// ---------------------------------------------------------------- values

enum class VK { Null, Int, Float, Bool, Str, Char, Array, Object, Func, Error, Ref, Await };

struct Env;
struct Object;
struct FuncVal;
struct Value;
struct AwaitState;
using Cell = std::shared_ptr<Value>;

// Everything a value can carry besides its tag, scalar payload and string.
// Most values (int, float, bool, char, string) never allocate it, so the
// common Value copy stays small; the handful of compound kinds share one.
struct ValuePayload {
    std::string s;
    std::shared_ptr<std::vector<Value>> arr;
    std::shared_ptr<Object> obj;
    std::shared_ptr<FuncVal> fn;
    Cell ref;   // VK::Ref: a pointer to a variable cell (&x)
    std::shared_ptr<AwaitState> aw;   // VK::Await: handle to a later completion
};

struct Value {
    VK k = VK::Null;
    // This value is a pointer (or reference) to its payload, not the payload
    // itself: storing it into another location copies the address, so the two
    // locations keep aliasing the same object. Set wherever a value is stored
    // in a pointer-typed spot (declaration, parameter, field, element, return)
    // and cleared by dereference. Values that are not pointers never carry it.
    bool ptr = false;
    bool b = false;
    long long i = 0;
    double f = 0;
    // Compound payload, allocated on first use. A copy shares it, exactly as
    // the members it holds were shared before; scalars leave it null, which is
    // what keeps their copies cheap.
    std::shared_ptr<ValuePayload> p;
    ValuePayload& payload() {
        if (!p) p = std::make_shared<ValuePayload>();
        return *p;
    }
    const ValuePayload& payload() const {
        static const ValuePayload empty;
        return p ? *p : empty;
    }
    // The string is shared with copies like the rest of the payload, but a
    // string is a value: a write through one copy must not be seen by the
    // other, so the non-const accessor detaches (copy-on-write) when shared.
    std::string& s() {
        if (!p) p = std::make_shared<ValuePayload>();
        else if (p.use_count() > 1) p = std::make_shared<ValuePayload>(*p);
        return p->s;
    }
    const std::string& s() const {
        static const std::string empty;
        return p ? p->s : empty;
    }
    std::shared_ptr<std::vector<Value>>& arr() { return payload().arr; }
    const std::shared_ptr<std::vector<Value>>& arr() const { return payload().arr; }
    std::shared_ptr<Object>& obj() { return payload().obj; }
    const std::shared_ptr<Object>& obj() const { return payload().obj; }
    std::shared_ptr<FuncVal>& fn() { return payload().fn; }
    const std::shared_ptr<FuncVal>& fn() const { return payload().fn; }
    Cell& ref() { return payload().ref; }
    const Cell& ref() const { return payload().ref; }
    std::shared_ptr<AwaitState>& aw() { return payload().aw; }
    const std::shared_ptr<AwaitState>& aw() const { return payload().aw; }
    // Note: a VK::Ref produced by &a[i] also sets arr (the array) and i (the
    // element index) - both unused for other Ref values - so pointer
    // arithmetic (p + 1, p[1], p - q) can reach the sibling elements.
};

// A scope's name -> cell table. Scopes are small (a function frame holds its
// parameters, locals and loop variables; a constructor's holds the fields),
// and lookup happens millions of times per run, so this is a flat vector
// searched linearly instead of a hash table: no per-lookup string hash, no
// bucket indirection, and one contiguous allocation per scope. It exposes the
// map-like surface the interpreter uses (find/end, operator[], emplace,
// erase, iteration), so callers read the same as before.
struct VarTable {
    using Entry = std::pair<std::string, Cell>;
    std::vector<Entry> v;
    using iterator = Entry*;
    using const_iterator = const Entry*;

    iterator begin() { return v.empty() ? nullptr : v.data(); }
    iterator end() { return v.empty() ? nullptr : v.data() + v.size(); }
    const_iterator begin() const { return v.empty() ? nullptr : v.data(); }
    const_iterator end() const { return v.empty() ? nullptr : v.data() + v.size(); }
    size_t size() const { return v.size(); }
    bool empty() const { return v.empty(); }
    void clear() { v.clear(); }

    iterator find(const std::string& n) {
        for (auto& e : v) if (e.first == n) return &e;
        return end();
    }
    const_iterator find(const std::string& n) const {
        for (auto& e : v) if (e.first == n) return &e;
        return end();
    }
    Cell& operator[](const std::string& n) {
        auto it = find(n);
        if (it != end()) return it->second;
        v.emplace_back(n, Cell{});
        return v.back().second;
    }
    void emplace(const std::string& n, Cell c) {
        if (find(n) == end()) v.emplace_back(n, std::move(c));
    }
    size_t erase(const std::string& n) {
        for (size_t i = 0; i < v.size(); ++i)
            if (v[i].first == n) { v.erase(v.begin() + i); return 1; }
        return 0;
    }
};

struct Env {
    std::shared_ptr<Env> parent;
    VarTable vars;

    // The cell, or null: a pointer into the table so a lookup (millions per
    // run) does not bump a shared_ptr refcount just to read the value.
    Cell* find(const std::string& n) {
        for (Env* e = this; e; e = e->parent.get()) {
            auto it = e->vars.find(n);
            if (it != e->vars.end()) return &it->second;
        }
        return nullptr;
    }
    Cell declare(const std::string& n, Value v) {
        auto c = std::make_shared<Value>(std::move(v));
        vars[n] = c;
        return c;
    }
};

// One entry of the interpreter's call stack (internal: it carries the frame's
// environment; the public API only ever returns data).
struct FrameRecord {
    std::string function;
    std::string file;
    int line = 0;
    std::shared_ptr<Env> env;
};

struct Object {
    std::string cls;
    const ClassDecl* decl = nullptr;
    const ErrorClassDecl* edecl = nullptr;
    std::unordered_map<std::string, Cell> fields;
    Cell field(const std::string& n) {
        auto it = fields.find(n);
        if (it != fields.end()) return it->second;
        auto c = std::make_shared<Value>();
        fields[n] = c;
        return c;
    }
};

// One-shot completion state of an awaitable handle (the interpreter's
// counterpart of ijr::Awaitable<T> in the generated runtime).
struct AwaitState {
    bool ready = false;
    long long ticks = 0;                    // tick-driven source (ijr::after)
    std::function<bool()> source;           // callback-driven source (ijr::after_fn):
                                           // one event-loop turn, true when completed
    std::vector<std::function<void()>> callbacks;   // on_complete handlers
    Value value;
};

struct FuncVal {
    const FuncDecl* fn = nullptr;
    const LambdaExpr* lam = nullptr;
    std::shared_ptr<Env> closure;
    std::shared_ptr<Value> self;
    std::unordered_map<std::string, Value> targs;
};

// control-flow signals
// return / break / continue are carried by flags on the interpreter, not by
// exceptions: throwing one per `return` made every call order-of-magnitude
// slower. These structs survive only where a signal must cross a boundary
// that predates the flags (kept for the cell-level "outside a loop" report).
struct BreakSig {};
struct ContinueSig {};
// Thrown when a notebook cell runs past its deadline (see checkDeadline).
struct TimeoutSig {};
// Thrown when the host asks a running cell to stop (Stop button / SIGINT).
struct InterruptSig {};

// A language-level runtime error. `err` is an Error value (kind Error).
struct RuntimeErr { Value err; int line = 0; };

// Resumable execution for functions containing await. The interpreter is a
// recursive walker, so instead of rewriting the AST into a state machine a
// fiber (ucontext) keeps the C++ stack alive across a suspension: await swaps
// back to the driver, the driver advances the awaitable, then swaps in again.
// Cost: one 512 KiB stack per outermost async call (no nesting: calls made
// inside a running fiber run on the same stack) and two context switches per
// await (~hundreds of ns each).
struct Fiber {
    ucontext_t ctx{};
    ucontext_t caller{};
    // Where awaitWait yields to: the live context of whoever resumed the
    // fiber. In a blocking run it is &caller; in a host-driven cooperative
    // run it points into the resume() frame that is on the stack right now.
    ucontext_t* callerPtr = nullptr;
    std::vector<char> stack;
    std::function<Value()> body;
    std::shared_ptr<AwaitState> waiting;
    std::exception_ptr cancel;   // injected to unwind an abandoned fiber
    Value result;
    std::exception_ptr error;
    bool done = false;
    std::vector<FrameRecord> frames;   // call stack while this fiber is suspended
};

thread_local Fiber* fiber_entry = nullptr;

void fiberEntry() {
    Fiber* f = fiber_entry;
    try { f->result = f->body(); }
    catch (...) { f->error = std::current_exception(); }
    f->done = true;
    swapcontext(&f->ctx, f->callerPtr ? f->callerPtr : &f->caller);   // never resumed
}

// ---------------------------------------------------------------- helpers

// The language's int is C++ int (32-bit): wrap results the way the compiled
// backend does, so overflow behaves identically in both backends.
long long wrap32(long long v) {
    unsigned long long u = (unsigned long long)v & 0xFFFFFFFFULL;
    return u >= 0x80000000ULL ? (long long)u - 0x100000000LL : (long long)u;
}
Value mkInt(long long v) { Value x; x.k = VK::Int; x.i = v; return x; }
Value mkFloat(double v) { Value x; x.k = VK::Float; x.f = v; return x; }
Value mkBool(bool v) { Value x; x.k = VK::Bool; x.b = v; return x; }
Value mkStr(std::string v) { Value x; x.k = VK::Str; x.s() = std::move(v); return x; }
// A char is a one-byte value like C++ char (signed): s[i] yields it, arithmetic
// promotes it to int, printing shows the character.
Value mkChar(long long code) { Value x; x.k = VK::Char; x.i = (long long)(signed char)(unsigned char)code; return x; }
Value mkNull() { return Value(); }
Value mkArray() {
    Value x; x.k = VK::Array; x.arr() = std::make_shared<std::vector<Value>>(); return x;
}
Value mkError(std::string msg) {
    Value x; x.k = VK::Error; x.s() = std::move(msg); return x;
}
Value mkFunc(std::shared_ptr<FuncVal> f) { Value x; x.k = VK::Func; x.fn() = std::move(f); return x; }
// Decode C++ escape sequences in a string literal's text. The lexer keeps
// them raw (codegen hands them to C++ unchanged), so the interpreter decodes
// here to produce the same characters the compiled backend gets. Unknown
// escapes drop the backslash, as GCC does.
std::string decodeEscapes(const std::string& raw) {
    std::string out;
    for (size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] != '\\' || i + 1 >= raw.size()) { out += raw[i]; continue; }
        char c = raw[++i];
        switch (c) {
            case 'n': out += '\n'; break;
            case 't': out += '\t'; break;
            case 'r': out += '\r'; break;
            case 'a': out += '\a'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'v': out += '\v'; break;
            case '\\': out += '\\'; break;
            case '\'': out += '\''; break;
            case '"': out += '"'; break;
            case '?': out += '?'; break;
            case 'x': {
                int v = 0;
                bool any = false;
                while (i + 1 < raw.size() && std::isxdigit((unsigned char)raw[i + 1])) {
                    char h = raw[++i];
                    v = v * 16 + (h <= '9' ? h - '0' : (std::tolower(h) - 'a' + 10));
                    any = true;
                }
                out += any ? (char)v : 'x';
                break;
            }
            case 'u':
            case 'U': {
                size_t want = c == 'u' ? 4 : 8;
                unsigned long cp = 0;
                bool ok = true;
                for (size_t k = 0; k < want; ++k) {
                    if (i + 1 >= raw.size() || !std::isxdigit((unsigned char)raw[i + 1])) { ok = false; break; }
                    char h = raw[++i];
                    cp = cp * 16 + (unsigned long)(h <= '9' ? h - '0' : (std::tolower(h) - 'a' + 10));
                }
                if (!ok) { out += c; break; }
                // UTF-8, the execution charset on the supported hosts.
                if (cp < 0x80) out += (char)cp;
                else if (cp < 0x800) {
                    out += (char)(0xC0 | (cp >> 6));
                    out += (char)(0x80 | (cp & 0x3F));
                } else if (cp < 0x10000) {
                    out += (char)(0xE0 | (cp >> 12));
                    out += (char)(0x80 | ((cp >> 6) & 0x3F));
                    out += (char)(0x80 | (cp & 0x3F));
                } else {
                    out += (char)(0xF0 | (cp >> 18));
                    out += (char)(0x80 | ((cp >> 12) & 0x3F));
                    out += (char)(0x80 | ((cp >> 6) & 0x3F));
                    out += (char)(0x80 | (cp & 0x3F));
                }
                break;
            }
            default:
                if (c >= '0' && c <= '7') {
                    int v = c - '0';
                    for (int k = 0; k < 2 && i + 1 < raw.size() && raw[i + 1] >= '0' && raw[i + 1] <= '7'; ++k)
                        v = v * 8 + (raw[++i] - '0');
                    out += (char)v;
                } else if (c == '\n' || c == '\r') {
                    // A backslash before a real newline is kept as text (the
                    // compiled backend re-escapes it so C++ sees the same).
                    out += '\\';
                    out += c;
                } else {
                    out += c;   // unknown escape: GCC drops the backslash
                }
        }
    }
    return out;
}

// An interpreter value as a host value (only the host-representable kinds).
HostValue toHostValue(const Value& v) {
    switch (v.k) {
        case VK::Int: return HostValue((long long)v.i);
        case VK::Float: return HostValue(v.f);
        case VK::Bool: return HostValue(v.b);
        case VK::Str: return HostValue(v.s());
        default: return HostValue();
    }
}

// The debugger's type name for a value.
std::string valueTypeName(const Value& v) {
    switch (v.k) {
        case VK::Null: return "null";
        case VK::Int: return "int";
        case VK::Float: return "float";
        case VK::Bool: return "bool";
        case VK::Str: return "str";
        case VK::Char: return "char";
        case VK::Array: return "array";
        case VK::Object: return v.obj() ? v.obj()->cls : "object";
        case VK::Func: return "func";
        case VK::Error: return "error";
        case VK::Ref: return v.ref() ? "ref " + valueTypeName(*v.ref()) : "ref";
        case VK::Await: return "awaitable";
    }
    return "?";
}

// A host callback's value, as an interpreter value.
Value hostToValue(const HostValue& v) {
    switch (v.kind) {
        case HostValue::Kind::Int: return mkInt(v.i);
        case HostValue::Kind::Float: return mkFloat(v.f);
        case HostValue::Kind::Bool: return mkBool(v.b);
        case HostValue::Kind::Str: return mkStr(v.s);
        default: return mkNull();
    }
}

bool truthy(const Value& v) {
    switch (v.k) {
        case VK::Null: return false;
        case VK::Int: return v.i != 0;
        case VK::Float: return v.f != 0.0;
        case VK::Bool: return v.b;
        case VK::Str: return !v.s().empty();
        case VK::Char: return v.i != 0;
        case VK::Array: return v.arr() && !v.arr()->empty();
        default: return true;
    }
}

std::string fmtFloat(double d) {
    std::ostringstream os;
    os << d;
    return os.str();
}

std::string toStr(const Value& v) {
    switch (v.k) {
        case VK::Null: return "null";
        case VK::Int: return std::to_string(v.i);
        case VK::Float: return fmtFloat(v.f);
        case VK::Bool: return v.b ? "true" : "false";
        case VK::Str: return v.s();
        case VK::Char: return std::string(1, (char)v.i);
        case VK::Error: return v.s();
        case VK::Ref: return v.ref() ? toStr(*v.ref()) : "null";
        case VK::Await: return "<awaitable>";
        case VK::Func: return "<func>";
        case VK::Object: {
            std::string r = v.obj() ? v.obj()->cls : "object";
            r += "(";
            bool first = true;
            if (v.obj()) {
                std::vector<std::string> keys;
                for (auto& kv : v.obj()->fields) keys.push_back(kv.first);
                std::sort(keys.begin(), keys.end());
                for (auto& key : keys) {
                    if (!first) r += ", ";
                    first = false;
                    r += key + "=" + toStr(*v.obj()->fields[key]);
                }
            }
            return r + ")";
        }
        case VK::Array: {
            std::string r = "[";
            if (v.arr())
                for (size_t i = 0; i < v.arr()->size(); ++i) {
                    if (i) r += ", ";
                    r += toStr((*v.arr())[i]);
                }
            return r + "]";
        }
    }
    return "";
}

long long asInt(const Value& v) {
    switch (v.k) {
        case VK::Int: return v.i;
        case VK::Float: return (long long)v.f;
        case VK::Bool: return v.b ? 1 : 0;
        case VK::Str: return std::atoll(v.s().c_str());
        case VK::Char: return v.i;
        default: return 0;
    }
}

double asFloat(const Value& v) {
    switch (v.k) {
        case VK::Int: return (double)v.i;
        case VK::Float: return v.f;
        case VK::Bool: return v.b ? 1.0 : 0.0;
        case VK::Str: return std::atof(v.s().c_str());
        case VK::Char: return (double)v.i;
        default: return 0.0;
    }
}

bool isNum(const Value& v) { return v.k == VK::Int || v.k == VK::Float || v.k == VK::Char; }

// Default value for a declared type (mirrors C++ default-init).
Value defaultForType(const TypeNode& t) {
    const std::string& n = t.names.empty() ? std::string() : t.names[0];
    if (n == "int" || n == "IjrBig") return mkInt(0);
    if (n == "float") return mkFloat(0.0);
    if (n == "bool") return mkBool(false);
    if (n == "str") return mkStr("");
    if (n == "array" || n == "local") return mkArray();
    if (n == "Dyn" || n == "Any") return mkNull();
    if (n == "SIMD") return mkInt(0);
    return mkNull();
}

// ---------------------------------------------------------------- interpreter impl

// Captures everything written to std::cout while it is alive (used to turn
// a cell's prints into a kernel response). When onChunk is set, complete
// lines (and large partial buffers) are handed to it as they are written, so
// a kernel can stream output while the cell is still running.
struct CoutCapture {
    struct Buf : std::streambuf {
        std::ostringstream sink;
        std::string pending;
        std::function<void(const std::string&)> onChunk;

        void emitPending() {
            if (pending.empty()) return;
            if (onChunk) onChunk(pending);
            pending.clear();
        }
        void append(const char* s, std::streamsize n) {
            sink.write(s, n);
            pending.append(s, (size_t)n);
            size_t nl = pending.rfind('\n');
            if (nl != std::string::npos) {
                if (onChunk) onChunk(pending.substr(0, nl + 1));
                pending.erase(0, nl + 1);
            } else if (pending.size() >= 4096) {
                emitPending();
            }
        }
        int_type overflow(int_type ch) override {
            if (ch == traits_type::eof()) return traits_type::not_eof(ch);
            char c = (char)ch;
            append(&c, 1);
            return ch;
        }
        std::streamsize xsputn(const char* s, std::streamsize n) override {
            append(s, n);
            return n;
        }
        int sync() override { emitPending(); return 0; }
    };

    Buf sb;
    std::streambuf* old = nullptr;
    bool active = false;
    explicit CoutCapture(bool on, const std::function<void(const std::string&)>& cb = {}) {
        sb.onChunk = cb;
        if (on) { old = std::cout.rdbuf(&sb); active = true; }
    }
    ~CoutCapture() {
        sb.emitPending();
        if (active) std::cout.rdbuf(old);
    }
    std::string str() { return sb.sink.str(); }
};

std::vector<std::string> splitLines(const std::string& s) {
    std::vector<std::string> out;
    std::istringstream is(s);
    std::string l;
    while (std::getline(is, l)) out.push_back(l);
    return out;
}

std::string joinLines(const std::vector<std::string>& v) {
    std::string r;
    for (auto& l : v) r += l + "\n";
    return r;
}

bool blankLine(const std::string& l) {
    return l.find_first_not_of(" \t\r") == std::string::npos;
}

bool indentedLine(const std::string& l) {
    return !l.empty() && (l[0] == ' ' || l[0] == '\t');
}

// A Normal cell may mix top-level declarations (`class`, `func`, `data`...)
// with executable statements. This is a Jupyter-style convenience: the
// declarations are merged into the session, the rest runs. A block is a
// declaration when it parses on its own as a top-level program.
bool parsesAsDecls(const std::string& src) {
    try {
        Lexer lex(src);
        Parser p(lex.tokenize());
        p.parse_program();
        return true;
    } catch (...) {
        return false;
    }
}

struct InterpImpl {
    Program* prog = nullptr;
    std::unordered_map<std::string, FuncDecl*> funcs;
    std::unordered_map<std::string, ClassDecl*> classes;
    // Static class fields have real storage (Type::name -> cell), shared by
    // every access - required for counters and thread-shared state, and for
    // `ref` bindings to them.
    std::map<std::string, Cell> staticFields;
    std::unordered_map<std::string, ErrorClassDecl*> eclasses;
    std::unordered_map<std::string, DataDecl*> datas;
    std::shared_ptr<Env> globals;
    std::vector<std::string> argv;
    Fiber* curFiber = nullptr;                        // fiber running right now
    std::vector<std::weak_ptr<AwaitState>> awaitables;  // handles the driver advances
    // Host integration: awaitables bound to Ijr globals, and the host's
    // event-loop turns (single-threaded: they run on this thread).
    std::vector<std::pair<std::string, std::shared_ptr<AwaitState>>> hostBindings;
    std::vector<std::function<void()>> hostSources;
    // ---- cooperative (host-driven) runs ----
    // Each run owns its fiber and Ijr globals, so a program suspended on await
    // survives the host call that started or resumed it, and several runs can
    // be interleaved. Shared interpreter state (the program index, class
    // statics, the await scheduler and host sources) is common to all of them.
    struct CoopState {
        std::unique_ptr<Fiber> fiber;
        std::shared_ptr<Env> globals;
        std::vector<std::pair<std::string, std::shared_ptr<AwaitState>>> bindings;
        AwaitStep status = AwaitStep::NotReady;
        bool completed = false;
        int exitCode = 0;
        std::string error;
    };
    std::map<int, std::shared_ptr<CoopState>> coops;
    int nextCoopId = 1;

    // Bind the host's awaitables into the current global environment so Ijr
    // code can `await name` them.
    void injectHostBindings() {
        if (!globals) return;
        for (auto& hb : hostBindings) {
            auto c = std::make_shared<Value>();
            c->k = VK::Await;
            c->aw() = hb.second;
            globals->vars[hb.first] = c;
        }
    }
    // Classes currently being default-constructed (guards recursive params).
    std::vector<std::string> constructing;
    int curLine = 0;
    // ---- non-local statement exits ----
    // A `return` sets returning + retValue; `break`/`continue` set loopExit.
    // Blocks stop when one is set and the enclosing construct consumes it.
    // Each call isolates them (callFunc saves and restores), so a return only
    // unwinds its own function.
    Value retValue;
    bool returning = false;
    enum class LoopExit { None, Break, Continue };
    LoopExit loopExit = LoopExit::None;
    // ---- debugger surface ----
    std::vector<FrameRecord> callStack;   // frames of the running context
    std::string sourceName;               // reported as FrameInfo::file
    std::function<void(const FrameInfo&)> pauseHook;
    bool inPauseHook = false;             // keeps a hook from re-entering itself
    std::vector<Value> caught;   // #error stack
    // ---- persistent kernel session ----
    // Base program the session started from; restart() re-indexes it to drop
    // everything the session added.
    Program* baseProg = nullptr;
    // Every snippet parsed by the session: the function/class tables point
    // into these Programs, so they must stay alive as long as the session.
    std::vector<std::unique_ptr<Program>> keep;
    int execCount = 0;
    // Optional per-cell deadline (a cell that never returns must be killable).
    bool hasDeadline = false;
    std::chrono::steady_clock::time_point deadline;
    // False while a notebook cell runs: stdin is then the kernel protocol,
    // so input() must not read it.
    bool interactive = true;
    // Host-provided module resolution for `import` inside cells.
    ModuleLoaderFn moduleLoader;
    std::vector<std::string> modulePaths;
    // Host-provided interrupt check (the kernel wires it to SIGINT).
    std::function<bool()> interruptCheck;

    // ---- program indexing ----
    void index(Program& p) {
        prog = &p;
        funcs.clear(); classes.clear(); eclasses.clear(); datas.clear();
        for (auto& f : p.free_funcs) funcs[f->name] = f.get();
        for (auto& c : p.classes) classes[c->name] = c.get();
        for (auto& e : p.error_classes) eclasses[e->name] = e.get();
        for (auto& d : p.datas) datas[d->name] = d.get();
    }

    [[noreturn]] void fail(const std::string& msg) {
        throw RuntimeErr{mkError(msg), curLine};
    }

    // Abort the current cell when it runs past its deadline. Checked per
    // statement (and per loop iteration), so `while true:` cannot hang the
    // notebook forever.
    void checkDeadline() {
        if (interruptCheck && interruptCheck())
            throw InterruptSig{};
        if (hasDeadline && std::chrono::steady_clock::now() > deadline)
            throw TimeoutSig{};
    }

    // ---- value copies ----
    // The compiled backend has C++ value semantics: storing a class object or
    // an array copies it. The interpreter stores shared_ptr, so every store
    // goes through cloneValue. A Ref stays a Ref (it names a cell) and a
    // pointer-typed field keeps aliasing its pointee. `cloning` tracks the
    // values being copied on the current path, so self-referential fields
    // terminate instead of recursing forever; entries are erased on the way
    // out, so two sibling fields holding the same object still get
    // independent copies (as C++ would).
    std::unordered_map<const void*, Value> cloning;

    Value cloneValue(const Value& v, int depth = 0) {
        if (depth > 4096) return v;   // pathological nesting: stop copying
        // A pointer value aliases its pointee: copying the pointer must not
        // copy the object it points at (that is what a dereference is for).
        if (v.ptr) return v;
        if (v.k == VK::Array && v.arr()) {
            auto it = cloning.find(v.arr().get());
            if (it != cloning.end()) return it->second;
            Value c = mkArray();
            cloning[v.arr().get()] = c;
            for (auto& e : *v.arr()) c.arr()->push_back(cloneValue(e, depth + 1));
            cloning.erase(v.arr().get());
            return c;
        }
        if (v.k == VK::Object && v.obj()) {
            auto it = cloning.find(v.obj().get());
            if (it != cloning.end()) return it->second;
            auto o = std::make_shared<Object>();
            o->cls = v.obj()->cls;
            o->decl = v.obj()->decl;
            o->edecl = v.obj()->edecl;
            Value c; c.k = VK::Object; c.obj() = o;
            cloning[v.obj().get()] = c;
            for (auto& kv : v.obj()->fields) {
                if (fieldIsPointer(*v.obj(), kv.first))
                    o->fields[kv.first] = std::make_shared<Value>(*kv.second);
                else
                    o->fields[kv.first] = std::make_shared<Value>(cloneValue(*kv.second, depth + 1));
            }
            cloning.erase(v.obj().get());
            return c;
        }
        return v;
    }

    // C++ slices: storing a derived object into a base-typed location copies
    // only the base subobject, and a method on it dispatches statically. The
    // interpreter keeps whole objects, so it slices explicitly at every
    // statically typed store - otherwise a Shape variable could hold a
    // Square and call Square::area, which compiled code can never do.
    Value sliceTo(const Value& v, const std::string& to) {
        auto o = newObject(to, {}, nullptr);
        for (auto& kv : o->fields) {
            auto src = v.obj()->fields.find(kv.first);
            if (src == v.obj()->fields.end()) continue;
            if (fieldIsPointer(*v.obj(), kv.first)) *kv.second = *src->second;   // pointer: keep the alias
            else *kv.second = cloneValue(*src->second);
        }
        Value out;
        out.k = VK::Object;
        out.obj() = o;
        return out;
    }

    // Coerce a value to a declared type: class objects (and the elements of an
    // array of them) are sliced to the base the type names.
    Value coerceToType(const TypeNode& t, Value v) {
        if (t.pointer) return v;   // pointers keep the object
        if (v.k == VK::Array && v.arr() && !v.ptr && !t.names.empty() && t.names[0] == "array" &&
            !t.generics.empty()) {
            for (auto& el : *v.arr()) el = coerceToType(*t.generics[0], el);
            return v;
        }
        if (v.k != VK::Object || !v.obj() || v.ptr || t.names.empty()) return v;
        const std::string& to = t.names[0];
        if (v.obj()->cls == to || !classes.count(to) || !isOrInherits(v.obj()->cls, to)) return v;
        return sliceTo(v, to);
    }

    // The same rule for an assignment into an existing cell: the class of the
    // value the storage already holds is its static type (a base-typed
    // variable was initialized as a base object).
    Value sliceToHeld(const Value& held, Value v) {
        if (v.k != VK::Object || !v.obj() || v.ptr) return v;
        if (held.k != VK::Object || !held.obj() || held.ptr) return v;
        const std::string& to = held.obj()->cls;
        if (v.obj()->cls == to || !classes.count(to) || !isOrInherits(v.obj()->cls, to)) return v;
        return sliceTo(v, to);
    }

    // Is this field (or class parameter) declared as a pointer? Copying a
    // pointer copies the address, not the pointee - keep the alias.
    bool fieldIsPointer(const Object& o, const std::string& name) {
        const ClassDecl* c = o.decl;
        for (int depth = 0; c && depth < 64; depth++) {
            for (auto& f : c->fields)
                if (f->name == name) return f->type.pointer;
            for (auto& p : c->params) {
                if (p.kind == ParamKind::Self) continue;
                if (p.kind == ParamKind::Grouped) {
                    for (auto& g : p.group) if (g == name) return p.type.pointer;
                } else if (p.name == name) return p.type.pointer;
            }
            const ClassDecl* next = nullptr;
            for (auto& b : c->inherits) {
                auto it = classes.find(b);
                if (it != classes.end()) { next = it->second; break; }
            }
            c = next;
        }
        return false;
    }

    // ---- environments ----
    std::shared_ptr<Env> child(std::shared_ptr<Env> e) {
        auto n = std::make_shared<Env>();
        n->parent = std::move(e);
        return n;
    }

    Value getVar(const std::shared_ptr<Env>& env, const std::string& name, int line) {
        // The C++-spelled constants are rare: reject them by first character
        // and length before the (hot) ordinary variable lookup.
        if (!name.empty() && name.size() >= 4) {
            switch (name[0]) {
                case 'n': if (name == "nullptr") return mkNull(); break;
                case 'N': if (name == "NULL") return mkNull(); break;
                case 's':
                    if (name == "std::string::npos") return mkInt(-1);
                    if (name == "std::numeric_limits<int>::max") return mkInt(2147483647);
                    break;
            }
        }
        Cell* c = env->find(name);
        if (!c) {
            // static field? Type::name
            size_t p = name.find("::");
            if (p != std::string::npos) {
                std::string type = name.substr(0, p);
                std::string member = name.substr(p + 2);
                auto ci = classes.find(type);
                if (ci != classes.end()) {
                    for (auto& f : ci->second->fields)
                        if (f->name == member) {
                            if (!f->is_static) return f->init ? eval(*f->init, env) : defaultForType(f->type);
                            auto it = staticFields.find(name);
                            if (it == staticFields.end())
                                it = staticFields.emplace(name, std::make_shared<Value>(f->init ? eval(*f->init, globals) : defaultForType(f->type))).first;
                            return *it->second;
                        }
                }
            }
            auto fi = funcs.find(name);
            if (fi != funcs.end() && fi->second) {
                auto fv = std::make_shared<FuncVal>();
                fv->fn = fi->second;
                fv->closure = globals;
                return mkFunc(fv);
            }
            curLine = line;
            fail("undefined name '" + name + "'");
        }
        return **c;
    }

    // ---- debugger bookkeeping ----
    // A frame is pushed for every user function/lambda body; it carries the
    // frame's environment (never exposed) and the line being executed.
    struct FrameGuard {
        InterpImpl& in;
        FrameGuard(InterpImpl& i, std::string name, std::shared_ptr<Env> env) : in(i) {
            in.callStack.push_back({std::move(name), in.sourceName, in.curLine, std::move(env)});
        }
        ~FrameGuard() { if (!in.callStack.empty()) in.callStack.pop_back(); }
    };
    // Run a function/property body with its own return slot: a `return` inside
    // it must not leak into the caller's frame. break/continue deliberately
    // keep propagating, so a loop in the caller consumes them (as the old
    // exceptions did). Restores the caller's state on every exit path,
    // including a thrown RuntimeErr.
    struct ExitScope {
        InterpImpl& in;
        Value savedRet;
        bool savedReturning;
        ExitScope(InterpImpl& i) : in(i), savedRet(i.retValue), savedReturning(i.returning) {
            i.returning = false;
            i.retValue = Value();
        }
        ~ExitScope() {
            in.returning = savedReturning;
            in.retValue = std::move(savedRet);
        }
        // Call after the body ran: the value the body returned, if it did.
        Value take(bool& didReturn) {
            didReturn = in.returning;
            return didReturn ? in.retValue : Value();
        }
    };

    // Swap the running context's frames with a fiber's while it runs.
    struct FrameSwap {
        InterpImpl& in;
        Fiber& f;
        std::vector<FrameRecord> saved;
        FrameSwap(InterpImpl& i, Fiber& fib) : in(i), f(fib) {
            saved = std::move(in.callStack);
            in.callStack = std::move(f.frames);
        }
        ~FrameSwap() {
            f.frames = std::move(in.callStack);
            in.callStack = std::move(saved);
        }
    };

    FrameInfo frameInfo(size_t internal) const {
        FrameInfo fi;
        fi.index = (int)(callStack.size() - 1 - internal);
        fi.function = callStack[internal].function;
        fi.file = callStack[internal].file;
        fi.line = callStack[internal].line;
        return fi;
    }

    std::vector<FrameInfo> debugStack() const {
        std::vector<FrameInfo> r;
        for (size_t i = callStack.size(); i-- > 0;) r.push_back(frameInfo(i));
        return r;
    }

    std::shared_ptr<Env> frameEnv(int frame) const {
        if (frame < 0 || (size_t)frame >= callStack.size()) return nullptr;
        return callStack[callStack.size() - 1 - (size_t)frame].env;
    }

    std::vector<FrameValue> debugLocals(int frame) const {
        std::vector<FrameValue> r;
        auto env = frameEnv(frame);
        if (!env) return r;
        std::vector<std::string> names;
        for (auto& kv : env->vars) names.push_back(kv.first);
        std::sort(names.begin(), names.end());
        for (auto& n : names) {
            auto it = env->vars.find(n);
            if (it == env->vars.end() || !it->second) continue;
            r.push_back({n, valueTypeName(*it->second), toStr(*it->second)});
        }
        return r;
    }

    EvalResult debugEval(int frame, const std::string& code) {
        EvalResult r;
        auto env = frameEnv(frame);
        if (!env) { r.ok = false; r.error = "no such frame"; return r; }
        int savedLine = curLine;
        try {
            ExprPtr e = parseSubExpr(code);
            if (!e) {
                r.ok = false;
                r.error = "cannot parse expression";
            } else {
                Value v = eval(*e, env);
                r.type = valueTypeName(v);
                r.text = toStr(v);
                r.value = toHostValue(v);
            }
        } catch (RuntimeErr& err) {
            r.ok = false;
            r.error = toStr(err.err);
        } catch (std::exception& ex) {
            r.ok = false;
            r.error = ex.what();
        }
        curLine = savedLine;
        return r;
    }

    // ---- blocks / statements ----
    // A block stops as soon as a statement asked to leave it (return, break or
    // continue); the flags stay set for the enclosing construct to consume.
    Value execBlock(const std::vector<StmtPtr>& body, const std::shared_ptr<Env>& env) {
        Value last;
        for (auto& s : body) {
            if (returning || loopExit != LoopExit::None) break;
            last = execStmt(*s, env);
        }
        return last;
    }

    Value execScoped(const std::vector<StmtPtr>& body, const std::shared_ptr<Env>& env) {
        auto e = child(env);
        return execBlock(body, e);
    }

    // The same, for a loop body whose parent is the same environment every
    // iteration: reuse the previous iteration's scope when nothing kept it
    // (a closure capturing the scope holds the Env, so its count is > 1;
    // refs and pointers into it keep their own cells alive independently).
    // Saves the Env and hash-table allocation per iteration.
    Value execLoopBody(const std::vector<StmtPtr>& body, const std::shared_ptr<Env>& env,
                       std::shared_ptr<Env>& scratch) {
        std::shared_ptr<Env> e;
        if (scratch && scratch.use_count() == 1) {
            e = std::move(scratch);
            e->vars.clear();
        } else {
            e = child(env);
        }
        Value v = execBlock(body, e);
        scratch = std::move(e);
        return v;
    }

    Value execStmt(const Stmt& s, const std::shared_ptr<Env>& env) {
        curLine = s.line;
        if (!callStack.empty()) {
            FrameRecord& fr = callStack.back();
            if (fr.line != s.line) {
                fr.line = s.line;
                if (pauseHook && !inPauseHook) {
                    inPauseHook = true;
                    FrameInfo info = frameInfo(callStack.size() - 1);
                    try { pauseHook(info); }
                    catch (...) { inPauseHook = false; throw; }
                    inPauseHook = false;
                }
            }
        }
        checkDeadline();
        // O(1) dispatch on the statement's kind tag (see ast.hpp).
        switch (s.kind()) {
            case SKind::ScopedDecl:
                return execVarDecl(static_cast<const ScopedDecl&>(s), env);
            case SKind::RefDecl:
                return execVarDecl(static_cast<const RefDecl&>(s), env);
            case SKind::VarDecl:
                return execVarDecl(static_cast<const VarDecl&>(s), env);
            case SKind::BindDecl: {
                auto* b = static_cast<const BindDecl*>(&s);
                Value init = eval(*b->init, env);
                if (init.k == VK::Array) {
                    for (size_t i = 0; i < b->names.size(); ++i)
                        env->declare(b->names[i], i < init.arr()->size() ? cloneValue((*init.arr())[i]) : mkNull());
                } else {
                    for (size_t i = 0; i < b->names.size(); ++i)
                        env->declare(b->names[i], i == 0 ? cloneValue(init) : mkNull());
                }
                return mkNull();
            }
            case SKind::ReturnStmt: {
                auto* r = static_cast<const ReturnStmt*>(&s);
                Value out = r->value ? evalWithElse(*r->value, env, r->els) : mkNull();
                returning = true;
                retValue = std::move(out);
                return retValue;
            }
            case SKind::ExprStmt: {
                auto* e = static_cast<const ExprStmt*>(&s);
                if (e->els.has) return evalWithElse(*e->expr, env, e->els);
                return eval(*e->expr, env);
            }
            case SKind::CommentStmt:
                return mkNull();
            case SKind::CallErrStmt: {
                auto* st = static_cast<const CallErrStmt*>(&s);
                Value err = makeErrorValue(st->type, st->args, env, st->warning);
                throw RuntimeErr{err, s.line};
            }
            case SKind::DeleteStmt:
                return mkNull();
            case SKind::FenceStmt:
                return mkNull();   // single-threaded: nothing to order
            case SKind::ThreadStmt: {
                auto* th = static_cast<const ThreadStmt*>(&s);
                Value v = eval(*th->call, env);       // single-threaded: run it now
                env->declare(th->name, v);
                return v;
            }
            case SKind::JoinStmt:
                return mkNull();    // already finished
            case SKind::AtomicStmt: {
                auto* at = static_cast<const AtomicStmt*>(&s);
                if (at->op == "=") {
                    Value v = eval(*at->value, env);
                    assign(*at->target, v, env);
                    return v;
                }
                Value cur = eval(*at->target, env);
                Value v = eval(*at->value, env);
                int sign = at->op == "+=" ? 1 : -1;
                Value nv;
                if (cur.k == VK::Float || v.k == VK::Float)
                    nv = mkFloat(asFloat(cur) + sign * asFloat(v));
                else
                    nv = mkInt(asInt(cur) + sign * asInt(v));
                assign(*at->target, nv, env);
                return nv;
            }
            case SKind::BreakStmt:
                loopExit = LoopExit::Break;
                return mkNull();
            case SKind::ContinueStmt:
                loopExit = LoopExit::Continue;
                return mkNull();
            case SKind::BlockStmt:
                return execBlock(static_cast<const BlockStmt&>(s).body, env);   // same scope
            case SKind::ComptimeBlockStmt:
                return execBlock(static_cast<const ComptimeBlockStmt&>(s).body, env);   // same scope: declarations stay visible
            case SKind::IfStmt: {
                auto* i = static_cast<const IfStmt*>(&s);
                if (truthy(eval(*i->cond, env))) return execScoped(i->then_body, env);
                if (!i->else_body.empty()) return execScoped(i->else_body, env);
                return mkNull();
            }
            case SKind::WhileStmt: {
                auto* w = static_cast<const WhileStmt*>(&s);
                std::shared_ptr<Env> scratch;   // recycled iteration scope
                while (truthy(eval(*w->cond, env))) {
                    checkDeadline();
                    execLoopBody(w->body, env, scratch);
                    if (returning) break;                               // propagate the return
                    if (loopExit == LoopExit::Break) { loopExit = LoopExit::None; break; }
                    if (loopExit == LoopExit::Continue) { loopExit = LoopExit::None; continue; }
                }
                return mkNull();
            }
            case SKind::ForStmt: {
                auto* f = static_cast<const ForStmt*>(&s);
                auto fe = child(env);
                if (f->init) execVarDecl(*f->init, fe);
                std::string var = f->init ? f->init->name : "";
                int guard = 0;
                std::shared_ptr<Env> scratch;   // recycled iteration scope
                while (!f->cond || truthy(eval(*f->cond, fe))) {
                    checkDeadline();
                    if (++guard > 50000000) fail("loop guard: for loop ran too long");
                    execLoopBody(f->body, fe, scratch);
                    if (returning) break;                               // propagate the return
                    if (loopExit == LoopExit::Break) { loopExit = LoopExit::None; break; }
                    loopExit = LoopExit::None;   // continue still runs the increment clause
                    Cell* c = var.empty() ? nullptr : fe->find(var);
                    if (c) {
                        long long n = asInt(**c);
                        switch (f->inc_op) {
                            case IncOp::Inc: n += 1; break;
                            case IncOp::Dec: n -= 1; break;
                            case IncOp::Double: n *= 2; break;
                            case IncOp::AddN: n += f->inc_n; break;
                            case IncOp::SubN: n -= f->inc_n; break;
                            case IncOp::MulN: n *= f->inc_n; break;
                            case IncOp::IntDivN: if (f->inc_n) n /= f->inc_n; break;
                            case IncOp::RevDivN: if (n) n = f->inc_n / n; break;
                        }
                        **c = mkInt(n);
                    }
                }
                return mkNull();
            }
            case SKind::ForEachStmt: {
                auto* fe = static_cast<const ForEachStmt*>(&s);
                // Resolve the iterable to its storage first (once): the loop
                // variable aliases the elements, as `auto&&` does in C++.
                LValue iter = lvalueSlot(*fe->iterable, env);
                Value it = iter.valid ? iter.get() : eval(*fe->iterable, env);
                if (it.k == VK::Array && it.arr()) {
                    size_t count = it.arr()->size();   // range captured once, like C++
                    for (size_t k = 0; k < count && k < it.arr()->size(); ++k) {
                        checkDeadline();
                        auto e = child(env);
                        e->vars[fe->name] = Cell(it.arr(), &(*it.arr())[k]);
                        execBlock(fe->body, e);
                        if (returning) break;                           // propagate the return
                        if (loopExit == LoopExit::Break) { loopExit = LoopExit::None; break; }
                        if (loopExit == LoopExit::Continue) { loopExit = LoopExit::None; continue; }
                    }
                    return mkNull();
                }
                if (it.k != VK::Str) fail("for-in needs an array or a string");
                size_t count = it.s().size();
                for (size_t k = 0; k < count && k < it.s().size(); ++k) {
                    checkDeadline();
                    auto e = child(env);
                    Cell c = e->declare(fe->name, mkChar((long long)it.s()[k]));
                    // str chars are not cells: write the loop variable back after
                    // the body, so assigning it updates the string like char&.
                    auto flush = [&] {
                        if (iter.valid) {
                            Value cur = iter.get();
                            if (k < cur.s().size()) { cur.s()[k] = (char)asInt(*c); iter.set(cur); it = cur; }
                        } else if (k < it.s().size()) it.s()[k] = (char)asInt(*c);
                    };
                    execBlock(fe->body, e);
                    if (returning) break;                           // propagate the return
                    flush();
                    if (loopExit == LoopExit::Break) { loopExit = LoopExit::None; break; }
                    if (loopExit == LoopExit::Continue) { loopExit = LoopExit::None; continue; }
                }
                return mkNull();
            }
        }
        return mkNull();
    }

    Value execVarDecl(const VarDecl& v, const std::shared_ptr<Env>& env) {
        // A ref declaration names its target's storage: bind the same cell so
        // reads and writes go through (primitives included). Targets without
        // a cell (properties, calls) fall back to sharing the value.
        if (auto* rd = as<RefDecl>(&v)) {
            LValue lv = rd->init ? lvalueSlot(*rd->init, env) : LValue{};
            if (lv.cell) { env->vars[v.name] = lv.cell; return mkNull(); }
            Value rv = lv.valid ? lv.get() : (rd->init ? eval(*rd->init, env) : defaultForType(v.type));
            env->declare(v.name, rv);
            return mkNull();
        }
        // A declaration whose initializer has an else arm: the arm runs in this
        // function's frame (a `return` in it returns from the function) and can
        // name the variable, so declare it first - the compiled backend emits
        // the equivalent try/catch.
        if (v.init) {
            if (auto* ee = as<ElseExpr>(v.init.get())) {
                bool aliases0 = v.is_simd || v.type.pointer;
                Cell c = env->declare(v.name, defaultForType(v.type));
                Value val = evalWithElse(*ee->value, env, ee->els);
                if (v.type.pointer) val.ptr = true;
                // A void arm (its trailing call has no value) leaves what the
                // arm assigned; otherwise the arm's value is the initializer,
                // like the compiled if constexpr(!is_void_v<...>).
                if (!returning && val.k != VK::Null)
                    *c = aliases0 ? val : coerceToType(v.type, cloneValue(val));
                return mkNull();
            }
        }
        Value val;
        if (v.init) val = eval(*v.init, env);
        else if (!v.type.names.empty() && classes.count(v.type.names[0]))
            val = instantiate(v.type.names[0], {}, env, 0, typeArgNames(v.type));
        else if (!v.type.names.empty() && datas.count(v.type.names[0])) {
            Value o; o.k = VK::Object; o.obj() = std::make_shared<Object>();
            o.obj()->cls = v.type.names[0];
            val = o;
        }
        else val = defaultForType(v.type);
        // pointers keep the pointee and $SIMD bindings keep their vector
        // layout; everything else is stored by value like the compiled backend.
        bool aliases = v.is_simd || v.type.pointer;
        if (v.type.pointer) val.ptr = true;   // the cell now holds a pointer
        env->declare(v.name, aliases ? val : coerceToType(v.type, cloneValue(val)));
        return mkNull();
    }

    // ---- else arms ----
    Value evalWithElse(const Expr& e, const std::shared_ptr<Env>& env, const ElseArm& els) {
        if (!els.has) return eval(e, env);
        try {
            Value v = eval(e, env);
            if (v.k == VK::Error) {
                caught.push_back(v);
                Value r = execScoped(els.stmts, env);
                caught.pop_back();
                return r;
            }
            return v;
        } catch (RuntimeErr& err) {
            caught.push_back(err.err);
            Value r = execScoped(els.stmts, env);
            caught.pop_back();
            return r;
        }
    }

    // ---- calls ----
    // True when `have` is `want` or inherits from it (walking the class bases).
    bool isOrInherits(const std::string& have, const std::string& want) {
        std::string c = have;
        for (int depth = 0; depth < 32 && !c.empty(); depth++) {
            if (c == want) return true;
            auto it = classes.find(c);
            if (it == classes.end()) return false;
            std::string next;
            for (auto& base : it->second->inherits) {
                if (base == want) return true;
                if (next.empty()) next = base;
            }
            c = next;
        }
        return false;
    }

    // where T: Base - the interpreter is dynamically typed, so a check is on a
    // type name (a class template argument) or on the argument value bound to
    // a parameter declared with type T: it must be Base or inherit from it
    // (primitives match exactly).
    bool matchesConstraint(const Value& v, const std::string& want) {
        const Value* p = &v;
        if (p->k == VK::Ref && p->ref()) p = p->ref().get();
        if (p->k == VK::Object && p->obj()) return isOrInherits(p->obj()->cls, want);
        std::string have = p->k == VK::Int ? "int" : p->k == VK::Float ? "float"
                         : p->k == VK::Str ? "str" : p->k == VK::Bool ? "bool"
                         : p->k == VK::Char ? "char" : "";
        return have == want;
    }

    bool matchesConstraintType(const std::string& have, const std::string& want) {
        return have == want || isOrInherits(have, want);
    }

    // type_bindings maps a template param (T) to an explicit type argument
    // (Box[Shape] -> T = Shape); when it is absent or does not name the
    // constrained param, the argument bound to a parameter of type T is used.
    void checkConstraints(const std::vector<TypeConstraint>& cons,
                          const std::vector<TemplateParam>& tparams,
                          const std::vector<ParamNode>& params,
                          const std::vector<Value>& args,
                          const std::unordered_map<std::string, std::string>* type_bindings = nullptr) {
        for (auto& tc : cons) {
            bool is_type = true;
            for (auto& tp : tparams)
                if (tp.name == tc.param && tp.kind != "type") is_type = false;
            if (!is_type) continue;
            std::string want = tc.type.names.empty() ? "" : tc.type.names[0];
            if (want.empty()) continue;
            if (type_bindings) {
                auto b = type_bindings->find(tc.param);
                if (b != type_bindings->end() && !b->second.empty()) {
                    if (!matchesConstraintType(b->second, want))
                        fail("constraint not satisfied: " + tc.param + " must be " + want);
                    continue;
                }
            }
            size_t pos = 0;
            bool found = false;
            for (auto& p : params) {
                if (p.kind == ParamKind::Self) continue;
                if ((p.kind == ParamKind::Simple || p.kind == ParamKind::Pointer) &&
                    p.type.names.size() == 1 && p.type.names[0] == tc.param) {
                    found = true;
                    break;
                }
                pos += p.kind == ParamKind::Grouped ? p.group.size() : 1;
            }
            if (!found || pos >= args.size()) continue;
            if (!matchesConstraint(args[pos], want))
                fail("constraint not satisfied: " + tc.param + " must be " + want);
        }
    }

    void checkConstraints(const FuncDecl& fn, const std::vector<Value>& args) {
        checkConstraints(fn.constraints, fn.template_params, fn.params, args);
    }

    // Complete an awaitable exactly once, then run its on_complete handlers.
    // Handlers run as independent contexts (a handler that awaits gets its own
    // fiber), never on the suspended fiber's stack.
    void completeAwait(std::shared_ptr<AwaitState> aw, Value v) {
        if (!aw || aw->ready) return;
        aw->ready = true;
        aw->value = std::move(v);
        auto cbs = std::move(aw->callbacks);
        aw->callbacks.clear();
        Fiber* saved = curFiber;
        curFiber = nullptr;
        try { for (auto& cb : cbs) cb(); }
        catch (...) { curFiber = saved; throw; }
        curFiber = saved;
    }

    // Drop finished handles (and handles whose value died): the pending list
    // must not grow with every await.
    void pruneAwaitables() {
        awaitables.erase(
            std::remove_if(awaitables.begin(), awaitables.end(),
                           [](const std::weak_ptr<AwaitState>& w) {
                               auto st = w.lock();
                               return !st || st->ready;
                           }),
            awaitables.end());
    }

    // One turn of the event loop: poll every live source. Tick sources count
    // down, callback sources run their closure. Returns true while something
    // can still make progress.
    bool awaitTurn() {
        // One turn of the host's event loop: it may complete host awaitables.
        bool pending = !hostSources.empty();
        for (auto& src : hostSources) src();
        std::vector<std::shared_ptr<AwaitState>> live;
        live.reserve(awaitables.size());
        for (auto& w : awaitables) {
            auto st = w.lock();
            if (st && !st->ready) live.push_back(st);
        }
        for (auto& st : live) {
            if (st->ready) continue;
            if (st->source) {
                pending = true;
                if (st->source()) completeAwait(st, st->value);
            } else if (st->ticks > 0) {
                pending = true;
                if (--st->ticks == 0) completeAwait(st, st->value);
            }
        }
        pruneAwaitables();
        return pending;
    }

    // Advance the awaitable until it completes by turning the event loop.
    void driveAwait(std::shared_ptr<AwaitState> aw) {
        long long guard = 0;
        while (aw && !aw->ready) {
            if (++guard > 10000000) fail("await: awaitable never completed");
            if (!awaitTurn()) fail("await: nothing can complete the awaitable");
        }
    }

    // Run an Ijr callback as its own resumable context.
    Value callCallback(Value fn) {
        Fiber* saved = curFiber;
        curFiber = nullptr;
        Value r = mkNull();
        try { r = callValue(fn, {}, {}, curLine); }
        catch (...) { curFiber = saved; throw; }
        curFiber = saved;
        return r;
    }

    // Suspend this fiber until `aw` completes. Returns only once it is ready.
    void awaitWait(std::shared_ptr<AwaitState> aw) {
        Fiber* f = curFiber;
        if (!f) fail("await outside a resumable function");
        while (!aw->ready) {
            f->waiting = aw;
            swapcontext(&f->ctx, f->callerPtr ? f->callerPtr : &f->caller);
            f->waiting.reset();
            if (f->cancel) {
                std::exception_ptr c = f->cancel;
                f->cancel = nullptr;
                std::rethrow_exception(c);
            }
        }
    }

    Value awaitValue(const Value& v) {
        // Awaiting a handle suspends until it completes. Any other value is
        // yielded unchanged: a call to an async function already ran on this
        // fiber and produced its value (there is nothing left to wait for).
        if (v.k != VK::Await || !v.aw()) return v;
        awaitWait(v.aw());
        return v.aw()->value;
    }

    Value runFiber(std::function<Value()> body) {
        Fiber f;
        f.body = std::move(body);
        f.stack.resize(512 * 1024);
        if (getcontext(&f.ctx) != 0) fail("cannot create a resumable context");
        f.ctx.uc_stack.ss_sp = f.stack.data();
        f.ctx.uc_stack.ss_size = f.stack.size();
        f.ctx.uc_link = nullptr;
        f.callerPtr = &f.caller;
        fiber_entry = &f;
        makecontext(&f.ctx, fiberEntry, 0);
        Fiber* saved = curFiber;
        curFiber = &f;
        std::exception_ptr pending;
        int cancels = 0;
        for (;;) {
            {
                FrameSwap frames(*this, f);
                swapcontext(&f.caller, &f.ctx);
            }
            if (f.done) break;
            if (f.cancel) continue;   // the fiber is unwinding
            try {
                driveAwait(f.waiting);
            } catch (...) {
                pending = std::current_exception();
                f.cancel = pending;
                if (++cancels > 4) break;   // user code kept swallowing it
            }
        }
        curFiber = saved;
        if (pending) std::rethrow_exception(pending);
        if (f.error) std::rethrow_exception(f.error);
        return f.result;
    }

    // ---- cooperative (host-driven) execution ----
    CoopState* findCoop(int id) {
        auto it = coops.find(id);
        return it == coops.end() ? nullptr : it->second.get();
    }

    // Unwind a suspended fiber (cancel is rethrown out of awaitWait) so no
    // completion callback can later resume a freed stack.
    void unwindCoop(CoopState& run) {
        if (!run.fiber || run.fiber->done) return;
        run.fiber->cancel = std::make_exception_ptr(
            std::runtime_error("cooperative run abandoned"));
        for (int i = 0; i < 8 && run.fiber && !run.fiber->done; ++i) {
            ucontext_t host;
            run.fiber->callerPtr = &host;
            Fiber* savedFiber = curFiber;
            auto savedGlobals = globals;
            curFiber = run.fiber.get();
            globals = run.globals;
            fiber_entry = run.fiber.get();
            {
                FrameSwap frames(*this, *run.fiber);
                swapcontext(&host, &run.fiber->ctx);
            }
            globals = savedGlobals;
            curFiber = savedFiber;
        }
    }

    void closeCoop(int id) {
        auto it = coops.find(id);
        if (it == coops.end()) return;
        unwindCoop(*it->second);
        it->second->fiber.reset();
        coops.erase(it);
    }

    void closeAllCoops() {
        while (!coops.empty()) closeCoop(coops.begin()->first);
    }

    // The fiber finished: record main's exit code (or the failure).
    void finishCoop(CoopState& run) {
        if (!run.fiber) {
            run.completed = true;
            run.status = AwaitStep::Completed;
            return;
        }
        Fiber& f = *run.fiber;
        if (f.error) {
            try { std::rethrow_exception(f.error); }
            catch (RuntimeErr& e) {
                run.error = "runtime error: " + toStr(e.err);
                if (e.line > 0) run.error += "  (line " + std::to_string(e.line) + ")";
                run.exitCode = 1;
            } catch (std::exception& e) {
                run.error = std::string("error: ") + e.what();
                run.exitCode = 1;
            } catch (...) {
                run.error = "error: unknown failure";
                run.exitCode = 1;
            }
        } else {
            run.exitCode = (int)asInt(f.result);
        }
        run.completed = true;
        run.status = AwaitStep::Completed;
        run.fiber.reset();
        // Keep only the result: the program state and bindings are done.
        run.globals.reset();
        run.bindings.clear();
    }

    // Resume the suspended fiber from the current host stack. The run's own
    // globals are installed for the duration (runs are interleaved on one
    // thread, never concurrent). Returns true while still suspended.
    bool resumeCoop(CoopState& run) {
        if (run.completed) return false;
        if (!run.fiber) {
            run.completed = true;
            run.status = AwaitStep::Completed;
            return false;
        }
        Fiber& f = *run.fiber;
        if (f.done) { finishCoop(run); return false; }
        ucontext_t host;
        f.callerPtr = &host;   // live only for the duration of this swap
        Fiber* savedFiber = curFiber;
        auto savedGlobals = globals;
        curFiber = &f;
        globals = run.globals;
        fiber_entry = &f;   // the fiber entry reads it when it first runs
        {
            FrameSwap frames(*this, f);
            swapcontext(&host, &f.ctx);
        }
        globals = savedGlobals;
        curFiber = savedFiber;
        if (f.done) { finishCoop(run); return false; }
        return true;
    }

    // One step of a cooperative run. poll=true runs one await turn first.
    AwaitStep stepCoop(int id, bool poll) {
        CoopState* run = findCoop(id);
        if (!run || run->completed) return AwaitStep::Completed;
        if (poll) awaitTurn();
        // Nothing to resume yet: the handle the program waits on is pending.
        if (run->fiber && run->fiber->waiting && !run->fiber->waiting->ready)
            return run->status = AwaitStep::NotReady;
        bool suspended = resumeCoop(*run);
        return run->status = suspended ? AwaitStep::NotReady : AwaitStep::Completed;
    }

    // Put `fv(args)` on a resumable fiber of `run` (the run must be in coops).
    void startFiber(CoopState& run, FuncVal fv, std::vector<Value> args) {
        auto f = std::make_unique<Fiber>();
        f->body = [this, fv, args = std::move(args)]() mutable {
            return callFunc(fv, std::move(args), {}, 0);
        };
        f->stack.resize(512 * 1024);
        if (getcontext(&f->ctx) != 0) fail("cannot create a resumable context");
        f->ctx.uc_stack.ss_sp = f->stack.data();
        f->ctx.uc_stack.ss_size = f->stack.size();
        f->ctx.uc_link = nullptr;
        fiber_entry = f.get();
        makecontext(&f->ctx, fiberEntry, 0);
        run.fiber = std::move(f);
    }

    // Create a run of main(args); it executes on the first step.
    int startCoop(Program& p, const std::vector<std::string>& args) {
        index(p);
        auto run = std::make_shared<CoopState>();
        run->globals = std::make_shared<Env>();
        argv = args;
        Value av = mkArray();
        for (auto& a : args) av.arr()->push_back(mkStr(a));
        run->globals->declare("args", av);
        int id = nextCoopId++;
        coops[id] = run;
        auto fi = funcs.find("main");
        if (fi == funcs.end()) {
            run->error = "ijr-interpreter: no main() found";
            run->exitCode = 1;
            run->completed = true;
            run->status = AwaitStep::Completed;
            return id;
        }
        FuncVal fv;
        fv.fn = fi->second;
        fv.closure = run->globals;
        std::vector<Value> mainArgs;
        for (auto& a : args) mainArgs.push_back(mkStr(a));
        startFiber(*run, fv, std::move(mainArgs));
        return id;
    }

    // Call `function(args)` in an existing run's environment, without
    // re-indexing the program. Functions that cannot await run to completion
    // right here (no fiber, no 512 KiB stack); the returned run is already
    // Completed. Ones that can await get a fiber sharing the base run's
    // globals, driven by step()/resume() like any cooperative run.
    int startCall(int baseId, const std::string& function, const std::vector<std::string>& args) {
        CoopState* base = findCoop(baseId);
        auto run = std::make_shared<CoopState>();
        int id = nextCoopId++;
        coops[id] = run;
        if (!base || !base->globals) {
            run->error = "no live cooperative run to call in";
            run->exitCode = 1;
            run->completed = true;
            run->status = AwaitStep::Completed;
            return id;
        }
        run->globals = base->globals;   // same environment, not a copy
        auto fi = funcs.find(function);
        if (fi == funcs.end() || !fi->second) {
            run->error = "unknown function '" + function + "'";
            run->exitCode = 1;
            run->completed = true;
            run->status = AwaitStep::Completed;
            return id;
        }
        FuncVal fv;
        fv.fn = fi->second;
        fv.closure = run->globals;
        std::vector<Value> callArgs;
        callArgs.reserve(args.size());
        for (auto& a : args) callArgs.push_back(mkStr(a));
        if (fi->second->has_await) {
            startFiber(*run, fv, std::move(callArgs));
            return id;
        }
        auto savedGlobals = globals;
        globals = run->globals;
        try {
            Value r = callFunc(fv, std::move(callArgs), {}, 0);
            run->exitCode = (int)asInt(r);
        } catch (RuntimeErr& e) {
            run->error = "runtime error: " + toStr(e.err);
            if (e.line > 0) run->error += "  (line " + std::to_string(e.line) + ")";
            run->exitCode = 1;
        } catch (std::exception& e) {
            run->error = std::string("error: ") + e.what();
            run->exitCode = 1;
        } catch (...) {
            run->error = "error: unknown failure";
            run->exitCode = 1;
        }
        globals = savedGlobals;
        run->completed = true;
        run->status = AwaitStep::Completed;
        return id;
    }

    // Bind a host awaitable to one run's globals.
    std::shared_ptr<AwaitState> bindCoop(int id, const std::string& name) {
        CoopState* run = findCoop(id);
        if (!run) return nullptr;
        auto st = std::make_shared<AwaitState>();
        auto& bs = run->bindings;
        auto it = std::find_if(bs.begin(), bs.end(),
                               [&](const std::pair<std::string, std::shared_ptr<AwaitState>>& b) {
                                   return b.first == name;
                               });
        if (it != bs.end()) it->second = st;   // rebind a name
        else bs.push_back({name, st});
        if (run->globals) {
            auto c = std::make_shared<Value>();
            c->k = VK::Await;
            c->aw() = st;
            run->globals->vars[name] = c;
        }
        return st;
    }

    // Bind `self` plus every field/class-param name of the object's class chain
    // (aliasing the real cells), so a method or property body can use them bare.
    void bindSelf(std::shared_ptr<Env> env, const Value& sv) {
            env->declare("self", sv);
            // Fields (and class params) are visible by name inside a method,
            // aliasing their real cells - so `v = 0` writes the field.
            std::shared_ptr<Object> ob = (sv.k == VK::Object) ? sv.obj() : nullptr;
            if (ob) {
                std::string c = ob->cls;
                for (int depth = 0; depth < 32 && !c.empty(); depth++) {
                    auto it = classes.find(c);
                    if (it == classes.end()) break;
                    ClassDecl* cd = it->second;
                    for (auto& prm : cd->params) {
                        if (prm.kind == ParamKind::Grouped) { for (auto& g : prm.group) env->vars[g] = ob->field(g); }
                        else if (!prm.name.empty()) env->vars[prm.name] = ob->field(prm.name);
                    }
                    for (auto& fd : cd->fields)
                        if (!fd->is_static) env->vars[fd->name] = ob->field(fd->name);
                    std::string next;
                    for (auto& base : cd->inherits) if (classes.count(base)) { next = base; break; }
                    c = next;
                }
            }

}

Value callFunc(const FuncVal& fv, std::vector<Value> args, std::vector<std::string> kwargs, int line) {
        // A function whose body awaits runs on a resumable stack. Calls made
        // while already inside one stay on that stack (suspension keeps them).
        bool resumable = (fv.fn && fv.fn->has_await) || (fv.lam && fv.lam->has_await);
        if (resumable && !curFiber) {
            FuncVal entry = fv;
            return runFiber([this, entry, args = std::move(args), kwargs = std::move(kwargs), line]() mutable {
                return callFunc(entry, std::move(args), std::move(kwargs), line);
            });
        }
        curLine = line;
        if (fv.lam) {
            auto env = child(fv.closure);
            for (size_t i = 0; i < fv.lam->params.size(); ++i)
                env->declare(fv.lam->params[i], i < args.size() ? cloneValue(args[i]) : mkNull());
            FrameGuard frame(*this, "lambda", env);
            Value result;
            bool didReturn = false;
            {
                ExitScope scope(*this);
                result = execBlock(fv.lam->body, env);
                Value rv = scope.take(didReturn);
                if (didReturn) result = std::move(rv);
            }
            return didReturn ? cloneValue(result) : result;
        }
        const FuncDecl& f = *fv.fn;
        checkConstraints(f, args);
        auto env = child(fv.closure);
        for (auto& kv : fv.targs) env->declare(kv.first, kv.second);
        size_t ai = 0;
        for (auto& p : f.params) {
            if (p.kind == ParamKind::Self) {
                bindSelf(env, fv.self ? *fv.self : mkNull());
                continue;
            }
            if (p.kind == ParamKind::Grouped) {
                for (auto& g : p.group) {
                    Value v = ai < args.size() ? args[ai] : (p.default_value ? eval(*p.default_value, env) : defaultForType(p.type));
                    if (ai < args.size() || !p.default_value) ai++;
                    if (p.is_ref && v.k == VK::Ref && v.ref()) env->vars[g] = v.ref();
                    else if (p.type.pointer) { v.ptr = true; env->declare(g, v); }
                    else env->declare(g, coerceToType(p.type, cloneValue(v)));
                }
                continue;
            }
            if (p.is_variadic) {
                Value rest = mkArray();
                while (ai < args.size()) {
                    if (p.type.pointer) { args[ai].ptr = true; rest.arr()->push_back(args[ai]); }
                    else rest.arr()->push_back(cloneValue(args[ai]));
                    ai++;
                }
                env->declare(p.name, rest);
                continue;
            }
            Value v;
            if (ai < args.size()) v = args[ai++];
            else if (p.default_value) v = eval(*p.default_value, env);
            else v = defaultForType(p.type);
            if (p.is_ref && v.k == VK::Ref && v.ref()) {
                env->vars[p.name] = v.ref();   // alias the caller's variable
            } else if (p.type.pointer) {
                v.ptr = true;
                env->declare(p.name, v);    // pointer: alias the pointee
            } else {
                env->declare(p.name, coerceToType(p.type, cloneValue(v)));
            }
        }
        for (auto& nr : f.named_rets) env->declare(nr.name, defaultForType(nr.type));
        FrameGuard frame(*this, f.name, env);
        Value returned;
        bool didReturn = false;
        try {
            ExitScope scope(*this);
            execBlock(f.body, env);
            returned = scope.take(didReturn);
        } catch (RuntimeErr& err) {
            // @Risk Try propagates (an `else` arm can catch it);
            // @Risk Except converts it into an error value.
            if (f.risk_except) return err.err;
            throw;
        }
        if (didReturn) {
            if (f.ret.pointer) { returned.ptr = true; return returned; }
            return coerceToType(f.ret, cloneValue(returned));
        }
        if (!f.named_rets.empty()) {
            Value tup = mkArray();
            for (auto& nr : f.named_rets) {
                Value rv = **env->find(nr.name);
                if (nr.type.pointer) { rv.ptr = true; tup.arr()->push_back(rv); }
                else tup.arr()->push_back(cloneValue(rv));
            }
            return tup;
        }
        return mkNull();
    }

    // Turn `f(x)` into a by-reference binding when the matching parameter is
    // declared ref/out: the argument's variable cell is passed along.
    void prepareRefArgs(const FuncDecl& f, const CallExpr& c, const std::shared_ptr<Env>& env, std::vector<Value>& args) {
        size_t ai = 0;
        for (auto& p : f.params) {
            if (p.kind == ParamKind::Self) continue;
            if (p.kind == ParamKind::Grouped) {
                for (size_t g = 0; g < p.group.size(); ++g, ++ai) {
                    if (p.is_ref && ai < args.size() && ai < c.args.size()) {
                        if (auto* id = as<IdentExpr>(c.args[ai].get())) {
                            Cell* cell = env->find(id->name);
                            if (cell) { Value r; r.k = VK::Ref; r.ref() = *cell; args[ai] = r; }
                        }
                    }
                }
                continue;
            }
            if (p.is_variadic) break;
            if (p.is_ref && ai < args.size() && ai < c.args.size()) {
                if (auto* id = as<IdentExpr>(c.args[ai].get())) {
                    Cell* cell = env->find(id->name);
                    if (cell) { Value r; r.k = VK::Ref; r.ref() = *cell; args[ai] = r; }
                }
            }
            ai++;
        }
    }

    Value callValue(Value callee, std::vector<Value> args, std::vector<std::string> kwargs, int line) {
        if (callee.k == VK::Func && callee.fn()) return callFunc(*callee.fn(), std::move(args), std::move(kwargs), line);
        if (callee.k == VK::Object && callee.obj()) {
            // constructor object call: run InMySelf if present
            return runConstructor(callee.obj(), std::move(args), line);
        }
        curLine = line;
        fail("cannot call value of kind " + std::to_string((int)callee.k));
    }

    // ---- classes ----
    // Default for a declared member: primitives/containers via
    // defaultForType, a class type default-constructs like C++ `T x{}`.
    // A recursive class param (A(B), B(A)) would never terminate in C++
    // either, so it stops at null instead of recursing.
    Value defaultMemberValue(const TypeNode& t, const std::shared_ptr<Env>& env) {
        if (!t.pointer && !t.names.empty() && classes.count(t.names[0])) {
            const std::string& n = t.names[0];
            for (auto& c : constructing) if (c == n) return mkNull();
            constructing.push_back(n);
            Value v = mkNull();
            try { v = instantiate(n, {}, env, 0, typeArgNames(t)); }
            catch (...) { constructing.pop_back(); throw; }
            constructing.pop_back();
            return v;
        }
        return defaultForType(t);
    }

    std::shared_ptr<Object> newObject(const std::string& cls, const std::vector<Value>& args = {},
                                      std::shared_ptr<Env> callEnv = nullptr) {
        auto o = std::make_shared<Object>();
        o->cls = cls;
        auto ci = classes.find(cls);
        if (ci != classes.end()) {
            o->decl = ci->second;
            // C++ initialization order: base subobjects first, then members
            // in declaration order - params (declared first in the generated
            // struct) before fields, which may use them in their initializers.
            for (auto& base : ci->second->inherits) inheritFields(o, base);
            auto e = std::make_shared<Env>();
            e->parent = callEnv;
            size_t ai = 0;
            for (auto& p : ci->second->params) {
                if (p.kind == ParamKind::Self) continue;
                if (p.kind == ParamKind::Grouped) {
                    for (auto& g : p.group) {
                        Cell c = o->field(g);
                        if (ai < args.size()) {
                            Value av = args[ai++];
                            if (p.type.pointer) { av.ptr = true; *c = av; }
                            else *c = cloneValue(av);
                        } else if (p.default_value) *c = eval(*p.default_value, e);
                        else *c = defaultMemberValue(p.type, e);
                        e->vars[g] = c;
                    }
                } else {
                    Cell c = o->field(p.name);
                    if (ai < args.size()) {
                        Value av = args[ai++];
                        if (p.type.pointer) { av.ptr = true; *c = av; }
                        else *c = cloneValue(av);
                    } else if (p.default_value) *c = eval(*p.default_value, e);
                    else *c = defaultMemberValue(p.type, e);
                    e->vars[p.name] = c;
                }
            }
            for (auto& kv : o->fields) e->vars.emplace(kv.first, kv.second);
            for (auto& f : ci->second->fields) {
                auto c = std::make_shared<Value>();
                if (f->init) {
                    Value iv = eval(*f->init, e);
                    if (f->type.pointer) { iv.ptr = true; *c = iv; }
                    else *c = cloneValue(iv);
                }
                else *c = defaultMemberValue(f->type, e);
                o->fields[f->name] = c;
                e->vars[f->name] = c;
            }
        }
        return o;
    }

    void inheritFields(std::shared_ptr<Object> o, const std::string& base) {
        auto bi = classes.find(base);
        if (bi == classes.end()) return;
        for (auto& b : bi->second->inherits) inheritFields(o, b);   // base first
        // The base subobject is built like a new base(): its params exist
        // first (with their defaults), then its field initializers run.
        auto e = std::make_shared<Env>();
        for (auto& kv : o->fields) e->vars[kv.first] = kv.second;
        for (auto& p : bi->second->params) {
            if (p.kind == ParamKind::Self) continue;
            if (p.kind == ParamKind::Grouped) {
                for (auto& g : p.group) {
                    bool existed = o->fields.count(g) != 0;
                    Cell c = o->field(g);
                    if (!existed) {
                        if (p.default_value) *c = eval(*p.default_value, e);
                        else *c = defaultMemberValue(p.type, e);
                    }
                    e->vars[g] = c;
                }
            } else {
                bool existed = o->fields.count(p.name) != 0;
                Cell c = o->field(p.name);
                if (!existed) {
                    if (p.default_value) *c = eval(*p.default_value, e);
                    else *c = defaultMemberValue(p.type, e);
                }
                e->vars[p.name] = c;
            }
        }
        for (auto& f : bi->second->fields) {
            if (o->fields.count(f->name)) continue;
            auto c = std::make_shared<Value>();
            if (f->init) {
                try {
                    Value iv = eval(*f->init, e);
                    if (f->type.pointer) { iv.ptr = true; *c = iv; }
                    else *c = cloneValue(iv);
                } catch (RuntimeErr&) { *c = defaultMemberValue(f->type, e); }
            } else *c = defaultMemberValue(f->type, e);
            o->fields[f->name] = c;
            e->vars[f->name] = c;
        }
    }

    // Type arguments spelled at an instantiation site: Box[Shape] -> Shape.
    std::vector<std::string> typeArgNames(const TypeNode& t) {
        std::vector<std::string> out;
        for (auto& g : t.generics) out.push_back(g->names.empty() ? "" : g->names[0]);
        return out;
    }
    // A template argument written as an expression: Box[Shape](...) / f[3](...).
    std::string exprTypeArg(const Expr& e) {
        if (auto* id = as<IdentExpr>(&e)) return id->name;
        if (auto* i = as<IntLit>(&e)) return std::to_string(i->value);
        if (auto* b = as<BoolLit>(&e)) return b->value ? "true" : "false";
        return "";
    }

    Value instantiate(const std::string& cls, std::vector<Value> args, std::shared_ptr<Env> env,
                      int line = 0, const std::vector<std::string>& targs = {}) {
        auto o = newObject(cls, args, env);
        Value ov; ov.k = VK::Object; ov.obj() = o;
        auto ci = classes.find(cls);
        if (ci == classes.end()) return ov;
        // where T: Base on the class: bind the template params from the type
        // arguments (Box[Shape] b) and check the constraints before running
        // the constructor.
        std::unordered_map<std::string, std::string> bindings;
        for (size_t i = 0; i < ci->second->template_params.size() && i < targs.size(); ++i)
            if (!targs[i].empty()) bindings[ci->second->template_params[i].name] = targs[i];
        checkConstraints(ci->second->constraints, ci->second->template_params,
                         ci->second->params, args, &bindings);
        // constructor
        for (auto& f : ci->second->funcs)
            if (f->is_constructor || f->name == "InMySelf") {
                FuncVal fv; fv.fn = f.get(); fv.closure = globals; fv.self = std::make_shared<Value>(ov);
                std::vector<Value> cargs;
                for (auto& a : args) cargs.push_back(a);
                callFunc(fv, std::move(cargs), {}, line ? line : curLine);
                break;
            }
        return ov;
    }

    Value runConstructor(std::shared_ptr<Object> o, std::vector<Value> args, int line) {
        auto ci = classes.find(o->cls);
        if (ci == classes.end()) return mkNull();
        for (auto& f : ci->second->funcs)
            if (f->is_constructor || f->name == "InMySelf") {
                Value ov; ov.k = VK::Object; ov.obj() = o;
                FuncVal fv; fv.fn = f.get(); fv.closure = globals; fv.self = std::make_shared<Value>(ov);
                callFunc(fv, std::move(args), {}, line);
                break;
            }
        return mkNull();
    }

    FuncDecl* findMethod(const std::string& cls, const std::string& name) {
        auto ci = classes.find(cls);
        if (ci == classes.end()) return nullptr;
        for (auto& f : ci->second->funcs)
            if (f->name == name) return f.get();
        for (auto& b : ci->second->inherits)
            if (auto* m = findMethod(b, name)) return m;
        return nullptr;
    }

    PropertyDecl* findProp(const std::string& cls, const std::string& name) {
        auto ci = classes.find(cls);
        if (ci == classes.end()) return nullptr;
        for (auto& p : ci->second->props)
            if (p->name == name) return p.get();
        for (auto& b : ci->second->inherits)
            if (auto* p = findProp(b, name)) return p;
        return nullptr;
    }

    // ---- error classes ----
    Value makeErrorValue(const TypeNode& type, const std::vector<ExprPtr>& args, const std::shared_ptr<Env>& env, bool warning) {
        std::string name = type.names.empty() ? "Error" : type.names[0];
        auto ei = eclasses.find(name);
        std::string msg = name;
        if (ei != eclasses.end()) {
            auto o = std::make_shared<Object>();
            o->cls = name;
            o->edecl = ei->second;
            for (auto& p : ei->second->params) {
                if (p.kind == ParamKind::Self) continue;
                if (p.kind == ParamKind::Grouped) { for (auto& g : p.group) o->field(g); }
                else o->field(p.name);
            }
            for (auto& f : ei->second->fields) o->fields[f->name] = std::make_shared<Value>(defaultForType(f->type));
            size_t ai = 0;
            for (auto& p : ei->second->params) {
                if (p.kind == ParamKind::Self) continue;
                if (p.kind == ParamKind::Grouped) {
                    for (auto& g : p.group) if (ai < args.size()) *o->field(g) = eval(*args[ai++], env);
                } else if (ai < args.size()) *o->field(p.name) = eval(*args[ai++], env);
            }
            Value ov; ov.k = VK::Object; ov.obj() = o;
            std::vector<Value> vals;
            for (auto& kv : o->fields) vals.push_back(*kv.second);
            msg = formatErrorObject(o, ov);
        }
        if (warning) msg = "warning: " + msg;
        return mkError(msg);
    }

    std::string formatErrorObject(std::shared_ptr<Object> o, Value& ov) {
        if (!o->edecl) return o->cls;
        // Call the output function with the error's own fields, so the message
        // matches what the user passed (e.g. InMySelf(child: self, int(code))).
        std::vector<Value> fargs;
        for (auto& p : o->edecl->params) {
            if (p.kind == ParamKind::Self) continue;
            if (p.kind == ParamKind::Grouped) { for (auto& g : p.group) fargs.push_back(*o->field(g)); }
            else fargs.push_back(*o->field(p.name));
        }
        for (auto& f : o->edecl->funcs) {
            if (f->name == "InMySelf" || f->name == "what" || f->name == "msg") {
                FuncVal fv; fv.fn = f.get(); fv.closure = globals; fv.self = std::make_shared<Value>(ov);
                try {
                    Value r = callFunc(fv, std::move(fargs), {}, curLine);
                    if (r.k == VK::Str) return r.s();
                    if (r.k != VK::Null) return toStr(r);
                } catch (...) {}
            }
        }
        // fall back: class name + constructor arguments, in declaration order
        // (the compiled backend's what() builds the same text)
        std::string r = o->cls;
        bool first = true;
        for (auto& p : o->edecl->params) {
            if (p.kind == ParamKind::Self) continue;
            std::vector<std::string> names = p.kind == ParamKind::Grouped ? p.group : std::vector<std::string>{p.name};
            for (auto& n : names) {
                auto it = o->fields.find(n);
                if (it == o->fields.end()) continue;
                r += first ? "(" : ", ";
                first = false;
                r += toStr(*it->second);
            }
        }
        if (!first) r += ")";
        return r;
    }

    // ---- native members ----
    Value nativeMember(Value& obj, const std::string& name, std::vector<Value> args, bool hasArgs) {
        if (obj.k == VK::Await && obj.aw()) {
            auto aw = obj.aw();
            if (name == "ready") return mkBool(aw->ready);
            if (name == "get") return aw->value;
            if (name == "complete") { if (hasArgs) completeAwait(aw, args[0]); return mkNull(); }
            if (name == "on_complete") {
                if (!hasArgs) fail("on_complete needs a callback");
                Value fn = args[0];
                if (aw->ready) { callCallback(fn); return mkNull(); }
                InterpImpl* self = this;
                aw->callbacks.push_back([self, fn] { self->callCallback(fn); });
                return mkNull();
            }
            fail("awaitable has no member '" + name + "'");
        }
        if (obj.k == VK::Array && obj.arr()) {
            auto& a = *obj.arr();
            if (name == "size" || name == "length") return mkInt((long long)a.size());
            if (name == "empty") return mkBool(a.empty());
            if (name == "push_back") { if (hasArgs) a.push_back(cloneValue(args[0])); return mkNull(); }
            if (name == "pop_back") { if (!a.empty()) a.pop_back(); return mkNull(); }
            if (name == "clear") { a.clear(); return mkNull(); }
            if (name == "front") return a.empty() ? mkNull() : a.front();
            if (name == "back") return a.empty() ? mkNull() : a.back();
            if (name == "at") { long long i = hasArgs ? asInt(args[0]) : 0; if (i < 0 || (size_t)i >= a.size()) fail("array index out of range"); return a[(size_t)i]; }
            if (name == "resize") { if (hasArgs) a.resize((size_t)asInt(args[0])); return mkNull(); }
            if (name == "insert") { if (args.size() >= 2) { size_t p = (size_t)asInt(args[0]); if (p <= a.size()) a.insert(a.begin() + p, cloneValue(args[1])); } return mkNull(); }
            if (name == "erase") { if (hasArgs) { size_t p = (size_t)asInt(args[0]); if (p < a.size()) a.erase(a.begin() + p); } return mkNull(); }
            fail("array has no member '" + name + "'");
        }
        if (obj.k == VK::Str) {
            std::string& s = obj.s();
            if (name == "size" || name == "length") return mkInt((long long)s.size());
            if (name == "empty") return mkBool(s.empty());
            if (name == "c_str") return mkStr(s);
            if (name == "substr") {
                long long pos = args.size() > 0 ? asInt(args[0]) : 0;
                long long len = args.size() > 1 ? asInt(args[1]) : (long long)s.size();
                if (pos < 0 || (size_t)pos > s.size()) fail("substr: position out of range");
                return mkStr(s.substr((size_t)pos, (size_t)len));
            }
            if (name == "find") {
                std::string needle = args.empty() ? "" : toStr(args[0]);
                size_t p = s.find(needle, args.size() > 1 ? (size_t)asInt(args[1]) : 0);
                return mkInt(p == std::string::npos ? -1 : (long long)p);
            }
            if (name == "rfind") {
                std::string needle = args.empty() ? "" : toStr(args[0]);
                size_t p = s.rfind(needle);
                return mkInt(p == std::string::npos ? -1 : (long long)p);
            }
            if (name == "at") {
                long long i = args.empty() ? 0 : asInt(args[0]);
                if (i < 0 || (size_t)i >= s.size()) fail("string index out of range");
                return mkChar((long long)s[(size_t)i]);
            }
            if (name == "front") return s.empty() ? mkNull() : mkChar((long long)s.front());
            if (name == "back") return s.empty() ? mkNull() : mkChar((long long)s.back());
            if (name == "clear") { s.clear(); return mkNull(); }
            if (name == "pop_back") { if (!s.empty()) s.pop_back(); return mkNull(); }
            if (name == "append") { if (hasArgs) s += toStr(args[0]); return mkNull(); }
            if (name == "push_back") {
                if (hasArgs) {
                    if (args[0].k == VK::Str) s += args[0].s();
                    else s += std::string(1, (char)asInt(args[0]));
                }
                return mkNull();
            }
            fail("string has no member '" + name + "'");
        }
        if (obj.k == VK::Object && obj.obj()) {
            // property?
            if (auto* pr = findProp(obj.obj()->cls, name)) {
                FuncVal fv; fv.fn = nullptr; fv.closure = globals; fv.self = std::make_shared<Value>(obj);
                auto env = child(globals);
                bindSelf(env, obj);
                if (hasArgs) {
                    if (pr->type.pointer) { Value av = args[0]; av.ptr = true; env->declare(pr->set_param, av); }
                    else env->declare(pr->set_param, cloneValue(args[0]));
                    { ExitScope scope(*this); execBlock(pr->set_body, env); }
                    return mkNull();
                }
                Value r;
                bool didReturn = false;
                {
                    ExitScope scope(*this);
                    r = execBlock(pr->get_body, env);
                    Value rv = scope.take(didReturn);
                    if (didReturn) r = std::move(rv);
                }
                if (pr->type.pointer) { r.ptr = true; return r; }
                return cloneValue(r);
            }
            auto c = obj.obj()->field(name);
            return *c;
        }
        fail("value has no member '" + name + "'");
    }

    // ---- builtins ----
    bool isBuiltin(const std::string& n) {
        static const char* names[] = {"print", "printl", "input", "inputl", "input_int", "input_float",
                                      "str", "int", "float", "bool", "barrier", "exp"};
        for (auto* x : names) if (n == x) return true;
        return false;
    }

    Value callBuiltin(const std::string& n, std::vector<Value> args) {
        if (n == "barrier") return mkNull();   // no-op: lanes run sequentially on the CPU
        if (n == "print" || n == "printl") {
            for (auto& a : args) {
                // std::cout formatting: bool streams as 1/0, the rest is toStr.
                if (a.k == VK::Bool) std::cout << (a.b ? "1" : "0");
                else std::cout << toStr(a);
            }
            if (n == "printl") std::cout << "\n";
            std::cout.flush();
            return mkNull();
        }
        if (n == "input" || n == "inputl" || n == "input_int" || n == "input_float") {
            if (!interactive)
                fail("input() is not available in the notebook kernel");
            if (!args.empty()) { std::cout << toStr(args[0]); std::cout.flush(); }
            std::string line;
            if (!std::getline(std::cin, line)) line = "";
            if (n == "input_int") return mkInt(std::atoll(line.c_str()));
            if (n == "input_float") return mkFloat(std::atof(line.c_str()));
            return mkStr(line);
        }
        if (n == "str") {
            if (args.empty()) return mkStr("");
            const Value& a = args[0];
            // Mirrors the ijr::to_str overload set: bool is spelled out, a
            // float keeps std::to_string's six decimals, and char promotes to
            // int (the compiled backend's overload resolution).
            switch (a.k) {
                case VK::Bool: return mkStr(a.b ? "true" : "false");
                case VK::Float: return mkStr(std::to_string(a.f));
                case VK::Char: return mkStr(std::to_string((long long)a.i));
                default: return mkStr(toStr(a));
            }
        }
        if (n == "int") {
            if (args.empty()) return mkInt(0);
            if (args[0].k == VK::Str) return mkInt(std::atoll(args[0].s().c_str()));
            return mkInt(asInt(args[0]));
        }
        if (n == "float") {
            if (args.empty()) return mkFloat(0);
            if (args[0].k == VK::Str) return mkFloat(std::atof(args[0].s().c_str()));
            return mkFloat(asFloat(args[0]));
        }
        if (n == "bool") return mkBool(!args.empty() && truthy(args[0]));
        if (n == "exp") return mkFloat(args.empty() ? 1.0 : std::exp(asFloat(args[0])));
        return mkNull();
    }

    // ---- f-strings ----
    ExprPtr parseSubExpr(const std::string& code) {
        std::string src = "func __ijr_f__() -> int:\n    return " + code + "\n";
        try {
            Lexer lex(src);
            Parser p(lex.tokenize());
            p.allow_bare_await();   // the enclosing body decides what await means
            auto sub = p.parse_program();
            if (sub && !sub->free_funcs.empty() && !sub->free_funcs[0]->body.empty()) {
                auto* r = as<ReturnStmt>(sub->free_funcs[0]->body[0].get());
                if (r && r->value) return std::move(r->value);
            }
        } catch (...) {}
        return nullptr;
    }

    Value evalFString(const std::string& text, const std::shared_ptr<Env>& env) {
        std::string out;
        std::string lit;   // literal run, decoded like a normal string
        auto flush = [&]() { out += decodeEscapes(lit); lit.clear(); };
        size_t i = 0;
        while (i < text.size()) {
            char c = text[i];
            if (c == '{' && i + 1 < text.size() && text[i + 1] == '{') { lit += '{'; i += 2; continue; }
            if (c == '}' && i + 1 < text.size() && text[i + 1] == '}') { lit += '}'; i += 2; continue; }
            if (c == '{') {
                int depth = 1;
                size_t j = i + 1;
                bool inStr = false;
                for (; j < text.size(); ++j) {
                    char d = text[j];
                    if (d == '"') inStr = !inStr;
                    if (inStr) continue;
                    if (d == '{') depth++;
                    else if (d == '}') { depth--; if (depth == 0) break; }
                }
                std::string sub = text.substr(i + 1, j - i - 1);
                ExprPtr e = parseSubExpr(sub);
                flush();
                if (e) out += toStr(eval(*e, env));
                else out += "{" + sub + "}";
                i = (j < text.size()) ? j + 1 : text.size();
                continue;
            }
            lit += c;
            ++i;
        }
        flush();
        return mkStr(out);
    }

    // ---- expressions ----
    Value eval(const Expr& e, const std::shared_ptr<Env>& env) {
        curLine = e.line;
        // O(1) dispatch on the node's kind tag (see ast.hpp).
        switch (e.kind()) {
            case EKind::IdentExpr: {
                auto* x = static_cast<const IdentExpr*>(&e);
                return getVar(env, x->name, e.line);
            }
            case EKind::BinaryExpr:
                return evalBinary(static_cast<const BinaryExpr&>(e), env);
            case EKind::IntLit:
                return mkInt(wrap32(static_cast<const IntLit&>(e).value));
            case EKind::AssignExpr: {
                auto* x = static_cast<const AssignExpr*>(&e);
                if (!x->op.empty()) {
                    Value rhs = eval(*x->value, env);
                    return compoundAssign(*x->target, x->op, rhs, env);
                }
                Value v = eval(*x->value, env);
                assign(*x->target, v, env);
                return v;
            }
            case EKind::CallExpr:
                return evalCall(static_cast<const CallExpr&>(e), env);
            case EKind::FloatLit:
                return mkFloat(static_cast<const FloatLit&>(e).value);
            case EKind::BoolLit:
                return mkBool(static_cast<const BoolLit&>(e).value);
            case EKind::StrLit: {
                auto* x = static_cast<const StrLit*>(&e);
                return x->is_fstring ? evalFString(x->value, env) : mkStr(decodeEscapes(x->value));
            }
            case EKind::NullLit:
                return mkNull();
            case EKind::ErrorLit:
                return caught.empty() ? mkStr("") : mkStr(toStr(caught.back()));
            case EKind::SelfExpr: {
                Cell* c = env->find("self");
                if (!c) fail("self used outside a method");
                return **c;
            }
            case EKind::UnaryExpr: {
                auto* x = static_cast<const UnaryExpr*>(&e);
                if (x->op == UnOp::AddrOf) {
                    // &x, &obj.field, &a[i], &Type::static: a reference to the
                    // storage, resolved once.
                    LValue lv = lvalueSlot(*x->operand, env);
                    if (lv.cell) {
                        Value r; r.k = VK::Ref; r.ref() = lv.cell;
                        if (lv.elemArr) { r.arr() = lv.elemArr; r.i = lv.elemIdx; }
                        return r;
                    }
                    return lv.valid ? lv.get() : eval(*x->operand, env);
                }
                Value v = eval(*x->operand, env);
                if (x->op == UnOp::Neg) {
                    if (v.k == VK::Float) return mkFloat(-v.f);
                    if (v.k == VK::Int) return mkInt(wrap32(-v.i));
                    return mkInt(wrap32(-asInt(v)));
                }
                if (x->op == UnOp::Not) return mkBool(!truthy(v));
                if (x->op == UnOp::BitNot) return mkInt(wrap32(~asInt(v)));
                return v;
            }
            case EKind::TernaryExpr: {
                auto* x = static_cast<const TernaryExpr*>(&e);
                return truthy(eval(*x->cond, env)) ? eval(*x->then_e, env) : eval(*x->else_e, env);
            }
            case EKind::TypeNameExpr:
                return mkStr(static_cast<const TypeNameExpr*>(&e)->type.to_str());
            case EKind::FieldNamesExpr: {
                auto* x = static_cast<const FieldNamesExpr*>(&e);
                Value a = mkArray();
                if (!x->type.names.empty()) {
                    auto ci = classes.find(x->type.names[0]);
                    if (ci != classes.end())
                        for (auto& fld : ci->second->fields) a.arr()->push_back(mkStr(fld->name));
                }
                return a;
            }
            case EKind::InsnExpr: {
                auto* x = static_cast<const InsnExpr*>(&e);
                unsigned long long v = x->arg ? (unsigned long long)asInt(eval(*x->arg, env)) : 0;
                if (x->name == "popcnt") return mkInt(__builtin_popcountll(v));
                if (x->name == "clz") return mkInt(v ? __builtin_clzll(v) : 64);
                if (x->name == "ctz") return mkInt(v ? __builtin_ctzll(v) : 64);
                if (x->name == "bswap") return mkInt(__builtin_bswap64(v));
                if (x->name == "rdtsc") { static unsigned long long t = 0; return mkInt(++t); }
                if (x->name == "pause" || x->name == "nop") return mkNull();
                fail("unknown $insn intrinsic '" + x->name + "'");
            }
            case EKind::SyscallExpr: {
                auto* x = static_cast<const SyscallExpr*>(&e);
                std::vector<long long> a;
                for (auto& arg : x->args) a.push_back(asInt(eval(*arg, env)));
                while (a.size() < 7) a.push_back(0);
                return mkInt(::syscall((long)a[0], (long)a[1], (long)a[2], (long)a[3], (long)a[4], (long)a[5], (long)a[6]));
            }
            case EKind::MemberExpr: {
                auto* x = static_cast<const MemberExpr*>(&e);
                Value obj = eval(*x->obj, env);
                return nativeMember(obj, x->member, {}, false);
            }
            case EKind::AwaitExpr: {
                auto* x = static_cast<const AwaitExpr*>(&e);
                return awaitValue(eval(*x->value, env));
            }
            case EKind::DerefExpr: {
                auto* x = static_cast<const DerefExpr*>(&e);
                Value v = eval(*x->operand, env);
                if (v.k == VK::Ref && v.ref()) return *v.ref();
                v.ptr = false;   // *p is the pointee, not the pointer
                return v;
            }
            case EKind::IndexExpr: {
                auto* x = static_cast<const IndexExpr*>(&e);
                Value obj = eval(*x->obj, env);
                if (obj.k == VK::Func) {
                    // value-generic application f[3] / f[1, 2] -> bind template
                    // params by position (each argument evaluated once)
                    auto fv = std::make_shared<FuncVal>(*obj.fn());
                    if (fv->fn) {
                        for (auto& arg : x->args) {
                            size_t pos = fv->targs.size();
                            if (pos >= fv->fn->template_params.size()) break;
                            fv->targs[fv->fn->template_params[pos].name] = eval(*arg, env);
                        }
                    }
                    return mkFunc(fv);
                }
                if (obj.k == VK::Object && obj.obj() && !obj.ptr) {
                    if (FuncDecl* fn = findMethod(obj.obj()->cls, "[]")) {
                        std::vector<Value> iargs;
                        for (auto& arg : x->args) iargs.push_back(eval(*arg, env));
                        FuncVal fv; fv.fn = fn; fv.closure = globals; fv.self = std::make_shared<Value>(obj);
                        return callFunc(fv, std::move(iargs), {}, x->line);
                    }
                }
                Value idx = x->args.empty() ? mkNull() : eval(*x->args[0], env);
                if (isElemPtr(obj)) {   // p[1] on a pointer into an array
                    long long i = obj.i + asInt(idx);
                    if (i < 0 || (size_t)i >= obj.arr()->size()) fail("array index out of range (" + std::to_string(i) + ")");
                    return (*obj.arr())[(size_t)i];
                }
                if (obj.k == VK::Array && obj.arr()) {
                    long long i = asInt(idx);
                    if (i < 0 || (size_t)i >= obj.arr()->size()) fail("array index out of range (" + std::to_string(i) + ")");
                    return (*obj.arr())[(size_t)i];
                }
                if (obj.k == VK::Str) {
                    long long i = asInt(idx);
                    if (i < 0 || (size_t)i >= obj.s().size()) fail("string index out of range");
                    return mkChar((long long)obj.s()[(size_t)i]);
                }
                fail("cannot index this value");
            }
            case EKind::NewExpr: {
                auto* x = static_cast<const NewExpr*>(&e);
                std::vector<Value> args;
                for (auto& a : x->args) args.push_back(eval(*a, env));
                std::string name = x->type.names.empty() ? "" : x->type.names[0];
                if (eclasses.count(name)) {
                    return mkError(name + "()");
                }
                Value r = instantiate(name, args, env, e.line, typeArgNames(x->type));
                r.ptr = true;   // new T yields a T*
                return r;
            }
            case EKind::AllocExpr: {
                auto* x = static_cast<const AllocExpr*>(&e);
                std::string name = x->type.names.empty() ? "" : x->type.names[0];
                if (classes.count(name)) {
                    Value r = instantiate(name, {}, env, e.line, typeArgNames(x->type));
                    r.ptr = true;   // alloc(T) yields a T*
                    return r;
                }
                return mkNull();
            }
            case EKind::ArrayLit: {
                Value a = mkArray();
                for (auto& it : static_cast<const ArrayLit*>(&e)->items) a.arr()->push_back(cloneValue(eval(*it, env)));
                return a;
            }
            case EKind::TupleExpr: {
                Value a = mkArray();
                for (auto& it : static_cast<const TupleExpr*>(&e)->items) a.arr()->push_back(cloneValue(eval(*it, env)));
                return a;
            }
            case EKind::LambdaExpr: {
                auto* x = static_cast<const LambdaExpr*>(&e);
                auto fv = std::make_shared<FuncVal>();
                fv->lam = x;
                fv->closure = env;
                return mkFunc(fv);
            }
            case EKind::ElseExpr: {
                auto* x = static_cast<const ElseExpr*>(&e);
                return evalWithElse(*x->value, env, x->els);
            }
            case EKind::CallErrExpr: {
                auto* x = static_cast<const CallErrExpr*>(&e);
                return makeErrorValue(x->type, x->args, env, x->warning);
            }
        }
        fail("unsupported expression in the interpreter");
    }

    Value evalBinary(const BinaryExpr& b, const std::shared_ptr<Env>& env) {
        if (b.op == BinOp::And) {
            Value l = eval(*b.l, env);
            if (!truthy(l)) return mkBool(false);
            return mkBool(truthy(eval(*b.r, env)));
        }
        if (b.op == BinOp::Or) {
            Value l = eval(*b.l, env);
            if (truthy(l)) return mkBool(true);
            return mkBool(truthy(eval(*b.r, env)));
        }
        Value l = eval(*b.l, env);
        Value r = eval(*b.r, env);
        return applyBinary(b.op, l, r);
    }

    // The operator method name for a binary op, if Ijr lets a class overload
    // it (func ==(child: self, T(o)) -> bool becomes C++ operator==).
    static const char* overloadName(BinOp op) {
        switch (op) {
            case BinOp::Add: return "+";
            case BinOp::Sub: return "-";
            case BinOp::Mul: return "*";
            case BinOp::Div: return "/";
            case BinOp::IntDiv: return "//";
            case BinOp::Eq: return "==";
            case BinOp::Ne: return "!=";
            case BinOp::Lt: return "<";
            case BinOp::Gt: return ">";
            case BinOp::Le: return "<=";
            case BinOp::Ge: return ">=";
            default: return nullptr;
        }
    }

    // Call a user-defined operator method on the left operand, like C++
    // operator overloading. Pointers are excluded: comparing them must stay
    // address comparison, not call the pointee's operator.
    bool tryOperator(const Value& a, const Value& b, const std::string& op, Value& out) {
        if (a.k != VK::Object || !a.obj() || a.ptr) return false;
        FuncDecl* fn = findMethod(a.obj()->cls, op);
        if (!fn) return false;
        FuncVal fv;
        fv.fn = fn;
        fv.closure = globals;
        fv.self = std::make_shared<Value>(a);
        out = callFunc(fv, {b}, {}, curLine);
        return true;
    }

    // The arithmetic itself, shared by binary expressions and compound
    // assignment (x += e computes x + e with the same rules).
    Value applyBinary(BinOp op, const Value& l, const Value& r) {
        // A class operator method wins over the built-in meaning.
        if (const char* name = overloadName(op)) {
            Value out;
            if (tryOperator(l, r, name, out)) return out;
        }
        switch (op) {
            case BinOp::Add:
                if (isElemPtr(l)) return elemPtrShift(l, asInt(r));
                if (isElemPtr(r)) return elemPtrShift(r, asInt(l));
                if (l.k == VK::Str || r.k == VK::Str) return mkStr(toStr(l) + toStr(r));
                if (l.k == VK::Float || r.k == VK::Float) return mkFloat(asFloat(l) + asFloat(r));
                return mkInt(wrap32(asInt(l) + asInt(r)));
            case BinOp::Sub:
                if (isElemPtr(l)) {
                    if (isElemPtr(r) && r.arr() == l.arr()) return mkInt(l.i - r.i);   // pointer difference
                    return elemPtrShift(l, -asInt(r));
                }
                if (l.k == VK::Float || r.k == VK::Float) return mkFloat(asFloat(l) - asFloat(r));
                return mkInt(wrap32(asInt(l) - asInt(r)));
            case BinOp::Mul:
                if (l.k == VK::Float || r.k == VK::Float) return mkFloat(asFloat(l) * asFloat(r));
                return mkInt(wrap32(asInt(l) * asInt(r)));
            case BinOp::Div:
            case BinOp::IntDiv:
                if (l.k == VK::Float || r.k == VK::Float) return mkFloat(asFloat(l) / asFloat(r));
                if (asInt(r) == 0) fail("division by zero");
                return mkInt(wrap32(asInt(l) / asInt(r)));
            case BinOp::Mod:
                // C++ has no floating-point %, and the compiled backend
                // rejects it; do not silently truncate to int here.
                if (l.k == VK::Float || r.k == VK::Float) fail("modulo needs integer operands");
                if (asInt(r) == 0) fail("modulo by zero");
                return mkInt(wrap32(asInt(l) % asInt(r)));
            case BinOp::BitAnd: return mkInt(wrap32(asInt(l) & asInt(r)));
            case BinOp::BitOr: return mkInt(wrap32(asInt(l) | asInt(r)));
            case BinOp::BitXor: return mkInt(wrap32(asInt(l) ^ asInt(r)));
            case BinOp::Shl: return mkInt(wrap32(asInt(l) << (asInt(r) & 63)));
            case BinOp::Shr: return mkInt(wrap32(asInt(l) >> (asInt(r) & 63)));
            case BinOp::Eq: return mkBool(equals(l, r));
            case BinOp::Ne: return mkBool(!equals(l, r));
            case BinOp::Lt: return mkBool(less(l, r));
            case BinOp::Gt: return mkBool(less(r, l));
            case BinOp::Le: return mkBool(!less(r, l));
            case BinOp::Ge: return mkBool(!less(l, r));
            default: break;
        }
        return mkNull();
    }

    bool equals(const Value& a, const Value& b) {
        // bool is an integer in C++ (true == 1), so fold it into the numeric
        // comparison along with int/float/char.
        auto numeric = [](const Value& v) { return isNum(v) || v.k == VK::Bool; };
        if (numeric(a) && numeric(b)) return asFloat(a) == asFloat(b);
        if (a.k == VK::Char && b.k == VK::Str) return toStr(a) == b.s();
        if (a.k == VK::Str && b.k == VK::Char) return a.s() == toStr(b);
        if (a.k != b.k) return false;
        switch (a.k) {
            case VK::Null: return true;
            case VK::Int: return a.i == b.i;
            case VK::Float: return a.f == b.f;
            case VK::Bool: return a.b == b.b;
            case VK::Str: return a.s() == b.s();
            case VK::Error: return a.s() == b.s();
            // Pointers compare by identity (the address), not by what they
            // point at. A value object may define its own operator==.
            case VK::Object: {
                if (a.ptr || b.ptr) return a.ptr && b.ptr && a.obj() == b.obj();
                Value out;
                if (tryOperator(a, b, "==", out)) return truthy(out);
                return false;
            }
            case VK::Array: {
                // array[T] is a std::vector: value arrays compare element-wise
                // (C++ operator==), pointer arrays compare addresses.
                if (a.ptr || b.ptr) return a.ptr && b.ptr && a.arr() == b.arr();
                if (!a.arr() || !b.arr()) return a.arr() == b.arr();
                if (a.arr()->size() != b.arr()->size()) return false;
                for (size_t i = 0; i < a.arr()->size(); ++i)
                    if (!equals((*a.arr())[i], (*b.arr())[i])) return false;
                return true;
            }
            case VK::Ref: return a.ref() == b.ref();
            default: return false;
        }
    }

    // The address a pointer value denotes, for ordering. `null` is address 0
    // (like nullptr); isPtr says whether the value can take part in pointer
    // comparison at all.
    static const void* ptrAddress(const Value& v, bool& isPtr) {
        switch (v.k) {
            case VK::Ref: isPtr = true; return v.ref().get();
            case VK::Object: if (v.ptr) { isPtr = true; return v.obj().get(); } break;
            case VK::Array: if (v.ptr) { isPtr = true; return v.arr().get(); } break;
            case VK::Null: isPtr = true; return nullptr;
            default: break;
        }
        isPtr = false;
        return nullptr;
    }

    // A pointer into an array: a Ref that knows its array and element index.
    static bool isElemPtr(const Value& v) { return v.k == VK::Ref && v.arr() != nullptr; }

    // Move such a pointer by n elements. The result must stay inside the
    // array: one past the end has no element to name, and the interpreter
    // bounds-checks rather than exposing an address.
    Value elemPtrShift(const Value& p, long long n) {
        long long i = p.i + n;
        if (i < 0 || (size_t)i >= p.arr()->size()) fail("pointer arithmetic out of range");
        Value out = p;
        out.i = i;
        // p's payload is shared with the copy; detach before rebinding ref so
        // the original pointer value keeps its own cell.
        if (out.p) out.p = std::make_shared<ValuePayload>(*out.p);
        out.ref() = Cell(p.arr(), &(*p.arr())[(size_t)i]);
        return out;
    }

    bool less(const Value& a, const Value& b) {
        // bool is an integer in C++ too (true < 2), so compare it numerically.
        auto numeric = [](const Value& v) { return isNum(v) || v.k == VK::Bool; };
        if (numeric(a) && numeric(b)) return asFloat(a) < asFloat(b);
        if (a.k == VK::Str && b.k == VK::Str) return a.s() < b.s();
        // Pointers compare by address, like the compiled backend. The
        // addresses are the interpreter's own allocation identities, so the
        // ordering axioms hold, but a specific order need not match C++.
        bool ap = false, bp = false;
        const void* pa = ptrAddress(a, ap);
        const void* pb = ptrAddress(b, bp);
        if (ap && bp) return std::less<const void*>()(pa, pb);
        // A value object may define its own operator<.
        if (a.k == VK::Object && b.k == VK::Object && !a.ptr && !b.ptr) {
            Value out;
            if (tryOperator(a, b, "<", out)) return truthy(out);
        }
        // Value arrays order lexicographically like std::vector.
        if (a.k == VK::Array && b.k == VK::Array && !a.ptr && !b.ptr && a.arr() && b.arr()) {
            size_t n = std::min(a.arr()->size(), b.arr()->size());
            for (size_t i = 0; i < n; ++i) {
                if (less((*a.arr())[i], (*b.arr())[i])) return true;
                if (less((*b.arr())[i], (*a.arr())[i])) return false;
            }
            return a.arr()->size() < b.arr()->size();
        }
        return asInt(a) < asInt(b);
    }

    static bool is_lvalue(const Expr& e) {
        return as<IdentExpr>(&e) || as<MemberExpr>(&e) ||
               as<IndexExpr>(&e) || as<DerefExpr>(&e);
    }

    // A resolved lvalue: the storage an expression names, readable and
    // writable through captured state. Subexpressions are evaluated when the
    // slot is resolved, exactly once, so writing a value type (str) back does
    // not evaluate the container again. `valid` is false when the expression
    // has no direct storage (a call, a template argument, ...): callers then
    // fall back to the ordinary evaluate-then-assign path.
    struct LValue {
        bool valid = false;
        Cell cell;   // the storage cell, when the lvalue is backed by one
        // When the storage is an element of an array, the array and the index:
        // the address of it (&a[i]) yields a pointer that can move to the
        // siblings (p + 1, p[1]), as a C++ pointer into the array does.
        std::shared_ptr<std::vector<Value>> elemArr;
        long long elemIdx = -1;
        std::function<Value()> get;
        std::function<void(Value)> set;
    };

    LValue lvalueSlot(const Expr& e, const std::shared_ptr<Env>& env) {
        LValue r;
        if (auto* id = as<IdentExpr>(&e)) {
            Cell* pc = env->find(id->name);
            if (pc) {
                Cell c = *pc;   // the lambdas below outlive the lookup
                r.valid = true;
                r.cell = c;
                r.get = [c] { return *c; };
                r.set = [c](Value v) { *c = std::move(v); };
                return r;
            }
            size_t p = id->name.find("::");
            if (p != std::string::npos) {
                std::string type = id->name.substr(0, p);
                std::string member = id->name.substr(p + 2);
                auto ci = classes.find(type);
                if (ci != classes.end())
                    for (auto& f : ci->second->fields)
                        if (f->name == member && f->is_static) {
                            auto it = staticFields.find(id->name);
                            if (it == staticFields.end())
                                it = staticFields.emplace(id->name, std::make_shared<Value>(f->init ? eval(*f->init, globals)
                                                                                                  : defaultForType(f->type))).first;
                            Cell s = it->second;
                            r.valid = true;
                            r.cell = s;
                            r.get = [s] { return *s; };
                            r.set = [s](Value v) { *s = std::move(v); };
                            return r;
                        }
            }
            return r;
        }
        if (auto* m = as<MemberExpr>(&e)) {
            Value obj = eval(*m->obj, env);          // once
            if (obj.k == VK::Object && obj.obj()) {
                if (findProp(obj.obj()->cls, m->member)) {
                    // property: go through its getter/setter with this object
                    std::string name = m->member;
                    r.valid = true;
                    r.get = [this, obj, name]() mutable { return nativeMember(obj, name, {}, false); };
                    r.set = [this, obj, name](Value v) mutable { nativeMember(obj, name, {std::move(v)}, true); };
                    return r;
                }
                Cell c = obj.obj()->field(m->member);
                r.valid = true;
                r.cell = c;
                r.get = [c] { return *c; };
                r.set = [c](Value v) { *c = std::move(v); };
            }
            return r;
        }
        if (auto* ix = as<IndexExpr>(&e)) {
            if (ix->args.size() != 1) return r;
            LValue base = lvalueSlot(*ix->obj, env);
            Value obj = base.valid ? base.get() : eval(*ix->obj, env);
            Value idx = eval(*ix->args[0], env);     // once
            if (isElemPtr(obj)) {                   // p[i] on a pointer into an array
                long long i = obj.i + asInt(idx);
                if (i < 0 || (size_t)i >= obj.arr()->size()) return r;
                auto arr = obj.arr();
                size_t at = (size_t)i;
                r.valid = true;
                r.cell = Cell(arr, &(*arr)[at]);
                r.elemArr = arr;
                r.elemIdx = i;
                r.get = [arr, at] { return (*arr)[at]; };
                r.set = [arr, at](Value v) { (*arr)[at] = std::move(v); };
                return r;
            }
            if (obj.k == VK::Array && obj.arr()) {
                long long i = asInt(idx);
                if (i < 0 || (size_t)i >= obj.arr()->size()) return r;
                auto arr = obj.arr();
                size_t at = (size_t)i;
                r.valid = true;
                // aliasing shared_ptr: a cell that IS the vector element
                r.cell = Cell(arr, &(*arr)[at]);
                r.elemArr = arr;
                r.elemIdx = (long long)at;
                r.get = [arr, at] { return (*arr)[at]; };
                r.set = [arr, at](Value v) { (*arr)[at] = std::move(v); };
            }
            return r;
        }
        if (auto* d = as<DerefExpr>(&e)) {
            Value pv = eval(*d->operand, env);       // once
            if (pv.k == VK::Ref && pv.ref()) {
                Cell c = pv.ref();
                r.valid = true;
                r.cell = c;
                r.get = [c] { return *c; };
                r.set = [c](Value v) { *c = std::move(v); };
            }
            return r;
        }
        // a.front() / a.back() / a.at(i) return a reference in C++.
        if (auto* call = as<CallExpr>(&e)) {
            auto* m = as<MemberExpr>(call->callee.get());
            if (!m) return r;
            LValue base = lvalueSlot(*m->obj, env);
            Value obj = base.valid ? base.get() : eval(*m->obj, env);
            if (obj.k == VK::Str) {
                long long i = -1;
                if (m->member == "front") i = 0;
                else if (m->member == "back") i = (long long)obj.s().size() - 1;
                else if (m->member == "at" && !call->args.empty()) i = asInt(eval(*call->args[0], env));
                return strCharSlot(base, obj, i);
            }
            if (obj.k != VK::Array || !obj.arr()) return r;
            size_t at;
            if (m->member == "front") { if (obj.arr()->empty()) return r; at = 0; }
            else if (m->member == "back") { if (obj.arr()->empty()) return r; at = obj.arr()->size() - 1; }
            else if (m->member == "at" && !call->args.empty()) {
                long long i = asInt(eval(*call->args[0], env));
                if (i < 0 || (size_t)i >= obj.arr()->size()) return r;
                at = (size_t)i;
            } else return r;
            auto arr = obj.arr();
            r.valid = true;
            r.cell = Cell(arr, &(*arr)[at]);
            r.elemArr = arr;
            r.elemIdx = (long long)at;
            r.get = [arr, at] { return (*arr)[at]; };
            r.set = [arr, at](Value v) { (*arr)[at] = std::move(v); };
            return r;
        }
        return r;
    }

    // at()/front()/back() of a str return a char reference in C++.
    LValue strCharSlot(LValue base, const Value& s, long long i) {
        LValue r;
        if (!base.valid || i < 0 || (size_t)i >= s.s().size()) return r;
        r.valid = true;
        r.get = [base, i]() { Value cur = base.get(); return mkChar((long long)cur.s()[(size_t)i]); };
        r.set = [base, i](Value v) {
            Value cur = base.get();
            if ((size_t)i < cur.s().size()) { cur.s()[(size_t)i] = (char)asInt(v); base.set(cur); }
        };
        return r;
    }

    // Assign into the storage a value denotes: the cell of a Ref, or the
    // pointee object of a marked pointer (the *p = v rule). Assigning to a
    // plain temporary is discarded, like a C++ prvalue.
    void assignThrough(const Value& target, Value v) {
        if (target.k == VK::Ref && target.ref()) { *target.ref() = cloneValue(v); return; }
        if (target.ptr && target.k == VK::Object && target.obj() && v.k == VK::Object && v.obj()) {
            if (target.obj() == v.obj()) return;
            Value c = cloneValue(v);
            for (auto& kv : c.obj()->fields) *target.obj()->field(kv.first) = *kv.second;
        }
    }

    // Read the value such a storage value names.
    Value readThrough(const Value& target) {
        if (target.k == VK::Ref && target.ref()) return *target.ref();
        return target;
    }

    void assign(const Expr& target, Value v, const std::shared_ptr<Env>& env) {
        if (auto* id = as<IdentExpr>(&target)) {
            Cell* c = env->find(id->name);
            if (!c) {
                size_t p = id->name.find("::");
                if (p != std::string::npos) {
                    auto ci = classes.find(id->name.substr(0, p));
                    std::string member = id->name.substr(p + 2);
                    if (ci != classes.end())
                        for (auto& f : ci->second->fields)
                            if (f->name == member && f->is_static) {
                                auto it = staticFields.find(id->name);
                                if (it == staticFields.end())
                                    it = staticFields.emplace(id->name, std::make_shared<Value>(f->init ? eval(*f->init, globals)
                                                                                                      : defaultForType(f->type))).first;
                                *it->second = cloneValue(v);
                                return;
                            }
                }
                env->declare(id->name, cloneValue(v));
                return;
            }
            **c = sliceToHeld(**c, cloneValue(v));
            return;
        }
        if (auto* m = as<MemberExpr>(&target)) {
            Value obj = eval(*m->obj, env);
            if (obj.k == VK::Object && obj.obj()) {
                if (auto* pr = findProp(obj.obj()->cls, m->member)) {
                    auto e = child(globals);
                    bindSelf(e, obj);
                    if (pr->type.pointer) { v.ptr = true; e->declare(pr->set_param, v); }
                    else e->declare(pr->set_param, coerceToType(pr->type, cloneValue(v)));
                    { ExitScope scope(*this); execBlock(pr->set_body, e); }
                    return;
                }
                if (fieldIsPointer(*obj.obj(), m->member)) { v.ptr = true; *obj.obj()->field(m->member) = v; }
                else {
                    Cell fc = obj.obj()->field(m->member);
                    *fc = sliceToHeld(*fc, cloneValue(v));
                }
                return;
            }
            fail("cannot assign member on this value");
        }
        if (auto* ix = as<IndexExpr>(&target)) {
            Value idx = ix->args.empty() ? mkNull() : eval(*ix->args[0], env);   // once
            LValue slot = ix->args.size() == 1 ? lvalueSlot(*ix->obj, env) : LValue{};
            Value obj = slot.valid ? slot.get() : eval(*ix->obj, env);
            if (obj.k == VK::Object && obj.obj() && !obj.ptr) {
                if (FuncDecl* fn = findMethod(obj.obj()->cls, "[]")) {
                    std::vector<Value> iargs;
                    if (!ix->args.empty()) iargs.push_back(idx);
                    for (size_t k = 1; k < ix->args.size(); ++k) iargs.push_back(eval(*ix->args[k], env));
                    FuncVal fv; fv.fn = fn; fv.closure = globals; fv.self = std::make_shared<Value>(obj);
                    assignThrough(callFunc(fv, std::move(iargs), {}, ix->line), v);
                    return;
                }
            }
            if (isElemPtr(obj)) {   // p[i] = v on a pointer into an array
                long long i = obj.i + asInt(idx);
                if (i < 0 || (size_t)i >= obj.arr()->size()) fail("array assignment out of range");
                (*obj.arr())[(size_t)i] = cloneValue(v);
                return;
            }
            if (obj.k == VK::Array && obj.arr()) {
                long long i = asInt(idx);
                if (i < 0 || (size_t)i >= obj.arr()->size()) fail("array assignment out of range");
                (*obj.arr())[(size_t)i] = sliceToHeld((*obj.arr())[(size_t)i], cloneValue(v));
                return;
            }
            if (obj.k == VK::Str) {
                long long i = asInt(idx);
                if (i < 0 || (size_t)i >= obj.s().size()) fail("string assignment out of range");
                obj.s()[(size_t)i] = v.k == VK::Str && !v.s().empty() ? v.s()[0] : (char)asInt(v);
                if (slot.valid) slot.set(obj);   // str is a value type - write it back
                else assign(*ix->obj, obj, env);
                return;
            }
            fail("cannot index-assign this value");
        }
        if (auto* d = as<DerefExpr>(&target)) {
            Value pv = eval(*d->operand, env);
            if (pv.k == VK::Ref && pv.ref()) { *pv.ref() = sliceToHeld(*pv.ref(), cloneValue(v)); return; }
            // *p where p points at an object: C++ copy-assigns into the
            // pointee, keeping its identity, so other aliases of p observe it.
            if (pv.k == VK::Object && pv.obj() && v.k == VK::Object && v.obj()) {
                if (pv.obj() == v.obj()) return;   // self-assignment
                Value c = cloneValue(v);
                for (auto& kv : c.obj()->fields) {
                    Cell dst = pv.obj()->field(kv.first);
                    *dst = *kv.second;
                }
                return;
            }
            assign(*d->operand, v, env);
            return;
        }
        // a.front() = x and friends: the call names an element in C++.
        LValue lv = lvalueSlot(target, env);
        if (lv.valid) { lv.set(cloneValue(v)); return; }
        fail("unsupported assignment target");
    }

    // x op= e: like assign(), but the target's subexpressions (a and i in
    // a[i] op= e) are evaluated exactly once, as in C++.
    Value compoundAssign(const Expr& target, const std::string& op, Value rhs, const std::shared_ptr<Env>& env) {
        BinOp bop = compoundOp(op);
        if (auto* id = as<IdentExpr>(&target)) {
            Cell* c = env->find(id->name);
            if (!c) {
                // static field: Type::name
                size_t p = id->name.find("::");
                if (p != std::string::npos) {
                    auto ci = classes.find(id->name.substr(0, p));
                    std::string member = id->name.substr(p + 2);
                    if (ci != classes.end())
                        for (auto& f : ci->second->fields)
                            if (f->name == member && f->is_static) {
                                auto it = staticFields.find(id->name);
                                if (it == staticFields.end())
                                    it = staticFields.emplace(id->name, std::make_shared<Value>(f->init ? eval(*f->init, globals)
                                                                                                      : defaultForType(f->type))).first;
                                Value nv = applyBinary(bop, *it->second, rhs);
                                *it->second = cloneValue(nv);
                                return nv;
                            }
                }
                fail("undefined name '" + id->name + "' in compound assignment");
            }
            Value nv = applyBinary(bop, **c, rhs);
            **c = cloneValue(nv);
            return nv;
        }
        if (auto* m = as<MemberExpr>(&target)) {
            Value obj = eval(*m->obj, env);          // once
            if (obj.k == VK::Object && obj.obj()) {
                if (findProp(obj.obj()->cls, m->member)) {
                    Value cur = nativeMember(obj, m->member, {}, false);
                    Value nv = applyBinary(bop, cur, rhs);
                    nativeMember(obj, m->member, {nv}, true);
                    return nv;
                }
                Cell c = obj.obj()->field(m->member);
                Value nv = applyBinary(bop, *c, rhs);
                if (fieldIsPointer(*obj.obj(), m->member)) { nv.ptr = true; *c = nv; }
                else *c = cloneValue(nv);
                return nv;
            }
            fail("cannot assign member on this value");
        }
        if (auto* ix = as<IndexExpr>(&target)) {
            if (ix->args.size() != 1) fail("template arguments cannot be assigned");
            Value idx = eval(*ix->args[0], env);     // once
            LValue slot = lvalueSlot(*ix->obj, env); // once
            Value obj = slot.valid ? slot.get() : eval(*ix->obj, env);
            if (obj.k == VK::Object && obj.obj() && !obj.ptr) {
                if (FuncDecl* fn = findMethod(obj.obj()->cls, "[]")) {
                    FuncVal fv; fv.fn = fn; fv.closure = globals; fv.self = std::make_shared<Value>(obj);
                    Value res = callFunc(fv, {idx}, {}, ix->line);
                    Value nv = applyBinary(bop, readThrough(res), rhs);
                    assignThrough(res, nv);
                    return nv;
                }
            }
            if (isElemPtr(obj)) {   // p[i] op= v on a pointer into an array
                long long i = obj.i + asInt(idx);
                if (i < 0 || (size_t)i >= obj.arr()->size()) fail("array assignment out of range");
                Value nv = applyBinary(bop, (*obj.arr())[(size_t)i], rhs);
                (*obj.arr())[(size_t)i] = cloneValue(nv);
                return nv;
            }
            if (obj.k == VK::Array && obj.arr()) {
                long long i = asInt(idx);
                if (i < 0 || (size_t)i >= obj.arr()->size()) fail("array assignment out of range");
                Value nv = applyBinary(bop, (*obj.arr())[(size_t)i], rhs);
                (*obj.arr())[(size_t)i] = cloneValue(nv);
                return nv;
            }
            if (obj.k == VK::Str) {
                long long i = asInt(idx);
                if (i < 0 || (size_t)i >= obj.s().size()) fail("string assignment out of range");
                Value nv = applyBinary(bop, mkChar((long long)obj.s()[(size_t)i]), rhs);
                obj.s()[(size_t)i] = (char)asInt(nv);
                if (slot.valid) slot.set(obj);   // str is a value type - write it back
                else assign(*ix->obj, obj, env);
                return nv;
            }
            fail("cannot index-assign this value");
        }
        if (auto* d = as<DerefExpr>(&target)) {
            Value pv = eval(*d->operand, env);       // once
            if (pv.k == VK::Ref && pv.ref()) {
                Value nv = applyBinary(bop, *pv.ref(), rhs);
                *pv.ref() = cloneValue(nv);
                return nv;
            }
            fail("cannot compound-assign through this dereference");
        }
        LValue lv = lvalueSlot(target, env);
        if (lv.valid) {
            Value nv = applyBinary(bop, lv.get(), rhs);
            lv.set(cloneValue(nv));
            return nv;
        }
        fail("unsupported compound assignment target");
    }

    BinOp compoundOp(const std::string& op) {
        if (op == "+=") return BinOp::Add;
        if (op == "-=") return BinOp::Sub;
        if (op == "*=") return BinOp::Mul;
        if (op == "/=") return BinOp::Div;
        if (op == "%=") return BinOp::Mod;
        if (op == "&=") return BinOp::BitAnd;
        if (op == "|=") return BinOp::BitOr;
        if (op == "^=") return BinOp::BitXor;
        if (op == "<<=") return BinOp::Shl;
        if (op == ">>=") return BinOp::Shr;
        fail("unknown compound assignment operator " + op);
    }

    Value evalCall(const CallExpr& c, const std::shared_ptr<Env>& env) {
        std::vector<Value> args;
        for (auto& a : c.args) args.push_back(eval(*a, env));

        // member call: obj.method(...)
        if (auto* m = as<MemberExpr>(c.callee.get())) {
            Value obj = eval(*m->obj, env);
            if (obj.k == VK::Object && obj.obj()) {
                if (auto* fn = findMethod(obj.obj()->cls, m->member)) {
                    prepareRefArgs(*fn, c, env, args);
                    FuncVal fv; fv.fn = fn; fv.closure = globals; fv.self = std::make_shared<Value>(obj);
                    return callFunc(fv, std::move(args), c.kwargs, c.line);
                }
                if (m->member == "emit") return mkNull();   // signals are a no-op when debugging
            }
            Value r = nativeMember(obj, m->member, args, !args.empty());
            // str is a value type: push_back/append mutate a copy here - put it back.
            if (obj.k == VK::Str && is_lvalue(*m->obj)) assign(*m->obj, obj, env);
            return r;
        }

        // plain name call
        if (auto* id = as<IdentExpr>(c.callee.get())) {
            const std::string& name = id->name;
            if (isBuiltin(name)) return callBuiltin(name, args);
            // Awaitable runtime hook (the generated runtime's ijr::after).
            if (name == "ijr::after") {
                if (args.size() != 2) fail("ijr::after needs (ticks, value)");
                auto aw = std::make_shared<AwaitState>();
                aw->ticks = asInt(args[0]);
                aw->value = args[1];
                if (aw->ticks <= 0) aw->ready = true;
                else awaitables.push_back(aw);
                Value r; r.k = VK::Await; r.aw() = aw;
                return r;
            }
            // A callback-driven source: the event loop runs the closure after
            // `ticks` turns and completes the handle with its result.
            if (name == "ijr::after_fn") {
                if (args.size() != 2) fail("ijr::after_fn needs (ticks, callback)");
                auto aw = std::make_shared<AwaitState>();
                long long left = asInt(args[0]);
                Value fn = args[1];
                std::weak_ptr<AwaitState> weak = aw;
                InterpImpl* self = this;
                aw->source = [weak, left, fn, self]() mutable -> bool {
                    if (left > 0) --left;
                    if (left > 0) return false;
                    auto st = weak.lock();
                    if (!st || st->ready) return true;
                    st->value = self->callCallback(fn);
                    return true;
                };
                awaitables.push_back(aw);
                Value r; r.k = VK::Await; r.aw() = aw;
                return r;
            }
            // static method: Type::method(...)
            size_t p = name.find("::");
            if (p != std::string::npos) {
                std::string type = name.substr(0, p);
                std::string member = name.substr(p + 2);
                auto ci = classes.find(type);
                if (ci != classes.end()) {
                    for (auto& f : ci->second->funcs)
                        if (f->name == member && f->is_static) {
                            FuncVal fv; fv.fn = f.get(); fv.closure = globals;
                            return callFunc(fv, std::move(args), c.kwargs, c.line);
                        }
                }
                if (eclasses.count(type)) return mkError(type + "()");
                fail("unsupported C++ call '" + name + "' (the interpreter has no C++ interop)");
            }
            auto fi = funcs.find(name);
            if (fi != funcs.end()) {
                prepareRefArgs(*fi->second, c, env, args);
                FuncVal fv; fv.fn = fi->second; fv.closure = globals;
                return callFunc(fv, std::move(args), c.kwargs, c.line);
            }
            auto ci = classes.find(name);
            if (ci != classes.end()) return instantiate(name, args, env, c.line);
            // maybe a variable holding a function
            Cell* cell = env->find(name);
            if (cell && (*cell)->k == VK::Func) return callValue(**cell, args, c.kwargs, c.line);
            fail("unknown function '" + name + "'");
        }

        // T[A](...) - a generic class constructor with explicit type args
        // (Box[Shape](...)), or f[3](...) - value generics.
        if (auto* ix = as<IndexExpr>(c.callee.get())) {
            if (auto* id = as<IdentExpr>(ix->obj.get())) {
                auto ci = classes.find(id->name);
                if (ci != classes.end()) {
                    std::vector<std::string> targs;
                    for (auto& a : ix->args) targs.push_back(exprTypeArg(*a));
                    return instantiate(id->name, args, env, c.line, targs);
                }
            }
            Value fv = eval(*ix, env);
            if (fv.k == VK::Func) return callValue(fv, args, c.kwargs, c.line);
        }

        Value callee = eval(*c.callee, env);
        return callValue(callee, args, c.kwargs, c.line);
    }

    // ---- persistent kernel session ----
    struct SnippetResult {
        bool ok = true;
        std::string output;
        std::string error;
    };

    std::unique_ptr<Program> parseProgram(const std::string& src) {
        Lexer lex(src);
        Parser p(lex.tokenize());
        return p.parse_program();
    }

    // Register a parsed snippet's declarations so later cells can use them.
    // The snippet Program is kept alive: the tables point into it.
    void mergeDecls(std::unique_ptr<Program> sub, const std::string& skipFunc = "") {
        for (auto& f : sub->free_funcs)
            if (f->name != skipFunc) funcs[f->name] = f.get();
        for (auto& c : sub->classes) classes[c->name] = c.get();
        for (auto& e : sub->error_classes) eclasses[e->name] = e.get();
        for (auto& d : sub->datas) datas[d->name] = d.get();
        keep.push_back(std::move(sub));
    }

    // The wrapper adds one line at the top: map an error line back to the
    // line the user actually typed.
    static int cellLine(int wrappedLine) {
        return wrappedLine > 1 ? wrappedLine - 1 : wrappedLine;
    }

    // Some parser messages embed the line in the text ("... at line N")
    // instead of carrying a location: shift them the same way.
    static std::string adjustLineMentions(const std::string& msg) {
        std::string r = msg;
        const std::string tag = " at line ";
        size_t p = r.find(tag);
        while (p != std::string::npos) {
            size_t b = p + tag.size();
            size_t e = b;
            while (e < r.size() && r[e] >= '0' && r[e] <= '9') e++;
            if (e == b) break;
            int n = std::atoi(r.substr(b, e - b).c_str());
            r = r.substr(0, b) + std::to_string(cellLine(n)) + r.substr(e);
            p = r.find(tag, b);
        }
        return r;
    }

    void startSession(Program& p) {
        baseProg = &p;
        index(p);
        globals = std::make_shared<Env>();
        injectHostBindings();
        argv.clear();
        keep.clear();
        execCount = 0;
        staticFields.clear();
        caught.clear();
    }

    void restartSession() {
        if (baseProg) index(*baseProg);
        globals = std::make_shared<Env>();
        injectHostBindings();
        keep.clear();
        execCount = 0;
        staticFields.clear();
        caught.clear();
    }

    // Parse one cell, merge its declarations into the session and run it.
    // Main cells run as the body of main(); Normal cells run at top level
    // (declaration blocks are merged, statement blocks executed in order).
    // `capture` redirects std::cout into the returned output (the REPL keeps
    // it off so prompts and input() stay interactive).
    SnippetResult runSnippet(const std::string& code, bool mainCell, bool capture = true,
                             int timeoutMs = 0,
                             const std::function<void(const std::string&)>& onOutput = {}) {
        SnippetResult r;
        CoutCapture cap(capture, onOutput);
        hasDeadline = timeoutMs > 0;
        if (hasDeadline)
            deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        if (!globals) globals = std::make_shared<Env>();
        try {
            const std::string entryName = mainCell ? "main" : "__ijr_kernel__";
            std::vector<std::string> lines = splitLines(code);
            std::vector<std::string> declLines(lines.size());
            std::vector<std::string> stmtLines(lines.size());
            bool haveStmt = false;
            bool haveDecl = false;

            if (mainCell) {
                stmtLines = lines;
                for (auto& l : lines) if (!blankLine(l)) haveStmt = true;
            } else {
                // Group top-level blocks (a line at column 0 plus its indented
                // body) and classify each one as declaration or statement.
                size_t i = 0;
                while (i < lines.size()) {
                    if (blankLine(lines[i])) { i++; continue; }
                    size_t start = i;
                    bool indented = indentedLine(lines[i]);
                    i++;
                    while (i < lines.size() &&
                           (indentedLine(lines[i]) || blankLine(lines[i]))) {
                        // A blank line ends the block only when the next
                        // non-blank line is at column 0.
                        if (blankLine(lines[i])) {
                            size_t j = i;
                            while (j < lines.size() && blankLine(lines[j])) j++;
                            if (j >= lines.size() || !indentedLine(lines[j])) break;
                            i = j;
                            continue;
                        }
                        i++;
                    }
                    std::vector<std::string> block(lines.begin() + start, lines.begin() + i);
                    bool isDecl = !indented && parsesAsDecls(joinLines(block));
                    auto& dst = isDecl ? declLines : stmtLines;
                    for (size_t k = start; k < i; k++) dst[k] = lines[k];
                    if (isDecl) haveDecl = true;
                    else for (size_t k = start; k < i; k++) if (!blankLine(lines[k])) haveStmt = true;
                }
            }

            // Declarations: merge them into the session (no execution -
            // top-level code does not run by itself in Ijr).
            if (haveDecl) {
                std::unique_ptr<Program> sub;
                try {
                    sub = parseProgram(joinLines(declLines));
                } catch (...) {
                    // Not really declarations after all: run the whole cell
                    // as statements so nothing is lost.
                    declLines.assign(lines.size(), "");
                    stmtLines = lines;
                    haveStmt = true;
                }
                if (sub) {
                    // Imports in a cell resolve like a file program's, using
                    // the session's working directory and module roots. A
                    // resolution error is a cell error (reported below), not
                    // a reason to re-run the code as statements.
                    if (moduleLoader && !sub->imports.empty())
                        moduleLoader(*sub, ".", modulePaths);
                    mergeDecls(std::move(sub));
                }
            }

            // Statements: run them as the body of the entry function, with
            // blank lines kept so error line numbers match the cell.
            if (haveStmt) {
                std::string src = "func " + entryName + "() -> int:\n";
                for (auto& l : stmtLines) src += "    " + l + "\n";
                std::unique_ptr<Program> sub = parseProgram(src);
                FuncDecl* entry = nullptr;
                for (auto& f : sub->free_funcs)
                    if (f->name == entryName) entry = f.get();
                mergeDecls(std::move(sub), entryName);
                if (entry) {
                    // Like Jupyter: only a trailing expression is displayed
                    // (an assignment is an expression statement too, but its
                    // value is not shown).
                    bool lastIsExpr = false;
                    if (!entry->body.empty()) {
                        if (auto* es = as<ExprStmt>(entry->body.back().get()))
                            lastIsExpr = as<AssignExpr>(es->expr.get()) == nullptr;
                    }
                    returning = false;
                    loopExit = LoopExit::None;
                    auto runCell = [&]() -> Value { return execBlock(entry->body, globals); };
                    Value v = entry->has_await ? runFiber(runCell) : runCell();
                    if (returning) {
                        // main's exit code is not output; a top-level expression
                        // in a Normal cell shows its value, like the REPL.
                        if (!mainCell && retValue.k != VK::Null) std::cout << toStr(retValue) << "\n";
                    } else if (lastIsExpr && v.k != VK::Null) {
                        std::cout << toStr(v) << "\n";
                    }
                    returning = false;
                    retValue = Value();
                    if (loopExit == LoopExit::Break) { loopExit = LoopExit::None; throw BreakSig{}; }
                    if (loopExit == LoopExit::Continue) { loopExit = LoopExit::None; throw ContinueSig{}; }
                }
            }
        } catch (RuntimeErr& e) {
            r.ok = false;
            r.error = "runtime error: " + toStr(e.err);
            if (e.line > 0) r.error += "  (line " + std::to_string(cellLine(e.line)) + ")";
        } catch (Diagnostic& e) {
            r.ok = false;
            r.error = std::string("error: ") + e.what();
            if (e.line > 0) r.error += "  (line " + std::to_string(cellLine(e.line)) + ")";
        } catch (BreakSig&) {
            r.ok = false;
            r.error = "error: 'break' outside a loop";
        } catch (ContinueSig&) {
            r.ok = false;
            r.error = "error: 'continue' outside a loop";
        } catch (TimeoutSig&) {
            r.ok = false;
            caught.clear();   // an interrupt may have unwound #error handling
            r.error = "interrupted: the cell ran longer than " +
                      std::to_string(timeoutMs) + " ms (declarations are kept; Restart clears them)";
        } catch (InterruptSig&) {
            r.ok = false;
            caught.clear();
            r.error = "interrupted: stopped by the user (declarations are kept; Restart clears them)";
        } catch (std::exception& e) {
            r.ok = false;
            r.error = adjustLineMentions(std::string("error: ") + e.what());
        } catch (...) {
            r.ok = false;
            r.error = "error: unknown failure";
        }
        hasDeadline = false;
        r.output = cap.str();
        return r;
    }
};

} // namespace

namespace Ijr {

struct Interpreter::Impl {
    InterpImpl in;
};

Interpreter::Interpreter() : impl_(std::make_unique<Impl>()) {}
Interpreter::~Interpreter() { impl_->in.closeAllCoops(); }

// The host-facing awaitable: a handle over the shared await state plus the
// completion callback (which runs on_complete handlers in a safe context).
struct HostAwaitable::Impl {
    std::shared_ptr<AwaitState> state;
    std::function<void(const HostValue&)> complete;
};

bool HostAwaitable::ready() const { return impl_ && impl_->state && impl_->state->ready; }

void HostAwaitable::complete(const HostValue& v) {
    if (impl_ && impl_->complete) impl_->complete(v);
}

HostAwaitable Interpreter::create_host_awaitable(const std::string& name) {
    auto& in = impl_->in;
    auto st = std::make_shared<AwaitState>();
    in.hostBindings.push_back({name, st});
    in.injectHostBindings();
    auto h = std::make_shared<HostAwaitable::Impl>();
    h->state = st;
    InterpImpl* self = &in;
    h->complete = [self, st](const HostValue& v) { self->completeAwait(st, hostToValue(v)); };
    HostAwaitable out;
    out.impl_ = h;
    return out;
}

bool Interpreter::release_host_awaitable(const std::string& name) {
    auto& in = impl_->in;
    auto& hb = in.hostBindings;
    auto it = std::find_if(hb.begin(), hb.end(),
                           [&](const std::pair<std::string, std::shared_ptr<AwaitState>>& b) {
                               return b.first == name;
                           });
    if (it == hb.end()) return false;
    if (in.globals) in.globals->vars.erase(name);
    hb.erase(it);
    return true;
}

void Interpreter::add_host_source(HostSourceFn poll) {
    if (poll) impl_->in.hostSources.push_back(std::move(poll));
}

int Interpreter::run(Program& prog, const std::vector<std::string>& args) {
    auto& in = impl_->in;
    in.closeAllCoops();   // cooperative runs do not survive a blocking run
    in.index(prog);
    in.globals = std::make_shared<Env>();
    in.argv = args;
    Value av = mkArray();
    for (auto& a : args) av.arr()->push_back(mkStr(a));
    in.globals->declare("args", av);
    in.injectHostBindings();
    auto fi = in.funcs.find("main");
    if (fi == in.funcs.end()) {
        std::cerr << "ijr-interpreter: no main() found\n";
        return 1;
    }
    try {
        FuncVal fv;
        fv.fn = fi->second;
        fv.closure = in.globals;
        std::vector<Value> mainArgs;
        for (auto& a : args) mainArgs.push_back(mkStr(a));
        Value r = in.callFunc(fv, std::move(mainArgs), {}, 0);
        return (int)asInt(r);
    } catch (RuntimeErr& e) {
        std::cerr << "runtime error: " << toStr(e.err);
        if (e.line > 0) std::cerr << "  (line " << e.line << ")";
        std::cerr << "\n";
        return 1;
    } catch (std::exception& e) {
        std::cerr << "interpreter error: " << e.what() << "\n";
        return 1;
    }
}

// ---- cooperative runs ----
CoopRun Interpreter::runCooperative(Program& prog, const std::vector<std::string>& args) {
    return CoopRun(this, impl_->in.startCoop(prog, args));
}

void Interpreter::index(Program& prog) {
    impl_->in.index(prog);
}

CoopRun Interpreter::callInRun(CoopRun& run, const std::string& function,
                               const std::vector<std::string>& args) {
    int base = run.valid() && run.owner_ == this ? run.id_ : 0;
    return CoopRun(this, impl_->in.startCall(base, function, args));
}

HostAwaitable Interpreter::bindAwaitable(CoopRun& run, const std::string& name) {
    auto st = impl_->in.bindCoop(run.id_, name);
    if (!st) return HostAwaitable{};
    auto h = std::make_shared<HostAwaitable::Impl>();
    h->state = st;
    InterpImpl* self = &impl_->in;
    h->complete = [self, st](const HostValue& v) { self->completeAwait(st, hostToValue(v)); };
    HostAwaitable out;
    out.impl_ = h;
    return out;
}

AwaitStep Interpreter::stepRun(int id, bool poll) {
    return impl_->in.stepCoop(id, poll);
}

AwaitStep Interpreter::runStatus(int id) const {
    auto it = impl_->in.coops.find(id);
    return it == impl_->in.coops.end() ? AwaitStep::Completed : it->second->status;
}

int Interpreter::runExitCode(int id) const {
    auto it = impl_->in.coops.find(id);
    return it == impl_->in.coops.end() ? 0 : it->second->exitCode;
}

const std::string& Interpreter::runError(int id) const {
    static const std::string empty;
    auto it = impl_->in.coops.find(id);
    return it == impl_->in.coops.end() ? empty : it->second->error;
}

void Interpreter::closeRun(int id) {
    impl_->in.closeCoop(id);
}

HostAwaitable CoopRun::bindAwaitable(const std::string& name) {
    return owner_ ? owner_->bindAwaitable(*this, name) : HostAwaitable{};
}

AwaitStep CoopRun::step() {
    return owner_ ? owner_->stepRun(id_, true) : AwaitStep::Completed;
}

AwaitStep CoopRun::resume() {
    return owner_ ? owner_->stepRun(id_, false) : AwaitStep::Completed;
}

AwaitStep CoopRun::status() const {
    return owner_ ? owner_->runStatus(id_) : AwaitStep::Completed;
}

int CoopRun::exitCode() const {
    return owner_ ? owner_->runExitCode(id_) : 0;
}

const std::string& CoopRun::errorMessage() const {
    static const std::string empty;
    return owner_ ? owner_->runError(id_) : empty;
}

void CoopRun::close() {
    if (owner_) owner_->closeRun(id_);
    id_ = -1;
}

int Interpreter::repl(Program& prog) {
    auto& in = impl_->in;
    in.startSession(prog);
    std::cout << "Ijr++ interpreter - type code, blank line runs, :quit exits\n";
    std::string pending;
    std::string line;
    while (true) {
        std::cout << (pending.empty() ? ">>> " : "... ");
        std::cout.flush();
        if (!std::getline(std::cin, line)) break;
        if (pending.empty() && (line == ":quit" || line == ":q" || line == "exit")) break;
        if (pending.empty() && line == ":help") {
            std::cout << ":quit  exit\n:reset clear declarations\n:show  list declarations\n";
            continue;
        }
        if (pending.empty() && line == ":reset") {
            in.restartSession();
            std::cout << "cleared\n";
            continue;
        }
        if (pending.empty() && line == ":show") {
            for (auto& kv : in.globals->vars) std::cout << kv.first << " = " << toStr(*kv.second) << "\n";
            continue;
        }
        if (line.empty() && pending.empty()) continue;
        pending += line + "\n";
        if (!line.empty()) continue;   // keep reading until a blank line
        std::string code = pending;
        pending.clear();
        // The snippet runs in the shared session, so declarations persist;
        // output is not captured so prompts and input() stay interactive.
        auto r = in.runSnippet(code, false, false);
        if (!r.ok) std::cerr << r.error << "\n";
    }
    return 0;
}

void Interpreter::startSession(Program& prog) {
    impl_->in.startSession(prog);
}

void Interpreter::restartSession() {
    impl_->in.restartSession();
}

void Interpreter::setModuleLoader(ModuleLoaderFn fn) {
    impl_->in.moduleLoader = std::move(fn);
}

void Interpreter::setModulePaths(const std::vector<std::string>& paths) {
    impl_->in.modulePaths = paths;
}

void Interpreter::setInterruptCheck(std::function<bool()> fn) {
    impl_->in.interruptCheck = std::move(fn);
}

// ---- debugger surface ----
void Interpreter::setSourceName(const std::string& name) {
    impl_->in.sourceName = name;
}

std::vector<FrameInfo> Interpreter::callStack() const {
    return impl_->in.debugStack();
}

std::vector<FrameValue> Interpreter::frameLocals(int frame) const {
    return impl_->in.debugLocals(frame);
}

EvalResult Interpreter::evalInFrame(int frame, const std::string& expr) {
    return impl_->in.debugEval(frame, expr);
}

void Interpreter::setPauseHook(PauseHook hook) {
    impl_->in.pauseHook = std::move(hook);
}

void Interpreter::clearPauseHook() {
    impl_->in.pauseHook = nullptr;
}

CellResult Interpreter::execCell(const std::string& code, CellKind kind, int timeoutMs,
                                 const std::function<void(const std::string&)>& onOutput) {
    auto& in = impl_->in;
    in.execCount++;
    bool oldInteractive = in.interactive;
    in.interactive = false;   // stdin is the kernel protocol
    auto r = in.runSnippet(code, kind == CellKind::Main, true, timeoutMs, onOutput);
    in.interactive = oldInteractive;
    CellResult out;
    out.ok = r.ok;
    out.count = in.execCount;
    out.output = r.output;
    out.error = r.error;
    return out;
}

} // namespace Ijr
