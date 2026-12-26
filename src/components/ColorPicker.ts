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
import { defineComponent } from 'vue';
import { openSoftKeyboard } from '../utils/softKeyboardUtils';
import { getColorPickerLayout, resolveColorSquarePoint } from '../utils/viewport';

const COLOR_SIZE = 128;
const CURSOR_RADIUS = 5;

function hex2(n: number): string {
    const v = Math.max(0, Math.min(255, Math.round(n)));
    const s = v.toString(16);
    return s.length < 2 ? '0' + s : s;
}

function clamp(v: number, min: number, max: number): number {
    if (v < min) return min;
    if (v > max) return max;
    return v;
}

function hslToHex(h: number, s: number, l: number): string {
    const sat = s / 100;
    const lig = l / 100;
    const k = (n: number): number => (n + h / 30) % 12;
    const a = sat * Math.min(lig, 1 - lig);
    const f = (n: number): number => lig - a * Math.max(-1, Math.min(k(n) - 3, Math.min(9 - k(n), 1)));
    return '#' + hex2(Math.round(f(0) * 255)) + hex2(Math.round(f(8) * 255)) + hex2(Math.round(f(4) * 255));
}

function hslToRgb(h: number, s: number, l: number): { r: number; g: number; b: number } {
    const sat = s / 100;
    const lig = l / 100;
    const c = (1 - Math.abs(2 * lig - 1)) * sat;
    const x = c * (1 - Math.abs((h / 60) % 2 - 1));
    const m = lig - c / 2;
    let r = 0;
    let g = 0;
    let b = 0;
    if (h < 60) { r = c; g = x; }
    else if (h < 120) { r = x; g = c; }
    else if (h < 180) { g = c; b = x; }
    else if (h < 240) { g = x; b = c; }
    else if (h < 300) { r = x; b = c; }
    else { r = c; b = x; }
    return {
        r: Math.round((r + m) * 255),
        g: Math.round((g + m) * 255),
        b: Math.round((b + m) * 255),
    };
}

function rgbToHsl(r: number, g: number, b: number): { h: number; s: number; l: number } {
    const rr = r / 255;
    const gg = g / 255;
    const bb = b / 255;
    const max = Math.max(rr, gg, bb);
    const min = Math.min(rr, gg, bb);
    const l = (max + min) / 2;
    if (max === min) return { h: 0, s: 0, l };
    const d = max - min;
    const s = d / (1 - Math.abs(2 * l - 1));
    let h = 0;
    if (max === rr) h = ((gg - bb) / d) % 6;
    else if (max === gg) h = (bb - rr) / d + 2;
    else h = (rr - gg) / d + 4;
    h *= 60;
    if (h < 0) h += 360;
    return { h, s, l };
}

function parseColor(input: string): { r: number; g: number; b: number; a: number } {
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

function buildHueStrips(): { x: number; c: string }[] {
    const out: { x: number; c: string }[] = [];
    for (let i = 0; i < 128; i++) {
        out.push({ x: i + CURSOR_RADIUS, c: hslToHex(i / 128 * 360, 100, 50) });
    }
    return out;
}

function buildShadeStrips(): { y: number; c: string; o: number }[] {
    const out: { y: number; c: string; o: number }[] = [];
    for (let i = 0; i < 128; i++) {
        if (i < 64) out.push({ y: i + CURSOR_RADIUS, c: '#ffffff', o: 1 - i / 64 });
        else out.push({ y: i + CURSOR_RADIUS, c: '#000000', o: (i - 64) / 63 });
    }
    return out;
}

export default defineComponent({
    props: {
        value: { type: String, default: 'rgba(255, 255, 255, 1)' },
        alphaSlider: { type: Boolean, default: true },
    },

    data() {
        const layout = getColorPickerLayout();
        return {
            layout,
            hueStrips: buildHueStrips(),
            shadeStrips: buildShadeStrips(),
            hue: 0,
            pickerX: 0,
            pickerY: 0,
            r: '255',
            g: '255',
            b: '255',
            a: '255',
            colorTouchActive: false,
            lastTouchX: 0,
            lastTouchY: 0,
            lastEmitted: '',
        };
    },

    computed: {
        // 圆点相对 .color-square 容器（138x138，彩色区域从 (5,5) 开始，四周留 5px 给圆点）。
        colorCursorLeft(): number {
            return Math.round(this.pickerX * COLOR_SIZE);
        },
        colorCursorTop(): number {
            return Math.round(this.pickerY * COLOR_SIZE);
        },
    },

    watch: {
        // 父页面的 colorHex/activeColor 通常要等父组件 mounted（或异步读配置）后才更新，
        // 而子组件 mounted 更早；这里监听 value 变化并重新定位取色点，否则一进颜色页
        // 永远停在默认白色/左上角（设备1 实际当前色是半透明蓝色时也一样）。
        value(next: any) {
            if (typeof next !== 'string') return;
            const text = next.trim();
            if (!text) return;
            if (text === this.lastEmitted) return;
            const c = parseColor(text);
            if (String(c.r) === this.r && String(c.g) === this.g && String(c.b) === this.b && String(c.a) === this.a) return;
            this.applyColor(text);
            this.$forceUpdate();
        },
    },

    mounted() {
        this.applyColor(this.value);
    },

    methods: {
        pointOfTouch(t: any): { x: number; y: number } {
            const toNum = (v: any): number => {
                const n = Number(v);
                return Number.isFinite(n) ? n : 0;
            };
            let x = 0;
            let y = 0;
            if (t) {
                if (t.pageX != null) x = toNum(t.pageX);
                else if (t.clientX != null) x = toNum(t.clientX);
                else if (t.x != null) x = toNum(t.x);
                else if (t.screenX != null) x = toNum(t.screenX);
                if (t.pageY != null) y = toNum(t.pageY);
                else if (t.clientY != null) y = toNum(t.clientY);
                else if (t.y != null) y = toNum(t.y);
                else if (t.screenY != null) y = toNum(t.screenY);
            }
            return { x, y };
        },

        applyColor(input: string) {
            const c = parseColor(input);
            this.r = String(c.r);
            this.g = String(c.g);
            this.b = String(c.b);
            this.a = String(c.a);
            const hsl = rgbToHsl(c.r, c.g, c.b);
            this.hue = hsl.h;
            this.pickerX = hsl.h / 360;
            this.pickerY = clamp((100 - hsl.l * 100) / 100, 0, 1);
        },

        emitColor() {
            const r = clamp(Math.round(Number(this.r) || 0), 0, 255);
            const g = clamp(Math.round(Number(this.g) || 0), 0, 255);
            const b = clamp(Math.round(Number(this.b) || 0), 0, 255);
            const a = clamp(Math.round(Number(this.a) || 0), 0, 255);
            const alpha = Math.round((a / 255) * 1000) / 1000;
            const text = 'rgba(' + r + ', ' + g + ', ' + b + ', ' + alpha + ')';
            this.lastEmitted = text;
            this.$emit('change', text);
        },

        firstTouch(e: any): any {
            if (!e) return e;
            if (e.touches && e.touches.length) return e.touches[0];
            if (e.changedTouches && e.changedTouches.length) return e.changedTouches[0];
            return e;
        },

        // 把触摸坐标换算成 .color-square 局部坐标（0..128），同时兼容绝对坐标。
        touchLocalPoint(t: any): { x: number; y: number } | null {
            const p = this.pointOfTouch(t);
            return resolveColorSquarePoint(p.x, p.y, this.layout);
        },

        applyTouchPoint(p: { x: number; y: number }) {
            this.pickerX = clamp(p.x / COLOR_SIZE, 0, 1);
            this.pickerY = clamp(p.y / COLOR_SIZE, 0, 1);
            this.hue = this.pickerX * 360;
            const rgb = hslToRgb(this.hue, 100, 100 - this.pickerY * 100);
            this.r = String(rgb.r);
            this.g = String(rgb.g);
            this.b = String(rgb.b);
            this.emitColor();
            this.$forceUpdate();
        },

        onSurfaceTouchStart(e: any) {
            const p = this.touchLocalPoint(this.firstTouch(e));
            if (!p) {
                this.colorTouchActive = false;
                return;
            }
            this.colorTouchActive = true;
            this.lastTouchX = p.x;
            this.lastTouchY = p.y;
            this.applyTouchPoint(p);
        },

        onSurfaceTouch(e: any) {
            if (!this.colorTouchActive) return;
            const p = this.touchLocalPoint(this.firstTouch(e));
            if (!p) return;
            this.lastTouchX = p.x;
            this.lastTouchY = p.y;
            this.applyTouchPoint(p);
        },

        onSurfaceTouchEnd(e: any) {
            // 抬手时用 changedTouches 的最终坐标再应用一次；解析不到时回退到 start/move
            // 记录的最后一个局部坐标，避免最后一小段拖动丢失。
            if (this.colorTouchActive) {
                const t = e && e.changedTouches && e.changedTouches.length ? e.changedTouches[0] : null;
                const p = t ? this.touchLocalPoint(t) : null;
                this.applyTouchPoint(p || { x: this.lastTouchX, y: this.lastTouchY });
            }
            this.colorTouchActive = false;
        },

        editChannel(channel: string) {
            const get = () => channel === 'r' ? this.r : (channel === 'g' ? this.g : (channel === 'b' ? this.b : this.a));
            openSoftKeyboard(get, (value: string) => {
                const clean = String(value || '').replace(/[^0-9]/g, '').slice(0, 3);
                let n = clean === '' ? 0 : parseInt(clean, 10);
                if (!Number.isFinite(n)) n = 0;
                n = clamp(n, 0, 255);
                if (channel === 'r') this.r = String(n);
                else if (channel === 'g') this.g = String(n);
                else if (channel === 'b') this.b = String(n);
                else this.a = String(n);
                this.applyRgbInput();
                this.$forceUpdate();
            }, undefined, { numeric: true });
        },

        applyRgbInput() {
            const r = parseInt(this.r, 10);
            const g = parseInt(this.g, 10);
            const b = parseInt(this.b, 10);
            const a = parseInt(this.a, 10);
            if (!Number.isFinite(r) || !Number.isFinite(g) || !Number.isFinite(b) || !Number.isFinite(a)) return;
            const rr = clamp(Math.round(r), 0, 255);
            const gg = clamp(Math.round(g), 0, 255);
            const bb = clamp(Math.round(b), 0, 255);
            const aa = clamp(Math.round(a), 0, 255);
            this.r = String(rr);
            this.g = String(gg);
            this.b = String(bb);
            this.a = String(aa);
            const hsl = rgbToHsl(rr, gg, bb);
            this.hue = hsl.h;
            this.pickerX = hsl.h / 360;
            this.pickerY = clamp((100 - hsl.l * 100) / 100, 0, 1);
            this.emitColor();
        },

        onAlphaChange(value: number) {
            const next = clamp(Math.round(Number(value) || 0), 0, 255);
            if (next === (parseInt(this.a, 10) || 0)) return;
            this.a = String(next);
            this.applyRgbInput();
            this.$forceUpdate();
        },
    },
});
