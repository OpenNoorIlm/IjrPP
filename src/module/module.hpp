#pragma once
// ============================================================
//  Ijr++ Module Resolver - Phase 6
//  Resolves import / using declarations to concrete files or
//  includes. Produces a list of resolutions that codegen (or
//  the --resolve driver) can later consume.
// ============================================================
#include "parser/ast.hpp"
#include <set>
#include <string>
#include <vector>
#include <vector>

namespace Ijr {

enum class ImportRoot { Ijr, Cpp, C, Ext, Native };

struct ResolvedImport {
    ImportRoot root = ImportRoot::Ijr;
    std::vector<std::string> path;
    std::string target;        // "stdlib/Math.ijr" or "#include <std>" or "bindings/Qt.ijrh"
    bool is_include = false;   // true for cpp:: (emit #include)
    std::string language;      // native import language ("asm", "rust", ...); empty otherwise
    bool is_native() const { return root == ImportRoot::Native; }
};

// One row of the import-kind table. `import <language>::<file>` is a native
// source import: the file is found with the usual source-dir/--module-path
// rules, its declarations are extracted into the generated C++ and it is
// compiled and linked into the final binary.
struct NativeImportKind {
    std::string language;               // "asm", "rust", "zig", "d", "go"
    std::vector<std::string> extensions; // candidate source extensions
    std::string compiler;               // build tool the language needs
};

// The import-kind table (documented in LANG.md section 14).
const std::vector<NativeImportKind>& native_import_kinds();
const NativeImportKind* find_native_import_kind(const std::string& language);

// True when the compiler/tool for `language` is on PATH.
bool native_compiler_available(const std::string& language);

// C++ `extern "C"` declarations extracted from a native source file.
// Assembly has no declarations; Rust/Zig/D/Go export their C ABI functions.
std::string native_declarations(const std::string& language, const std::string& source_path);

// Shell command that compiles `source_path` into `object_path`, or "" when
// the language's compiler is not installed. `object_path` may end in .o or .a.
std::string native_build_command(const std::string& language,
                                 const std::string& source_path,
                                 const std::string& object_path);

class ModuleResolver {
public:
    // Walks prog.imports and prog.usings, resolving each and storing the
    // result. source_dir is the directory of the importing .ijr file.
    // search_paths are extra module roots (--module-path): for
    // `import ijr::X` each tries <path>/X and <path>/X/X.
    void resolve(Ijr::Program& prog, const std::string& source_dir,
                 const std::vector<std::string>& search_paths = {});

    // Resolutions gathered during resolve(); order matches prog.imports
    // followed by prog.usings.
    const std::vector<ResolvedImport>& resolved() const { return resolved_; }

private:
    std::vector<ResolvedImport> resolved_;
    std::string source_dir_;
    std::vector<std::string> search_paths_;

    bool file_exists(const std::string& path) const;
    std::string find_ijr_file(const std::string& base, const std::string& ext) const;
    void resolve_import(const ImportDecl& im);
    void resolve_ijr(const ImportDecl& im);
    void resolve_cpp(const ImportDecl& im);
    void resolve_ext(const ImportDecl& im);
    void resolve_native(const ImportDecl& im, const NativeImportKind& kind);
};

// ============================================================
//  ModuleLoader - merges imported `ijr::` modules transitively
//  into the main Program so codegen sees a single combined AST.
//  Cycle-safe and deduplicated via a visited-target set.
// ============================================================
class ModuleLoader {
public:
    // Merges all `import ijr::*` modules (and their imports, transitively)
    // into prog. source_dir is the importing file's directory.
    void load(Program& prog, const std::string& source_dir,
              const std::vector<std::string>& search_paths = {});

private:
    std::set<std::string> visited_;   // canonical targets already merged
    std::vector<std::string> search_paths_;   // --module-path roots

    // from-import aliasing: rename a merged top-level decl.
    static void rename_decl(Program& prog, const std::string& from, const std::string& to);

    // Read+parse+merge one module file, recursing into its ijr imports.
    void merge_file(Program& prog, const std::string& path, const std::string& dir);
    void merge_program(Program& dst, Program& src);
};

} // namespace Ijr