// Ijr++ language support for VS Code / VS Code Insiders.
// Highlights, snippets, completion, hover, run/check/compile buttons,
// diagnostics, tasks and runtime configuration.
'use strict';

const vscode = require('vscode');
const { execFile } = require('child_process');
const fs = require('fs');
const path = require('path');
const os = require('os');
const { parseCompilerOutput } = require('./parser');
const providers = require('./providers');

let outputChannel;
let diagnosticCollection;
let statusBar;
let terminal;
let workspaceIndex;
let testController;
const checkTimers = new Map();
const checkState = new Map();
let missingCompilerNotified = false;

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

function resolveInterpreter() {
    const configured = expand(getConfig().get('interpreterPath', 'ijr-interpreter'));
    if (compilerExists(configured)) return configured;
    for (const name of ['ijr-interpreter', 'ijr']) {
        const found = which(name);
        if (found) return found;
    }
    return configured;
}

function compilerArgs() {
    const args = getConfig().get('compilerArgs', []);
    return Array.isArray(args) ? args : [args];
}

function quote(p) {
    return '"' + String(p).replace(/"/g, '\\"') + '"';
}

function outputPathForFile(file) {
    const configured = getConfig().get('outputDirectory', '');
    const dir = configured ? expand(configured) : path.dirname(file);
    const base = path.basename(file).replace(/\.(ijr|rsijr)$/i, '');
    return path.join(dir, base);
}

function outputPathFor(doc) {
    return outputPathForFile(doc.fileName);
}

function getTerminal() {
    if (!terminal || terminal.exitStatus !== undefined) {
        terminal = vscode.window.createTerminal('Ijr++');
    }
    return terminal;
}

function activeIjrDocument() {
    const editor = vscode.window.activeTextEditor;
    if (editor && editor.document.languageId === 'ijr') return editor.document;
    return null;
}

async function documentFor(uri) {
    if (uri instanceof vscode.Uri) {
        try {
            return await vscode.workspace.openTextDocument(uri);
        } catch (_) {
            return null;
        }
    }
    const editor = vscode.window.activeTextEditor;
    if (!editor) {
        vscode.window.showWarningMessage('Open an Ijr++ file first.');
        return null;
    }
    return editor.document;
}

async function saveDocument(doc) {
    if (!doc) return null;
    if (doc.isDirty) await doc.save();
    return doc;
}

function runMode() {
    return getConfig().get('runMode', 'terminal');
}

// ---------------------------------------------------------------- diagnostics

function diagnosticRange(document, entry) {
    const line = Math.min(Math.max(0, entry.line), Math.max(0, document.lineCount - 1));
    const text = document.lineAt(line).text;
    if (entry.column !== undefined) {
        const column = Math.min(entry.column, text.length);
        return new vscode.Range(line, column, line, text.length);
    }
    const trimmedStart = text.search(/\S/);
    if (trimmedStart < 0) return new vscode.Range(line, 0, line, 0);
    const candidates = [];
    for (const match of entry.message.matchAll(/[`'"]([^`'"]+)[`'"]/g)) candidates.push(match[1]);
    const lastWord = entry.message.split(/\s+/).pop().replace(/[^A-Za-z0-9_:[\]]/g, '');
    if (lastWord) candidates.push(lastWord);
    for (const candidate of candidates) {
        if (candidate.length < 2) continue;
        const index = text.indexOf(candidate, trimmedStart);
        if (index >= 0) return new vscode.Range(line, index, line, index + candidate.length);
    }
    return new vscode.Range(line, trimmedStart, line, text.length);
}

const SEVERITY = {
    error: vscode.DiagnosticSeverity.Error,
    warning: vscode.DiagnosticSeverity.Warning,
    info: vscode.DiagnosticSeverity.Information
};

function toDiagnostics(document, text) {
    return parseCompilerOutput(text, document.fileName).map((entry) => {
        const diagnostic = new vscode.Diagnostic(
            diagnosticRange(document, entry),
            entry.message,
            SEVERITY[entry.severity] || vscode.DiagnosticSeverity.Error
        );
        diagnostic.source = 'ijr';
        return diagnostic;
    });
}

async function checkPath(document) {
    if (document.isUntitled) {
        const dir = path.join(os.tmpdir(), 'ijr-vscode');
        fs.mkdirSync(dir, { recursive: true });
        const file = path.join(dir, 'untitled.ijr');
        fs.writeFileSync(file, document.getText());
        return { file, cleanup: true };
    }
    return { file: document.fileName, cleanup: false };
}

async function checkDocument(doc, showOutput) {
    if (!doc || doc.languageId !== 'ijr') return;
    const compiler = resolveCompiler();
    if (!compilerExists(compiler)) {
        if (!missingCompilerNotified) {
            missingCompilerNotified = true;
            vscode.window.showWarningMessage('Ijr++ runtime not found. Run "Ijr++: Configure Runtime" or install Ijr++.');
        }
        return;
    }
    const { file, cleanup } = await checkPath(doc);
    execFile(compiler, [...compilerArgs(), '--check', file], { timeout: 20000, maxBuffer: 4 * 1024 * 1024 },
        (err, stdout, stderr) => {
            if (cleanup) {
                try { fs.unlinkSync(file); } catch (_) { /* ignore */ }
            }
            const text = (stderr || '') + (stdout || '');
            const diagnostics = toDiagnostics(doc, text);
            diagnosticCollection.set(doc.uri, diagnostics);
            checkState.set(doc.uri.toString(), { ok: !err, count: diagnostics.length });
            updateStatusBar();
            if (showOutput) {
                outputChannel.appendLine(`$ ${compiler} --check ${file}`);
                outputChannel.appendLine(text.trim() || '(no output)');
                outputChannel.show(true);
            }
            if (!err && showOutput) {
                vscode.window.setStatusBarMessage('Ijr++: check passed', 3000);
            }
        });
}

function scheduleCheck(doc) {
    if (!doc || doc.languageId !== 'ijr') return;
    if (!getConfig().get('diagnosticsOnChange', true)) return;
    const key = doc.uri.toString();
    if (checkTimers.has(key)) clearTimeout(checkTimers.get(key));
    const delay = Math.max(0, getConfig().get('diagnosticsDelay', 500));
    checkTimers.set(key, setTimeout(() => {
        checkTimers.delete(key);
        checkDocument(doc, false);
    }, delay));
}

function clearTimers() {
    for (const timer of checkTimers.values()) clearTimeout(timer);
    checkTimers.clear();
}

// ---------------------------------------------------------------- commands

async function runFile(uri) {
    const doc = await saveDocument(await documentFor(uri));
    if (!doc) return;
    const mode = runMode();
    if (mode === 'interpret') return runInterpreter(uri);
    const compiler = resolveCompiler();
    const out = outputPathFor(doc);
    const cmd = [compiler, ...compilerArgs(), doc.fileName, '-o', out].map(quote).join(' ');
    const useTerminal = mode === 'terminal' || getConfig().get('useTerminal', true);
    if (useTerminal) {
        const t = getTerminal();
        t.show(true);
        t.sendText(cmd + ' && ' + quote(out));
        return;
    }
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

async function runInterpreter(uri) {
    const doc = await saveDocument(await documentFor(uri));
    if (!doc) return;
    const interpreter = resolveInterpreter();
    if (!compilerExists(interpreter)) {
        vscode.window.showWarningMessage('ijr-interpreter not found. Set ijr.interpreterPath or install Ijr++.');
        return;
    }
    const args = ['--run', doc.fileName];
    const cmd = [interpreter, ...args].map(quote).join(' ');
    if (getConfig().get('useTerminal', true)) {
        const t = getTerminal();
        t.show(true);
        t.sendText(cmd);
        return;
    }
    execFile(interpreter, args, (err, stdout, stderr) => {
        outputChannel.appendLine(stdout.trimEnd());
        if (stderr) outputChannel.appendLine(stderr.trimEnd());
        outputChannel.appendLine(`[exit ${err && err.code !== undefined ? err.code : 0}]`);
        outputChannel.show(true);
    });
}

async function compileFile(uri) {
    const doc = await saveDocument(await documentFor(uri));
    if (!doc) return;
    const compiler = resolveCompiler();
    const out = outputPathFor(doc);
    const cmd = [compiler, ...compilerArgs(), doc.fileName, '-o', out].map(quote).join(' ');
    if (getConfig().get('useTerminal', true)) {
        const t = getTerminal();
        t.show(true);
        t.sendText(cmd);
        return;
    }
    execFile(compiler, [...compilerArgs(), doc.fileName, '-o', out], (err, stdout, stderr) => {
        outputChannel.appendLine(stderr || stdout || (err ? String(err) : 'compiled'));
        outputChannel.show(true);
    });
}

async function checkFile(uri) {
    const doc = await saveDocument(await documentFor(uri));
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
    await setCompiler(value);
}

async function setCompiler(value) {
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

// ---------------------------------------------------------------- kernel picker

const RUN_MODES = [
    ['terminal', 'Run in terminal', 'Compile, then run in the integrated terminal (programs can read input).'],
    ['output', 'Run in output panel', 'Compile, then run and show the captured output.'],
    ['interpret', 'Interpret', 'Run directly with ijr-interpreter: no g++, fastest for debugging.']
];

async function pickKernel() {
    const items = [];
    const seen = new Set();
    const current = resolveCompiler();
    for (const candidate of compilerCandidates()) {
        if (!compilerExists(candidate)) continue;
        const full = expand(candidate);
        if (seen.has(full)) continue;
        seen.add(full);
        items.push({
            label: (full === current ? '$(check) ' : '$(chip) ') + path.basename(full),
            description: full,
            detail: 'Compiler runtime',
            apply: () => setCompiler(full)
        });
    }
    const interpreter = resolveInterpreter();
    if (compilerExists(interpreter) && !seen.has(interpreter)) {
        items.push({
            label: '$(debug-alt) ' + path.basename(interpreter),
            description: interpreter,
            detail: 'Interpreter runtime',
            apply: () => vscode.window.showInformationMessage(`Ijr++ interpreter: ${interpreter}`)
        });
    }
    const mode = runMode();
    for (const [id, label, detail] of RUN_MODES) {
        items.push({
            label: (id === mode ? '$(check) ' : '$(circle-outline) ') + label,
            description: id,
            detail,
            apply: async () => {
                const target = vscode.workspace.workspaceFolders
                    ? vscode.ConfigurationTarget.Workspace
                    : vscode.ConfigurationTarget.Global;
                await getConfig().update('runMode', id, target);
                updateStatusBar();
            }
        });
    }
    items.push({
        label: '$(edit) Configure runtime path...',
        description: 'compilerPath',
        apply: configureRuntime
    });
    const picked = await vscode.window.showQuickPick(items, {
        placeHolder: 'Ijr++ kernel: choose the runtime and the run mode'
    });
    if (picked) await picked.apply();
}

// ---------------------------------------------------------------- status bar

function updateStatusBar() {
    const compiler = resolveCompiler();
    const mode = runMode();
    const modeLabel = mode === 'interpret' ? 'interpreter' : mode === 'output' ? 'output' : 'terminal';
    const doc = activeIjrDocument();
    const state = doc ? checkState.get(doc.uri.toString()) : null;
    const marker = state ? (state.ok ? '$(pass)' : '$(error)') : '';
    statusBar.text = `$(chip) Ijr++: ${path.basename(compiler)} · ${modeLabel}${marker ? ' ' + marker : ''}`;
    statusBar.tooltip = new vscode.MarkdownString(
        `**Ijr++ runtime**\n\n- Compiler: \`${compiler}\`\n- Interpreter: \`${resolveInterpreter()}\`\n- Run mode: \`${mode}\`\n\nClick to pick the kernel / run mode.`
    );
    statusBar.command = 'ijr.pickKernel';
    statusBar.show();
}

// ---------------------------------------------------------------- tests

async function discoverTests(controller) {
    const glob = getConfig().get('testGlob', '**/*{_test.ijr,.rsijr}');
    const files = await vscode.workspace.findFiles(glob, '**/{node_modules,.git,build,out,dist}/**', 2000);
    const items = [];
    for (const uri of files) {
        const id = uri.toString();
        let item = controller.items.get(id);
        if (!item) {
            item = controller.createTestItem(id, path.basename(uri.fsPath), uri);
            item.canResolveChildren = false;
        }
        items.push(item);
    }
    controller.items.replace(items);
}

function runTestFile(uri) {
    return new Promise((resolve) => {
        const interpreter = resolveInterpreter();
        const useInterpreter = compilerExists(interpreter);
        const command = useInterpreter ? interpreter : resolveCompiler();
        const out = path.join(os.tmpdir(), `ijr-test-${process.pid}-${path.basename(uri.fsPath, path.extname(uri.fsPath))}`);
        const args = useInterpreter
            ? ['--run', uri.fsPath]
            : [uri.fsPath, '-o', out];
        execFile(command, args, { timeout: 60000, maxBuffer: 4 * 1024 * 1024 }, (err, stdout, stderr) => {
            let output = (stdout || '') + (stderr || '');
            if (!err && !useInterpreter) {
                execFile(out, [], { timeout: 60000, maxBuffer: 4 * 1024 * 1024 }, (err2, stdout2, stderr2) => {
                    output += (stdout2 || '') + (stderr2 || '');
                    resolve({ ok: !err2, output: output || (err2 ? String(err2) : '') });
                });
                return;
            }
            resolve({ ok: !err, output: output || (err ? String(err) : '') });
        });
    });
}

async function runTests(controller, request, token) {
    const run = controller.createTestRun(request);
    const included = request.include ? [...request.include] : [];
    if (!request.include) controller.items.forEach((item) => included.push(item));
    for (const item of included) {
        if (token.isCancellationRequested) break;
        run.started(item);
        run.appendOutput(`Running ${item.label}...\r\n`, undefined, item);
        const started = Date.now();
        const result = await runTestFile(item.uri);
        const output = (result.output || '').trim();
        if (output) run.appendOutput(output.replace(/\r?\n/g, '\r\n') + '\r\n', undefined, item);
        if (result.ok) run.passed(item, Date.now() - started);
        else run.failed(item, new vscode.TestMessage(output || 'Test failed'), Date.now() - started);
    }
    run.end();
}

function createTestController(context) {
    if (!vscode.tests || !vscode.tests.createTestController) return;
    testController = vscode.tests.createTestController('ijr', 'Ijr++');
    context.subscriptions.push(testController);
    testController.resolveHandler = async (item) => {
        if (!item) await discoverTests(testController);
    };
    context.subscriptions.push(testController.createRunProfile('Run', vscode.TestRunProfileKind.Run,
        (request, token) => runTests(testController, request, token), true));
}

async function runAllTests() {
    if (!testController) {
        vscode.window.showWarningMessage('The Ijr++ test controller is not available.');
        return;
    }
    await discoverTests(testController);
    const items = [];
    testController.items.forEach((item) => items.push(item));
    if (!items.length) {
        vscode.window.showInformationMessage(`No Ijr++ test files found (${getConfig().get('testGlob', '**/*{_test.ijr,.rsijr}')}).`);
        return;
    }
    const token = { isCancellationRequested: false, onCancellationRequested: () => ({ dispose() { } }) };
    await runTests(testController, new vscode.TestRunRequest(items), token);
}

// ---------------------------------------------------------------- tasks

const TASK_ACTIONS = ['compile', 'run', 'check', 'test'];

class IjrTaskProvider {
    provideTasks() {
        const doc = activeIjrDocument();
        if (!doc) return [];
        return TASK_ACTIONS.map((action) => this.create(action, doc.fileName)).filter(Boolean);
    }

    resolveTask(task) {
        const definition = task.definition || {};
        if (!definition.action) return undefined;
        const file = definition.file || (activeIjrDocument() || {}).fileName;
        return this.create(definition.action, file, task);
    }

    create(action, file, existing) {
        if (!file) return undefined;
        const definition = { type: 'ijr', action, file };
        const compiler = resolveCompiler();
        const out = outputPathForFile(file);
        let command;
        if (action === 'check') {
            command = [compiler, ...compilerArgs(), '--check', file].map(quote).join(' ');
        } else if (action === 'compile') {
            command = [compiler, ...compilerArgs(), file, '-o', out].map(quote).join(' ');
        } else if (action === 'test') {
            const interpreter = resolveInterpreter();
            command = compilerExists(interpreter)
                ? [interpreter, '--run', file].map(quote).join(' ')
                : [compiler, ...compilerArgs(), file, '-o', out].map(quote).join(' ') + ' && ' + quote(out);
        } else {
            command = [compiler, ...compilerArgs(), file, '-o', out].map(quote).join(' ') + ' && ' + quote(out);
        }
        const name = `ijr: ${action} ${path.basename(file)}`;
        const task = new vscode.Task(definition, vscode.TaskScope.Workspace, name, 'ijr',
            new vscode.ShellExecution(command), []);
        if (action === 'compile') task.group = vscode.TaskGroup.Build;
        if (action === 'check' || action === 'test') task.group = vscode.TaskGroup.Test;
        task.presentationOptions = {
            reveal: vscode.TaskRevealKind.Always,
            panel: vscode.TaskPanelKind.Shared,
            clear: true
        };
        if (existing) task.name = existing.name;
        return task;
    }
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

// ---------------------------------------------------------------- activate

function activate(context) {
    outputChannel = vscode.window.createOutputChannel('Ijr++');
    diagnosticCollection = vscode.languages.createDiagnosticCollection('ijr');
    statusBar = vscode.window.createStatusBarItem(vscode.StatusBarAlignment.Left, 100);
    workspaceIndex = new providers.WorkspaceIndex();
    workspaceIndex.enabled = getConfig().get('workspaceIndex', true);
    updateStatusBar();

    context.subscriptions.push(
        vscode.commands.registerCommand('ijr.runFile', runFile),
        vscode.commands.registerCommand('ijr.runInterpreter', runInterpreter),
        vscode.commands.registerCommand('ijr.compileFile', compileFile),
        vscode.commands.registerCommand('ijr.checkFile', checkFile),
        vscode.commands.registerCommand('ijr.configureRuntime', configureRuntime),
        vscode.commands.registerCommand('ijr.detectRuntime', detectRuntime),
        vscode.commands.registerCommand('ijr.pickKernel', pickKernel),
        vscode.commands.registerCommand('ijr.runTests', runAllTests),
        vscode.languages.registerCodeLensProvider({ language: 'ijr' }, new IjrCodeLensProvider()),
        vscode.tasks.registerTaskProvider('ijr', new IjrTaskProvider()),
        vscode.workspace.onWillSaveTextDocument((event) => {
            if (event.document.languageId !== 'ijr') return;
            if (!getConfig().get('formatOnSave', false)) return;
            event.waitUntil(Promise.resolve(
                new providers.FormattingProvider().provideDocumentFormattingEdits(event.document)
            ));
        }),
        vscode.workspace.onDidSaveTextDocument((doc) => {
            if (doc.languageId !== 'ijr') return;
            workspaceIndex.invalidate(doc.uri);
            if (getConfig().get('diagnosticsOnSave', true)) checkDocument(doc, false);
            if (getConfig().get('runOnSave', false)) runFile(doc.uri);
        }),
        vscode.workspace.onDidOpenTextDocument((doc) => {
            if (doc.languageId === 'ijr' && getConfig().get('diagnosticsOnSave', true)) checkDocument(doc, false);
        }),
        vscode.workspace.onDidChangeTextDocument((event) => scheduleCheck(event.document)),
        vscode.workspace.onDidCloseTextDocument((doc) => {
            diagnosticCollection.delete(doc.uri);
            checkState.delete(doc.uri.toString());
            const key = doc.uri.toString();
            if (checkTimers.has(key)) {
                clearTimeout(checkTimers.get(key));
                checkTimers.delete(key);
            }
        }),
        vscode.workspace.onDidChangeConfiguration((e) => {
            if (!e.affectsConfiguration('ijr')) return;
            if (e.affectsConfiguration('ijr.workspaceIndex')) {
                workspaceIndex.enabled = getConfig().get('workspaceIndex', true);
                workspaceIndex.invalidate();
            }
            updateStatusBar();
        }),
        vscode.workspace.onDidCreateFiles?.((e) => {
            e.files.forEach((uri) => workspaceIndex.invalidate(uri));
            if (testController) discoverTests(testController);
        }),
        vscode.workspace.onDidDeleteFiles?.((e) => {
            e.files.forEach((uri) => workspaceIndex.invalidate(uri));
            if (testController) discoverTests(testController);
        }),
        vscode.workspace.onDidRenameFiles?.((e) => {
            e.files.forEach((f) => {
                workspaceIndex.invalidate(f.oldUri);
                workspaceIndex.invalidate(f.newUri);
            });
            if (testController) discoverTests(testController);
        }),
        vscode.window.onDidChangeActiveTextEditor(() => updateStatusBar()),
        outputChannel,
        diagnosticCollection,
        statusBar
    );
    providers.register(context, workspaceIndex);
    createTestController(context);
}

function deactivate() {
    clearTimers();
    if (terminal) terminal.dispose();
}

module.exports = { activate, deactivate };
