// Companion stubs for codegen verification.
// The grammar test fragments reference external types/functions (Block,
// Exception, find, super) that a real Ijr++ program would define or import.
// Provide minimal definitions so the generated C++ from those fragments
// compiles. print/printl and user classes (Chunk) are emitted by the
// generator itself, so they are intentionally NOT defined here.
#pragma once
#include <string>
#include <stdexcept>

struct Block { int id; };
struct Exception { std::string message; };
struct Chunk;              // forward-declared; generator defines it when a class is declared

// find: external lookup used in test 02 (returns a Chunk*).
Chunk* find(int id);

// super(): base-class access used in the error-class constructor.
struct super_t { void InMySelf() {} };
super_t super();
