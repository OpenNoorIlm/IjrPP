# What's new in Ijr++ (Dec 15 wave)

Everything below is landed in `main` and covered by the test suite.

## Language - new

- **`await` / coroutines.** `AwaitExpr`, stackful-fiber suspension in the
  interpreter, and `ijr::Awaitable`/`AwaitSource` in the compiled runtime.
  Functions that await become real `Task<T>` coroutines (`-std=c++20` is
  selected only for programs that use await); async propagation runs to a
  fixpoint. The interpreter also has a cooperative host-driven driver
  (`runCooperative`, `stepAwait`, `resume`, multiple runs with per-run
  bindings), which is what lets Godot suspend a script across frames.
- **Generic constraints**: `where T: Base` on functions *and* classes.
- **C type words**: `const unsigned char*`, `unsigned long long`,
  `signed short`, `char`, `char**` - exact C types with no cast.
- **Compound assignment**: `+= -= *= /= %= &= |= ^= <<= >>=`.
- **Multi-argument template calls**: `std::map[int, str]()`.
- **`!x`** as a synonym for `not x`.
- **Header interop**: real C/C++ headers are callable (`free(p)` as a
  call, `using @std`, `p->member`, quoted includes, `ext::` bindings).
- **Runtime ABI** (`docs/runtime_abi.md`, version 4, checked by
  `make runtime-abi-test`) and a **C embedding API**
  (`src/embed/ijr_embed.h`: `ijr_embed_new/run/last_error/free`).

## Language - fixed

- **Compiled f-strings** were emitted as raw text; they now interpolate
  through `ijr::fmt` exactly like the interpreter.
- **The interpreter now matches the compiled backend**: `int` is 32-bit
  (wrapping), `s[i]` is a C++ char, arrays and objects copy on store,
  pointers keep identity (`q = p`, `*p = x`, pointer equality/ordering),
  string mutation writes back, operator overloads dispatch, inherited
  initializers run, and `ref` locals bind real cells.
- **Signed overflow is defined**: generated builds pass `-fwrapv`.
- **String escapes** agree byte-for-byte in both backends.
- A declaration like `char buf[4]` is now a clear error (use
  `array[char]`) instead of silently dropping the `[4]`.
- An `if` body that is only a comment no longer breaks the following
  `else`.
- `--module-path` reaches `ijr-compile test` (both the testbench's
  pre-validation loader and the sanitizer build).
- Concurrent `ijr-compile test` runs no longer collide (per-process temp
  files).
- `p->member` works inside call arguments (`f(s->field)`) and
  `array[T]()` works in expression position (`return array[int]()`).
- A failed Godot reload no longer wipes a script's methods.

## Tools and docs

- `--module-path <dir>` (repeatable) and it now also works in `test`
  mode; the sanitizer runner forwards `--link` flags and uses unique temp
  files so concurrent runs never collide.
- The installed `~/IjrPP` home and the VS Code extension (0.9.0) are up
  to date with the language.

## Libraries (Python 3.14 stdlib port)

About 90 pure-Ijr++ packages, including `json`, `re` (a real backtracking
engine), `hashlib`, `struct`, `pickle`, `logging`, `pathlib`, `decimal`,
`datetime`, `xml`, `http`, `urllib`, `email`, `hmac`, `glob`, `codecs`,
`pstats`, `templatelib`, and more - see `libraries/catalog.txt`, with
`libraries/PORT_STATUS.md` recording every skip and why, and an
integration test that imports all of them in one program.

- **`web`**: a complete HTTP/1.1 + HTTP/2 (h2c and TLS) + WebSocket server
  and router - HPACK (static, dynamic, Huffman), multiplexing, flow
  control, server push, weighted priority, TLS/mTLS/ALPN, workers,
  keep-alive, chunked bodies, middleware, a fuzzed parser suite and load
  tests.

## Notebook

Main/normal/markdown cells, a persistent Jupyter-style kernel
(`kernel.json`, `kernel.ijr`, `ijr-interpreter --kernel`), interruptible
cells, `.ipynb` import/export, ordered rich outputs (HTML, JSON, LaTeX,
images incl. JPEG/SVG, attachments), ANSI color rendering.

## IjrSDK

- Persistent GPU session (about 0.3 ms per dispatch), zero-copy GEM
  userptr input *and* output buffers, grid-stride kernels for any size,
  and a full float32 kernel catalog plus a growing float64 one
  (`add/mul/sub/div/sqrt/relu/scale/neg/abs/max/min/exp/log/softmax/
  matmul/sum/dot`), with double-precision `Tensor64`/`Device64` (CPU and
  a SIMD backend) and `Tensor::borrow`/`slice` no-copy views.

## torch_ijrsdk

- A real PyTorch `PrivateUse1` device named `ijrsdk` (C++ allocator,
  `DeviceGuardImpl`, aten kernels calling IjrSDK directly, device RNG,
  view aliasing), f32/f64/f16/bf16, a bulk-copy ABI (up to 15.8x on large
  ops), 15+ autograd ops, `nn` layers, an Adam demo whose optimizer math
  runs through IjrSDK, and an attention demo matched against ATen.

## Godot

Ijr++ as a native scripting language for Godot 4.9 (a built-in module,
not a GDExtension) - published at
https://github.com/OpenNoorIlm/Godot-IjrPP: `.ijr` scripts attach to
nodes and run (`_ready`, `_process`, signals, properties with hints,
typed RPC in both directions, `@tool`, hot reload, multi-class files,
cross-frame `await`, `call_async`, a working debugger with breakpoints,
locals and eval-in-frame, and editor completion/documentation).
