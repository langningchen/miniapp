// Copyright (C) 2025 Langning Chen
//
// This file is part of miniapp.
//
// miniapp is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// miniapp is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with miniapp.  If not, see <https://www.gnu.org/licenses/>.

import { Citation, TOOL_MARK, ToolCall } from '../@types/langningchen';

// 显式判断 NaN，避免 0 被 || 当成缺失值。
function toInteger(value: unknown, fallback: number): number {
    const parsed = Number(value);
    return Number.isFinite(parsed) ? parsed : fallback;
}

/**
 * 解析原生层保存的工具调用记录。坏数据一律当作没有，
 * 让历史消息仍能正常渲染而不是整条报错。
 */
export function parseToolCalls(raw: string | undefined): ToolCall[] {
    if (!raw) return [];
    try {
        const parsed = JSON.parse(raw);
        if (!Array.isArray(parsed)) return [];
        return parsed.filter((item: any) => item && typeof item === 'object').map((item: any) => ({
            step: toInteger(item.step, 0),
            // mark 0 是合法的“搜索”，不能用 || 兜底（0 会被当成假值）。
            mark: toInteger(item.mark, TOOL_MARK.TOOL_MARK_OTHER),
            title: typeof item.title === 'string' ? item.title : '',
            url: typeof item.url === 'string' ? item.url : '',
            done: item.done === true,
            sources: toInteger(item.sources, 0),
            order: toInteger(item.order, -1),
            reasoningAt: toInteger(item.reasoningAt, -1),
        }));
    } catch {
        return [];
    }
}

/** 按字符截断，超出加省略号。小屏上单行只能放十几个汉字。 */
export function truncate(text: string, limit: number): string {
    const value = (text || '').trim();
    if (value.length <= limit) return value;
    return value.slice(0, limit) + '…';
}

/**
 * 每行前缀符号：用单字符代替图标，小屏上不占额外宽度。
 */
export function toolGlyph(mark: TOOL_MARK): string {
    switch (mark) {
        case TOOL_MARK.TOOL_MARK_SEARCH: return '搜';
        case TOOL_MARK.TOOL_MARK_OPEN: return '开';
        case TOOL_MARK.TOOL_MARK_READ: return '读';
        case TOOL_MARK.TOOL_MARK_RUN: return '运';
        default: return '·';
    }
}

/**
 * 一行文字说明这次工具调用做了什么。措辞对齐 CmdPal：
 * 进行中用“正在…”，完成后用“已…”，并带上关键细节（查询词、来源数）。
 */
// 一行能放下的字数。屏幕只有 172px 宽，再多就会被省略号切掉，
// 但比之前的 16 字宽松得多，搜索词基本能完整看到。
const LINE_LIMIT = 30;

export function describeToolCall(call: ToolCall): string {
    // 服务端偶尔把动作名塞进 queries（如 ["Read"]），这类词不能当查询词展示。
    const raw = (call.title || '').trim();
    const detail = isActionWord(raw) ? '' : raw;
    const pending = !call.done;

    switch (call.mark) {
        case TOOL_MARK.TOOL_MARK_SEARCH:
            if (pending) return detail ? `搜索 ${truncate(detail, LINE_LIMIT)}` : '搜索中';
            if (call.sources > 0) {
                return detail
                    ? `搜索 ${truncate(detail, LINE_LIMIT)}（${call.sources} 条）`
                    : `搜索完成（${call.sources} 条结果）`;
            }
            return detail ? `搜索 ${truncate(detail, LINE_LIMIT)}` : '搜索完成';
        case TOOL_MARK.TOOL_MARK_OPEN: {
            // 已打开的页面优先显示标题；标题要到结果块才回填，
            // 在这之前用 URL 作临时替代，让用户知道正在看哪个页面。
            const title = isUrlLike(detail) ? '' : detail;
            const fallback = title ? '' : (call.url || (isUrlLike(detail) ? detail : ''));
            return (pending ? '打开 ' : '已打开 ')
                + truncate(title || fallback || '页面', LINE_LIMIT);
        }
        case TOOL_MARK.TOOL_MARK_READ: {
            const title = isUrlLike(detail) ? '' : detail;
            const fallback = title ? '' : (call.url || (isUrlLike(detail) ? detail : ''));
            return (pending ? '读取 ' : '已读取 ')
                + truncate(title || fallback || '页面', LINE_LIMIT);
        }
        case TOOL_MARK.TOOL_MARK_RUN:
            return (pending ? '执行 ' : '已执行 ') + truncate(detail || '工具', LINE_LIMIT);
        default:
            return detail ? truncate(detail, LINE_LIMIT) : '其他操作';
    }
}

// URL 只在确实需要时展示（例如没有标题可展示）。
export function isUrlLike(text: string): boolean {
    return /^https?:\/\//i.test((text || '').trim());
}

// 这些是工具动作名而非真实查询词，展示出来会让用户困惑。
function isActionWord(text: string): boolean {
    const lower = text.toLowerCase();
    return lower === 'read' || lower === 'open' || lower === 'search' || lower === 'find';
}

/** 解析参考来源；坏数据当作没有，保证消息仍可渲染。 */
export function parseCitations(raw: string | undefined): Citation[] {
    if (!raw) return [];
    try {
        const parsed = JSON.parse(raw);
        if (!Array.isArray(parsed)) return [];
        return parsed
            .filter((item: any) => item && typeof item === 'object')
            .map((item: any) => ({
                title: typeof item.title === 'string' ? item.title : '',
                url: typeof item.url === 'string' ? item.url : '',
            }))
            .filter((item) => item.url.length > 0 || item.title.length > 0);
    } catch {
        return [];
    }
}

/**
 * 小屏只显示一条来源，其余折叠成计数，避免撑爆气泡宽度。
 */
export function summarizeSources(call: ToolCall): string {
    if (call.mark !== TOOL_MARK.TOOL_MARK_SEARCH || call.sources <= 0) return '';
    return call.sources === 1 ? '1 个来源' : `${call.sources} 个来源`;
}
