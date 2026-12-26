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

import { UsageInfo } from '../@types/langningchen';

// 显式判断 NaN，避免 0 被 || 当成缺失值。
function toNumber(value: unknown, fallback: number): number {
    const parsed = Number(value);
    return Number.isFinite(parsed) ? parsed : fallback;
}

/** 解析原生层保存的用量记录。坏数据当作没有，不影响消息渲染。 */
export function parseUsage(raw: string | undefined): UsageInfo | undefined {
    if (!raw) return undefined;
    try {
        const parsed = JSON.parse(raw);
        // 数组也是 object，必须排除：否则会解析出一个全 0 的假记录，
        // 界面上就会多出一行没有意义的「入 0 出 0」。
        if (!parsed || typeof parsed !== 'object' || Array.isArray(parsed)) return undefined;
        return {
            inputTokens: toNumber(parsed.inputTokens, 0),
            cacheReadTokens: toNumber(parsed.cacheReadTokens, 0),
            cacheCreationTokens: toNumber(parsed.cacheCreationTokens, 0),
            outputTokens: toNumber(parsed.outputTokens, 0),
            toolSearch: toNumber(parsed.toolSearch, 0),
            toolFetch: toNumber(parsed.toolFetch, 0),
            ttftMs: toNumber(parsed.ttftMs, -1),
            totalMs: toNumber(parsed.totalMs, 0),
            outputChars: toNumber(parsed.outputChars, 0),
            tps: toNumber(parsed.tps, 0),
            inputCost: toNumber(parsed.inputCost, 0),
            cacheReadCost: toNumber(parsed.cacheReadCost, 0),
            outputCost: toNumber(parsed.outputCost, 0),
            totalCost: toNumber(parsed.totalCost, 0),
        };
    } catch {
        return undefined;
    }
}

/** 没有有效用量时返回空串，界面据此隐藏整行。 */
export function hasUsage(info: UsageInfo | undefined): boolean {
    if (!info) return false;
    return info.inputTokens > 0 || info.outputTokens > 0;
}

/**
 * token 数量按量级换算单位，避免一行里出现 1594 这种满是数字的写法。
 * 小于 1000 直接给原数，千位用 K，百万位用 M；整数不带小数点（1K 而不是 1.0K）。
 */
export function formatTokenCount(value: number): string {
    if (!(value > 0)) return '0';
    if (value < 1000) return String(Math.round(value));
    const scaled = value < 1000000 ? value / 1000 : value / 1000000;
    const unit = value < 1000000 ? 'K' : 'M';
    const text = scaled.toFixed(1);
    return (text.endsWith('.0') ? text.slice(0, -2) : text) + unit;
}

/** 首字延迟：统一用毫秒，和界面其它耗时口径一致。 */
export function formatTtft(ms: number): string {
    if (ms < 0) return '';
    return `${Math.round(ms)}ms`;
}

/** 速度：t/s。整秒部分不显示小数，个位数保留一位，避免 "12.0 t/s" 这种噪声。 */
export function formatTps(tps: number): string {
    if (!(tps > 0)) return '';
    return tps >= 10 ? `${Math.round(tps)} t/s` : `${tps.toFixed(1)} t/s`;
}

/**
 * 费用：单次对话通常只有几分钱，按量级选小数位。
 * 一律两位会把 ￥0.0026 显示成 ￥0.00，等于没有信息。
 */
export function formatCost(yuan: number): string {
    if (!(yuan > 0)) return '';
    if (yuan >= 1) return `￥${yuan.toFixed(2)}`;
    if (yuan >= 0.01) return `￥${yuan.toFixed(3)}`;
    return `￥${yuan.toFixed(4)}`;
}

/**
 * 一行详细的用量说明，放在工具按钮右侧。结构固定为：
 *   `xxx t/s · 首 xxxms · 入 xxxM · 缓 xxxM · 出 xxxM · ￥xxx.xx`
 * 峰谷单价差异不展示——标出来容易被误解成“这次算贵了”，只给最终金额。
 */
export function describeUsage(info: UsageInfo | undefined): string {
    if (!hasUsage(info)) return '';
    const usage = info as UsageInfo;

    const parts: string[] = [];

    const tps = formatTps(usage.tps);
    if (tps) parts.push(tps);

    const ttft = formatTtft(usage.ttftMs);
    if (ttft) parts.push(`首 ${ttft}`);

    parts.push(`入 ${formatTokenCount(usage.inputTokens)}`);

    parts.push(`缓 ${formatTokenCount(usage.cacheReadTokens)}`);

    parts.push(`出 ${formatTokenCount(usage.outputTokens)}`);

    const cost = formatCost(usage.totalCost);
    if (cost) parts.push(cost);

    return parts.join(' · ');
}
