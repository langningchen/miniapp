// Copyright (C) 2025 Langning Chen
//
// This file is part of miniapp.
//
// Markdown 渲染组件：解析一次，模板只遍历渲染模型。
// 嵌套引用/列表通过组件自身递归完成（name 注册后可自引用）。

import { defineComponent } from 'vue';
import { RenderBlock, renderMarkdown } from '../utils/markdown/render';

const MarkdownView = defineComponent({
    name: 'MarkdownView',
    props: {
        source: {
            type: String,
            default: '',
        },
        // 嵌套渲染时直接传已解析好的块，避免重复解析。
        nodes: {
            type: Array,
            default: null,
        },
        nested: {
            type: Boolean,
            default: false,
        },
        // 表格列宽分配用的可用宽度；0 表示沿用默认 520。
        tableWidth: {
            type: Number,
            default: 0,
        },
    },
    computed: {
        blocks(): RenderBlock[] {
            if (this.nodes && Array.isArray(this.nodes)) return this.nodes as RenderBlock[];
            const width = Number(this.tableWidth);
            return renderMarkdown(this.source || '', Number.isFinite(width) && width > 0 ? width : undefined);
        },
    },
    methods: {
        // 把带 \n 的 run 拆成多行，每行一个 flex-wrap 容器。
        // 不能把 \n 留在 text 里：Weex 的 text 会换行，但后面的 run
        // 不会跟着回到行首，排版会错位。
        linesOf(runs: any[]): any[][] {
            const lines: any[][] = [[]];
            for (const run of runs || []) {
                if (!run || !run.text) continue;
                const parts = String(run.text).split('\n');
                for (let index = 0; index < parts.length; index++) {
                    if (index > 0) lines.push([]);
                    if (parts[index]) {
                        lines[lines.length - 1].push({ ...run, text: parts[index] });
                    }
                }
            }
            return lines.length ? lines : [[]];
        },

        // 列宽来自 render 阶段的内容估算，这里只负责套到单元格上。
        // 宽度必须是行内 px：class 里的 flex: 1 会被内联样式覆盖。
        cellStyle(block: any, index: number): Record<string, string | number> {
            const widths = (block && block.widths) || [];
            if (!widths[index]) return { flex: 1 };
            return { width: widths[index] + 'px', flexGrow: 0, flexShrink: 0 };
        },
    },
});

export default MarkdownView;
