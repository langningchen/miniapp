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
import { Anki } from 'langningchen';
import { showError } from '../../components/ToastMessage';
import { openSoftKeyboard } from '../../utils/softKeyboardUtils';
import { getBaseCanvasLeft, getBaseCanvasTop } from '../../utils/viewport';

export type marqueeOptions = {};

const WIDTH = 528;
const HEIGHT = 170;
const FONT_SIZE = 150;
const STORAGE_KEY = 'marqueeSettings';

function clampNum(v: number, min: number, max: number): number {
    if (!Number.isFinite(v)) return min;
    if (v < min) return min;
    if (v > max) return max;
    return v;
}

function isColorString(input: any): boolean {
    const s = String(input || '').trim();
    return /^#[0-9a-fA-F]{6}([0-9a-fA-F]{2})?$/.test(s) || /^rgba?\([^)]*\)$/.test(s);
}

function estimateWidth(text: string, fontSize: number): number {
    let w = 0;
    for (let i = 0; i < text.length; i++) {
        const code = text.charCodeAt(i);
        if (code > 255) w += fontSize;
        else if (code === 32) w += fontSize * 0.32;
        else w += fontSize * 0.58;
    }
    return w;
}

function hslToHex(h: number, s: number, l: number): string {
    const c = (1 - Math.abs(2 * l - 1)) * s;
    const x = c * (1 - Math.abs(((h / 60) % 2) - 1));
    const m = l - c / 2;
    let r = 0;
    let g = 0;
    let b = 0;
    if (h < 60) { r = c; g = x; }
    else if (h < 120) { r = x; g = c; }
    else if (h < 180) { g = c; b = x; }
    else if (h < 240) { g = x; b = c; }
    else if (h < 300) { r = x; b = c; }
    else { r = c; b = x; }
    const toHex = (v: number): string => {
        const n = Math.round((v + m) * 255);
        const h2 = clampNum(n, 0, 255).toString(16);
        return h2.length < 2 ? '0' + h2 : h2;
    };
    return '#' + toHex(r) + toHex(g) + toHex(b);
}

export default defineComponent({
    data() {
        return {
            $page: {} as FalconPage<marqueeOptions>,
            ctx: null as any,
            timer: 0 as any,
            lastTick: 0,
            scroll: 0,
            paused: false,
            text: '走马灯',
            speed: 120,
            gap: 80,
            strokeWidth: 4,
            foreColor: '#ffc107',
            strokeColor: '#ffffff',
            shownOnce: false,
            colorIndex: 1,
            effectIndex: 0,
            palette: ['#ffffff', '#ffc107', '#40c4ff', '#4caf50', '#ff5252', '#ff9800', '#b388ff', '#ff4081'],
            colorNames: ['白色', '黄色', '青色', '绿色', '红色', '橙色', '紫色', '粉色'],
            effectNames: ['滚动', '闪烁', '彩虹', '跳动'],
        };
    },

    computed: {
        // 跑马灯画布逻辑尺寸固定 528x170；更宽的屏幕只做整体居中。
        canvasLeft(): number {
            return getBaseCanvasLeft();
        },
        canvasTop(): number {
            return getBaseCanvasTop();
        },
    },

    mounted() {
        this.initMarquee();
    },

    created() {
        $falcon.on<any>('marqueeColor', this.onMarqueeColor);
        this.$page.on('show', this.onPageShow);
    },

    destroyed() {
        $falcon.off('marqueeColor', this.onMarqueeColor);
        this.$page.off('show', this.onPageShow);
        if (this.timer) {
            clearInterval(this.timer);
            this.timer = 0;
        }
    },

    methods: {
        initMarquee() {
            try {
                const ref: any = (this as any).$refs && (this as any).$refs.marqueeCanvas;
                if (!ref || typeof (globalThis as any).createCanvasContext !== 'function') {
                    showError('当前环境不支持 Canvas');
                    return;
                }
                this.ctx = (globalThis as any).createCanvasContext(ref, WIDTH, HEIGHT);
                if (!this.ctx) {
                    showError('画布初始化失败');
                    return;
                }
            } catch (e) {
                showError('画布初始化失败');
                return;
            }
            this.loadSettings();
            this.scroll = 0;
            this.lastTick = Date.now();
            this.drawFrame();
            this.timer = setInterval(() => this.tick(), 33);
        },

        loadSettings() {
            try {
                const raw = Anki.storageGet(STORAGE_KEY);
                if (!raw) return;
                const data = JSON.parse(raw);
                if (!data || typeof data !== 'object') return;
                if (typeof data.text === 'string') this.text = data.text.replace(/\s+/g, ' ').trim() || '走马灯';
                if (typeof data.speed === 'number') this.speed = Math.round(clampNum(data.speed, 10, 2000));
                if (typeof data.gap === 'number') this.gap = Math.round(clampNum(data.gap, 0, 2000));
                if (isColorString(data.foreColor)) {
                    this.foreColor = String(data.foreColor).trim();
                } else if (typeof data.colorIndex === 'number' && data.colorIndex >= 0 && data.colorIndex < this.palette.length) {
                    this.foreColor = this.palette[Math.floor(data.colorIndex)];
                }
                if (isColorString(data.strokeColor)) {
                    this.strokeColor = String(data.strokeColor).trim();
                }
                if (typeof data.colorIndex === 'number' && data.colorIndex >= 0 && data.colorIndex < this.palette.length) {
                    this.colorIndex = Math.floor(data.colorIndex);
                }
                const hasStrokeWidth = typeof data.strokeWidth === 'number';
                if (hasStrokeWidth) {
                    this.strokeWidth = Math.round(clampNum(data.strokeWidth, 0, 64));
                }
                if (typeof data.effectIndex === 'number') {
                    let effect = Math.floor(data.effectIndex);
                    if (!hasStrokeWidth) {
                        if (effect === 3) effect = 0;
                        else if (effect === 4) effect = 3;
                    }
                    if (effect >= 0 && effect < this.effectNames.length) this.effectIndex = effect;
                }
            } catch (e) {
            }
        },

        saveSettings() {
            try {
                Anki.storageSet(STORAGE_KEY, JSON.stringify({
                    text: this.text,
                    speed: this.speed,
                    gap: this.gap,
                    strokeWidth: this.strokeWidth,
                    foreColor: this.foreColor,
                    strokeColor: this.strokeColor,
                    colorIndex: this.colorIndex,
                    effectIndex: this.effectIndex,
                }));
            } catch (e) {
            }
        },

        tick() {
            if (this.paused || !this.ctx) return;
            const now = Date.now();
            const dt = Math.max(0, Math.min(0.12, (now - this.lastTick) / 1000));
            this.lastTick = now;
            this.scroll += this.speed * dt;
            if (this.scroll > 100000000) this.scroll = 0;
            this.drawFrame();
        },

        drawFrame() {
            const ctx = this.ctx;
            if (!ctx) return;
            try {
                ctx.fillStyle = '#000000';
                ctx.fillRect(0, 0, WIDTH, HEIGHT);
                const text = this.text || '';
                if (!text) return;
                ctx.font = 'bold ' + FONT_SIZE + 'px OPPOSans';
                ctx.textAlign = 'left';
                ctx.textBaseline = 'middle';
                let textWidth = 0;
                try {
                    const m = ctx.measureText(text);
                    if (m && Number.isFinite(Number(m.width))) textWidth = Number(m.width);
                } catch (e) {
                    textWidth = 0;
                }
                if (!textWidth || textWidth < 1) textWidth = estimateWidth(text, FONT_SIZE);
                const gap = Math.max(0, this.gap);
                const cycle = WIDTH + textWidth + gap;
                const offset = ((this.scroll % cycle) + cycle) % cycle;
                const baseX = WIDTH - offset;
                const t = Date.now() / 1000;
                let color = this.foreColor || '#ffc107';
                let strokeColor = this.strokeColor || '#ffffff';
                let y = HEIGHT / 2;
                let alpha = 1;
                if (this.effectIndex === 1) {
                    alpha = Math.floor(t * 4) % 2 === 0 ? 1 : 0.15;
                } else if (this.effectIndex === 2) {
                    color = hslToHex((t * 120) % 360, 1, 0.6);
                } else if (this.effectIndex === 3) {
                    y = HEIGHT / 2 + Math.sin(t * 6) * 14;
                }
                if (alpha !== 1) ctx.globalAlpha = alpha;
                const strokeWidth = Math.max(0, Number(this.strokeWidth) || 0);
                if (strokeWidth > 0) {
                    ctx.strokeStyle = strokeColor;
                    ctx.lineWidth = strokeWidth;
                    ctx.strokeText(text, baseX, y);
                    ctx.strokeText(text, baseX + cycle, y);
                }
                ctx.fillStyle = color;
                ctx.fillText(text, baseX, y);
                ctx.fillText(text, baseX + cycle, y);
                if (alpha !== 1) ctx.globalAlpha = 1;
            } catch (e) {
            }
        },

        resetScroll() {
            this.scroll = 0;
            this.lastTick = Date.now();
            this.drawFrame();
        },

        editText() {
            openSoftKeyboard(
                () => this.text,
                (value: string) => {
                    const text = value.replace(/\s+/g, ' ').trim();
                    this.text = text || '走马灯';
                    this.resetScroll();
                    this.saveSettings();
                    this.$forceUpdate();
                }
            );
        },

        editSpeed() {
            openSoftKeyboard(
                () => String(this.speed),
                (value: string) => {
                    const n = Number(value.trim());
                    this.speed = Math.round(clampNum(n, 10, 2000));
                    this.resetScroll();
                    this.saveSettings();
                    this.$forceUpdate();
                },
                (value: string) => {
                    const text = value.trim();
                    if (!/^\d+$/.test(text)) return '请输入整数';
                    const n = Number(text);
                    if (!Number.isFinite(n) || n < 10 || n > 2000) return '请输入 10 到 2000';
                    return undefined;
                },
                { numeric: true }
            );
        },

        editGap() {
            openSoftKeyboard(
                () => String(this.gap),
                (value: string) => {
                    const n = Number(value.trim());
                    this.gap = Math.round(clampNum(n, 0, 2000));
                    this.resetScroll();
                    this.saveSettings();
                    this.$forceUpdate();
                },
                (value: string) => {
                    const text = value.trim();
                    if (!/^\d+$/.test(text)) return '请输入整数';
                    const n = Number(text);
                    if (!Number.isFinite(n) || n < 0 || n > 2000) return '请输入 0 到 2000';
                    return undefined;
                },
                { numeric: true }
            );
        },

        editStrokeWidth() {
            openSoftKeyboard(
                () => String(this.strokeWidth),
                (value: string) => {
                    const n = Number(value.trim());
                    this.strokeWidth = Math.round(clampNum(n, 0, 64));
                    this.saveSettings();
                    this.drawFrame();
                    this.$forceUpdate();
                },
                (value: string) => {
                    const text = value.trim();
                    if (!/^\d+$/.test(text)) return '请输入整数';
                    const n = Number(text);
                    if (!Number.isFinite(n) || n < 0 || n > 64) return '请输入 0 到 64';
                    return undefined;
                },
                { numeric: true }
            );
        },

        openColorPage() {
            $falcon.navTo('marqueeColor', { foreColor: this.foreColor, strokeColor: this.strokeColor });
        },

        onMarqueeColor(payload: any) {
            if (payload && isColorString(payload.foreColor)) this.foreColor = String(payload.foreColor).trim();
            if (payload && isColorString(payload.strokeColor)) this.strokeColor = String(payload.strokeColor).trim();
            this.drawFrame();
            this.$forceUpdate();
        },

        onPageShow() {
            if (!this.shownOnce) {
                this.shownOnce = true;
                return;
            }
            this.loadSettings();
            this.drawFrame();
            this.$forceUpdate();
        },

        cycleEffect() {
            this.effectIndex = (this.effectIndex + 1) % this.effectNames.length;
            this.saveSettings();
            this.drawFrame();
            this.$forceUpdate();
        },

        togglePause() {
            this.paused = !this.paused;
            this.lastTick = Date.now();
            if (!this.paused) this.drawFrame();
            this.$forceUpdate();
        },
    },
});
