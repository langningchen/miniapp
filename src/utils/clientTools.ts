// Copyright (C) 2025 Langning Chen
//
// This file is part of miniapp.
//
// miniapp is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.

import { ClientToolRequest, ClientToolResult } from '../@types/langningchen';
import { checkLength, countText, summarizeTextStats } from './textStats';

/** 读取可选的整数参数；非法值按未提供处理。 */
function optionalInt(value: unknown): number | null {
    if (typeof value === 'number' && Number.isFinite(value)) return Math.floor(value);
    if (typeof value === 'string' && value.trim() !== '') {
        const parsed = Number(value);
        if (Number.isFinite(parsed)) return Math.floor(parsed);
    }
    return null;
}

/**
 * 客户端工具的执行入口。
 *
 * 与 Codex / DeepSeek Harness 的 tool loop 对齐：模型返回 tool_use 后，
 * 客户端在本地执行工具，把结果作为 tool_result 回传，再让模型继续。
 * 新增工具只需要在这里加一个分支；原生层只负责声明和转发调用。
 */
export function executeClientTool(call: ClientToolRequest, lastUserText: string): ClientToolResult {
    switch (call.name) {
        case 'count_text': {
            const input = (call.input || {}) as Record<string, unknown>;
            const explicit = typeof input.text === 'string' ? input.text : '';
            // text 留空时统计用户最近一条消息：模型不必为了统计再把原文抄一遍，
            // 既省 token，也避免抄漏。
            const text = explicit.trim().length > 0 ? explicit : (lastUserText || '');
            if (text.trim().length === 0) {
                return {
                    toolUseId: call.toolUseId,
                    isError: true,
                    content: '没有可统计的文本：请传入 text，或先让用户发一条消息。',
                };
            }

            const stats = countText(text);
            const maxChars = optionalInt(input.max_chars);
            const minChars = optionalInt(input.min_chars);

            // 字数限制按“不含空白”的口径计算：中文写作里空格和换行不算字，
            // 但标点算。这个口径与 charsNoWhitespace 一致。
            const limits = checkLength(stats, maxChars, minChars);
            const result: Record<string, unknown> = {
                source: explicit.trim().length > 0 ? 'text' : 'user',
                summary: summarizeTextStats(stats),
                ...stats,
                ...limits,
            };

            // 给模型一句明确可执行的结论，避免它还要自己比较两个数字。
            let verdict = '';
            if (maxChars !== null) {
                verdict += result.fitsMax === true
                    ? `未超过 ${maxChars} 字上限。`
                    : `超过 ${maxChars} 字上限 ${result.overBy} 字，需要改短。`;
            }
            if (minChars !== null) {
                verdict += result.fitsMin === true
                    ? `已达到 ${minChars} 字下限。`
                    : `距 ${minChars} 字下限还差 ${result.shortBy} 字，需要补足。`;
            }
            if (verdict) {
                result.verdict = verdict;
                result.summary = `${String(result.summary)}${verdict}`;
            }

            return {
                toolUseId: call.toolUseId,
                isError: false,
                content: JSON.stringify(result),
            };
        }
        default:
            return {
                toolUseId: call.toolUseId,
                isError: true,
                content: `不支持的工具：${call.name || 'unknown'}`,
            };
    }
}
