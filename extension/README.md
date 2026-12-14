# Ijr++ for VS Code

![Ijr++](images/icon.png)

Language support for [Ijr++](https://github.com/OpenNoorIlm/IjrPP), a small
statically typed language that compiles to C++17.

Works in both **VS Code** and **VS Code Insiders**.

## Features

- **Syntax highlighting** for `.ijr` and `.rsijr` files: keywords, types,
  classes/functions, `$`/`@` sigils (`$comptime`, `$lane`, `$insn`, `$atomic`,
  `$fence`, `$thread`, `$syscall`, `$align`, `$packed`, `$section`, ...),
  `$b'` bit widths, f-strings, backtick comments, compound assignment,
  template calls, `p->member`, `include <...>` headers and operators.
- **Snippets** for `main`, functions, classes, generic classes, error classes,
  properties, signals, loops, imports, SIMD, GPU/workgroup kernels, `where`
  constraints, `$comptime` blocks, atomics, threads, testbenches and more.
- **Auto-completion** for keywords, types, builtins (`printl`, `input_int`,
  `SIMD`, `barrier`, ...), compound assignment operators and snippets.
- **Hover help** for keywords, sigils and builtins.
- **Run / Check / Compile buttons** in the editor title bar and as CodeLens
  above `func main`.
- **Diagnostics**: `ijr-compile --check` runs on save and errors appear in the
  Problems panel.
- **Runtime configuration**: `Ijr++: Configure Runtime` finds or asks for the
  compiler path; a status bar item shows the current compiler.

## Requirements

An Ijr++ compiler on your machine: `ijr-compile` / `ijr-parse` on `PATH`, or
`~/IjrPP/bin/ijr` from the Ijr-Installer. Configure it with
`Ijr++: Configure Runtime` if it's somewhere else.

## Settings

| Setting | Default | Meaning |
|---|---|---|
| `ijr.compilerPath` | `ijr-compile` | Compiler path or command |
| `ijr.compilerArgs` | `[]` | Extra compiler flags (e.g. `--simd-sdk amd`) |
| `ijr.outputDirectory` | `""` | Where binaries go (empty = next to the source) |
| `ijr.useTerminal` | `true` | Run programs in the integrated terminal |
| `ijr.diagnosticsOnSave` | `true` | Check on save and show Problems |
| `ijr.runOnSave` | `false` | Compile + run on every save |

## Build and install

```sh
cd extension
vsce package                    # produces ijrpp-0.9.0.vsix
code --install-extension ijrpp-0.9.0.vsix
code-insiders --install-extension ijrpp-0.9.0.vsix
```

## License

GPL-3.0.
