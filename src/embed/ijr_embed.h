#ifndef IJR_EMBED_H
#define IJR_EMBED_H
// ============================================================
//  Ijr++ embedding API (C ABI).
//  A host application (game engine module, plugin, tool...)
//  keeps an IjrEmbed context and runs Ijr source strings:
//
//      IjrEmbed* ctx = ijr_embed_new();
//      if (ijr_embed_run(ctx, src, "script.ijr") != 0)
//          printl(ijr_embed_last_error(ctx));
//      ijr_embed_free(ctx);
//
//  ijr_embed_run() lexes, parses and interprets `main()` from
//  the string - nothing else: no imports are merged and no C++
//  is generated. It never lets an error escape as an exception:
//  parse and runtime errors end up in ijr_embed_last_error().
// ============================================================

// The Ijr++ runtime ABI this embedding library implements. The same number is
// emitted into generated C++ as IJR_RUNTIME_ABI; docs/runtime_abi.md is the
// inventory of the runtime surface and the compatibility rules.
#ifndef IJR_RUNTIME_ABI
#define IJR_RUNTIME_ABI 1
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct IjrEmbed IjrEmbed;

// Create a context. Returns NULL only if allocation failed.
IjrEmbed* ijr_embed_new(void);

// The runtime ABI version as a number (equal to IJR_RUNTIME_ABI).
int ijr_embed_runtime_abi(void);

// Lex, parse and run main() from `source`.
// `filename` is only used in error messages and may be NULL.
// Returns 0 on success; nonzero on a parse/runtime error (the
// message is then in ijr_embed_last_error). A nonzero value is
// also returned when main() itself returns one - check
// ijr_embed_last_error() to tell the two apart.
// Not thread-safe: stderr is captured while the program runs,
// so serialize calls on one process (one context per host).
int ijr_embed_run(IjrEmbed* ctx, const char* source, const char* filename);

// The last error message, or "" when the last run was fine.
// Owned by the context; valid until the next run or free.
const char* ijr_embed_last_error(IjrEmbed* ctx);

// Destroy a context (NULL is allowed).
void ijr_embed_free(IjrEmbed* ctx);

#ifdef __cplusplus
}
#endif

#endif // IJR_EMBED_H
