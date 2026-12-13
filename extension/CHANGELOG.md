# Changelog

## 0.6.0

- Version alignment with Ijr++ 0.6.0 (interpreter + notebook release).
- No grammar changes: the 0.5.0 highlighting remains current.

## 0.5.0

- Richer syntax colours: function and method calls, properties, scoped
  names, `new Type`, booleans/null/`#error`, bit-width suffixes.
- Logo in the README and a project icon.
- Packaged and installed for VS Code and VS Code Insiders.


## 0.4.0

- Initial release: syntax highlighting, snippets, completion, hover,
  run/check/compile buttons, diagnostics on save and runtime configuration.
- Supports VS Code and VS Code Insiders.

## 0.7.0

- Grammar for the new language features: `local[T]` types, the `func(...) -> T`
  function type, and the `exp` / `barrier` builtins.
- New snippets: GPU `$kernel`, workgroup kernel (`local`, `$lane`, `barrier`),
  and function values.
