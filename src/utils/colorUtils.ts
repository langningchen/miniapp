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
export type RGBA = { r: number; g: number; b: number; a: number };

function clamp(v: number, min: number, max: number): number {
    if (v < min) return min;
    if (v > max) return max;
    return v;
}

export function parseColorString(input: any): RGBA {
    const s = String(input || '').trim();
    let m = /^#([0-9a-fA-F]{6})([0-9a-fA-F]{2})?$/.exec(s);
    if (m) {
        const n = parseInt(m[1], 16);
        return {
            r: (n >> 16) & 255,
            g: (n >> 8) & 255,
            b: n & 255,
            a: m[2] ? parseInt(m[2], 16) : 255,
        };
    }
    m = /^rgba?\(\s*([0-9.]+)\s*,\s*([0-9.]+)\s*,\s*([0-9.]+)(?:\s*,\s*([0-9.]+))?\s*\)$/.exec(s);
    if (m) {
        const alpha = m[4] != null ? clamp(parseFloat(m[4]), 0, 1) : 1;
        return {
            r: clamp(Math.round(parseFloat(m[1])), 0, 255),
            g: clamp(Math.round(parseFloat(m[2])), 0, 255),
            b: clamp(Math.round(parseFloat(m[3])), 0, 255),
            a: clamp(Math.round(alpha * 255), 0, 255),
        };
    }
    return { r: 255, g: 255, b: 255, a: 255 };
}

export function colorHexString(c: RGBA): string {
    const h = (n: number): string => {
        const s = clamp(Math.round(n), 0, 255).toString(16);
        return s.length < 2 ? '0' + s : s;
    };
    return '#' + h(c.r) + h(c.g) + h(c.b);
}

// Weex 视图的 backgroundColor 不接受 rgba() 字符串，预览色块用 #rrggbb + opacity 表达 A 通道。
export function cssColorStyle(input: any): { backgroundColor: string; opacity: number } {
    const c = parseColorString(input);
    return {
        backgroundColor: colorHexString(c),
        opacity: Math.round((c.a / 255) * 1000) / 1000,
    };
}
