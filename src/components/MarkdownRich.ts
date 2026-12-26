// Copyright (C) 2025 Langning Chen
//
// This file is part of miniapp.
//
// 一行行内富文本：flex-wrap 的 text run。
//
// 为什么不用原生 richtext：这台设备的 miniapp 运行时里 richtext 组件
// 不渲染任何内容（value JSON 和子 span 两种写法都试过）。改用多个带
// 样式的 text 组成可换行的一行，硬换行由父组件拆成多个 MarkdownRich。

import { defineComponent } from 'vue';
import { RenderSpan } from '../utils/markdown/render';

const MarkdownRich = defineComponent({
    name: 'MarkdownRich',
    props: {
        runs: {
            type: Array,
            default: () => [] as RenderSpan[],
        },
    },
    methods: {
        // 长 URL 按 / . ? 等逻辑边界切，普通长英文按 12 字符切。
        // 这样行尾折行时不会把 https://exa / mple.com 切成两半。
        splitWord(word: string): string[] {
            if (word.length <= 16) return [word];
            if (!/^https?:\/\//i.test(word)) {
                const chunks: string[] = [];
                for (let i = 0; i < word.length; i += 12)
                    chunks.push(word.slice(i, i + 12));
                return chunks;
            }
            const parts = word.split(/(?=[:/?#&=._-])/);
            const chunks: string[] = [];
            let current = '';
            for (const part of parts) {
                current += part;
                if (current.length >= 8) {
                    chunks.push(current);
                    current = '';
                }
            }
            if (current) chunks.push(current);
            return chunks;
        },
    },
    computed: {
        /**
         * 把长 run 切成小片。
         *
         * flex-wrap 的每个 text 是一个整体，整段链接会“成块”跳到下一行，
         * 看起来就像链接后面被强制换行。中文按单字、英文按单词切，
         * 让每个 flex item 足够小，行尾自然填充，链接也就能行内折行。
         */
        pieces(): RenderSpan[] {
            const result: RenderSpan[] = [];
            const isCjk = (code: number) => (
                (code >= 0x3400 && code <= 0x4dbf)
                || (code >= 0x4e00 && code <= 0x9fff)
                || (code >= 0xf900 && code <= 0xfaff)
                || (code >= 0x3000 && code <= 0x303f)
                || (code >= 0xff00 && code <= 0xffef)
            );

            for (const run of this.runs as RenderSpan[]) {
                const text = run.text || '';
                if (!text) continue;
                let word = '';
                const flush = () => {
                    if (!word) return;
                    for (const piece of this.splitWord(word))
                        result.push({ ...run, text: piece });
                    word = '';
                };
                for (const ch of Array.from(text)) {
                    const code = ch.codePointAt(0) || 0;
                    if (isCjk(code) || ch === '\n') {
                        flush();
                        result.push({ ...run, text: ch === '\n' ? ' ' : ch });
                    } else if (/\s/.test(ch)) {
                        flush();
                        result.push({ ...run, text: ' ' });
                    } else {
                        word += ch;
                        // 长 URL / 长英文单词也要能在中间折行，否则整块会跳行。
                        if (word.length >= 12) flush();
                    }
                }
                flush();
            }
            return result;
        },
    },
});

export default MarkdownRich;
