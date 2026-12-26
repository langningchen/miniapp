// Copyright (C) 2025 Langning Chen
//
// This file is part of miniapp.
//
// Markdown AST 类型。结构参考 marked / markdown-it 的 token 划分，
// 但只保留本项目渲染需要的节点，且全部是纯数据，便于在主机上单测。

export interface TextNode {
    type: 'text';
    text: string;
}

export interface StrongNode {
    type: 'strong';
    children: InlineNode[];
}

export interface EmNode {
    type: 'em';
    children: InlineNode[];
}

export interface DelNode {
    type: 'del';
    children: InlineNode[];
}

export interface CodeSpanNode {
    type: 'code';
    text: string;
}

export interface LinkNode {
    type: 'link';
    href: string;
    title: string;
    children: InlineNode[];
}

export interface ImageNode {
    type: 'image';
    src: string;
    alt: string;
    title: string;
}

export interface BreakNode {
    type: 'br';
}

export type InlineNode =
    | TextNode
    | StrongNode
    | EmNode
    | DelNode
    | CodeSpanNode
    | LinkNode
    | ImageNode
    | BreakNode;

export interface HeadingBlock {
    type: 'heading';
    level: number;
    inlines: InlineNode[];
}

export interface ParagraphBlock {
    type: 'paragraph';
    inlines: InlineNode[];
}

export interface CodeBlock {
    type: 'code';
    lang: string;
    text: string;
}

export interface BlockquoteBlock {
    type: 'blockquote';
    children: BlockNode[];
}

export interface ListItem {
    // 列表项首段的行内内容；后续段落/嵌套列表放在 children 里。
    inlines: InlineNode[];
    children: BlockNode[];
    // 任务列表：[ ] / [x]
    task: boolean | null;
    checked: boolean;
}

export interface ListBlock {
    type: 'list';
    ordered: boolean;
    start: number;
    items: ListItem[];
}

export interface TableBlock {
    type: 'table';
    header: InlineNode[][];
    rows: InlineNode[][][];
    align: Array<'left' | 'center' | 'right' | null>;
    // 每列的内容宽度（按字符估算，中文算 2），用于按内容分配列宽。
    widths: number[];
}

export interface HrBlock {
    type: 'hr';
}

export interface ImageBlock {
    type: 'image';
    src: string;
    alt: string;
    title: string;
}

export type BlockNode =
    | HeadingBlock
    | ParagraphBlock
    | CodeBlock
    | BlockquoteBlock
    | ListBlock
    | TableBlock
    | HrBlock
    | ImageBlock;
