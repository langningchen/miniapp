// Copyright (C) 2025 Langning Chen
//
// This file is part of miniapp.
//
// 把 Markdown AST 转成“渲染模型”：
//   - 块级节点负责布局（标题、列表、代码块、表格……）
//   - 行内节点合并成带样式的文本 run，交给原生 richtext 的 span 渲染
// 这样模板里不需要递归判断行内节点，也不需要 WebView / HTML。

import { parseMarkdown } from './parser';
import { highlightCode, isHighlightable, TOKEN_COLORS } from './highlight';
import {
    BlockNode,
    InlineNode,
    ListItem,
    TableBlock,
} from './types';

export type InlineStyle = Record<string, string | number>;

export interface RenderSpan {
    text: string;
    style: InlineStyle;
    href?: string;
    title?: string;
    // 等宽字体：代码、勾选框、行内代码都走这个标记。
    mono?: boolean;
}

export interface RenderListItem {
    marker: string;
    runs: RenderSpan[];
    children: RenderBlock[];
    // 序号/勾选框用等宽字体对齐
    markerMono?: boolean;
}

export type RenderBlock =
    | { type: 'heading'; level: number; runs: RenderSpan[] }
    | { type: 'paragraph'; runs: RenderSpan[] }
    | { type: 'code'; lang: string; text: string; lines: RenderSpan[][] }
    | { type: 'blockquote'; children: RenderBlock[] }
    | { type: 'list'; ordered: boolean; items: RenderListItem[] }
    | {
        type: 'table';
        header: RenderSpan[][];
        rows: RenderSpan[][][];
        align: string[];
        // 每列的宽度（px），由字符估算换算而来，直接写进 style。
        widths: number[];
    }
    | { type: 'hr' }
    | { type: 'image'; src: string; alt: string; title: string };

const PARAGRAPH_STYLE: InlineStyle = {
    fontSize: '16px',
    color: '#ffffff',
};

const CODE_SPAN_STYLE: InlineStyle = {
    fontSize: '15px',
    color: '#ffcc80',
    backgroundColor: '#2d2d2d',
};

const LINK_STYLE: InlineStyle = {
    color: '#4da3ff',
    textDecoration: 'underline',
};

function headingStyle(level: number): InlineStyle {
    switch (level) {
        case 1: return { fontSize: '20px', color: '#ffc107', fontWeight: 'bold' };
        case 2: return { fontSize: '18px', color: '#ffc107', fontWeight: 'bold' };
        case 3: return { fontSize: '16px', color: '#7ee2a8', fontWeight: 'bold' };
        case 4: return { fontSize: '16px', color: '#ffffff', fontWeight: 'bold' };
        default: return { fontSize: '15px', color: '#dddddd', fontWeight: 'bold' };
    }
}

function mergeStyle(base: InlineStyle, extra: InlineStyle): InlineStyle {
    const style: InlineStyle = {};
    for (const key of Object.keys(base)) style[key] = base[key];
    for (const key of Object.keys(extra)) style[key] = extra[key];
    return style;
}

function pushSpan(spans: RenderSpan[], text: string, style: InlineStyle, href?: string, title?: string): void {
    if (!text) return;
    const last = spans[spans.length - 1];
    if (last && last.href === href && last.title === title && JSON.stringify(last.style) === JSON.stringify(style)) {
        last.text += text;
        return;
    }
    spans.push({ text, style, href, title });
}

function inlinePlainText(nodes: InlineNode[]): string {
    let text = '';
    for (const node of nodes) {
        if (node.type === 'text' || node.type === 'code') text += node.text;
        else if (node.type === 'br') text += ' ';
        else if (node.type === 'image') text += node.alt;
        else text += inlinePlainText(node.children);
    }
    return text;
}

function renderInline(nodes: InlineNode[], base: InlineStyle, href?: string): RenderSpan[] {
    const spans: RenderSpan[] = [];

    const walk = (items: InlineNode[], style: InlineStyle, currentHref?: string) => {
        for (const node of items) {
            switch (node.type) {
                case 'text':
                    pushSpan(spans, node.text, style, currentHref);
                    break;
                case 'br':
                    pushSpan(spans, '\n', style, currentHref);
                    break;
                case 'strong':
                    walk(node.children, mergeStyle(style, { fontWeight: 'bold', color: '#ffc107' }), currentHref);
                    break;
                case 'em':
                    walk(node.children, mergeStyle(style, { fontStyle: 'italic', color: '#7ee2a8' }), currentHref);
                    break;
                case 'del':
                    walk(node.children, mergeStyle(style, { textDecoration: 'line-through', color: '#ff7b72' }), currentHref);
                    break;
                case 'code':
                    pushSpan(spans, node.text, mergeStyle(style, CODE_SPAN_STYLE), currentHref);
                    if (spans.length) spans[spans.length - 1].mono = true;
                    break;
                case 'link': {
                    // 设备上没有打开浏览器的 API，链接不可点击；
                    // 在标签后面直接把 URL 也渲染出来，用户至少能照着输入。
                    const label = inlinePlainText(node.children).trim();
                    walk(node.children, mergeStyle(style, LINK_STYLE), node.href);
                    if (node.href && node.href !== label) {
                        // 括号和 URL 分开成三个 run：
                        // URL 可以按 / . ? 等边界折行，不会把括号也带过去。
                        const urlStyle = mergeStyle(style, { color: '#8fc7ff', fontSize: '13px' });
                        // 括号不带 href：否则会被 pushSpan 合并回 URL，
                        // 折行时又变成整块。
                        pushSpan(spans, ' (', urlStyle);
                        pushSpan(spans, node.href, urlStyle, node.href);
                        pushSpan(spans, ')', urlStyle);
                    }
                    break;
                }
                case 'image':
                    pushSpan(
                        spans,
                        `[图片：${node.alt || node.src || '未命名'}]`,
                        mergeStyle(style, LINK_STYLE),
                        node.src,
                        node.title,
                    );
                    break;
            }
        }
    };

    walk(nodes, base, href);
    return spans;
}

// 表格默认可用总宽：屏幕 560px 减去外层与表格内边距。
// 宽屏页面按容器实际宽度传入，560 宽页面保持 520 不变。
const TABLE_AVAILABLE_WIDTH = 520;
// 单列最小宽度：再窄就放不下两个字加内边距。
const TABLE_MIN_COLUMN = 40;
// 单列最大占比：长列不能把短列挤到看不见。
const TABLE_MAX_RATIO = 0.72;
// 每字符宽度（14px 字号下的近似值），中文 2 个单位 = 14px。
const TABLE_CHAR_WIDTH = 7;

function tableColumnWidths(widths: number[], availableWidth: number): number[] {
    if (!widths.length) return [];
    const columns = widths.map((width) => Math.max(width, 2));
    const total = columns.reduce((sum, width) => sum + width, 0);
    const tableWidth = availableWidth > 0 ? availableWidth : TABLE_AVAILABLE_WIDTH;

    // 先按内容比例分配，再夹到 [最小宽度, 最大占比]。
    const pixels = columns.map((width) => tableWidth * width / total);
    const clamped = pixels.map((pixel) => Math.min(
        Math.max(pixel, TABLE_MIN_COLUMN),
        tableWidth * TABLE_MAX_RATIO,
    ));

    // 夹取之后总宽可能不等于可用宽度：把差额补给最宽的列，
    // 保证表格正好铺满一行，不会右边缺一块。
    let diff = tableWidth - clamped.reduce((sum, value) => sum + value, 0);
    while (Math.abs(diff) > 0.5) {
        let target = 0;
        for (let index = 1; index < clamped.length; index++)
            if (clamped[index] > clamped[target]) target = index;
        if (diff > 0) {
            clamped[target] += diff;
            diff = 0;
        } else {
            // 需要收窄：从最宽列里扣，但不低于最小宽度
            const room = clamped[target] - TABLE_MIN_COLUMN;
            if (room <= 0.5) break;
            const take = Math.min(-diff, room);
            clamped[target] -= take;
            diff += take;
        }
    }

    return clamped.map((pixel) => Math.round(pixel));
}

function renderTable(table: TableBlock, base: InlineStyle, availableWidth: number): RenderBlock {
    const widths = tableColumnWidths(table.widths || [], availableWidth);
    return {
        type: 'table',
        header: table.header.map((cell) => renderInline(cell, mergeStyle(base, { fontWeight: 'bold' }))),
        rows: table.rows.map((row) => row.map((cell) => renderInline(cell, base))),
        align: table.align.map((align) => align || 'left'),
        widths,
    };
}

function listItemMarker(item: ListItem, ordered: boolean, index: number, start: number): string {
    // 用 ASCII 勾选框：☑/☐ 在这台设备的字体里会缺字或变成方块。
    if (item.task) return item.checked ? '[x]' : '[ ]';
    return ordered ? `${start + index}.` : '•';
}

function renderCodeLines(text: string, lang: string): RenderSpan[][] {
    const sourceLines = text.split('\n');
    if (!isHighlightable(lang)) {
        // 不支持的语言：整行单色，行内不再切片，减少节点数量。
        return sourceLines.map((line) => [{
            text: line || ' ',
            style: { fontSize: '13px', color: '#d4d4d4' },
            mono: true,
        }]);
    }

    const lines: RenderSpan[][] = [];
    let current: RenderSpan[] = [];
    for (const token of highlightCode(text, lang)) {
        const style: InlineStyle = { fontSize: '13px', color: TOKEN_COLORS[token.kind] };
        const parts = token.text.split('\n');
        for (let index = 0; index < parts.length; index++) {
            if (index > 0) {
                lines.push(current);
                current = [];
            }
            if (parts[index]) {
                const run: RenderSpan = { text: parts[index], style, mono: true };
                const last = current[current.length - 1];
                if (last && last.style.color === style.color) last.text += run.text;
                else current.push(run);
            }
        }
    }
    lines.push(current);
    // 空行也要占一行高度，否则代码块的段落感会消失
    return lines.map((line) => (line.length ? line : [{
        text: ' ',
        style: { fontSize: '13px', color: '#d4d4d4' },
        mono: true,
    }]));
}

function renderBlocks(nodes: BlockNode[], base: InlineStyle, availableWidth: number): RenderBlock[] {
    const blocks: RenderBlock[] = [];

    for (const node of nodes) {
        switch (node.type) {
            case 'heading':
                blocks.push({
                    type: 'heading',
                    level: node.level,
                    runs: renderInline(node.inlines, headingStyle(node.level)),
                });
                break;
            case 'paragraph': {
                // 只有一张图片的段落单独处理，避免在富文本里塞一个不可点的大图标。
                if (node.inlines.length === 1 && node.inlines[0].type === 'image') {
                    const image = node.inlines[0];
                    blocks.push({
                        type: 'image',
                        src: image.src,
                        alt: image.alt,
                        title: image.title,
                    });
                } else {
                    blocks.push({
                        type: 'paragraph',
                        runs: renderInline(node.inlines, base),
                    });
                }
                break;
            }
            case 'code':
                blocks.push({
                    type: 'code',
                    lang: node.lang,
                    text: node.text,
                    lines: renderCodeLines(node.text, node.lang),
                });
                break;
            case 'blockquote':
                blocks.push({
                    type: 'blockquote',
                    children: renderBlocks(node.children, mergeStyle(base, { color: '#b8b8b8', fontSize: '15px' }), availableWidth),
                });
                break;
            case 'list':
                blocks.push({
                    type: 'list',
                    ordered: node.ordered,
                    items: node.items.map((item, index) => ({
                        marker: listItemMarker(item, node.ordered, index, node.start),
                        runs: renderInline(item.inlines, base),
                        children: renderBlocks(item.children, base, availableWidth),
                        // 勾选框和序号的宽度必须稳定，否则不同项的正文起点会错开。
                        markerMono: item.task === true || node.ordered,
                    })),
                });
                break;
            case 'table':
                blocks.push(renderTable(node, mergeStyle(base, { fontSize: '14px' }), availableWidth));
                break;
            case 'hr':
                blocks.push({ type: 'hr' });
                break;
            case 'image':
                blocks.push({
                    type: 'image',
                    src: node.src,
                    alt: node.alt,
                    title: node.title,
                });
                break;
        }
    }

    return blocks;
}

export function renderMarkdown(source: string, availableWidth: number = TABLE_AVAILABLE_WIDTH): RenderBlock[] {
    return renderBlocks(parseMarkdown(source), PARAGRAPH_STYLE, availableWidth);
}
