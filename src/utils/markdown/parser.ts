// Copyright (C) 2025 Langning Chen
//
// This file is part of miniapp.
//
// 一个不依赖 DOM 的 Markdown 解析器。块级规则与行内规则参考了
// marked（MIT）的 Tokenizer 组织方式，节点结构参考 markdown-it 的
// token 划分，但代码按本项目的小屏渲染需求重写：
//   - 只保留 heading/paragraph/code/quote/list/table/hr/image
//   - 行内只保留 strong/em/del/code/link/image/br
//   - 不执行 HTML，不引入额外依赖，方便在 QuickJS 里跑，也方便单测

import {
    BlockNode,
    InlineNode,
    ListBlock,
    ListItem,
    TableBlock,
} from './types';

const BLOCK_START = /^(?:\s{0,3}(?:#{1,6}(?:\s|$)|>|(?:`{3,}|~{3,})|(?:[-+*]|\d{1,9}[.)])\s+)| {4,})/;

function expandTabs(line: string): string {
    let result = '';
    let column = 0;
    for (const ch of line) {
        if (ch === '\t') {
            const spaces = 4 - (column % 4);
            result += ' '.repeat(spaces);
            column += spaces;
        } else {
            result += ch;
            column++;
        }
    }
    return result;
}

function isBlank(line: string): boolean {
    return line.trim().length === 0;
}

function leadingSpaces(line: string): number {
    return line.length - line.trimStart().length;
}

function normalizeSource(source: string): string[] {
    return (source || '').replace(/\r\n?/g, '\n').split('\n').map(expandTabs);
}

interface ListMarker {
    indent: number;
    ordered: boolean;
    number: number;
    contentIndent: number;
    content: string;
}

function matchListMarker(line: string): ListMarker | null {
    const match = /^(\s*)([-+*]|\d{1,9}[.)])\s+(.*)$/.exec(line);
    if (!match) return null;
    const marker = match[2];
    return {
        indent: match[1].length,
        ordered: /^\d/.test(marker),
        number: /^\d/.test(marker) ? parseInt(marker, 10) : 1,
        contentIndent: match[0].length - match[3].length,
        content: match[3],
    };
}

function isHr(line: string): boolean {
    return /^\s{0,3}(?:(?:\*\s*){3,}|(?:-\s*){3,}|(?:_\s*){3,})$/.test(line);
}

function isFenceStart(line: string): RegExpExecArray | null {
    return /^\s{0,3}(`{3,}|~{3,})(.*)$/.exec(line);
}

function isTableDelimiter(line: string): boolean {
    return /^\s*\|?\s*:?-{2,}:?\s*(?:\|\s*:?-{2,}:?\s*)+\|?\s*$/.test(line);
}

function splitTableRow(line: string): string[] {
    let value = line.trim();
    if (value.startsWith('|')) value = value.slice(1);
    if (value.endsWith('|') && !value.endsWith('\\|')) value = value.slice(0, -1);

    const cells: string[] = [];
    let current = '';
    for (let i = 0; i < value.length; i++) {
        const ch = value[i];
        if (ch === '\\' && value[i + 1] === '|') {
            current += '|';
            i++;
        } else if (ch === '|') {
            cells.push(current.trim());
            current = '';
        } else {
            current += ch;
        }
    }
    cells.push(current.trim());
    return cells;
}

function tableAlign(cell: string): 'left' | 'center' | 'right' | null {
    const value = cell.trim();
    const left = value.startsWith(':');
    const right = value.endsWith(':');
    if (left && right) return 'center';
    if (right) return 'right';
    if (left) return 'left';
    return null;
}

function startsBlock(lines: string[], index: number): boolean {
    const line = lines[index];
    if (isBlank(line)) return true;
    if (isFenceStart(line)) return true;
    if (/^\s{0,3}#{1,6}(?:\s|$)/.test(line)) return true;
    if (isHr(line)) return true;
    if (/^\s{0,3}>/.test(line)) return true;
    if (matchListMarker(line)) return true;
    if (index + 1 < lines.length && isTableDelimiter(lines[index + 1]) && line.includes('|')) return true;
    return false;
}

export function parseMarkdown(source: string): BlockNode[] {
    return parseBlocks(normalizeSource(source));
}

function parseBlocks(lines: string[]): BlockNode[] {
    const blocks: BlockNode[] = [];
    let index = 0;

    while (index < lines.length) {
        const line = lines[index];

        if (isBlank(line)) {
            index++;
            continue;
        }

        // 围栏代码块：``` 或 ~~~
        const fence = isFenceStart(line);
        if (fence) {
            const marker = fence[1][0];
            const length = fence[1].length;
            const lang = (fence[2] || '').trim().split(/\s+/)[0] || '';
            const codeLines: string[] = [];
            index++;
            while (index < lines.length) {
                const close = new RegExp('^\\s{0,3}' + (marker === '`' ? '`' : '~') + '{' + length + ',}\\s*$');
                if (close.test(lines[index])) {
                    index++;
                    break;
                }
                codeLines.push(lines[index]);
                index++;
            }
            blocks.push({ type: 'code', lang, text: codeLines.join('\n') });
            continue;
        }

        // ATX 标题
        const heading = /^\s{0,3}(#{1,6})(?:\s+(.*?))?\s*#*\s*$/.exec(line);
        if (heading) {
            blocks.push({
                type: 'heading',
                level: heading[1].length,
                inlines: parseInline(heading[2] || ''),
            });
            index++;
            continue;
        }

        // Setext 标题：上一行文字 + === / ---
        if (index + 1 < lines.length && !isHr(line)
            && /^\s{0,3}(=+|-+)\s*$/.test(lines[index + 1])) {
            const level = lines[index + 1].trim().startsWith('=') ? 1 : 2;
            blocks.push({
                type: 'heading',
                level,
                inlines: parseInline(line.trim()),
            });
            index += 2;
            continue;
        }

        // 分隔线
        if (isHr(line)) {
            blocks.push({ type: 'hr' });
            index++;
            continue;
        }

        // 引用：连续以 > 开头的行
        if (/^\s{0,3}>/.test(line)) {
            const quoteLines: string[] = [];
            while (index < lines.length && (/^\s{0,3}>/.test(lines[index]) || isBlank(lines[index]))) {
                if (isBlank(lines[index])) {
                    quoteLines.push('');
                } else {
                    quoteLines.push(lines[index].replace(/^\s{0,3}>\s?/, ''));
                }
                index++;
            }
            blocks.push({ type: 'blockquote', children: parseBlocks(quoteLines) });
            continue;
        }

        // 列表
        if (matchListMarker(line)) {
            const result = parseList(lines, index);
            blocks.push(result.block);
            index = result.next;
            continue;
        }

        // 表格
        if (line.includes('|') && index + 1 < lines.length && isTableDelimiter(lines[index + 1])) {
            const result = parseTable(lines, index);
            blocks.push(result.block);
            index = result.next;
            continue;
        }

        // 缩进代码块
        if (/^ {4,}/.test(line)) {
            const codeLines: string[] = [];
            while (index < lines.length && (/^ {4,}/.test(lines[index]) || isBlank(lines[index]))) {
                codeLines.push(lines[index].slice(4));
                index++;
            }
            blocks.push({ type: 'code', lang: '', text: codeLines.join('\n').replace(/\n+$/, '') });
            continue;
        }

        // 段落：直到空行或下一个块级结构
        const paragraph: string[] = [line];
        index++;
        while (index < lines.length && !isBlank(lines[index]) && !startsBlock(lines, index)) {
            paragraph.push(lines[index]);
            index++;
        }
        blocks.push({ type: 'paragraph', inlines: parseInline(paragraph.join('\n')) });
    }

    return blocks;
}

function parseList(lines: string[], start: number): { block: ListBlock; next: number } {
    const first = matchListMarker(lines[start]) as ListMarker;
    const baseIndent = first.indent;
    const ordered = first.ordered;
    const listStart = first.number;
    const items: ListItem[] = [];
    let index = start;

    while (index < lines.length) {
        const marker = matchListMarker(lines[index]);
        if (!marker || marker.indent !== baseIndent || marker.ordered !== ordered) break;

        const itemLines: string[] = [marker.content];
        index++;

        while (index < lines.length) {
            const line = lines[index];
            if (isBlank(line)) {
                // 空行之后如果还是本列表的续行/下一项，保留空行继续
                let lookahead = index + 1;
                while (lookahead < lines.length && isBlank(lines[lookahead])) lookahead++;
                if (lookahead >= lines.length) break;
                const nextMarker = matchListMarker(lines[lookahead]);
                const nextIndent = leadingSpaces(lines[lookahead]);
                if (nextMarker && nextMarker.indent === baseIndent && nextMarker.ordered === ordered) {
                    index = lookahead;
                    break;
                }
                if (nextIndent > baseIndent) {
                    itemLines.push('');
                    index++;
                    continue;
                }
                break;
            }

            const nextMarker = matchListMarker(line);
            if (nextMarker && nextMarker.indent <= baseIndent) break;

            const indent = leadingSpaces(line);
            if (indent > baseIndent) {
                const trim = Math.min(indent, marker.contentIndent);
                itemLines.push(line.slice(trim));
                index++;
                continue;
            }

            // 懒续行：普通文本可以接在列表项段落后面。
            // 遇到标题/围栏/引用等块级结构则结束当前项。
            if (BLOCK_START.test(line) && !matchListMarker(line)) break;
            itemLines.push(line.trim());
            index++;
        }

        let task: boolean | null = null;
        let checked = false;
        const taskMatch = /^\[([ xX])\]\s+(.*)$/.exec(itemLines[0] || '');
        if (taskMatch) {
            task = true;
            checked = taskMatch[1].toLowerCase() === 'x';
            itemLines[0] = taskMatch[2];
        }

        const children = parseBlocks(itemLines);
        let inlines: InlineNode[] = [];
        if (children.length > 0 && children[0].type === 'paragraph') {
            inlines = (children.shift() as any).inlines;
        }
        items.push({ inlines, children, task, checked });

        // 跳过列表项之间的空行
        let lookahead = index;
        while (lookahead < lines.length && isBlank(lines[lookahead])) lookahead++;
        if (lookahead < lines.length) {
            const nextMarker = matchListMarker(lines[lookahead]);
            if (nextMarker && nextMarker.indent === baseIndent && nextMarker.ordered === ordered) {
                index = lookahead;
            }
        }
    }

    return { block: { type: 'list', ordered, start: listStart, items }, next: index };
}

function parseTable(lines: string[], start: number): { block: TableBlock; next: number } {
    const header = splitTableRow(lines[start]);
    const delimiter = splitTableRow(lines[start + 1]);
    const align = delimiter.map(tableAlign);
    const rows: InlineNode[][][] = [];
    let index = start + 2;

    while (index < lines.length && !isBlank(lines[index]) && lines[index].includes('|')) {
        const cells = splitTableRow(lines[index]);
        if (cells.length === 0) break;
        rows.push(cells.map((cell) => parseInline(cell)));
        index++;
    }

    // 列宽按“最长单元格”估算：中文按 2 个单位、ASCII 按 1 个单位。
    // 设备上拿不到真实文本宽度（没有 offsetWidth / getBoundingClientRect），
    // 这个估算用于按内容分配列宽，避免像“列 / 说明”这种表第一列空一大块。
    const columnWidths: number[] = header.map(() => 0);
    const measure = (text: string): number => {
        let width = 0;
        for (const ch of Array.from(text)) {
            const code = ch.codePointAt(0) || 0;
            const wide = (code >= 0x1100 && code <= 0x115f)
                || (code >= 0x2e80 && code <= 0xa4cf)
                || (code >= 0xac00 && code <= 0xd7a3)
                || (code >= 0xf900 && code <= 0xfaff)
                || (code >= 0xfe30 && code <= 0xfe6f)
                || (code >= 0xff00 && code <= 0xff60)
                || (code >= 0xffe0 && code <= 0xffe6);
            width += wide ? 2 : 1;
        }
        return width;
    };
    header.forEach((cell, cellIndex) => {
        columnWidths[cellIndex] = Math.max(columnWidths[cellIndex] || 0, measure(cell));
    });
    for (const row of lines.slice(start + 2, index)) {
        const cells = splitTableRow(row);
        cells.forEach((cell, cellIndex) => {
            if (cellIndex >= columnWidths.length) return;
            columnWidths[cellIndex] = Math.max(columnWidths[cellIndex], measure(cell));
        });
    }

    return {
        block: {
            type: 'table',
            header: header.map((cell) => parseInline(cell)),
            rows,
            align,
            widths: columnWidths,
        },
        next: index,
    };
}

// ── 行内解析 ──────────────────────────────────────────────────────

function appendText(nodes: InlineNode[], text: string): void {
    if (!text) return;
    const decoded = decodeEntities(text);
    const last = nodes[nodes.length - 1];
    if (last && last.type === 'text') {
        last.text += decoded;
    } else {
        nodes.push({ type: 'text', text: decoded });
    }
}

function decodeEntities(text: string): string {
    return text
        .replace(/&nbsp;/gi, ' ')
        .replace(/&lt;/gi, '<')
        .replace(/&gt;/gi, '>')
        .replace(/&quot;/gi, '"')
        .replace(/&#39;/gi, "'")
        .replace(/&amp;/gi, '&')
        .replace(/&#(\d+);/g, (_, code) => String.fromCharCode(parseInt(code, 10)))
        .replace(/&#x([0-9a-f]+);/gi, (_, code) => String.fromCharCode(parseInt(code, 16)));
}

function findClosing(text: string, from: number, marker: string): number {
    let index = from;
    while (index < text.length) {
        if (text[index] === '\\') {
            index += 2;
            continue;
        }
        if (text.startsWith(marker, index)) return index;
        index++;
    }
    return -1;
}

function findMatchingBracket(text: string, start: number): number {
    let depth = 0;
    for (let i = start; i < text.length; i++) {
        if (text[i] === '\\') {
            i++;
            continue;
        }
        if (text[i] === '[') depth++;
        else if (text[i] === ']') {
            depth--;
            if (depth === 0) return i;
        }
    }
    return -1;
}

interface Destination {
    href: string;
    title: string;
    end: number;
}

function parseDestination(text: string, start: number): Destination | null {
    let index = start;
    while (index < text.length && /\s/.test(text[index])) index++;
    if (text[index] === ')') return { href: '', title: '', end: index + 1 };

    let href = '';
    if (text[index] === '<') {
        const close = text.indexOf('>', index + 1);
        if (close === -1) return null;
        href = text.slice(index + 1, close);
        index = close + 1;
    } else {
        while (index < text.length && !/[\s)]/.test(text[index])) {
            href += text[index];
            index++;
        }
    }

    while (index < text.length && /\s/.test(text[index])) index++;

    let title = '';
    const quote = text[index];
    if (quote === '"' || quote === "'") {
        const close = text.indexOf(quote, index + 1);
        if (close === -1) return null;
        title = text.slice(index + 1, close);
        index = close + 1;
        while (index < text.length && /\s/.test(text[index])) index++;
    }

    if (text[index] !== ')') return null;
    return { href, title, end: index + 1 };
}

function plainText(nodes: InlineNode[]): string {
    let result = '';
    for (const node of nodes) {
        if (node.type === 'text' || node.type === 'code') result += node.text;
        else if (node.type === 'br') result += '\n';
        else if (node.type === 'image') result += node.alt;
        else result += plainText(node.children);
    }
    return result;
}

export function parseInline(text: string): InlineNode[] {
    const nodes: InlineNode[] = [];
    let buffer = '';
    let index = 0;

    const flush = () => {
        if (buffer) {
            appendText(nodes, buffer);
            buffer = '';
        }
    };

    while (index < text.length) {
        const ch = text[index];

        // 硬换行：反斜杠 + 换行
        if (ch === '\\' && text[index + 1] === '\n') {
            flush();
            nodes.push({ type: 'br' });
            index += 2;
            continue;
        }

        // 转义
        if (ch === '\\' && index + 1 < text.length && /[\\`*_{}\[\]()#+\-.!>~|]/.test(text[index + 1])) {
            buffer += text[index + 1];
            index += 2;
            continue;
        }

        // 行内代码
        if (ch === '`') {
            const match = /^(`+)([\s\S]*?)\1/.exec(text.slice(index));
            if (match) {
                flush();
                let code = match[2].replace(/\n/g, ' ');
                if (code.length > 2 && code.startsWith(' ') && code.endsWith(' ')) {
                    code = code.slice(1, -1);
                }
                nodes.push({ type: 'code', text: code });
                index += match[0].length;
                continue;
            }
        }

        // 图片
        if (ch === '!' && text[index + 1] === '[') {
            const close = findMatchingBracket(text, index + 1);
            if (close !== -1 && text[close + 1] === '(') {
                const destination = parseDestination(text, close + 2);
                if (destination) {
                    flush();
                    const alt = plainText(parseInline(text.slice(index + 2, close))).trim();
                    nodes.push({
                        type: 'image',
                        src: destination.href,
                        alt,
                        title: destination.title,
                    });
                    index = destination.end;
                    continue;
                }
            }
        }

        // 链接
        if (ch === '[') {
            const close = findMatchingBracket(text, index);
            if (close !== -1 && text[close + 1] === '(') {
                const destination = parseDestination(text, close + 2);
                if (destination) {
                    flush();
                    nodes.push({
                        type: 'link',
                        href: destination.href,
                        title: destination.title,
                        children: parseInline(text.slice(index + 1, close)),
                    });
                    index = destination.end;
                    continue;
                }
            }
        }

        // 自动链接
        if (ch === '<') {
            const match = /^<((?:https?:\/\/|mailto:)[^>\s]+)>/.exec(text.slice(index));
            if (match) {
                flush();
                const href = match[1];
                const label = href.replace(/^mailto:/, '');
                nodes.push({
                    type: 'link',
                    href,
                    title: '',
                    children: [{ type: 'text', text: label }],
                });
                index += match[0].length;
                continue;
            }
        }

        // 加粗 / 斜体 / 删除线
        if (ch === '*' || ch === '_' || ch === '~') {
            let marker = '';
            if (ch === '~' && text[index + 1] === '~') marker = '~~';
            else if (ch === '*' && text[index + 1] === '*') marker = '**';
            else if (ch === '_' && text[index + 1] === '_') marker = '__';
            else marker = ch;

            // 下划线强调不能出现在单词中间（foo_bar_baz 保持原样）
            const intraword = (marker === '_' || marker === '__')
                && index > 0 && /[A-Za-z0-9]/.test(text[index - 1]);
            if (!intraword) {
                const close = findClosing(text, index + marker.length, marker);
                if (close !== -1 && close > index + marker.length
                    && !(marker === '~' && text[index + marker.length] === '~')) {
                    flush();
                    const inner = parseInline(text.slice(index + marker.length, close));
                    if (marker === '**' || marker === '__') {
                        nodes.push({ type: 'strong', children: inner });
                    } else if (marker === '~~') {
                        nodes.push({ type: 'del', children: inner });
                    } else {
                        nodes.push({ type: 'em', children: inner });
                    }
                    index = close + marker.length;
                    continue;
                }
            }
        }

        // 裸链接：不要求前面一定是空白，中文冒号/括号后面也要识别
        if ((ch === 'h' || ch === 'H') && /^https?:\/\//i.test(text.slice(index))
            && (index === 0 || !/[A-Za-z0-9]/.test(text[index - 1]))) {
            const match = /^https?:\/\/[^\s<>()（）]+/i.exec(text.slice(index));
            if (match) {
                flush();
                let url = match[0];
                while (url.length > 0 && /[.,;:!?，。；：！？、）》】]$/.test(url)) {
                    url = url.slice(0, -1);
                }
                nodes.push({
                    type: 'link',
                    href: url,
                    title: '',
                    children: [{ type: 'text', text: url }],
                });
                index += url.length;
                continue;
            }
        }

        // 软换行按空格处理；行尾两个空格或反斜杠表示硬换行
        if (ch === '\n') {
            if (/ {2,}$/.test(buffer)) {
                buffer = buffer.replace(/ {2,}$/, '');
                flush();
                nodes.push({ type: 'br' });
            } else {
                flush();
                appendText(nodes, ' ');
            }
            index++;
            continue;
        }

        buffer += ch;
        index++;
    }

    flush();
    return nodes;
}
