// A small, dependency-free Ijr++ document model.
// It is not a compiler: it scans the indentation-based structure of a document
// to find declarations, parameters and blocks for the editor features
// (outline, folding, go-to-definition, hover, completion, semantic tokens).
'use strict';

const KEYWORDS = new Set([
    'func', 'class', 'data', 'ERROR', 'Public', 'Private', 'Protected', 'Custom',
    'static', 'self', 'SELF', 'inherits', 'return', 'if', 'else', 'for', 'while',
    'break', 'continue', 'import', 'using', 'include', 'from', 'as', 'new',
    'alloc', 'free', 'delete', 'signal', 'emit', 'property', 'ref', 'out', 'scoped',
    'and', 'or', 'not', 'true', 'false', 'null', 'Risk', 'Try', 'Except', 'call',
    'simd', 'super', 'temp', 'where', 'local', 'get', 'set', 'await', 'in'
]);

const TYPE_WORDS = new Set([
    'int', 'float', 'str', 'bool', 'void', 'nothing', 'auto', 'array', 'Dyn',
    'Any', 'IjrBig', 'SIMD', 'local', 'double', 'const', 'unsigned', 'signed',
    'long', 'short', 'char', 'size_t', 'ssize_t', 'wchar_t', 'uint8_t',
    'int8_t', 'uint16_t', 'int16_t', 'uint32_t', 'int32_t', 'uint64_t',
    'int64_t', 'uintptr_t', 'intptr_t'
]);

// First words that start a statement rather than a declaration.
const STATEMENT_WORDS = new Set([
    'return', 'if', 'else', 'for', 'while', 'break', 'continue', 'import',
    'using', 'include', 'from', 'print', 'printl', 'emit', 'delete', 'free',
    'call', 'super', 'new', 'get', 'set', 'where', 'inherits', 'signal',
    'property', 'func', 'class', 'data', 'Try', 'Except', 'await', 'throw'
]);

function indentWidth(line) {
    let width = 0;
    for (const ch of line) {
        if (ch === ' ') width += 1;
        else if (ch === '\t') width += 4;
        else break;
    }
    return width;
}

// Drop a backtick comment, respecting double-quoted strings.
function stripComment(line) {
    let inString = false;
    let escaped = false;
    for (let i = 0; i < line.length; i++) {
        const ch = line[i];
        if (inString) {
            if (escaped) escaped = false;
            else if (ch === '\\') escaped = true;
            else if (ch === '"') inString = false;
        } else if (ch === '"') {
            inString = true;
        } else if (ch === '`') {
            return line.slice(0, i);
        }
    }
    return line;
}

function findBalanced(text, openIndex, open, close) {
    let depth = 0;
    for (let i = openIndex; i < text.length; i++) {
        if (text[i] === open) depth++;
        else if (text[i] === close) {
            depth--;
            if (depth === 0) return i;
        }
    }
    return -1;
}

function splitTopLevel(text, separator) {
    const parts = [];
    let depth = 0;
    let start = 0;
    for (let i = 0; i < text.length; i++) {
        const ch = text[i];
        if (ch === '(' || ch === '[' || ch === '{' || ch === '<') depth++;
        else if (ch === ')' || ch === ']' || ch === '}' || ch === '>') depth = Math.max(0, depth - 1);
        else if (ch === separator && depth === 0) {
            parts.push(text.slice(start, i));
            start = i + 1;
        }
    }
    parts.push(text.slice(start));
    return parts;
}

// Parse a function parameter list into {name, type} entries.
function parseParameters(text) {
    const params = [];
    for (let part of splitTopLevel(text, ',')) {
        part = part.replace(/\.\.\.\s*$/, '').trim();
        if (!part) continue;
        part = part.replace(/=.*$/, '').trim();
        part = part.replace(/^(\$const|\$volatile|ref|out|scoped)\s+/, '').trim();
        if (!part) continue;
        const typed = part.match(/^(.+?)@?\s*\(\s*([^)]*)\)$/);
        if (typed) {
            const type = typed[1].trim();
            for (const name of typed[2].split(',')) {
                const clean = name.replace(/=.*$/, '').trim().split(/\s+/).pop();
                if (/^[A-Za-z_]\w*$/.test(clean)) params.push({ name: clean, type });
            }
            continue;
        }
        const nameFirst = part.match(/^([A-Za-z_]\w*)\s*:\s*(.+)$/);
        if (nameFirst) {
            params.push({ name: nameFirst[1], type: nameFirst[2].trim() });
            continue;
        }
        const last = part.split(/\s+/).pop();
        if (/^[A-Za-z_]\w*$/.test(last)) params.push({ name: last, type: part.slice(0, -last.length).trim() });
    }
    return params;
}

function wordColumn(line, word, from) {
    const index = line.indexOf(word, from || 0);
    return index < 0 ? Math.max(0, line.search(/\S/)) : index;
}

function declarationAt(code, line, container) {
    const text = code.trim();
    const out = [];

    const classMatch = code.match(/^\s*(?:(?:Public|Private|Protected|Custom)\s+)?(ERROR\s+)?class\s+([A-Za-z_]\w*)/);
    if (classMatch) {
        out.push({
            name: classMatch[2],
            kind: classMatch[1] ? 'error' : 'class',
            line,
            column: wordColumn(code, classMatch[2]),
            detail: classMatch[1] ? 'ERROR class' : 'class',
            signature: text.replace(/:\s*$/, '')
        });
        return out;
    }

    const dataMatch = code.match(/^\s*(?:(?:Public|Private|Protected|Custom)\s+)?data\s+([A-Za-z_]\w*)/);
    if (dataMatch) {
        out.push({
            name: dataMatch[1], kind: 'struct', line,
            column: wordColumn(code, dataMatch[1]),
            detail: 'data', signature: text.replace(/:\s*$/, '')
        });
        return out;
    }

    const funcMatch = code.match(/^\s*(?:(?:Public|Private|Protected|Custom)\s+)?(?:static\s+)?(?:Try\s+)?(?:\$[A-Za-z_]\w*(?:\([^)]*\))?\s+)*func\s+([^\s(]+)/);
    if (funcMatch) {
        const name = funcMatch[1];
        const nameIndex = code.indexOf(name, code.indexOf('func'));
        const openIndex = code.indexOf('(', nameIndex + name.length);
        let params = [];
        let signature = text;
        let detail = '';
        if (openIndex >= 0) {
            const closeIndex = findBalanced(code, openIndex, '(', ')');
            if (closeIndex > openIndex) {
                params = parseParameters(code.slice(openIndex + 1, closeIndex));
                const tail = code.slice(closeIndex + 1).split('`')[0].replace(/:\s*$/, '');
                const ret = tail.match(/->\s*([^:]+?)\s*(?:where\b.*)?$/);
                if (ret) detail = '-> ' + ret[1].trim();
                const where = tail.match(/\bwhere\b(.*)$/);
                if (where) detail += (detail ? ' ' : '') + 'where' + where[1].replace(/:\s*$/, '');
            }
        }
        const inClass = container && (container.kind === 'class' || container.kind === 'error' || container.kind === 'struct');
        let kind = 'function';
        if (inClass) kind = name === 'InMySelf' ? 'constructor' : name === 'Del' ? 'destructor' : 'method';
        out.push({
            name, kind, line, column: nameIndex,
            detail: detail || kind,
            signature, params
        });
        return out;
    }

    const propMatch = code.match(/^\s*property\s+([A-Za-z_]\w*)\s*(?::\s*([^\s=]+))?/);
    if (propMatch) {
        out.push({
            name: propMatch[1], kind: 'property', line,
            column: wordColumn(code, propMatch[1]),
            detail: propMatch[2] ? 'property: ' + propMatch[2] : 'property',
            type: propMatch[2] || '', signature: text.replace(/:\s*$/, '')
        });
        return out;
    }

    const signalMatch = code.match(/^\s*signal\s+([A-Za-z_]\w*)\s*(?::\s*(.+))?$/);
    if (signalMatch) {
        out.push({
            name: signalMatch[1], kind: 'signal', line,
            column: wordColumn(code, signalMatch[1]),
            detail: signalMatch[2] ? 'signal: ' + signalMatch[2].trim() : 'signal',
            type: signalMatch[2] ? signalMatch[2].trim() : '', signature: text
        });
        return out;
    }

    const inClass = container && (container.kind === 'class' || container.kind === 'error' || container.kind === 'struct');
    if (inClass) {
        const fieldMatch = code.match(/^\s*(?:(?:Public|Private|Protected|Custom)\s+)?(?:static\s+)?([A-Za-z_$][\w$]*(?:\s*::\s*[\w$]+)?(?:\[[^\]]*\])?(?:\s*\*)*)\s+([A-Za-z_]\w*)\s*(?:=.*)?$/);
        if (fieldMatch && !STATEMENT_WORDS.has(fieldMatch[1]) && !fieldMatch[1].includes('(')) {
            out.push({
                name: fieldMatch[2], kind: 'field', line,
                column: wordColumn(code, fieldMatch[2]),
                detail: fieldMatch[1].trim(), type: fieldMatch[1].trim(),
                signature: text
            });
            return out;
        }
    }

    // Local variables, inside a function or a nested block.
    const first = text.split(/[\s(:]/)[0];
    const forIn = code.match(/^\s*for\s+([A-Za-z_]\w*)\s+in\b/);
    if (forIn) {
        out.push({
            name: forIn[1], kind: 'variable', line,
            column: wordColumn(code, forIn[1]),
            detail: 'loop variable', signature: text
        });
        return out;
    }
    if (!STATEMENT_WORDS.has(first) && first !== 'else') {
        const infer = code.match(/^\s*([A-Za-z_]\w*)\s*:=/);
        if (infer) {
            out.push({
                name: infer[1], kind: 'variable', line,
                column: wordColumn(code, infer[1]),
                detail: 'variable', signature: text
            });
            return out;
        }
        const destructure = code.match(/^\s*\(\s*([A-Za-z_]\w*(?:\s*,\s*[A-Za-z_]\w*)+)\s*\)\s*:=/);
        if (destructure) {
            for (const name of destructure[1].split(',')) {
                out.push({
                    name: name.trim(), kind: 'variable', line,
                    column: wordColumn(code, name.trim()),
                    detail: 'destructured variable', signature: text
                });
            }
            return out;
        }
        const colon = code.match(/^\s*([A-Za-z_]\w*)\s*:\s*([^=]+?)\s*(?:=|$)/);
        if (colon) {
            out.push({
                name: colon[1], kind: 'variable', line,
                column: wordColumn(code, colon[1]),
                detail: colon[2].trim(), type: colon[2].trim(), signature: text
            });
            return out;
        }
        const typed = code.match(/^\s*(?:[$@][A-Za-z_]\w*\s+)*(?:(?:scoped|ref|out|static|const)\s+)*([A-Za-z_$][\w$]*(?:\s*::\s*[\w$]+)?(?:\[[^\]]*\])?(?:\s*\*)*)\s+([A-Za-z_]\w*)\s*(?::=|:|=|\b)/);
        if (typed && typed[1] !== 'return') {
            out.push({
                name: typed[2], kind: 'variable', line,
                column: wordColumn(code, typed[2]),
                detail: typed[1].trim(), type: typed[1].trim(), signature: text
            });
            return out;
        }
    }
    return out;
}

function blockEnd(lines, start, indent) {
    let end = start;
    for (let i = start + 1; i < lines.length; i++) {
        const code = stripComment(lines[i]);
        if (!code.trim()) continue;
        if (indentWidth(code) <= indent) break;
        end = i;
    }
    return end;
}

function docComment(lines, line) {
    const out = [];
    for (let i = line - 1; i >= 0; i--) {
        const text = lines[i].trim();
        if (!text.startsWith('`')) break;
        out.unshift(text.replace(/^`\s?/, ''));
    }
    return out.join('\n');
}

// Parse a whole document.
// Returns {lines, declarations, parameters}.
function parseDocument(text) {
    const lines = String(text).split(/\r?\n/);
    const declarations = [];
    const parameters = [];
    const stack = [];
    let count = 0;

    for (let line = 0; line < lines.length; line++) {
        const code = stripComment(lines[line]);
        if (!code.trim()) continue;
        const indent = indentWidth(code);
        while (stack.length && indent <= stack[stack.length - 1].indent) stack.pop();
        const container = stack.length ? stack[stack.length - 1].declaration : null;
        const found = declarationAt(code, line, container);
        for (const declaration of found) {
            declaration.indent = indent;
            declaration.container = container ? container.name : null;
            declaration.endLine = blockEnd(lines, line, indent);
            declaration.doc = docComment(lines, line);
            declarations.push(declaration);
            for (const param of declaration.params || []) {
                parameters.push({
                    name: param.name,
                    kind: 'parameter',
                    type: param.type,
                    line: declaration.line,
                    column: wordColumn(code, param.name),
                    detail: param.type ? param.type + ' parameter' : 'parameter',
                    container: declaration.name,
                    signature: declaration.signature
                });
            }
            if (++count > 5000) return { lines, declarations, parameters };
        }
        if (found.length) stack.push({ indent, declaration: found[0] });
    }
    return { lines, declarations, parameters };
}

// Normalize indentation to four spaces per nesting level and trim trailing
// whitespace. The nesting levels are taken from the existing indentation, so
// the formatter never changes the block structure - it only rewrites widths.
// Lines whose indentation does not match an existing level are left untouched.
function formatText(text) {
    const eol = text.includes('\r\n') ? '\r\n' : '\n';
    const lines = text.split(/\r?\n/);
    const levels = [0];
    const out = [];
    for (const line of lines) {
        if (!line.trim()) {
            out.push('');
            continue;
        }
        const leading = (line.match(/^[ \t]*/) || [''])[0];
        let width = 0;
        for (const ch of leading) width += ch === '\t' ? 4 : 1;
        const top = levels[levels.length - 1];
        let level;
        if (width > top) {
            levels.push(width);
            level = levels.length - 1;
        } else if (levels.includes(width)) {
            while (levels.length > 1 && levels[levels.length - 1] > width) levels.pop();
            level = levels.length - 1;
        } else {
            out.push(line.replace(/[ \t]+$/, ''));
            continue;
        }
        out.push('    '.repeat(level) + line.slice(leading.length).replace(/[ \t]+$/, ''));
    }
    return out.join(eol);
}

// Every whole-word occurrence of `name` outside strings and comments.
function findIdentifiers(text, name) {
    const found = [];
    const lines = String(text).split(/\r?\n/);
    const escaped = name.replace(/[.*+?^${}()|[\]\\]/g, '\\$&');
    const re = new RegExp('(^|[^A-Za-z0-9_$])' + escaped + '(?![A-Za-z0-9_$])', 'g');
    for (let line = 0; line < lines.length; line++) {
        const source = lines[line];
        let masked = '';
        let inString = false;
        let escapedChar = false;
        for (let i = 0; i < source.length; i++) {
            const ch = source[i];
            if (inString) {
                masked += ' ';
                if (escapedChar) escapedChar = false;
                else if (ch === '\\') escapedChar = true;
                else if (ch === '"') inString = false;
            } else if (ch === '"') {
                inString = true;
                masked += ' ';
            } else if (ch === '`') {
                masked += ' '.repeat(source.length - i);
                break;
            } else {
                masked += ch;
            }
        }
        re.lastIndex = 0;
        let match;
        while ((match = re.exec(masked))) {
            found.push({ line, column: match.index + match[1].length, length: name.length });
            re.lastIndex = match.index + match[1].length + name.length;
        }
    }
    return found;
}

const SEVERITIES = { error: 'error', 'fatal error': 'error', warning: 'warning', note: 'info', info: 'info' };

// Parse compiler output into structured diagnostics.
// Handles `error: message at line 3`, `error: message at line 3, column 7`,
// `path.ijr:3:7: error: message` and `path.ijr:3: error: message`.
function parseCompilerOutput(text, sourceName) {
    const result = [];
    const base = sourceName ? sourceName.split('/').pop() : null;
    for (const raw of String(text || '').split(/\r?\n/)) {
        let line = raw.trim();
        if (!line) continue;
        let location;
        let severity;
        let message;

        let m = line.match(/^(.*?):(\d+)(?::(\d+))?:\s*(fatal error|error|warning|note|info)\s*:\s*(.*)$/i);
        if (m) {
            const file = m[1];
            const fileBase = file.split('/').pop();
            if (base && file && fileBase !== base && /\.(cpp|hpp|h|cc|cxx)$/i.test(file)) continue;
            location = { line: Math.max(0, parseInt(m[2], 10) - 1), column: m[3] ? Math.max(0, parseInt(m[3], 10) - 1) : undefined };
            severity = SEVERITIES[m[4].toLowerCase()] || 'error';
            message = m[5].trim();
        } else {
            m = line.match(/^(fatal error|error|warning|note|info)\s*:\s*(.*)$/i);
            if (!m) continue;
            severity = SEVERITIES[m[1].toLowerCase()] || 'error';
            message = m[2].trim();
            const at = message.match(/\s+at\s+line\s+(\d+)(?:\s*[,:]\s*(?:column|col)\s*(\d+))?\s*$/i);
            if (at) {
                location = { line: Math.max(0, parseInt(at[1], 10) - 1), column: at[2] ? Math.max(0, parseInt(at[2], 10) - 1) : undefined };
                message = message.slice(0, at.index).trim();
            }
        }
        if (!location) location = { line: 0, column: undefined };
        result.push({ ...location, severity, message: message || line });
    }
    return result;
}

module.exports = {
    KEYWORDS,
    TYPE_WORDS,
    STATEMENT_WORDS,
    parseDocument,
    parseParameters,
    parseCompilerOutput,
    formatText,
    findIdentifiers,
    stripComment,
    indentWidth
};
