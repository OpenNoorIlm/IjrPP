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

enum class ImportRoot { Ijr, Cpp, C, Ext };

struct ResolvedImport {
    ImportRoot root = ImportRoot::Ijr;
    std::vector<std::string> path;
    std::string target;        // "stdlib/Math.ijr" or "#include <std>" or "bindings/Qt.ijrh"
    bool is_include = false;   // true for cpp:: (emit #include)
};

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