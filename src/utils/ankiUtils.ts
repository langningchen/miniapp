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
// Anki 页面的小型纯函数工具（不依赖原生模块）。

export type AnkiInfoRow = {
    label: string;
    value: string;
};

// 原生异常信息末尾通常带 " (in ...)"，界面只保留第一段。
export function ankiErrorText(error: unknown, fallback: string): string {
    let raw = '';
    try {
        if (typeof error === 'string') raw = error;
        else if (error && typeof (error as any).message === 'string') raw = (error as any).message;
        else if (error !== undefined && error !== null) raw = String(error);
    } catch (e) {
        raw = '';
    }
    const text = (raw || '').trim();
    if (!text) return fallback;
    if (text.indexOf('InvalidInput') >= 0) return '卡片状态已变化，请重试';
    const cut = text.indexOf(' (in ');
    return cut > 0 ? text.slice(0, cut) : text;
}

export function ankiCardTypeLabel(cardType: unknown): string {
    if (cardType === 0) return '新卡';
    if (cardType === 1) return '学习';
    if (cardType === 2) return '复习';
    return '未知';
}

export function shortDeckName(name: unknown): string {
    const raw = typeof name === 'string' ? name : '';
    if (!raw) return '';
    const i = raw.lastIndexOf('::');
    return i >= 0 ? raw.substring(i + 2) : raw;
}

// 原生把卡片 HTML 转成纯文本；这里按行拆开，避免 Weex <text> 不认换行。
export function splitLines(text: unknown): string[] {
    const raw = typeof text === 'string' ? text : '';
    if (!raw) return [];
    const normalized = raw.replace(/\r\n/g, '\n').replace(/\r/g, '\n');
    const lines = normalized.split('\n');
    const out: string[] = [];
    for (let i = 0; i < lines.length; i++) {
        if (lines[i].trim() !== '') out.push(lines[i]);
    }
    return out;
}

// 数值存在才格式化，避免 undefined.toFixed 崩溃。
export function safeFixed(value: unknown, digits: number): string {
    if (typeof value !== 'number' || !Number.isFinite(value)) return '—';
    return value.toFixed(digits);
}

export function safeInt(value: unknown): string {
    if (typeof value !== 'number' || !Number.isFinite(value)) return '—';
    return String(Math.round(value));
}
