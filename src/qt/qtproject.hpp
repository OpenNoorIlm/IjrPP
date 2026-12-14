#pragma once
// ============================================================
//  Qt project generator - native Qt support for Ijr++
//  Outbuild: emit a CMake project (C++, headers, CMakeLists) for Qt Creator.
//  Inbuilt:  write the same project, then configure and build it against an
//            installed Qt (--qt-folder).
// ============================================================
#include <string>

namespace Ijr {

struct QtProjectOpts {
    std::string name;         // project / application name
    std::string cpp;          // generated C++ for the whole program (has int main)
    std::string project_dir;  // where the Qt project is written
    std::string qt_folder;    // Qt installation root (CMAKE_PREFIX_PATH hint)
    std::string qt_version;   // "5", "6" or "" (auto)
    std::string simd_sdk;     // SIMD target forwarded to the CMake project
    bool debug = false;       // --debug vs --release
    bool console = false;     // QCoreApplication instead of QApplication
    bool qml = false;         // Qt Quick (QML) application instead of widgets
    bool cpp20 = false;       // generated code needs C++20 (await coroutines)
};

// Writes CMakeLists.txt, include/ and src/ into project_dir.
void write_qt_project(const QtProjectOpts& o);

// Configures and builds an already-written project with CMake.
// Returns the built binary path (empty on failure).
std::string build_qt_project(const QtProjectOpts& o, const std::string& build_dir);

} // namespace Ijr
