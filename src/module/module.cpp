// ============================================================
//  Ijr++ Module Resolver - implementation
//  See module.hpp for the public interface.
// ============================================================
#include "module/module.hpp"
#include "lexer/lexer.hpp"
#include "parser/parser.hpp"
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>

namespace Ijr {

// Join a path vector into "ijr::Math" / "cpp::std" / "ext::Qt" style text.
static std::string join_path(const std::vector<std::string>& p, const char* sep = "::") {
    std::string s;
    for (size_t i = 0; i < p.size(); ++i) {
        if (i) s += sep;
        s += p[i];
    }
    return s;
}

// ============================================================
//  Native import kinds (asm, rust, zig, d, go)
//  One table row per language: source extensions, the compiler it
//  needs, its declaration extractor and its build command. Adding a
//  language is one row plus (optionally) an extractor.
// ============================================================

static bool starts_with(const std::string& s, const std::string& p) {
    return s.size() >= p.size() && s.compare(0, p.size(), p) == 0;
}

static bool ends_with(const std::string& s, const std::string& p) {
    return s.size() >= p.size() && s.compare(s.size() - p.size(), p.size(), p) == 0;
}

static std::string trim_str(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace((unsigned char)s[a])) ++a;
    while (b > a && std::isspace((unsigned char)s[b - 1])) --b;
    return s.substr(a, b - a);
}

static std::string shell_quote(const std::string& s) {
    bool safe = !s.empty();
    for (char c : s)
        if (!(std::isalnum((unsigned char)c) || c == '_' || c == '-' || c == '.' || c == '/' || c == '+'))
            safe = false;
    if (safe) return s;
    std::string q = "'";
    for (char c : s) {
        if (c == '\'') q += "'\\''";
        else q += c;
    }
    return q + "'";
}

static bool have_command(const std::string& cmd) {
    if (cmd.empty()) return false;
    return std::system(("command -v " + cmd + " >/dev/null 2>&1").c_str()) == 0;
}

const std::vector<NativeImportKind>& native_import_kinds() {
    static const std::vector<NativeImportKind> kinds = {
        {"asm",  {"s", "S", "asm"}, "g++"},
        {"rust", {"rs"},            "rustc"},
        {"zig",  {"zig"},           "zig"},
        {"d",    {"d"},             "ldc2"},
        {"go",   {"go"},            "go"},
    };
    return kinds;
}

const NativeImportKind* find_native_import_kind(const std::string& language) {
    for (auto& k : native_import_kinds())
        if (k.language == language) return &k;
    return nullptr;
}

bool native_compiler_available(const std::string& language) {
    const NativeImportKind* k = find_native_import_kind(language);
    if (!k) return false;
    if (language == "d") return have_command("ldc2") || have_command("dmd");
    return have_command(k->compiler);
}

static std::string read_text_file(const std::string& path) {
    std::ifstream in(path);
    if (!in) return "";
    std::stringstream ss; ss << in.rdbuf();
    return ss.str();
}

// Split on a separator at nesting depth zero (ignores separators inside
// (), [], {}, <> and quoted strings).
static std::vector<std::string> split_top_level(const std::string& s, char sep) {
    std::vector<std::string> out;
    std::string cur;
    int depth = 0;
    bool in_str = false;
    char quote = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        if (in_str) {
            cur += c;
            if (c == quote && (i == 0 || s[i - 1] != '\\')) in_str = false;
            continue;
        }
        if (c == '"' || c == '\'') { in_str = true; quote = c; cur += c; continue; }
        if (c == '(' || c == '[' || c == '{' || c == '<') ++depth;
        else if (c == ')' || c == ']' || c == '}' || c == '>') --depth;
        if (c == sep && depth == 0) { out.push_back(trim_str(cur)); cur.clear(); }
        else cur += c;
    }
    if (!trim_str(cur).empty()) out.push_back(trim_str(cur));
    return out;
}

// ---------- Rust ----------
static std::string rust_type_to_cpp(const std::string& raw) {
    std::string t = trim_str(raw);
    if (t.empty()) return "";
    if (t == "()" || t == "!") return "void";
    // Drop a where clause or array length noise.
    if (starts_with(t, "&")) {
        std::string rest = t.substr(1);
        bool mut = starts_with(rest, "mut ");
        if (mut) rest = rest.substr(4);
        // &'a T
        if (!rest.empty() && rest[0] == '\'') {
            size_t sp = rest.find(' ');
            if (sp != std::string::npos) rest = rest.substr(sp + 1);
        }
        std::string base = rust_type_to_cpp(rest);
        if (base.empty()) return "";
        return (mut ? base + "*" : "const " + base + "*");
    }
    if (starts_with(t, "*const ")) return "const " + rust_type_to_cpp(t.substr(7)) + "*";
    if (starts_with(t, "*mut "))   return rust_type_to_cpp(t.substr(5)) + "*";
    if (starts_with(t, "Option<") && ends_with(t, ">"))
        return rust_type_to_cpp(t.substr(7, t.size() - 8));
    static const std::map<std::string, std::string> m = {
        {"i8", "int8_t"}, {"i16", "int16_t"}, {"i32", "int32_t"}, {"i64", "int64_t"},
        {"i128", "__int128"}, {"isize", "ptrdiff_t"},
        {"u8", "uint8_t"}, {"u16", "uint16_t"}, {"u32", "uint32_t"}, {"u64", "uint64_t"},
        {"u128", "unsigned __int128"}, {"usize", "size_t"},
        {"f32", "float"}, {"f64", "double"}, {"bool", "bool"},
        {"char", "uint32_t"}, {"c_char", "char"}, {"c_int", "int"},
        {"c_uint", "unsigned int"}, {"c_long", "long"}, {"c_ulong", "unsigned long"},
        {"c_short", "short"}, {"c_ushort", "unsigned short"},
        {"c_float", "float"}, {"c_double", "double"}, {"c_void", "void"},
    };
    auto it = m.find(t);
    if (it != m.end()) return it->second;
    // Unknown user type: assume it is a C ABI struct passed by value/pointer.
    if (t.find('<') != std::string::npos || t.find(' ') != std::string::npos) return "";
    return t;
}

static std::string parse_rust_sig(const std::string& sig) {
    size_t fn = sig.find("fn");
    if (fn == std::string::npos) return "";
    size_t i = fn + 2;
    while (i < sig.size() && std::isspace((unsigned char)sig[i])) ++i;
    size_t ns = i;
    while (i < sig.size() && (std::isalnum((unsigned char)sig[i]) || sig[i] == '_')) ++i;
    if (i == ns) return "";
    std::string name = sig.substr(ns, i - ns);
    size_t lp = sig.find('(', i);
    if (lp == std::string::npos) return "";
    int depth = 0;
    size_t rp = std::string::npos;
    for (size_t j = lp; j < sig.size(); ++j) {
        if (sig[j] == '(') ++depth;
        else if (sig[j] == ')' && --depth == 0) { rp = j; break; }
    }
    if (rp == std::string::npos) return "";
    std::string params = sig.substr(lp + 1, rp - lp - 1);
    std::string after = trim_str(sig.substr(rp + 1));
    std::string ret = "void";
    if (starts_with(after, "->")) {
        std::string rt = trim_str(after.substr(2));
        size_t cut = rt.find('{');
        if (cut != std::string::npos) rt = trim_str(rt.substr(0, cut));
        size_t where = rt.find(" where ");
        if (where != std::string::npos) rt = trim_str(rt.substr(0, where));
        ret = rust_type_to_cpp(rt);
        if (ret.empty()) return "";
    }
    std::string decl = "extern \"C\" " + ret + " " + name + "(";
    bool first = true;
    for (auto& p : split_top_level(params, ',')) {
        if (p.empty() || p == "self" || starts_with(p, "self:") || starts_with(p, "&self") || starts_with(p, "&mut self"))
            continue;
        size_t colon = p.find(':');
        if (colon == std::string::npos) continue;
        std::string ty = rust_type_to_cpp(p.substr(colon + 1));
        if (ty.empty()) return "";
        if (!first) decl += ", ";
        decl += ty;
        first = false;
    }
    return decl + ");";
}

static std::string extract_rust(const std::string& text) {
    std::istringstream in(text);
    std::vector<std::string> lines;
    std::string line;
    while (std::getline(in, line)) lines.push_back(line);
    std::string out;
    bool no_mangle = false;
    for (size_t i = 0; i < lines.size(); ++i) {
        std::string t = trim_str(lines[i]);
        if (t.empty() || starts_with(t, "//")) continue;
        if (starts_with(t, "#[")) {
            if (t.find("no_mangle") != std::string::npos || t.find("export_name") != std::string::npos)
                no_mangle = true;
            continue;
        }
        if (no_mangle && t.find("extern \"C\" fn") != std::string::npos) {
            std::string sig = t;
            while (sig.find('{') == std::string::npos && sig.find(';') == std::string::npos && i + 1 < lines.size())
                sig += " " + trim_str(lines[++i]);
            std::string decl = parse_rust_sig(sig);
            if (!decl.empty()) out += decl + "\n";
            else out += "// (native) unsupported Rust signature: " + t + "\n";
        }
        no_mangle = false;
    }
    return out;
}

// ---------- Zig / D / Go ----------
static std::string zig_type_to_cpp(const std::string& raw) {
    std::string t = trim_str(raw);
    if (t.empty()) return "";
    if (t == "void") return "void";
    if (t == "bool") return "bool";
    if (t == "f32") return "float";
    if (t == "f64") return "double";
    if (t == "isize") return "ptrdiff_t";
    if (t == "usize") return "size_t";
    if (t == "c_int") return "int";
    if (t == "c_char") return "char";
    if (t[0] == '?' ) return zig_type_to_cpp(t.substr(1));
    if (starts_with(t, "[*c]")) return zig_type_to_cpp(t.substr(4)) + "*";
    if (starts_with(t, "*")) return zig_type_to_cpp(t.substr(1)) + "*";
    if (starts_with(t, "i") && t.size() > 1) return "int" + t.substr(1) + "_t";
    if (starts_with(t, "u") && t.size() > 1) return "uint" + t.substr(1) + "_t";
    return "";
}

static std::string extract_zig(const std::string& text) {
    std::istringstream in(text);
    std::vector<std::string> lines;
    std::string line;
    while (std::getline(in, line)) lines.push_back(line);
    std::string out;
    for (size_t i = 0; i < lines.size(); ++i) {
        std::string t = trim_str(lines[i]);
        if (t.find("export fn") == std::string::npos) continue;
        std::string sig = t;
        while (sig.find('{') == std::string::npos && i + 1 < lines.size())
            sig += " " + trim_str(lines[++i]);
        size_t fn = sig.find("fn");
        size_t lp = sig.find('(', fn);
        if (lp == std::string::npos) continue;
        std::string head = trim_str(sig.substr(fn + 2, lp - fn - 2));
        size_t name_end = head.find_first_of(" \t<");
        std::string name = head.substr(0, name_end);
        int depth = 0; size_t rp = std::string::npos;
        for (size_t j = lp; j < sig.size(); ++j) {
            if (sig[j] == '(') ++depth;
            else if (sig[j] == ')' && --depth == 0) { rp = j; break; }
        }
        if (rp == std::string::npos) continue;
        std::string params = sig.substr(lp + 1, rp - lp - 1);
        std::string after = trim_str(sig.substr(rp + 1));
        // Skip callconv(...) and align attributes.
        while (starts_with(after, "callconv") || starts_with(after, "align")) {
            size_t p = after.find(')');
            if (p == std::string::npos) break;
            after = trim_str(after.substr(p + 1));
        }
        size_t cut = after.find('{');
        if (cut != std::string::npos) after = trim_str(after.substr(0, cut));
        std::string ret = after.empty() ? "void" : zig_type_to_cpp(after);
        if (ret.empty()) continue;
        std::string decl = "extern \"C\" " + ret + " " + name + "(";
        bool first = true, ok = true;
        for (auto& p : split_top_level(params, ',')) {
            size_t colon = p.find(':');
            if (colon == std::string::npos) continue;
            std::string ty = zig_type_to_cpp(p.substr(colon + 1));
            if (ty.empty()) { ok = false; break; }
            if (!first) decl += ", ";
            decl += ty;
            first = false;
        }
        if (ok) out += decl + ");\n";
    }
    return out;
}

static std::string d_type_to_cpp(const std::string& raw) {
    std::string t = trim_str(raw);
    if (t.empty()) return "";
    if (t == "void") return "void";
    if (t == "bool") return "bool";
    if (t == "byte") return "int8_t";
    if (t == "ubyte") return "uint8_t";
    if (t == "short") return "short";
    if (t == "ushort") return "unsigned short";
    if (t == "int") return "int";
    if (t == "uint") return "unsigned int";
    if (t == "long") return "long";
    if (t == "ulong") return "unsigned long";
    if (t == "size_t") return "size_t";
    if (t == "ptrdiff_t") return "ptrdiff_t";
    if (t == "float") return "float";
    if (t == "double" || t == "real") return "double";
    if (t == "char") return "char";
    if (t == "wchar") return "uint32_t";
    if (ends_with(t, "*")) return d_type_to_cpp(t.substr(0, t.size() - 1)) + "*";
    return "";
}

static std::string extract_d(const std::string& text) {
    std::istringstream in(text);
    std::vector<std::string> lines;
    std::string line;
    while (std::getline(in, line)) lines.push_back(line);
    std::string out;
    for (size_t i = 0; i < lines.size(); ++i) {
        std::string t = trim_str(lines[i]);
        if (t.find("extern (C)") == std::string::npos && t.find("extern(C)") == std::string::npos) continue;
        std::string sig = t;
        while (sig.find('{') == std::string::npos && sig.find(';') == std::string::npos && i + 1 < lines.size())
            sig += " " + trim_str(lines[++i]);
        size_t c = sig.find(')');
        if (c == std::string::npos) continue;
        std::string rest = trim_str(sig.substr(c + 1));
        size_t lp = rest.find('(');
        if (lp == std::string::npos) continue;
        std::string pre = trim_str(rest.substr(0, lp));
        // pre = "int add" / "export int add"
        for (const char* attr : {"export", "nothrow", "pure", "@nogc", "@safe"}) {
            std::string a = attr;
            while (starts_with(pre, a + " ")) pre = trim_str(pre.substr(a.size()));
        }
        size_t sp = pre.find_last_of(" \t");
        if (sp == std::string::npos) continue;
        std::string ret = pre.substr(0, sp);
        std::string name = pre.substr(sp + 1);
        int depth = 0; size_t rp = std::string::npos;
        for (size_t j = lp; j < rest.size(); ++j) {
            if (rest[j] == '(') ++depth;
            else if (rest[j] == ')' && --depth == 0) { rp = j; break; }
        }
        if (rp == std::string::npos) continue;
        std::string rty = d_type_to_cpp(ret);
        if (rty.empty()) continue;
        std::string decl = "extern \"C\" " + rty + " " + name + "(";
        bool first = true, ok = true;
        for (auto& p : split_top_level(rest.substr(lp + 1, rp - lp - 1), ',')) {
            if (p.empty()) continue;
            std::vector<std::string> bits;
            std::stringstream ps(p); std::string b;
            while (ps >> b) bits.push_back(b);
            if (bits.empty()) continue;
            std::string ty = bits[0];
            for (size_t k = 1; k < bits.size(); ++k) ty += " " + bits[k]; // e.g. "unsigned int" no name? rare
            // Drop the parameter name: last identifier when >1 token.
            if (bits.size() > 1) {
                ty.clear();
                for (size_t k = 0; k + 1 < bits.size(); ++k) { if (k) ty += " "; ty += bits[k]; }
            }
            std::string mapped = d_type_to_cpp(ty);
            if (mapped.empty()) { ok = false; break; }
            if (!first) decl += ", ";
            decl += mapped;
            first = false;
        }
        if (ok) out += decl + ");\n";
    }
    return out;
}

static std::string go_type_to_cpp(const std::string& raw) {
    std::string t = trim_str(raw);
    if (t.empty()) return "";
    if (t == "C.int" || t == "int") return "int";
    if (t == "C.uint" || t == "uint") return "unsigned int";
    if (t == "C.long") return "long";
    if (t == "C.ulong") return "unsigned long";
    if (t == "C.longlong") return "long long";
    if (t == "C.ulonglong") return "unsigned long long";
    if (t == "C.float") return "float";
    if (t == "C.double") return "double";
    if (t == "C.char") return "char";
    if (t == "C.size_t") return "size_t";
    if (t == "bool") return "bool";
    if (t == "int8") return "int8_t";
    if (t == "int16") return "int16_t";
    if (t == "int32") return "int32_t";
    if (t == "int64") return "int64_t";
    if (starts_with(t, "*")) return go_type_to_cpp(t.substr(1)) + "*";
    return "";
}

static std::string extract_go(const std::string& text) {
    std::istringstream in(text);
    std::vector<std::string> lines;
    std::string line;
    while (std::getline(in, line)) lines.push_back(line);
    std::string out;
    for (size_t i = 0; i < lines.size(); ++i) {
        std::string t = trim_str(lines[i]);
        if (!starts_with(t, "//export ")) continue;
        std::string want = trim_str(t.substr(9));
        std::string sig;
        for (size_t j = i + 1; j < lines.size(); ++j) {
            std::string u = trim_str(lines[j]);
            if (starts_with(u, "func " + want + "(")) {
                sig = u;
                while (sig.find('{') == std::string::npos && j + 1 < lines.size())
                    sig += " " + trim_str(lines[++j]);
                break;
            }
        }
        if (sig.empty()) continue;
        size_t lp = sig.find('(');
        int depth = 0; size_t rp = std::string::npos;
        for (size_t j = lp; j < sig.size(); ++j) {
            if (sig[j] == '(') ++depth;
            else if (sig[j] == ')' && --depth == 0) { rp = j; break; }
        }
        if (rp == std::string::npos) continue;
        std::string params = sig.substr(lp + 1, rp - lp - 1);
        std::string after = trim_str(sig.substr(rp + 1));
        size_t cut = after.find('{');
        if (cut != std::string::npos) after = trim_str(after.substr(0, cut));
        std::string ret = after.empty() ? "void" : go_type_to_cpp(after);
        if (ret.empty()) continue;
        std::string decl = "extern \"C\" " + ret + " " + want + "(";
        bool first = true, ok = true;
        for (auto& p : split_top_level(params, ',')) {
            std::vector<std::string> bits;
            std::stringstream ps(p); std::string b;
            while (ps >> b) bits.push_back(b);
            if (bits.empty()) continue;
            std::string ty = bits.back();
            std::string mapped = go_type_to_cpp(ty);
            if (mapped.empty()) { ok = false; break; }
            if (!first) decl += ", ";
            decl += mapped;
            first = false;
        }
        if (ok) out += decl + ");\n";
    }
    return out;
}

std::string native_declarations(const std::string& language, const std::string& source_path) {
    std::string text = read_text_file(source_path);
    if (text.empty()) return "";
    if (language == "rust") return extract_rust(text);
    if (language == "zig")  return extract_zig(text);
    if (language == "d")    return extract_d(text);
    if (language == "go")   return extract_go(text);
    return "";  // asm: symbols are declared by the assembly itself or a header
}

std::string native_build_command(const std::string& language,
                                 const std::string& source_path,
                                 const std::string& object_path) {
    if (!native_compiler_available(language)) return "";
    const std::string src = shell_quote(source_path);
    const std::string obj = shell_quote(object_path);
    if (language == "asm") {
        bool nasm_syntax = ends_with(source_path, ".asm");
        if (nasm_syntax && have_command("nasm"))
            return "nasm -f elf64 " + src + " -o " + obj;
        // GNU as syntax (also accepts .asm written for gas).
        return "g++ -c -x assembler " + src + " -o " + obj;
    }
    if (language == "rust")
        return "rustc --crate-type=lib --emit=obj -C panic=abort -O " + src + " -o " + obj;
    if (language == "zig")
        return "zig build-obj " + src + " -femit-bin=" + obj;
    if (language == "d")
        return have_command("ldc2") ? "ldc2 -c " + src + " -of=" + obj
                                    : "dmd -c -of=" + obj + " " + src;
    if (language == "go")
        return "go build -buildmode=c-archive -o " + obj + " " + src;
    return "";
}

bool ModuleResolver::file_exists(const std::string& path) const {
    std::FILE* f = std::fopen(path.c_str(), "r");
    if (f) { std::fclose(f); return true; }
    return false;
}

void ModuleResolver::resolve(Ijr::Program& prog, const std::string& source_dir,
                             const std::vector<std::string>& search_paths) {
    search_paths_ = search_paths;
    resolved_.clear();
    source_dir_ = source_dir;
    for (const auto& im : prog.imports) resolve_import(im);
    for (const auto& us : prog.usings) {
        // using is always resolved (namespace shortcut / reference); just record it.
        ResolvedImport r;
        r.root = ImportRoot::Ijr;
        r.path = { us.ns };
        if (us.ns == "std") {
            // @std -> stdlib namespace shortcut
            r.target = "namespace std_lib = /* stdlib */";
        } else {
            // any other namespace reference: accept and record it
            r.target = "namespace " + us.ns + " = /* namespace */";
        }
        resolved_.push_back(std::move(r));
    }
}

void ModuleResolver::resolve_import(const ImportDecl& im) {
    if (im.path.empty()) throw std::runtime_error("empty import");
    const std::string& root = im.path[0];
    if (root == "ijr") resolve_ijr(im);
    else if (root == "cpp") resolve_cpp(im);
    else if (root == "c") resolve_cpp(im);   // c::x -> same include logic, different label
    else if (root == "ext") resolve_ext(im);
    else if (const NativeImportKind* k = find_native_import_kind(root)) resolve_native(im, *k);
    else throw std::runtime_error("unknown module root: import " + join_path(im.path) +
                                  " (known roots: ijr, cpp, c, ext, asm, rust, zig, d, go)");
}

// `import <language>::<file>`: find a native source with the same search
// rules as Ijr modules (source directory first, then --module-path roots).
void ModuleResolver::resolve_native(const ImportDecl& im, const NativeImportKind& kind) {
    if (im.path.size() < 2)
        throw std::runtime_error("import " + kind.language + "::<file> requires a file name");

    std::string rel;
    for (size_t i = 1; i < im.path.size(); ++i) {
        if (i > 1) rel += "/";
        rel += im.path[i];
    }
    // `import rust::foo.rs` parses as foo::rs: fold a trailing extension
    // component back into a file name.
    for (auto& e : kind.extensions)
        if (ends_with(rel, "/" + e)) rel = rel.substr(0, rel.size() - e.size() - 1) + "." + e;

    std::vector<std::string> exts;
    if (!im.extension.empty()) exts.push_back(im.extension);
    else {
        bool already = false;
        for (auto& e : kind.extensions) if (ends_with(rel, "." + e)) already = true;
        if (already) exts.push_back("");
        else exts = kind.extensions;
    }

    std::vector<std::string> bases;
    if (!source_dir_.empty()) bases.push_back(source_dir_ + "/" + rel);
    bases.push_back(rel);
    for (auto& sp : search_paths_) bases.push_back(sp + "/" + rel);

    std::string tried;
    for (auto& b : bases) {
        for (auto& e : exts) {
            std::string p = e.empty() ? b : b + "." + e;
            if (!tried.empty()) tried += ", ";
            tried += p;
            if (file_exists(p)) {
                ResolvedImport r;
                r.root = ImportRoot::Native;
                r.path = im.path;
                r.target = p;
                r.language = kind.language;
                resolved_.push_back(std::move(r));
                return;
            }
        }
    }
    throw std::runtime_error("module not found: import " + join_path(im.path) +
                             " (tried " + tried + ")");
}

// Find an Ijr source file for `base` (no extension). With an explicit
// extension only that suffix is tried; otherwise .ijr wins over .rsijr.
std::string ModuleResolver::find_ijr_file(const std::string& base, const std::string& ext) const {
    if (!ext.empty()) {
        std::string p = base + "." + ext;
        return file_exists(p) ? p : "";
    }
    std::string p = base + ".ijr";
    if (file_exists(p)) return p;
    p = base + ".rsijr";
    if (file_exists(p)) return p;
    return "";
}

void ModuleResolver::resolve_ijr(const ImportDecl& im) {
    if (im.path.size() < 2) throw std::runtime_error("import ijr::<module> requires a module name");
    const std::string& module = im.path[1];
    std::vector<std::string> segments(im.path.begin() + 1, im.path.end());

    std::string rel;
    for (size_t i = 0; i < segments.size(); ++i) { if (i) rel += "/"; rel += segments[i]; }

    std::string low = module;
    for (auto& c : low) c = (char)std::tolower((unsigned char)c);

    std::vector<std::string> bases;
    bases.push_back("stdlib/" + rel);
    bases.push_back("stdlib/" + low + "/" + rel);
    bases.push_back("libs/ijr/" + rel);  // packages installed by jip
    if (!source_dir_.empty()) {
        bases.push_back(source_dir_ + "/stdlib/" + rel);
        bases.push_back(source_dir_ + "/stdlib/" + low + "/" + rel);
        bases.push_back(source_dir_ + "/libs/ijr/" + rel);  // packages installed by jip
        bases.push_back(source_dir_ + "/" + rel);
    }
    // --module-path roots: <path>/X (flat) and <path>/X/X (packaged).
    for (auto& sp : search_paths_) {
        bases.push_back(sp + "/" + rel);
        bases.push_back(sp + "/" + rel + "/" + rel);
    }
    for (auto& b : bases) {
        std::string found = find_ijr_file(b, im.extension);
        if (!found.empty()) {
            ResolvedImport r; r.root = ImportRoot::Ijr; r.path = im.path; r.target = found;
            resolved_.push_back(std::move(r));
            return;
        }
    }
    throw std::runtime_error("module not found: import ijr::" + join_path(segments) +
                             (im.extension.empty() ? "" : " <" + im.extension + ">"));
}

void ModuleResolver::resolve_cpp(const ImportDecl& im) {
    if (im.path.size() < 2) throw std::runtime_error("import " + im.path[0] + "::<include> requires a header name");
    std::string inc;
    for (size_t i = 1; i < im.path.size(); ++i) { if (i > 1) inc += "/"; inc += im.path[i]; }
    if (!im.extension.empty()) inc += "." + im.extension;   // e.g. <h> -> stdio.h
    ResolvedImport r; r.root = (im.path[0] == "c") ? ImportRoot::C : ImportRoot::Cpp; r.path = im.path;
    r.target = "#include <" + inc + ">";
    r.is_include = true;
    resolved_.push_back(std::move(r));
}

void ModuleResolver::resolve_ext(const ImportDecl& im) {
    if (im.path.size() < 2) throw std::runtime_error("import ext::<binding> requires a binding name");
    const std::string& binding = im.path[1];
    std::string rel = binding;
    for (size_t i = 2; i < im.path.size(); ++i) { rel += "/" + im.path[i]; }

    std::string cand = "bindings/" + rel + ".ijrh";
    if (file_exists(cand)) {
        ResolvedImport r; r.root = ImportRoot::Ext; r.path = im.path; r.target = cand;
        resolved_.push_back(std::move(r));
        return;
    }
    if (!source_dir_.empty()) {
        cand = source_dir_ + "/bindings/" + rel + ".ijrh";
        if (file_exists(cand)) {
            ResolvedImport r; r.root = ImportRoot::Ext; r.path = im.path; r.target = cand;
            resolved_.push_back(std::move(r));
            return;
        }
    }
    if (!source_dir_.empty()) {
        cand = source_dir_ + "/" + rel + ".ijrh";
        if (file_exists(cand)) {
            ResolvedImport r; r.root = ImportRoot::Ext; r.path = im.path; r.target = cand;
            resolved_.push_back(std::move(r));
            return;
        }
    }
    throw std::runtime_error("binding not found: import ext::" + join_path(std::vector<std::string>(im.path.begin() + 1, im.path.end())));
}

// ============================================================
//  ModuleLoader implementation
// ============================================================

// Directory of a path (empty if none).
static std::string dir_of(const std::string& path) {
    size_t slash = path.find_last_of('/');
    return (slash == std::string::npos) ? "" : path.substr(0, slash);
}

void ModuleLoader::load(Program& prog, const std::string& source_dir,
                        const std::vector<std::string>& search_paths) {
    visited_.clear();
    search_paths_ = search_paths;
    // Resolve and merge every `import ijr::*` at the top level.
    for (auto& im : prog.imports) {
        if (im.path.empty() || im.path[0] != "ijr") continue;
        Program scratch;
        scratch.imports.push_back(im);
        ModuleResolver res;
        res.resolve(scratch, source_dir, search_paths);
        for (auto& r : res.resolved()) {
            if (r.root == ImportRoot::Ijr)
                merge_file(prog, r.target, dir_of(r.target));
        }
        // from <module> import y as h : rename y -> h in the merged program.
        if (im.is_from) {
            for (size_t k = 0; k < im.from_names.size(); ++k) {
                const std::string& from = im.from_names[k];
                const std::string& to = (k < im.from_aliases.size()) ? im.from_aliases[k] : from;
                if (from != to) rename_decl(prog, from, to);
            }
        }
    }
}

void ModuleLoader::rename_decl(Program& prog, const std::string& from, const std::string& to) {
    for (auto& c : prog.classes)       if (c->name == from) c->name = to;
    for (auto& c : prog.error_classes) if (c->name == from) c->name = to;
    for (auto& d : prog.datas)         if (d->name == from) d->name = to;
    for (auto& f : prog.free_funcs)    if (f->name == from) f->name = to;
}

void ModuleLoader::merge_file(Program& prog, const std::string& path, const std::string& dir) {
    if (visited_.count(path)) return;
    visited_.insert(path);

    std::ifstream in(path);
    if (!in) throw std::runtime_error("cannot open imported module: " + path);
    std::stringstream ss; ss << in.rdbuf();

    Lexer lex(ss.str());
    auto toks = lex.tokenize();
    Parser p(std::move(toks));
    auto sub = p.parse_program();

    // Recurse into the module's own `import ijr::*` before merging.
    for (auto& im : sub->imports) {
        if (im.path.empty() || im.path[0] != "ijr") continue;
        Program scratch;
        scratch.imports.push_back(im);
        ModuleResolver res;
        res.resolve(scratch, dir, search_paths_);
        for (auto& r : res.resolved()) {
            if (r.root == ImportRoot::Ijr)
                merge_file(prog, r.target, dir_of(r.target));
        }
    }

    merge_program(prog, *sub);
}

void ModuleLoader::merge_program(Program& dst, Program& src) {
    dst.uses_dyn = dst.uses_dyn || src.uses_dyn;
    dst.uses_any = dst.uses_any || src.uses_any;
    dst.uses_big = dst.uses_big || src.uses_big;
    dst.uses_simd = dst.uses_simd || src.uses_simd;
    dst.uses_await = dst.uses_await || src.uses_await;
    for (auto& i : src.includes) dst.includes.push_back(std::move(i));
    for (auto& u : src.usings) dst.usings.push_back(std::move(u));
    for (auto& c : src.classes) dst.classes.push_back(std::move(c));
    for (auto& c : src.error_classes) dst.error_classes.push_back(std::move(c));
    for (auto& d : src.datas) dst.datas.push_back(std::move(d));
    for (auto& f : src.free_funcs) dst.free_funcs.push_back(std::move(f));
}
} // namespace Ijr
