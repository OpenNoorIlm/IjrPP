// Language features for the Ijr++ VS Code extension.
// Outline, folding, go-to-definition, hover, completion and semantic tokens.
'use strict';

const vscode = require('vscode');
const path = require('path');
const { KEYWORDS, TYPE_WORDS, parseDocument, formatText, findIdentifiers } = require('./parser');

// ---------------------------------------------------------------- document model

const MODEL_CACHE = new WeakMap();

function modelFor(document) {
    const cached = MODEL_CACHE.get(document);
    if (cached && cached.version === document.version) return cached.model;
    const model = parseDocument(document.getText());
    MODEL_CACHE.set(document, { version: document.version, model });
    return model;
}

function lineText(model, line) {
    return model.lines[line] || '';
}

function wordAt(document, position) {
    const range = document.getWordRangeAtPosition(position, /[$@]?[A-Za-z_][A-Za-z0-9_]*/);
    if (!range) return null;
    return { word: document.getText(range), range };
}

function rangeFor(declaration, name) {
    const length = (name || declaration.name).length;
    return new vscode.Range(declaration.line, declaration.column, declaration.line, declaration.column + length);
}

// ---------------------------------------------------------------- outline

const SYMBOL_KINDS = {
    class: vscode.SymbolKind.Class,
    error: vscode.SymbolKind.Class,
    struct: vscode.SymbolKind.Struct,
    function: vscode.SymbolKind.Function,
    method: vscode.SymbolKind.Method,
    constructor: vscode.SymbolKind.Constructor,
    destructor: vscode.SymbolKind.Method,
    property: vscode.SymbolKind.Property,
    signal: vscode.SymbolKind.Event,
    field: vscode.SymbolKind.Field
};

class IjrDocumentSymbolProvider {
    provideDocumentSymbols(document) {
        const model = modelFor(document);
        const roots = [];
        const stack = [];
        for (const declaration of model.declarations) {
            if (!SYMBOL_KINDS[declaration.kind]) continue;
            while (stack.length && declaration.line > stack[stack.length - 1].declaration.endLine) stack.pop();
            const endLine = Math.max(declaration.line, declaration.endLine);
            const endColumn = lineText(model, endLine).length;
            const symbol = new vscode.DocumentSymbol(
                declaration.name,
                declaration.detail || declaration.kind,
                SYMBOL_KINDS[declaration.kind],
                new vscode.Range(declaration.line, 0, endLine, endColumn),
                rangeFor(declaration)
            );
            if (stack.length) stack[stack.length - 1].symbol.children.push(symbol);
            else roots.push(symbol);
            stack.push({ declaration, symbol });
        }
        return roots;
    }
}

// ---------------------------------------------------------------- folding

function nextFoldedLine(lines, from) {
    for (let i = from; i < lines.length; i++) {
        const text = lines[i];
        if (text.trim()) return i;
    }
    return -1;
}

class IjrFoldingRangeProvider {
    provideFoldingRanges(document) {
        const model = modelFor(document);
        const ranges = [];
        const seen = new Set();
        const push = (start, end, kind) => {
            if (end <= start) return;
            const key = start + ':' + end;
            if (seen.has(key)) return;
            seen.add(key);
            ranges.push(new vscode.FoldingRange(start, end, kind));
        };

        for (const declaration of model.declarations) {
            if (declaration.endLine > declaration.line) push(declaration.line, declaration.endLine, 'region');
        }

        // Comment regions: ` region ... ` endregion
        let regionStart = -1;
        for (let i = 0; i < model.lines.length; i++) {
            const line = model.lines[i];
            if (/^\s*`\s*region\b/.test(line)) regionStart = i;
            else if (/^\s*`\s*endregion\b/.test(line) && regionStart >= 0) {
                push(regionStart, i, 'comment');
                regionStart = -1;
            }
        }

        // Consecutive import / comment blocks.
        let blockStart = -1;
        let blockKind = null;
        const flush = (end) => {
            if (blockStart >= 0 && end - blockStart >= 1) push(blockStart, end, blockKind);
            blockStart = -1;
            blockKind = null;
        };
        for (let i = 0; i < model.lines.length; i++) {
            const trimmed = model.lines[i].trim();
            let kind = null;
            if (/^(import|using|include|from)\b/.test(trimmed)) kind = 'imports';
            else if (trimmed.startsWith('`') && !/^\s*`\s*(region|endregion)\b/.test(trimmed)) kind = 'comment';
            if (kind !== blockKind) {
                flush(i - 1);
                if (kind) {
                    blockStart = i;
                    blockKind = kind;
                }
            } else if (!kind) {
                flush(i - 1);
            }
        }
        flush(model.lines.length - 1);

        // Generic indentation blocks (if / for / while / else / get / set ...).
        const declared = new Set(model.declarations.filter((d) => d.endLine > d.line).map((d) => d.line));
        for (let i = 0; i < model.lines.length; i++) {
            if (declared.has(i)) continue;
            const code = model.lines[i].replace(/`.*$/, '');
            if (!/:\s*$/.test(code)) continue;
            const next = nextFoldedLine(model.lines, i + 1);
            if (next < 0) continue;
            const indent = (code.match(/^\s*/) || [''])[0].length;
            const nextIndent = (model.lines[next].match(/^\s*/) || [''])[0].length;
            if (nextIndent <= indent) continue;
            let end = next;
            for (let j = next; j < model.lines.length; j++) {
                const text = model.lines[j];
                if (!text.trim()) continue;
                const ind = (text.match(/^\s*/) || [''])[0].length;
                if (ind <= indent) break;
                end = j;
            }
            push(i, end, 'region');
        }
        return ranges;
    }
}

// ---------------------------------------------------------------- workspace index

class WorkspaceIndex {
    constructor() {
        this.entries = new Map();
        this.scanning = null;
        this.enabled = true;
    }

    invalidate(uri) {
        if (uri) this.entries.delete(uri.toString());
        else this.entries.clear();
    }

    async ensure() {
        if (!this.enabled) return;
        if (this.scanning) return this.scanning;
        const folders = vscode.workspace.workspaceFolders || [];
        if (!folders.length) return;
        this.scanning = (async () => {
            const files = await vscode.workspace.findFiles('**/*.{ijr,rsijr}', '**/{node_modules,.git,build,out,dist}/**', 1000);
            for (const uri of files) {
                const key = uri.toString();
                if (this.entries.has(key)) continue;
                try {
                    const bytes = await vscode.workspace.fs.readFile(uri);
                    if (bytes.length > 512 * 1024) continue;
                    const model = parseDocument(Buffer.from(bytes).toString('utf8'));
                    const declarations = model.declarations.filter((d) => d.container === null &&
                        (d.kind === 'class' || d.kind === 'error' || d.kind === 'struct' || d.kind === 'function'));
                    this.entries.set(key, { uri, declarations });
                } catch (_) { /* unreadable file */ }
            }
        })().finally(() => { this.scanning = null; });
        return this.scanning;
    }

    async lookup(name, excludeUri) {
        await this.ensure();
        const locations = [];
        for (const entry of this.entries.values()) {
            if (excludeUri && entry.uri.toString() === excludeUri.toString()) continue;
            for (const d of entry.declarations) {
                if (d.name !== name) continue;
                locations.push(new vscode.Location(entry.uri, new vscode.Range(d.line, d.column, d.line, d.column + name.length)));
                if (locations.length >= 50) return locations;
            }
        }
        return locations;
    }
}

// ---------------------------------------------------------------- definition

class IjrDefinitionProvider {
    constructor(index) {
        this.index = index;
    }

    async provideDefinition(document, position) {
        const hit = wordAt(document, position);
        if (!hit) return null;
        const { word, range } = hit;
        const name = word.replace(/^[$@]/, '');
        const model = modelFor(document);

        const sameLine = model.declarations.find((d) => d.line === position.line &&
            d.name === name && rangeFor(d).contains(position));
        if (sameLine) return new vscode.Location(document.uri, rangeFor(sameLine));

        const local = [];
        const globals = [];
        for (const declaration of model.declarations) {
            if (declaration.name !== name) continue;
            const location = new vscode.Location(document.uri, rangeFor(declaration));
            if (declaration.kind === 'variable' || declaration.kind === 'field' ||
                declaration.kind === 'property' || declaration.kind === 'signal') {
                if (declaration.line <= position.line) local.push({ line: declaration.line, location });
            } else {
                globals.push(location);
            }
        }
        for (const parameter of model.parameters) {
            if (parameter.name === name && parameter.line <= position.line) {
                local.push({
                    line: parameter.line,
                    location: new vscode.Location(document.uri,
                        new vscode.Range(parameter.line, parameter.column, parameter.line, parameter.column + name.length))
                });
            }
        }
        if (globals.length) return globals;
        if (local.length) {
            local.sort((a, b) => b.line - a.line);
            return local[0].location;
        }

        const remote = await this.index.lookup(name, document.uri);
        return remote.length ? remote : null;
    }
}

// ---------------------------------------------------------------- hover

const HOVER_DOCS = {
    func: 'Declares a function:\n```ijr\nfunc name(Type(param)) -> Ret:\n```',
    class: 'Declares a class. Class parameters become fields.',
    data: 'Declares a plain data type.',
    inherits: '`inherits: A, B` derives from one or more base classes.',
    self: '`child: self` is the implicit `this` parameter of a method.',
    SELF: '`SELF` is the current class type.',
    ref: '`ref T(x)` passes by reference (`T&`).',
    out: '`out T(x)` is an output parameter (`T&`).',
    scoped: '`scoped T(x)` is an RAII-scoped declaration.',
    signal: '`signal name: T` declares a signal; emit it with `emit name(args)`.',
    emit: '`emit name(args)` fires a signal.',
    property: 'Declares a property with `get:` and `set(v):` bodies.',
    where: '`where T: Base` constrains a generic parameter: T must be Base or inherit from it.',
    await: '`await expr` waits for an awaitable handle and yields its value. A function containing `await` is resumable.',
    in: '`for x in xs:` iterates a range or container.',
    get: '`get:` is the property getter body.',
    set: '`set(v):` is the property setter body.',
    InMySelf: '`func InMySelf(child: self, ...)` is a constructor.',
    Del: '`func Del(child: self)` is a destructor.',
    void: '`void` / `nothing` means no return value.',
    nothing: '`nothing` is the no-value return type.',
    int: '`int` is a 32-bit signed integer (wraps two\'s-complement on overflow).',
    float: '`float` is floating point (`float` / `double` in C++).',
    double: '`double` is double-precision floating point.',
    str: '`str` is text (`std::string`).',
    bool: '`bool` is `true` / `false`.',
    char: '`char` is a C character type (`char*` is a C string).',
    auto: '`auto` lets the compiler deduce the type (multi-value returns).',
    SIMD: '`SIMD::int` is a SIMD lane vector (see `--simd-sdk`).',
    Dyn: '`Dyn` is a dynamic value (int, double, string or bool).',
    Any: '`Any` can hold any value (std::any).',
    IjrBig: '`IjrBig` is an arbitrary-width integer (`b\'IDK`).',
    input: '`input()` reads a line; `inputl(prompt)` prints the prompt first.',
    inputl: '`inputl(prompt)` prints the prompt and reads a line.',
    input_int: '`input_int(prompt)` reads a line and converts it to int.',
    input_float: '`input_float(prompt)` reads a line and converts it to float.',
    print: '`print(...)` writes to stdout without a newline (variadic).',
    printl: '`printl(...)` writes to stdout with a newline (variadic).',
    comptime: '`$comptime` is compile-time: `$comptime T x = e` (constexpr), `$comptime if` (if constexpr) and `$comptime:` (a block of constexpr declarations).',
    typename: '`$typename(T)` is the Ijr spelling of a type, as a string.',
    fields: '`$fields(T)` is the field names of a class, as `array[str]`.',
    lane: '`$lane` is the wave lane id inside a `$kernel`: the hardware lane on the GPU, `i % 64` on the CPU.',
    insn: '`$insn(name, x)` is an exact instruction: popcnt, clz, ctz, bswap, pause, nop, rdtsc.',
    atomic: '`$atomic x += n` is a lock-free read-modify-write (integer/pointer).',
    fence: '`$fence` is a memory fence; `$fence(acquire|release|acq_rel|seq_cst)` picks the order.',
    thread: '`$thread t = f(args)` starts a thread; wait for it with `$join t`.',
    join: '`$join t` waits for a thread started with `$thread t = ...`.',
    syscall: '`$syscall(n, args...)` is a direct kernel syscall (x86-64 Linux).',
    align: '`$align(N)` aligns a class (whole object) or a field to N bytes.',
    packed: '`$packed` removes padding between class members.',
    bits: '`$bits(N)` declares an N-bit bitfield; the declared type gives the signedness.',
    section: '`$section("name")` places a function or static field in a linker section.',
    export: '`$export` gives a free function C linkage and default visibility.',
    cc: '`$cc(sysv|ms|fast|std|cdecl)` sets a function calling convention.',
    naked: '`$naked` removes the prologue/epilogue; the body must be instruction-only.',
    kernel: '`$kernel` marks a GPU kernel; it stays a normal function on the CPU/SIMD/interpreter backends.',
    local: '`local[T]` is workgroup-shared memory inside a `$kernel` (LDS on the GPU).',
    barrier: '`barrier()` synchronises the workgroup lanes (s_barrier on the GPU, no-op on the CPU).',
    exp: '`exp(x)` is e raised to x (also a GPU kernel builtin).',
    super: '`super()` calls the base implementation in a constructor.',
    Error: 'The built-in error type.',
    Risk: '`@Risk Try func` marks a function that may raise; `@Risk Except` marks a handler.',
    Try: '`@Risk Try func` marks a guarded function.',
    Except: '`@Risk Except` marks an error handler.',
    '#error': 'Inside an `else (...)` arm, `#error` is the caught error value.'
};

function markdownFor(declaration, model) {
    const lines = [];
    if (declaration.signature) {
        lines.push('```ijr');
        lines.push(declaration.signature.trim());
        lines.push('```');
    }
    const summary = [];
    if (declaration.kind === 'class' || declaration.kind === 'error' || declaration.kind === 'struct') summary.push('Ijr++ ' + declaration.kind);
    else if (declaration.kind === 'function' || declaration.kind === 'method' || declaration.kind === 'constructor' || declaration.kind === 'destructor') {
        summary.push('Ijr++ ' + declaration.kind + (declaration.detail && declaration.detail.startsWith('->') ? ' ' + declaration.detail : ''));
    } else if (declaration.type) summary.push('`' + declaration.name + ': ' + declaration.type + '`');
    else summary.push('Ijr++ ' + declaration.kind);
    lines.push(summary.join(' '));
    if (declaration.container) lines.push('Member of `' + declaration.container + '`.');
    if (declaration.doc) lines.push('', declaration.doc);
    return lines.join('\n');
}

class IjrHoverProvider {
    provideHover(document, position) {
        const hit = wordAt(document, position);
        if (!hit) return null;
        const { word, range } = hit;
        const name = word.replace(/^[$@]/, '');
        const model = modelFor(document);
        const sections = [];

        const declarations = model.declarations.filter((d) => d.name === name && d.line <= position.line);
        if (declarations.length) {
            declarations.sort((a, b) => b.line - a.line);
            sections.push(markdownFor(declarations[0], model));
        } else {
            const parameter = model.parameters.filter((p) => p.name === name && p.line <= position.line).sort((a, b) => b.line - a.line)[0];
            if (parameter) {
                sections.push('```ijr\n' + parameter.signature.trim() + '\n```');
                sections.push('`' + parameter.name + ': ' + (parameter.type || 'parameter') + '` in `' + parameter.container + '`');
            }
        }

        const docs = HOVER_DOCS[word] || HOVER_DOCS[name];
        if (docs) sections.push(docs);
        if (!sections.length) return null;
        const markdown = new vscode.MarkdownString(sections.join('\n\n'));
        markdown.isTrusted = false;
        return new vscode.Hover(markdown, range);
    }
}

// ---------------------------------------------------------------- completion

const COMPLETION_KEYWORDS = [
    'func', 'class', 'data', 'ERROR', 'Public', 'Private', 'Protected', 'Custom',
    'static', 'self', 'SELF', 'inherits', 'return', 'if', 'else', 'for', 'while',
    'break', 'continue', 'import', 'using', 'include', 'from', 'as', 'new',
    'alloc', 'free', 'delete', 'signal', 'emit', 'property', 'ref', 'out', 'scoped',
    'and', 'or', 'not', 'true', 'false', 'null', 'Risk', 'Try', 'Except', 'call',
    'simd', 'super', 'temp', 'where', 'local', 'get', 'set', 'await', 'in'
];

const COMPLETION_TYPES = [
    'int', 'float', 'str', 'bool', 'void', 'nothing', 'auto', 'array', 'Dyn',
    'Any', 'IjrBig', 'SIMD', 'local', 'double', 'const', 'unsigned', 'signed',
    'long', 'short', 'char', 'size_t'
];

const COMPLETION_BUILTINS = [
    'print', 'printl', 'input', 'inputl', 'input_int', 'input_float',
    'str', 'int', 'float', 'bool', 'exp', 'barrier', 'sizeof', 'alignof',
    'offsetof'
];

const COMPOUND_OPS = ['+=', '-=', '*=', '/=', '%=', '&=', '|=', '^=', '<<=', '>>='];

const SIGILS = [
    '$comptime', '$typename', '$fields', '$lane', '$insn', '$atomic', '$fence',
    '$thread', '$join', '$syscall', '$align', '$packed', '$bits', '$section',
    '$export', '$cc', '$naked', '$kernel', '$SIMD', '$DYN', '$ANY', '$QML',
    '$alloc', '$balloc', '$move', '$const', '$volatile'
];

function snippetItem(label, body, detail) {
    const item = new vscode.CompletionItem(label, vscode.CompletionItemKind.Snippet);
    item.insertText = new vscode.SnippetString(body);
    item.detail = detail;
    return item;
}

const COMPLETION_KINDS = {
    class: vscode.CompletionItemKind.Class,
    error: vscode.CompletionItemKind.Class,
    struct: vscode.CompletionItemKind.Struct,
    function: vscode.CompletionItemKind.Function,
    method: vscode.CompletionItemKind.Method,
    constructor: vscode.CompletionItemKind.Constructor,
    destructor: vscode.CompletionItemKind.Method,
    property: vscode.CompletionItemKind.Property,
    signal: vscode.CompletionItemKind.Event,
    field: vscode.CompletionItemKind.Field,
    variable: vscode.CompletionItemKind.Variable,
    parameter: vscode.CompletionItemKind.Variable
};

class IjrCompletionProvider {
    provideCompletionItems(document, position) {
        const model = modelFor(document);
        const items = [];
        const seen = new Set();
        const add = (item) => {
            if (seen.has(item.label)) return;
            seen.add(item.label);
            items.push(item);
        };

        for (const b of COMPLETION_BUILTINS) {
            const it = new vscode.CompletionItem(b, vscode.CompletionItemKind.Function);
            it.detail = 'Ijr++ builtin';
            it.sortText = '1' + b;
            add(it);
        }
        for (const k of COMPLETION_KEYWORDS) {
            const it = new vscode.CompletionItem(k, vscode.CompletionItemKind.Keyword);
            it.sortText = '2' + k;
            add(it);
        }
        for (const t of COMPLETION_TYPES) {
            const it = new vscode.CompletionItem(t, vscode.CompletionItemKind.TypeParameter);
            it.sortText = '3' + t;
            add(it);
        }
        for (const op of COMPOUND_OPS) {
            const it = new vscode.CompletionItem(op, vscode.CompletionItemKind.Operator);
            it.detail = 'Compound assignment';
            it.sortText = '4' + op;
            add(it);
        }
        for (const declaration of model.declarations) {
            const kind = COMPLETION_KINDS[declaration.kind];
            if (!kind) continue;
            const it = new vscode.CompletionItem(declaration.name, kind);
            it.detail = declaration.detail || declaration.kind;
            if (declaration.type) it.detail = declaration.type;
            it.documentation = declaration.doc || undefined;
            it.sortText = '0' + declaration.name;
            add(it);
        }
        for (const parameter of model.parameters) {
            const it = new vscode.CompletionItem(parameter.name, vscode.CompletionItemKind.Variable);
            it.detail = (parameter.type || 'parameter') + ' parameter';
            it.sortText = '0' + parameter.name;
            add(it);
        }
        for (const sigil of SIGILS) {
            const it = new vscode.CompletionItem(sigil, vscode.CompletionItemKind.Keyword);
            it.detail = 'Ijr++ sigil';
            it.sortText = '2' + sigil;
            add(it);
        }

        add(snippetItem('main', 'func main() -> int:\n    ${0:return 0}\n', 'Ijr++ program entry point'));
        add(snippetItem('func', 'func ${1:name}(${2:int(x)}) -> ${3:int}:\n    ${0:return $2}\n', 'Function declaration'));
        add(snippetItem('class', 'Public class ${1:Name}(${2:int(value)}):\n    Public func ${3:method}(child: self) -> ${4:int}:\n        ${0:return self.value}\n', 'Class declaration'));
        add(snippetItem('if', 'if ${1:cond}:\n    ${0:}\n', 'If statement'));
        add(snippetItem('for', 'for (int ${1:i} = 0; $1 < ${2:n}; $1++):\n    ${0:}\n', 'C-style for loop'));
        add(snippetItem('forin', 'for ${1:x} in ${2:xs}:\n    ${0:}\n', 'Range-based for loop'));
        add(snippetItem('while', 'while ${1:cond}:\n    ${0:}\n', 'While loop'));
        add(snippetItem('import', 'import ${1:ijr}::${0:module}', 'Import a module'));
        add(snippetItem('printl', 'printl(${0:value})', 'Print with newline'));
        add(snippetItem('input', '${1:int} ${2:a} = input_int("${3:a = }")', 'Read user input'));
        add(snippetItem('where', 'where ${1:T}: ${2:Base}', 'Generic constraint'));
        add(snippetItem('comptime', '$comptime ${1:int} ${2:N} = ${0:4096}', 'Compile-time constant'));
        add(snippetItem('comptimeif', '$comptime if ${1:cond}:\n    ${2:}\nelse:\n    ${0:}\n', 'Compile-time branch'));
        add(snippetItem('await', '${1:int} ${2:v} = await ${0:call()}', 'Await a value'));
        add(snippetItem('lambda', '|${1:x}| ${0:x * 2}', 'Lambda'));
        return items;
    }
}

// ---------------------------------------------------------------- semantic tokens

const TOKEN_TYPES = [
    'keyword', 'type', 'function', 'method', 'property', 'variable', 'parameter',
    'string', 'number', 'comment', 'operator', 'decorator', 'macro'
];
const TOKEN_MODIFIERS = ['declaration', 'definition', 'readonly'];
const TOKEN_LEGEND = new vscode.SemanticTokensLegend(TOKEN_TYPES, TOKEN_MODIFIERS);
const TOKEN_TYPE_INDEX = Object.fromEntries(TOKEN_TYPES.map((t, i) => [t, i]));
const DECLARATION_MODIFIER = 1 << TOKEN_MODIFIERS.indexOf('declaration');
const READONLY_MODIFIER = 1 << TOKEN_MODIFIERS.indexOf('readonly');

const TOKEN_KIND = {
    class: ['type', DECLARATION_MODIFIER],
    error: ['type', DECLARATION_MODIFIER],
    struct: ['type', DECLARATION_MODIFIER],
    function: ['function', DECLARATION_MODIFIER],
    method: ['method', DECLARATION_MODIFIER],
    constructor: ['method', DECLARATION_MODIFIER],
    destructor: ['method', DECLARATION_MODIFIER],
    property: ['property', DECLARATION_MODIFIER],
    signal: ['property', DECLARATION_MODIFIER],
    field: ['property', DECLARATION_MODIFIER],
    variable: ['variable', DECLARATION_MODIFIER],
    parameter: ['parameter', DECLARATION_MODIFIER]
};

const TOKEN_RE = /(`.*$)|\b(f?)("(?:[^"\\]|\\.)*")|(0[xX][0-9A-Fa-f]+|0[bB][01]+|\d+(?:\.\d+)?(?:[eE][+-]?\d+)?)|\$[A-Za-z_]\w*|@[A-Za-z_]\w*|[A-Za-z_]\w*|->&?|\+\+|--|<<=|>>=|[-+*/%&|^]=|:=|::|==|!=|<=|>=|<<|>>|\.\.\.?|[-+*/%<>=!&|?:.~^]/g;

class IjrSemanticTokensProvider {
    provideDocumentSemanticTokens(document) {
        const model = modelFor(document);
        const names = new Map();
        for (const declaration of model.declarations) {
            names.set(declaration.line + ':' + declaration.column, TOKEN_KIND[declaration.kind] || ['variable', DECLARATION_MODIFIER]);
        }
        for (const parameter of model.parameters) {
            names.set(parameter.line + ':' + parameter.column, ['parameter', DECLARATION_MODIFIER]);
        }
        const builder = new vscode.SemanticTokensBuilder(TOKEN_LEGEND);

        for (let lineNumber = 0; lineNumber < model.lines.length; lineNumber++) {
            const line = model.lines[lineNumber];
            TOKEN_RE.lastIndex = 0;
            let match;
            while ((match = TOKEN_RE.exec(line))) {
                const text = match[0];
                const start = match.index;
                let type = null;
                let modifiers = 0;
                if (match[1]) {
                    type = 'comment';
                } else if (match[3]) {
                    type = 'string';
                    if (match[2]) {
                        builder.push(lineNumber, start, 1, TOKEN_TYPE_INDEX.keyword, 0);
                        builder.push(lineNumber, start + 1, text.length - 1, TOKEN_TYPE_INDEX.string, 0);
                        continue;
                    }
                } else if (match[4]) {
                    type = 'number';
                } else if (text.startsWith('$')) {
                    type = 'macro';
                } else if (text.startsWith('@')) {
                    type = 'decorator';
                } else if (/^[A-Za-z_]/.test(text)) {
                    const key = lineNumber + ':' + start;
                    if (names.has(key)) {
                        [type, modifiers] = names.get(key);
                    } else if (KEYWORDS.has(text)) {
                        type = 'keyword';
                    } else {
                        let before = start - 1;
                        while (before >= 0 && line[before] === ' ') before--;
                        let after = start + text.length;
                        while (after < line.length && line[after] === ' ') after++;
                        if (line[before] === '.') type = line[after] === '(' ? 'method' : 'property';
                        else if (TYPE_WORDS.has(text)) type = 'type';
                        else if (line[after] === '(') type = 'function';
                        else if (/^[A-Z]/.test(text)) type = 'type';
                        else type = 'variable';
                    }
                } else {
                    type = 'operator';
                }
                if (!type) continue;
                builder.push(lineNumber, start, text.length, TOKEN_TYPE_INDEX[type], modifiers);
            }
        }
        return builder.build();
    }
}

// ---------------------------------------------------------------- formatting

function formatWholeDocument(document) {
    return formatText(document.getText());
}

class IjrFormattingProvider {
    provideDocumentFormattingEdits(document) {
        const before = document.getText();
        const after = formatWholeDocument(document);
        if (before === after) return [];
        return [vscode.TextEdit.replace(new vscode.Range(0, 0, document.lineCount, 0), after)];
    }

    provideDocumentRangeFormattingEdits(document, range) {
        const eol = document.getText().includes('\r\n') ? '\r\n' : '\n';
        const original = document.getText().split(/\r?\n/);
        const formatted = formatWholeDocument(document).split(/\r?\n/);
        const first = Math.max(0, range.start.line);
        let last = range.end.line;
        if (range.end.character === 0 && last > first) last -= 1;
        last = Math.min(last, original.length - 1);
        const slice = formatted.slice(first, last + 1);
        const changed = slice.some((line, i) => line !== original[first + i]);
        if (!changed) return [];
        return [vscode.TextEdit.replace(
            new vscode.Range(first, 0, last, original[last].length),
            slice.join(eol)
        )];
    }
}

// ---------------------------------------------------------------- rename

const SIGIL_NAMES = new Set(SIGILS.map((s) => s.replace(/^\$/, '')));

function renameTarget(document, position) {
    const hit = wordAt(document, position);
    if (!hit) throw new Error('Nothing to rename here.');
    const { word, range } = hit;
    if (word.startsWith('$') || word.startsWith('@')) throw new Error('Sigils and decorators are not renameable.');
    if (KEYWORDS.has(word) || TYPE_WORDS.has(word) || COMPLETION_BUILTINS.includes(word) || SIGIL_NAMES.has(word)) {
        throw new Error(`Cannot rename the built-in '${word}'.`);
    }
    return { word, range };
}

function validName(name) {
    return /^[A-Za-z_][A-Za-z0-9_]*$/.test(name) && !KEYWORDS.has(name) && !TYPE_WORDS.has(name);
}

function enclosingSpan(model, declaration) {
    if (!declaration) return null;
    if (declaration.kind === 'variable') {
        let name = declaration.container;
        while (name) {
            const parent = model.declarations.find((d) => d.name === name && d.line <= declaration.line &&
                d.endLine >= declaration.line && ['function', 'method', 'constructor', 'destructor'].includes(d.kind));
            if (parent) return [parent.line, parent.endLine];
            const any = model.declarations.find((d) => d.name === name && d.line <= declaration.line && d.endLine >= declaration.line);
            name = any ? any.container : null;
        }
    }
    if (declaration.kind === 'field' || declaration.kind === 'property' || declaration.kind === 'signal') {
        const owner = model.declarations.find((d) => d.name === declaration.container &&
            ['class', 'error', 'struct'].includes(d.kind));
        if (owner) return [owner.line, owner.endLine];
    }
    return null;
}

function renameScope(model, position, word) {
    const same = model.declarations.find((d) => d.line === position.line && d.name === word);
    if (same) return enclosingSpan(model, same);
    const locals = model.declarations.filter((d) => d.name === word && d.line <= position.line)
        .sort((a, b) => b.line - a.line);
    if (locals.length) return enclosingSpan(model, locals[0]);
    const parameter = model.parameters.filter((p) => p.name === word && p.line <= position.line)
        .sort((a, b) => b.line - a.line)[0];
    if (parameter) {
        const fn = model.declarations.find((d) => d.name === parameter.container &&
            ['function', 'method', 'constructor', 'destructor'].includes(d.kind));
        if (fn) return [fn.line, fn.endLine];
    }
    return null;
}

class IjrRenameProvider {
    prepareRename(document, position) {
        const { word, range } = renameTarget(document, position);
        return { range, placeholder: word };
    }

    provideRenameEdits(document, position, newName) {
        const { word } = renameTarget(document, position);
        if (!validName(newName)) throw new Error(`'${newName}' is not a valid Ijr++ name.`);
        const model = modelFor(document);
        const scope = renameScope(model, position, word);
        const edit = new vscode.WorkspaceEdit();
        for (const occurrence of findIdentifiers(document.getText(), word)) {
            if (scope && (occurrence.line < scope[0] || occurrence.line > scope[1])) continue;
            edit.replace(document.uri,
                new vscode.Range(occurrence.line, occurrence.column, occurrence.line, occurrence.column + occurrence.length),
                newName);
        }
        return edit;
    }
}

// ---------------------------------------------------------------- code actions

function levenshtein(a, b) {
    const rows = a.length + 1;
    const cols = b.length + 1;
    const dist = Array.from({ length: rows }, (_, i) => [i, ...new Array(cols - 1).fill(0)]);
    for (let j = 0; j < cols; j++) dist[0][j] = j;
    for (let i = 1; i < rows; i++) {
        for (let j = 1; j < cols; j++) {
            const cost = a[i - 1] === b[j - 1] ? 0 : 1;
            dist[i][j] = Math.min(dist[i - 1][j] + 1, dist[i][j - 1] + 1, dist[i - 1][j - 1] + cost);
        }
    }
    return dist[rows - 1][cols - 1];
}

class IjrCodeActionProvider {
    provideCodeActions(document, range, context) {
        const actions = [];
        const model = modelFor(document);
        const names = new Set([
            ...model.declarations.map((d) => d.name),
            ...model.parameters.map((p) => p.name)
        ]);

        for (const diagnostic of context.diagnostics) {
            if (diagnostic.source !== 'ijr') continue;

            const expected = diagnostic.message.match(/expected\s+([^\s,]+)/i);
            if (expected && expected[1] === ':') {
                const line = document.lineAt(diagnostic.range.start.line).text;
                const trimmed = line.replace(/[ \t]+$/, '');
                if (trimmed && !trimmed.endsWith(':')) {
                    const action = new vscode.CodeAction("Insert missing ':'", vscode.CodeActionKind.QuickFix);
                    action.edit = new vscode.WorkspaceEdit();
                    action.edit.insert(document.uri, new vscode.Position(diagnostic.range.start.line, trimmed.length), ':');
                    action.diagnostics = [diagnostic];
                    action.isPreferred = true;
                    actions.push(action);
                }
            }

            const token = document.getText(diagnostic.range).trim();
            if (/^[A-Za-z_]\w*$/.test(token) && token.length > 2) {
                let best = null;
                let bestDistance = 3;
                for (const candidate of names) {
                    if (candidate === token) continue;
                    const distance = levenshtein(token.toLowerCase(), candidate.toLowerCase());
                    if (distance < bestDistance) {
                        bestDistance = distance;
                        best = candidate;
                    }
                }
                if (best && bestDistance <= 2) {
                    const action = new vscode.CodeAction(`Did you mean '${best}'?`, vscode.CodeActionKind.QuickFix);
                    action.edit = new vscode.WorkspaceEdit();
                    action.edit.replace(document.uri, diagnostic.range, best);
                    action.diagnostics = [diagnostic];
                    actions.push(action);
                }
            }
        }

        const check = new vscode.CodeAction('Ijr++: Check this file', vscode.CodeActionKind.Source);
        check.command = { title: 'Check', command: 'ijr.checkFile', arguments: [document.uri] };
        actions.push(check);

        const format = new vscode.CodeAction('Ijr++: Format document', vscode.CodeActionKind.Source);
        format.command = { title: 'Format', command: 'editor.action.formatDocument' };
        actions.push(format);
        return actions;
    }
}

// ---------------------------------------------------------------- inlay hints

function inferType(expression, returns, classes) {
    let expr = expression.trim();
    if (!expr) return null;
    if (expr.startsWith('await ')) expr = expr.slice(6).trim();
    if (/^(true|false)$/.test(expr)) return 'bool';
    if (/^f?"/.test(expr)) return 'str';
    if (/^-?\d+\.\d*(?:[eE][+-]?\d+)?[fF]?$/.test(expr) || /^-?\d+[eE][+-]?\d+[fF]?$/.test(expr)) return 'float';
    if (/^-?\d+(?:\s*b'\d+)?$/.test(expr)) return 'int';
    if (/^\|/.test(expr)) return 'func';
    if (/^\[/.test(expr)) return 'array';
    let match = expr.match(/^new\s+([A-Z]\w*)/);
    if (match) return match[1];
    match = expr.match(/^([A-Za-z_]\w*)\s*\(/);
    if (match) {
        if (classes.has(match[1])) return match[1];
        if (returns.has(match[1])) return returns.get(match[1]);
        return null;
    }
    match = expr.match(/^([A-Za-z_]\w*)\.([A-Za-z_]\w*)\s*\(/);
    if (match) return returns.get(match[2]) || null;
    return null;
}

class IjrInlayHintsProvider {
    provideInlayHints(document, range) {
        if (!vscode.workspace.getConfiguration('ijr').get('inlayHints', true)) return [];
        const model = modelFor(document);
        const returns = new Map();
        const classes = new Set();
        for (const declaration of model.declarations) {
            if (declaration.kind === 'class' || declaration.kind === 'error' || declaration.kind === 'struct') classes.add(declaration.name);
            if (declaration.kind !== 'function' && declaration.kind !== 'method') continue;
            const ret = (declaration.detail || '').match(/^->\s*([^\s]+)/);
            if (ret) returns.set(declaration.name, ret[1]);
        }
        const hints = [];
        for (const declaration of model.declarations) {
            if (declaration.kind !== 'variable' || declaration.type) continue;
            if (declaration.detail === 'destructured variable' || declaration.detail === 'loop variable') continue;
            if (declaration.line < range.start.line || declaration.line > range.end.line) continue;
            const line = model.lines[declaration.line] || '';
            const at = line.indexOf(':=', declaration.column);
            if (at < 0) continue;
            const init = line.slice(at + 2).replace(/`.*$/, '').trim();
            const type = inferType(init, returns, classes);
            if (!type) continue;
            const position = new vscode.Position(declaration.line, declaration.column + declaration.name.length);
            hints.push(new vscode.InlayHint(position, ': ' + type, vscode.InlayHintKind.Type));
            if (hints.length >= 500) break;
        }
        return hints;
    }
}

function register(context, index) {
    context.subscriptions.push(
        vscode.languages.registerDocumentSymbolProvider({ language: 'ijr' }, new IjrDocumentSymbolProvider()),
        vscode.languages.registerFoldingRangeProvider({ language: 'ijr' }, new IjrFoldingRangeProvider()),
        vscode.languages.registerDefinitionProvider({ language: 'ijr' }, new IjrDefinitionProvider(index)),
        vscode.languages.registerHoverProvider({ language: 'ijr' }, new IjrHoverProvider()),
        vscode.languages.registerCompletionItemProvider({ language: 'ijr' }, new IjrCompletionProvider(), '.', ':', ' ', '$'),
        vscode.languages.registerDocumentSemanticTokensProvider({ language: 'ijr' }, new IjrSemanticTokensProvider(), TOKEN_LEGEND),
        vscode.languages.registerDocumentFormattingEditProvider({ language: 'ijr' }, new IjrFormattingProvider()),
        vscode.languages.registerDocumentRangeFormattingEditProvider({ language: 'ijr' }, new IjrFormattingProvider()),
        vscode.languages.registerRenameProvider({ language: 'ijr' }, new IjrRenameProvider()),
        vscode.languages.registerCodeActionsProvider({ language: 'ijr' }, new IjrCodeActionProvider(), {
            providedCodeActionKinds: [vscode.CodeActionKind.QuickFix, vscode.CodeActionKind.Source]
        }),
        vscode.languages.registerInlayHintsProvider({ language: 'ijr' }, new IjrInlayHintsProvider())
    );
}

module.exports = {
    register,
    WorkspaceIndex,
    modelFor,
    DocumentSymbolProvider: IjrDocumentSymbolProvider,
    FoldingRangeProvider: IjrFoldingRangeProvider,
    DefinitionProvider: IjrDefinitionProvider,
    HoverProvider: IjrHoverProvider,
    CompletionProvider: IjrCompletionProvider,
    SemanticTokensProvider: IjrSemanticTokensProvider,
    FormattingProvider: IjrFormattingProvider,
    RenameProvider: IjrRenameProvider,
    CodeActionProvider: IjrCodeActionProvider,
    InlayHintsProvider: IjrInlayHintsProvider
};
