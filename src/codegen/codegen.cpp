#include "codegen/codegen.hpp"
#include "lexer/lexer.hpp"
#include "parser/parser.hpp"
#include <charconv>
#include <cstdio>
#include <set>

namespace Ijr {

// Restore a bool flag on scope exit (coroutine-body emission is nested).
struct FlagGuard {
    bool& flag;
    bool old;
    FlagGuard(bool& f, bool v) : flag(f), old(f) { flag = v; }
    ~FlagGuard() { flag = old; }
};

// Generated-runtime ABI version. Bump it when the emitted runtime surface in
// namespace ijr changes incompatibly; docs/runtime_abi.md is the inventory and
// tests/runtime_abi keeps this, the doc and the embed header in sync.
static constexpr int kRuntimeAbi = 4;

void CodeGen::pad() { for (int i = 0; i < indent; ++i) out << "    "; }
void CodeGen::line(const std::string& s) { pad(); out << s << "\n"; }

void CodeGen::set_preamble_includes(const std::vector<std::string>& includes) {
    preamble_includes = includes;
}

void CodeGen::set_preamble_quoted_includes(const std::vector<std::string>& includes) {
    preamble_quoted_includes = includes;
}

void CodeGen::set_preamble_declarations(const std::vector<std::string>& decls) {
    preamble_declarations = decls;
}

void CodeGen::set_simd_sdk(const std::string& sdk) {
    simd_sdk = sdk;
}

void CodeGen::set_qml_bridge(bool on) {
    qml_bridge_ = on;
}

// Map an Ijr++ TypeNode to a C++ type string.
std::string CodeGen::type_to_str(const TypeNode& t) {
    if (t.names.empty()) return "void";
    if (t.type_union) return "ijr::Dyn";   // int|str|bool -> dynamic value
    if (t.names[0] == "SIMD") {
        // SIMD::T -> portable ijr::SIMD<T> lane vector. The --simd-sdk target
        // picks the lane width and the native header that ships alongside it.
        std::string simd_type = "int";
        if (!t.generics.empty()) {
            simd_type = type_to_str(*t.generics[0]);
            if (simd_type == "IDK") simd_type = "ijr::Dyn";  // dynamic element
        }
        return "ijr::SIMD<" + simd_type + ">";
    }
    if (t.names[0] == "array") {
        // array[T] -> std::vector<T> (growable, indexable).
        std::string elem = t.generics.empty() ? "int" : type_to_str(*t.generics[0]);
        return "std::vector<" + elem + ">" + (t.pointer ? "*" : "");
    }
    if (t.names[0] == "func" && !t.generics.empty()) {
        // func(int, float) -> int  ->  std::function<int(int, float)>
        std::string ret = type_to_str(*t.generics[0]);
        std::string args;
        for (size_t i = 1; i < t.generics.size(); ++i) {
            if (i > 1) args += ", ";
            args += type_to_str(*t.generics[i]);
        }
        return "std::function<" + ret + "(" + args + ")>" + (t.pointer ? "*" : "");
    }
    if (t.names[0] == "local") {
        // local[T] -> workgroup-shared memory: LDS on the GPU, a plain
        // vector on the CPU (where lanes run sequentially).
        std::string elem = t.generics.empty() ? "float" : type_to_str(*t.generics[0]);
        return "std::vector<" + elem + ">" + (t.pointer ? "*" : "");
    }
    static const std::set<std::string> c_prim = {"char", "short", "long", "unsigned",
                                                 "signed", "double", "int"};
    std::string base = t.names[0];
    if (!t.quals.empty() || c_prim.count(t.names[0])) {
        // A C primitive type spelled in words: const unsigned char, long long...
        for (auto& q : t.quals) base = (base.empty() ? q : base + " ");
        base = "";
        for (auto& q : t.quals) base += q + " ";
        base += t.names[0];
        for (size_t i = 1; i < t.names.size(); ++i) base += "::" + t.names[i];
        for (int i = 0; i < (t.ptr_depth ? t.ptr_depth : (t.pointer ? 1 : 0)); ++i) base += "*";
        return base;
    }
    if (base == "int") base = "int";
    else if (base == "float") base = "float";
    else if (base == "str") base = "std::string";
    else if (base == "bool") base = "bool";
    else if (base == "void" || base == "nothing") base = "void";
    else if (base == "Dyn") base = "ijr::Dyn";
    else if (base == "Any") base = "ijr::Any";
    else if (base == "IjrBig") base = "ijr::IjrBig";
    else base = t.names[0];
    for (size_t i = 1; i < t.names.size(); ++i) base += "::" + t.names[i];
    if (!t.generics.empty()) {
        base += "<";
        for (size_t i = 0; i < t.generics.size(); ++i) {
            if (i) base += ",";
            base += type_to_str(*t.generics[i]);
        }
        base += ">";
    }
    if (t.pointer) base += "*";
    if (t.is_volatile) base = "volatile " + base;
    return base;
}

// C++ template header for Ijr++ generic parameters (types and values).
std::string CodeGen::template_str(const std::vector<TemplateParam>& tps) {
    std::string s = "template<";
    for (size_t i = 0; i < tps.size(); ++i) {
        if (i) s += ", ";
        const auto& t = tps[i];
        if (t.kind == "type") s += "typename " + t.name;
        else if (t.kind == "value") s += "auto " + t.name;
        else s += t.kind + " " + t.name;
    }
    return s + ">";
}

// One explicit template argument: a type name in Ijr spelling (str, array[T],
// Foo[int]) becomes the C++ type it maps to, a value (3, true) stays a value.
std::string CodeGen::template_arg_str(const Expr& e) {
    if (auto* id = dynamic_cast<const IdentExpr*>(&e)) {
        const std::string& n = id->name;
        if (n == "str") return "std::string";
        if (n == "nothing") return "void";
        if (n == "Dyn") return "ijr::Dyn";
        if (n == "Any") return "ijr::Any";
        if (n == "IjrBig") return "ijr::IjrBig";
        return n;
    }
    if (auto* ix = dynamic_cast<const IndexExpr*>(&e)) {
        if (auto* id = dynamic_cast<const IdentExpr*>(ix->obj.get())) {
            if (id->name == "array" || id->name == "local") {
                std::string elem = ix->args.empty() ? "int" : template_arg_str(*ix->args[0]);
                return "std::vector<" + elem + ">";
            }
            std::string s = id->name + "<";
            for (size_t i = 0; i < ix->args.size(); ++i) {
                if (i) s += ", ";
                s += template_arg_str(*ix->args[i]);
            }
            return s + ">";
        }
    }
    if (auto* il = dynamic_cast<const IntLit*>(&e)) return std::to_string(il->value);
    if (auto* bl = dynamic_cast<const BoolLit*>(&e)) return bl->value ? "true" : "false";
    return expr_str(const_cast<Expr&>(e), false);
}

std::string CodeGen::emit(Program& prog) {
    prog_ = &prog;
    out.str("");
    // Async propagation: a function that awaits (or calls, for a value, a
    // function that does) becomes a coroutine. Seed with the direct awaits,
    // then close over value-context callers to a fixpoint. Functions that
    // cannot be coroutines (main, handlers, non-scalar returns, ...) stop the
    // propagation and keep the blocking fallback.
    async_calls_.clear();
    std::set<std::string> candidates;
    auto note = [&](FuncDecl& f) {
        if (can_be_coroutine(f)) candidates.insert(f.name);
        if (f.has_await && can_be_coroutine(f)) async_calls_.insert(f.name);
    };
    for (auto& f : prog.free_funcs) note(*f);
    for (auto& c : prog.classes)
        for (auto& m : c->funcs) note(*m);
    bool changed = true;
    while (changed) {
        changed = false;
        auto consider = [&](FuncDecl& f) {
            if (async_calls_.count(f.name) || !candidates.count(f.name)) return;
            for (auto& callee : f.calls)
                if (async_calls_.count(callee)) {
                    async_calls_.insert(f.name);
                    changed = true;
                    return;
                }
        };
        for (auto& f : prog.free_funcs) consider(*f);
        for (auto& c : prog.classes)
            for (auto& m : c->funcs) consider(*m);
    }
    // Index variadic functions so call sites can pack their tail arguments.
    variadic_params_.clear();
    auto reg_variadic = [&](FuncDecl& f) {
        size_t fixed = 0;
        for (auto& p : f.params) {
            if (p.kind == ParamKind::Self) continue;
            if (p.is_variadic) { variadic_params_[f.name] = {fixed, &p}; break; }
            ++fixed;
        }
    };
    for (auto& f : prog.free_funcs) reg_variadic(*f);
    for (auto& c : prog.classes)
        for (auto& m : c->funcs) reg_variadic(*m);
    template_funcs_.clear();
    for (auto& f : prog.free_funcs)
        if (!f->template_params.empty()) template_funcs_.insert(f->name);
    // Preamble: forward declarations so fragments compile standalone.
    out << "#include <string>\n#include <iostream>\n#include <cstdint>\n#include <cstdio>\n#include <stdexcept>\n#include <vector>\n#include <array>\n#include <cmath>\n#include <functional>\n#include <sstream>\n#include <type_traits>\n#include <limits>\n";
    // where-constraints are enforced with std::is_base_of_v / std::is_same_v.
    bool has_constraints = false;
    for (auto& f : prog.free_funcs) if (!f->constraints.empty()) has_constraints = true;
    for (auto& c : prog.classes) {
        if (!c->constraints.empty()) has_constraints = true;
        for (auto& m : c->funcs) if (!m->constraints.empty()) has_constraints = true;
    }
    if (has_constraints) out << "#include <type_traits>\n";
    if (prog.uses_thread) out << "#include <thread>\n";
    if (prog.uses_insn) out << R"(
// $insn: exact instructions. Portable builtins where GCC has one; the
// x86-only ones compile away elsewhere.
static inline void __ijr_pause() {
#if defined(__x86_64__) || defined(__i386__)
    __builtin_ia32_pause();
#endif
}
static inline void __ijr_nop() {
#if defined(__x86_64__) || defined(__i386__)
    __asm__ __volatile__("nop");
#endif
}
static inline unsigned long long __ijr_rdtsc() {
#if defined(__x86_64__) || defined(__i386__)
    return __builtin_ia32_rdtsc();
#else
    return 0;
#endif
}
)";
    if (prog.uses_syscall) out << R"(
// $syscall: the real syscall instruction on Linux x86-64 (no libc wrapper).
#if defined(__x86_64__) && defined(__linux__)
static inline long __ijr_syscall(long n, long a1 = 0, long a2 = 0, long a3 = 0, long a4 = 0, long a5 = 0, long a6 = 0) {
    long ret;
    register long r10 __asm__("r10") = a4;
    register long r8 __asm__("r8") = a5;
    register long r9 __asm__("r9") = a6;
    __asm__ __volatile__("syscall" : "=a"(ret) : "a"(n), "D"(a1), "S"(a2), "d"(a3), "r"(r10), "r"(r8), "r"(r9) : "rcx", "r11", "memory");
    return ret;
}
#else
#include <unistd.h>
static inline long __ijr_syscall(long n, long a1 = 0, long a2 = 0, long a3 = 0, long a4 = 0, long a5 = 0, long a6 = 0) {
    return ::syscall(n, a1, a2, a3, a4, a5, a6);
}
#endif
)";
    if (prog.uses_dyn) out << "#include <variant>\n#include <type_traits>\n";
    if (prog.uses_any) out << "#include <any>\n#include <typeinfo>\n";
    if (prog.uses_big) out << "#include <type_traits>\n";
    bool has_signal = false;
    for (auto& c : prog.classes) for (auto& f : c->fields) if (f->is_signal) has_signal = true;
    if (has_signal) out << "#include <functional>\n";
    bool has_prop = false;
    for (auto& c : prog.classes) if (!c->props.empty()) has_prop = true;
    if (has_prop) out << "#include <cstddef>\n";
    for (auto& inc : preamble_includes)
        out << "#include <" << inc << ">\n";
    for (auto& inc : preamble_quoted_includes)
        out << "#include \"" << inc << "\"\n";
    // extern "C" declarations extracted from imported native sources.
    if (!preamble_declarations.empty()) {
        out << "#include <cstdint>\n#include <cstddef>\n";
        for (auto& d : preamble_declarations) out << d << "\n";
    }
    // include <...> / include "..." declarations from the source
    for (auto& inc : prog.includes)
        out << "#include " << (inc->system ? "<" : "\"") << inc->path
            << (inc->system ? ">" : "\"") << "\n";
    // using @std brings the C++ std namespace into scope, so headers can be
    // used with unqualified names (vector[int], string, ...).
    for (auto& us : prog.usings)
        if (us.ns == "std") out << "using namespace std;\n";
    out << "// auto-generated from Ijr++\n";
    out << "// ==== Ijr++ runtime ABI " << kRuntimeAbi << ": begin ====\n";
    // Stable runtime ABI marker: a binary or embedding can report which
    // runtime surface it was generated against (docs/runtime_abi.md).
    out << "// Ijr++ runtime ABI " << kRuntimeAbi << "\n";
    out << "#ifndef IJR_RUNTIME_ABI\n#define IJR_RUNTIME_ABI " << kRuntimeAbi << "\n#endif\n";
    // Containers print readably (arrays, pairs) - declared before print so
    // unqualified lookup in the variadic template finds them.
    out << "template<class T> std::ostream& operator<<(std::ostream& os, const std::vector<T>& v) {\n";
    out << "    os << \"[\"; for (size_t i = 0; i < v.size(); ++i) { if (i) os << \", \"; os << v[i]; } return os << \"]\"; }\n";
    out << "template<class A, class B> std::ostream& operator<<(std::ostream& os, const std::pair<A, B>& p) {\n";
    out << "    return os << \"(\" << p.first << \", \" << p.second << \")\"; }\n";
    // Built-in Ijr++ print/printl (emit to stdout) - variadic.
    out << "template<class... Ts> void print(const Ts&... vs) { ((std::cout << vs), ...); }\n";
    out << "template<class... Ts> void printl(const Ts&... vs) { ((std::cout << vs), ...); std::cout << '\\n'; }\n";
    out << "// workgroup barrier: a no-op on the CPU (lanes run sequentially)\n";
    out << "inline void barrier() {}\n";
    // Built-in input helpers (read a line from stdin).
    out << R"CPP(namespace ijr {
inline std::string input_str(const std::string& prompt = "") {
    if (!prompt.empty()) { std::cout << prompt; std::cout.flush(); }
    std::string line; std::getline(std::cin, line); return line;
}
inline int input_int(const std::string& prompt = "") {
    std::string s = input_str(prompt);
    try { return std::stoi(s); } catch (...) { return 0; }
}
inline double input_float(const std::string& prompt = "") {
    std::string s = input_str(prompt);
    try { return std::stod(s); } catch (...) { return 0.0; }
}
}
)CPP";
    // Ijr++ runtime: `#error` reads the current error message, set by the
    // catch handlers generated for `else` / @Risk Except.
    out << "namespace ijr {\n";
    out << "inline std::string& error() { static std::string e; return e; }\n";
    out << "inline void set_error(const std::string& s) { error() = s; }\n";
    // The value of an else-guarded expression. The await runtime adds a Task
    // overload that drives the task here, inside the guarded region, so its
    // exception is caught by the else arm.
    out << "template<class T> inline T await_value(T v) { return v; }\n";
    // Integer division and modulo are undefined in C++ for a zero divisor
    // (the compiler may even trap), while Ijr++ defines them as runtime
    // errors - the same ones the interpreter reports, with the same text.
    // Only integral operands are checked: float division keeps IEEE
    // semantics and a user type's operator/ is left alone. min / -1 is the
    // other signed overflow trap; it wraps, as the interpreter's 32-bit
    // arithmetic does.
    out << "template<class A, class B> constexpr inline auto idiv(A a, B b) -> decltype(a / b) {\n";
    out << "    if constexpr (std::is_integral_v<A> && std::is_integral_v<B>) {\n";
    out << "        if (b == 0) throw std::runtime_error(\"division by zero\");\n";
    out << "        if constexpr (std::is_signed_v<A> && std::is_signed_v<B>)\n";
    out << "            if (b == -1 && a == std::numeric_limits<A>::min()) return a;\n";
    out << "    }\n";
    out << "    return a / b;\n";
    out << "}\n";
    out << "template<class A, class B> constexpr inline auto imod(A a, B b) -> decltype(a % b) {\n";
    out << "    if constexpr (std::is_integral_v<A> && std::is_integral_v<B>) {\n";
    out << "        if (b == 0) throw std::runtime_error(\"modulo by zero\");\n";
    out << "        if constexpr (std::is_signed_v<A> && std::is_signed_v<B>)\n";
    out << "            if (b == -1) return decltype(a % b)(0);\n";
    out << "    }\n";
    out << "    return a % b;\n";
    out << "}\n";
    // The compound forms: one evaluation of the target, then the guarded op.
    out << "template<class T, class U> inline T& idiv_assign(T& t, U u) { return t = idiv(t, u); }\n";
    out << "template<class T, class U> inline T& imod_assign(T& t, U u) { return t = imod(t, u); }\n";
    out << "}\n";
    // Conversions: str(x) -> ijr::to_str(x), x.bits() -> ijr::bits(x).
    out << R"CPP(namespace ijr {
// a->b where a may be an object (like the interpreter) or a pointer.
template <class T> inline T* arrow(T& v) { return &v; }
// The value of an else arm: the arm expression, or R{} when it is void.
template <class R, class F> inline R arm_value(F f) {
    if constexpr (std::is_void_v<std::invoke_result_t<F>>) { f(); return R{}; }
    else return f();
}
// The arm's trailing expression as a store: skipped when it is void, so a
// void arm leaves what the arm itself assigned.
template <class T, class F> inline void arm_assign(T& t, F f) {
    if constexpr (std::is_void_v<std::invoke_result_t<F>>) f();
    else t = f();
}
template <class T> inline T* arrow(T* v) { return v; }
inline std::string to_str(const std::string& s){ return s; }
inline std::string to_str(const char* s){ return std::string(s); }
inline std::string to_str(bool b){ return b ? "true" : "false"; }
inline std::string to_str(int x){ return std::to_string(x); }
inline std::string to_str(long x){ return std::to_string(x); }
inline std::string to_str(long long x){ return std::to_string(x); }
inline std::string to_str(unsigned x){ return std::to_string(x); }
inline std::string to_str(unsigned long x){ return std::to_string(x); }
inline std::string to_str(unsigned long long x){ return std::to_string(x); }
inline std::string to_str(double x){ return std::to_string(x); }
inline std::string to_str(float x){ return std::to_string(x); }
inline int bitlen(unsigned long long v){ int n = 0; while (v) { v >>= 1; ++n; } return n; }
inline unsigned long long mag(long long x){ return x < 0 ? (unsigned long long)(-(x + 1)) + 1ULL : (unsigned long long)x; }
inline int bits(int x){ return bitlen(mag(x)); }
inline int bits(long x){ return bitlen(mag(x)); }
inline int bits(long long x){ return bitlen(mag(x)); }
inline int bits(unsigned x){ return bitlen(x); }
inline int bits(unsigned long x){ return bitlen(x); }
inline int bits(unsigned long long x){ return bitlen(x); }
inline int bits(double x){ return bitlen(mag((long long)x)); }
inline int bits(float x){ return bits((double)x); }
inline int bits(bool b){ return b ? 1 : 0; }
inline int bits(const std::string& s){ return (int)s.size() * 8; }
inline int bits(const char* s){ return (int)std::string(s).size() * 8; }
// f-string interpolation: like printing, but bool/null keep Ijr's spelling.
inline std::string fmt(const std::string& s) { return s; }
inline std::string fmt(const char* s) { return s ? std::string(s) : std::string("null"); }
inline std::string fmt(std::nullptr_t) { return "null"; }
inline std::string fmt(char c) { return std::string(1, c); }
inline std::string fmt(bool b) { return b ? "true" : "false"; }
inline std::string fmt(int x) { return std::to_string(x); }
inline std::string fmt(long x) { return std::to_string(x); }
inline std::string fmt(long long x) { return std::to_string(x); }
inline std::string fmt(unsigned x) { return std::to_string(x); }
inline std::string fmt(unsigned long x) { return std::to_string(x); }
inline std::string fmt(unsigned long long x) { return std::to_string(x); }
inline std::string fmt(double x) { std::ostringstream os; os << x; return os.str(); }
inline std::string fmt(float x) { std::ostringstream os; os << x; return os.str(); }
template<class T, class = std::enable_if_t<!std::is_arithmetic_v<T> && !std::is_same_v<T, std::string>>>
inline std::string fmt(const T& v) { std::ostringstream os; os << v; return os.str(); }
// The language's +: arithmetic, or concatenation when a string operand is
// involved. The other side is printed the way Ijr prints it ("n=" + 3 is
// "n=3"); a char operand joins as a character, and two literals make a string
// rather than pointer arithmetic. Everything else keeps C++'s +.
template<class A, class B> inline auto add(A a, B b) {
    constexpr bool a_str = std::is_same_v<std::decay_t<A>, std::string> || std::is_same_v<std::decay_t<A>, const char*>;
    constexpr bool b_str = std::is_same_v<std::decay_t<B>, std::string> || std::is_same_v<std::decay_t<B>, const char*>;
    if constexpr (a_str && b_str) {
        if constexpr (std::is_same_v<std::decay_t<A>, std::string> || std::is_same_v<std::decay_t<B>, std::string>)
            return a + b;                   // string + string / string + literal
        else
            return std::string(a) + b;
    } else if constexpr (a_str || b_str) {
        if constexpr (std::is_same_v<std::decay_t<A>, char>) return std::string(1, a) + fmt(b);
        else if constexpr (std::is_same_v<std::decay_t<B>, char>) return fmt(a) + std::string(1, b);
        else return fmt(a) + fmt(b);
    } else {
        return a + b;
    }
}
}
)CPP";
    if (prog.uses_dyn) emit_dyn_runtime();
    if (prog.uses_any) emit_any_runtime();
    if (prog.uses_big) emit_big_runtime();
    if (has_signal) emit_signal_runtime();
    if (prog.uses_simd) emit_simd_runtime();
    if (prog.uses_await) emit_await_runtime();
    out << "// ==== Ijr++ runtime ABI " << kRuntimeAbi << ": end ====\n";

    // Collect every user type name referenced anywhere (params, returns,
    // fields, var decls, alloc/new) and forward-declare them as structs so
    // fragments referencing not-yet-defined types compile standalone.
    std::set<std::string> usertypes;
    auto collect_type = [&](const TypeNode& t) {
        if (t.names.empty()) return;
        // Module-qualified names (std::atomic, QDialog, ...) come from
        // includes/namespaces; forward-declaring them would conflict.
        if (t.names.size() > 1) return;
        const std::string& n = t.names[0];
        static const std::set<std::string> prim = {"int","float","str","bool","void","nothing","auto","SIMD"};
        if (prim.count(n) == 0) usertypes.insert(n);
    };
    auto collect_param = [&](const ParamNode& p) {
        collect_type(p.type);
        // grouped params carry the field type; nothing more to add
    };
    for (auto& c : prog.classes) {
        usertypes.insert(c->name);
        for (auto& f : c->fields) collect_type(f->type);
        for (auto& m : c->funcs) {
            collect_type(m->ret);
            for (auto& p : m->params) collect_param(p);
        }
    }
    for (auto& c : prog.error_classes) {
        usertypes.insert(c->name);
        for (auto& f : c->fields) collect_type(f->type);
        for (auto& m : c->funcs) {
            collect_type(m->ret);
            for (auto& p : m->params) collect_param(p);
        }
    }
    for (auto& f : prog.free_funcs) {
        collect_type(f->ret);
        for (auto& p : f->params) collect_param(p);
    }
    for (auto& d : prog.datas) usertypes.insert(d->name);

    // Only forward-declare types this program actually declares: C typedefs
    // from include <...> headers (__u64, size_t, ...) and the builtin `array`
    // are already defined by the includes / type mapping.
    std::set<std::string> declared_types;
    for (auto& c : prog.classes) declared_types.insert(c->name);
    for (auto& c : prog.error_classes) declared_types.insert(c->name);
    for (auto& d : prog.datas) declared_types.insert(d->name);
    for (auto it = usertypes.begin(); it != usertypes.end(); ) {
        if (!declared_types.count(*it)) it = usertypes.erase(it);
        else ++it;
    }

    out << "// forward declarations\n";
    for (auto& n : usertypes) {
        // Generic classes must be forward-declared as templates.
        const std::vector<TemplateParam>* tp = nullptr;
        for (auto& c : prog.classes)
            if (!c->template_params.empty() && c->name == n) { tp = &c->template_params; break; }
        if (tp) {
            out << template_str(*tp) << " struct " << n << ";\n";
        } else {
            out << "struct " << n << ";\n";
        }
    }
    out << "\n";

    // Forward declarations for free functions, so a call that appears before
    // the definition (e.g. main() calling an imported module's function that
    // was merged in afterwards) still compiles. Default arguments live on the
    // declaration (so every caller sees them); the definition omits them.
    for (auto& f : prog.free_funcs) {
        if (f->name == "main") continue;
        std::string ret = func_return_type(*f);
        if (ret == "auto") continue;  // can't forward-declare with auto return type
        if (!f->template_params.empty())
            out << template_str(f->template_params) << "\n";
        bool exported = false;
        for (auto& d : f->decorators) if (d == "export") exported = true;
        if (exported) out << "extern \"C\" ";
        out << ret << " " << func_cname(*f)
            << "(" << param_list(*f, true) << ");\n";
    }
    out << "\n";

    // Data structs
    for (auto& d : prog.datas) emit_data(*d);

    // Error classes first: normal classes may `call @ERROR` from methods.
    for (auto& c : prog.error_classes) emit_error_class(*c);

    // Classes
    // Pre-pass: which classes are allocation-controlled singletons?
    singletons_.clear();
    for (auto& c : prog.classes)
        for (auto& d : c->decorators)
            if (d == "balloc" || d.rfind("alloc", 0) == 0) singletons_.insert(c->name);
    for (auto& c : prog.classes) {
        emit_class(*c);
        // $-decorator allocation: eager ($balloc), lazy ($alloc), or lazy-with-
        // cleanup ($alloc(end="del")).
        bool balloc = false, alloc = false, alloc_del = false;
        for (auto& d : c->decorators) {
            if (d == "balloc") balloc = true;
            else if (d == "alloc") alloc = true;
            else if (d == "alloc(end=del)") alloc_del = true;
            else if (d.rfind("alloc(", 0) == 0) alloc = true; // other $alloc forms
        }
        if (balloc) {
            singletons_.insert(c->name);
            out << "// $balloc: eager instance, allocated at program start\n";
            out << "static " << c->name << " __" << c->name << "_instance;\n";
            out << "static " << c->name << "& " << c->name << "_get() { return __" << c->name << "_instance; }\n";
        } else if (alloc_del) {
            singletons_.insert(c->name);
            out << "// $alloc(end=del): lazy singleton, destroyed at program end\n";
            out << "#include <memory>\n";
            out << "static " << c->name << "& " << c->name
                << "_get() { static std::unique_ptr<" << c->name
                << "> p(new " << c->name << "()); return *p; }\n";
        } else if (alloc) {
            singletons_.insert(c->name);
            out << "// $alloc: lazy singleton, allocated on first use\n";
            out << "static " << c->name << "& " << c->name
                << "_get() { static " << c->name << " i; return i; }\n";
        }
        out << "\n";
    }

    // Free funcs
    for (auto& f : prog.free_funcs) emit_func(*f, "");

    if (qml_bridge_) emit_qml_bridge(prog);

    return out.str();
}

void CodeGen::emit_data(DataDecl& d) {
    // $b' width -> a C++ scalar type for the fields.
    std::string scalar;
    std::string kind = d.kind;
    if (kind.empty()) {
        const std::string& n = d.field_type.names.empty() ? "" : d.field_type.names[0];
        if (n == "float") kind = "FLOAT";
        else if (n == "int" || n == "BlockID") kind = "INT";
        else if (n == "bool") kind = "BOOL";
        else kind = "INT";
    }
    if (kind == "FLOAT") {
        scalar = (d.bit_width == 16) ? "_Float16" : (d.bit_width == 64) ? "double" : "float";
    } else if (kind == "BOOL") {
        scalar = (d.bit_width == 1) ? "bool" : "std::uint8_t";
    } else {
        scalar = (d.bit_width == 8) ? "std::uint8_t" :
                 (d.bit_width == 16) ? "std::uint16_t" :
                 (d.bit_width == 32) ? "std::uint32_t" :
                 (d.bit_width == 64) ? "std::uint64_t" : "std::uint32_t";
    }
    if (d.bit_width_idk) scalar = "std::uint32_t";

    out << "struct " << d.name << " {\n";
    for (size_t i = 0; i < d.fields.size(); ++i) {
        out << "    " << scalar << " " << d.fields[i] << ";\n";
    }
    if (d.simd) out << "    // SIMD-packed\n";
    out << "};\n\n";
}

void CodeGen::emit_class(ClassDecl& c) {
    for (auto& d : c.decorators)
        if (d == "simd") out << "// $SIMD: SIMD-oriented class\n";
    std::string inherit;
    if (!c.inherits.empty()) {
        inherit = " : public " + c.inherits[0];
        for (size_t i = 1; i < c.inherits.size(); ++i) inherit += ", public " + c.inherits[i];
    }
    if (!c.template_params.empty())
        out << template_str(c.template_params) << "\n";
    std::string layout;
    if (c.align > 0) layout += " alignas(" + std::to_string(c.align) + ")";
    if (c.packed) layout += " __attribute__((packed))";
    out << "struct" << layout << " " << c.name << inherit << " {\n";
    indent = 1;
    // where T: Base on the class - a static_assert member is checked when the
    // class template is instantiated (C++17 allows it at class scope).
    emit_constraint_asserts(c.constraints, c.template_params);
    // members from params: declared (and initialized) before fields, because
    // a field initializer may use them and C++ initializes members in
    // declaration order. The constructor below takes them in the same order.
    std::string ctor_args, ctor_inits;
    for (auto& p : c.params) {
        if (p.kind == ParamKind::Self) continue;
        std::string init = p.default_value ? " = " + expr_str(*p.default_value, false) : " = {}";
        if (p.kind == ParamKind::Grouped) {
            for (auto& g : p.group) {
                line(type_to_str(p.type) + " " + g + init + ";");
                if (!ctor_args.empty()) ctor_args += ", ";
                ctor_args += type_to_str(p.type) + " " + g + init;
                ctor_inits += (ctor_inits.empty() ? "" : ", ") + g + "(" + g + ")";
            }
        } else {
            line(type_to_str(p.type) + " " + p.name + init + ";");
            if (!ctor_args.empty()) ctor_args += ", ";
            ctor_args += type_to_str(p.type) + " " + p.name + init;
            ctor_inits += (ctor_inits.empty() ? "" : ", ") + p.name + "(" + p.name + ")";
        }
    }
    std::vector<std::pair<std::string, std::string>> bitfields;
    for (auto& f : c.fields) {
        if (f->is_signal) {
            std::string t = f->type.names.empty() ? std::string() : type_to_str(f->type);
            line("ijr::Signal<" + t + "> " + f->name + ";");
            continue;
        }
        std::string al = f->align > 0 ? "alignas(" + std::to_string(f->align) + ") " : std::string();
        if (!f->section.empty()) al = "__attribute__((section(\"" + f->section + "\"))) " + al;
        if (f->bits > 0) {
            // C++17 bitfields cannot have default member initializers:
            // the zero/initial value is applied by the constructor below.
            line(al + type_to_str(f->type) + " " + f->name + " : " + std::to_string(f->bits) + ";");
            bitfields.push_back({f->name, f->init ? expr_str(*f->init, false) : std::string("0")});
            continue;
        }
        line(al + (f->is_static ? "inline static " : std::string()) + type_to_str(f->type) + " " + f->name + (f->init ? " = " + expr_str(*f->init, false) : "") + ";");
    }
    // constructor from params (P(4)); the all-default signature also serves
    // as the default constructor. Bitfields are initialized here as well.
    std::string all_inits = ctor_inits;
    for (auto& b : bitfields)
        all_inits += (all_inits.empty() ? "" : ", ") + b.first + "(" + b.second + ")";
    if (!ctor_args.empty() || !bitfields.empty())
        line(c.name + "(" + ctor_args + ")" + (all_inits.empty() ? "" : " : " + all_inits) + " {}");
    // properties: getter + setter + a transparent proxy member.
    for (auto& pr : c.props) {
        std::string ty = type_to_str(pr->type);
        std::string nm = pr->name;
        line(ty + " " + nm + "_get_() const {");
        indent++; line(stmts_str(pr->get_body)); indent--;
        line("}");
        line("void " + nm + "_set_(" + ty + " " + pr->set_param + ") {");
        indent++; line(stmts_str(pr->set_body)); indent--;
        line("}");
        std::string owner = "((" + c.name + "*)((char*)this - offsetof(" + c.name + ", " + nm + ")))";
        line("struct " + nm + "_prop_t {");
        indent++;
        line("operator " + ty + "() const { return " + owner + "->" + nm + "_get_(); }");
        line(nm + "_prop_t& operator=(" + ty + " v) { " + owner + "->" + nm + "_set_(v); return *this; }");
        indent--;
        line("};");
        line(nm + "_prop_t " + nm + ";");
    }
    for (auto& m : c.funcs) {
        emit_func(*m, c.name);
        // A const-callable forwarding overload: std::vector's operator==
        // compares const elements, so `array[Num] ==` needs operator== on a
        // const Num while the real body keeps its mutable `this`.
        static const std::set<std::string> const_ops = {"+", "-", "*", "/", "==", "!=", "<", ">", "<=", ">=", "[]"};
        if (m->is_static || !const_ops.count(m->name) || !m->named_rets.empty()) continue;
        std::string ret = type_to_str(m->ret);
        if (ret == "auto") continue;
        bool variadic = false;
        std::string arg_names;
        for (auto& p : m->params) {
            if (p.is_variadic) variadic = true;
            if (p.kind == ParamKind::Self) continue;
            if (p.kind == ParamKind::Grouped) {
                for (auto& g : p.group) { if (!arg_names.empty()) arg_names += ", "; arg_names += g; }
            } else {
                if (!arg_names.empty()) arg_names += ", ";
                arg_names += p.name;
            }
        }
        if (variadic) continue;
        line(ret + " operator" + m->name + "(" + param_list(*m, false) + ") const {");
        indent++;
        line("return const_cast<" + c.name + "*>(this)->operator" + m->name + "(" + arg_names + ");");
        indent--;
        line("}");
    }
    // $move : emit C++ move constructor + move assignment (avoid copies).
    for (auto& d : c.decorators)
        if (d == "move") {
            // the param constructor above already provides the default ctor
            if (ctor_args.empty() && bitfields.empty()) line(c.name + "() = default;");
            line(c.name + "(" + c.name + "&&) noexcept = default;");
            line(c.name + "& operator=(" + c.name + "&&) noexcept = default;");
            break;
        }
    indent = 0;
    out << "};\n\n";
}

void CodeGen::emit_error_class(ErrorClassDecl& c) {
    std::string inherit = " : public std::exception";
    if (!c.inherits.empty()) {
        inherit = " : public " + c.inherits[0];
        for (size_t i = 1; i < c.inherits.size(); ++i) inherit += ", public " + c.inherits[i];
    }
    out << "struct " << c.name << inherit << " {\n";
    indent = 1;
    // members from params (if not already declared as fields)
    for (auto& p : c.params) {
        if (p.kind == ParamKind::Grouped) {
            for (auto& g : p.group)
                line(type_to_str(p.type) + " " + g + ";");
        } else if (p.kind != ParamKind::Self) {
            line(type_to_str(p.type) + " " + p.name + ";");
        }
    }
    for (auto& f : c.fields) {
        line((f->is_static ? "inline static " : std::string()) + type_to_str(f->type) + " " + f->name + (f->init ? " = " + expr_str(*f->init, false) : "") + ";");
    }
    // The error's text: its own InMySelf(params...) when it defines one (the
    // interpreter calls it too), otherwise the class name and the constructor
    // arguments - the same fallback the interpreter uses.
    FuncDecl* msgFn = nullptr;
    for (auto& m : c.funcs)
        if (m->name == "InMySelf") msgFn = m.get();
    std::vector<std::string> argNames;
    for (auto& p : c.params) {
        if (p.kind == ParamKind::Self) continue;
        if (p.kind == ParamKind::Grouped) { for (auto& g : p.group) argNames.push_back(g); }
        else argNames.push_back(p.name);
    }
    std::string msgExpr;
    if (msgFn) {
        msgExpr = "InMySelf(";
        for (size_t i = 0; i < argNames.size(); ++i) { if (i) msgExpr += ", "; msgExpr += argNames[i]; }
        msgExpr += ")";
    } else {
        // Only arguments the runtime can print (a user type has no to_str).
        static const std::set<std::string> printable = {
            "std::string", "bool", "int", "long", "long long", "unsigned", "unsigned long",
            "unsigned long long", "double", "float", "char"};
        msgExpr = "std::string(\"" + c.name + "\")";
        size_t at = 0;
        bool any = false;
        for (auto& p : c.params) {
            if (p.kind == ParamKind::Self) continue;
            size_t count = p.kind == ParamKind::Grouped ? p.group.size() : 1;
            bool canPrint = printable.count(type_to_str(p.type)) != 0;
            for (size_t i = 0; i < count; ++i, ++at) {
                if (!canPrint) continue;
                msgExpr += " + (" + std::string(any ? "\", \"" : "\"(\"") + ") + ijr::to_str(" + argNames[at] + ")";
                any = true;
            }
        }
        if (any) msgExpr += " + \")\"";
    }
    // constructor from params
    if (!c.params.empty()) {
        std::string args, inits;
        for (auto& p : c.params) {
            if (p.kind == ParamKind::Self) continue;
            if (p.kind == ParamKind::Grouped) {
                for (auto& g : p.group) {
                    if (!args.empty()) args += ", ";
                    args += type_to_str(p.type) + " " + g;
                    inits += (inits.empty() ? "" : ", ") + g + "(" + g + ")";
                }
            } else {
                if (!args.empty()) args += ", ";
                args += type_to_str(p.type) + " " + p.name;
                inits += (inits.empty() ? "" : ", ") + p.name + "(" + p.name + ")";
            }
        }
        line(c.name + "(" + args + ") : " + (inits.empty() ? "" : inits) + " { msg = " + msgExpr + "; }");
    }
    // Error message + what() so `#error` / e.what() produce meaningful text.
    line("std::string msg" + (c.params.empty() ? " = " + msgExpr : std::string()) + ";");
    if (c.inherits.empty())
        line("const char* what() const noexcept override { return msg.c_str(); }");
    else
        line("const char* what() const noexcept { return msg.c_str(); }");
    for (auto& m : c.funcs) emit_func(*m, c.name);
    indent = 0;
    out << "};\n\n";
}

// Whether a function *could* be emitted as a C++20 coroutine: a concrete
// scalar return type (a Task<T> is consumed by converting to T at non-awaited
// call sites, which only works for built-in operator contexts), and no
// context that cannot hold co_await/co_return. Whether it *is* one also
// depends on async propagation (async_calls_).
bool CodeGen::can_be_coroutine(const FuncDecl& f) {
    if (f.await_unsupported) return false;
    if (f.name == "main" || f.name == "InMySelf" || f.name == "Del" || f.risk_except) return false;
    if (!f.named_rets.empty()) return false;
    for (auto& d : f.decorators)
        if (d == "kernel" || d == "naked" || d == "simd") return false;
    static const std::set<std::string> scalar = {
        "int", "float", "double", "bool", "char", "short", "long", "long long",
        "unsigned", "unsigned int", "unsigned char", "unsigned short",
        "unsigned long", "unsigned long long", "signed char", "signed int",
        "signed short", "signed long", "signed long long",
    };
    return scalar.count(type_to_str(f.ret)) != 0;
}

// A function emitted as a coroutine (Task<T>): see async_calls_ in emit().
bool CodeGen::is_async_func(const FuncDecl& f) {
    return can_be_coroutine(f) && async_calls_.count(f.name) != 0;
}

// The C++ return type: a coroutine returns ijr::Task<T>.
std::string CodeGen::func_return_type(FuncDecl& f) {
    std::string ret = type_to_str(f.ret);
    return is_async_func(f) ? "ijr::Task<" + ret + ">" : ret;
}

std::string CodeGen::func_cname(FuncDecl& f) {
    // operator-overload methods: f.name is "+" etc -> "operator+".
    static const std::string ops[] = {"+","-","*","/","//","==","!=","<",">","<=",">=","[]"};
    for (auto& o : ops) if (f.name == o) return "operator" + o;
    return f.name;
}

std::string CodeGen::param_list(FuncDecl& f, bool with_defaults) {
    std::string params;
    for (auto& p : f.params) {
        if (p.kind == ParamKind::Self) continue;
        if (!params.empty()) params += ", ";
        // $const param -> const T&  ;  ref/out param -> T&
        std::string constref = p.is_const ? "const " : "";
        std::string ref = (p.is_const || p.is_ref) ? "&" : "";
        if (p.is_variadic) {
            // Variadic tail: collect into array[T] (std::vector<T>).
            params += "std::vector<" + type_to_str(p.type) + "> " + p.name;
            if (p.name.empty() && p.kind == ParamKind::Grouped && p.group.size() == 1)
                params += p.group[0];
            continue;
        }
        if (p.kind == ParamKind::Grouped) {
            std::string pt = type_to_str(p.type);
            for (size_t i = 0; i < p.group.size(); ++i) {
                if (i) params += ", ";
                params += constref + pt + ref + " " + p.group[i];
                if (with_defaults && p.default_value && i == p.group.size() - 1)
                    params += " = " + expr_str(*p.default_value, false);
            }
        } else {
            if (p.is_variadic) {
                // Variadic tail: collect into array[T] (std::vector<T>).
                params += "std::vector<" + type_to_str(p.type) + "> " + p.name;
                continue;
            }
            params += constref + type_to_str(p.type) + ref + " " + p.name +
                ((with_defaults && p.default_value) ? " = " + expr_str(*p.default_value, false) : "");
        }
    }
    return params;
}

// where T: Base - enforced in C++ as a static_assert in the function body.
// A class constraint accepts T == Base or any T deriving from it; a
// primitive constraint (T: int) is an exact match. Value template params
// are skipped (the constraint names a type).
void CodeGen::emit_constraint_asserts(const FuncDecl& f) {
    emit_constraint_asserts(f.constraints, f.template_params);
}

void CodeGen::emit_constraint_asserts(const std::vector<TypeConstraint>& constraints,
                                      const std::vector<TemplateParam>& template_params) {
    for (auto& tc : constraints) {
        bool is_type = true;
        for (auto& tp : template_params)
            if (tp.name == tc.param && tp.kind != "type") is_type = false;
        if (!is_type) continue;
        std::string c = type_to_str(tc.type);
        line("static_assert(std::is_base_of_v<" + c + ", " + tc.param +
             "> || std::is_same_v<" + c + ", " + tc.param + ">, \"constraint " +
             tc.param + ": " + c + "\");");
    }
}

void CodeGen::emit_func(FuncDecl& f, const std::string& classname) {
    for (auto& d : f.decorators)
        if (d == "simd") out << "// $SIMD: SIMD-oriented function\n";
    std::string ret = type_to_str(f.ret);
    if (!f.named_rets.empty()) {
        if (f.named_rets.size() == 1) {
            ret = type_to_str(f.named_rets[0].type);
        } else {
            ret = "std::tuple<";
            for (size_t i = 0; i < f.named_rets.size(); ++i) {
                if (i) ret += ", ";
                ret += type_to_str(f.named_rets[i].type);
            }
            ret += ">";
        }
    }
    if (ret == "void" && f.name == "InMySelf") ret = "void";

    // Await in this function becomes a real coroutine (co_await/co_return).
    bool async = is_async_func(f);
    FlagGuard async_guard(async_func_, async);
    std::string task_ret = ret;
    if (async) ret = "ijr::Task<" + ret + ">";

    // CLI entry point: `func main(args : array[str]) -> int` becomes
    // int main(int argc, char** argv) with args built from argv[1..].
    bool main_args = (f.name == "main" && f.params.size() == 1 &&
                      !f.params[0].type.names.empty() && f.params[0].type.names[0] == "array");

    // A forward declaration exists for free functions with a concrete return
    // type and it carries the default arguments; otherwise they stay here.
    bool has_fwd = classname.empty() && f.name != "main" && type_to_str(f.ret) != "auto";
    std::string params = param_list(f, !has_fwd);   // skip the self param -> implicit this
    if (main_args) params = "";

    // Named returns become locals; a bare `return` yields them.
    const std::vector<ParamNode>* saved_named = named_rets_;
    named_rets_ = f.named_rets.empty() ? nullptr : &f.named_rets;
    bool saved_simd = simd_func_;
    simd_func_ = false;
    for (auto& d : f.decorators) if (d == "simd") simd_func_ = true;
    auto emit_named_decls = [&]() {
        if (main_args)
            line("std::vector<std::string> " + f.params[0].name + "(argv + 1, argv + argc);");
        for (auto& nr : f.named_rets)
            line(type_to_str(nr.type) + " " + nr.name + "{};");
    };

    std::string cname = func_cname(f);
    // RAII destructor: `func Del(child: self)` -> `~ClassName()`.
    std::string head;
    if (f.name == "Del" && !classname.empty())
        head = "~" + classname + "()";
    else if (main_args)
        head = ret + " main(int argc, char** argv)";
    else
        head = (f.is_static ? "static " : std::string()) + ret + " " + cname + "(" + params + ")";
    for (auto& d : f.decorators)
        if (d.rfind("section(", 0) == 0)
            head = "__attribute__((section(\"" + d.substr(8, d.size() - 9) + "\"))) " + head;
    for (auto& d : f.decorators)
        if (d == "export")
            head = "extern \"C\" __attribute__((visibility(\"default\"))) " + head;
    for (auto& d : f.decorators) {
        if (d == "naked")
            head = "__attribute__((naked)) " + head;
        else if (d.rfind("cc(", 0) == 0) {
            std::string cc = d.substr(3, d.size() - 4);
            std::string attr = cc == "sysv" ? "sysv_abi" : cc == "ms" ? "ms_abi" :
                               cc == "fast" ? "fastcall" : cc == "std" ? "stdcall" :
                               cc == "cdecl" ? "cdecl" : cc + "_abi";
            head = "__attribute__((" + attr + ")) " + head;
        }
    }
    if (!f.template_params.empty())
        line(template_str(f.template_params));
    if (f.risk_try) {
        // @Risk Try: the guarded region. The risk (exception) PROPAGATES to
        // the caller so an `else` fallback can catch it; we do not swallow it.
        line(head + " {");
        indent++;
        emit_named_decls();
        emit_constraint_asserts(f);
        line(stmts_str(f.body));
        if (async) line("co_return ijr_detail::no_return<" + task_ret + ">();");
        indent--;
        line("}");
        named_rets_ = saved_named;
        simd_func_ = saved_simd;
        return;
    }
    if (f.risk_except) {
        line(head + " {");
        indent++;
        emit_named_decls();
        emit_constraint_asserts(f);
        line("try {");
        indent++;
        line(stmts_str(f.body));
        indent--;
        line("} catch (const std::exception& __e) { ijr::set_error(__e.what()); /* Risk::except */ }");
        indent--;
        line("}");
        named_rets_ = saved_named;
        simd_func_ = saved_simd;
        return;
    }

    // normal
    // The entry point reports an uncaught runtime error the way the
    // interpreter does ("runtime error: ...", exit code 1) instead of
    // letting std::terminate abort the process. The try wraps the body, so
    // it also covers a coroutine main (the error is reported from inside
    // the coroutine) and awaits that throw.
    bool entry = (f.name == "main" && classname.empty());
    line(head + " {");
    indent++;
    emit_named_decls();
    emit_constraint_asserts(f);
    if (entry) { line("try {"); indent++; }
    line(stmts_str(f.body));
    if (entry) {
        indent--;
        line("} catch (const std::exception& __e) {");
        indent++;
        line("std::cerr << \"runtime error: \" << __e.what() << \"\\n\";");
        line(std::string(async ? "co_return" : "return") + " 1;");
        indent--;
        line("}");
    }
    if (async) line("co_return ijr_detail::no_return<" + task_ret + ">();");
    indent--;
    line("}");
    named_rets_ = saved_named;
    simd_func_ = saved_simd;
}

// Emit a list of statements as a single indented block (already delimited).
std::string CodeGen::stmts_str(std::vector<StmtPtr>& stmts) {
    std::string body;
    std::string saved = out.str();
    out.str("");
    for (auto& s : stmts) {
        pad();
        if (auto* r = dynamic_cast<ReturnStmt*>(s.get())) {
            std::string rk = async_func_ ? "co_return" : "return";
            if (r->els.has) {
                // return X else (...) -> try { return X; } catch (...) { arm... }
                out << "try { " << rk << " " << expr_str(*r->value, false) << "; } catch (const std::exception& __e) { ijr::set_error(__e.what()); ";
                FlagGuard no_auto(no_auto_await_, true);   // no co_await in a catch
                for (auto& es : r->els.stmts) {
                    if (auto* c = dynamic_cast<CallErrStmt*>(es.get()))
                        out << "throw " << type_to_str(c->type) << "(" << exprs_csv(c->args) << "); ";
                    else if (auto* rs = dynamic_cast<ReturnStmt*>(es.get()))
                        out << rk << " " << (rs->value ? expr_str(*rs->value, true) : "") << "; ";
                    else if (auto* esx = dynamic_cast<ExprStmt*>(es.get()))
                        out << expr_str(*esx->expr, true) << "; ";
                }
                out << "}\n";
            } else {
                if (!r->value && named_rets_ && !named_rets_->empty()) {
                    // Named returns: bare `return` yields the declared results.
                    if (named_rets_->size() == 1) {
                        out << rk << " " << (*named_rets_)[0].name << ";\n";
                    } else {
                        out << rk << " std::make_tuple(";
                        for (size_t i = 0; i < named_rets_->size(); ++i) {
                            if (i) out << ", ";
                            out << (*named_rets_)[i].name;
                        }
                        out << ");\n";
                    }
                } else if (!r->value && async_func_) {
                    out << "co_return {};\n";
                } else {
                    out << rk << " " << (r->value ? expr_str(*r->value, false) : "") << ";\n";
                }
            }
        }
        else if (auto* rf = dynamic_cast<RefDecl*>(s.get())) {
            out << type_to_str(rf->type) << "& " << rf->name
                << (rf->init ? " = " + expr_str(*rf->init, false) : "") << ";\n";
        }
        else if (auto* bd = dynamic_cast<BindDecl*>(s.get())) {
            out << "auto [";
            for (size_t i = 0; i < bd->names.size(); ++i) { if (i) out << ", "; out << bd->names[i]; }
            out << "] = " << expr_str(*bd->init, false) << ";\n";
        }
        else if (auto* v = dynamic_cast<VarDecl*>(s.get())) {
            bool has_type = !v->type.names.empty();
            std::string base = has_type ? type_to_str(v->type) : "";
            std::string tn;
            bool numeric = !has_type || base == "int" || base == "float" || base == "double";
            if (v->bit_width != 0 && numeric) {
                // b'N fixed width, or b'IDK (>64) dynamic width.
                bool is_float = has_type ? (base == "float" || base == "double")
                                         : (v->init && dynamic_cast<FloatLit*>(v->init.get()));
                if (is_float) {
                    tn = (v->bit_width == 32) ? "float" : "double";
                } else {
                    switch (v->bit_width) {
                        case 8:  tn = "int8_t";  break;
                        case 16: tn = "int16_t"; break;
                        case 32: tn = "int32_t"; break;
                        case 64: tn = "int64_t"; break;
                        default: tn = "ijr::IjrBig"; // b'IDK / >64: arbitrary width
                    }
                }
            } else if (v->inferred || !has_type) {
                tn = "auto";
            } else {
                tn = base;
            }
            bool plain = !dynamic_cast<ScopedDecl*>(s.get()) && !dynamic_cast<RefDecl*>(s.get());
            // array[auto] xs = [...] : C++17 CTAD deduces the element type.
            bool autoVec = has_type && v->type.names.size() > 0 && v->type.names[0] == "array" &&
                           !v->type.generics.empty() && v->type.generics[0]->names.size() == 1 &&
                           v->type.generics[0]->names[0] == "auto" &&
                           v->init && dynamic_cast<ArrayLit*>(v->init.get());
            if (autoVec) {
                if (dynamic_cast<ArrayLit*>(v->init.get())->items.empty())
                    throw std::runtime_error("array[auto] cannot deduce from an empty literal - name the element type");
                tn = "std::vector";
            }
            // A declaration with an else arm is emitted as the try/catch it
            // means, not as a lambda: the arm is a real code path of this
            // function, so `return` in it returns from the function, and the
            // variable exists before the arm runs (it can name and assign it).
            if (auto* ee = v->init ? dynamic_cast<ElseExpr*>(v->init.get()) : nullptr) {
                bool simple_arm = true;
                for (auto& ast : ee->els.stmts)
                    if (!dynamic_cast<CallErrStmt*>(ast.get()) && !dynamic_cast<ReturnStmt*>(ast.get()) &&
                        !dynamic_cast<ExprStmt*>(ast.get())) simple_arm = false;
                if (plain && has_type && tn != "auto" && !v->is_comptime && !v->is_simd &&
                    !async_func_ && simple_arm) {
                    std::string ve = expr_str(*ee->value, true);
                    if (v->type.pointer) ve = "static_cast<" + base + ">(" + ve + ")";
                    out << tn << " " << v->name << "{};\n";
                    pad();
                    out << "try { " << v->name << " = " << ve << "; } "
                           "catch (const std::exception& __e) { ijr::set_error(__e.what()); ";
                    for (size_t i = 0; i < ee->els.stmts.size(); ++i) {
                        Stmt* ast = ee->els.stmts[i].get();
                        bool last = i + 1 == ee->els.stmts.size();
                        if (auto* ac = dynamic_cast<CallErrStmt*>(ast))
                            out << "throw " << type_to_str(ac->type) << "(" << exprs_csv(ac->args) << "); ";
                        else if (auto* ar = dynamic_cast<ReturnStmt*>(ast))
                            out << "return " << (ar->value ? expr_str(*ar->value, true) : "") << "; ";
                        else if (auto* ax = dynamic_cast<ExprStmt*>(ast)) {
                            std::string ex = expr_str(*ax->expr, true);
                            if (last)
                                out << "ijr::arm_assign(" << v->name << ", [&]() { return " << ex << "; }); ";
                            else out << ex << "; ";
                        }
                    }
                    out << "}\n";
                    continue;
                }
            }
            std::string init;
            if (v->init) {
                // `auto x = f()` keeps the Task: it must be awaited later.
                FlagGuard no_auto(no_auto_await_, tn == "auto");
                init = expr_str(*v->init, true);
            }
            if (v->init) {
                // Array literal: let the declared vector type drive it, so
                // `array[str] xs = ["a", "b"]` doesn't rely on CTAD.
                auto* al = dynamic_cast<ArrayLit*>(v->init.get());
                if (al && al->types.empty() && has_type &&
                    v->type.names.size() > 0 && v->type.names[0] == "array" &&
                    !v->type.generics.empty()) {
                    if (al->items.empty()) {
                        init = "{}";
                    } else {
                        std::string lit = autoVec ? "std::vector{"
                            : "std::vector<" + type_to_str(*v->type.generics[0]) + ">{";
                        for (size_t k = 0; k < al->items.size(); ++k) {
                            if (k) lit += ", ";
                            lit += expr_str(*al->items[k], false);
                        }
                        init = lit + "}";
                    }
                }
            }
            if (v->is_simd && !has_type && v->init)
                init = "ijr::SIMD(" + init + ")";   // broadcast scalar / keep vector
            // A pointer declaration casts its initializer to the declared
            // pointer type. C allocation functions return void*, and C++
            // has no implicit void* -> T* conversion; this keeps
            // `int* p = malloc(8)` working across header interop.
            if (v->init && has_type && v->type.pointer && !v->inferred && !autoVec)
                init = "static_cast<" + base + ">(" + init + ")";
            if (plain && !v->init && !v->inferred && v->bit_width == 0 && has_type && singletons_.count(tn)) {
                // $balloc / $alloc type: bind to the shared singleton instance.
                out << tn << "& " << v->name << " = " << tn << "_get();\n";
            } else {
                out << (v->is_comptime ? "constexpr " : "") << tn << " " << v->name
                    << (v->init ? " = " + init : "") << ";\n";
            }
        }
        else if (auto* e = dynamic_cast<ExprStmt*>(s.get())) {
            out << expr_str(*e->expr, true) << ";\n";
        }
        else if (auto* del = dynamic_cast<DeleteStmt*>(s.get())) {
            out << "delete (" << expr_str(*del->operand, true) << ");\n";
        }
        else if (auto* fe = dynamic_cast<FenceStmt*>(s.get())) {
            std::string ord = "__ATOMIC_SEQ_CST";
            if (fe->order == "acquire") ord = "__ATOMIC_ACQUIRE";
            else if (fe->order == "release") ord = "__ATOMIC_RELEASE";
            else if (fe->order == "acq_rel") ord = "__ATOMIC_ACQ_REL";
            else if (fe->order != "seq_cst") throw std::runtime_error("unknown fence order '" + fe->order + "'");
            out << "__atomic_thread_fence(" << ord << ");\n";
        }
        else if (auto* th = dynamic_cast<ThreadStmt*>(s.get())) {
            auto* call = dynamic_cast<CallExpr*>(th->call.get());
            if (!call) throw std::runtime_error("$thread needs a call expression");
            out << "std::thread " << th->name << "(" << expr_str(*call->callee, false);
            for (auto& a : call->args) out << ", " << expr_str(*a, false);
            out << ");\n";
        }
        else if (auto* jn = dynamic_cast<JoinStmt*>(s.get())) {
            out << jn->name << ".join();\n";
        }
        else if (auto* at = dynamic_cast<AtomicStmt*>(s.get())) {
            std::string tgt = "(&(" + expr_str(*at->target, true) + "))";
            std::string val = expr_str(*at->value, true);
            if (at->op == "+=") out << "__atomic_add_fetch(" << tgt << ", " << val << ", __ATOMIC_SEQ_CST);\n";
            else if (at->op == "-=") out << "__atomic_sub_fetch(" << tgt << ", " << val << ", __ATOMIC_SEQ_CST);\n";
            else out << "__atomic_store_n(" << tgt << ", " << val << ", __ATOMIC_SEQ_CST);\n";
        }
        else if (dynamic_cast<BreakStmt*>(s.get())) {
            out << "break;\n";
        }
        else if (dynamic_cast<ContinueStmt*>(s.get())) {
            out << "continue;\n";
        }
        else if (auto* bb = dynamic_cast<BlockStmt*>(s.get())) {
            out << stmts_str(bb->body);   // same scope, no braces
        }
        else if (auto* cb = dynamic_cast<ComptimeBlockStmt*>(s.get())) {
            out << stmts_str(cb->body);   // no braces: the declarations stay visible
        }
        else if (auto* i = dynamic_cast<IfStmt*>(s.get())) {
            out << (i->is_comptime ? "if constexpr (" : "if (") << expr_str(*i->cond, false) << ") {\n";
            indent++; out << stmts_str(i->then_body); indent--;
            pad(); out << "}";
            if (!i->else_body.empty()) { out << " else {\n"; indent++; out << stmts_str(i->else_body); indent--; pad(); out << "}"; }
            out << "\n";
        }
        else if (auto* w = dynamic_cast<WhileStmt*>(s.get())) {
            out << "while (" << expr_str(*w->cond, false) << ") {\n";
            indent++; out << stmts_str(w->body); indent--;
            pad(); out << "}\n";
        }
        else if (auto* fo = dynamic_cast<ForStmt*>(s.get())) {
            if (simd_func_) out << "#pragma GCC ivdep\n";
            pad();
            out << "for (" << type_to_str(fo->init->type) << " " << fo->init->name
                << (fo->init->init ? " = " + expr_str(*fo->init->init, false) : "") << "; "
                << expr_str(*fo->cond, false) << "; ";
            switch (fo->inc_op) {
                case IncOp::Inc: out << "++" << fo->init->name; break;
                case IncOp::Dec: out << "--" << fo->init->name; break;
                case IncOp::Double: out << fo->init->name << " *= 2"; break;
                case IncOp::AddN: out << fo->init->name << " += " << fo->inc_n; break;
                case IncOp::SubN: out << fo->init->name << " -= " << fo->inc_n; break;
                case IncOp::MulN: out << fo->init->name << " *= " << fo->inc_n; break;
                case IncOp::IntDivN: out << fo->init->name << " = ijr::idiv(" << fo->init->name << ", " << fo->inc_n << ")"; break;
                case IncOp::RevDivN: out << fo->init->name << " = ijr::idiv(" << fo->inc_n << ", " << fo->init->name << ")"; break;
            }
            out << ") {\n";
            indent++; out << stmts_str(fo->body); indent--;
            pad(); out << "}\n";
        }
        else if (auto* fe = dynamic_cast<ForEachStmt*>(s.get())) {
            if (simd_func_) out << "#pragma GCC ivdep\n";
            pad();
            out << "for (auto&& " << fe->name << " : " << expr_str(*fe->iterable, false) << ") {\n";
            indent++; out << stmts_str(fe->body); indent--;
            pad(); out << "}\n";
        }
        else if (auto* ce = dynamic_cast<CallErrStmt*>(s.get())) {
            out << "throw " << type_to_str(ce->type) << "(" << exprs_csv(ce->args) << ");\n";
        }
        else if (auto* sc = dynamic_cast<ScopedDecl*>(s.get())) {
            out << "{ " << type_to_str(sc->type) << " " << sc->name
                << (sc->init ? " = " + expr_str(*sc->init, false) : "") << "; ";
            // RAII scope: nothing else to wrap (single-statement hint emitted)
            out << "}\n";
        }
        else if (auto* rf = dynamic_cast<RefDecl*>(s.get())) {
            out << type_to_str(rf->type) << "& " << rf->name
                << (rf->init ? " = " + expr_str(*rf->init, false) : "") << ";\n";
        }
        else {
            out << "/* statement */\n";
        }
    }
    std::string block = out.str();
    out.str("");
    out << saved;
    return block;
}

// Helper: join expression args with commas.
std::string CodeGen::exprs_csv(std::vector<ExprPtr>& args) {
    std::string s;
    for (auto& a : args) { if (!s.empty()) s += ", "; s += expr_str(*a, false); }
    return s;
}

// The body of a C++ string literal for Ijr++ literal text. Escape sequences
// are kept as text on purpose: the C++ compiler decodes them, exactly like the
// interpreter's decodeEscapes does. Only characters that cannot appear inside
// a C++ string literal (a real newline/CR/NUL from a multi-line source literal)
// are re-escaped.
static std::string cpp_string_body(const std::string& raw) {
    std::string out;
    for (size_t i = 0; i < raw.size(); ++i) {
        char c = raw[i];
        // A backslash before a real newline: escape the backslash too, so C++
        // does not splice the line away (the interpreter keeps both).
        if (c == '\\' && i + 1 < raw.size() && (raw[i + 1] == '\n' || raw[i + 1] == '\r')) {
            out += "\\\\";
            out += raw[i + 1] == '\n' ? "\\n" : "\\r";
            ++i;
            continue;
        }
        switch (c) {
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\0': out += "\\000"; break;
            default: out += c;
        }
    }
    return out;
}

// Emit an expression as a string.
// f"text {expr}" -> a C++ expression: literal pieces stay exactly as the
// interpreter keeps them, embedded expressions go through ijr::fmt so both
// backends format values the same way.
std::string CodeGen::fstring_str(const std::string& text) {
    std::string result;
    std::string lit;
    auto flush = [&]() {
        if (lit.empty()) return;
        if (!result.empty()) result += " + ";
        result += "\"" + cpp_string_body(lit) + "\"";
        lit.clear();
    };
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
            ExprPtr ex = parseSubExpr(sub);
            if (ex) {
                flush();
                if (!result.empty()) result += " + ";
                result += "ijr::fmt(" + expr_str(*ex, false) + ")";
            } else {
                lit += "{" + sub + "}";   // keep it literal, like the interpreter
            }
            i = (j < text.size()) ? j + 1 : text.size();
            continue;
        }
        lit += c;
        ++i;
    }
    flush();
    return result.empty() ? "std::string()" : result;
}

// Parse an f-string {expr} standalone; feature flags it discovers belong to
// the enclosing program.
ExprPtr CodeGen::parseSubExpr(const std::string& code) {
    std::string src = "func __ijr_f__() -> int:\n    return " + code + "\n";
    std::unique_ptr<Program> sub;
    try {
        Lexer lex(src);
        Parser p(lex.tokenize());
        p.allow_bare_await();   // the enclosing body decides what await means
        sub = p.parse_program();
    } catch (...) { return nullptr; }
    if (!sub) return nullptr;
    if (prog_) {
        prog_->uses_dyn = prog_->uses_dyn || sub->uses_dyn;
        prog_->uses_any = prog_->uses_any || sub->uses_any;
        prog_->uses_big = prog_->uses_big || sub->uses_big;
        prog_->uses_simd = prog_->uses_simd || sub->uses_simd;
        prog_->uses_await = prog_->uses_await || sub->uses_await;
        prog_->uses_thread = prog_->uses_thread || sub->uses_thread;
        prog_->uses_syscall = prog_->uses_syscall || sub->uses_syscall;
        prog_->uses_insn = prog_->uses_insn || sub->uses_insn;
    }
    if (!sub->free_funcs.empty() && !sub->free_funcs[0]->body.empty()) {
        if (auto* r = dynamic_cast<ReturnStmt*>(sub->free_funcs[0]->body[0].get()))
            if (r->value) return std::move(r->value);
    }
    return nullptr;
}

std::string CodeGen::expr_str(Expr& e, bool as_stmt) {
    if (auto* il = dynamic_cast<IntLit*>(&e)) return std::to_string(il->value);
    if (auto* fl = dynamic_cast<FloatLit*>(&e)) {
        // shortest representation that round-trips (std::to_string keeps only
        // 6 decimals and silently loses precision); keep it a float literal
        // so array-literal deduction stays vector<double>.
        char buf[64];
        auto res = std::to_chars(buf, buf + sizeof buf, fl->value);
        std::string t(buf, res.ptr);
        if (t.find('.') == std::string::npos && t.find('e') == std::string::npos &&
            t.find('E') == std::string::npos && t != "inf" && t != "-inf" && t != "nan")
            t += ".0";
        return t;
    }
    if (auto* bl = dynamic_cast<BoolLit*>(&e)) return bl->value ? "true" : "false";
    if (auto* sl = dynamic_cast<StrLit*>(&e)) {
        if (sl->is_fstring) return fstring_str(sl->value);
        return "\"" + cpp_string_body(sl->value) + "\"";
    }
    if (dynamic_cast<NullLit*>(&e)) return "nullptr";
    if (dynamic_cast<ErrorLit*>(&e)) return "ijr::error()";
    if (auto* id = dynamic_cast<IdentExpr*>(&e)) return id->name;
    if (dynamic_cast<SelfExpr*>(&e)) return "(*this)";

    if (auto* b = dynamic_cast<BinaryExpr*>(&e)) {
        // Division and modulo go through the guarded runtime helpers so a
        // zero divisor is the language's runtime error (catchable by an else
        // arm) instead of C++ undefined behaviour.
        if (b->op == BinOp::Div || b->op == BinOp::IntDiv)
            return "ijr::idiv(" + expr_str(*b->l, false) + ", " + expr_str(*b->r, false) + ")";
        if (b->op == BinOp::Mod)
            return "ijr::imod(" + expr_str(*b->l, false) + ", " + expr_str(*b->r, false) + ")";
        // + is arithmetic or concatenation depending on the operand types, a
        // decision the runtime helper makes (the interpreter decides it from
        // the values).
        if (b->op == BinOp::Add)
            return "ijr::add(" + expr_str(*b->l, false) + ", " + expr_str(*b->r, false) + ")";
        std::string op;
        switch (b->op) {
            case BinOp::Add: op="+"; break; case BinOp::Sub: op="-"; break;
            case BinOp::Mul: op="*"; break; case BinOp::Div: op="/"; break;
            case BinOp::IntDiv: op="/"; break; case BinOp::Mod: op="%"; break; case BinOp::Eq: op="=="; break;
            case BinOp::Ne: op="!="; break; case BinOp::Lt: op="<"; break;
            case BinOp::Gt: op=">"; break; case BinOp::Le: op="<="; break;
            case BinOp::Ge: op=">="; break; case BinOp::And: op="&&"; break;
            case BinOp::Or: op="||"; break;
            case BinOp::BitAnd: op="&"; break; case BinOp::BitOr: op="|"; break;
            case BinOp::BitXor: op="^"; break; case BinOp::Shl: op="<<"; break;
            case BinOp::Shr: op=">>"; break;
        }
        return "(" + expr_str(*b->l, false) + " " + op + " " + expr_str(*b->r, false) + ")";
    }
    if (auto* u = dynamic_cast<UnaryExpr*>(&e)) {
        std::string op = (u->op == UnOp::Neg) ? "-" : (u->op == UnOp::Not) ? "!" : (u->op == UnOp::BitNot) ? "~" : "&";
        return op + expr_str(*u->operand, false);
    }
    if (auto* t = dynamic_cast<TernaryExpr*>(&e))
        return "(" + expr_str(*t->cond, false) + " ? " + expr_str(*t->then_e, false) + " : " + expr_str(*t->else_e, false) + ")";
    if (auto* a = dynamic_cast<AssignExpr*>(&e)) {
        // Compound / and % keep the guarded behaviour, evaluating the target
        // once (the helper takes it by reference).
        if (a->op == "/=")
            return "ijr::idiv_assign(" + expr_str(*a->target, false) + ", " + expr_str(*a->value, false) + ")";
        if (a->op == "%=")
            return "ijr::imod_assign(" + expr_str(*a->target, false) + ", " + expr_str(*a->value, false) + ")";
        return "(" + expr_str(*a->target, false) + " " +
               (a->op.empty() ? std::string("=") : a->op) + " " +
               expr_str(*a->value, false) + ")";
    }
    if (auto* m = dynamic_cast<MemberExpr*>(&e)) {
        std::string obj = expr_str(*m->obj, false);
        if (m->through_pointer) return "ijr::arrow(" + obj + ")->" + m->member;
        return "(" + obj + ")." + m->member;   // the object may be *p, a[i], f()
    }
    if (auto* aw = dynamic_cast<AwaitExpr*>(&e)) {
        FlagGuard no_auto(no_auto_await_, true);   // the call is the awaited operand
        std::string inner = expr_str(*aw->value, false);
        // In a coroutine, await_or makes both a real handle (suspend) and a
        // plain value (already done) work; outside one, await_wait pumps.
        if (async_func_) return "co_await (ijr::await_or(" + inner + "))";
        return "ijr::await_wait(" + inner + ")";
    }
    if (auto* d = dynamic_cast<DerefExpr*>(&e)) return "*(" + expr_str(*d->operand, false) + ")";
    if (auto* ix = dynamic_cast<IndexExpr*>(&e)) {
        // Ordinary indexing a[i]; several args are explicit template
        // arguments (only meaningful in a call - see the CallExpr case).
        if (ix->args.size() == 1)
            return "(" + expr_str(*ix->obj, false) + ")[" + expr_str(*ix->args[0], false) + "]";
        std::string s = expr_str(*ix->obj, false) + "<";
        for (size_t i = 0; i < ix->args.size(); ++i) {
            if (i) s += ", ";
            s += template_arg_str(*ix->args[i]);
        }
        return s + ">";
    }
    if (auto* c = dynamic_cast<CallExpr*>(&e)) {
        auto emit_call = [&]() -> std::string {
            // array[T]() / local[T]() -> std::vector<T>() in expression position
            if (auto* ix = dynamic_cast<IndexExpr*>(c->callee.get()))
                if (auto* id = dynamic_cast<IdentExpr*>(ix->obj.get()))
                    if ((id->name == "array" || id->name == "local") && ix->args.size() == 1) {
                        std::string r = "std::vector<" + template_arg_str(*ix->args[0]) + ">(";
                        for (size_t i = 0; i < c->args.size(); ++i) {
                            if (i) r += ", ";
                            r += expr_str(*c->args[i], false);
                        }
                        return r + ")";
                    }
            // x.bits()  ->  ijr::bits(x)
            if (auto* m = dynamic_cast<MemberExpr*>(c->callee.get()))
                if (m->member == "bits" && c->args.empty())
                    return "ijr::bits(" + expr_str(*m->obj, false) + ")";
            // str(x)  ->  ijr::to_str(x)
            if (auto* id = dynamic_cast<IdentExpr*>(c->callee.get()))
                if (id->name == "str" && c->args.size() == 1)
                    return "ijr::to_str(" + expr_str(*c->args[0], false) + ")";
            // exp(x)  ->  std::exp(x)
            if (auto* id = dynamic_cast<IdentExpr*>(c->callee.get()))
                if (id->name == "exp" && c->args.size() == 1)
                    return "std::exp(" + expr_str(*c->args[0], false) + ")";
            // input()/input(prompt), inputl(prompt), input_int(...), input_float(...)
            if (auto* id = dynamic_cast<IdentExpr*>(c->callee.get())) {
                if (id->name == "input" || id->name == "inputl" ||
                    id->name == "input_int" || id->name == "input_float") {
                    std::string fn = (id->name == "input" || id->name == "inputl") ? "input_str" : id->name;
                    std::string arg = c->args.empty() ? "\"\"" : expr_str(*c->args[0], false);
                    return "ijr::" + fn + "(" + arg + ")";
                }
            }
            // Template call with explicit args: f[int](x) -> f<int>(x),
            // std::map[int, str]() -> std::map<int, std::string>(),
            // vget[2]() -> vget<2>() (value generics).
            if (auto* ix = dynamic_cast<IndexExpr*>(c->callee.get()))
                if (auto* id = dynamic_cast<IdentExpr*>(ix->obj.get())) {
                    bool template_class = false;
                    if (prog_)
                        for (auto& cl : prog_->classes)
                            if (cl->name == id->name && !cl->template_params.empty()) { template_class = true; break; }
                    if (template_funcs_.count(id->name) || template_class ||
                        id->name.find("::") != std::string::npos || ix->args.size() > 1) {
                        std::string targs;
                        for (size_t i = 0; i < ix->args.size(); ++i) {
                            if (i) targs += ", ";
                            targs += template_arg_str(*ix->args[i]);
                        }
                        return id->name + "<" + targs + ">(" + exprs_csv(c->args) + ")";
                    }
                }
            std::string callee = expr_str(*c->callee, false);
            // Variadic call: pack the tail args into a std::vector<T>.
            std::string cname;
            if (auto* id = dynamic_cast<IdentExpr*>(c->callee.get())) cname = id->name;
            else if (auto* m = dynamic_cast<MemberExpr*>(c->callee.get())) cname = m->member;
            auto vit = cname.empty() ? variadic_params_.end() : variadic_params_.find(cname);
            if (vit != variadic_params_.end() && c->args.size() >= vit->second.first) {
                size_t fixed = vit->second.first;
                std::string packed;
                for (size_t i = 0; i < fixed; ++i) {
                    if (i) packed += ", ";
                    packed += expr_str(*c->args[i], false);
                }
                if (!packed.empty()) packed += ", ";
                packed += "std::vector<" + type_to_str(vit->second.second->type) + ">{";
                for (size_t i = fixed; i < c->args.size(); ++i) {
                    if (i > fixed) packed += ", ";
                    packed += expr_str(*c->args[i], false);
                }
                packed += "}";
                return callee + "(" + packed + ")";
            }
            return callee + "(" + exprs_csv(c->args) + ")";
        };
        std::string call = emit_call();
        // Async propagation (best effort): inside a coroutine an unawaited call
        // to an async function is awaited here. await_or keeps a plain value
        // (an overload that is not a coroutine) working, and the contexts where
        // an inserted co_await would be ill-formed are excluded.
        if (async_func_ && !no_auto_await_ && !as_stmt) {
            // Free functions only: a method name can collide with an unrelated
            // call (e.g. a void container method named like an async func).
            if (auto* id = dynamic_cast<IdentExpr*>(c->callee.get()))
                if (async_calls_.count(id->name))
                    call = "co_await (ijr::await_or(" + call + "))";
        }
        return call;
    }
    if (auto* tn = dynamic_cast<TypeNameExpr*>(&e))
        return "std::string(\"" + tn->type.to_str() + "\")";
    if (auto* fn = dynamic_cast<FieldNamesExpr*>(&e)) {
        std::string r = "std::vector<std::string>{";
        bool first = true;
        if (prog_)
            for (auto& c : prog_->classes)
                if (c->name == fn->type.names[0]) {
                    for (auto& fld : c->fields) {
                        if (!first) r += ", ";
                        r += "\"" + fld->name + "\"";
                        first = false;
                    }
                    break;
                }
        return r + "}";
    }
    if (auto* in = dynamic_cast<InsnExpr*>(&e)) {
        std::string a = in->arg ? expr_str(*in->arg, false) : std::string();
        if (in->name == "popcnt") return "__builtin_popcountll(" + a + ")";
        if (in->name == "clz") return "__builtin_clzll(" + a + ")";
        if (in->name == "ctz") return "__builtin_ctzll(" + a + ")";
        if (in->name == "bswap") return "__builtin_bswap64(" + a + ")";
        if (in->name == "pause") return "__ijr_pause()";
        if (in->name == "nop") return "__ijr_nop()";
        if (in->name == "rdtsc") return "__ijr_rdtsc()";
        throw std::runtime_error("unknown $insn intrinsic '" + in->name + "'");
    }
    if (auto* sc = dynamic_cast<SyscallExpr*>(&e)) {
        std::string a = "__ijr_syscall(";
        for (size_t i = 0; i < sc->args.size(); ++i) {
            if (i) a += ", ";
            a += expr_str(*sc->args[i], false);
        }
        return a + ")";
    }
    if (auto* al = dynamic_cast<AllocExpr*>(&e)) return "new " + type_to_str(al->type) + "()";
    if (auto* n = dynamic_cast<NewExpr*>(&e)) return "new " + type_to_str(n->type) + "(" + exprs_csv(n->args) + ")";
    if (auto* lam = dynamic_cast<LambdaExpr*>(&e)) {
        // Generate a C++ generic lambda: [&](auto p1, auto p2) { ... }
        std::string params;
        for (size_t i = 0; i < lam->params.size(); ++i) {
            if (i) params += ", ";
            params += "auto " + lam->params[i];
        }
        int saved_indent = indent;
        indent++;
        FlagGuard lam_guard(async_func_, false);
        std::string body = stmts_str(lam->body);
        indent = saved_indent;
        return "[&](" + params + ") {\n" + body + "}";
    }
    if (auto* tp = dynamic_cast<TupleExpr*>(&e)) {
        std::string s = "std::make_tuple(";
        for (size_t i = 0; i < tp->items.size(); ++i) { if (i) s += ", "; s += expr_str(*tp->items[i], false); }
        return s + ")";
    }
    if (auto* ar = dynamic_cast<ArrayLit*>(&e)) {
        std::string s;
        if (ar->types.empty()) {
            // All string literals: an Ijr array of str (std::string), not
            // const char* - C++ CTAD would pick the pointer type.
            bool allStr = !ar->items.empty();
            for (auto& it : ar->items) if (!dynamic_cast<StrLit*>(it.get())) allStr = false;
            s = allStr ? "std::vector<std::string>{" : "std::vector{";   // element type deduced by the C++ compiler
        } else {
            s = "std::vector<";
            for (size_t i = 0; i < ar->types.size(); ++i) { if (i) s += ","; s += type_to_str(ar->types[i]); }
            s += ">{";
        }
        for (size_t i = 0; i < ar->items.size(); ++i) { if (i) s += ","; s += expr_str(*ar->items[i], false); }
        s += "}";
        return s;
    }
    if (auto* ce = dynamic_cast<CallErrExpr*>(&e))
        return "throw " + type_to_str(ce->type) + "(" + exprs_csv(ce->args) + ")";
    if (auto* el = dynamic_cast<ElseExpr*>(&e)) {
        // The guarded value runs inside a lambda (the else must be an
        // expression) and the arm inside its catch.
        if (async_func_ && !no_auto_await_) {
            // In a coroutine the lambda is a coroutine too, so the guarded
            // region may co_await; the arm is still in a catch (no co_await).
            FlagGuard allow_auto(no_auto_await_, false);
            std::string vdecl;
            {
                // The type must be computed without an inserted co_await (a
                // co_await in decltype is ill-formed): same expression, no
                // auto-await, then map the awaited type.
                FlagGuard no_auto_decl(no_auto_await_, true);
                vdecl = expr_str(*el->value, false);
            }
            std::string v = expr_str(*el->value, false);
            std::string ao = "ijr::await_or(" + v + ")";
            std::string ty = "ijr::AwaitResultT<decltype(ijr::await_or(" + vdecl + "))>";
            std::string arm;
            {
                FlagGuard no_auto_arm(no_auto_await_, true);
                // A lone expression arm IS the fallback value (`else -1`); a
                // trailing expression at the end of a longer arm is too, as
                // in the interpreter's block value.
                bool lone_expr = el->els.stmts.size() == 1 &&
                                 dynamic_cast<ExprStmt*>(el->els.stmts[0].get());
                for (size_t si = 0; si < el->els.stmts.size(); ++si) {
                    auto& st = el->els.stmts[si];
                    bool last = si + 1 == el->els.stmts.size();
                    if (auto* c = dynamic_cast<CallErrStmt*>(st.get()))
                        arm += "throw " + type_to_str(c->type) + "(" + exprs_csv(c->args) + "); ";
                    else if (auto* rs = dynamic_cast<ReturnStmt*>(st.get()))
                        arm += "co_return " + (rs->value ? expr_str(*rs->value, false) : ty + "{}") + "; ";
                    else if (auto* esx = dynamic_cast<ExprStmt*>(st.get())) {
                        std::string ax = expr_str(*esx->expr, false);
                        if (lone_expr || last)   // the arm value (or {} when the arm is void)
                            arm += "co_return ijr::arm_value<" + ty + ">([&]() { return " + ax + "; }); ";
                        else arm += ax + "; ";
                    }
                }
            }
            return "co_await ([&]() -> ijr::Task<" + ty + "> { try { co_return co_await (" + ao + "); } catch (const std::exception& __e) { ijr::set_error(__e.what()); " + arm + "co_return " + ty + "{}; } }())";
        }
        // Not a coroutine: await_value drives a Task inside the try, so its
        // exception reaches this arm. co_await is ill-formed in the lambda /
        // catch below: no auto-await.
        FlagGuard no_auto(no_auto_await_, true);
        std::string v = expr_str(*el->value, false);
        std::string av = "ijr::await_value(" + v + ")";
        std::string arm;
        // A lone expression arm IS the fallback value (`else -1`), not a
        // statement to run before the default return.
        bool lone_expr = el->els.stmts.size() == 1 &&
                         dynamic_cast<ExprStmt*>(el->els.stmts[0].get());
        for (size_t si = 0; si < el->els.stmts.size(); ++si) {
            auto& st = el->els.stmts[si];
            bool last = si + 1 == el->els.stmts.size();
            if (auto* c = dynamic_cast<CallErrStmt*>(st.get()))
                arm += "throw " + type_to_str(c->type) + "(" + exprs_csv(c->args) + "); ";
            else if (auto* rs = dynamic_cast<ReturnStmt*>(st.get()))
                arm += "return " + (rs->value ? expr_str(*rs->value, false) : "") + "; ";
            else if (auto* esx = dynamic_cast<ExprStmt*>(st.get())) {
                std::string ax = expr_str(*esx->expr, false);
                if (lone_expr || last)   // the arm value (or {} when the arm is void)
                    arm += "return ijr::arm_value<decltype(" + av + ")>([&]() { return " + ax + "; }); ";
                else arm += ax + "; ";
            }
        }
        return "([&]() -> decltype(" + av + ") { try { return " + av + "; } catch (const std::exception& __e) { ijr::set_error(__e.what()); " + arm + "return (decltype(" + av + ")){}; } }())";
    }
    return "/* expr */";
}

// Dynamic value type: Dyn wraps a std::variant so a variable's type can change
// at runtime while arithmetic/comparison/printing stay type-dispatched.
void CodeGen::emit_dyn_runtime() {
    out << R"CPP(
// ---- Ijr++ dynamic value: Dyn (variant over int/double/string/bool) ----
namespace ijr {
struct Dyn {
    std::variant<int,double,std::string,bool> v;
    Dyn() : v(0) {}
    Dyn(const char* s) : v(std::string(s)) {}
    Dyn(const std::string& s) : v(s) {}
    template<class T, class = std::enable_if_t<std::is_arithmetic_v<T>>>
    Dyn(T x) : v(0) {
        if constexpr (std::is_same_v<T,bool>) v = x;
        else if constexpr (std::is_floating_point_v<T>) v = (double)x;
        else v = (int)x;
    }
    bool is_str() const { return v.index() == 2; }
    double num() const {
        switch (v.index()) {
            case 0: return std::get<int>(v);
            case 1: return std::get<double>(v);
            case 3: return std::get<bool>(v) ? 1 : 0;
            default: return 0;
        }
    }
    std::string str() const {
        switch (v.index()) {
            case 0: return std::to_string(std::get<int>(v));
            case 1: return std::to_string(std::get<double>(v));
            case 2: return std::get<std::string>(v);
            default: return std::get<bool>(v) ? "true" : "false";
        }
    }
    explicit operator bool() const { return is_str() ? !std::get<std::string>(v).empty() : num() != 0; }
    explicit operator int() const { return (int)num(); }
    explicit operator double() const { return num(); }
};
inline Dyn operator+(Dyn a, Dyn b){ if(a.is_str()||b.is_str()) return Dyn(a.str()+b.str()); return Dyn(a.num()+b.num()); }
inline Dyn operator-(Dyn a, Dyn b){ return Dyn(a.num()-b.num()); }
inline Dyn operator*(Dyn a, Dyn b){ return Dyn(a.num()*b.num()); }
inline Dyn operator/(Dyn a, Dyn b){ return Dyn(a.num()/b.num()); }
inline Dyn operator%(Dyn a, Dyn b){ return Dyn((long long)a.num()%(long long)b.num()); }
inline bool operator==(Dyn a, Dyn b){ if(a.is_str()||b.is_str()) return a.str()==b.str(); return a.num()==b.num(); }
inline bool operator!=(Dyn a, Dyn b){ return !(a==b); }
inline bool operator<(Dyn a, Dyn b){ if(a.is_str()||b.is_str()) return a.str()<b.str(); return a.num()<b.num(); }
inline bool operator>(Dyn a, Dyn b){ return b<a; }
inline bool operator<=(Dyn a, Dyn b){ return !(b<a); }
inline bool operator>=(Dyn a, Dyn b){ return !(a<b); }
inline std::ostream& operator<<(std::ostream& o, const Dyn& d){ o << d.str(); return o; }
inline std::string to_str(const Dyn& d){ return d.str(); }
inline int bits(const Dyn& d){ if (d.is_str()) return (int)std::get<std::string>(d.v).size()*8; return bitlen((unsigned long long)d.num()); }
}
)CPP";
}

// Dynamic value type: Any wraps std::any, so it can hold literally anything
// (including user classes and arrays), at the cost of runtime type erasure.
void CodeGen::emit_any_runtime() {
    out << R"CPP(
// ---- Ijr++ dynamic value: Any (std::any: holds anything) ----
namespace ijr {
struct Any {
    std::any v;
    Any() {}
    template<class T> Any(T x) : v(x) {}
    template<class T> bool is() const { return v.type() == typeid(T); }
    std::string str() const {
        if (!v.has_value()) return "nil";
        if (v.type() == typeid(int)) return std::to_string(std::any_cast<int>(v));
        if (v.type() == typeid(long)) return std::to_string(std::any_cast<long>(v));
        if (v.type() == typeid(long long)) return std::to_string(std::any_cast<long long>(v));
        if (v.type() == typeid(double)) return std::to_string(std::any_cast<double>(v));
        if (v.type() == typeid(float)) return std::to_string(std::any_cast<float>(v));
        if (v.type() == typeid(bool)) return std::any_cast<bool>(v) ? "true" : "false";
        if (v.type() == typeid(std::string)) return std::any_cast<std::string>(v);
        if (v.type() == typeid(const char*)) return std::string(std::any_cast<const char*>(v));
        return std::string("<any:") + v.type().name() + ">";
    }
    double num() const {
        if (v.type() == typeid(int)) return std::any_cast<int>(v);
        if (v.type() == typeid(long)) return std::any_cast<long>(v);
        if (v.type() == typeid(long long)) return std::any_cast<long long>(v);
        if (v.type() == typeid(double)) return std::any_cast<double>(v);
        if (v.type() == typeid(float)) return std::any_cast<float>(v);
        if (v.type() == typeid(bool)) return std::any_cast<bool>(v) ? 1 : 0;
        return 0;
    }
    explicit operator bool() const { return num() != 0; }
    explicit operator int() const { return (int)num(); }
    explicit operator double() const { return num(); }
};
inline Any operator+(Any a, Any b){ if(a.is<std::string>()||b.is<std::string>()) return Any(a.str()+b.str()); return Any(a.num()+b.num()); }
inline Any operator-(Any a, Any b){ return Any(a.num()-b.num()); }
inline Any operator*(Any a, Any b){ return Any(a.num()*b.num()); }
inline Any operator/(Any a, Any b){ return Any(a.num()/b.num()); }
inline Any operator%(Any a, Any b){ return Any((long long)a.num()%(long long)b.num()); }
inline bool operator==(Any a, Any b){ return a.num()==b.num(); }
inline bool operator!=(Any a, Any b){ return !(a==b); }
inline bool operator<(Any a, Any b){ return a.num()<b.num(); }
inline bool operator>(Any a, Any b){ return b<a; }
inline bool operator<=(Any a, Any b){ return !(b<a); }
inline bool operator>=(Any a, Any b){ return !(a<b); }
inline std::ostream& operator<<(std::ostream& o, const Any& a){ o << a.str(); return o; }
inline std::string to_str(const Any& a){ return a.str(); }
inline int bits(const Any& a){ return bitlen((unsigned long long)a.num()); }
}
)CPP";
}

// SIMD lane vector: portable ijr::SIMD<T> (broadcast, elementwise arithmetic,
// lane access). --simd-sdk selects the lane width and pulls in the matching
// native intrinsic header so user `include <...>` code can mix in intrinsics.
void CodeGen::emit_simd_runtime() {
    out << "// ---- Ijr++ SIMD runtime";
    if (!simd_sdk.empty()) out << " (target: " << simd_sdk << ")";
    out << " ----\n";
    if (simd_sdk == "intel" || simd_sdk == "amd") {
        out << "#if defined(__x86_64__) || defined(__i386__) || defined(_M_X64)\n#include <immintrin.h>\n#endif\n";
    } else if (simd_sdk == "arm") {
        out << "#if defined(__aarch64__) || defined(__arm__)\n#include <arm_neon.h>\n#endif\n";
    } else if (simd_sdk == "riscv") {
        out << "#if defined(__riscv)\n#include <riscv_vector.h>\n#endif\n";
    }
    int lanes = (simd_sdk == "intel" || simd_sdk == "amd") ? 8 : 4;
    out << "#include <type_traits>\n";
    out << "#ifndef IJR_SIMD_LANES\n#define IJR_SIMD_LANES " << lanes << "\n#endif\n";
    out << R"CPP(namespace ijr {
template<typename T> struct SIMD {
    static constexpr int N = IJR_SIMD_LANES;
    std::array<T, N> data{};
    SIMD() = default;
    template<typename U, typename = std::enable_if_t<std::is_constructible_v<T, const U&> &&
                                                    !std::is_same_v<std::decay_t<U>, SIMD>>>
    SIMD(const U& v) { data.fill(T(v)); }
    SIMD& operator=(const T& v) { data.fill(v); return *this; }
    T& operator[](int i) { return data[((i % N) + N) % N]; }
    const T& operator[](int i) const { return data[((i % N) + N) % N]; }
    T first() const { return data[0]; }
    T sum() const { T s{}; for (int i = 0; i < N; ++i) s = s + data[i]; return s; }
    explicit operator T() const { return data[0]; }
    SIMD& operator+=(const SIMD& o) { for (int i = 0; i < N; ++i) data[i] = data[i] + o.data[i]; return *this; }
    SIMD& operator-=(const SIMD& o) { for (int i = 0; i < N; ++i) data[i] = data[i] - o.data[i]; return *this; }
    SIMD& operator*=(const SIMD& o) { for (int i = 0; i < N; ++i) data[i] = data[i] * o.data[i]; return *this; }
    SIMD& operator/=(const SIMD& o) { for (int i = 0; i < N; ++i) data[i] = data[i] / o.data[i]; return *this; }
    SIMD& operator+=(const T& v) { for (int i = 0; i < N; ++i) data[i] = data[i] + v; return *this; }
    SIMD& operator-=(const T& v) { for (int i = 0; i < N; ++i) data[i] = data[i] - v; return *this; }
    SIMD& operator*=(const T& v) { for (int i = 0; i < N; ++i) data[i] = data[i] * v; return *this; }
    SIMD& operator/=(const T& v) { for (int i = 0; i < N; ++i) data[i] = data[i] / v; return *this; }
    bool operator==(const SIMD& o) const { return data == o.data; }
    bool operator!=(const SIMD& o) const { return data != o.data; }
};
template<typename T> SIMD(T) -> SIMD<T>;
SIMD(const char*) -> SIMD<std::string>;
template<typename T> SIMD<T> operator+(SIMD<T> a, const SIMD<T>& b) { a += b; return a; }
template<typename T> SIMD<T> operator-(SIMD<T> a, const SIMD<T>& b) { a -= b; return a; }
template<typename T> SIMD<T> operator*(SIMD<T> a, const SIMD<T>& b) { a *= b; return a; }
template<typename T> SIMD<T> operator/(SIMD<T> a, const SIMD<T>& b) { a /= b; return a; }
template<typename T> SIMD<T> operator+(SIMD<T> a, const T& b) { a += b; return a; }
template<typename T> SIMD<T> operator-(SIMD<T> a, const T& b) { a -= b; return a; }
template<typename T> SIMD<T> operator*(SIMD<T> a, const T& b) { a *= b; return a; }
template<typename T> SIMD<T> operator/(SIMD<T> a, const T& b) { a /= b; return a; }
template<typename T> std::ostream& operator<<(std::ostream& o, const SIMD<T>& s) {
    o << '[';
    for (int i = 0; i < SIMD<T>::N; ++i) { if (i) o << ", "; o << s.data[i]; }
    return o << ']';
}
template<typename T> std::string to_str(const SIMD<T>& s) {
    std::string r = "[";
    for (int i = 0; i < SIMD<T>::N; ++i) { if (i) r += ", "; r += to_str(s.data[i]); }
    return r + "]";
}
}
)CPP";
}

void CodeGen::emit_signal_runtime() {
    out << "namespace ijr {\n";
    out << "template<class... Args>\n";
    out << "struct Signal {\n";
    out << "    std::vector<std::function<void(Args...)>> slots;\n";
    out << "    int connect(std::function<void(Args...)> f){ slots.push_back(std::move(f)); return (int)slots.size()-1; }\n";
    out << "    void emit(Args... a) const { for (auto& s : slots) s(a...); }\n";
    out << "    void operator+=(std::function<void(Args...)> f){ connect(std::move(f)); }\n";
    out << "    void operator()(Args... a) const { emit(a...); }\n";
    out << "};\n}\n";
}
// Awaitable runtime: a one-shot handle that completes later. A host (Godot,
// an event loop, a thread pool) either implements AwaitSource::poll() or calls
// Awaitable<T>::complete() from its own callback. `await` in generated code is
// a blocking wait that pumps the sources - true C++ coroutines would need the
// user code transformed into a state machine (documented as remaining work).
void CodeGen::emit_await_runtime() {
    out << R"CPP(
// ---- Ijr++ awaitable runtime: a handle that completes later ----
#include <memory>
#include <coroutine>
#include <optional>
namespace ijr {
// Host integration point: implement poll() (called while someone awaits) to
// advance the host's event loop, or keep the Awaitable and call complete()
// from a callback/signal. poll() returns true once the source is finished.
struct AwaitSource {
    virtual ~AwaitSource() = default;
    virtual bool poll() = 0;
};
// Shared one-shot completion state (manual reset).
struct AwaitState {
    bool ready = false;
    std::vector<std::function<void()>> callbacks;
    virtual ~AwaitState() = default;
    void finish() {
        if (ready) return;
        ready = true;
        auto cbs = std::move(callbacks);
        callbacks.clear();
        for (auto& cb : cbs) cb();
    }
};
template<class T>
struct Awaitable {
    struct Typed : AwaitState { T value{}; };
    std::shared_ptr<Typed> st = std::make_shared<Typed>();
    bool ready() const { return st->ready; }
    T get() const { return st->value; }
    void complete(T v) { if (st->ready) return; st->value = std::move(v); st->finish(); }
    void on_complete(std::function<void()> cb) {
        if (st->ready) { cb(); return; }
        st->callbacks.push_back(std::move(cb));
    }
};
// Drives the sources while somebody awaits.
struct AwaitScheduler {
    std::vector<std::shared_ptr<AwaitSource>> sources;
    static AwaitScheduler& instance() { static AwaitScheduler s; return s; }
    void add(std::shared_ptr<AwaitSource> src) { sources.push_back(std::move(src)); }
    void tick() {
        for (size_t i = 0; i < sources.size();) {
            if (sources[i]->poll()) sources.erase(sources.begin() + (long)i);
            else ++i;
        }
    }
};
template<class T>
inline T await_wait(Awaitable<T> aw) {
    long long guard = 0;
    while (!aw.ready()) {
        if (++guard > 10000000) throw std::runtime_error("await: awaitable never completed");
        AwaitScheduler::instance().tick();
    }
    return aw.get();
}
}
namespace ijr_detail {
// A source that completes after N scheduler turns (the test/event stand-in).
template<class T>
struct AfterSource : ijr::AwaitSource {
    int left = 0;
    T value{};
    std::weak_ptr<typename ijr::Awaitable<T>::Typed> target;
    bool poll() override {
        if (left > 0) --left;
        if (left > 0) return false;
        if (auto t = target.lock()) { t->value = std::move(value); t->finish(); }
        return true;
    }
};
// A callback-driven source: after N turns it runs the closure to produce the
// value (the host-event-loop shape Godot would use).
template<class T>
struct FnSource : ijr::AwaitSource {
    int left = 0;
    std::function<T()> fn;
    std::weak_ptr<typename ijr::Awaitable<T>::Typed> target;
    bool poll() override {
        if (left > 0) --left;
        if (left > 0) return false;
        if (auto t = target.lock()) { t->value = fn(); t->finish(); }
        return true;
    }
};
// End of an async function that fell off its last line: it must still be a
// coroutine (co_return), and reaching here is an error, like a missing return.
template<class T>
T no_return() { throw std::runtime_error("async function reached its end without returning"); }
}
namespace ijr {
template<class T>
inline Awaitable<T> after(int ticks, T v) {
    Awaitable<T> aw;
    if (ticks <= 0) { aw.complete(std::move(v)); return aw; }
    auto src = std::make_shared<ijr_detail::AfterSource<T>>();
    src->left = ticks;
    src->value = std::move(v);
    src->target = aw.st;
    AwaitScheduler::instance().add(src);
    return aw;
}
template<class F>
inline auto after_fn(int ticks, F f) -> Awaitable<decltype(f())> {
    using T = decltype(f());
    Awaitable<T> aw;
    if (ticks <= 0) { aw.complete(f()); return aw; }
    auto src = std::make_shared<ijr_detail::FnSource<T>>();
    src->left = ticks;
    src->fn = std::function<T()>(std::move(f));
    src->target = aw.st;
    AwaitScheduler::instance().add(src);
    return aw;
}

// ---- Task: the coroutine type an async function returns ----
// Awaiting a Task suspends the caller without blocking; the task resumes the
// caller when it finishes. A Task used as a plain value converts with get(),
// which drives the scheduler (the blocking fallback).
template<class T>
struct Task {
    struct promise_type {
        std::optional<T> value;
        std::exception_ptr error;
        std::coroutine_handle<> continuation{};
        Task get_return_object() {
            return Task{std::coroutine_handle<promise_type>::from_promise(*this)};
        }
        std::suspend_never initial_suspend() noexcept { return {}; }
        struct Final {
            bool await_ready() noexcept { return false; }
            std::coroutine_handle<> await_suspend(std::coroutine_handle<promise_type> h) noexcept {
                auto cont = h.promise().continuation;
                return cont ? cont : std::noop_coroutine();
            }
            void await_resume() noexcept {}
        };
        Final final_suspend() noexcept { return {}; }
        void return_value(T v) { value = std::move(v); }
        void unhandled_exception() { error = std::current_exception(); }
    };
    std::coroutine_handle<promise_type> h{};
    Task(std::coroutine_handle<promise_type> hh) : h(hh) {}
    Task(Task&& o) noexcept : h(o.h) { o.h = {}; }
    Task& operator=(Task&& o) noexcept {
        if (this != &o) { drive(); if (h) h.destroy(); h = o.h; o.h = {}; }
        return *this;
    }
    Task(const Task&) = delete;
    Task& operator=(const Task&) = delete;
    // A dropped task must not leave a suspended frame behind: its completion
    // callback still holds the handle. Run it to completion first (the
    // blocking fallback), and if it cannot finish, leak the frame rather than
    // free memory a pending callback may resume.
    ~Task() {
        if (!h) return;
        if (!h.done()) {
            try { get(); } catch (...) {
                if (!h.done()) { h = {}; return; }
            }
        }
        h.destroy();
    }
    bool done() const { return !h || h.done(); }
    void drive() {
        if (h && !h.done()) {
            try { get(); } catch (...) {}
        }
    }
    T get() {
        long long guard = 0;
        while (!done()) {
            if (++guard > 10000000) throw std::runtime_error("await: task never completed");
            AwaitScheduler::instance().tick();
        }
        if (!h) throw std::runtime_error("await: empty task");
        if (h.promise().error) std::rethrow_exception(h.promise().error);
        if (!h.promise().value) throw std::runtime_error("await: task finished without a value");
        return std::move(*h.promise().value);
    }
    // Blocking fallback outside await. const so a Task can be streamed or
    // passed to a const reference: the conversion does not change the handle,
    // only the coroutine state it points at.
    operator T() const { return const_cast<Task*>(this)->get(); }
};

// co_await on an Awaitable.
template<class T>
struct AwaitableAwaiter {
    Awaitable<T> aw;
    bool await_ready() const { return aw.ready(); }
    void await_suspend(std::coroutine_handle<> h) { aw.on_complete([h] { h.resume(); }); }
    T await_resume() { return aw.get(); }
};
template<class T>
AwaitableAwaiter<T> operator co_await(Awaitable<T> aw) { return AwaitableAwaiter<T>{std::move(aw)}; }

// co_await on a Task: the caller resumes when the task completes.
template<class T>
struct TaskAwaiter {
    Task<T> t;
    bool await_ready() { return t.done(); }
    void await_suspend(std::coroutine_handle<> h) { t.h.promise().continuation = h; }
    T await_resume() {
        if (!t.h) throw std::runtime_error("await: empty task");
        if (t.h.promise().error) std::rethrow_exception(t.h.promise().error);
        if (!t.h.promise().value) throw std::runtime_error("await: task finished without a value");
        return std::move(*t.h.promise().value);
    }
};
template<class T>
TaskAwaiter<T> operator co_await(Task<T>&& t) { return TaskAwaiter<T>{std::move(t)}; }
// Awaiting a stored task moves it into the awaiter (a task is single-shot).
template<class T>
TaskAwaiter<T> operator co_await(Task<T>& t) { return TaskAwaiter<T>{std::move(t)}; }

template<class T>
inline T await_wait(Task<T>&& t) { return t.get(); }
// A stored task awaited later: get() drives it and leaves it in the caller.
template<class T>
inline T await_wait(Task<T>& t) { return t.get(); }

// The else-guarded value of an async call: driving the task inside the
// guarded region keeps its exception catchable by the else arm.
template<class T>
inline T await_value(Task<T>&& t) { return t.get(); }
template<class T>
inline T await_value(Task<T>& t) { return t.get(); }

// ---- co_await on anything ----
// Awaiting a value that is not a handle yields it unchanged: a call to an
// async function that stayed on the blocking path already produced its value.
template<class T>
inline T await_wait(T v) { return v; }

// A plain value (e.g. the result of a call that stayed on the blocking path)
// is already done: this awaiter never suspends.
template<class T>
struct Ready {
    T value;
    bool await_ready() const noexcept { return true; }
    void await_suspend(std::coroutine_handle<>) const noexcept {}
    T await_resume() { return std::move(value); }
};
template<class T>
inline Ready<T> await_or(T v) { return Ready<T>{std::move(v)}; }
template<class T>
inline Awaitable<T> await_or(Awaitable<T> aw) { return aw; }
template<class T>
inline Task<T> await_or(Task<T>&& t) { return std::move(t); }
template<class T>
inline Task<T> await_or(Task<T>& t) { return std::move(t); }

// The value co_await(await_or(x)) produces. Spelled as a trait because a
// co_await inside decltype (an unevaluated operand) is ill-formed.
template<class X> struct AwaitResult {
    using type = X;
};
template<class T> struct AwaitResult<Awaitable<T>> {
    using type = T;
};
template<class T> struct AwaitResult<Task<T>> {
    using type = T;
};
template<class T> struct AwaitResult<Ready<T>> {
    using type = T;
};
template<class X> using AwaitResultT = typename AwaitResult<std::decay_t<X>>::type;
}
)CPP";
}

void CodeGen::emit_big_runtime() {
    out << R"CPP(
// ---- Ijr++ arbitrary-width integer: IjrBig ----
namespace ijr {
struct IjrBig {
    std::vector<uint32_t> d;   // base 1e9, little-endian
    bool neg = false;
    static const uint32_t BASE = 1000000000u;
    IjrBig() {}
    IjrBig(long long x) {
        if (x < 0) { neg = true; x = -x; }
        while (x) { d.push_back((uint32_t)(x % BASE)); x /= BASE; }
    }
    template<class T, class = std::enable_if_t<std::is_integral_v<T> && !std::is_same_v<T, long long>>>
    IjrBig(T x) : IjrBig((long long)x) {}
    bool is_zero() const { return d.empty(); }
    void trim() { while (!d.empty() && d.back() == 0) d.pop_back(); if (d.empty()) neg = false; }
    static int cmp_mag(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b) {
        if (a.size() != b.size()) return a.size() < b.size() ? -1 : 1;
        for (size_t i = a.size(); i-- > 0;) if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
        return 0;
    }
    static std::vector<uint32_t> add_mag(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b) {
        std::vector<uint32_t> r; uint64_t carry = 0;
        size_t n = a.size() > b.size() ? a.size() : b.size();
        for (size_t i = 0; i < n || carry; ++i) {
            uint64_t s = carry;
            if (i < a.size()) s += a[i];
            if (i < b.size()) s += b[i];
            r.push_back((uint32_t)(s % BASE)); carry = s / BASE;
        }
        return r;
    }
    static std::vector<uint32_t> sub_mag(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b) {
        std::vector<uint32_t> r; int64_t borrow = 0;
        for (size_t i = 0; i < a.size(); ++i) {
            int64_t s = (int64_t)a[i] - borrow - (i < b.size() ? (int64_t)b[i] : 0);
            if (s < 0) { s += BASE; borrow = 1; } else borrow = 0;
            r.push_back((uint32_t)s);
        }
        while (!r.empty() && r.back() == 0) r.pop_back();
        return r;
    }
    static std::vector<uint32_t> mul_mag(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b) {
        if (a.empty() || b.empty()) return {};
        std::vector<uint64_t> t(a.size() + b.size(), 0);
        for (size_t i = 0; i < a.size(); ++i) {
            uint64_t carry = 0;
            for (size_t j = 0; j < b.size(); ++j) {
                uint64_t cur = t[i+j] + (uint64_t)a[i] * b[j] + carry;
                t[i+j] = cur % BASE; carry = cur / BASE;
            }
            size_t k = i + b.size();
            while (carry) { uint64_t cur = t[k] + carry; t[k] = cur % BASE; carry = cur / BASE; ++k; }
        }
        std::vector<uint32_t> r; for (auto v : t) r.push_back((uint32_t)v);
        while (!r.empty() && r.back() == 0) r.pop_back();
        return r;
    }
    std::string str() const {
        if (d.empty()) return "0";
        std::string s = std::to_string(d.back());
        for (size_t i = d.size() - 1; i-- > 0;) { char buf[10]; std::snprintf(buf, sizeof buf, "%09u", d[i]); s += buf; }
        if (neg) s = "-" + s;
        return s;
    }
    // current width in bits (magnitude) - changes as the value grows/shrinks.
    int bits() const {
        if (d.empty()) return 0;
        std::vector<uint32_t> t = d; int n = 0;
        while (!t.empty()) {
            uint64_t rem = 0;
            for (size_t i = t.size(); i-- > 0;) { uint64_t cur = rem * BASE + t[i]; t[i] = (uint32_t)(cur / 2); rem = cur % 2; }
            while (!t.empty() && t.back() == 0) t.pop_back();
            ++n;
        }
        return n;
    }
    static void divmod_mag(std::vector<uint32_t> a, std::vector<uint32_t> b,
                           std::vector<uint32_t>& q, std::vector<uint32_t>& r) {
        q.assign(a.size(), 0);
        r.clear();
        if (b.empty()) return;   // division by zero -> q = 0, r = 0
        for (size_t i = a.size(); i-- > 0;) {
            r.insert(r.begin(), a[i]);
            while (!r.empty() && r.back() == 0) r.pop_back();
            uint32_t lo = 0, hi = BASE - 1;
            while (lo < hi) {
                uint32_t mid = lo + (hi - lo + 1) / 2;
                if (cmp_mag(mul_mag(b, {mid}), r) <= 0) lo = mid; else hi = mid - 1;
            }
            q[i] = lo;
            if (lo) r = sub_mag(r, mul_mag(b, {lo}));
        }
        while (!q.empty() && q.back() == 0) q.pop_back();
        while (!r.empty() && r.back() == 0) r.pop_back();
    }
};
inline int cmp(const IjrBig& a, const IjrBig& b) {
    if (a.neg != b.neg) { if (a.is_zero() && b.is_zero()) return 0; return a.neg ? -1 : 1; }
    int m = IjrBig::cmp_mag(a.d, b.d);
    return a.neg ? -m : m;
}
inline IjrBig operator+(const IjrBig& a, const IjrBig& b) {
    IjrBig r;
    if (a.neg == b.neg) { r.d = IjrBig::add_mag(a.d, b.d); r.neg = a.neg; }
    else {
        int m = IjrBig::cmp_mag(a.d, b.d);
        if (m >= 0) { r.d = IjrBig::sub_mag(a.d, b.d); r.neg = a.neg; }
        else        { r.d = IjrBig::sub_mag(b.d, a.d); r.neg = b.neg; }
    }
    r.trim(); return r;
}
inline IjrBig operator-(const IjrBig& a) { IjrBig r = a; r.neg = !r.neg; r.trim(); return r; }
inline IjrBig operator-(const IjrBig& a, const IjrBig& b) { return a + (-b); }
inline IjrBig operator*(const IjrBig& a, const IjrBig& b) {
    IjrBig r; r.d = IjrBig::mul_mag(a.d, b.d); r.neg = (a.neg != b.neg); r.trim(); return r;
}
inline bool operator==(const IjrBig& a, const IjrBig& b) { return cmp(a, b) == 0; }
inline bool operator!=(const IjrBig& a, const IjrBig& b) { return cmp(a, b) != 0; }
inline bool operator<(const IjrBig& a, const IjrBig& b)  { return cmp(a, b) < 0; }
inline bool operator>(const IjrBig& a, const IjrBig& b)  { return cmp(a, b) > 0; }
inline bool operator<=(const IjrBig& a, const IjrBig& b) { return cmp(a, b) <= 0; }
inline bool operator>=(const IjrBig& a, const IjrBig& b) { return cmp(a, b) >= 0; }
inline std::ostream& operator<<(std::ostream& o, const IjrBig& a) { o << a.str(); return o; }
inline IjrBig operator/(const IjrBig& a, int b) {
    IjrBig q; q.d.resize(a.d.size()); uint64_t bb = (uint64_t)(b < 0 ? -b : b); uint64_t rem = 0;
    for (size_t i = a.d.size(); i-- > 0;) { uint64_t cur = rem * IjrBig::BASE + a.d[i]; q.d[i] = (uint32_t)(cur / bb); rem = cur % bb; }
    q.neg = (a.neg != (b < 0)); q.trim(); return q;
}
inline IjrBig operator%(const IjrBig& a, int b) {
    uint64_t bb = (uint64_t)(b < 0 ? -b : b); uint64_t rem = 0;
    for (size_t i = a.d.size(); i-- > 0;) { uint64_t cur = rem * IjrBig::BASE + a.d[i]; rem = cur % bb; }
    IjrBig r((long long)rem); if (a.neg) r.neg = true; r.trim(); return r;
}
inline IjrBig operator/(const IjrBig& a, const IjrBig& b) {
    IjrBig q, r; IjrBig::divmod_mag(a.d, b.d, q.d, r.d);
    q.neg = (a.neg != b.neg); q.trim(); return q;
}
inline IjrBig operator%(const IjrBig& a, const IjrBig& b) {
    IjrBig q, r; IjrBig::divmod_mag(a.d, b.d, q.d, r.d);
    r.neg = a.neg; r.trim(); return r;
}
inline std::string to_str(const IjrBig& a) { return a.str(); }
inline int bits(const IjrBig& a) { return a.bits(); }
}
)CPP";
}
// ---------------- QML bridge ----------------
// $QML functions are exposed to QML as methods of the `ijr` context property.
// Only QML-friendly types are supported (str/int/bool/float/array[str]).

static std::string qml_param_type(const TypeNode& t) {
    if (t.names.empty()) return "";
    const std::string& n = t.names[0];
    if (n == "str") return "const QString&";
    if (n == "int") return "int";
    if (n == "bool") return "bool";
    if (n == "float") return "double";
    if (n == "array" && !t.generics.empty() && !t.generics[0]->names.empty() &&
        t.generics[0]->names[0] == "str") return "const QStringList&";
    return "";
}

static std::string qml_arg(const TypeNode& t, const std::string& name) {
    const std::string& n = t.names[0];
    if (n == "str") return name + ".toStdString()";
    if (n == "float") return "(float)" + name;
    if (n == "array") return "ijr_qml_detail::to_vec(" + name + ")";
    return name;
}

static std::string qml_ret_type(const TypeNode& t) {
    if (t.names.empty()) return "void";
    const std::string& n = t.names[0];
    if (n == "void" || n == "nothing") return "void";
    if (n == "str") return "QString";
    if (n == "int") return "int";
    if (n == "bool") return "bool";
    if (n == "float") return "double";
    if (n == "array" && !t.generics.empty() && !t.generics[0]->names.empty() &&
        t.generics[0]->names[0] == "str") return "QStringList";
    return "";
}

static std::string qml_ret_expr(const TypeNode& t, const std::string& expr) {
    const std::string& n = t.names[0];
    if (n == "str") return "QString::fromStdString(" + expr + ")";
    if (n == "float") return "(double)(" + expr + ")";
    if (n == "array") return "ijr_qml_detail::to_list(" + expr + ")";
    return expr;
}

void CodeGen::emit_qml_bridge(Program& prog) {
    out << "\n// ---- QML bridge: $QML functions are callable as ijr.<name>() ----\n";
    out << "#include <QObject>\n#include <QString>\n#include <QStringList>\n\n";
    out << R"CPP(namespace ijr_qml_detail {
inline std::vector<std::string> to_vec(const QStringList& l) {
    std::vector<std::string> v;
    for (const auto& s : l) v.push_back(s.toStdString());
    return v;
}
inline QStringList to_list(const std::vector<std::string>& v) {
    QStringList l;
    for (const auto& s : v) l << QString::fromStdString(s);
    return l;
}
}

class IjrQmlBridge : public QObject {
    Q_OBJECT
public:
    explicit IjrQmlBridge(QObject* parent = nullptr) : QObject(parent) {}
)CPP";

    for (auto& f : prog.free_funcs) {
        bool is_qml = false;
        for (auto& d : f->decorators) if (d == "qml") is_qml = true;
        if (!is_qml || f->name == "main") continue;

        // Flatten grouped params (T@(a,b)) into individual (type, name) pairs.
        std::vector<std::pair<const TypeNode*, std::string>> ps;
        bool skip = false;
        for (auto& p : f->params) {
            if (p.is_variadic || p.is_ref || p.is_const || p.kind == ParamKind::Self) { skip = true; break; }
            if (p.kind == ParamKind::Grouped) {
                for (auto& g : p.group) ps.push_back({&p.type, g});
            } else {
                ps.push_back({&p.type, p.name});
            }
        }
        std::string rt = qml_ret_type(f->ret);
        if (skip || rt.empty()) {
            out << "    // $QML " << f->name << " skipped (unsupported signature)\n";
            continue;
        }
        std::string params, args;
        bool bad = false;
        for (size_t i = 0; i < ps.size(); ++i) {
            std::string pt = qml_param_type(*ps[i].first);
            if (pt.empty()) { bad = true; break; }
            std::string pn = ps[i].second.empty() ? ("a" + std::to_string(i)) : ps[i].second;
            if (i) { params += ", "; args += ", "; }
            params += pt + " " + pn;
            args += qml_arg(*ps[i].first, pn);
        }
        if (bad) {
            out << "    // $QML " << f->name << " skipped (unsupported parameter type)\n";
            continue;
        }
        std::string call = "::" + f->name + "(" + args + ")";
        out << "    Q_INVOKABLE " << rt << " " << f->name << "(" << params << ") {\n";
        if (rt == "void") out << "        " << call << ";\n";
        else out << "        return " << qml_ret_expr(f->ret, call) << ";\n";
        out << "    }\n";
    }

    out << "};\n\nQObject* ijr_qml_bridge() { return new IjrQmlBridge(); }\n\n";
    out << "#include \"generated.moc\"\n";
}

} // namespace Ijr

namespace Ijr {

// ============================================================
//  GPU lowering for $kernel functions
namespace {

bool sameIdent(const Expr* e, const std::string& name) {
    auto* id = dynamic_cast<const IdentExpr*>(e);
    return id && id->name == name;
}

bool isFloatArray(const TypeNode& t) {
    if (t.names.empty() || t.names[0] != "array" || t.generics.empty()) return false;
    return t.generics[0]->names.size() == 1 && t.generics[0]->names[0] == "float";
}

bool isDoubleArray(const TypeNode& t) {
    if (t.names.empty() || t.names[0] != "array" || t.generics.empty()) return false;
    return t.generics[0]->names.size() == 1 && t.generics[0]->names[0] == "double";
}

bool isFloat(const TypeNode& t) {
    return t.names.size() == 1 && t.names[0] == "float";
}

bool isDouble(const TypeNode& t) {
    return t.names.size() == 1 && t.names[0] == "double";
}

bool isInt(const TypeNode& t) {
    return t.names.size() == 1 && t.names[0] == "int";
}

bool inList(const std::string& s, const std::vector<std::string>& v) {
    for (auto& x : v) if (x == s) return true;
    return false;
}

std::string pname(const ParamNode& p) {
    return (!p.name.empty() || p.group.empty()) ? p.name : p.group[0];
}

const BinaryExpr* asBin(const Expr* e, BinOp op) {
    auto* b = dynamic_cast<const BinaryExpr*>(e);
    return (b && b->op == op) ? b : nullptr;
}

const IndexExpr* asIndex(const Expr* e, const std::string& arr) {
    auto* ix = dynamic_cast<const IndexExpr*>(e);
    if (!ix) return nullptr;
    auto* o = dynamic_cast<const IdentExpr*>(ix->obj.get());
    return (o && o->name == arr) ? ix : nullptr;
}

// The first bracket argument of an index/template expression (a[i] -> i).
const Expr* index_of(const IndexExpr* ix) {
    return (ix && !ix->args.empty()) ? ix->args[0].get() : nullptr;
}

// x * y  (both plain identifiers)
bool isMulIdents(const Expr* e, const std::string& x, const std::string& y) {
    auto* b = asBin(e, BinOp::Mul);
    return b && sameIdent(b->l.get(), x) && sameIdent(b->r.get(), y);
}

// ============================================================
//  Elementwise kernels: c[i] = f(a[i], b[i], s)
// ============================================================

enum class GpuOp { Copy, Add, Sub, Mul, Div, MulScalar, Relu, Exp, Sqrt, Log, Neg, Abs, Max, Min, Tanh, Sigmoid, LaneFloat, AddLane, MulLane, Popc, Clz, Ctz, Floor, Ceil, Round, Sin, Cos, Pow };

struct GpuPlan {
    GpuOp op = GpuOp::Copy;
    bool usesB = false;
    bool usesScalar = false;
};

bool matchKernel(FuncDecl& f, GpuPlan& plan) {
    std::vector<std::string> arrays, floats;
    std::string idx;
    for (auto& p : f.params) {
        if (isFloatArray(p.type)) arrays.push_back(pname(p));
        else if (isFloat(p.type)) floats.push_back(pname(p));
        else if (isInt(p.type)) idx = pname(p);
    }
    if (arrays.empty() || idx.empty() || f.body.size() != 1) return false;

    auto* es = dynamic_cast<ExprStmt*>(f.body[0].get());
    if (!es || !es->expr) return false;
    auto* as = dynamic_cast<AssignExpr*>(es->expr.get());
    if (!as) return false;
    auto* dst = dynamic_cast<IndexExpr*>(as->target.get());
    if (!dst || !sameIdent(index_of(dst), idx)) return false;
    auto* dsrc = dynamic_cast<IdentExpr*>(dst->obj.get());
    if (!dsrc || !inList(dsrc->name, arrays)) return false;

    auto arrIndex = [&](const Expr* e, std::string& nm) -> bool {
        auto* ix = dynamic_cast<const IndexExpr*>(e);
        if (!ix || !sameIdent(index_of(ix), idx)) return false;
        auto* o = dynamic_cast<const IdentExpr*>(ix->obj.get());
        if (!o || !inList(o->name, arrays)) return false;
        nm = o->name;
        return true;
    };
    auto isZero = [](const Expr* e) -> bool {
        if (auto* fl = dynamic_cast<const FloatLit*>(e)) return fl->value == 0.0;
        if (auto* il = dynamic_cast<const IntLit*>(e)) return il->value == 0;
        return false;
    };
    std::string x, y;
    auto isLaneFloat = [&](const Expr* e) -> bool {
        auto* cl = dynamic_cast<const CallExpr*>(e);
        if (!cl || cl->args.size() != 1 || !sameIdent(cl->callee.get(), "float")) return false;
        auto* mod = asBin(cl->args[0].get(), BinOp::Mod);
        if (!mod || !sameIdent(mod->l.get(), idx)) return false;
        auto* n = dynamic_cast<const IntLit*>(mod->r.get());
        return n && n->value == 64;
    };

    if (auto* bin = dynamic_cast<BinaryExpr*>(as->value.get())) {
        if (bin->op == BinOp::Add) {
            if (arrIndex(bin->l.get(), x) && isLaneFloat(bin->r.get())) { plan.op = GpuOp::AddLane; return true; }
            if (isLaneFloat(bin->l.get()) && arrIndex(bin->r.get(), x)) { plan.op = GpuOp::AddLane; return true; }
            if (!arrIndex(bin->l.get(), x) || !arrIndex(bin->r.get(), y)) return false;
            plan.op = GpuOp::Add;
            plan.usesB = true;
            return true;
        }
        if (bin->op == BinOp::Mul) {
            if (arrIndex(bin->l.get(), x) && arrIndex(bin->r.get(), y)) { plan.op = GpuOp::Mul; plan.usesB = true; return true; }
            if (arrIndex(bin->l.get(), x) && isLaneFloat(bin->r.get())) { plan.op = GpuOp::MulLane; return true; }
            if (isLaneFloat(bin->l.get()) && arrIndex(bin->r.get(), x)) { plan.op = GpuOp::MulLane; return true; }
            auto* sl = dynamic_cast<IdentExpr*>(bin->l.get());
            auto* sr = dynamic_cast<IdentExpr*>(bin->r.get());
            if (arrIndex(bin->l.get(), x) && sr && inList(sr->name, floats)) {
                plan.op = GpuOp::MulScalar;
                plan.usesScalar = true;
                return true;
            }
            if (arrIndex(bin->r.get(), x) && sl && inList(sl->name, floats)) {
                plan.op = GpuOp::MulScalar;
                plan.usesScalar = true;
                return true;
            }
            return false;
        }
        if (bin->op == BinOp::Sub) {
            if (!arrIndex(bin->l.get(), x) || !arrIndex(bin->r.get(), y)) return false;
            plan.op = GpuOp::Sub;
            plan.usesB = true;
            return true;
        }
        if (bin->op == BinOp::Div) {
            if (!arrIndex(bin->l.get(), x) || !arrIndex(bin->r.get(), y)) return false;
            plan.op = GpuOp::Div;
            plan.usesB = true;
            return true;
        }
        return false;
    }
    if (auto* u = dynamic_cast<UnaryExpr*>(as->value.get())) {
        if (u->op == UnOp::Neg && arrIndex(u->operand.get(), x)) { plan.op = GpuOp::Neg; return true; }
        return false;
    }
    if (auto* ter = dynamic_cast<TernaryExpr*>(as->value.get())) {
        auto* cond = dynamic_cast<BinaryExpr*>(ter->cond.get());
        if (!cond || cond->op != BinOp::Gt) return false;
        if (!arrIndex(cond->l.get(), x) || !isZero(cond->r.get())) return false;
        std::string t;
        if (!arrIndex(ter->then_e.get(), t) || t != x || !isZero(ter->else_e.get())) return false;
        plan.op = GpuOp::Relu;
        return true;
    }
    if (auto* cl = dynamic_cast<CallExpr*>(as->value.get())) {
        // exp(a[i]) - e^x of each element
        if (cl->args.size() == 1 && sameIdent(cl->callee.get(), "exp")) {
            if (!arrIndex(cl->args[0].get(), x)) return false;
            plan.op = GpuOp::Exp;
            return true;
        }
        // sqrt(a[i]) - the square root of each element
        if (cl->args.size() == 1 && sameIdent(cl->callee.get(), "sqrt")) {
            if (!arrIndex(cl->args[0].get(), x)) return false;
            plan.op = GpuOp::Sqrt;
            return true;
        }
        // log(a[i]) - the natural logarithm of each element
        if (cl->args.size() == 1 && sameIdent(cl->callee.get(), "log")) {
            if (!arrIndex(cl->args[0].get(), x)) return false;
            plan.op = GpuOp::Log;
            return true;
        }
        // abs(a[i]) - the absolute value of each element
        if (cl->args.size() == 1 && sameIdent(cl->callee.get(), "abs")) {
            if (!arrIndex(cl->args[0].get(), x)) return false;
            plan.op = GpuOp::Abs;
            return true;
        }
        // tanh(a[i]) / sigmoid(a[i]) - lowered through the hardware exp
        if (cl->args.size() == 1 && sameIdent(cl->callee.get(), "tanh")) {
            if (!arrIndex(cl->args[0].get(), x)) return false;
            plan.op = GpuOp::Tanh;
            return true;
        }
        if (cl->args.size() == 1 && sameIdent(cl->callee.get(), "sigmoid")) {
            if (!arrIndex(cl->args[0].get(), x)) return false;
            plan.op = GpuOp::Sigmoid;
            return true;
        }
        // floor/ceil/round/sin/cos(a[i]) - native f32 instructions
        if (cl->args.size() == 1 && sameIdent(cl->callee.get(), "floor")) {
            if (!arrIndex(cl->args[0].get(), x)) return false;
            plan.op = GpuOp::Floor;
            return true;
        }
        if (cl->args.size() == 1 && sameIdent(cl->callee.get(), "ceil")) {
            if (!arrIndex(cl->args[0].get(), x)) return false;
            plan.op = GpuOp::Ceil;
            return true;
        }
        if (cl->args.size() == 1 && sameIdent(cl->callee.get(), "round")) {
            if (!arrIndex(cl->args[0].get(), x)) return false;
            plan.op = GpuOp::Round;
            return true;
        }
        if (cl->args.size() == 1 && sameIdent(cl->callee.get(), "sin")) {
            if (!arrIndex(cl->args[0].get(), x)) return false;
            plan.op = GpuOp::Sin;
            return true;
        }
        if (cl->args.size() == 1 && sameIdent(cl->callee.get(), "cos")) {
            if (!arrIndex(cl->args[0].get(), x)) return false;
            plan.op = GpuOp::Cos;
            return true;
        }
        // pow(a[i], b[i]) - exp2(log2(a) * b): there is no v_pow_f32
        if (cl->args.size() == 2 && sameIdent(cl->callee.get(), "pow")) {
            if (!arrIndex(cl->args[0].get(), x) || !arrIndex(cl->args[1].get(), y)) return false;
            plan.op = GpuOp::Pow;
            plan.usesB = true;
            return true;
        }
        // max(a[i], b[i]) / min(a[i], b[i]) - the larger/smaller of two arrays
        if (cl->args.size() == 2 && sameIdent(cl->callee.get(), "max")) {
            if (!arrIndex(cl->args[0].get(), x) || !arrIndex(cl->args[1].get(), y)) return false;
            plan.op = GpuOp::Max;
            plan.usesB = true;
            return true;
        }
        if (cl->args.size() == 2 && sameIdent(cl->callee.get(), "min")) {
            if (!arrIndex(cl->args[0].get(), x) || !arrIndex(cl->args[1].get(), y)) return false;
            plan.op = GpuOp::Min;
            plan.usesB = true;
            return true;
        }
        // float($lane) - the lane id as a float
        if (cl->args.size() == 1 && sameIdent(cl->callee.get(), "float")) {
            auto* mod = asBin(cl->args[0].get(), BinOp::Mod);
            if (mod && sameIdent(mod->l.get(), idx)) {
                if (auto* n = dynamic_cast<const IntLit*>(mod->r.get()))
                    if (n->value == 64) { plan.op = GpuOp::LaneFloat; return true; }
            }
            // float($insn(popcnt|clz|ctz, int(a[i]))) - bit ops per element
            if (auto* in = dynamic_cast<InsnExpr*>(cl->args[0].get())) {
                auto* cast = dynamic_cast<CallExpr*>(in->arg.get());
                if (!cast || cast->args.size() != 1 || !sameIdent(cast->callee.get(), "int")) return false;
                if (!arrIndex(cast->args[0].get(), x)) return false;
                if (in->name == "popcnt") plan.op = GpuOp::Popc;
                else if (in->name == "clz") plan.op = GpuOp::Clz;
                else if (in->name == "ctz") plan.op = GpuOp::Ctz;
                else return false;
                return true;
            }
        }
        return false;
    }
    if (arrIndex(as->value.get(), x)) {
        plan.op = GpuOp::Copy;
        return true;
    }
    return false;
}

// ============================================================
//  f64 elementwise kernels: c[i] = a[i] op b[i] over array[double].
//  A double is two dwords: the shader shifts the lane offset by 3
//  (lane*8) and moves the value as a VGPR pair. Supported ops: add, sub,
//  mul, div (a * rcp(b) - gfx90c has no v_div_f64), sqrt, relu, neg and
//  scale by a double scalar.
// ============================================================

bool matchKernel64(FuncDecl& f, GpuPlan& plan) {
    std::vector<std::string> arrays, scalars;
    std::string idx;
    for (auto& p : f.params) {
        if (isDoubleArray(p.type)) arrays.push_back(pname(p));
        else if (isDouble(p.type)) scalars.push_back(pname(p));
        else if (isInt(p.type)) idx = pname(p);
    }
    if (arrays.empty() || idx.empty() || f.body.size() != 1) return false;

    auto* es = dynamic_cast<ExprStmt*>(f.body[0].get());
    if (!es || !es->expr) return false;
    auto* as = dynamic_cast<AssignExpr*>(es->expr.get());
    if (!as) return false;
    auto* dst = dynamic_cast<IndexExpr*>(as->target.get());
    if (!dst || !sameIdent(index_of(dst), idx)) return false;
    auto* dsrc = dynamic_cast<IdentExpr*>(dst->obj.get());
    if (!dsrc || !inList(dsrc->name, arrays)) return false;

    auto arrIndex = [&](const Expr* e, std::string& nm) -> bool {
        auto* ix = dynamic_cast<const IndexExpr*>(e);
        if (!ix || !sameIdent(index_of(ix), idx)) return false;
        auto* o = dynamic_cast<const IdentExpr*>(ix->obj.get());
        if (!o || !inList(o->name, arrays)) return false;
        nm = o->name;
        return true;
    };
    auto isZero = [](const Expr* e) -> bool {
        if (auto* fl = dynamic_cast<const FloatLit*>(e)) return fl->value == 0.0;
        if (auto* il = dynamic_cast<const IntLit*>(e)) return il->value == 0;
        return false;
    };
    std::string x, y;
    if (auto* bin = dynamic_cast<BinaryExpr*>(as->value.get())) {
        if (bin->op == BinOp::Add) {
            if (!arrIndex(bin->l.get(), x) || !arrIndex(bin->r.get(), y)) return false;
            plan.op = GpuOp::Add;
            plan.usesB = true;
            return true;
        }
        if (bin->op == BinOp::Sub) {
            if (!arrIndex(bin->l.get(), x) || !arrIndex(bin->r.get(), y)) return false;
            plan.op = GpuOp::Sub;
            plan.usesB = true;
            return true;
        }
        if (bin->op == BinOp::Mul) {
            if (arrIndex(bin->l.get(), x) && arrIndex(bin->r.get(), y)) {
                plan.op = GpuOp::Mul;
                plan.usesB = true;
                return true;
            }
            auto* sl = dynamic_cast<IdentExpr*>(bin->l.get());
            auto* sr = dynamic_cast<IdentExpr*>(bin->r.get());
            if (arrIndex(bin->l.get(), x) && sr && inList(sr->name, scalars)) {
                plan.op = GpuOp::MulScalar;
                plan.usesScalar = true;
                return true;
            }
            if (arrIndex(bin->r.get(), x) && sl && inList(sl->name, scalars)) {
                plan.op = GpuOp::MulScalar;
                plan.usesScalar = true;
                return true;
            }
            return false;
        }
        if (bin->op == BinOp::Div) {
            if (!arrIndex(bin->l.get(), x) || !arrIndex(bin->r.get(), y)) return false;
            plan.op = GpuOp::Div;
            plan.usesB = true;
            return true;
        }
        return false;
    }
    if (auto* u = dynamic_cast<UnaryExpr*>(as->value.get())) {
        if (u->op == UnOp::Neg && arrIndex(u->operand.get(), x)) { plan.op = GpuOp::Neg; return true; }
        return false;
    }
    if (auto* cl = dynamic_cast<CallExpr*>(as->value.get())) {
        // sqrt64(a[i]) - the double square root (CPU helper, v_sqrt_f64)
        if (cl->args.size() == 1 && sameIdent(cl->callee.get(), "sqrt64")) {
            if (!arrIndex(cl->args[0].get(), x)) return false;
            plan.op = GpuOp::Sqrt;
            return true;
        }
        // exp64(a[i]) / log64(a[i]) - the software f64 exp and log
        if (cl->args.size() == 1 && sameIdent(cl->callee.get(), "exp64")) {
            if (!arrIndex(cl->args[0].get(), x)) return false;
            plan.op = GpuOp::Exp;
            return true;
        }
        if (cl->args.size() == 1 && sameIdent(cl->callee.get(), "log64")) {
            if (!arrIndex(cl->args[0].get(), x)) return false;
            plan.op = GpuOp::Log;
            return true;
        }
        // abs64(a[i]) - clears the sign bit (no v_abs_f64)
        if (cl->args.size() == 1 && sameIdent(cl->callee.get(), "abs64")) {
            if (!arrIndex(cl->args[0].get(), x)) return false;
            plan.op = GpuOp::Abs;
            return true;
        }
        // floor64/ceil64/round64(a[i]) - v_floor_f64 / v_ceil_f64 / v_rndne_f64
        if (cl->args.size() == 1 && sameIdent(cl->callee.get(), "floor64")) {
            if (!arrIndex(cl->args[0].get(), x)) return false;
            plan.op = GpuOp::Floor;
            return true;
        }
        if (cl->args.size() == 1 && sameIdent(cl->callee.get(), "ceil64")) {
            if (!arrIndex(cl->args[0].get(), x)) return false;
            plan.op = GpuOp::Ceil;
            return true;
        }
        if (cl->args.size() == 1 && sameIdent(cl->callee.get(), "round64")) {
            if (!arrIndex(cl->args[0].get(), x)) return false;
            plan.op = GpuOp::Round;
            return true;
        }
        // tanh64/sigmoid64(a[i]) - built on the software exp64
        if (cl->args.size() == 1 && sameIdent(cl->callee.get(), "tanh64")) {
            if (!arrIndex(cl->args[0].get(), x)) return false;
            plan.op = GpuOp::Tanh;
            return true;
        }
        if (cl->args.size() == 1 && sameIdent(cl->callee.get(), "sigmoid64")) {
            if (!arrIndex(cl->args[0].get(), x)) return false;
            plan.op = GpuOp::Sigmoid;
            return true;
        }
        // max64(a[i], b[i]) / min64(a[i], b[i]) - v_max_f64 / v_min_f64
        if (cl->args.size() == 2 && sameIdent(cl->callee.get(), "max64")) {
            if (!arrIndex(cl->args[0].get(), x) || !arrIndex(cl->args[1].get(), y)) return false;
            plan.op = GpuOp::Max;
            plan.usesB = true;
            return true;
        }
        if (cl->args.size() == 2 && sameIdent(cl->callee.get(), "min64")) {
            if (!arrIndex(cl->args[0].get(), x) || !arrIndex(cl->args[1].get(), y)) return false;
            plan.op = GpuOp::Min;
            plan.usesB = true;
            return true;
        }
        return false;
    }
    if (auto* ter = dynamic_cast<TernaryExpr*>(as->value.get())) {
        auto* cond = dynamic_cast<BinaryExpr*>(ter->cond.get());
        if (!cond || cond->op != BinOp::Gt) return false;
        if (!arrIndex(cond->l.get(), x) || !isZero(cond->r.get())) return false;
        std::string t;
        if (!arrIndex(ter->then_e.get(), t) || t != x || !isZero(ter->else_e.get())) return false;
        plan.op = GpuOp::Relu;
        return true;
    }
    return false;
}

// ============================================================
//  Matmul: one dispatch for the whole matrix, one lane per column.
//    $kernel func matmul(array[float](a), array[float](b),
//                        ref array[float](c), int(inner), int(cols),
//                        int(rows), int(i)) -> nothing:
//        for (int r = 0; r < rows; r++):
//            float acc = 0.0
//            for (int k = 0; k < inner; k++):
//                acc = acc + a[r * inner + k] * b[k * cols + i]
//            c[r * cols + i] = acc
// ============================================================

struct MatmulPlan {};

bool matchMatmul(FuncDecl& f) {
    if (f.params.size() != 7) return false;
    std::vector<std::string> ar, in;
    for (auto& p : f.params) {
        if (isFloatArray(p.type)) ar.push_back(pname(p));
        else if (isInt(p.type)) in.push_back(pname(p));
        else return false;
    }
    if (ar.size() != 3 || in.size() != 4) return false;
    const std::string& A = ar[0], B = ar[1], C = ar[2];
    const std::string& inner = in[0], cols = in[1], rows = in[2], i = in[3];
    if (f.body.size() != 1) return false;

    auto* rf = dynamic_cast<ForStmt*>(f.body[0].get());
    if (!rf || !rf->init || rf->init->name != "r" || rf->inc_op != IncOp::Inc) return false;
    if (!rf->init->init || !dynamic_cast<const IntLit*>(rf->init->init.get())) return false;
    auto* rcond = asBin(rf->cond.get(), BinOp::Lt);
    if (!rcond || !sameIdent(rcond->l.get(), "r") || !sameIdent(rcond->r.get(), rows)) return false;
    if (rf->body.size() != 3) return false;

    auto* acc = dynamic_cast<VarDecl*>(rf->body[0].get());
    if (!acc || acc->name != "acc" || !acc->init) return false;
    auto* zero = dynamic_cast<const FloatLit*>(acc->init.get());
    if (!zero || zero->value != 0.0) return false;

    auto* fs = dynamic_cast<ForStmt*>(rf->body[1].get());
    if (!fs || !fs->init || fs->init->name != "k" || fs->inc_op != IncOp::Inc) return false;
    if (!fs->init->init || !dynamic_cast<const IntLit*>(fs->init->init.get())) return false;
    auto* cond = asBin(fs->cond.get(), BinOp::Lt);
    if (!cond || !sameIdent(cond->l.get(), "k") || !sameIdent(cond->r.get(), inner)) return false;
    if (fs->body.size() != 1) return false;
    auto* es = dynamic_cast<ExprStmt*>(fs->body[0].get());
    if (!es || !es->expr) return false;
    auto* as = dynamic_cast<AssignExpr*>(es->expr.get());
    if (!as || !sameIdent(as->target.get(), "acc")) return false;
    auto* add = asBin(as->value.get(), BinOp::Add);
    if (!add || !sameIdent(add->l.get(), "acc")) return false;
    auto* mul = asBin(add->r.get(), BinOp::Mul);
    if (!mul) return false;
    auto* ia = asIndex(mul->l.get(), A);
    if (!ia) return false;
    auto* iaIdx = asBin(index_of(ia), BinOp::Add);
    if (!iaIdx || !isMulIdents(iaIdx->l.get(), "r", inner) || !sameIdent(iaIdx->r.get(), "k")) return false;
    auto* ib = asIndex(mul->r.get(), B);
    if (!ib) return false;
    auto* ibIdx = asBin(index_of(ib), BinOp::Add);
    if (!ibIdx || !isMulIdents(ibIdx->l.get(), "k", cols) || !sameIdent(ibIdx->r.get(), i)) return false;

    auto* es3 = dynamic_cast<ExprStmt*>(rf->body[2].get());
    if (!es3 || !es3->expr) return false;
    auto* as3 = dynamic_cast<AssignExpr*>(es3->expr.get());
    if (!as3 || !sameIdent(as3->value.get(), "acc")) return false;
    auto* ic = asIndex(as3->target.get(), C);
    if (!ic) return false;
    auto* icIdx = asBin(index_of(ic), BinOp::Add);
    if (!icIdx || !isMulIdents(icIdx->l.get(), "r", cols) || !sameIdent(icIdx->r.get(), i)) return false;
    return true;
}

// The f64 twin of matchMatmul: array[double] operands and a double accumulator.
bool matchMatmul64(FuncDecl& f) {
    if (f.params.size() != 7) return false;
    std::vector<std::string> ar, in;
    for (auto& p : f.params) {
        if (isDoubleArray(p.type)) ar.push_back(pname(p));
        else if (isInt(p.type)) in.push_back(pname(p));
        else return false;
    }
    if (ar.size() != 3 || in.size() != 4) return false;
    const std::string& A = ar[0], B = ar[1], C = ar[2];
    const std::string& inner = in[0], cols = in[1], rows = in[2], i = in[3];
    if (f.body.size() != 1) return false;

    auto* rf = dynamic_cast<ForStmt*>(f.body[0].get());
    if (!rf || !rf->init || rf->init->name != "r" || rf->inc_op != IncOp::Inc) return false;
    if (!rf->init->init || !dynamic_cast<const IntLit*>(rf->init->init.get())) return false;
    auto* rcond = asBin(rf->cond.get(), BinOp::Lt);
    if (!rcond || !sameIdent(rcond->l.get(), "r") || !sameIdent(rcond->r.get(), rows)) return false;
    if (rf->body.size() != 3) return false;

    auto* acc = dynamic_cast<VarDecl*>(rf->body[0].get());
    if (!acc || acc->name != "acc" || !acc->init) return false;
    auto* zero = dynamic_cast<const FloatLit*>(acc->init.get());
    if (!zero || zero->value != 0.0) return false;

    auto* fs = dynamic_cast<ForStmt*>(rf->body[1].get());
    if (!fs || !fs->init || fs->init->name != "k" || fs->inc_op != IncOp::Inc) return false;
    if (!fs->init->init || !dynamic_cast<const IntLit*>(fs->init->init.get())) return false;
    auto* cond = asBin(fs->cond.get(), BinOp::Lt);
    if (!cond || !sameIdent(cond->l.get(), "k") || !sameIdent(cond->r.get(), inner)) return false;
    if (fs->body.size() != 1) return false;
    auto* es = dynamic_cast<ExprStmt*>(fs->body[0].get());
    if (!es || !es->expr) return false;
    auto* as = dynamic_cast<AssignExpr*>(es->expr.get());
    if (!as || !sameIdent(as->target.get(), "acc")) return false;
    auto* add = asBin(as->value.get(), BinOp::Add);
    if (!add || !sameIdent(add->l.get(), "acc")) return false;
    auto* mul = asBin(add->r.get(), BinOp::Mul);
    if (!mul) return false;
    auto* ia = asIndex(mul->l.get(), A);
    if (!ia) return false;
    auto* iaIdx = asBin(index_of(ia), BinOp::Add);
    if (!iaIdx || !isMulIdents(iaIdx->l.get(), "r", inner) || !sameIdent(iaIdx->r.get(), "k")) return false;
    auto* ib = asIndex(mul->r.get(), B);
    if (!ib) return false;
    auto* ibIdx = asBin(index_of(ib), BinOp::Add);
    if (!ibIdx || !isMulIdents(ibIdx->l.get(), "k", cols) || !sameIdent(ibIdx->r.get(), i)) return false;

    auto* es3 = dynamic_cast<ExprStmt*>(rf->body[2].get());
    if (!es3 || !es3->expr) return false;
    auto* as3 = dynamic_cast<AssignExpr*>(es3->expr.get());
    if (!as3 || !sameIdent(as3->value.get(), "acc")) return false;
    auto* ic = asIndex(as3->target.get(), C);
    if (!ic) return false;
    auto* icIdx = asBin(index_of(ic), BinOp::Add);
    if (!icIdx || !isMulIdents(icIdx->l.get(), "r", cols) || !sameIdent(icIdx->r.get(), i)) return false;
    return true;
}

// ============================================================
//  Workgroup kernel: LDS + barrier.
//    $kernel func reverse(array[float](a), ref array[float](c), int(i)):
//        local[float] tile
//        tile.resize(64)
//        tile[$lane] = a[i]
//        barrier()
//        c[i] = tile[63 - $lane]
// ============================================================

struct WgPlan { int tileDwords = 0; };

bool matchWorkgroup(FuncDecl& f, WgPlan& plan) {
    if (f.params.size() != 3) return false;
    std::string A, C, I;
    for (auto& p : f.params) {
        if (isFloatArray(p.type)) { if (A.empty()) A = pname(p); else C = pname(p); }
        else if (isInt(p.type)) I = pname(p);
        else return false;
    }
    if (A.empty() || C.empty() || I.empty() || f.body.size() != 5) return false;

    auto* vd = dynamic_cast<VarDecl*>(f.body[0].get());
    if (!vd || vd->type.names.size() != 1 || vd->type.names[0] != "local") return false;
    const std::string T = vd->name;

    auto* es1 = dynamic_cast<ExprStmt*>(f.body[1].get());
    auto* cl1 = es1 ? dynamic_cast<CallExpr*>(es1->expr.get()) : nullptr;
    auto* mem = cl1 ? dynamic_cast<MemberExpr*>(cl1->callee.get()) : nullptr;
    if (!mem || mem->member != "resize" || !sameIdent(mem->obj.get(), T) || cl1->args.size() != 1) return false;
    auto* sz = dynamic_cast<IntLit*>(cl1->args[0].get());
    if (!sz || sz->value <= 0) return false;
    plan.tileDwords = (int)sz->value;

    // tile[i % 64] = a[i]
    auto* es2 = dynamic_cast<ExprStmt*>(f.body[2].get());
    auto* as2 = es2 ? dynamic_cast<AssignExpr*>(es2->expr.get()) : nullptr;
    if (!as2) return false;
    auto* t2 = dynamic_cast<IndexExpr*>(as2->target.get());
    if (!t2 || !sameIdent(t2->obj.get(), T)) return false;
    auto* m2 = asBin(index_of(t2), BinOp::Mod);
    if (!m2 || !sameIdent(m2->l.get(), I)) return false;
    auto* n2 = dynamic_cast<IntLit*>(m2->r.get());
    if (!n2 || n2->value != 64) return false;
    if (!asIndex(as2->value.get(), A) || !sameIdent(index_of(asIndex(as2->value.get(), A)), I)) return false;

    // barrier()
    auto* es3 = dynamic_cast<ExprStmt*>(f.body[3].get());
    auto* cl3 = es3 ? dynamic_cast<CallExpr*>(es3->expr.get()) : nullptr;
    if (!cl3 || !sameIdent(cl3->callee.get(), "barrier") || !cl3->args.empty()) return false;

    // c[i] = tile[63 - i % 64]
    auto* es4 = dynamic_cast<ExprStmt*>(f.body[4].get());
    auto* as4 = es4 ? dynamic_cast<AssignExpr*>(es4->expr.get()) : nullptr;
    if (!as4) return false;
    auto* t4 = asIndex(as4->target.get(), C);
    if (!t4 || !sameIdent(index_of(t4), I)) return false;
    auto* v4 = asIndex(as4->value.get(), T);
    if (!v4) return false;
    auto* s4 = asBin(index_of(v4), BinOp::Sub);
    if (!s4) return false;
    auto* k4 = dynamic_cast<IntLit*>(s4->l.get());
    if (!k4 || k4->value != plan.tileDwords - 1) return false;
    auto* m4 = asBin(s4->r.get(), BinOp::Mod);
    if (!m4 || !sameIdent(m4->l.get(), I)) return false;
    auto* n4 = dynamic_cast<IntLit*>(m4->r.get());
    return n4 && n4->value == 64;
}

// ============================================================
//  Softmax: every lane reduces the whole array serially (the
//  arrays are small), then normalizes its own element.
//    $kernel func softmaxk(array[float](a), ref array[float](c),
//                          int(n), int(i)) -> nothing:
//        float s = 0.0
//        for (int k = 0; k < n; k++):
//            s = s + exp(a[k])
//        c[i] = exp(a[i]) / s
// ============================================================

struct SoftmaxPlan {};

bool isExpOf(const Expr* e, const std::string& arr) {
    auto* cl = dynamic_cast<const CallExpr*>(e);
    if (!cl || cl->args.size() != 1 || !sameIdent(cl->callee.get(), "exp")) return false;
    auto* ix = dynamic_cast<const IndexExpr*>(cl->args[0].get());
    if (!ix) return false;
    auto* o = dynamic_cast<const IdentExpr*>(ix->obj.get());
    return o && o->name == arr;
}

bool isExp64Of(const Expr* e, const std::string& arr) {
    auto* cl = dynamic_cast<const CallExpr*>(e);
    if (!cl || cl->args.size() != 1 || !sameIdent(cl->callee.get(), "exp64")) return false;
    auto* ix = dynamic_cast<const IndexExpr*>(cl->args[0].get());
    if (!ix) return false;
    auto* o = dynamic_cast<const IdentExpr*>(ix->obj.get());
    return o && o->name == arr;
}

bool matchSoftmax(FuncDecl& f, SoftmaxPlan&) {
    if (f.params.size() != 4) return false;
    std::vector<std::string> ar, in;
    for (auto& p : f.params) {
        if (isFloatArray(p.type)) ar.push_back(pname(p));
        else if (isInt(p.type)) in.push_back(pname(p));
        else return false;
    }
    if (ar.size() != 2 || in.size() != 2 || f.body.size() != 3) return false;
    const std::string& A = ar[0];
    const std::string& N = in[0], I = in[1];

    auto* s = dynamic_cast<VarDecl*>(f.body[0].get());
    if (!s || s->name != "s" || !s->init) return false;
    auto* z = dynamic_cast<const FloatLit*>(s->init.get());
    if (!z || z->value != 0.0) return false;

    auto* fs = dynamic_cast<ForStmt*>(f.body[1].get());
    if (!fs || !fs->init || fs->init->name != "k" || fs->inc_op != IncOp::Inc) return false;
    auto* cond = asBin(fs->cond.get(), BinOp::Lt);
    if (!cond || !sameIdent(cond->l.get(), "k") || !sameIdent(cond->r.get(), N)) return false;
    if (fs->body.size() != 1) return false;
    auto* es = dynamic_cast<ExprStmt*>(fs->body[0].get());
    auto* as = es ? dynamic_cast<AssignExpr*>(es->expr.get()) : nullptr;
    if (!as || !sameIdent(as->target.get(), "s")) return false;
    auto* add = asBin(as->value.get(), BinOp::Add);
    if (!add || !sameIdent(add->l.get(), "s") || !isExpOf(add->r.get(), A)) return false;

    auto* es2 = dynamic_cast<ExprStmt*>(f.body[2].get());
    auto* as2 = es2 ? dynamic_cast<AssignExpr*>(es2->expr.get()) : nullptr;
    if (!as2) return false;
    auto* dst = asIndex(as2->target.get(), ar[1]);
    if (!dst || !sameIdent(index_of(dst), I)) return false;
    auto* div = asBin(as2->value.get(), BinOp::Div);
    return div && isExpOf(div->l.get(), A) && sameIdent(div->r.get(), "s");
}

// The f64 twin of matchSoftmax: the exp call is exp64.
bool matchSoftmax64(FuncDecl& f, SoftmaxPlan&) {
    if (f.params.size() != 4) return false;
    std::vector<std::string> ar, in;
    for (auto& p : f.params) {
        if (isDoubleArray(p.type)) ar.push_back(pname(p));
        else if (isInt(p.type)) in.push_back(pname(p));
        else return false;
    }
    if (ar.size() != 2 || in.size() != 2 || f.body.size() != 3) return false;
    const std::string& A = ar[0];
    const std::string& N = in[0], I = in[1];

    auto* s = dynamic_cast<VarDecl*>(f.body[0].get());
    if (!s || s->name != "s" || !s->init) return false;
    auto* z = dynamic_cast<const FloatLit*>(s->init.get());
    if (!z || z->value != 0.0) return false;

    auto* fs = dynamic_cast<ForStmt*>(f.body[1].get());
    if (!fs || !fs->init || fs->init->name != "k" || fs->inc_op != IncOp::Inc) return false;
    auto* cond = asBin(fs->cond.get(), BinOp::Lt);
    if (!cond || !sameIdent(cond->l.get(), "k") || !sameIdent(cond->r.get(), N)) return false;
    if (fs->body.size() != 1) return false;
    auto* es = dynamic_cast<ExprStmt*>(fs->body[0].get());
    auto* as = es ? dynamic_cast<AssignExpr*>(es->expr.get()) : nullptr;
    if (!as || !sameIdent(as->target.get(), "s")) return false;
    auto* add = asBin(as->value.get(), BinOp::Add);
    if (!add || !sameIdent(add->l.get(), "s") || !isExp64Of(add->r.get(), A)) return false;

    auto* es2 = dynamic_cast<ExprStmt*>(f.body[2].get());
    auto* as2 = es2 ? dynamic_cast<AssignExpr*>(es2->expr.get()) : nullptr;
    if (!as2) return false;
    auto* dst = asIndex(as2->target.get(), ar[1]);
    if (!dst || !sameIdent(index_of(dst), I)) return false;
    auto* div = asBin(as2->value.get(), BinOp::Div);
    return div && isExp64Of(div->l.get(), A) && sameIdent(div->r.get(), "s");
}

// ============================================================
//  Reduction: every lane sums the whole array serially, then one
//  scalar is written. One wave is dispatched; all lanes compute the
//  same value.
//    $kernel func sumk(array[float](a), ref array[float](c), int(n)):
//        float s = 0.0
//        for (int k = 0; k < n; k++):
//            s = s + a[k]
//        c[0] = s
//    dotk is the same with a[k] * b[k].
// ============================================================

struct ReducePlan { bool usesB = false; int op = 0; };   // op: 0 sum, 1 dot, 2 max, 3 mean

bool matchReduce(FuncDecl& f, ReducePlan& plan) {
    if (f.params.size() != 3 && f.params.size() != 4) return false;
    std::vector<std::string> ar;
    std::string N;
    for (auto& p : f.params) {
        if (isFloatArray(p.type)) ar.push_back(pname(p));
        else if (isInt(p.type)) N = pname(p);
        else return false;
    }
    if (N.empty() || (ar.size() != 2 && ar.size() != 3)) return false;
    const std::string& A = ar[0];
    const std::string& C = ar[ar.size() - 1];
    const bool hasB = ar.size() == 3;
    if (hasB) plan.usesB = true;
    if (f.body.size() != 3) return false;

    auto* s = dynamic_cast<VarDecl*>(f.body[0].get());
    if (!s || s->name != "s" || !s->init) return false;
    double initVal = 0.0;
    bool haveInit = false;
    if (auto* z = dynamic_cast<const FloatLit*>(s->init.get())) { initVal = z->value; haveInit = true; }
    else if (auto* u = dynamic_cast<UnaryExpr*>(s->init.get())) {
        if (u->op == UnOp::Neg)
            if (auto* f = dynamic_cast<const FloatLit*>(u->operand.get())) { initVal = -f->value; haveInit = true; }
    }
    if (!haveInit) return false;
    const bool zeroInit = initVal == 0.0;
    const bool negInit = initVal < 0.0;   // the max reduction starts at -FLT_MAX
    if (!zeroInit && !negInit) return false;

    auto* fs = dynamic_cast<ForStmt*>(f.body[1].get());
    if (!fs || !fs->init || fs->init->name != "k" || fs->inc_op != IncOp::Inc) return false;
    auto* cond = asBin(fs->cond.get(), BinOp::Lt);
    if (!cond || !sameIdent(cond->l.get(), "k") || !sameIdent(cond->r.get(), N)) return false;
    if (fs->body.size() != 1) return false;
    auto* es = dynamic_cast<ExprStmt*>(fs->body[0].get());
    auto* as = es ? dynamic_cast<AssignExpr*>(es->expr.get()) : nullptr;
    if (!as || !sameIdent(as->target.get(), "s")) return false;
    if (auto* add = asBin(as->value.get(), BinOp::Add)) {
        if (!sameIdent(add->l.get(), "s")) return false;
        if (hasB) {
            auto* mul = asBin(add->r.get(), BinOp::Mul);
            if (!mul) return false;
            auto* ia2 = asIndex(mul->l.get(), A);
            auto* ib2 = asIndex(mul->r.get(), ar[1]);
            if (!ia2 || !ib2 || !sameIdent(index_of(ia2), "k") || !sameIdent(index_of(ib2), "k")) return false;
            plan.op = 1;   // dot
        } else {
            auto* ia = asIndex(add->r.get(), A);
            if (!ia || !sameIdent(index_of(ia), "k")) return false;
        }
    } else if (auto* ter = dynamic_cast<TernaryExpr*>(as->value.get())) {
        if (!negInit) return false;
        auto* gt = asBin(ter->cond.get(), BinOp::Gt);
        if (!gt || !sameIdent(gt->r.get(), "s")) return false;
        auto* ia = asIndex(gt->l.get(), A);
        auto* ta = asIndex(ter->then_e.get(), A);
        if (!ia || !ta || !sameIdent(index_of(ia), "k") || !sameIdent(index_of(ta), "k")) return false;
        if (!sameIdent(ter->else_e.get(), "s")) return false;
        plan.op = 2;   // max
    } else {
        return false;
    }

    auto* es2 = dynamic_cast<ExprStmt*>(f.body[2].get());
    auto* as2 = es2 ? dynamic_cast<AssignExpr*>(es2->expr.get()) : nullptr;
    if (!as2) return false;
    auto* dst = asIndex(as2->target.get(), C);
    if (!dst) return false;
    auto* zero = dynamic_cast<const IntLit*>(index_of(dst));
    if (!zero || zero->value != 0) return false;
    if (sameIdent(as2->value.get(), "s")) return true;
    auto* dv = asBin(as2->value.get(), BinOp::Div);
    if (dv && sameIdent(dv->l.get(), "s") && plan.op == 0) {
        plan.op = 3;   // mean = sum / n
        return true;
    }
    return false;
}

// The f64 twin of matchReduce: array[double] parameters, a double
// accumulator, and v_add_f64 / v_fma_f64 in the loop.
bool matchReduce64(FuncDecl& f, ReducePlan& plan) {
    if (f.params.size() != 3 && f.params.size() != 4) return false;
    std::vector<std::string> ar;
    std::string N;
    for (auto& p : f.params) {
        if (isDoubleArray(p.type)) ar.push_back(pname(p));
        else if (isInt(p.type)) N = pname(p);
        else return false;
    }
    if (N.empty() || (ar.size() != 2 && ar.size() != 3)) return false;
    const std::string& A = ar[0];
    const std::string& C = ar[ar.size() - 1];
    const bool hasB = ar.size() == 3;
    if (hasB) plan.usesB = true;
    if (f.body.size() != 3) return false;

    auto* s = dynamic_cast<VarDecl*>(f.body[0].get());
    if (!s || s->name != "s" || !s->init) return false;
    double initVal = 0.0;
    bool haveInit = false;
    if (auto* z = dynamic_cast<const FloatLit*>(s->init.get())) { initVal = z->value; haveInit = true; }
    else if (auto* u = dynamic_cast<UnaryExpr*>(s->init.get())) {
        if (u->op == UnOp::Neg)
            if (auto* f = dynamic_cast<const FloatLit*>(u->operand.get())) { initVal = -f->value; haveInit = true; }
    }
    if (!haveInit) return false;
    const bool zeroInit = initVal == 0.0;
    const bool negInit = initVal < 0.0;   // the max reduction starts at -FLT_MAX
    if (!zeroInit && !negInit) return false;

    auto* fs = dynamic_cast<ForStmt*>(f.body[1].get());
    if (!fs || !fs->init || fs->init->name != "k" || fs->inc_op != IncOp::Inc) return false;
    auto* cond = asBin(fs->cond.get(), BinOp::Lt);
    if (!cond || !sameIdent(cond->l.get(), "k") || !sameIdent(cond->r.get(), N)) return false;
    if (fs->body.size() != 1) return false;
    auto* es = dynamic_cast<ExprStmt*>(fs->body[0].get());
    auto* as = es ? dynamic_cast<AssignExpr*>(es->expr.get()) : nullptr;
    if (!as || !sameIdent(as->target.get(), "s")) return false;
    if (auto* add = asBin(as->value.get(), BinOp::Add)) {
        if (!sameIdent(add->l.get(), "s")) return false;
        if (hasB) {
            auto* mul = asBin(add->r.get(), BinOp::Mul);
            if (!mul) return false;
            auto* ia2 = asIndex(mul->l.get(), A);
            auto* ib2 = asIndex(mul->r.get(), ar[1]);
            if (!ia2 || !ib2 || !sameIdent(index_of(ia2), "k") || !sameIdent(index_of(ib2), "k")) return false;
            plan.op = 1;   // dot
        } else {
            auto* ia = asIndex(add->r.get(), A);
            if (!ia || !sameIdent(index_of(ia), "k")) return false;
        }
    } else if (auto* ter = dynamic_cast<TernaryExpr*>(as->value.get())) {
        if (!negInit) return false;
        auto* gt = asBin(ter->cond.get(), BinOp::Gt);
        if (!gt || !sameIdent(gt->r.get(), "s")) return false;
        auto* ia = asIndex(gt->l.get(), A);
        auto* ta = asIndex(ter->then_e.get(), A);
        if (!ia || !ta || !sameIdent(index_of(ia), "k") || !sameIdent(index_of(ta), "k")) return false;
        if (!sameIdent(ter->else_e.get(), "s")) return false;
        plan.op = 2;   // max
    } else {
        return false;
    }

    auto* es2 = dynamic_cast<ExprStmt*>(f.body[2].get());
    auto* as2 = es2 ? dynamic_cast<AssignExpr*>(es2->expr.get()) : nullptr;
    if (!as2) return false;
    auto* dst = asIndex(as2->target.get(), C);
    if (!dst) return false;
    auto* zero = dynamic_cast<const IntLit*>(index_of(dst));
    if (!zero || zero->value != 0) return false;
    if (sameIdent(as2->value.get(), "s")) return true;
    auto* dv = asBin(as2->value.get(), BinOp::Div);
    if (dv && sameIdent(dv->l.get(), "s") && plan.op == 0) {
        plan.op = 3;   // mean = sum / n
        return true;
    }
    return false;
}

// ============================================================
//  ISA assembly with patch points and branch fixups.
// ============================================================

struct GpuW { unsigned v; const char* note; };

struct GpuAsm {
    std::vector<GpuW> w;
    std::vector<std::pair<std::string, int>> patches;   // operand name -> dword index
    std::vector<std::pair<std::string, int>> labels;    // label -> dword index
    std::vector<std::pair<int, std::string>> fixups;    // branch dword index -> label

    void emit(unsigned v, const char* note = "") { w.push_back({v, note}); }
    void mark(const std::string& name) { patches.push_back({name, (int)w.size()}); }
    void label(const std::string& name) { labels.push_back({name, (int)w.size()}); }
    void branch(unsigned base, const char* note, const std::string& target) {
        fixups.push_back({(int)w.size(), target});
        w.push_back({base, note});
    }
    int labelAt(const std::string& name) const {
        for (auto& l : labels) if (l.first == name) return l.second;
        return -1;
    }
    void resolve() {
        for (auto& fx : fixups) {
            int off = labelAt(fx.second) - (fx.first + 1);
            w[fx.first].v = (w[fx.first].v & 0xFFFF0000u) | (unsigned(off) & 0xFFFFu);
        }
    }
};

// The shared prologue: s_mov pairs for the operands, then the lane id.
void prologue(GpuAsm& g, const std::vector<std::string>& ops) {
    static const char* movNotes[9] = {
        "s_mov_b32 s0, a_lo", "s_mov_b32 s1, a_hi", "s_mov_b32 s2, b_lo",
        "s_mov_b32 s3, b_hi", "s_mov_b32 s4, c_lo", "s_mov_b32 s5, c_hi",
        "s_mov_b32 s6, scalar", "s_mov_b32 s7, cols", "s_mov_b32 s8, row",
    };
    for (int s = 0; s < 7; ++s) {
        g.emit(0xBE8000FFu | (unsigned(s) << 16), movNotes[s]);
        g.mark(ops[s]);
        g.emit(0);
    }
    g.emit(0xD28C0000, "v_mbcnt_lo_u32_b32 v0, -1, 0");
    g.emit(0x000100C1);
    g.emit(0xD28D0000, "v_mbcnt_hi_u32_b32 v0, -1, v0");
    g.emit(0x000200C1);
    g.emit(0x24000082, "v_lshlrev_b32 v0, 2, v0");
}

void buildElementwise(GpuAsm& g, const GpuPlan& plan) {
    prologue(g, {"a_lo", "a_hi", "b_lo", "b_hi", "c_lo", "c_hi", "scalar"});
    // Grid-stride loop over the whole buffer: v0 walks in steps of one wave
    // (64 lanes * 4 bytes) while v0 < n*4 (n in s6). v_cmpx masks the tail
    // wave, so a partial last iteration touches nothing out of range.
    g.emit(0x7E060206, "v_mov_b32 v3, s6");          // n
    g.emit(0x24060682, "v_lshlrev_b32 v3, 2, v3");   // limit = n*4 bytes
    g.label("eloop");
    g.emit(0xD0D9007E, "v_cmpx_lt_u32 exec, v0, v3");
    g.emit(0x00020700);
    g.branch(0xBF880000, "s_cbranch_execz edone", "edone");
    if (plan.op == GpuOp::LaneFloat) {
        g.emit(0x20020082, "v_lshrrev_b32 v1, 2, v0");   // byte offset -> lane id
        g.emit(0x7E020D01, "v_cvt_f32_u32 v1, v1");
        g.emit(0xDC708000, "global_store_dword v0, v1, s[4:5]");
        g.emit(0x00040100);
    } else {
    g.emit(0xDC508000, "global_load_dword v1, v0, s[0:1]");
    g.emit(0x01000000);
    if (plan.usesB) {
        g.emit(0xDC508000, "global_load_dword v2, v0, s[2:3]");
        g.emit(0x02020000);
    }
    if (plan.op == GpuOp::MulScalar) {
        // the scalar lives at b[0]
        g.emit(0x7E040280, "v_mov_b32 v2, 0");
        g.emit(0xDC508000, "global_load_dword v2, v2, s[2:3]");
        g.emit(0x02020002);
    }
    g.emit(0xBF8C0F70, "s_waitcnt vmcnt(0)");
    if (plan.op == GpuOp::AddLane || plan.op == GpuOp::MulLane) {
        g.emit(0x20040082, "v_lshrrev_b32 v2, 2, v0");   // byte offset -> lane id
        g.emit(0x7E040D02, "v_cvt_f32_u32 v2, v2");
        if (plan.op == GpuOp::AddLane)
            g.emit(0x02020501, "v_add_f32 v1, v1, v2");
        else
            g.emit(0x0A020501, "v_mul_f32 v1, v1, v2");
    }
    if (plan.op == GpuOp::Popc || plan.op == GpuOp::Clz || plan.op == GpuOp::Ctz) {
        g.emit(0x7E041101, "v_cvt_i32_f32 v2, v1");
        if (plan.op == GpuOp::Popc) {
            g.emit(0xD28B0002, "v_bcnt_u32_b32 v2, v2, 0");
            g.emit(0x00010102);
        } else if (plan.op == GpuOp::Clz) {
            g.emit(0x7E045B02, "v_ffbh_u32 v2, v2");       // leading zeros (32-bit)
            g.emit(0x680404A0, "v_add_u32 v2, 32, v2");   // + 32 = clz64 for non-negative ints
        } else {
            g.emit(0x7E045D02, "v_ffbl_b32 v2, v2");
        }
        g.emit(0x7E020B02, "v_cvt_f32_i32 v1, v2");
    }
    switch (plan.op) {
        case GpuOp::Copy: break;
        case GpuOp::Add: g.emit(0x02020501, "v_add_f32 v1, v1, v2"); break;
        case GpuOp::Sub: g.emit(0x04020501, "v_sub_f32 v1, v1, v2"); break;
        case GpuOp::Mul: g.emit(0x0A020501, "v_mul_f32 v1, v1, v2"); break;
        case GpuOp::Div:
            g.emit(0x7E044502, "v_rcp_f32 v2, v2");
            g.emit(0x0A020501, "v_mul_f32 v1, v1, v2");
            break;
        case GpuOp::Neg: g.emit(0x04020280, "v_sub_f32 v1, 0, v1"); break;
        case GpuOp::Sqrt: g.emit(0x7E024F01, "v_sqrt_f32 v1, v1"); break;
        case GpuOp::Log:
            g.emit(0x7E024301, "v_log_f32 v1, v1");      // hardware log2
            g.emit(0x7E0402FF, "v_mov_b32 v2, ln(2)");
            g.emit(0x3F317218);
            g.emit(0x0A020501, "v_mul_f32 v1, v1, v2");  // ln(x) = log2(x) * ln(2)
            break;
        case GpuOp::Exp:
            g.emit(0x7E0402FF, "v_mov_b32 v2, log2(e)");
            g.emit(0x3FB8AA3B);
            g.emit(0x0A020501, "v_mul_f32 v1, v1, v2");
            g.emit(0x7E024101, "v_exp_f32 v1, v1");
            break;
        case GpuOp::Abs:
            g.emit(0x260202FF, "v_and_b32 v1, 0x7fffffff, v1");   // clear the sign bit
            g.emit(0x7FFFFFFF);
            break;
        case GpuOp::Max: g.emit(0x16020501, "v_max_f32 v1, v1, v2"); break;
        case GpuOp::Min: g.emit(0x14020501, "v_min_f32 v1, v1, v2"); break;
        case GpuOp::Tanh:
            // tanh(x) = 1 - 2/(exp(2x) + 1); the hardware exp is exp2
            g.emit(0x7E0402F4, "v_mov_b32 v2, 2.0");
            g.emit(0x0A020501, "v_mul_f32 v1, v1, v2");
            g.emit(0x7E0402FF, "v_mov_b32 v2, log2(e)");
            g.emit(0x3FB8AA3B);
            g.emit(0x0A020501, "v_mul_f32 v1, v1, v2");
            g.emit(0x7E024101, "v_exp_f32 v1, v1");
            g.emit(0x7E0402F2, "v_mov_b32 v2, 1.0");
            g.emit(0x02020501, "v_add_f32 v1, v1, v2");
            g.emit(0x7E024501, "v_rcp_f32 v1, v1");
            g.emit(0x7E0402F4, "v_mov_b32 v2, 2.0");
            g.emit(0x0A020501, "v_mul_f32 v1, v1, v2");
            g.emit(0x7E0402F2, "v_mov_b32 v2, 1.0");
            g.emit(0x04020302, "v_sub_f32 v1, v2, v1");
            break;
        case GpuOp::Sigmoid:
            // sigmoid(x) = 1/(1 + exp(-x))
            g.emit(0x04020280, "v_sub_f32 v1, 0, v1");
            g.emit(0x7E0402FF, "v_mov_b32 v2, log2(e)");
            g.emit(0x3FB8AA3B);
            g.emit(0x0A020501, "v_mul_f32 v1, v1, v2");
            g.emit(0x7E024101, "v_exp_f32 v1, v1");
            g.emit(0x7E0402F2, "v_mov_b32 v2, 1.0");
            g.emit(0x02020501, "v_add_f32 v1, v1, v2");
            g.emit(0x7E024501, "v_rcp_f32 v1, v1");
            break;
        case GpuOp::MulScalar: g.emit(0x0A020501, "v_mul_f32 v1, v1, v2"); break;
        case GpuOp::Relu: g.emit(0x16020280, "v_max_f32 v1, 0, v1"); break;
        case GpuOp::Floor: g.emit(0x7E023F01, "v_floor_f32 v1, v1"); break;
        case GpuOp::Ceil: g.emit(0x7E023B01, "v_ceil_f32 v1, v1"); break;
        case GpuOp::Round: g.emit(0x7E023D01, "v_rndne_f32 v1, v1"); break;
        case GpuOp::Sin:
            // v_sin_f32 takes the angle in units of 2*pi, not radians
            g.emit(0xD1050001, "v_mul_f32 v1, v1, 1/(2*pi)");
            g.emit(0x0001F101);
            g.emit(0x7E025301, "v_sin_f32 v1, v1");
            break;
        case GpuOp::Cos:
            g.emit(0xD1050001, "v_mul_f32 v1, v1, 1/(2*pi)");
            g.emit(0x0001F101);
            g.emit(0x7E025501, "v_cos_f32 v1, v1");
            break;
        case GpuOp::Pow:
            g.emit(0x7E024301, "v_log_f32 v1, v1");      // log2(a)
            g.emit(0x0A020501, "v_mul_f32 v1, v1, v2");  // * b
            g.emit(0x7E024101, "v_exp_f32 v1, v1");      // 2^
            break;
        case GpuOp::AddLane: case GpuOp::MulLane: break;
        case GpuOp::Popc: case GpuOp::Clz: case GpuOp::Ctz: break;
    }
        g.emit(0xDC708000, "global_store_dword v0, v1, s[4:5]");
        g.emit(0x00040100);
    }
    g.emit(0xBF8C0F70, "s_waitcnt vmcnt(0)");
    g.emit(0xBEFE01C1, "s_mov_b64 exec, -1");
    g.emit(0x680000FF, "v_add_u32 v0, 256, v0");
    g.emit(0x00000100);
    g.branch(0xBF820000, "s_branch eloop", "eloop");
    g.label("edone");
    g.emit(0xBF810000, "s_endpgm");
    g.resolve();
}

// Software f64 exponential (defined with the softmax64 builder below).
void emitExp64(GpuAsm& g);
void emitExp64Consts(GpuAsm& g);
void emitLog64(GpuAsm& g);
void emitLog64Consts(GpuAsm& g);

// f64 elementwise: one double per lane. The lane offset becomes lane*8 and
// every value travels as a VGPR pair (global_load/store_dwordx2). The
// instruction encodings are llvm-mc output for gfx90c; gfx90c has no
// v_sub_f64 (subtraction is v_add_f64 with a negated source) and no
// v_div_f64 (division is v_mul_f64 by v_rcp_f64).
void buildElementwise64(GpuAsm& g, const GpuPlan& plan) {
    prologue(g, {"a_lo", "a_hi", "b_lo", "b_hi", "c_lo", "c_hi", "scalar"});
    if (plan.op == GpuOp::Exp || plan.op == GpuOp::Tanh || plan.op == GpuOp::Sigmoid) {
        emitExp64Consts(g);
    }
    if (plan.op == GpuOp::Log) {
        emitLog64Consts(g);
    }
    g.emit(0x24000081, "v_lshlrev_b32 v0, 1, v0");             // lane*4 -> lane*8
    // Grid-stride loop over the whole buffer, one double (8 bytes) per lane,
    // 64 lanes per step; v_cmpx masks the tail wave.
    g.emit(0x8E078306, "s_lshl_b32 s7, s6, 3");                // limit = n*8 bytes
    g.label("eloop");
    g.emit(0xD0D9007E, "v_cmpx_lt_u32 exec, v0, s7");
    g.emit(0x00000F00);
    g.branch(0xBF880000, "s_cbranch_execz edone", "edone");
    if (plan.op == GpuOp::Exp || plan.op == GpuOp::Tanh || plan.op == GpuOp::Sigmoid) {
        g.emit(0xDC548000, "global_load_dwordx2 v[7:8], v0, s[0:1]");
        g.emit(0x07000000);
        g.emit(0xBF8C0F70, "s_waitcnt vmcnt(0)");
        if (plan.op == GpuOp::Tanh) {
            g.emit(0xD2800007, "v_add_f64 v[7:8], v[7:8], v[7:8]");   // 2x
            g.emit(0x00020F07);
        } else if (plan.op == GpuOp::Sigmoid) {
            g.emit(0x2A1010FF, "v_xor_b32 v8, 0x80000000, v8");       // -x
            g.emit(0x80000000);
        }
        emitExp64(g);
        if (plan.op == GpuOp::Tanh) {
            g.emit(0xD2800009, "v_add_f64 v[9:10], v[7:8], s[12:13]"); // d = e + 1
            g.emit(0x00001907);
            g.emit(0x7E164B09, "v_rcp_f64 v[11:12], v[9:10]");        // q ~ 1/d
            g.emit(0xD1CC000D, "v_fma_f64 v[13:14], -v[9:10], v[11:12], s[40:41]"); // 2 - d*q
            g.emit(0x20A21709);
            g.emit(0xD281000B, "v_mul_f64 v[11:12], v[11:12], v[13:14]"); // q = q*(2-d*q)
            g.emit(0x00021B0B);
            g.emit(0xD2800007, "v_add_f64 v[7:8], v[11:12], v[11:12]"); // 2/(e+1)
            g.emit(0x0002170B);
            g.emit(0xD2800007, "v_add_f64 v[7:8], -v[7:8], s[12:13]"); // 1 - ...
            g.emit(0x20001907);
            g.emit(0xDC748000, "global_store_dwordx2 v0, v[7:8], s[4:5]");
            g.emit(0x00040700);
        } else if (plan.op == GpuOp::Sigmoid) {
            g.emit(0xD2800009, "v_add_f64 v[9:10], v[7:8], s[12:13]"); // d = e + 1
            g.emit(0x00001907);
            g.emit(0x7E164B09, "v_rcp_f64 v[11:12], v[9:10]");
            g.emit(0xD1CC000D, "v_fma_f64 v[13:14], -v[9:10], v[11:12], s[40:41]");
            g.emit(0x20A21709);
            g.emit(0xD281000B, "v_mul_f64 v[11:12], v[11:12], v[13:14]");
            g.emit(0x00021B0B);
            g.emit(0xDC748000, "global_store_dwordx2 v0, v[11:12], s[4:5]");
            g.emit(0x00040B00);
        } else {
            g.emit(0xDC748000, "global_store_dwordx2 v0, v[7:8], s[4:5]");
            g.emit(0x00040700);
        }
    } else {
    g.emit(0xDC548000, "global_load_dwordx2 v[1:2], v0, s[0:1]");
    g.emit(0x01000000);
    if (plan.usesB) {
        g.emit(0xDC548000, "global_load_dwordx2 v[3:4], v0, s[2:3]");
        g.emit(0x03020000);
    }
    if (plan.op == GpuOp::MulScalar) {
        // the scalar double lives at b[0]
        g.emit(0x7E0C0280, "v_mov_b32 v6, 0");
        g.emit(0xDC548000, "global_load_dwordx2 v[3:4], v6, s[2:3]");
        g.emit(0x03020006);
    }
    g.emit(0xBF8C0F70, "s_waitcnt vmcnt(0)");
    if (plan.op == GpuOp::Add) {
        g.emit(0xD2800001, "v_add_f64 v[1:2], v[1:2], v[3:4]");
        g.emit(0x00020701);
    } else if (plan.op == GpuOp::Mul) {
        g.emit(0xD2810001, "v_mul_f64 v[1:2], v[1:2], v[3:4]");
        g.emit(0x00020701);
    } else if (plan.op == GpuOp::Sub) {
        g.emit(0xD2800001, "v_add_f64 v[1:2], v[1:2], -v[3:4]");
        g.emit(0x40020701);
    } else if (plan.op == GpuOp::Div) {
        g.emit(0x7E064B03, "v_rcp_f64 v[3:4], v[3:4]");
        g.emit(0xD2810001, "v_mul_f64 v[1:2], v[1:2], v[3:4]");
        g.emit(0x00020701);
    } else if (plan.op == GpuOp::Sqrt) {
        g.emit(0x7E025101, "v_sqrt_f64 v[1:2], v[1:2]");
    } else if (plan.op == GpuOp::Relu) {
        g.emit(0x7E060280, "v_mov_b32 v3, 0");
        g.emit(0x7E080280, "v_mov_b32 v4, 0");
        g.emit(0xD2830001, "v_max_f64 v[1:2], v[1:2], v[3:4]");
        g.emit(0x00020701);
    } else if (plan.op == GpuOp::Neg) {
        g.emit(0x2A0404FF, "v_xor_b32 v2, 0x80000000, v2");   // flip the sign bit (high dword)
        g.emit(0x80000000);
    } else if (plan.op == GpuOp::MulScalar) {
        g.emit(0xD2810001, "v_mul_f64 v[1:2], v[1:2], v[3:4]");
        g.emit(0x00020701);
    } else if (plan.op == GpuOp::Abs) {
        g.emit(0x260404FF, "v_and_b32 v2, 0x7fffffff, v2");   // clear the sign bit (high dword)
        g.emit(0x7FFFFFFF);
    } else if (plan.op == GpuOp::Floor) {
        g.emit(0x7E023501, "v_floor_f64 v[1:2], v[1:2]");
    } else if (plan.op == GpuOp::Ceil) {
        g.emit(0x7E023101, "v_ceil_f64 v[1:2], v[1:2]");
    } else if (plan.op == GpuOp::Round) {
        g.emit(0x7E023301, "v_rndne_f64 v[1:2], v[1:2]");
    } else if (plan.op == GpuOp::Max) {
        g.emit(0xD2830001, "v_max_f64 v[1:2], v[1:2], v[3:4]");
        g.emit(0x00020701);
    } else if (plan.op == GpuOp::Min) {
        g.emit(0xD2820001, "v_min_f64 v[1:2], v[1:2], v[3:4]");
        g.emit(0x00020701);
    } else if (plan.op == GpuOp::Log) {
        emitLog64(g);
    }
        g.emit(0xDC748000, "global_store_dwordx2 v0, v[1:2], s[4:5]");
        g.emit(0x00040100);
    }
    g.emit(0xBF8C0F70, "s_waitcnt vmcnt(0)");
    g.emit(0xBEFE01C1, "s_mov_b64 exec, -1");
    g.emit(0x680000FF, "v_add_u32 v0, 512, v0");
    g.emit(0x00000200);
    g.branch(0xBF820000, "s_branch eloop", "eloop");
    g.label("edone");
    g.emit(0xBF810000, "s_endpgm");
    g.resolve();
}

void buildMatmul(GpuAsm& g) {
    // s[0:1]=a, s[2:3]=b, s[4:5]=c, s6=inner, s7=cols, s8=rows, s9=row counter.
    // v0 = lane*4, v1 = acc, v2 = k left, v3 = offset, v4 = b offset,
    // v5/v6 = loaded values (v5 also stages the row), v7 = cols*4.
    for (int s = 0; s < 9; ++s) {
        static const char* notes[9] = {
            "s_mov_b32 s0, a_lo", "s_mov_b32 s1, a_hi", "s_mov_b32 s2, b_lo",
            "s_mov_b32 s3, b_hi", "s_mov_b32 s4, c_lo", "s_mov_b32 s5, c_hi",
            "s_mov_b32 s6, inner", "s_mov_b32 s7, cols", "s_mov_b32 s8, rows",
        };
        static const char* ops[9] = {"a_lo", "a_hi", "b_lo", "b_hi", "c_lo", "c_hi", "x0", "x1", "x2"};
        g.emit(0xBE8000FFu | (unsigned(s) << 16), notes[s]);
        g.mark(ops[s]);
        g.emit(0);
    }
    g.emit(0xD28C0000, "v_mbcnt_lo_u32_b32 v0, -1, 0");
    g.emit(0x000100C1);
    g.emit(0xD28D0000, "v_mbcnt_hi_u32_b32 v0, -1, v0");
    g.emit(0x000200C1);
    g.emit(0x24000082, "v_lshlrev_b32 v0, 2, v0");
    // ---- LDS-tiled fast path, taken only when rows, inner and cols are tile
    // multiples (16 / 16 / 64). The scalar path below handles every other shape,
    // so this is purely a speedup and never changes correctness. EXEC is not
    // touched by the tiled path (no v_cmpx); the scalar path restores it.
    g.emit(0x860E8F06, "s_and_b32 s14, s6, 15");
    g.emit(0xBF06800E, "s_cmp_eq_u32 s14, 0");
    g.branch(0xBF840000, "s_cbranch_scc0 mscalar", "mscalar");
    g.emit(0x860EBF07, "s_and_b32 s14, s7, 63");
    g.emit(0xBF06800E, "s_cmp_eq_u32 s14, 0");
    g.branch(0xBF840000, "s_cbranch_scc0 mscalar", "mscalar");
    g.emit(0x860E8F08, "s_and_b32 s14, s8, 15");
    g.emit(0xBF06800E, "s_cmp_eq_u32 s14, 0");
    g.branch(0xBF840000, "s_cbranch_scc0 mscalar", "mscalar");
    g.emit(0xBF068006, "s_cmp_eq_u32 s6, 0");
    g.branch(0xBF850000, "s_cbranch_scc1 mscalar", "mscalar");
    g.emit(0xBF068007, "s_cmp_eq_u32 s7, 0");
    g.branch(0xBF850000, "s_cbranch_scc1 mscalar", "mscalar");
    g.emit(0xBF068008, "s_cmp_eq_u32 s8, 0");
    g.branch(0xBF850000, "s_cbranch_scc1 mscalar", "mscalar");
    // The tiled block, assembled for gfx90c (BM=16 rows, BK=16 inner, BN=64
    // cols, A transposed in LDS, B row-major). Every encoding is llvm-mc output;
    // scalar ds_read_b32/ds_write_b32 only, with s_waitcnt lgkmcnt(0) before
    // consuming any LDS read. It ends in s_endpgm, so the scalar path below is
    // reached only through the guard branches.
    static const unsigned tiledMatmul[] = {
        0xBE8B0080u, 0x8E0D8207u, 0x8E0C8406u, 0xBE890080u, 0x7E020280u, 0x7E040280u, 0x7E060280u, 0x7E080280u,
        0x7E0A0280u, 0x7E0C0280u, 0x7E0E0280u, 0x7E100280u, 0x7E120280u, 0x7E140280u, 0x7E160280u, 0x7E180280u,
        0x7E1A0280u, 0x7E1C0280u, 0x7E1E0280u, 0x7E200280u, 0xBE8A0080u, 0x20220086u, 0x68222209u, 0x10222206u,
        0x20240082u, 0x2624248Fu, 0x68222511u, 0x6822220Au, 0x24222282u, 0x24422486u, 0x20440086u, 0x24444482u,
        0x68424521u, 0xDC508000u, 0x13000011u, 0x6822220Cu, 0xDC508000u, 0x14000011u, 0x6822220Cu, 0xDC508000u,
        0x15000011u, 0x6822220Cu, 0xDC508000u, 0x16000011u, 0xBF8C0F70u, 0xD81A0000u, 0x00001321u, 0xD81A0010u,
        0x00001421u, 0xD81A0020u, 0x00001521u, 0xD81A0030u, 0x00001621u, 0xBF8CC07Fu, 0x7E24020Au, 0x1024240Du,
        0x6824240Bu, 0x68242500u, 0x684200FFu, 0x00000400u, 0xDC508000u, 0x17020012u, 0x6824240Du, 0xDC508000u,
        0x18020012u, 0x6824240Du, 0xDC508000u, 0x19020012u, 0x6824240Du, 0xDC508000u, 0x1A020012u, 0x6824240Du,
        0xDC508000u, 0x1B020012u, 0x6824240Du, 0xDC508000u, 0x1C020012u, 0x6824240Du, 0xDC508000u, 0x1D020012u,
        0x6824240Du, 0xDC508000u, 0x1E020012u, 0x6824240Du, 0xBF8C0F70u, 0xD81A0000u, 0x00001721u, 0x684242FFu,
        0x00000100u, 0xD81A0000u, 0x00001821u, 0x684242FFu, 0x00000100u, 0xD81A0000u, 0x00001921u, 0x684242FFu,
        0x00000100u, 0xD81A0000u, 0x00001A21u, 0x684242FFu, 0x00000100u, 0xD81A0000u, 0x00001B21u, 0x684242FFu,
        0x00000100u, 0xD81A0000u, 0x00001C21u, 0x684242FFu, 0x00000100u, 0xD81A0000u, 0x00001D21u, 0x684242FFu,
        0x00000100u, 0xD81A0000u, 0x00001E21u, 0x684242FFu, 0x00000100u, 0xDC508000u, 0x17020012u, 0x6824240Du,
        0xDC508000u, 0x18020012u, 0x6824240Du, 0xDC508000u, 0x19020012u, 0x6824240Du, 0xDC508000u, 0x1A020012u,
        0x6824240Du, 0xDC508000u, 0x1B020012u, 0x6824240Du, 0xDC508000u, 0x1C020012u, 0x6824240Du, 0xDC508000u,
        0x1D020012u, 0x6824240Du, 0xDC508000u, 0x1E020012u, 0xBF8C0F70u, 0xD81A0000u, 0x00001721u, 0x684242FFu,
        0x00000100u, 0xD81A0000u, 0x00001821u, 0x684242FFu, 0x00000100u, 0xD81A0000u, 0x00001921u, 0x684242FFu,
        0x00000100u, 0xD81A0000u, 0x00001A21u, 0x684242FFu, 0x00000100u, 0xD81A0000u, 0x00001B21u, 0x684242FFu,
        0x00000100u, 0xD81A0000u, 0x00001C21u, 0x684242FFu, 0x00000100u, 0xD81A0000u, 0x00001D21u, 0x684242FFu,
        0x00000100u, 0xD81A0000u, 0x00001E21u, 0xBF8CC07Fu, 0xBF8A0000u, 0x684200FFu, 0x00000400u, 0xD86C0000u,
        0x1F000021u, 0x684242FFu, 0x00000100u, 0x7E220280u, 0xD86C0000u, 0x24000011u, 0xD86C0004u, 0x25000011u,
        0xD86C0008u, 0x26000011u, 0xD86C000Cu, 0x27000011u, 0xD86C0010u, 0x28000011u, 0xD86C0014u, 0x29000011u,
        0xD86C0018u, 0x2A000011u, 0xD86C001Cu, 0x2B000011u, 0xBF8CC07Fu, 0xD1CB0001u, 0x04063F24u, 0xD1CB0002u,
        0x040A3F25u, 0xD1CB0003u, 0x040E3F26u, 0xD1CB0004u, 0x04123F27u, 0xD1CB0005u, 0x04163F28u, 0xD1CB0006u,
        0x041A3F29u, 0xD1CB0007u, 0x041E3F2Au, 0xD1CB0008u, 0x04223F2Bu, 0xD86C0020u, 0x24000011u, 0xD86C0024u,
        0x25000011u, 0xD86C0028u, 0x26000011u, 0xD86C002Cu, 0x27000011u, 0xD86C0030u, 0x28000011u, 0xD86C0034u,
        0x29000011u, 0xD86C0038u, 0x2A000011u, 0xD86C003Cu, 0x2B000011u, 0xBF8CC07Fu, 0xD1CB0009u, 0x04263F24u,
        0xD1CB000Au, 0x042A3F25u, 0xD1CB000Bu, 0x042E3F26u, 0xD1CB000Cu, 0x04323F27u, 0xD1CB000Du, 0x04363F28u,
        0xD1CB000Eu, 0x043A3F29u, 0xD1CB000Fu, 0x043E3F2Au, 0xD1CB0010u, 0x04423F2Bu, 0xD86C0000u, 0x1F000021u,
        0x684242FFu, 0x00000100u, 0x7E2202C0u, 0xD86C0000u, 0x24000011u, 0xD86C0004u, 0x25000011u, 0xD86C0008u,
        0x26000011u, 0xD86C000Cu, 0x27000011u, 0xD86C0010u, 0x28000011u, 0xD86C0014u, 0x29000011u, 0xD86C0018u,
        0x2A000011u, 0xD86C001Cu, 0x2B000011u, 0xBF8CC07Fu, 0xD1CB0001u, 0x04063F24u, 0xD1CB0002u, 0x040A3F25u,
        0xD1CB0003u, 0x040E3F26u, 0xD1CB0004u, 0x04123F27u, 0xD1CB0005u, 0x04163F28u, 0xD1CB0006u, 0x041A3F29u,
        0xD1CB0007u, 0x041E3F2Au, 0xD1CB0008u, 0x04223F2Bu, 0xD86C0020u, 0x24000011u, 0xD86C0024u, 0x25000011u,
        0xD86C0028u, 0x26000011u, 0xD86C002Cu, 0x27000011u, 0xD86C0030u, 0x28000011u, 0xD86C0034u, 0x29000011u,
        0xD86C0038u, 0x2A000011u, 0xD86C003Cu, 0x2B000011u, 0xBF8CC07Fu, 0xD1CB0009u, 0x04263F24u, 0xD1CB000Au,
        0x042A3F25u, 0xD1CB000Bu, 0x042E3F26u, 0xD1CB000Cu, 0x04323F27u, 0xD1CB000Du, 0x04363F28u, 0xD1CB000Eu,
        0x043A3F29u, 0xD1CB000Fu, 0x043E3F2Au, 0xD1CB0010u, 0x04423F2Bu, 0xD86C0000u, 0x1F000021u, 0x684242FFu,
        0x00000100u, 0x7E2202FFu, 0x00000080u, 0xD86C0000u, 0x24000011u, 0xD86C0004u, 0x25000011u, 0xD86C0008u,
        0x26000011u, 0xD86C000Cu, 0x27000011u, 0xD86C0010u, 0x28000011u, 0xD86C0014u, 0x29000011u, 0xD86C0018u,
        0x2A000011u, 0xD86C001Cu, 0x2B000011u, 0xBF8CC07Fu, 0xD1CB0001u, 0x04063F24u, 0xD1CB0002u, 0x040A3F25u,
        0xD1CB0003u, 0x040E3F26u, 0xD1CB0004u, 0x04123F27u, 0xD1CB0005u, 0x04163F28u, 0xD1CB0006u, 0x041A3F29u,
        0xD1CB0007u, 0x041E3F2Au, 0xD1CB0008u, 0x04223F2Bu, 0xD86C0020u, 0x24000011u, 0xD86C0024u, 0x25000011u,
        0xD86C0028u, 0x26000011u, 0xD86C002Cu, 0x27000011u, 0xD86C0030u, 0x28000011u, 0xD86C0034u, 0x29000011u,
        0xD86C0038u, 0x2A000011u, 0xD86C003Cu, 0x2B000011u, 0xBF8CC07Fu, 0xD1CB0009u, 0x04263F24u, 0xD1CB000Au,
        0x042A3F25u, 0xD1CB000Bu, 0x042E3F26u, 0xD1CB000Cu, 0x04323F27u, 0xD1CB000Du, 0x04363F28u, 0xD1CB000Eu,
        0x043A3F29u, 0xD1CB000Fu, 0x043E3F2Au, 0xD1CB0010u, 0x04423F2Bu, 0xD86C0000u, 0x1F000021u, 0x684242FFu,
        0x00000100u, 0x7E2202FFu, 0x000000C0u, 0xD86C0000u, 0x24000011u, 0xD86C0004u, 0x25000011u, 0xD86C0008u,
        0x26000011u, 0xD86C000Cu, 0x27000011u, 0xD86C0010u, 0x28000011u, 0xD86C0014u, 0x29000011u, 0xD86C0018u,
        0x2A000011u, 0xD86C001Cu, 0x2B000011u, 0xBF8CC07Fu, 0xD1CB0001u, 0x04063F24u, 0xD1CB0002u, 0x040A3F25u,
        0xD1CB0003u, 0x040E3F26u, 0xD1CB0004u, 0x04123F27u, 0xD1CB0005u, 0x04163F28u, 0xD1CB0006u, 0x041A3F29u,
        0xD1CB0007u, 0x041E3F2Au, 0xD1CB0008u, 0x04223F2Bu, 0xD86C0020u, 0x24000011u, 0xD86C0024u, 0x25000011u,
        0xD86C0028u, 0x26000011u, 0xD86C002Cu, 0x27000011u, 0xD86C0030u, 0x28000011u, 0xD86C0034u, 0x29000011u,
        0xD86C0038u, 0x2A000011u, 0xD86C003Cu, 0x2B000011u, 0xBF8CC07Fu, 0xD1CB0009u, 0x04263F24u, 0xD1CB000Au,
        0x042A3F25u, 0xD1CB000Bu, 0x042E3F26u, 0xD1CB000Cu, 0x04323F27u, 0xD1CB000Du, 0x04363F28u, 0xD1CB000Eu,
        0x043A3F29u, 0xD1CB000Fu, 0x043E3F2Au, 0xD1CB0010u, 0x04423F2Bu, 0xD86C0000u, 0x1F000021u, 0x684242FFu,
        0x00000100u, 0x7E2202FFu, 0x00000100u, 0xD86C0000u, 0x24000011u, 0xD86C0004u, 0x25000011u, 0xD86C0008u,
        0x26000011u, 0xD86C000Cu, 0x27000011u, 0xD86C0010u, 0x28000011u, 0xD86C0014u, 0x29000011u, 0xD86C0018u,
        0x2A000011u, 0xD86C001Cu, 0x2B000011u, 0xBF8CC07Fu, 0xD1CB0001u, 0x04063F24u, 0xD1CB0002u, 0x040A3F25u,
        0xD1CB0003u, 0x040E3F26u, 0xD1CB0004u, 0x04123F27u, 0xD1CB0005u, 0x04163F28u, 0xD1CB0006u, 0x041A3F29u,
        0xD1CB0007u, 0x041E3F2Au, 0xD1CB0008u, 0x04223F2Bu, 0xD86C0020u, 0x24000011u, 0xD86C0024u, 0x25000011u,
        0xD86C0028u, 0x26000011u, 0xD86C002Cu, 0x27000011u, 0xD86C0030u, 0x28000011u, 0xD86C0034u, 0x29000011u,
        0xD86C0038u, 0x2A000011u, 0xD86C003Cu, 0x2B000011u, 0xBF8CC07Fu, 0xD1CB0009u, 0x04263F24u, 0xD1CB000Au,
        0x042A3F25u, 0xD1CB000Bu, 0x042E3F26u, 0xD1CB000Cu, 0x04323F27u, 0xD1CB000Du, 0x04363F28u, 0xD1CB000Eu,
        0x043A3F29u, 0xD1CB000Fu, 0x043E3F2Au, 0xD1CB0010u, 0x04423F2Bu, 0xD86C0000u, 0x1F000021u, 0x684242FFu,
        0x00000100u, 0x7E2202FFu, 0x00000140u, 0xD86C0000u, 0x24000011u, 0xD86C0004u, 0x25000011u, 0xD86C0008u,
        0x26000011u, 0xD86C000Cu, 0x27000011u, 0xD86C0010u, 0x28000011u, 0xD86C0014u, 0x29000011u, 0xD86C0018u,
        0x2A000011u, 0xD86C001Cu, 0x2B000011u, 0xBF8CC07Fu, 0xD1CB0001u, 0x04063F24u, 0xD1CB0002u, 0x040A3F25u,
        0xD1CB0003u, 0x040E3F26u, 0xD1CB0004u, 0x04123F27u, 0xD1CB0005u, 0x04163F28u, 0xD1CB0006u, 0x041A3F29u,
        0xD1CB0007u, 0x041E3F2Au, 0xD1CB0008u, 0x04223F2Bu, 0xD86C0020u, 0x24000011u, 0xD86C0024u, 0x25000011u,
        0xD86C0028u, 0x26000011u, 0xD86C002Cu, 0x27000011u, 0xD86C0030u, 0x28000011u, 0xD86C0034u, 0x29000011u,
        0xD86C0038u, 0x2A000011u, 0xD86C003Cu, 0x2B000011u, 0xBF8CC07Fu, 0xD1CB0009u, 0x04263F24u, 0xD1CB000Au,
        0x042A3F25u, 0xD1CB000Bu, 0x042E3F26u, 0xD1CB000Cu, 0x04323F27u, 0xD1CB000Du, 0x04363F28u, 0xD1CB000Eu,
        0x043A3F29u, 0xD1CB000Fu, 0x043E3F2Au, 0xD1CB0010u, 0x04423F2Bu, 0xD86C0000u, 0x1F000021u, 0x684242FFu,
        0x00000100u, 0x7E2202FFu, 0x00000180u, 0xD86C0000u, 0x24000011u, 0xD86C0004u, 0x25000011u, 0xD86C0008u,
        0x26000011u, 0xD86C000Cu, 0x27000011u, 0xD86C0010u, 0x28000011u, 0xD86C0014u, 0x29000011u, 0xD86C0018u,
        0x2A000011u, 0xD86C001Cu, 0x2B000011u, 0xBF8CC07Fu, 0xD1CB0001u, 0x04063F24u, 0xD1CB0002u, 0x040A3F25u,
        0xD1CB0003u, 0x040E3F26u, 0xD1CB0004u, 0x04123F27u, 0xD1CB0005u, 0x04163F28u, 0xD1CB0006u, 0x041A3F29u,
        0xD1CB0007u, 0x041E3F2Au, 0xD1CB0008u, 0x04223F2Bu, 0xD86C0020u, 0x24000011u, 0xD86C0024u, 0x25000011u,
        0xD86C0028u, 0x26000011u, 0xD86C002Cu, 0x27000011u, 0xD86C0030u, 0x28000011u, 0xD86C0034u, 0x29000011u,
        0xD86C0038u, 0x2A000011u, 0xD86C003Cu, 0x2B000011u, 0xBF8CC07Fu, 0xD1CB0009u, 0x04263F24u, 0xD1CB000Au,
        0x042A3F25u, 0xD1CB000Bu, 0x042E3F26u, 0xD1CB000Cu, 0x04323F27u, 0xD1CB000Du, 0x04363F28u, 0xD1CB000Eu,
        0x043A3F29u, 0xD1CB000Fu, 0x043E3F2Au, 0xD1CB0010u, 0x04423F2Bu, 0xD86C0000u, 0x1F000021u, 0x684242FFu,
        0x00000100u, 0x7E2202FFu, 0x000001C0u, 0xD86C0000u, 0x24000011u, 0xD86C0004u, 0x25000011u, 0xD86C0008u,
        0x26000011u, 0xD86C000Cu, 0x27000011u, 0xD86C0010u, 0x28000011u, 0xD86C0014u, 0x29000011u, 0xD86C0018u,
        0x2A000011u, 0xD86C001Cu, 0x2B000011u, 0xBF8CC07Fu, 0xD1CB0001u, 0x04063F24u, 0xD1CB0002u, 0x040A3F25u,
        0xD1CB0003u, 0x040E3F26u, 0xD1CB0004u, 0x04123F27u, 0xD1CB0005u, 0x04163F28u, 0xD1CB0006u, 0x041A3F29u,
        0xD1CB0007u, 0x041E3F2Au, 0xD1CB0008u, 0x04223F2Bu, 0xD86C0020u, 0x24000011u, 0xD86C0024u, 0x25000011u,
        0xD86C0028u, 0x26000011u, 0xD86C002Cu, 0x27000011u, 0xD86C0030u, 0x28000011u, 0xD86C0034u, 0x29000011u,
        0xD86C0038u, 0x2A000011u, 0xD86C003Cu, 0x2B000011u, 0xBF8CC07Fu, 0xD1CB0009u, 0x04263F24u, 0xD1CB000Au,
        0x042A3F25u, 0xD1CB000Bu, 0x042E3F26u, 0xD1CB000Cu, 0x04323F27u, 0xD1CB000Du, 0x04363F28u, 0xD1CB000Eu,
        0x043A3F29u, 0xD1CB000Fu, 0x043E3F2Au, 0xD1CB0010u, 0x04423F2Bu, 0xD86C0000u, 0x1F000021u, 0x684242FFu,
        0x00000100u, 0x7E2202FFu, 0x00000200u, 0xD86C0000u, 0x24000011u, 0xD86C0004u, 0x25000011u, 0xD86C0008u,
        0x26000011u, 0xD86C000Cu, 0x27000011u, 0xD86C0010u, 0x28000011u, 0xD86C0014u, 0x29000011u, 0xD86C0018u,
        0x2A000011u, 0xD86C001Cu, 0x2B000011u, 0xBF8CC07Fu, 0xD1CB0001u, 0x04063F24u, 0xD1CB0002u, 0x040A3F25u,
        0xD1CB0003u, 0x040E3F26u, 0xD1CB0004u, 0x04123F27u, 0xD1CB0005u, 0x04163F28u, 0xD1CB0006u, 0x041A3F29u,
        0xD1CB0007u, 0x041E3F2Au, 0xD1CB0008u, 0x04223F2Bu, 0xD86C0020u, 0x24000011u, 0xD86C0024u, 0x25000011u,
        0xD86C0028u, 0x26000011u, 0xD86C002Cu, 0x27000011u, 0xD86C0030u, 0x28000011u, 0xD86C0034u, 0x29000011u,
        0xD86C0038u, 0x2A000011u, 0xD86C003Cu, 0x2B000011u, 0xBF8CC07Fu, 0xD1CB0009u, 0x04263F24u, 0xD1CB000Au,
        0x042A3F25u, 0xD1CB000Bu, 0x042E3F26u, 0xD1CB000Cu, 0x04323F27u, 0xD1CB000Du, 0x04363F28u, 0xD1CB000Eu,
        0x043A3F29u, 0xD1CB000Fu, 0x043E3F2Au, 0xD1CB0010u, 0x04423F2Bu, 0xD86C0000u, 0x1F000021u, 0x684242FFu,
        0x00000100u, 0x7E2202FFu, 0x00000240u, 0xD86C0000u, 0x24000011u, 0xD86C0004u, 0x25000011u, 0xD86C0008u,
        0x26000011u, 0xD86C000Cu, 0x27000011u, 0xD86C0010u, 0x28000011u, 0xD86C0014u, 0x29000011u, 0xD86C0018u,
        0x2A000011u, 0xD86C001Cu, 0x2B000011u, 0xBF8CC07Fu, 0xD1CB0001u, 0x04063F24u, 0xD1CB0002u, 0x040A3F25u,
        0xD1CB0003u, 0x040E3F26u, 0xD1CB0004u, 0x04123F27u, 0xD1CB0005u, 0x04163F28u, 0xD1CB0006u, 0x041A3F29u,
        0xD1CB0007u, 0x041E3F2Au, 0xD1CB0008u, 0x04223F2Bu, 0xD86C0020u, 0x24000011u, 0xD86C0024u, 0x25000011u,
        0xD86C0028u, 0x26000011u, 0xD86C002Cu, 0x27000011u, 0xD86C0030u, 0x28000011u, 0xD86C0034u, 0x29000011u,
        0xD86C0038u, 0x2A000011u, 0xD86C003Cu, 0x2B000011u, 0xBF8CC07Fu, 0xD1CB0009u, 0x04263F24u, 0xD1CB000Au,
        0x042A3F25u, 0xD1CB000Bu, 0x042E3F26u, 0xD1CB000Cu, 0x04323F27u, 0xD1CB000Du, 0x04363F28u, 0xD1CB000Eu,
        0x043A3F29u, 0xD1CB000Fu, 0x043E3F2Au, 0xD1CB0010u, 0x04423F2Bu, 0xD86C0000u, 0x1F000021u, 0x684242FFu,
        0x00000100u, 0x7E2202FFu, 0x00000280u, 0xD86C0000u, 0x24000011u, 0xD86C0004u, 0x25000011u, 0xD86C0008u,
        0x26000011u, 0xD86C000Cu, 0x27000011u, 0xD86C0010u, 0x28000011u, 0xD86C0014u, 0x29000011u, 0xD86C0018u,
        0x2A000011u, 0xD86C001Cu, 0x2B000011u, 0xBF8CC07Fu, 0xD1CB0001u, 0x04063F24u, 0xD1CB0002u, 0x040A3F25u,
        0xD1CB0003u, 0x040E3F26u, 0xD1CB0004u, 0x04123F27u, 0xD1CB0005u, 0x04163F28u, 0xD1CB0006u, 0x041A3F29u,
        0xD1CB0007u, 0x041E3F2Au, 0xD1CB0008u, 0x04223F2Bu, 0xD86C0020u, 0x24000011u, 0xD86C0024u, 0x25000011u,
        0xD86C0028u, 0x26000011u, 0xD86C002Cu, 0x27000011u, 0xD86C0030u, 0x28000011u, 0xD86C0034u, 0x29000011u,
        0xD86C0038u, 0x2A000011u, 0xD86C003Cu, 0x2B000011u, 0xBF8CC07Fu, 0xD1CB0009u, 0x04263F24u, 0xD1CB000Au,
        0x042A3F25u, 0xD1CB000Bu, 0x042E3F26u, 0xD1CB000Cu, 0x04323F27u, 0xD1CB000Du, 0x04363F28u, 0xD1CB000Eu,
        0x043A3F29u, 0xD1CB000Fu, 0x043E3F2Au, 0xD1CB0010u, 0x04423F2Bu, 0xD86C0000u, 0x1F000021u, 0x684242FFu,
        0x00000100u, 0x7E2202FFu, 0x000002C0u, 0xD86C0000u, 0x24000011u, 0xD86C0004u, 0x25000011u, 0xD86C0008u,
        0x26000011u, 0xD86C000Cu, 0x27000011u, 0xD86C0010u, 0x28000011u, 0xD86C0014u, 0x29000011u, 0xD86C0018u,
        0x2A000011u, 0xD86C001Cu, 0x2B000011u, 0xBF8CC07Fu, 0xD1CB0001u, 0x04063F24u, 0xD1CB0002u, 0x040A3F25u,
        0xD1CB0003u, 0x040E3F26u, 0xD1CB0004u, 0x04123F27u, 0xD1CB0005u, 0x04163F28u, 0xD1CB0006u, 0x041A3F29u,
        0xD1CB0007u, 0x041E3F2Au, 0xD1CB0008u, 0x04223F2Bu, 0xD86C0020u, 0x24000011u, 0xD86C0024u, 0x25000011u,
        0xD86C0028u, 0x26000011u, 0xD86C002Cu, 0x27000011u, 0xD86C0030u, 0x28000011u, 0xD86C0034u, 0x29000011u,
        0xD86C0038u, 0x2A000011u, 0xD86C003Cu, 0x2B000011u, 0xBF8CC07Fu, 0xD1CB0009u, 0x04263F24u, 0xD1CB000Au,
        0x042A3F25u, 0xD1CB000Bu, 0x042E3F26u, 0xD1CB000Cu, 0x04323F27u, 0xD1CB000Du, 0x04363F28u, 0xD1CB000Eu,
        0x043A3F29u, 0xD1CB000Fu, 0x043E3F2Au, 0xD1CB0010u, 0x04423F2Bu, 0xD86C0000u, 0x1F000021u, 0x684242FFu,
        0x00000100u, 0x7E2202FFu, 0x00000300u, 0xD86C0000u, 0x24000011u, 0xD86C0004u, 0x25000011u, 0xD86C0008u,
        0x26000011u, 0xD86C000Cu, 0x27000011u, 0xD86C0010u, 0x28000011u, 0xD86C0014u, 0x29000011u, 0xD86C0018u,
        0x2A000011u, 0xD86C001Cu, 0x2B000011u, 0xBF8CC07Fu, 0xD1CB0001u, 0x04063F24u, 0xD1CB0002u, 0x040A3F25u,
        0xD1CB0003u, 0x040E3F26u, 0xD1CB0004u, 0x04123F27u, 0xD1CB0005u, 0x04163F28u, 0xD1CB0006u, 0x041A3F29u,
        0xD1CB0007u, 0x041E3F2Au, 0xD1CB0008u, 0x04223F2Bu, 0xD86C0020u, 0x24000011u, 0xD86C0024u, 0x25000011u,
        0xD86C0028u, 0x26000011u, 0xD86C002Cu, 0x27000011u, 0xD86C0030u, 0x28000011u, 0xD86C0034u, 0x29000011u,
        0xD86C0038u, 0x2A000011u, 0xD86C003Cu, 0x2B000011u, 0xBF8CC07Fu, 0xD1CB0009u, 0x04263F24u, 0xD1CB000Au,
        0x042A3F25u, 0xD1CB000Bu, 0x042E3F26u, 0xD1CB000Cu, 0x04323F27u, 0xD1CB000Du, 0x04363F28u, 0xD1CB000Eu,
        0x043A3F29u, 0xD1CB000Fu, 0x043E3F2Au, 0xD1CB0010u, 0x04423F2Bu, 0xD86C0000u, 0x1F000021u, 0x684242FFu,
        0x00000100u, 0x7E2202FFu, 0x00000340u, 0xD86C0000u, 0x24000011u, 0xD86C0004u, 0x25000011u, 0xD86C0008u,
        0x26000011u, 0xD86C000Cu, 0x27000011u, 0xD86C0010u, 0x28000011u, 0xD86C0014u, 0x29000011u, 0xD86C0018u,
        0x2A000011u, 0xD86C001Cu, 0x2B000011u, 0xBF8CC07Fu, 0xD1CB0001u, 0x04063F24u, 0xD1CB0002u, 0x040A3F25u,
        0xD1CB0003u, 0x040E3F26u, 0xD1CB0004u, 0x04123F27u, 0xD1CB0005u, 0x04163F28u, 0xD1CB0006u, 0x041A3F29u,
        0xD1CB0007u, 0x041E3F2Au, 0xD1CB0008u, 0x04223F2Bu, 0xD86C0020u, 0x24000011u, 0xD86C0024u, 0x25000011u,
        0xD86C0028u, 0x26000011u, 0xD86C002Cu, 0x27000011u, 0xD86C0030u, 0x28000011u, 0xD86C0034u, 0x29000011u,
        0xD86C0038u, 0x2A000011u, 0xD86C003Cu, 0x2B000011u, 0xBF8CC07Fu, 0xD1CB0009u, 0x04263F24u, 0xD1CB000Au,
        0x042A3F25u, 0xD1CB000Bu, 0x042E3F26u, 0xD1CB000Cu, 0x04323F27u, 0xD1CB000Du, 0x04363F28u, 0xD1CB000Eu,
        0x043A3F29u, 0xD1CB000Fu, 0x043E3F2Au, 0xD1CB0010u, 0x04423F2Bu, 0xD86C0000u, 0x1F000021u, 0x684242FFu,
        0x00000100u, 0x7E2202FFu, 0x00000380u, 0xD86C0000u, 0x24000011u, 0xD86C0004u, 0x25000011u, 0xD86C0008u,
        0x26000011u, 0xD86C000Cu, 0x27000011u, 0xD86C0010u, 0x28000011u, 0xD86C0014u, 0x29000011u, 0xD86C0018u,
        0x2A000011u, 0xD86C001Cu, 0x2B000011u, 0xBF8CC07Fu, 0xD1CB0001u, 0x04063F24u, 0xD1CB0002u, 0x040A3F25u,
        0xD1CB0003u, 0x040E3F26u, 0xD1CB0004u, 0x04123F27u, 0xD1CB0005u, 0x04163F28u, 0xD1CB0006u, 0x041A3F29u,
        0xD1CB0007u, 0x041E3F2Au, 0xD1CB0008u, 0x04223F2Bu, 0xD86C0020u, 0x24000011u, 0xD86C0024u, 0x25000011u,
        0xD86C0028u, 0x26000011u, 0xD86C002Cu, 0x27000011u, 0xD86C0030u, 0x28000011u, 0xD86C0034u, 0x29000011u,
        0xD86C0038u, 0x2A000011u, 0xD86C003Cu, 0x2B000011u, 0xBF8CC07Fu, 0xD1CB0009u, 0x04263F24u, 0xD1CB000Au,
        0x042A3F25u, 0xD1CB000Bu, 0x042E3F26u, 0xD1CB000Cu, 0x04323F27u, 0xD1CB000Du, 0x04363F28u, 0xD1CB000Eu,
        0x043A3F29u, 0xD1CB000Fu, 0x043E3F2Au, 0xD1CB0010u, 0x04423F2Bu, 0xD86C0000u, 0x1F000021u, 0x684242FFu,
        0x00000100u, 0x7E2202FFu, 0x000003C0u, 0xD86C0000u, 0x24000011u, 0xD86C0004u, 0x25000011u, 0xD86C0008u,
        0x26000011u, 0xD86C000Cu, 0x27000011u, 0xD86C0010u, 0x28000011u, 0xD86C0014u, 0x29000011u, 0xD86C0018u,
        0x2A000011u, 0xD86C001Cu, 0x2B000011u, 0xBF8CC07Fu, 0xD1CB0001u, 0x04063F24u, 0xD1CB0002u, 0x040A3F25u,
        0xD1CB0003u, 0x040E3F26u, 0xD1CB0004u, 0x04123F27u, 0xD1CB0005u, 0x04163F28u, 0xD1CB0006u, 0x041A3F29u,
        0xD1CB0007u, 0x041E3F2Au, 0xD1CB0008u, 0x04223F2Bu, 0xD86C0020u, 0x24000011u, 0xD86C0024u, 0x25000011u,
        0xD86C0028u, 0x26000011u, 0xD86C002Cu, 0x27000011u, 0xD86C0030u, 0x28000011u, 0xD86C0034u, 0x29000011u,
        0xD86C0038u, 0x2A000011u, 0xD86C003Cu, 0x2B000011u, 0xBF8CC07Fu, 0xD1CB0009u, 0x04263F24u, 0xD1CB000Au,
        0x042A3F25u, 0xD1CB000Bu, 0x042E3F26u, 0xD1CB000Cu, 0x04323F27u, 0xD1CB000Du, 0x04363F28u, 0xD1CB000Eu,
        0x043A3F29u, 0xD1CB000Fu, 0x043E3F2Au, 0xD1CB0010u, 0x04423F2Bu, 0xBF8CC07Fu, 0xBF8A0000u, 0x800A900Au,
        0xBF0A060Au, 0xBF85FAE3u, 0x7E220209u, 0x10222207u, 0x24222282u, 0x6822220Bu, 0x68222300u, 0xDC708000u,
        0x00040111u, 0x6822220Du, 0xDC708000u, 0x00040211u, 0x6822220Du, 0xDC708000u, 0x00040311u, 0x6822220Du,
        0xDC708000u, 0x00040411u, 0x6822220Du, 0xDC708000u, 0x00040511u, 0x6822220Du, 0xDC708000u, 0x00040611u,
        0x6822220Du, 0xDC708000u, 0x00040711u, 0x6822220Du, 0xDC708000u, 0x00040811u, 0x6822220Du, 0xDC708000u,
        0x00040911u, 0x6822220Du, 0xDC708000u, 0x00040A11u, 0x6822220Du, 0xDC708000u, 0x00040B11u, 0x6822220Du,
        0xDC708000u, 0x00040C11u, 0x6822220Du, 0xDC708000u, 0x00040D11u, 0x6822220Du, 0xDC708000u, 0x00040E11u,
        0x6822220Du, 0xDC708000u, 0x00040F11u, 0x6822220Du, 0xDC708000u, 0x00041011u, 0xBF8C0F70u, 0x80099009u,
        0xBF0A0809u, 0xBF85FA9Au, 0x800BFF0Bu, 0x00000100u, 0xBF0A0D0Bu, 0xBF85FA95u, 0xBF810000u,
    };
    for (unsigned word : tiledMatmul) g.emit(word);
    g.label("mscalar");
    g.emit(0x7E0E0207, "v_mov_b32 v7, s7");
    g.emit(0x240E0E82, "v_lshlrev_b32 v7, 2, v7");     // cols*4
    // one wave walks the columns in steps of 64 (v_cmpx masks the tail)
    g.label("colloop");
    g.emit(0xD0D9007E, "v_cmpx_lt_u32 exec, v0, v7");
    g.emit(0x00020F00);
    g.branch(0xBF880000, "s_cbranch_execz mdone", "mdone");
    g.emit(0xBE890080, "s_mov_b32 s9, 0");             // r = 0
    g.label("rowloop");
    g.emit(0x7E020280, "v_mov_b32 v1, 0");             // acc
    g.emit(0x7E040206, "v_mov_b32 v2, s6");            // k left = inner
    g.emit(0x7E0A0209, "v_mov_b32 v5, s9");
    g.emit(0x10060A06, "v_mul_u32_u24 v3, s6, v5");    // r*inner
    g.emit(0x24060682, "v_lshlrev_b32 v3, 2, v3");     // a offset bytes
    g.emit(0x7E080300, "v_mov_b32 v4, v0");            // b offset = lane*4
    g.emit(0xBE8A0006u, "s_mov_b32 s10, s6");
    g.emit(0x8F0B840Au, "s_lshr_b32 s11, s10, 4");
    g.emit(0x860A8F0Au, "s_and_b32 s10, s10, 15");
    g.emit(0xBF06800Bu, "s_cmp_eq_u32 s11, 0");
    g.branch(0xBF850000u, "s_cbranch_scc1 ktail", "ktail");
    g.label("k8loop");
    g.emit(0xDC508000u, "global_load_dword v10, v3, s[0:1] offset:0");
    g.emit(0x0A000003u);
    g.emit(0xDC508004u, "global_load_dword v11, v3, s[0:1] offset:4");
    g.emit(0x0B000003u);
    g.emit(0xDC508008u, "global_load_dword v12, v3, s[0:1] offset:8");
    g.emit(0x0C000003u);
    g.emit(0xDC50800Cu, "global_load_dword v13, v3, s[0:1] offset:12");
    g.emit(0x0D000003u);
    g.emit(0xDC508010u, "global_load_dword v14, v3, s[0:1] offset:16");
    g.emit(0x0E000003u);
    g.emit(0xDC508014u, "global_load_dword v15, v3, s[0:1] offset:20");
    g.emit(0x0F000003u);
    g.emit(0xDC508018u, "global_load_dword v16, v3, s[0:1] offset:24");
    g.emit(0x10000003u);
    g.emit(0xDC50801Cu, "global_load_dword v17, v3, s[0:1] offset:28");
    g.emit(0x11000003u);
    g.emit(0xDC508020u, "global_load_dword v18, v3, s[0:1] offset:32");
    g.emit(0x12000003u);
    g.emit(0xDC508024u, "global_load_dword v19, v3, s[0:1] offset:36");
    g.emit(0x13000003u);
    g.emit(0xDC508028u, "global_load_dword v20, v3, s[0:1] offset:40");
    g.emit(0x14000003u);
    g.emit(0xDC50802Cu, "global_load_dword v21, v3, s[0:1] offset:44");
    g.emit(0x15000003u);
    g.emit(0xDC508030u, "global_load_dword v22, v3, s[0:1] offset:48");
    g.emit(0x16000003u);
    g.emit(0xDC508034u, "global_load_dword v23, v3, s[0:1] offset:52");
    g.emit(0x17000003u);
    g.emit(0xDC508038u, "global_load_dword v24, v3, s[0:1] offset:56");
    g.emit(0x18000003u);
    g.emit(0xDC50803Cu, "global_load_dword v25, v3, s[0:1] offset:60");
    g.emit(0x19000003u);
    g.emit(0xDC508000u, "global_load_dword v26, v4, s[2:3]");
    g.emit(0x1A020004u);
    g.emit(0x68080907u, "v_add_u32 v4, v7, v4");
    g.emit(0xDC508000u, "global_load_dword v27, v4, s[2:3]");
    g.emit(0x1B020004u);
    g.emit(0x68080907u, "v_add_u32 v4, v7, v4");
    g.emit(0xDC508000u, "global_load_dword v28, v4, s[2:3]");
    g.emit(0x1C020004u);
    g.emit(0x68080907u, "v_add_u32 v4, v7, v4");
    g.emit(0xDC508000u, "global_load_dword v29, v4, s[2:3]");
    g.emit(0x1D020004u);
    g.emit(0x68080907u, "v_add_u32 v4, v7, v4");
    g.emit(0xDC508000u, "global_load_dword v30, v4, s[2:3]");
    g.emit(0x1E020004u);
    g.emit(0x68080907u, "v_add_u32 v4, v7, v4");
    g.emit(0xDC508000u, "global_load_dword v31, v4, s[2:3]");
    g.emit(0x1F020004u);
    g.emit(0x68080907u, "v_add_u32 v4, v7, v4");
    g.emit(0xDC508000u, "global_load_dword v32, v4, s[2:3]");
    g.emit(0x20020004u);
    g.emit(0x68080907u, "v_add_u32 v4, v7, v4");
    g.emit(0xDC508000u, "global_load_dword v33, v4, s[2:3]");
    g.emit(0x21020004u);
    g.emit(0x68080907u, "v_add_u32 v4, v7, v4");
    g.emit(0xDC508000u, "global_load_dword v34, v4, s[2:3]");
    g.emit(0x22020004u);
    g.emit(0x68080907u, "v_add_u32 v4, v7, v4");
    g.emit(0xDC508000u, "global_load_dword v35, v4, s[2:3]");
    g.emit(0x23020004u);
    g.emit(0x68080907u, "v_add_u32 v4, v7, v4");
    g.emit(0xDC508000u, "global_load_dword v36, v4, s[2:3]");
    g.emit(0x24020004u);
    g.emit(0x68080907u, "v_add_u32 v4, v7, v4");
    g.emit(0xDC508000u, "global_load_dword v37, v4, s[2:3]");
    g.emit(0x25020004u);
    g.emit(0x68080907u, "v_add_u32 v4, v7, v4");
    g.emit(0xDC508000u, "global_load_dword v38, v4, s[2:3]");
    g.emit(0x26020004u);
    g.emit(0x68080907u, "v_add_u32 v4, v7, v4");
    g.emit(0xDC508000u, "global_load_dword v39, v4, s[2:3]");
    g.emit(0x27020004u);
    g.emit(0x68080907u, "v_add_u32 v4, v7, v4");
    g.emit(0xDC508000u, "global_load_dword v40, v4, s[2:3]");
    g.emit(0x28020004u);
    g.emit(0x68080907u, "v_add_u32 v4, v7, v4");
    g.emit(0xDC508000u, "global_load_dword v41, v4, s[2:3]");
    g.emit(0x29020004u);
    g.emit(0x68080907u, "v_add_u32 v4, v7, v4");
    g.emit(0xBF8C0F70u, "s_waitcnt vmcnt(0)");
    g.emit(0xD1CB0001u, "v_fma_f32 v1, v10, v26, v1");
    g.emit(0x0406350Au);
    g.emit(0xD1CB0001u, "v_fma_f32 v1, v11, v27, v1");
    g.emit(0x0406370Bu);
    g.emit(0xD1CB0001u, "v_fma_f32 v1, v12, v28, v1");
    g.emit(0x0406390Cu);
    g.emit(0xD1CB0001u, "v_fma_f32 v1, v13, v29, v1");
    g.emit(0x04063B0Du);
    g.emit(0xD1CB0001u, "v_fma_f32 v1, v14, v30, v1");
    g.emit(0x04063D0Eu);
    g.emit(0xD1CB0001u, "v_fma_f32 v1, v15, v31, v1");
    g.emit(0x04063F0Fu);
    g.emit(0xD1CB0001u, "v_fma_f32 v1, v16, v32, v1");
    g.emit(0x04064110u);
    g.emit(0xD1CB0001u, "v_fma_f32 v1, v17, v33, v1");
    g.emit(0x04064311u);
    g.emit(0xD1CB0001u, "v_fma_f32 v1, v18, v34, v1");
    g.emit(0x04064512u);
    g.emit(0xD1CB0001u, "v_fma_f32 v1, v19, v35, v1");
    g.emit(0x04064713u);
    g.emit(0xD1CB0001u, "v_fma_f32 v1, v20, v36, v1");
    g.emit(0x04064914u);
    g.emit(0xD1CB0001u, "v_fma_f32 v1, v21, v37, v1");
    g.emit(0x04064B15u);
    g.emit(0xD1CB0001u, "v_fma_f32 v1, v22, v38, v1");
    g.emit(0x04064D16u);
    g.emit(0xD1CB0001u, "v_fma_f32 v1, v23, v39, v1");
    g.emit(0x04064F17u);
    g.emit(0xD1CB0001u, "v_fma_f32 v1, v24, v40, v1");
    g.emit(0x04065118u);
    g.emit(0xD1CB0001u, "v_fma_f32 v1, v25, v41, v1");
    g.emit(0x04065319u);
    g.emit(0x680606C0u, "v_add_u32 v3, 64, v3");
    g.emit(0x808B810Bu, "s_sub_u32 s11, s11, 1");
    g.emit(0xBF08800Bu, "s_cmp_gt_u32 s11, 0");
    g.branch(0xBF850000u, "s_cbranch_scc1 k8loop", "k8loop");
    g.label("ktail");
    g.emit(0xBF06800Au, "s_cmp_eq_u32 s10, 0");
    g.branch(0xBF850000u, "s_cbranch_scc1 kdone", "kdone");
    g.label("ktloop");
    g.emit(0xDC508000u, "global_load_dword v10, v3, s[0:1]");
    g.emit(0x0A000003u);
    g.emit(0xDC508000u, "global_load_dword v26, v4, s[2:3]");
    g.emit(0x1A020004u);
    g.emit(0xBF8C0F70u, "s_waitcnt vmcnt(0)");
    g.emit(0xD1CB0001u, "v_fma_f32 v1, v10, v26, v1");
    g.emit(0x0406350Au);
    g.emit(0x68060684u, "v_add_u32 v3, 4, v3");
    g.emit(0x68080907u, "v_add_u32 v4, v7, v4");
    g.emit(0x808A810Au, "s_sub_u32 s10, s10, 1");
    g.emit(0xBF08800Au, "s_cmp_gt_u32 s10, 0");
    g.branch(0xBF850000u, "s_cbranch_scc1 ktloop", "ktloop");
    g.label("kdone");
    g.emit(0x7E0A0209, "v_mov_b32 v5, s9");
    g.emit(0x10060A07, "v_mul_u32_u24 v3, s7, v5");    // r*cols
    g.emit(0x24060682, "v_lshlrev_b32 v3, 2, v3");
    g.emit(0x68060700, "v_add_u32 v3, v0, v3");
    g.emit(0xDC708000, "global_store_dword v3, v1, s[4:5]");
    g.emit(0x00040103);
    g.emit(0xBF8C0F70, "s_waitcnt vmcnt(0)");
    g.emit(0x80098109, "s_add_u32 s9, s9, 1");
    g.emit(0xBF0A0809, "s_cmp_lt_u32 s9, s8");
    g.branch(0xBF850000, "s_cbranch_scc1 rowloop", "rowloop");
    g.emit(0xBEFE01C1, "s_mov_b64 exec, -1");
    g.emit(0x680000FF, "v_add_u32 v0, 256, v0");
    g.emit(0x00000100);
    g.branch(0xBF820000, "s_branch colloop", "colloop");
    g.label("mdone");
    g.emit(0xBF810000, "s_endpgm");
    g.resolve();
}

// f64 matmul: the same row/column structure as buildMatmul with VGPR pairs
// and v_fma_f64; offsets are in bytes of doubles (lane*8, cols*8, stride 8).
// Uses v0..v10, so the caller raises PGM_RSRC1 to 12 VGPRs.
void buildMatmul64(GpuAsm& g) {
    // s[0:1]=a, s[2:3]=b, s[4:5]=c, s6=inner, s7=cols, s8=rows, s9=row counter.
    // v0 = lane*8, v1:2 = acc, v3 = a offset, v4 = b offset, v5:6 / v7:8 =
    // loaded pairs, v9 = cols*8, v10 = k left.
    for (int s = 0; s < 9; ++s) {
        static const char* notes[9] = {
            "s_mov_b32 s0, a_lo", "s_mov_b32 s1, a_hi", "s_mov_b32 s2, b_lo",
            "s_mov_b32 s3, b_hi", "s_mov_b32 s4, c_lo", "s_mov_b32 s5, c_hi",
            "s_mov_b32 s6, inner", "s_mov_b32 s7, cols", "s_mov_b32 s8, rows",
        };
        static const char* ops[9] = {"a_lo", "a_hi", "b_lo", "b_hi", "c_lo", "c_hi", "x0", "x1", "x2"};
        g.emit(0xBE8000FFu | (unsigned(s) << 16), notes[s]);
        g.mark(ops[s]);
        g.emit(0);
    }
    g.emit(0xD28C0000, "v_mbcnt_lo_u32_b32 v0, -1, 0");
    g.emit(0x000100C1);
    g.emit(0xD28D0000, "v_mbcnt_hi_u32_b32 v0, -1, v0");
    g.emit(0x000200C1);
    g.emit(0x24000083, "v_lshlrev_b32 v0, 3, v0");     // lane*8
    g.emit(0x7E120207, "v_mov_b32 v9, s7");
    g.emit(0x24121283, "v_lshlrev_b32 v9, 3, v9");     // cols*8
    // one wave walks the columns in steps of 64 (v_cmpx masks the tail)
    g.label("colloop");
    g.emit(0xD0D9007E, "v_cmpx_lt_u32 exec, v0, v9");
    g.emit(0x00021300);
    g.branch(0xBF880000, "s_cbranch_execz mdone", "mdone");
    g.emit(0xBE890080, "s_mov_b32 s9, 0");             // r = 0
    g.label("rowloop");
    g.emit(0x7E020280, "v_mov_b32 v1, 0");             // acc lo
    g.emit(0x7E040280, "v_mov_b32 v2, 0");             // acc hi
    g.emit(0x7E140206, "v_mov_b32 v10, s6");           // k left = inner
    g.emit(0x7E0A0209, "v_mov_b32 v5, s9");
    g.emit(0x10060A06, "v_mul_u32_u24 v3, s6, v5");    // r*inner
    g.emit(0x24060683, "v_lshlrev_b32 v3, 3, v3");     // a offset bytes (doubles)
    g.emit(0x7E080300, "v_mov_b32 v4, v0");            // b offset = lane*8
    g.emit(0xBF068006, "s_cmp_eq_u32 s6, 0");
    g.branch(0xBF850000, "s_cbranch_scc1 kdone", "kdone");
    g.label("kloop");
    g.emit(0xDC548000, "global_load_dwordx2 v[5:6], v3, s[0:1]");
    g.emit(0x05000003);
    g.emit(0xDC548000, "global_load_dwordx2 v[7:8], v4, s[2:3]");
    g.emit(0x07020004);
    g.emit(0xBF8C0F70, "s_waitcnt vmcnt(0)");
    g.emit(0xD1CC0001, "v_fma_f64 v[1:2], v[5:6], v[7:8], v[1:2]");
    g.emit(0x04060F05);
    g.emit(0x68060688, "v_add_u32 v3, 8, v3");
    g.emit(0x68080909, "v_add_u32 v4, v9, v4");
    g.emit(0xD135000A, "v_sub_u32 v10, v10, 1");
    g.emit(0x0001030A);
    g.emit(0x7D9A1480, "v_cmp_ne_u32 vcc, 0, v10");
    g.branch(0xBF870000, "s_cbranch_vccnz kloop", "kloop");
    g.label("kdone");
    g.emit(0x7E0A0209, "v_mov_b32 v5, s9");
    g.emit(0x10060A07, "v_mul_u32_u24 v3, s7, v5");    // r*cols
    g.emit(0x24060683, "v_lshlrev_b32 v3, 3, v3");
    g.emit(0x68060700, "v_add_u32 v3, v0, v3");
    g.emit(0xDC748000, "global_store_dwordx2 v3, v[1:2], s[4:5]");
    g.emit(0x00040103);
    g.emit(0xBF8C0F70, "s_waitcnt vmcnt(0)");
    g.emit(0x80098109, "s_add_u32 s9, s9, 1");
    g.emit(0xBF0A0809, "s_cmp_lt_u32 s9, s8");
    g.branch(0xBF850000, "s_cbranch_scc1 rowloop", "rowloop");
    g.emit(0xBEFE01C1, "s_mov_b64 exec, -1");
    g.emit(0x680000FF, "v_add_u32 v0, 512, v0");
    g.emit(0x00000200);
    g.branch(0xBF820000, "s_branch colloop", "colloop");
    g.label("mdone");
    g.emit(0xBF810000, "s_endpgm");
    g.resolve();
}

void buildWorkgroup(GpuAsm& g, const WgPlan& plan) {
    prologue(g, {"a_lo", "a_hi", "b_lo", "b_hi", "c_lo", "c_hi", "scalar"});
    g.emit(0xDC508000, "global_load_dword v1, v0, s[0:1]");
    g.emit(0x01000000);
    g.emit(0xBF8C0F70, "s_waitcnt vmcnt(0)");
    g.emit(0xD81A0000, "ds_write_b32 v0, v1");     // LDS[lane] = a[i]
    g.emit(0x00000100);
    g.emit(0xBF8CC07F, "s_waitcnt lgkmcnt(0)");
    g.emit(0xBF8A0000, "s_barrier");
    g.emit(0x20040082, "v_lshrrev_b32 v2, 2, v0"); // lane
    g.emit(0x6A0404BF, "v_sub_u32 v2, 63, v2");    // n-1-lane
    g.emit(0x24040482, "v_lshlrev_b32 v2, 2, v2");
    g.emit(0xD86C0000, "ds_read_b32 v3, v2");
    g.emit(0x03000002);
    g.emit(0xBF8CC07F, "s_waitcnt lgkmcnt(0)");
    g.emit(0xDC708000, "global_store_dword v0, v3, s[4:5]");
    g.emit(0x00040300);
    g.emit(0xBF8C0F70, "s_waitcnt vmcnt(0)");
    g.emit(0xBF810000, "s_endpgm");
}

void buildSoftmax(GpuAsm& g) {
    prologue(g, {"a_lo", "a_hi", "b_lo", "b_hi", "c_lo", "c_hi", "scalar"});
    g.emit(0x7E0C0206, "v_mov_b32 v6, s6");        // n
    g.emit(0x7E020280, "v_mov_b32 v1, 0");         // sum
    g.emit(0x7E040280, "v_mov_b32 v2, 0");         // k
    g.emit(0x7E060280, "v_mov_b32 v3, 0");         // a offset
    g.emit(0x7E0E02FF, "v_mov_b32 v7, log2(e)");
    g.emit(0x3FB8AA3B);
    g.emit(0xBF068006, "s_cmp_eq_u32 s6, 0");
    g.branch(0xBF850000, "s_cbranch_scc1 done", "done");
    g.label("kloop");
    g.emit(0xDC508000, "global_load_dword v4, v3, s[0:1]");
    g.emit(0x04000003);
    g.emit(0xBF8C0F70, "s_waitcnt vmcnt(0)");
    g.emit(0x0A0A0F04, "v_mul_f32 v5, v4, v7");
    g.emit(0x7E0A4105, "v_exp_f32 v5, v5");         // hardware exp2
    g.emit(0x02020B01, "v_add_f32 v1, v1, v5");
    g.emit(0x68060684, "v_add_u32 v3, 4, v3");
    g.emit(0x68040481, "v_add_u32 v2, 1, v2");
    g.emit(0x7D920D02, "v_cmp_lt_u32 vcc, v2, v6");
    g.branch(0xBF870000, "s_cbranch_vccnz kloop", "kloop");
    g.label("done");
    g.emit(0xDC508000, "global_load_dword v4, v0, s[0:1]");
    g.emit(0x04000000);
    g.emit(0xBF8C0F70, "s_waitcnt vmcnt(0)");
    g.emit(0x0A0A0F04, "v_mul_f32 v5, v4, v7");
    g.emit(0x7E0A4105, "v_exp_f32 v5, v5");
    g.emit(0x7E0C4501, "v_rcp_f32 v6, v1");
    g.emit(0x0A0A0D05, "v_mul_f32 v5, v5, v6");
    g.emit(0xDC708000, "global_store_dword v0, v5, s[4:5]");
    g.emit(0x00040500);
    g.emit(0xBF8C0F70, "s_waitcnt vmcnt(0)");
    g.emit(0xBF810000, "s_endpgm");
    g.resolve();
}

// The exp64 constant pool in SGPR pairs: s8:9 log2e, s10:11 -ln2, s12:13 1.0,
// s14:15..s38:39 c13..c1, s40:41 2.0. The 0xBE8000FF base and the (s << 16)
// register field are llvm-mc's s_mov_b32 encoding.
void emitExp64Consts(GpuAsm& g) {
    static const unsigned long long kConsts[] = {
        0x3FF71547652B82FEull,   // s8:9   log2e
        0xBFE62E42FEFA39EFull,   // s10:11 -ln2
        0x3FF0000000000000ull,   // s12:13 1.0 (also the polynomial's c0)
        0x3DE6124613A86D09ull,   // s14:15 c13 = 1/13!
        0x3E21EED8EFF8D898ull,   // s16:17 c12
        0x3E5AE64567F544E4ull,   // s18:19 c11
        0x3E927E4FB7789F5Cull,   // s20:21 c10
        0x3EC71DE3A556C734ull,   // s22:23 c9
        0x3EFA01A01A01A01Aull,   // s24:25 c8
        0x3F2A01A01A01A01Aull,   // s26:27 c7
        0x3F56C16C16C16C17ull,   // s28:29 c6
        0x3F81111111111111ull,   // s30:31 c5
        0x3FA5555555555555ull,   // s32:33 c4
        0x3FC5555555555555ull,   // s34:35 c3
        0x3FE0000000000000ull,   // s36:37 c2
        0x3FF0000000000000ull,   // s38:39 c1
        0x4000000000000000ull,   // s40:41 2.0
    };
    int sreg = 8;
    for (auto bits : kConsts) {
        g.emit(0xBE8000FFu | (unsigned(sreg) << 16), "s_mov_b32 sN, constant lo");
        g.emit((unsigned)(bits & 0xffffffffu));
        g.emit(0xBE8000FFu | (unsigned(sreg + 1) << 16), "s_mov_b32 sN, constant hi");
        g.emit((unsigned)(bits >> 32));
        sreg += 2;
    }
}

// Software f64 exponential, inlined into softmax64: gfx90c has no v_exp_f64.
//   exp(x) = 2^k * exp(r),  k = int(x*log2e),  r = x - k*ln2
//   exp(r) = sum_{j=0..13} r^j / j!  (Horner, |r| <= ln2 -> ~3e-15)
// Constants live in SGPR pairs: s8:9 log2e, s10:11 -ln2, s12:13 1.0,
// s14:15..s38:39 c13..c1, s40:41 2.0. Input v[7:8], output v[7:8]; it
// clobbers v9..v15.  Every opcode below is llvm-mc output for gfx90c.
void emitExp64(GpuAsm& g) {
    g.emit(0xD2810009, "v_mul_f64 v[9:10], v[7:8], s[8:9]");            // t = x*log2e
    g.emit(0x00001107);
    g.emit(0x7E1E0709, "v_cvt_i32_f64 v15, v[9:10]");                   // k
    g.emit(0x7E16090F, "v_cvt_f64_i32 v[11:12], v15");                  // kf = double(k)
    g.emit(0xD1CC0009, "v_fma_f64 v[9:10], s[10:11], v[11:12], v[7:8]"); // r = x - kf*ln2
    g.emit(0x041E160A);
    g.emit(0xD284000D, "v_ldexp_f64 v[13:14], s[12:13], v15");          // 2^k
    g.emit(0x00021E0C);
    g.emit(0x7E16020E, "v_mov_b32 v11, s14");                           // p = c13
    g.emit(0x7E18020F, "v_mov_b32 v12, s15");
    // Horner: p = p*r + c. The accumulator is the multiplicand, so each
    // coefficient is staged in v[5:6] (src2 must be a VGPR). The 0x7E0A0200
    // / 0x7E0C0200 bases are llvm-mc's v_mov_b32 v5/v6, s0 encodings.
    for (int s = 16; s <= 38; s += 2) {
        g.emit(0x7E0A0200u | (unsigned)s, "v_mov_b32 v5, sN");
        g.emit(0x7E0C0200u | (unsigned)(s + 1), "v_mov_b32 v6, sN+1");
        g.emit(0xD1CC000B, "v_fma_f64 v[11:12], v[11:12], v[9:10], v[5:6]");
        g.emit(0x0416130B);
    }
    g.emit(0x7E0A020C, "v_mov_b32 v5, s12");                             // c0 = 1.0
    g.emit(0x7E0C020D, "v_mov_b32 v6, s13");
    g.emit(0xD1CC000B, "v_fma_f64 v[11:12], v[11:12], v[9:10], v[5:6]");
    g.emit(0x0416130B);
    g.emit(0xD2810007, "v_mul_f64 v[7:8], v[11:12], v[13:14]");           // * 2^k
    g.emit(0x00021B0B);
}

// log64(x) = k*ln2 + 2z*(1 + u/3 + u^2/5 + ...), m = x with exponent 1023,
// z = (m-1)/(m+1), u = z*z, |z| <= 1/3. Constants in SGPR pairs: s8:9 -1.0,
// s10:11 1.0, s12:13 2.0, s14:15 ln2, s16:17 -1023.0, s18:19..s54:55 c0..c18
// (cj = 1/(2j+1)). Input v[1:2], output v[1:2]; clobbers v5..v15.
void emitLog64Consts(GpuAsm& g) {
    static const unsigned long long kConsts[] = {
        0xBFF0000000000000ull,   // -1.0
        0x3FF0000000000000ull,   // 1.0
        0x4000000000000000ull,   // 2.0
        0x3FE62E42FEFA39EFull,   // ln2
        0xC08FF80000000000ull,   // -1023.0
        0x3FF0000000000000ull,   // c0 = 1/1
        0x3FD5555555555555ull,   // c1 = 1/3
        0x3FC999999999999Aull,   // c2 = 1/5
        0x3FC2492492492492ull,   // c3 = 1/7
        0x3FBC71C71C71C71Cull,   // c4 = 1/9
        0x3FB745D1745D1746ull,   // c5 = 1/11
        0x3FB3B13B13B13B14ull,   // c6 = 1/13
        0x3FB1111111111111ull,   // c7 = 1/15
        0x3FAE1E1E1E1E1E1Eull,   // c8 = 1/17
        0x3FAAF286BCA1AF28ull,   // c9 = 1/19
        0x3FA8618618618618ull,   // c10 = 1/21
        0x3FA642C8590B2164ull,   // c11 = 1/23
        0x3FA47AE147AE147Bull,   // c12 = 1/25
        0x3FA2F684BDA12F68ull,   // c13 = 1/27
        0x3FA1A7B9611A7B96ull,   // c14 = 1/29
        0x3FA0842108421084ull,   // c15 = 1/31
        0x3F9F07C1F07C1F08ull,   // c16 = 1/33
        0x3F9D41D41D41D41Dull,   // c17 = 1/35
        0x3F9BACF914C1BAD0ull,   // c18 = 1/37
    };
    int sreg = 8;
    for (auto bits : kConsts) {
        g.emit(0xBE8000FFu | (unsigned(sreg) << 16), "s_mov_b32 sN, constant lo");
        g.emit((unsigned)(bits & 0xffffffffu));
        g.emit(0xBE8000FFu | (unsigned(sreg + 1) << 16), "s_mov_b32 sN, constant hi");
        g.emit((unsigned)(bits >> 32));
        sreg += 2;
    }
}

void emitLog64(GpuAsm& g) {
    g.emit(0x201E0494, "v_lshrrev_b32 v15, 20, v2");            // biased exponent
    g.emit(0x260404FF, "v_and_b32 v2, 0x800fffff, v2");
    g.emit(0x800FFFFF);
    g.emit(0x280404FF, "v_or_b32 v2, 0x3ff00000, v2");          // m in [1,2)
    g.emit(0x3FF00000);
    g.emit(0xD2800009, "v_add_f64 v[9:10], v[1:2], s[8:9]");    // num = m - 1
    g.emit(0x00001101);
    g.emit(0xD280000B, "v_add_f64 v[11:12], v[1:2], s[10:11]"); // den = m + 1
    g.emit(0x00001501);
    g.emit(0x7E1A4B0B, "v_rcp_f64 v[13:14], v[11:12]");
    g.emit(0xD281000B, "v_mul_f64 v[11:12], v[11:12], v[13:14]"); // den*q
    g.emit(0x00021B0B);
    g.emit(0xD280000B, "v_add_f64 v[11:12], -v[11:12], s[12:13]"); // 2 - den*q
    g.emit(0x2000190B);
    g.emit(0xD281000D, "v_mul_f64 v[13:14], v[13:14], v[11:12]"); // q = q*(2-den*q)
    g.emit(0x0002170D);
    g.emit(0xD2810005, "v_mul_f64 v[5:6], v[9:10], v[13:14]");   // z = num*q
    g.emit(0x00021B09);
    g.emit(0xD2810009, "v_mul_f64 v[9:10], v[5:6], v[5:6]");     // u = z*z
    g.emit(0x00020B05);
    g.emit(0x7E020236, "v_mov_b32 v1, s54");                     // p = c18
    g.emit(0x7E040237, "v_mov_b32 v2, s55");
    // Horner: p = p*u + c. The coefficient is the addend, so it is staged in
    // v[13:14]. The 0x7E1A0200 / 0x7E1C0200 bases are llvm-mc's v_mov_b32
    // v13/v14, s0 encodings; the FMA is constant (all-VGPR operands).
    for (int s = 52; s >= 18; s -= 2) {
        g.emit(0x7E1A0200u | (unsigned)s, "v_mov_b32 v13, sN");
        g.emit(0x7E1C0200u | (unsigned)(s + 1), "v_mov_b32 v14, sN+1");
        g.emit(0xD1CC0001, "v_fma_f64 v[1:2], v[1:2], v[9:10], v[13:14]");
        g.emit(0x04361301);
    }
    g.emit(0xD2810001, "v_mul_f64 v[1:2], v[5:6], v[1:2]");      // z*p
    g.emit(0x00020305);
    g.emit(0xD2800001, "v_add_f64 v[1:2], v[1:2], v[1:2]");      // 2*z*p
    g.emit(0x00020301);
    g.emit(0x7E0A090F, "v_cvt_f64_i32 v[5:6], v15");             // kf = biased exp
    g.emit(0xD2800005, "v_add_f64 v[5:6], v[5:6], s[16:17]");    // - 1023
    g.emit(0x00002105);
    g.emit(0xD1CC0001, "v_fma_f64 v[1:2], v[5:6], s[14:15], v[1:2]"); // + k*ln2
    g.emit(0x04041D05);
}

// f64 softmax: the f32 structure with a software exp64 and a Newton-corrected
// reciprocal. Uses v0..v15 and s0..s41 (PGM_RSRC1: 16 VGPRs, 48 SGPRs).
void buildSoftmax64(GpuAsm& g) {
    prologue(g, {"a_lo", "a_hi", "b_lo", "b_hi", "c_lo", "c_hi", "scalar"});
    emitExp64Consts(g);
    g.emit(0x24000081, "v_lshlrev_b32 v0, 1, v0");     // lane*4 -> lane*8
    g.emit(0x7E020280, "v_mov_b32 v1, 0");             // sum lo
    g.emit(0x7E040280, "v_mov_b32 v2, 0");             // sum hi
    g.emit(0x7E060280, "v_mov_b32 v3, 0");             // a offset
    g.emit(0xBF068006, "s_cmp_eq_u32 s6, 0");
    g.branch(0xBF850000, "s_cbranch_scc1 done", "done");
    g.label("kloop");
    g.emit(0xDC548000, "global_load_dwordx2 v[7:8], v3, s[0:1]");
    g.emit(0x07000003);
    g.emit(0xBF8C0F70, "s_waitcnt vmcnt(0)");
    emitExp64(g);
    g.emit(0xD2800001, "v_add_f64 v[1:2], v[1:2], v[7:8]");
    g.emit(0x00020F01);
    g.emit(0x68060688, "v_add_u32 v3, 8, v3");
    g.emit(0x80868106, "s_sub_u32 s6, s6, 1");
    g.emit(0xBF068006, "s_cmp_eq_u32 s6, 0");
    g.branch(0xBF840000, "s_cbranch_scc0 kloop", "kloop");
    g.label("done");
    g.emit(0xDC548000, "global_load_dwordx2 v[7:8], v0, s[0:1]");
    g.emit(0x07000000);
    g.emit(0xBF8C0F70, "s_waitcnt vmcnt(0)");
    emitExp64(g);
    // c[i] = exp(a[i]) / sum: one Newton step on the reciprocal
    g.emit(0x7E064B01, "v_rcp_f64 v[3:4], v[1:2]");
    g.emit(0xD2810005, "v_mul_f64 v[5:6], v[1:2], v[3:4]");
    g.emit(0x00020701);
    g.emit(0xD2800005, "v_add_f64 v[5:6], -v[5:6], s[12:13]");   // 1 - s*q
    g.emit(0x20001905);
    g.emit(0xD2800005, "v_add_f64 v[5:6], v[5:6], s[12:13]");    // 2 - s*q
    g.emit(0x00001905);
    g.emit(0xD2810003, "v_mul_f64 v[3:4], v[3:4], v[5:6]");      // q*(2-s*q)
    g.emit(0x00020B03);
    g.emit(0xD2810007, "v_mul_f64 v[7:8], v[7:8], v[3:4]");
    g.emit(0x00020707);
    g.emit(0xDC748000, "global_store_dwordx2 v0, v[7:8], s[4:5]");
    g.emit(0x00040700);
    g.emit(0xBF8C0F70, "s_waitcnt vmcnt(0)");
    g.emit(0xBF810000, "s_endpgm");
    g.resolve();
}

void buildReduce(GpuAsm& g, const ReducePlan& plan) {
    prologue(g, {"a_lo", "a_hi", "b_lo", "b_hi", "c_lo", "c_hi", "scalar"});
    if (plan.op == 2) {
        g.emit(0x7E0202FF, "v_mov_b32 v1, 0xff800000"); // acc = -inf for max
        g.emit(0xFF800000);
    } else {
        g.emit(0x7E020280, "v_mov_b32 v1, 0");         // acc
    }
    g.emit(0x7E060280, "v_mov_b32 v3, 0");         // a offset
    if (plan.usesB)
        g.emit(0x7E080280, "v_mov_b32 v4, 0");     // b offset
    g.emit(0x7E0E0206, "v_mov_b32 v7, s6");        // n
    g.emit(0xBF068006, "s_cmp_eq_u32 s6, 0");
    g.branch(0xBF850000, "s_cbranch_scc1 done", "done");
    g.label("kloop");
    g.emit(0xDC508000, "global_load_dword v5, v3, s[0:1]");
    g.emit(0x05000003);
    if (plan.usesB) {
        g.emit(0xDC508000, "global_load_dword v6, v4, s[2:3]");
        g.emit(0x06020004);
    }
    g.emit(0xBF8C0F70, "s_waitcnt vmcnt(0)");
    if (plan.usesB) {
        g.emit(0xD1CB0001, "v_fma_f32 v1, v5, v6, v1");
        g.emit(0x04060D05);
    } else if (plan.op == 2) {
        g.emit(0x16020B01, "v_max_f32 v1, v1, v5");
    } else {
        g.emit(0x02020B01, "v_add_f32 v1, v1, v5");
    }
    g.emit(0x68060684, "v_add_u32 v3, 4, v3");
    if (plan.usesB)
        g.emit(0x68080884, "v_add_u32 v4, 4, v4");
    g.emit(0xD1350007, "v_sub_u32 v7, v7, 1");
    g.emit(0x00010307);
    g.emit(0x7D9A0E80, "v_cmp_ne_u32 vcc, 0, v7");
    g.branch(0xBF870000, "s_cbranch_vccnz kloop", "kloop");
    g.label("done");
    if (plan.op == 3) {
        g.emit(0x7E040206, "v_mov_b32 v2, s6");        // n
        g.emit(0x7E040D02, "v_cvt_f32_u32 v2, v2");
        g.emit(0x7E044502, "v_rcp_f32 v2, v2");
        g.emit(0x0A020501, "v_mul_f32 v1, v1, v2");    // sum / n
    }
    g.emit(0x7E000280, "v_mov_b32 v0, 0");
    g.emit(0xDC708000, "global_store_dword v0, v1, s[4:5]");
    g.emit(0x00040100);
    g.emit(0xBF8C0F70, "s_waitcnt vmcnt(0)");
    g.emit(0xBF810000, "s_endpgm");
    g.resolve();
}

// f64 reduction: one double accumulator, dwordx2 loads, 8-byte stride.
// n lives in s6 and is decremented in place, so the whole kernel fits in
// 9 VGPRs (the caller raises PGM_RSRC1 to 12 for these kinds).
void buildReduce64(GpuAsm& g, const ReducePlan& plan) {
    prologue(g, {"a_lo", "a_hi", "b_lo", "b_hi", "c_lo", "c_hi", "scalar"});
    g.emit(0x7E000280, "v_mov_b32 v0, 0");          // store offset
    g.emit(0x7E020280, "v_mov_b32 v1, 0");          // acc lo
    if (plan.op == 2) {
        g.emit(0x7E0402FF, "v_mov_b32 v2, 0xfff00000"); // acc hi = -inf for max
        g.emit(0xFFF00000);
    } else {
        g.emit(0x7E040280, "v_mov_b32 v2, 0");      // acc hi
    }
    if (plan.op == 3)
        g.emit(0xBE870006, "s_mov_b32 s7, s6");     // keep n for the mean
    g.emit(0x7E060280, "v_mov_b32 v3, 0");          // a offset
    if (plan.usesB)
        g.emit(0x7E080280, "v_mov_b32 v4, 0");      // b offset
    g.emit(0xBF068006, "s_cmp_eq_u32 s6, 0");
    g.branch(0xBF850000, "s_cbranch_scc1 done", "done");
    g.label("kloop");
    g.emit(0xDC548000, "global_load_dwordx2 v[5:6], v3, s[0:1]");
    g.emit(0x05000003);
    if (plan.usesB) {
        g.emit(0xDC548000, "global_load_dwordx2 v[7:8], v4, s[2:3]");
        g.emit(0x07020004);
    }
    g.emit(0xBF8C0F70, "s_waitcnt vmcnt(0)");
    if (plan.usesB) {
        g.emit(0xD1CC0001, "v_fma_f64 v[1:2], v[5:6], v[7:8], v[1:2]");
        g.emit(0x04060F05);
    } else if (plan.op == 2) {
        g.emit(0xD2830001, "v_max_f64 v[1:2], v[1:2], v[5:6]");
        g.emit(0x00020B01);
    } else {
        g.emit(0xD2800001, "v_add_f64 v[1:2], v[1:2], v[5:6]");
        g.emit(0x00020B01);
    }
    g.emit(0x68060688, "v_add_u32 v3, 8, v3");
    if (plan.usesB)
        g.emit(0x68080888, "v_add_u32 v4, 8, v4");
    g.emit(0x80868106, "s_sub_u32 s6, s6, 1");
    g.emit(0xBF068006, "s_cmp_eq_u32 s6, 0");
    g.branch(0xBF840000, "s_cbranch_scc0 kloop", "kloop");
    g.label("done");
    if (plan.op == 3) {
        // mean = sum / n. v_rcp_f64 is approximate, so Newton-correct it once:
        // r1 = r0 * (2 - n*r0), then sum * r1.
        g.emit(0x7E062C07, "v_cvt_f64_u32 v[3:4], s7");  // n
        g.emit(0x7E0A4B03, "v_rcp_f64 v[5:6], v[3:4]");  // r0
        g.emit(0x7E0E0280, "v_mov_b32 v7, 0");
        g.emit(0x7E1002F4, "v_mov_b32 v8, 2.0");         // 0x40000000
        g.emit(0xD1CC0007, "v_fma_f64 v[7:8], -v[3:4], v[5:6], v[7:8]"); // 2 - n*r0
        g.emit(0x241E0B03);
        g.emit(0xD2810005, "v_mul_f64 v[5:6], v[5:6], v[7:8]");         // r1
        g.emit(0x00020F05);
        g.emit(0xD2810001, "v_mul_f64 v[1:2], v[1:2], v[5:6]");         // sum * r1
        g.emit(0x00020B01);
    }
    g.emit(0xDC748000, "global_store_dwordx2 v0, v[1:2], s[4:5]");
    g.emit(0x00040100);
    g.emit(0xBF8C0F70, "s_waitcnt vmcnt(0)");
    g.emit(0xBF810000, "s_endpgm");
    g.resolve();
}

} // namespace

std::string emit_gpu_kernels(Program& prog) {
    std::ostringstream out;
    bool header = false;
    auto emitFunc = [&](const std::string& name, GpuAsm& g, int ldsDwords = 0) {
        if (!header) {
            out << "` Addresses (lo/hi dwords) and scalar operands for lowered kernels.\n";
            out << "class IsaAddr():\n";
            out << "    Public int a_lo = 0\n";
            out << "    Public int a_hi = 0\n";
            out << "    Public int b_lo = 0\n";
            out << "    Public int b_hi = 0\n";
            out << "    Public int c_lo = 0\n";
            out << "    Public int c_hi = 0\n";
            out << "    Public int scalar = 0\n";
            out << "    Public int x0 = 0\n";
            out << "    Public int x1 = 0\n";
            out << "    Public int x2 = 0\n";
            out << "\n";
            header = true;
        }
        out << "` generated from $kernel " << name << " by `ijr-compile --emit-gpu` - do not edit.\n";
        out << "` GCN ISA (gfx9, wave64).\n";
        out << "func Isa_" << name << "(IsaAddr(at)) -> array[int]:\n";
        out << "    array[int] shader = [";
        for (size_t i = 0; i < g.w.size(); ++i) {
            if (i) out << ", ";
            long long v = (long long)(int)(unsigned)g.w[i].v;
            if (g.w[i].v == 0) out << "0";
            else out << v;
        }
        out << "]\n";
        for (auto& p : g.patches)
            out << "    shader[" << p.second << "] = at." << p.first << "\n";
        out << "    return shader\n";
        for (auto& w : g.w)
            if (w.note && w.note[0] && w.v != 0)
                out << "` " << w.note << "\n";
        if (ldsDwords > 0) {
            out << "` workgroup-shared memory (LDS) used by this kernel, in dwords.\n";
            out << "func IsaLds_" << name << "() -> int:\n";
            out << "    return " << ldsDwords << "\n";
        }
    };
    for (auto& f : prog.free_funcs) {
        bool kernel = false;
        for (auto& d : f->decorators)
            if (d == "kernel") kernel = true;
        if (!kernel) continue;
        GpuPlan plan;
        GpuAsm g;
        if (matchKernel(*f, plan)) {
            buildElementwise(g, plan);
            emitFunc(f->name, g);
        } else if (matchKernel64(*f, plan)) {
            buildElementwise64(g, plan);
            emitFunc(f->name, g);
        } else if (matchMatmul(*f)) {
            buildMatmul(g);
            emitFunc(f->name, g, 1280);   // A 256 + B 1024 LDS dwords for the tiled path
        } else if (matchMatmul64(*f)) {
            buildMatmul64(g);
            emitFunc(f->name, g);
        } else if (SoftmaxPlan sp; matchSoftmax(*f, sp)) {
            buildSoftmax(g);
            emitFunc(f->name, g);
        } else if (SoftmaxPlan sp; matchSoftmax64(*f, sp)) {
            buildSoftmax64(g);
            emitFunc(f->name, g);
        } else if (ReducePlan rp; matchReduce(*f, rp)) {
            buildReduce(g, rp);
            emitFunc(f->name, g);
        } else if (ReducePlan rp; matchReduce64(*f, rp)) {
            buildReduce64(g, rp);
            emitFunc(f->name, g);
        } else if (WgPlan wg; matchWorkgroup(*f, wg)) {
            buildWorkgroup(g, wg);
            emitFunc(f->name, g, wg.tileDwords);
        } else {
            out << "` $kernel " << f->name << ": no GPU lowering yet\n";
        }
    }
    return out.str();
}

} // namespace Ijr
