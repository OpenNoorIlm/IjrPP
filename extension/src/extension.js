// Ijr++ language support for VS Code / VS Code Insiders.
// Highlights, snippets, completion, hover, run/check/compile buttons,
// diagnostics and runtime configuration.
'use strict';

const vscode = require('vscode');
const { execFile } = require('child_process');
const fs = require('fs');
const path = require('path');
const os = require('os');

let outputChannel;
let diagnosticCollection;
let statusBar;
let terminal;

// ---------------------------------------------------------------- helpers

function getConfig() {
    return vscode.workspace.getConfiguration('ijr');
}

function expand(p) {
    if (!p) return p;
    if (p === '~') return os.homedir();
    if (p.startsWith('~/')) return path.join(os.homedir(), p.slice(2));
    return p;
}

function which(cmd) {
    const dirs = (process.env.PATH || '').split(path.delimiter);
    const exts = process.platform === 'win32'
        ? (process.env.PATHEXT || '.EXE;.CMD;.BAT').split(';')
        : [''];
    for (const dir of dirs) {
        for (const ext of exts) {
            const full = path.join(dir, cmd + ext);
            try {
                if (fs.existsSync(full) && fs.statSync(full).isFile()) return full;
            } catch (_) { /* ignore */ }
        }
    }
    return null;
}

function compilerCandidates() {
    const list = [];
    const configured = expand(getConfig().get('compilerPath', 'ijr-compile'));
    if (configured) list.push(configured);
    for (const name of ['ijr-compile', 'ijr-parse', 'ijr']) {
        const found = which(name);
        if (found) list.push(found);
    }
    list.push(path.join(os.homedir(), 'IjrPP', 'bin', 'ijr'));
    for (const folder of vscode.workspace.workspaceFolders || []) {
        list.push(path.join(folder.uri.fsPath, 'ijr-compile'));
    }
    return list;
}

function compilerExists(p) {
    if (!p) return false;
    if (p.includes('/') || p.includes(path.sep)) return fs.existsSync(expand(p));
    return !!which(p);
}

function resolveCompiler() {
    for (const candidate of compilerCandidates()) {
        if (compilerExists(candidate)) return expand(candidate);
    }
    return expand(getConfig().get('compilerPath', 'ijr-compile'));
}

function compilerArgs() {
    const args = getConfig().get('compilerArgs', []);
    return Array.isArray(args) ? args : [args];
}

function quote(p) {
    return '"' + String(p).replace(/"/g, '\\"') + '"';
}

function outputPathFor(doc) {
    const configured = getConfig().get('outputDirectory', '');
    const dir = configured ? expand(configured) : path.dirname(doc.fileName);
    const base = path.basename(doc.fileName).replace(/\.(ijr|rsijr)$/i, '');
    return path.join(dir, base);
}

function getTerminal() {
    if (!terminal || terminal.exitStatus !== undefined) {
        terminal = vscode.window.createTerminal('Ijr++');
    }
    return terminal;
}

async function saveDocument(editor) {
    if (!editor) {
        vscode.window.showWarningMessage('Open an Ijr++ file first.');
        return null;
    }
    const doc = editor.document;
    if (doc.isDirty) await doc.save();
    return doc;
}

// ---------------------------------------------------------------- diagnostics

function parseDiagnostics(text) {
    const list = [];
    for (const raw of text.split(/\r?\n/)) {
        const line = raw.trim();
        if (!line || !/error/i.test(line)) continue;
        let ln = 0;
        const m = line.match(/(?:at|line)\s+(\d+)/i) || line.match(/\(line\s+(\d+)\)/i);
        if (m) ln = Math.max(0, parseInt(m[1], 10) - 1);
        const range = new vscode.Range(ln, 0, ln, Number.MAX_SAFE_INTEGER);
        const d = new vscode.Diagnostic(range, line, vscode.DiagnosticSeverity.Error);
        d.source = 'ijr';
        list.push(d);
    }
    return list;
}

function checkDocument(doc, showOutput) {
    if (!doc || doc.languageId !== 'ijr') return;
    const compiler = resolveCompiler();
    execFile(compiler, ['--check', doc.fileName], (err, stdout, stderr) => {
        const text = (stderr || '') + (stdout || '');
        diagnosticCollection.set(doc.uri, parseDiagnostics(text));
        if (showOutput) {
            outputChannel.appendLine(`$ ${compiler} --check ${doc.fileName}`);
            outputChannel.appendLine(text.trim() || '(no output)');
            outputChannel.show(true);
        }
        if (!err && showOutput) {
            vscode.window.setStatusBarMessage('Ijr++: check passed', 3000);
        }
    });
}

// ---------------------------------------------------------------- commands

async function runFile() {
    const doc = await saveDocument(vscode.window.activeTextEditor);
    if (!doc) return;
    const compiler = resolveCompiler();
    const out = outputPathFor(doc);
    const cmd = [compiler, ...compilerArgs(), doc.fileName, '-o', out].map(quote).join(' ');

    if (getConfig().get('useTerminal', true)) {
        const t = getTerminal();
        t.show(true);
        t.sendText(cmd + ' && ' + quote(out));
    } else {
        execFile(compiler, [...compilerArgs(), doc.fileName, '-o', out], (err, stdout, stderr) => {
            if (err) {
                outputChannel.appendLine(stderr || stdout || String(err));
                outputChannel.show(true);
                return;
            }
            execFile(out, [], (err2, stdout2, stderr2) => {
                outputChannel.appendLine(stdout2.trimEnd());
                if (stderr2) outputChannel.appendLine(stderr2.trimEnd());
                outputChannel.appendLine(`[exit ${err2 && err2.code !== undefined ? err2.code : 0}]`);
                outputChannel.show(true);
            });
        });
    }
}

async function compileFile() {
    const doc = await saveDocument(vscode.window.activeTextEditor);
    if (!doc) return;
    const compiler = resolveCompiler();
    const out = outputPathFor(doc);
    const cmd = [compiler, ...compilerArgs(), doc.fileName, '-o', out].map(quote).join(' ');
    if (getConfig().get('useTerminal', true)) {
        const t = getTerminal();
        t.show(true);
        t.sendText(cmd);
    } else {
        execFile(compiler, [...compilerArgs(), doc.fileName, '-o', out], (err, stdout, stderr) => {
            outputChannel.appendLine(stderr || stdout || (err ? String(err) : 'compiled'));
            outputChannel.show(true);
        });
    }
}

async function checkFile() {
    const doc = await saveDocument(vscode.window.activeTextEditor);
    if (doc) checkDocument(doc, true);
}

async function configureRuntime() {
    const seen = [];
    for (const candidate of compilerCandidates()) {
        if (!compilerExists(candidate)) continue;
        const full = expand(candidate);
        if (!seen.includes(full)) seen.push(full);
    }
    const ENTER = '$(edit) Enter a path...';
    const picked = await vscode.window.showQuickPick([...seen, ENTER], {
        placeHolder: 'Choose the Ijr++ compiler (ijr-compile or ijr-parse)'
    });
    if (!picked) return;
    let value = picked;
    if (picked === ENTER) {
        value = await vscode.window.showInputBox({
            prompt: 'Path to ijr-compile / ijr-parse',
            value: getConfig().get('compilerPath', 'ijr-compile')
        });
        if (!value) return;
    }
    const target = vscode.workspace.workspaceFolders
        ? vscode.ConfigurationTarget.Workspace
        : vscode.ConfigurationTarget.Global;
    await getConfig().update('compilerPath', value, target);
    updateStatusBar();
    vscode.window.showInformationMessage(`Ijr++ runtime: ${value}`);
}

function detectRuntime() {
    const compiler = resolveCompiler();
    execFile(compiler, ['--version'], (err, stdout, stderr) => {
        if (err) {
            vscode.window.showWarningMessage(`Ijr++ runtime is not runnable: ${compiler}`);
            outputChannel.appendLine(String(err));
            outputChannel.show(true);
            return;
        }
        vscode.window.showInformationMessage(`Ijr++ runtime: ${(stdout || stderr).trim()}`);
    });
}

// ---------------------------------------------------------------- status bar

function updateStatusBar() {
    const compiler = resolveCompiler();
    statusBar.text = `$(chip) Ijr++: ${path.basename(compiler)}`;
    statusBar.tooltip = `Compiler: ${compiler}\n\nClick to configure the Ijr++ runtime.`;
    statusBar.command = 'ijr.configureRuntime';
    statusBar.show();
}

// ---------------------------------------------------------------- code lens

class IjrCodeLensProvider {
    provideCodeLenses(document) {
        const lenses = [];
        const lines = document.getText().split(/\r?\n/);
        for (let i = 0; i < lines.length; i++) {
            if (/^\s*func\s+main\b/.test(lines[i])) {
                const range = new vscode.Range(i, 0, i, 0);
                lenses.push(new vscode.CodeLens(range, { title: '▶ Run', command: 'ijr.runFile' }));
                lenses.push(new vscode.CodeLens(range, { title: '✓ Check', command: 'ijr.checkFile' }));
            }
        }
        return lenses;
    }
}

// ---------------------------------------------------------------- completion

const KEYWORDS = [
    'func', 'class', 'data', 'ERROR', 'Public', 'Private', 'Protected', 'Custom',
    'static', 'self', 'SELF', 'inherits', 'return', 'if', 'else', 'for', 'while',
    'break', 'continue', 'import', 'using', 'include', 'from', 'as', 'new',
    'alloc', 'delete', 'signal', 'emit', 'property', 'ref', 'out', 'scoped',
    'and', 'or', 'not', 'true', 'false', 'null', 'Risk', 'Try', 'Except', 'call',
    'simd', 'super', 'temp', 'where', 'local', 'get', 'set'
];

const TYPES = [
    'int', 'float', 'str', 'bool', 'void', 'nothing', 'auto', 'array', 'Dyn',
    'Any', 'IjrBig', 'SIMD', 'local', 'double'
];

const BUILTINS = [
    'print', 'printl', 'input', 'inputl', 'input_int', 'input_float',
    'str', 'int', 'float', 'bool', 'exp', 'barrier', 'sizeof', 'alignof',
    'offsetof'
];

const COMPOUND_OPS = ['+=', '-=', '*=', '/=', '%=', '&=', '|=', '^=', '<<=', '>>='];

function snippetItem(label, body, detail) {
    const item = new vscode.CompletionItem(label, vscode.CompletionItemKind.Snippet);
    item.insertText = new vscode.SnippetString(body);
    item.detail = detail;
    return item;
}

class IjrCompletionProvider {
    provideCompletionItems() {
        const items = [];
        for (const k of KEYWORDS) {
            const it = new vscode.CompletionItem(k, vscode.CompletionItemKind.Keyword);
            it.sortText = '2' + k;
            items.push(it);
        }
        for (const t of TYPES) {
            const it = new vscode.CompletionItem(t, vscode.CompletionItemKind.TypeParameter);
            it.sortText = '3' + t;
            items.push(it);
        }
        for (const b of BUILTINS) {
            const it = new vscode.CompletionItem(b, vscode.CompletionItemKind.Function);
            it.detail = 'Ijr++ builtin';
            it.sortText = '1' + b;
            items.push(it);
        }
        for (const op of COMPOUND_OPS) {
            const it = new vscode.CompletionItem(op, vscode.CompletionItemKind.Operator);
            it.detail = 'Compound assignment';
            it.sortText = '4' + op;
            items.push(it);
        }
        items.push(snippetItem('main', 'func main() -> int:\n    ${0:return 0}\n', 'Ijr++ program entry point'));
        items.push(snippetItem('func', 'func ${1:name}(${2:int(x)}) -> ${3:int}:\n    ${0:return $2}\n', 'Function declaration'));
        items.push(snippetItem('class', 'Public class ${1:Name}(${2:int(value)}):\n    Public func ${3:method}(child: self) -> ${4:int}:\n        ${0:return self.value}\n', 'Class declaration'));
        items.push(snippetItem('if', 'if ${1:cond}:\n    ${0:}\n', 'If statement'));
        items.push(snippetItem('for', 'for (int ${1:i} = 0; $1 < ${2:n}; $1++):\n    ${0:}\n', 'C-style for loop'));
        items.push(snippetItem('forin', 'for ${1:x} in ${2:xs}:\n    ${0:}\n', 'Range-based for loop'));
        items.push(snippetItem('while', 'while ${1:cond}:\n    ${0:}\n', 'While loop'));
        items.push(snippetItem('import', 'import ${1:ijr}::${0:module}', 'Import a module'));
        items.push(snippetItem('printl', 'printl(${0:value})', 'Print with newline'));
        items.push(snippetItem('input', '${1:int} ${2:a} = input_int("${3:a = }")', 'Read user input'));
        items.push(snippetItem('where', 'where ${1:T}: ${2:Base}', 'Generic constraint'));
        items.push(snippetItem('comptime', '$comptime ${1:int} ${2:N} = ${0:4096}', 'Compile-time constant'));
        items.push(snippetItem('comptimeif', '$comptime if ${1:cond}:\n    ${2:}\nelse:\n    ${0:}\n', 'Compile-time branch'));
        return items;
    }
}

// ---------------------------------------------------------------- hover

const HOVER = {
    func: 'Declares a function:\n```ijr\nfunc name(Type(param)) -> Ret:\n```',
    class: 'Declares a class. Class parameters become fields.',
    self: '`child: self` is the implicit `this` parameter of a method.',
    ref: '`ref T(x)` passes by reference (`T&`).',
    out: '`out T(x)` is an output parameter (`T&`).',
    scoped: '`scoped T(x)` is an RAII-scoped declaration.',
    signal: '`signal name: T` declares a signal; emit it with `emit name(args)`.',
    property: 'Declares a property with `get:` and `set(v):` bodies.',
    SIMD: '`SIMD::int` is a SIMD lane vector (see `--simd-sdk`).',
    Dyn: '`Dyn` is a dynamic value (int, double, string or bool).',
    Any: '`Any` can hold any value (std::any).',
    IjrBig: '`IjrBig` is an arbitrary-width integer (`b\'IDK`).',
    input: '`input()` reads a line; `inputl(prompt)` prints the prompt first.',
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
    where: '`where T: Base` constrains a generic parameter: T must be Base or inherit from it.',
    barrier: '`barrier()` synchronises the workgroup lanes (s_barrier on the GPU, no-op on the CPU).',
    exp: '`exp(x)` is e raised to x (also a GPU kernel builtin).',
    super: '`super()` calls the base implementation in a constructor.'
};

class IjrHoverProvider {
    provideHover(document, position) {
        const range = document.getWordRangeAtPosition(position);
        if (!range) return null;
        const word = document.getText(range);
        const entry = HOVER[word] || HOVER[word.replace(/^[$@]/, '')];
        if (entry) return new vscode.Hover(entry);
        return null;
    }
}

// ---------------------------------------------------------------- activate

function activate(context) {
    outputChannel = vscode.window.createOutputChannel('Ijr++');
    diagnosticCollection = vscode.languages.createDiagnosticCollection('ijr');
    statusBar = vscode.window.createStatusBarItem(vscode.StatusBarAlignment.Left, 100);
    updateStatusBar();

    context.subscriptions.push(
        vscode.commands.registerCommand('ijr.runFile', runFile),
        vscode.commands.registerCommand('ijr.compileFile', compileFile),
        vscode.commands.registerCommand('ijr.checkFile', checkFile),
        vscode.commands.registerCommand('ijr.configureRuntime', configureRuntime),
        vscode.commands.registerCommand('ijr.detectRuntime', detectRuntime),
        vscode.languages.registerCodeLensProvider({ language: 'ijr' }, new IjrCodeLensProvider()),
        vscode.languages.registerCompletionItemProvider({ language: 'ijr' }, new IjrCompletionProvider(), '.', ':', ' '),
        vscode.languages.registerHoverProvider({ language: 'ijr' }, new IjrHoverProvider()),
        vscode.workspace.onDidSaveTextDocument((doc) => {
            if (doc.languageId !== 'ijr') return;
            if (getConfig().get('diagnosticsOnSave', true)) checkDocument(doc, false);
            if (getConfig().get('runOnSave', false)) runFile();
        }),
        vscode.workspace.onDidChangeConfiguration((e) => {
            if (e.affectsConfiguration('ijr')) updateStatusBar();
        }),
        vscode.window.onDidChangeActiveTextEditor(() => updateStatusBar()),
        outputChannel,
        diagnosticCollection,
        statusBar
    );
}

function deactivate() {
    if (terminal) terminal.dispose();
}

module.exports = { activate, deactivate };
