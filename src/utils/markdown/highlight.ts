// Copyright (C) 2025 Langning Chen
//
// This file is part of miniapp.
//
// 极简代码高亮：按语言把代码切成 token，交给渲染层上色。
//
// 关键词表参考 highlight.js 的 languages/*.js（BSD-3-Clause）里的
// RESERVED_WORDS / LITERALS / BUILT_INS 清单，规则本身是按本项目
// 的小屏需求重写的：只有“注释 / 字符串 / 数字 / 关键字 / 字面量 /
// 内建 / 函数名”几类，不做嵌套状态机，保证几十行代码在设备上也不卡。

export type TokenKind =
    | 'plain'
    | 'comment'
    | 'string'
    | 'number'
    | 'keyword'
    | 'literal'
    | 'builtin'
    | 'function'
    | 'operator';

export interface CodeToken {
    text: string;
    kind: TokenKind;
}

// 颜色表参考 github-dark 的配色习惯，按设备对比度微调过。
export const TOKEN_COLORS: Record<TokenKind, string> = {
    plain: '#d4d4d4',
    comment: '#7f8c98',
    string: '#ce9178',
    number: '#b5cea8',
    keyword: '#c586c0',
    literal: '#569cd6',
    builtin: '#4ec9b0',
    function: '#dcdcaa',
    operator: '#d4d4d4',
};

interface Language {
    keywords: Set<string>;
    literals: Set<string>;
    builtins: Set<string>;
    // 行注释标记
    lineComment: string[];
    // 块注释
    blockComment: [string, string] | null;
    // 字符串引号
    quotes: string[];
}

const JAVASCRIPT_KEYWORDS = [
    'as', 'in', 'of', 'if', 'for', 'while', 'finally', 'var', 'new',
    'function', 'do', 'return', 'void', 'else', 'break', 'catch',
    'instanceof', 'with', 'throw', 'case', 'default', 'try', 'switch',
    'continue', 'typeof', 'delete', 'let', 'yield', 'const', 'class',
    'debugger', 'async', 'await', 'static', 'import', 'from', 'export',
    'extends',
];

const JAVASCRIPT_LITERALS = ['true', 'false', 'null', 'undefined', 'NaN', 'Infinity', 'this', 'super'];

const JAVASCRIPT_BUILTINS = [
    'console', 'window', 'document', 'globalThis', 'Promise', 'Math', 'JSON',
    'Object', 'Array', 'String', 'Number', 'Boolean', 'Map', 'Set', 'Date',
    'Error', 'RegExp', 'Symbol', 'BigInt', 'parseInt', 'parseFloat',
];

const PYTHON_KEYWORDS = [
    'and', 'as', 'assert', 'async', 'await', 'break', 'case', 'class',
    'continue', 'def', 'del', 'elif', 'else', 'except', 'finally', 'for',
    'from', 'global', 'if', 'import', 'in', 'is', 'lambda', 'match',
    'nonlocal', 'not', 'or', 'pass', 'raise', 'return', 'try', 'while',
    'with', 'yield',
];

const PYTHON_LITERALS = ['True', 'False', 'None', '__debug__', 'Ellipsis', 'NotImplemented'];

const PYTHON_BUILTINS = [
    'abs', 'all', 'any', 'ascii', 'bin', 'bool', 'bytearray', 'bytes',
    'callable', 'chr', 'classmethod', 'compile', 'complex', 'delattr',
    'dict', 'dir', 'divmod', 'enumerate', 'eval', 'exec', 'filter',
    'float', 'format', 'frozenset', 'getattr', 'globals', 'hasattr',
    'hash', 'help', 'hex', 'id', 'input', 'int', 'isinstance', 'issubclass',
    'iter', 'len', 'list', 'locals', 'map', 'max', 'memoryview', 'min',
    'next', 'object', 'oct', 'open', 'ord', 'pow', 'print', 'property',
    'range', 'repr', 'reversed', 'round', 'set', 'setattr', 'slice',
    'sorted', 'staticmethod', 'str', 'sum', 'super', 'tuple', 'type',
    'vars', 'zip',
];

const C_KEYWORDS = [
    'auto', 'break', 'case', 'char', 'const', 'continue', 'default', 'do',
    'double', 'else', 'enum', 'extern', 'float', 'for', 'goto', 'if',
    'inline', 'int', 'long', 'register', 'restrict', 'return', 'short',
    'signed', 'sizeof', 'static', 'struct', 'switch', 'typedef', 'union',
    'unsigned', 'void', 'volatile', 'while', 'class', 'public', 'private',
    'protected', 'namespace', 'template', 'typename', 'new', 'delete',
    'operator', 'using', 'virtual', 'try', 'catch', 'throw', 'constexpr',
];

const C_LITERALS = ['true', 'false', 'nullptr', 'NULL'];

const SHELL_KEYWORDS = [
    'if', 'then', 'else', 'elif', 'fi', 'for', 'in', 'do', 'done', 'while',
    'until', 'case', 'esac', 'function', 'return', 'export', 'local',
    'readonly', 'unset', 'shift', 'source',
];

const SHELL_BUILTINS = [
    'echo', 'cd', 'ls', 'cat', 'grep', 'sed', 'awk', 'mkdir', 'rm', 'cp',
    'mv', 'chmod', 'chown', 'curl', 'wget', 'git', 'docker', 'npm', 'pnpm',
    'node', 'python3', 'pip', 'sh', 'bash', 'ssh', 'scp', 'tar', 'unzip',
];

const SQL_KEYWORDS = [
    'select', 'from', 'where', 'insert', 'into', 'values', 'update', 'set',
    'delete', 'create', 'table', 'alter', 'drop', 'join', 'left', 'right',
    'inner', 'outer', 'on', 'group', 'by', 'order', 'having', 'limit',
    'offset', 'union', 'all', 'distinct', 'as', 'and', 'or', 'not', 'null',
    'is', 'in', 'like', 'between', 'case', 'when', 'then', 'else', 'end',
];

const make = (
    keywords: string[],
    literals: string[],
    builtins: string[],
    lineComment: string[],
    blockComment: [string, string] | null,
    quotes: string[],
): Language => ({
    keywords: new Set(keywords),
    literals: new Set(literals),
    builtins: new Set(builtins),
    lineComment,
    blockComment,
    quotes,
});

const LANGUAGES: Record<string, Language> = {
    js: make(JAVASCRIPT_KEYWORDS, JAVASCRIPT_LITERALS, JAVASCRIPT_BUILTINS, ['//'], ['/*', '*/'], ['"', "'", '`']),
    python: make(PYTHON_KEYWORDS, PYTHON_LITERALS, PYTHON_BUILTINS, ['#'], null, ['"', "'"]),
    c: make(C_KEYWORDS, C_LITERALS, [], ['//'], ['/*', '*/'], ['"', "'"]),
    shell: make(SHELL_KEYWORDS, [], SHELL_BUILTINS, ['#'], null, ['"', "'"]),
    sql: make(SQL_KEYWORDS, [], [], ['--'], ['/*', '*/'], ['"', "'"]),
};

LANGUAGES.jsx = LANGUAGES.js;
LANGUAGES.ts = LANGUAGES.js;
LANGUAGES.tsx = LANGUAGES.js;
LANGUAGES.javascript = LANGUAGES.js;
LANGUAGES.typescript = LANGUAGES.js;
LANGUAGES.py = LANGUAGES.python;
LANGUAGES.cpp = LANGUAGES.c;
LANGUAGES.cc = LANGUAGES.c;
LANGUAGES.h = LANGUAGES.c;
LANGUAGES.bash = LANGUAGES.shell;
LANGUAGES.sh = LANGUAGES.shell;
LANGUAGES.zsh = LANGUAGES.shell;
LANGUAGES.mysql = LANGUAGES.sql;
LANGUAGES.postgresql = LANGUAGES.sql;

// 不带高亮的语言（纯文本、日志等）直接返回空数组，
// 渲染层据此走“整块单色”分支，省掉逐 token 的布局开销。
const PLAIN_LANGUAGES = new Set(['text', 'txt', 'plain', 'plaintext', 'log', 'output', '']);

export function isHighlightable(lang: string): boolean {
    const key = (lang || '').toLowerCase();
    if (PLAIN_LANGUAGES.has(key)) return false;
    return !!LANGUAGES[key];
}

function isIdentifierStart(ch: string): boolean {
    return /[A-Za-z_$\u4e00-\u9fff]/.test(ch);
}

function isIdentifierPart(ch: string): boolean {
    return /[A-Za-z0-9_$\u4e00-\u9fff]/.test(ch);
}

/**
 * 把代码切成 token。返回的 token 拼起来必须与原代码完全一致，
 * 这样渲染层可以按行直接拼接，不会丢字符。
 */
export function highlightCode(code: string, lang: string): CodeToken[] {
    const language = LANGUAGES[(lang || '').toLowerCase()];
    if (!language) return [{ text: code, kind: 'plain' }];

    const tokens: CodeToken[] = [];
    const push = (text: string, kind: TokenKind) => {
        if (!text) return;
        const last = tokens[tokens.length - 1];
        if (last && last.kind === kind) {
            last.text += text;
            return;
        }
        tokens.push({ text, kind });
    };

    let index = 0;
    while (index < code.length) {
        const ch = code[index];
        const rest = code.slice(index);

        // 行注释
        const lineMarker = language.lineComment.find((marker) => rest.startsWith(marker));
        if (lineMarker) {
            const end = code.indexOf('\n', index);
            const stop = end === -1 ? code.length : end;
            push(code.slice(index, stop), 'comment');
            index = stop;
            continue;
        }

        // 块注释
        if (language.blockComment && rest.startsWith(language.blockComment[0])) {
            const [open, close] = language.blockComment;
            const end = code.indexOf(close, index + open.length);
            const stop = end === -1 ? code.length : end + close.length;
            push(code.slice(index, stop), 'comment');
            index = stop;
            continue;
        }

        // 字符串
        if (language.quotes.includes(ch)) {
            const quote = ch;
            let cursor = index + 1;
            while (cursor < code.length) {
                if (code[cursor] === '\\') {
                    cursor += 2;
                    continue;
                }
                if (code[cursor] === quote) {
                    cursor++;
                    break;
                }
                // 单行字符串遇到未转义换行就收尾，避免把一个引号吞掉整段代码
                if (code[cursor] === '\n' && quote !== '`') break;
                cursor++;
            }
            push(code.slice(index, Math.min(cursor, code.length)), 'string');
            index = Math.min(cursor, code.length);
            continue;
        }

        // 数字
        if (/[0-9]/.test(ch) || (ch === '.' && /[0-9]/.test(code[index + 1] || ''))) {
            const match = /^(?:0[xXbBoO][0-9a-fA-F_]+|\d[\d_]*(?:\.\d*)?(?:[eE][-+]?\d+)?|\.\d+)/.exec(rest);
            if (match) {
                push(match[0], 'number');
                index += match[0].length;
                continue;
            }
        }

        // 标识符 / 关键字
        if (isIdentifierStart(ch)) {
            let cursor = index + 1;
            while (cursor < code.length && isIdentifierPart(code[cursor])) cursor++;
            const word = code.slice(index, cursor);
            const lower = word.toLowerCase();
            if (language.keywords.has(word) || language.keywords.has(lower)) {
                push(word, 'keyword');
            } else if (language.literals.has(word) || language.literals.has(lower)) {
                push(word, 'literal');
            } else if (language.builtins.has(word) || language.builtins.has(lower)) {
                push(word, 'builtin');
            } else if (code[cursor] === '(') {
                // 后面紧跟括号的标识符按函数名上色
                push(word, 'function');
            } else {
                push(word, 'plain');
            }
            index = cursor;
            continue;
        }

        // 其他字符按普通文本处理（运算符、空白、括号等）
        push(ch, 'plain');
        index++;
    }

    return tokens;
}
