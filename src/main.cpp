#include "lexer/lexer.hpp"
#include "parser/parser.hpp"
#include "sema/sema.hpp"
#include "codegen/codegen.hpp"
#include "module/module.hpp"
#include "qt/qtproject.hpp"
#include "interp/interp.hpp"
#include "interp/kernel.hpp"
#include "diag.hpp"
#include <fstream>
#include <iostream>
#include <sstream>
#include <cstdlib>
#include <cstdio>
#include <cstdint>
#include <string>
#include <vector>
#include <chrono>
#include <unistd.h>

namespace {

std::string dir_of(const std::string& fname) {
    size_t slash = fname.find_last_of('/');
    return (slash == std::string::npos) ? "" : fname.substr(0, slash);
}

std::string base_name(const std::string& path) {
    size_t slash = path.find_last_of('/');
    return (slash == std::string::npos) ? path : path.substr(slash + 1);
}

std::string strip_ext(const std::string& name) {
    size_t dot = name.find_last_of('.');
    return (dot == std::string::npos) ? name : name.substr(0, dot);
}

// Quote a path for safe interpolation into a /bin/sh command line.
std::string shell_quote(const std::string& s) {
    std::string r = "'";
    for (char c : s) {
        if (c == '\'') r += "'\\''";
        else r += c;
    }
    r += "'";
    return r;
}

// FNV-1a 64-bit hash, used to key the on-disk compile cache.
uint64_t fnv1a(const std::string& s) {
    uint64_t h = 1469598103934665603ULL;
    for (unsigned char c : s) { h ^= c; h *= 1099511628211ULL; }
    return h;
}

std::string hex64(uint64_t v) {
    char buf[17];
    std::snprintf(buf, sizeof buf, "%016llx", (unsigned long long)v);
    return buf;
}

bool file_exists(const std::string& p) {
    return ::access(p.c_str(), F_OK) == 0;
}

// Where cached binaries live. Kept out of the project tree so builds stay clean.
std::string cache_root() {
    const char* xdg = std::getenv("XDG_CACHE_HOME");
    if (xdg && *xdg) return std::string(xdg) + "/ijr";
    const char* home = std::getenv("HOME");
    if (home && *home) return std::string(home) + "/.cache/ijr";
    return "/tmp/ijr-cache";
}

std::string emit_cpp(Ijr::Program& prog, const std::string& source_dir, const std::string& simd_sdk, bool qml_bridge = false,
                     const std::vector<std::string>& module_paths = {},
                     std::vector<Ijr::ResolvedImport>* resolved_out = nullptr) {
    Ijr::ModuleResolver mr;
    mr.resolve(prog, source_dir, module_paths);
    std::vector<std::string> includes;
    std::vector<std::string> quoted_includes;
    std::vector<std::string> declarations;
    for (auto& r : mr.resolved()) {
        if (r.is_include) {
            // r.target is "#include <...>"; keep exactly what the resolver chose
            // (so extensions like <h> -> stdio.h are preserved).
            size_t a = r.target.find('<');
            size_t b = r.target.find('>');
            if (a != std::string::npos && b != std::string::npos && b > a)
                includes.push_back(r.target.substr(a + 1, b - a - 1));
        } else if (r.root == Ijr::ImportRoot::Ext) {
            // ext:: binding: a .ijrh C++ header included with quotes. Make it
            // relative to the source dir so -iquote <source_dir> finds it.
            std::string p = r.target;
            if (!source_dir.empty() && p.rfind(source_dir + "/", 0) == 0)
                p = p.substr(source_dir.size() + 1);
            quoted_includes.push_back(p);
        } else if (r.is_native()) {
            // Native source (asm/rust/zig/d/go): pull its exported C ABI
            // signatures into the generated C++ as extern "C" declarations.
            std::string d = Ijr::native_declarations(r.language, r.target);
            if (!d.empty()) declarations.push_back(d);
        }
    }
    Ijr::CodeGen cg;
    cg.set_preamble_includes(includes);
    cg.set_preamble_quoted_includes(quoted_includes);
    cg.set_preamble_declarations(declarations);
    cg.set_simd_sdk(simd_sdk);
    cg.set_qml_bridge(qml_bridge);
    if (resolved_out) *resolved_out = mr.resolved();
    return cg.emit(prog);
}

// Compile every imported native source into an object/archive that the g++
// link step can consume. Returns false on a build failure. When a language's
// compiler is missing the declarations are still emitted; the user can build
// the object themselves and pass it with --link.
bool build_native_objects(const std::vector<Ijr::ResolvedImport>& resolved,
                          const std::string& obj_dir, const std::string& key,
                          std::vector<std::string>& objects) {
    int n = 0;
    for (auto& r : resolved) {
        if (!r.is_native()) continue;
        std::string ext = (r.language == "go") ? ".a" : ".o";
        std::string obj = obj_dir + "/" + key + "_" + std::to_string(n++) + ext;
        std::string cmd = Ijr::native_build_command(r.language, r.target, obj);
        if (cmd.empty()) {
            std::cerr << "[ijr-compile] warning: no compiler for " << r.language
                      << " import " << r.target << "; declarations kept, build the object yourself\n";
            continue;
        }
        if (std::system(cmd.c_str()) != 0) {
            std::cerr << "[ijr-compile] " << r.language << " compilation failed: " << cmd << "\n";
            return false;
        }
        objects.push_back(obj);
    }
    return true;
}

// Transpile already-merged prog to C++, compile with ASan+UBSan, run it, and
// report. Returns the run's exit code (0 on success).
int run_sanitized(Ijr::Program& prog, const std::string& tag, const std::string& source_dir,
                  const std::vector<std::string>& link_flags = {},
                  const std::vector<std::string>& module_paths = {}) {
    std::vector<Ijr::ResolvedImport> resolved;
    std::string cpp = emit_cpp(prog, source_dir, "", false, module_paths, &resolved);

    // Per-process names: two concurrent runs must never clobber each other.
    std::string uniq = std::to_string((long)::getpid());
    std::string src = "/tmp/ijr_" + tag + "_" + uniq + ".cpp";
    std::string bin = "/tmp/ijr_" + tag + "_" + uniq + "_bin";
    {
        std::ofstream o(src);
        o << cpp;
    }
    std::string objdir = "/tmp/ijr_" + tag + "_native_" + uniq;
    int mkdir_rc = std::system(("mkdir -p " + shell_quote(objdir)).c_str());
    (void)mkdir_rc;
    std::vector<std::string> objects;
    if (!build_native_objects(resolved, objdir, tag, objects)) return 2;
    std::string objs;
    for (auto& o : objects) objs += " " + shell_quote(o);
    std::string linkflags;
    for (auto& x : link_flags) linkflags += " " + x;
    // C++20 is only needed for the await coroutine transform; everything
    // else stays C++17 (the language's target).
    std::string cc = std::string("g++ ") + (prog.uses_await ? "-std=c++20" : "-std=c++17") + " -g -O1 "
                     "-fsanitize=address,undefined,leak "
                     "-fno-sanitize-recover=all -fno-omit-frame-pointer "
                     "-D_GLIBCXX_ASSERTIONS -D_GLIBCXX_DEBUG -fstack-protector-all "
                     + (source_dir.empty() ? std::string() : "-iquote " + shell_quote(source_dir) + " ")
                     + shell_quote(src) + objs + " -o " + shell_quote(bin) + linkflags;
    if (std::system(cc.c_str()) != 0) {
        std::cerr << "[" << tag << "-error] compile failed\n";
        return 2;
    }
    std::cerr << "[" << tag << "-error] running under ASan+UBSan...\n";
    int rc = std::system(bin.c_str());
    std::cout << "[" << tag << "-error] exit code: " << (rc >> 8) << "\n";
    return (rc >> 8);
}

struct CompileOpts {
    std::string output;   // empty -> derive from source name
    int  opt       = 2;   // -O level for the produced binary
    bool native    = false;
    bool debug     = false;
    bool no_cache  = false;
    bool keep_cpp  = false;
    std::string simd_sdk;  // --simd-sdk target (amd, intel, riscv, arm, none)
    std::vector<std::string> module_paths; // --module-path <dir> (extra Ijr module roots)
    std::vector<std::string> extra_cc; // raw flags forwarded to g++ (-Xcc <flag>)
    std::vector<std::string> link_flags; // flags appended after the source (--link <flag>, e.g. -lvulkan)
    // ---- native Qt support ----
    bool qt_project = false;   // --qt-project (any Qt project mode)
    bool qt_inbuilt = false;   // --inbuilt-qt: build with an installed Qt
    bool qt_outbuild = false;  // --outbuild-qt: only emit the project
    bool qt_debug = false;     // --debug (Debug) vs --release
    bool qt_console = false;   // QCoreApplication instead of QApplication
    bool qt_qml = false;       // Qt Quick (QML) instead of widgets
    bool cmake_mode = false;   // --cmake: emit a CMake project instead of building
    std::string qt_folder;     // --qt-folder <Qt installation root>
    std::string qt_version;    // --qt-version 5|6 (default: auto)
    std::string qt_name;       // --qt-name <project name> (default: output stem)
};

// Native code generation: emit C++, invoke g++ (with caching), leave a binary.
int do_compile(const std::string& fname, const std::string& source_dir,
               Ijr::Program& prog, const CompileOpts& o) {
    using clock = std::chrono::steady_clock;
    auto t0 = clock::now();

    std::vector<Ijr::ResolvedImport> resolved;
    std::string cpp = emit_cpp(prog, source_dir, o.simd_sdk, o.qt_qml, o.module_paths, &resolved);
    std::string out = o.output.empty() ? strip_ext(base_name(fname)) : o.output;

    // ---- native Qt project modes ----
    if (o.qt_project) {
        Ijr::QtProjectOpts qo;
        qo.name       = o.qt_name.empty() ? strip_ext(base_name(fname)) : o.qt_name;
        qo.cpp        = cpp;
        qo.qt_folder  = o.qt_folder;
        qo.qt_version = o.qt_version;
        qo.simd_sdk   = o.simd_sdk;
        qo.debug      = o.qt_debug;
        qo.console    = o.qt_console;
        qo.qml        = o.qt_qml;
        qo.cpp20      = prog.uses_await;

        if (o.qt_outbuild) {
            // Emit the project only: C++/headers/CMakeLists for Qt Creator.
            qo.project_dir = o.output.empty() ? out + "_qt" : o.output;
            Ijr::write_qt_project(qo);
            std::cout << "[ijr-compile] Qt project written to " << qo.project_dir
                      << "  (open CMakeLists.txt in Qt Creator)\n";
            return 0;
        }

        // Inbuilt: write into the cache, configure + build with the installed
        // Qt (--qt-folder), then copy the binary to the output path.
        std::string cacheDir = cache_root();
        qo.project_dir = cacheDir + "/qt_" + qo.name + "_" + hex64(fnv1a(cpp)).substr(0, 8);
        Ijr::write_qt_project(qo);
        std::string bin = Ijr::build_qt_project(qo, qo.project_dir + "/build");
        if (bin.empty()) return 2;
        if (std::system(("cp -p " + shell_quote(bin) + " " + shell_quote(out)).c_str()) != 0) {
            std::cerr << "[ijr-compile] cannot copy the Qt binary to " << out << "\n";
            return 2;
        }
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(clock::now() - t0).count();
        std::cout << "[ijr-compile] " << fname << " -> " << out
                  << "  (Qt inbuilt " << (o.qt_debug ? "Debug" : "Release") << ", " << ms << " ms)\n";
        return 0;
    }

    // ---- plain CMake project: emit CMakeLists + the generated C++ ----
    if (o.cmake_mode) {
        std::string dir  = o.output.empty() ? out + "_cmake" : o.output;
        std::string pname = strip_ext(base_name(fname));
        std::system(("mkdir -p " + shell_quote(dir)).c_str());
        { std::ofstream of(dir + "/main.cpp"); of << cpp; }
        { std::ofstream of(dir + "/CMakeLists.txt");
          of << "cmake_minimum_required(VERSION 3.16)\n"
                "project(" << pname << " LANGUAGES CXX)\n\n"
                "set(CMAKE_CXX_STANDARD " << (prog.uses_await ? 20 : 17) << ")\n"
                "set(CMAKE_CXX_STANDARD_REQUIRED ON)\n"
                "add_compile_options(-fwrapv)\n\n"
                "add_executable(" << pname << " main.cpp)\n"; }
        { std::ofstream of(dir + "/README.md");
          of << "# " << pname << " - CMake project generated by Ijr++\n\n"
                "    cmake -S . -B build\n"
                "    cmake --build build -j\n"; }
        std::cout << "[ijr-compile] CMake project written to " << dir << "\n";
        return 0;
    }

    // -fwrapv: int overflow wraps two's-complement, as the language promises
    // (LANG.md) and the interpreter implements - not C++ UB.
    std::string flags = std::string("g++ ") +
        (prog.uses_await ? "-std=c++20" : "-std=c++17") + " -pipe -fwrapv";
    // Quoted includes are written relative to the .ijr source, but the
    // generated C++ is compiled from the cache directory: search the source
    // directory for include "..." (and only for quoted includes).
    if (!source_dir.empty()) flags += " -iquote " + shell_quote(source_dir);
    if (o.debug) flags += " -O0 -g";
    else         flags += " -O" + std::to_string(o.opt) + " -DNDEBUG";
    if (o.native) flags += " -march=native";
    // The SIMD SDK selects the matching ISA for the host architecture.
    if (o.simd_sdk == "intel" || o.simd_sdk == "amd") {
#if defined(__x86_64__) || defined(__i386__)
        flags += " -mavx2";
#endif
    }
    for (auto& x : o.extra_cc) flags += " " + x;   // user flags forwarded to g++

    std::string linkflags;
    for (auto& x : o.link_flags) linkflags += " " + x;

    // Native sources are part of the build: their contents are part of the
    // cache key so editing a .rs/.s file rebuilds the binary.
    std::string native_key;
    for (auto& r : resolved) {
        if (!r.is_native()) continue;
        native_key += r.language + ":" + r.target + "\n";
        std::ifstream ni(r.target);
        if (ni) { std::stringstream ns; ns << ni.rdbuf(); native_key += ns.str() + "\n"; }
    }

    std::string cacheDir = cache_root();
    std::string key      = hex64(fnv1a(cpp + "\n" + flags + "\n" + linkflags + "\n" + native_key));
    std::string cacheBin = cacheDir + "/" + key + ".bin";

    auto report = [&](const char* how) {
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(clock::now() - t0).count();
        std::cout << "[ijr-compile] " << fname << " -> " << out
                  << "  (" << how << ", " << ms << " ms)\n";
    };

    // Fast path: a binary for this exact output already exists.
    if (!o.no_cache && file_exists(cacheBin)) {
        if (std::system(("cp -p " + shell_quote(cacheBin) + " " + shell_quote(out)).c_str()) == 0) {
            report("cache hit");
            return 0;
        }
    }

    if (std::system(("mkdir -p " + shell_quote(cacheDir)).c_str()) != 0) {
        std::cerr << "[ijr-compile] cannot create cache dir " << cacheDir << "\n";
        return 2;
    }
    std::string src = cacheDir + "/" + key + ".cpp";
    {
        std::ofstream of(src);
        if (!of) { std::cerr << "[ijr-compile] cannot write " << src << "\n"; return 2; }
        of << cpp;
    }

    std::vector<std::string> objects;
    if (!build_native_objects(resolved, cacheDir, key, objects)) {
        std::remove(src.c_str());
        return 2;
    }
    std::string objs;
    for (auto& x : objects) objs += " " + shell_quote(x);

    // Compile to a unique temp name, then atomically move into the cache so
    // concurrent compiles of the same key cannot corrupt each other.
    std::string tmpBin = cacheBin + ".tmp." + std::to_string((long)::getpid());
    std::string target = o.no_cache ? out : tmpBin;
    std::string cmd = flags + " " + shell_quote(src) + objs + " -o " + shell_quote(target) + linkflags;
    if (std::system(cmd.c_str()) != 0) {
        std::cerr << "[ijr-compile] C++ compilation failed\n";
        std::remove(src.c_str());
        return 2;
    }

    if (!o.no_cache) {
        std::rename(tmpBin.c_str(), cacheBin.c_str());
        if (std::system(("cp -p " + shell_quote(cacheBin) + " " + shell_quote(out)).c_str()) != 0) {
            std::cerr << "[ijr-compile] cannot copy binary to " << out << "\n";
            return 2;
        }
    }

    if (!o.keep_cpp) std::remove(src.c_str());
    else             std::cout << "[ijr-compile] kept " << src << "\n";

    std::string how = o.debug ? "debug"
                    : ("-O" + std::to_string(o.opt) + (o.native ? " -march=native" : "")
                       + (o.no_cache ? " no-cache" : ""));
    report(how.c_str());
    return 0;
}

// Read, lex and parse one Ijr source file into a Program.
std::unique_ptr<Ijr::Program> parse_file(const std::string& fname) {
    std::ifstream in(fname);
    if (!in) throw std::runtime_error("cannot open " + fname);
    std::stringstream ss; ss << in.rdbuf();
    Lexer lex(ss.str());
    auto toks = lex.tokenize();
    Parser p(std::move(toks));
    return p.parse_program();
}

// Print a structured error: message, location, the offending source line with
// a caret, and a hint. Beginner-friendly message + precise detail for experts.
void print_diagnostic(const std::string& fname, const Ijr::Diagnostic& e) {
    std::cerr << "error: " << e.what() << "\n";
    if (e.line > 0) {
        std::cerr << "  --> " << (fname.empty() ? "<input>" : fname)
                  << ":" << e.line << ":" << e.col << "\n";
        std::ifstream in(fname);
        std::string ln; int n = 1;
        while (in && std::getline(in, ln)) {
            if (n == e.line) {
                std::string shown;
                for (char ch : ln) shown += (ch == '\t' ? ' ' : ch);
                int caret = 0, col = 0;
                for (char ch : ln) { if (col >= e.col - 1) break; caret += (ch == '\t' ? 4 : 1); ++col; }
                std::string num = std::to_string(n);
                std::string pad(num.size(), ' ');
                std::cerr << pad << " |\n";
                std::cerr << num << " | " << shown << "\n";
                std::cerr << pad << " | " << std::string(caret, ' ') << "^\n";
                break;
            }
            ++n;
        }
    }
    if (!e.hint.empty()) std::cerr << "  = hint: " << e.hint << "\n";
}

} // namespace

void print_usage() {
    std::cout <<
        "usage: ijr-parse  [--dump-ast|--check|--emit-cpp|--resolve|--internal-error|--external-error] <file.ijr>\n"
        "       ijr-interpreter [--run] <file.ijr> [args...]   run without g++ (fast debugging)\n"
        "       ijr-interpreter --repl                        interactive interpreter\n"
        "       ijr-interpreter --kernel                      notebook kernel (stdin/stdout protocol)\n"
        "       ijr-compile compile <input.ijr> [--internal-error] [-o out] [-O0..-O3] [--native] [--debug] [--fast] [--no-cache] [--keep-cpp] [-Xcc <g++ flag>] [--link <linker flag>] [--simd-sdk <amd|intel|riscv|arm|none>] [--module-path <dir>]\n"
        "       ijr-compile compile <input.ijr> --qt-project [--inbuilt-qt|--outbuild-qt] [--qt-folder <Qt dir>] [--qt-version 5|6] [--qt-name <name>] [--qt-console] [--qt-qml] [--release|--debug] [-o out]\n"
        "       ijr-compile compile <input.ijr> --cmake [-o dir]   emit a CMake project instead of building\n"
        "       ijr-compile test    <input.ijr> <test.rsijr> [--internal-error] [--external-error]\n"
        "       --version / -V   print the version\n";
}

int main(int argc, char** argv) {
    enum class Action { Parse, DumpAst, Check, EmitCpp, Resolve, Compile, Test, Run, Repl, Kernel, EmitGpu };

    std::string invoked = base_name(argc > 0 ? argv[0] : "ijr-parse");
    bool compile_tool = (invoked == "ijr-compile");
    bool interpreter_tool = (invoked == "ijr-interpreter");

    std::vector<std::string> args(argv + 1, argv + argc);
    for (auto& a : args) {
        if (a == "--version" || a == "-V") {
#ifndef IJR_VERSION
#define IJR_VERSION "0.0.0"
#endif
            std::cout << "ijr++ " << IJR_VERSION << " (ijr-parse / ijr-compile / ijr-interpreter)\n";
            return 0;
        }
        if (a == "--help" || a == "-h") {
            print_usage();
            return 0;
        }
    }

    Action action = compile_tool ? Action::Compile : Action::Parse;
    if (interpreter_tool) action = Action::Run;
    bool want_internal = false, want_external = false;
    CompileOpts copts;
    std::vector<std::string> files;

    size_t i = 0;
    // ijr-compile subcommands: compile | test
    if (compile_tool && i < args.size()) {
        if (args[i] == "compile")      { action = Action::Compile; ++i; }
        else if (args[i] == "test")    { action = Action::Test;    ++i; }
    }
    // ijr-parse legacy mode selector
    if (!compile_tool && i < args.size()) {
        const std::string& a = args[i];
        if      (a == "--dump-ast")       { action = Action::DumpAst; ++i; }
        else if (a == "--check")          { action = Action::Check;   ++i; }
        else if (a == "--emit-cpp")       { action = Action::EmitCpp; ++i; }
        else if (a == "--resolve")        { action = Action::Resolve; ++i; }
        else if (a == "--compile")        { action = Action::Compile; ++i; }
        else if (a == "--internal-error") { want_internal = true;     ++i; }
        else if (a == "--external-error") { want_external = true;     ++i; }
    }
    for (; i < args.size(); ++i) {
        const std::string& a = args[i];
        if (a == "--internal-error") want_internal = true;
        else if (a == "--external-error") want_external = true;
        else if (a == "--run")       action = Action::Run;
        else if (a == "--repl")      action = Action::Repl;
        else if (a == "--kernel")    action = Action::Kernel;
        else if (a == "--check")      action = Action::Check;
        else if (a == "--dump-ast")   action = Action::DumpAst;
        else if (a == "--emit-cpp")   action = Action::EmitCpp;
        else if (a == "--emit-gpu")   action = Action::EmitGpu;
        else if (a == "--resolve")    action = Action::Resolve;
        else if (a == "-o") {
            if (i + 1 >= args.size()) { std::cerr << "-o needs an argument\n"; return 1; }
            copts.output = args[++i];
        } else if (a.size() == 3 && a[0] == '-' && a[1] == 'O' && a[2] >= '0' && a[2] <= '3') {
            copts.opt = a[2] - '0';
        } else if (a == "--native")   copts.native = true;
        else if (a == "--debug")    { copts.debug = true; copts.qt_debug = true; }
        else if (a == "--release")  copts.qt_debug = false;
        else if (a == "--no-cache")  copts.no_cache = true;
        else if (a == "--keep-cpp")  copts.keep_cpp = true;
        else if (a == "--fast")      { copts.opt = 3; copts.native = true; }
        else if (a == "-Xcc") {
            if (i + 1 >= args.size()) { std::cerr << "-Xcc needs an argument\n"; return 1; }
            copts.extra_cc.push_back(args[++i]);
        }
        else if (a == "--link") {
            if (i + 1 >= args.size()) { std::cerr << "--link needs an argument\n"; return 1; }
            copts.link_flags.push_back(args[++i]);
        }
        else if (a == "--module-path") {
            if (i + 1 >= args.size()) { std::cerr << "--module-path needs an argument\n"; return 1; }
            copts.module_paths.push_back(args[++i]);
        }
        else if (a == "--simd-sdk") {
            if (i + 1 >= args.size()) { std::cerr << "--simd-sdk needs an argument\n"; return 1; }
            std::string v = args[++i];
            if (v != "amd" && v != "intel" && v != "riscv" && v != "arm" && v != "none") {
                std::cerr << "unknown SIMD SDK '" << v << "' (expected amd, intel, riscv, arm or none)\n";
                return 1;
            }
            copts.simd_sdk = v;
        }
        else if (a == "--qt-project")  copts.qt_project = true;
        else if (a == "--inbuilt-qt")  { copts.qt_project = true; copts.qt_inbuilt = true; }
        else if (a == "--outbuild-qt") { copts.qt_project = true; copts.qt_outbuild = true; }
        else if (a == "--qt-console")  copts.qt_console = true;
        else if (a == "--qt-qml")     { copts.qt_project = true; copts.qt_qml = true; }
        else if (a == "--cmake")       copts.cmake_mode = true;
        else if (a == "--qt-folder") {
            if (i + 1 >= args.size()) { std::cerr << "--qt-folder needs an argument\n"; return 1; }
            copts.qt_folder = args[++i];
        }
        else if (a == "--qt-version") {
            if (i + 1 >= args.size()) { std::cerr << "--qt-version needs an argument\n"; return 1; }
            std::string v = args[++i];
            if (v != "5" && v != "6") { std::cerr << "--qt-version must be 5 or 6\n"; return 1; }
            copts.qt_version = v;
        }
        else if (a == "--qt-name") {
            if (i + 1 >= args.size()) { std::cerr << "--qt-name needs an argument\n"; return 1; }
            copts.qt_name = args[++i];
        }
        else if (!a.empty() && a[0] == '-') { std::cerr << "unknown option " << a << "\n"; return 1; }
        else files.push_back(a);
    }

    if (action == Action::Kernel) {
        Ijr::Program empty;
        Ijr::Kernel kernel(empty, copts.module_paths);
        return kernel.serve();
    }

    if (action == Action::Repl || (action == Action::Run && files.empty())) {
        Ijr::Program empty;
        Ijr::Interpreter interp;
        interp.setSourceName("<repl>");
        // Imports typed into the REPL resolve like a file program's.
        interp.setModuleLoader(
            [](Ijr::Program& p, const std::string& dir, const std::vector<std::string>& paths) {
                Ijr::ModuleLoader().load(p, dir, paths);
            });
        interp.setModulePaths(copts.module_paths);
        return interp.repl(empty);
    }

    if (files.empty()) {
        print_usage();
        return 1;
    }

    std::string primary_file = files.empty() ? "" : files[0];
    try {
        // ---- ijr-compile test : run a .rsijr testbench against a .ijr ----
        if (action == Action::Test) {
            if (files.size() < 2) {
                std::cerr << "ijr-compile test requires <input.ijr> <test.rsijr>\n";
                return 1;
            }
            const std::string& dut = files[0];
            const std::string& tb  = files[1];

            // Validate the DUT parses/merges (it is pulled into the tb via import).
            primary_file = dut;
            auto dutProg = parse_file(dut);
            Ijr::ModuleLoader().load(*dutProg, dir_of(dut), copts.module_paths);

            primary_file = tb;
            auto tbProg = parse_file(tb);
            Ijr::ModuleLoader().load(*tbProg, dir_of(tb), copts.module_paths);
            Ijr::SemanticChecker().check(*tbProg);

            int result = 0;
            if (want_internal) {
                int r = run_sanitized(*tbProg, "internal", dir_of(tb), copts.link_flags, copts.module_paths);
                if (r != 0) result = r;
            }
            if (want_external || !want_internal) {
                int r = run_sanitized(*tbProg, "external", dir_of(tb), copts.link_flags, copts.module_paths);
                if (r != 0) result = r;
            }
            return result;
        }

        // ---- ijr-interpreter --run : execute without g++ ----
        if (action == Action::Run) {
            primary_file = files[0];
            auto prog = parse_file(files[0]);
            Ijr::ModuleLoader().load(*prog, dir_of(files[0]), copts.module_paths);
            std::vector<std::string> extra(files.begin() + 1, files.end());
            Ijr::Interpreter interp;
            interp.setSourceName(files[0]);
            return interp.run(*prog, extra);
        }

        // ---- ijr-compile compile : produce a native binary ----
        if (action == Action::Compile) {
            if (want_external) {
                std::cerr << "--external-error is only valid with `ijr-compile test`\n";
                return 1;
            }
            primary_file = files[0];
            auto prog = parse_file(files[0]);
            Ijr::ModuleLoader().load(*prog, dir_of(files[0]), copts.module_paths);
            Ijr::SemanticChecker().check(*prog);
            if (want_internal) run_sanitized(*prog, "internal", dir_of(files[0]), copts.link_flags, copts.module_paths);
            // Qt modes: --qt-project defaults to inbuilt when a Qt folder was
            // given (it can build), otherwise to outbuild (it only writes files).
            if (copts.qt_project) {
                if (copts.qt_inbuilt && copts.qt_outbuild) {
                    std::cerr << "--inbuilt-qt and --outbuild-qt are mutually exclusive\n";
                    return 1;
                }
                if (!copts.qt_inbuilt && !copts.qt_outbuild) {
                    if (copts.qt_folder.empty()) copts.qt_outbuild = true;
                    else                        copts.qt_inbuilt = true;
                }
                if (copts.qt_inbuilt && copts.qt_folder.empty()) {
                    std::cerr << "--inbuilt-qt needs --qt-folder <Qt installation>\n";
                    return 1;
                }
            }
            return do_compile(files[0], dir_of(files[0]), *prog, copts);
        }

        // ---- single-file actions (ijr-parse family) ----
        const std::string& fname = files[0];
        primary_file = fname;
        auto prog = parse_file(fname);

        if (action == Action::DumpAst) {
            std::cout << "--- AST: " << fname << "\n";
            prog->dump();
        } else if (action == Action::Resolve) {
            Ijr::ModuleResolver mr;
            mr.resolve(*prog, dir_of(fname), copts.module_paths);
            for (auto& r : mr.resolved()) {
                std::string text;
                for (size_t k = 0; k < r.path.size(); ++k) { if (k) text += "::"; text += r.path[k]; }
                std::cout << text << " -> " << r.target << "\n";
            }
        } else {
            Ijr::ModuleLoader loader;
            loader.load(*prog, dir_of(fname), copts.module_paths);

            if (action == Action::Check) {
                Ijr::SemanticChecker sema;
                sema.check(*prog);
                std::cout << "OK: semantic check passed (merged "
                          << (prog->classes.size() + prog->error_classes.size() + prog->datas.size()
                              + prog->free_funcs.size()) << " top-level decls)\n";
            } else if (action == Action::EmitCpp) {
                std::cout << emit_cpp(*prog, dir_of(fname), copts.simd_sdk, copts.qt_qml, copts.module_paths);
            } else if (action == Action::EmitGpu) {
                std::cout << Ijr::emit_gpu_kernels(*prog);
            } else if (want_internal || want_external) {
                Ijr::SemanticChecker sema;
                sema.check(*prog);
                return run_sanitized(*prog, want_internal ? "internal" : "external", dir_of(fname), copts.link_flags, copts.module_paths);
            } else {
                std::cout << "OK: parsed " << fname << "\n";
            }
        }
        return 0;
    } catch (const Ijr::Diagnostic& e) {
        print_diagnostic(primary_file, e);
        return 1;
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        return 1;
    }
}
