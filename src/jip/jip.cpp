// jip - the Ijr++ package installer.
//
//   jip install <root>::<name> [--index-url URL] [--registry SRC] [--target DIR]
//               [--dry-run] [-v]
//   jip remove  <root>::<name>
//   jip list
//   jip search  <term>
//   jip init
//
// Roots:
//   py::X   -> `pip install X` (into vendor/py), then a best-effort Cython pass
//   cpp::X  -> look X up in the registry DB and fetch its git/url into vendor/cpp
//   c::X    -> same, into vendor/c
//   ijr::X  -> same, into stdlib/ (so `import ijr::X` resolves)
//
// Registry DB format (one entry per line, '#' comments):
//   <root>::<name>   <url>
// e.g.  cpp::something  https://github.com/you/something.git
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>
#include <cstdio>
#include <cstdlib>

namespace fs = std::filesystem;

struct Spec { std::string root, name; };

struct Opts {
    std::string command;
    std::string spec;
    std::string index_url;
    std::string registry;          // explicit --registry (single file); empty -> libs DB
    std::string target;            // project dir (default ".")
    bool dry_run = false;
    bool verbose = false;
    bool cythonize = true;
};

// Where the libs registry lives. Prefer a local checkout, else the GitHub copy.
static const char* LIBS_REMOTE = "https://raw.githubusercontent.com/OpenNoorIlm/IjrPP/main/libs";

static bool starts_with(const std::string& s, const std::string& p) { return s.rfind(p, 0) == 0; }

static std::string shell_quote(const std::string& s) {
    std::string r = "'";
    for (char c : s) { if (c == '\'') r += "'\\''"; else r += c; }
    return r + "'";
}

// Run a shell command. In dry-run mode, only print it.
static bool run(const std::string& cmd, bool dry, bool verbose = false) {
    std::cout << "  $ " << cmd << std::endl;   // flush before the child writes
    if (dry) return true;
    int rc = std::system(cmd.c_str());
    if (rc != 0 && verbose) std::cerr << "  ! command failed (rc=" << rc << ")\n";
    return rc == 0;
}

// Is an executable available on PATH?
static bool have(const std::string& prog) {
    std::string cmd = "command -v " + prog + " >/dev/null 2>&1";
    return std::system(cmd.c_str()) == 0;
}

// Read a registry source: a local path or an http(s) URL.
static std::string read_source(const std::string& src) {
    std::ostringstream ss;
    if (starts_with(src, "http://") || starts_with(src, "https://")) {
        std::string cmd = "curl -fsSL " + shell_quote(src);
        FILE* p = popen(cmd.c_str(), "r");
        if (!p) return "";
        char buf[4096]; size_t n;
        while ((n = fread(buf, 1, sizeof buf, p)) > 0) ss.write(buf, n);
        pclose(p);
    } else {
        std::ifstream in(src);
        if (!in) return "";
        ss << in.rdbuf();
    }
    return ss.str();
}

static std::map<std::string, std::string> load_registry(const std::string& src) {
    std::map<std::string, std::string> db;
    std::istringstream in(read_source(src));
    std::string line;
    while (std::getline(in, line)) {
        size_t h = line.find('#');
        if (h != std::string::npos) line = line.substr(0, h);
        std::istringstream ls(line);
        std::string key, url;
        if (!(ls >> key >> url)) continue;
        db[key] = url;
    }
    return db;
}

// Load the whole registry DB. With --registry, read that one file; otherwise
// read cpp/c/ijr registry.txt from the libs base (local checkout or GitHub).
static std::map<std::string, std::string> load_db(const Opts& o) {
    std::map<std::string, std::string> db;
    auto merge = [&](const std::map<std::string, std::string>& m) { for (auto& kv : m) db[kv.first] = kv.second; };

    if (!o.registry.empty()) { merge(load_registry(o.registry)); return db; }

    std::string base = fs::exists("libs") ? std::string("libs") : std::string(LIBS_REMOTE);
    if (o.verbose) std::cerr << "registry source: " << base << "/registry\n";
    for (const char* root : { "cpp", "c", "ijr" })
        merge(load_registry(base + "/registry/" + root + ".txt"));
    return db;
}

static Spec parse_spec(const std::string& s) {
    size_t p = s.find("::");
    if (p == std::string::npos) {
        std::cerr << "error: expected <root>::<name>, e.g. cpp::something (got '" << s << "')\n";
        std::exit(1);
    }
    Spec sp; sp.root = s.substr(0, p); sp.name = s.substr(p + 2);
    if (sp.root != "py" && sp.root != "cpp" && sp.root != "c" && sp.root != "ijr") {
        std::cerr << "error: unknown root '" << sp.root << "' (use py, cpp, c or ijr)\n";
        std::exit(1);
    }
    if (sp.name.empty()) { std::cerr << "error: empty package name\n"; std::exit(1); }
    return sp;
}

// ----- lockfile: one line per installed package -----
struct Pkg { std::string spec, source, dest; };

static std::vector<Pkg> read_lock(const std::string& path) {
    std::vector<Pkg> v;
    std::ifstream in(path);
    std::string a, b, c;
    while (in >> a >> b >> c) v.push_back({a, b, c});
    return v;
}

static void write_lock(const std::string& path, const std::vector<Pkg>& v) {
    std::ofstream o(path);
    for (auto& p : v) o << p.spec << " " << p.source << " " << p.dest << "\n";
}

static std::string default_dest(const Spec& sp, const std::string& target) {
    // everything external lives under libs/<root>/<name>
    return target + "/libs/" + sp.root + "/" + sp.name;
}

// ----- the Cython pass for py:: packages (best effort) -----
static void cythonize_py(const std::string& pkgdir, bool dry, bool verbose) {
    if (!fs::exists(pkgdir) && !dry) return;
    std::cout << "  cythonize " << pkgdir << " (best effort)\n";
    if (!have("cython")) {
        std::cout << "  ! cython not found; leaving pure python\n";
        return;
    }
    // Compile each top-level .py into a shared object next to it.
    if (dry) {
        std::cout << "  $ cython -3 <each .py> && gcc -shared -fPIC ... -o <each>.so\n";
        return;
    }
    for (auto& e : fs::directory_iterator(pkgdir)) {
        if (e.path().extension() != ".py") continue;
        std::string py = e.path().string();
        std::string stem = e.path().stem().string();
        std::string c  = py.substr(0, py.size() - 3) + ".c";
        std::string so = py.substr(0, py.size() - 3) + ".so";
        // Cython only accepts clean, statically-analysable Python; if it
        // rejects the file, keep the original .py and move on.
        if (!run("cython -3 " + shell_quote(py) + " -o " + shell_quote(c), dry)) {
            std::cout << "  - " << stem << ": cython cannot compile it (kept .py)\n";
            continue;
        }
        if (!run("gcc -shared -fPIC $(python3-config --includes) " + shell_quote(c) +
                 " -o " + shell_quote(so) + " $(python3-config --ldflags --embed)", dry, verbose)) {
            std::cout << "  - " << stem << ": gcc failed (kept .py)\n";
            continue;
        }
        if (dry) continue;
        // Never shadow a working .py with a broken .so: verify it imports.
        std::string check = "python3 -c \"import sys; sys.path.insert(0, '" + pkgdir +
                            "'); import " + stem + "\" >/dev/null 2>&1";
        if (std::system(check.c_str()) != 0) {
            fs::remove(so); fs::remove(c);
            std::cout << "  - " << stem << ": compiled .so did not import (kept .py)\n";
        } else {
            std::cout << "  + " << stem << ": .py -> .so (converted)\n";
        }
    }
}

static int install(Opts& o) {
    Spec sp = parse_spec(o.spec);
    std::string target = o.target.empty() ? "." : o.target;
    std::string dest;
    if (sp.root == "ijr") {
        dest = target + "/libs/ijr";
    } else {
        dest = default_dest(sp, target);
    }
    fs::create_directories(target);
    fs::create_directories(fs::path(dest).parent_path());

    std::string spec = sp.root + "::" + sp.name;
    std::string source;

    if (sp.root == "py") {
        std::string cmd = "python3 -m pip install " + shell_quote(sp.name) +
                          " --target " + shell_quote(dest) + " --upgrade";
        if (!o.index_url.empty()) cmd += " --index-url " + shell_quote(o.index_url);
        if (!run(cmd, o.dry_run)) { std::cerr << "error: pip install failed\n"; return 1; }
        if (o.cythonize) cythonize_py(dest, o.dry_run, o.verbose);
        source = "pip:" + sp.name;
    } else {
        auto db = load_db(o);
        auto it = db.find(spec);
        if (it == db.end()) {
            std::cerr << "error: '" << spec << "' not found in registry"
                      << (o.registry.empty() ? " (libs/registry)" : " (" + o.registry + ")") << "\n";
            return 1;
        }
        const std::string& url = it->second;
        source = url;
        if (!starts_with(url, "http") && fs::is_directory(url)) {
            // local directory (handy for testing / vendoring a checkout)
            if (sp.root == "ijr") {
                // For ijr packages, flatten: copy library *.ijr files (not *_test.ijr)
                // directly to dest (which is libs/ijr/).
                run("mkdir -p " + shell_quote(dest) + " && find " + shell_quote(url) +
                    " -maxdepth 1 -name '*.ijr' ! -name '*_test.ijr' -exec cp {} " +
                    shell_quote(dest) + " \\;", o.dry_run, o.verbose);
            } else {
                run("mkdir -p " + shell_quote(dest) + " && cp -r " + shell_quote(url) + "/. " + shell_quote(dest), o.dry_run, o.verbose);
            }
        } else if (starts_with(url, "http") && (url.size() > 4 && (url.substr(url.size()-4) == ".git" ||
            url.find("github.com") != std::string::npos))) {
            run("git clone --depth 1 " + shell_quote(url) + " " + shell_quote(dest), o.dry_run, o.verbose);
        } else if (url.size() > 7 && url.substr(url.size()-7) == ".tar.gz") {
            run("mkdir -p " + shell_quote(dest) + " && curl -fsSL " + shell_quote(url) +
                " | tar xz -C " + shell_quote(dest) + " --strip-components=1", o.dry_run, o.verbose);
        } else if (url.size() > 4 && url.substr(url.size()-4) == ".zip") {
            run("mkdir -p " + shell_quote(dest) + " && curl -fsSL " + shell_quote(url) +
                " -o /tmp/jip.zip && unzip -o /tmp/jip.zip -d " + shell_quote(dest), o.dry_run, o.verbose);
        } else {
            run("mkdir -p " + shell_quote(dest) + " && curl -fsSL " + shell_quote(url) +
                " -o " + shell_quote(dest + "/download"), o.dry_run, o.verbose);
        }
        if (sp.root == "ijr")
            std::cout << "  installed into " << dest
                      << " (use `import ijr::" << sp.name << "`)\n";
        else
            std::cout << "  installed into " << dest
                      << " (add -Xcc -I" << dest << "/include to ijr-compile if needed)\n";
    }

    if (!o.dry_run) {
        auto lock = read_lock(target + "/jip.lock");
        bool found = false;
        for (auto& p : lock) if (p.spec == spec) { p.source = source; p.dest = dest; found = true; }
        if (!found) lock.push_back({spec, source, dest});
        write_lock(target + "/jip.lock", lock);
    }
    std::cout << "  done: " << spec << "\n";
    return 0;
}

static int remove_pkg(Opts& o) {
    Spec sp = parse_spec(o.spec);
    std::string target = o.target.empty() ? "." : o.target;
    std::string spec = sp.root + "::" + sp.name;
    auto lock = read_lock(target + "/jip.lock");
    std::vector<Pkg> keep;
    bool removed = false;
    for (auto& p : lock) {
        if (p.spec == spec) {
            removed = true;
            std::cout << "  removing " << p.dest << "\n";
            std::error_code ec; fs::remove_all(p.dest, ec);
        } else keep.push_back(p);
    }
    write_lock(target + "/jip.lock", keep);
    if (!removed) { std::cerr << "not installed: " << spec << "\n"; return 1; }
    std::cout << "  done: removed " << spec << "\n";
    return 0;
}

static int list_pkgs(Opts& o) {
    std::string target = o.target.empty() ? "." : o.target;
    auto lock = read_lock(target + "/jip.lock");
    if (lock.empty()) { std::cout << "(no packages installed)\n"; return 0; }
    std::cout << "installed packages (" << target << "/jip.lock):\n";
    for (auto& p : lock) std::cout << "  " << p.spec << "  <- " << p.source << "\n";
    return 0;
}

static int search(Opts& o) {
    auto db = load_db(o);
    int hits = 0;
    for (auto& kv : db)
        if (kv.first.find(o.spec) != std::string::npos) { std::cout << kv.first << "  " << kv.second << "\n"; ++hits; }
    if (!hits) std::cout << "(no matches for '" << o.spec << "')\n";
    return 0;
}

static int init(Opts& o) {
    std::string target = o.target.empty() ? "." : o.target;
    fs::create_directories(target + "/vendor");
    fs::create_directories(target + "/stdlib");
    if (!fs::exists(target + "/jip.lock")) { std::ofstream(target + "/jip.lock"); }
    std::cout << "initialized project in " << target << " (vendor/, stdlib/, jip.lock)\n";
    return 0;
}

static void usage() {
    std::cout <<
        "jip - the Ijr++ package installer\n\n"
        "usage:\n"
        "  jip install <root>::<name> [--index-url URL] [--registry SRC] [--target DIR] [--dry-run] [-v]\n"
        "  jip remove  <root>::<name> [--target DIR]\n"
        "  jip list    [--target DIR]\n"
        "  jip search  <term> [--registry SRC]\n"
        "  jip init    [--target DIR]\n\n"
        "roots: py (pip + cython) | cpp | c | ijr\n"
        "registry: --registry SRC overrides; default reads libs/registry/{cpp,c,ijr}.txt\n"
        "          (local ./libs if present, else https://github.com/OpenNoorIlm/IjrPP/tree/main/libs)\n"
        "examples:\n"
        "  jip install py::torch --index-url https://pypi.org/simple\n"
        "  jip install cpp::something\n"
        "  jip install c::vulkan\n"
        "  jip install ijr::superb\n";
}

int main(int argc, char** argv) {
    Opts o;
    std::vector<std::string> pos;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto need = [&](const char* what) -> std::string {
            if (i + 1 >= argc) { std::cerr << "error: " << what << " needs an argument\n"; std::exit(1); }
            return argv[++i];
        };
        if (a == "--index-url") o.index_url = need("--index-url");
        else if (a == "--registry") o.registry = need("--registry");
        else if (a == "--target") o.target = need("--target");
        else if (a == "--dry-run" || a == "-n") o.dry_run = true;
        else if (a == "-v" || a == "--verbose") o.verbose = true;
        else if (a == "--no-cython") o.cythonize = false;
        else if (a == "-h" || a == "--help") { usage(); return 0; }
        else if (a == "--version" || a == "-V") { std::cout << "jip 0.4.0\n"; return 0; }
        else if (!a.empty() && a[0] == '-') { std::cerr << "error: unknown option " << a << "\n"; return 1; }
        else pos.push_back(a);
    }
    if (pos.empty()) { usage(); return 0; }
    o.command = pos[0];
    if (pos.size() > 1) o.spec = pos[1];

    if (o.command == "install") {
        if (o.spec.empty()) { std::cerr << "error: install needs <root>::<name>\n"; return 1; }
        return install(o);
    }
    if (o.command == "remove" || o.command == "uninstall") {
        if (o.spec.empty()) { std::cerr << "error: remove needs <root>::<name>\n"; return 1; }
        return remove_pkg(o);
    }
    if (o.command == "list") return list_pkgs(o);
    if (o.command == "search") { if (o.spec.empty()) o.spec = ""; return search(o); }
    if (o.command == "init") return init(o);
    if (o.command == "help") { usage(); return 0; }

    std::cerr << "error: unknown command '" << o.command << "'\n";
    usage();
    return 1;
}
