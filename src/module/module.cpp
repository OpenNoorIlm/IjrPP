// ============================================================
//  Ijr++ Module Resolver - implementation
//  See module.hpp for the public interface.
// ============================================================
#include "module/module.hpp"
#include "lexer/lexer.hpp"
#include "parser/parser.hpp"
#include <cctype>
#include <cstdio>
#include <fstream>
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
    else throw std::runtime_error("unknown module root: import " + join_path(im.path));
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
