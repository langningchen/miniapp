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
import { showError, showInfo, showSuccess } from '../../components/ToastMessage';
import { openSoftKeyboard } from '../../utils/softKeyboardUtils';
import { clampCanvasPoint } from '../../utils/viewport';
import { parseColorString } from '../../utils/colorUtils';
import { appendStrokePoint, createStrokePassState, splitStrokePasses } from '../../utils/strokePasses';

export type drawBoardOptions = {};

type Tool = 'brush' | 'eraser' | 'move';
type Point = { x: number; y: number };
type Stroke = { color: string; width: number; erase: boolean; points: Point[] };
type SavedBoard = { id: number; name: string; strokes: Stroke[]; updatedAt: number };

// 运行期没有 vue 模块（构建插件只把 defineComponent 等 shim 成恒等函数），
// 所以不能从 'vue' import markRaw。按 Vue 的约定打不可枚举的 __v_skip，
// 若运行时启用了响应式代理就跳过这些高频绘制对象。
function markRaw<T extends object>(value: T): T {
    try {
        Object.defineProperty(value, '__v_skip', {
            value: true,
            enumerable: false,
            configurable: true,
        });
    } catch (e) {
    }
    return value;
}

// 已完成笔迹的分段结果缓存到对象自身的不可枚举属性上：
// 平移/缩放时每次 redraw 都要画所有笔迹，反复重算重访分段很费时，
// 笔迹落笔结束后 points 不再变化，点数一致即可复用；不可枚举避免被 JSON 持久化。
function cachedStrokePasses(stroke: Stroke): Point[][] {
    const holder = stroke as any;
    const count = stroke.points ? stroke.points.length : 0;
    if (holder.__strokePasses && holder.__strokePassCount === count) {
        return holder.__strokePasses as Point[][];
    }
    const passes = splitStrokePasses(stroke.points || [], stroke.width);
    try {
        Object.defineProperty(holder, '__strokePasses', {
            value: passes,
            writable: true,
            enumerable: false,
            configurable: true,
        });
        Object.defineProperty(holder, '__strokePassCount', {
            value: count,
            writable: true,
            enumerable: false,
            configurable: true,
        });
    } catch (e) {
    }
    return passes;
}

const WIDTH = 528;
const HEIGHT = 170;
const STORAGE_KEY = 'drawBoards';
const BG_COLOR = '#111111';
const MAX_WIDTH = 32;
const TRACK_LEFT = 8;
const TRACK_WIDTH = 200;
const KNOB_WIDTH = 30;
const COLOR_LEFT = 216;
const COLOR_TOP = 36;
const COLOR_SIZE = 128;

function hex2(n: number): string {
    const v = Math.max(0, Math.min(255, Math.round(n)));
    const s = v.toString(16);
    return s.length < 2 ? '0' + s : s;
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
    if (h < 60) {
        r = c; g = x;
    } else if (h < 120) {
        r = x; g = c;
    } else if (h < 180) {
        g = c; b = x;
    } else if (h < 240) {
        g = x; b = c;
    } else if (h < 300) {
        r = x; b = c;
    } else {
        r = c; b = x;
    }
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

function buildHueStrips(): { x: number; c: string }[] {
    const out: { x: number; c: string }[] = [];
    for (let i = 0; i < 128; i++) {
        out.push({ x: COLOR_LEFT + i, c: hslToHex(i / 128 * 360, 100, 50) });
    }
    return out;
}

function buildShadeStrips(): { y: number; c: string; o: number }[] {
    const out: { y: number; c: string; o: number }[] = [];
    for (let i = 0; i < 128; i++) {
        if (i < 64) out.push({ y: COLOR_TOP + i, c: '#ffffff', o: 1 - i / 64 });
        else out.push({ y: COLOR_TOP + i, c: '#000000', o: (i - 64) / 63 });
    }
    return out;
}

function cloneStrokes(strokes: Stroke[]): Stroke[] {
    try {
        return JSON.parse(JSON.stringify(strokes || [])) as Stroke[];
    } catch (e) {
        return [];
    }
}

function clamp(v: number, min: number, max: number): number {
    if (v < min) return min;
    if (v > max) return max;
    return v;
}

export default defineComponent({
    data() {
        return {
            $page: {} as FalconPage<drawBoardOptions>,
            ctx: null as any,
            activeCtx: null as any,
            activeDirty: false,
            hueStrips: buildHueStrips(),
            shadeStrips: buildShadeStrips(),
            hue: 0,
            pickerX: 0,
            pickerY: 0,
            colorHex: '#ffffff',
            rgbR: '255',
            rgbG: '255',
            rgbB: '255',
            colorTouchActive: false,
            strokeWidth: 4,
            styleOpen: false,
            widthDragging: false,
            // 高频触摸/绘制状态用 markRaw 避开 Vue 深度响应式代理：
            // QuickJS 里每次读写 points/分段的代理开销很明显。
            activeTouches: markRaw({} as { [key: string]: Point }),
            tool: 'brush' as Tool,
            strokes: markRaw([] as Stroke[]),
            undoStack: markRaw([] as Stroke[][]),
            redoStack: markRaw([] as Stroke[][]),
            pendingUndo: null as Stroke[] | null,
            drawingStroke: null as Stroke | null,
            // 半透明当前笔迹的分段状态（重访区域另起一段以叠色）。
            activePassState: null as any,
            // 当前笔迹是否画在透明覆盖层上（只有半透明笔用覆盖层；不透明直接画底图）。
            activeOnOverlay: false,
            // 合并高频 touchmove 的画布重绘，避免每个触摸事件都清屏重画整条路径。
            repaintScheduled: false,
            repaintTimer: null as any,
            // 平移/缩放时整幅重绘同样节流，避免每个手势事件都重画全部笔迹。
            fullRedrawScheduled: false,
            fullRedrawTimer: null as any,
            viewScale: 1,
            viewX: 0,
            viewY: 0,
            panning: false,
            panLastX: 0,
            panLastY: 0,
            pinchDist: 0,
            pinchLastMidX: 0,
            pinchLastMidY: 0,
            gestureActive: false,
            boards: markRaw([] as SavedBoard[]),
            currentBoardId: null as number | null,
            panelOpen: false,
            shownOnce: false,
        };
    },

    computed: {
        toolLabel(): string {
            if (this.tool === 'eraser') return '擦';
            return '笔';
        },
        currentColor(): string {
            return this.colorHex;
        },
        currentWidth(): number {
            return this.strokeWidth;
        },
        colorCursorLeft(): number {
            return COLOR_LEFT + Math.round(this.pickerX * COLOR_SIZE - 5);
        },
        colorCursorTop(): number {
            return COLOR_TOP + Math.round(this.pickerY * COLOR_SIZE - 5);
        },
        widthPreviewDiameter(): number {
            return Math.min(64, Math.max(8, this.strokeWidth * 2));
        },
        sliderKnobLeft(): number {
            const ratio = (Math.max(1, Math.min(MAX_WIDTH, this.strokeWidth)) - 1) / (MAX_WIDTH - 1);
            return Math.round(ratio * (TRACK_WIDTH - KNOB_WIDTH));
        },
    },

    created() {
        $falcon.on<any>('drawBoardStyle', this.onStyleEvent);
        $falcon.on<any>('drawBoardList', this.onBoardListEvent);
        this.$page.on('show', this.onPageShow);
    },

    destroyed() {
        $falcon.off('drawBoardStyle', this.onStyleEvent);
        $falcon.off('drawBoardList', this.onBoardListEvent);
        this.$page.off('show', this.onPageShow);
    },

    mounted() {
        this.initCanvas();
    },

    methods: {
        initCanvas() {
            try {
                const ref: any = (this as any).$refs && (this as any).$refs.board;
                if (!ref || typeof (globalThis as any).createCanvasContext !== 'function') {
                    showError('当前环境不支持 Canvas');
                    return;
                }
                this.ctx = (globalThis as any).createCanvasContext(ref, WIDTH, HEIGHT);
                if (!this.ctx) {
                    showError('画布初始化失败');
                    return;
                }
                // 当前笔迹覆盖层：创建失败时自动退回单画布逐段绘制。
                try {
                    const activeRef: any = (this as any).$refs && (this as any).$refs.boardActive;
                    this.activeCtx = activeRef ? (globalThis as any).createCanvasContext(activeRef, WIDTH, HEIGHT) : null;
                } catch (e) {
                    this.activeCtx = null;
                }
                this.activeDirty = false;
                this.loadStore();
                this.loadStyle();
                this.redraw();
            } catch (e) {
                showError('画布初始化失败');
            }
        },

        attachCanvas() {
            try {
                const ref: any = (this as any).$refs && (this as any).$refs.board;
                if (!ref || typeof (globalThis as any).createCanvasContext !== 'function') {
                    this.ctx = null;
                    return;
                }
                this.clearRepaintTimer();
                this.clearFullRedrawTimer();
                this.activeOnOverlay = false;
                this.activePassState = null;
                this.ctx = (globalThis as any).createCanvasContext(ref, WIDTH, HEIGHT);
                try {
                    const activeRef: any = (this as any).$refs && (this as any).$refs.boardActive;
                    this.activeCtx = activeRef ? (globalThis as any).createCanvasContext(activeRef, WIDTH, HEIGHT) : null;
                } catch (e) {
                    this.activeCtx = null;
                }
                this.activeDirty = false;
            } catch (e) {
                this.ctx = null;
            }
        },

        loadStore() {
            let store: any = null;
            try {
                const raw = Anki.storageGet(STORAGE_KEY);
                if (raw) store = JSON.parse(raw);
            } catch (e) {
                store = null;
            }
            this.boards = markRaw(store && Array.isArray(store.boards) ? store.boards : []);
            this.currentBoardId = store && typeof store.currentId === 'number' ? store.currentId : null;
            const board = this.boards.filter((b) => b && b.id === this.currentBoardId)[0];
            this.strokes = markRaw(board ? cloneStrokes(board.strokes) : []);
            this.undoStack = markRaw([]);
            this.redoStack = markRaw([]);
        },

        loadStyle() {
            try {
                const raw = Anki.storageGet('drawBoardStyle');
                if (!raw) return;
                const style = JSON.parse(raw);
                if (style && typeof style.color === 'string' && (/^#[0-9a-fA-F]{6}([0-9a-fA-F]{2})?$/.test(style.color.trim()) || /^rgba?\([^)]*\)$/.test(style.color.trim()))) {
                    this.colorHex = style.color.trim();
                }
                const width = Number(style && style.width);
                if (Number.isFinite(width)) {
                    this.strokeWidth = Math.max(1, Math.min(MAX_WIDTH, Math.round(width)));
                }
            } catch (e) {
                // 样式读取失败时保留默认值
            }
        },

        onStyleEvent(style: any) {
            if (style && typeof style.color === 'string' && (/^#[0-9a-fA-F]{6}([0-9a-fA-F]{2})?$/.test(style.color.trim()) || /^rgba?\([^)]*\)$/.test(style.color.trim()))) {
                this.colorHex = style.color.trim();
            }
            const width = Number(style && style.width);
            if (Number.isFinite(width)) {
                this.strokeWidth = Math.max(1, Math.min(MAX_WIDTH, Math.round(width)));
            }
            this.$forceUpdate();
        },

        onBoardListEvent(payload: any) {
            this.loadStore();
            this.drawingStroke = null;
            this.pendingUndo = null;
            this.viewScale = 1;
            this.viewX = 0;
            this.viewY = 0;
            this.resetGestureState();
            this.reopenCanvas();
            this.$forceUpdate();
        },

        onPageShow() {
            if (!this.shownOnce) {
                this.shownOnce = true;
                return;
            }
            // 手势返回/从颜色页返回时一定从存储重新读取样式，
            // 即使子页面触发的 drawBoardStyle 事件没有送达也能自动应用。
            this.loadStyle();
            this.resetGestureState();
            this.reopenCanvas();
        },

        writeStore() {
            try {
                Anki.storageSet(STORAGE_KEY, JSON.stringify({ boards: this.boards, currentId: this.currentBoardId }));
            } catch (e) {
                showError('保存画板数据失败');
            }
        },

        pointOfTouch(t: any): Point {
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
            // 画布固定在左上角 (0,0)、逻辑尺寸 528x170：
            // 无论 pageX 是组件局部坐标还是页面绝对坐标，0..528 都直接是画布坐标。
            // 宽屏上只把侧边栏保持贴右，不做画布偏移，保证已保存画板数据与设备1通用。
            return clampCanvasPoint(x, y);
        },

        touchPoints(e: any): Point[] {
            const out: Point[] = [];
            if (!e) return out;
            const arr = e.touches && e.touches.length ? e.touches : (e.changedTouches && e.changedTouches.length ? e.changedTouches : null);
            if (arr && arr.length) {
                for (let i = 0; i < arr.length; i++) out.push(this.pointOfTouch(arr[i]));
                return out;
            }
            if (e.pageX != null || e.clientX != null) out.push(this.pointOfTouch(e));
            return out;
        },

        touchId(t: any, fallback: number): string {
            if (t && t.identifier != null) return 'i' + String(t.identifier);
            if (t && t.id != null) return 'i' + String(t.id);
            return 'n' + String(fallback);
        },

        changedPointList(e: any): any[] {
            if (!e) return [];
            if (e.changedTouches && e.changedTouches.length) return e.changedTouches;
            if (e.touches && e.touches.length) return e.touches;
            if (e.pageX != null || e.clientX != null || e.x != null) return [e];
            return [];
        },

        rebuildActiveFromTouches(e: any): boolean {
            if (!e || !e.touches || !e.touches.length) return false;
            const next: { [key: string]: Point } = {};
            for (let i = 0; i < e.touches.length; i++) {
                next[this.touchId(e.touches[i], i)] = this.pointOfTouch(e.touches[i]);
            }
            this.activeTouches = markRaw(next);
            return true;
        },

        updateActiveTouches(e: any, phase: 'start' | 'move' | 'end' | 'cancel') {
            if (phase === 'start' || phase === 'move') {
                if (this.rebuildActiveFromTouches(e)) return;
            } else if (this.rebuildActiveFromTouches(e)) {
                return;
            }
            const changed = this.changedPointList(e);
            const cur: { [key: string]: Point } = {};
            const keys = Object.keys(this.activeTouches);
            for (let i = 0; i < keys.length; i++) cur[keys[i]] = this.activeTouches[keys[i]];
            if (phase === 'end' || phase === 'cancel') {
                if (!changed.length && !(e && e.touches && e.touches.length)) {
                    this.activeTouches = markRaw({});
                    return;
                }
                for (let i = 0; i < changed.length; i++) {
                    delete cur[this.touchId(changed[i], i)];
                }
            } else {
                for (let i = 0; i < changed.length; i++) {
                    cur[this.touchId(changed[i], i)] = this.pointOfTouch(changed[i]);
                }
            }
            this.activeTouches = markRaw(cur);
        },

        activePointList(): Point[] {
            const out: Point[] = [];
            const keys = Object.keys(this.activeTouches);
            for (let i = 0; i < keys.length; i++) out.push(this.activeTouches[keys[i]]);
            return out;
        },

        touchDistance(pts: Point[]): number {
            const dx = pts[0].x - pts[1].x;
            const dy = pts[0].y - pts[1].y;
            return Math.max(1, Math.sqrt(dx * dx + dy * dy));
        },

        abortDrawingStroke() {
            const stroke = this.drawingStroke;
            if (!stroke) return;
            this.clearRepaintTimer();
            this.clearFullRedrawTimer();
            this.drawingStroke = null;
            this.activePassState = null;
            this.activeOnOverlay = false;
            this.pendingUndo = null;
            for (let i = this.strokes.length - 1; i >= 0; i--) {
                if (this.strokes[i] === stroke) {
                    this.strokes.splice(i, 1);
                    break;
                }
            }
            this.redraw();
        },

        beginTwoFingerGesture(pts: Point[]) {
            this.gestureActive = true;
            this.panning = false;
            this.abortDrawingStroke();
            this.pinchDist = this.touchDistance(pts);
            this.pinchLastMidX = (pts[0].x + pts[1].x) / 2;
            this.pinchLastMidY = (pts[0].y + pts[1].y) / 2;
        },

        updateTwoFingerGesture(pts: Point[]) {
            if (!this.gestureActive) this.beginTwoFingerGesture(pts);
            const dist = this.touchDistance(pts);
            const midX = (pts[0].x + pts[1].x) / 2;
            const midY = (pts[0].y + pts[1].y) / 2;
            if (this.pinchDist > 0) {
                const prevScale = this.viewScale;
                const newScale = clamp(prevScale * (dist / this.pinchDist), 0.25, 8);
                const actual = newScale / prevScale;
                const dx = midX - this.pinchLastMidX;
                const dy = midY - this.pinchLastMidY;
                let vx = this.viewX + dx;
                let vy = this.viewY + dy;
                vx = midX - (midX - vx) * actual;
                vy = midY - (midY - vy) * actual;
                this.viewX = vx;
                this.viewY = vy;
                this.viewScale = newScale;
                this.scheduleFullRedraw();
            }
            this.pinchDist = dist;
            this.pinchLastMidX = midX;
            this.pinchLastMidY = midY;
        },

        finishDrawingStroke() {
            const stroke = this.drawingStroke;
            if (!stroke) return;
            this.clearRepaintTimer();
            // 半透明笔只需把覆盖层上的当前段合并到底图（已完成的段在切分时已落到底图）。
            if (this.activeCtx) this.commitActiveStroke(stroke);
            this.drawingStroke = null;
            this.activePassState = null;
            this.activeOnOverlay = false;
            if (this.pendingUndo) {
                this.undoStack.push(this.pendingUndo);
                this.pendingUndo = null;
                if (this.undoStack.length > 60) this.undoStack.shift();
            }
            this.redoStack = markRaw([]);
            this.saveCurrent(true);
            this.$forceUpdate();
        },

        resetGestureState() {
            this.gestureActive = false;
            this.pinchDist = 0;
            this.pinchLastMidX = 0;
            this.pinchLastMidY = 0;
            this.panning = false;
        },

        toScreen(p: Point): Point {
            return { x: p.x * this.viewScale + this.viewX, y: p.y * this.viewScale + this.viewY };
        },

        toWorld(x: number, y: number): Point {
            return { x: (x - this.viewX) / this.viewScale, y: (y - this.viewY) / this.viewScale };
        },

        isTranslucentStroke(stroke: Stroke): boolean {
            if (!stroke || stroke.erase) return false;
            return parseColorString(stroke.color).a < 255;
        },

        // 半圆圆帽：单独填充在 butt 端面外侧，面积不与该段描边重叠，
        // 避免整条路径用 round 帽时相邻段在接缝处叠出深点。
        drawHalfCap(ctx: any, center: Point, neighbor: Point, radius: number) {
            try {
                const angle = Math.atan2(center.y - neighbor.y, center.x - neighbor.x);
                ctx.beginPath();
                ctx.arc(center.x, center.y, radius, angle - Math.PI / 2, angle + Math.PI / 2);
                ctx.closePath();
                ctx.fill();
            } catch (e) {
            }
        },

        // 画一段：段内按单条路径一次描边；多段时段间用 butt 端面共线拼接，
        // 只在整条笔迹的首尾补圆帽，接缝处不会叠出深点。
        drawPass(ctx: any, stroke: Stroke, pts: Point[], roundCaps: boolean, capStart: boolean, capEnd: boolean) {
            if (!ctx || !pts || !pts.length) return;
            const color = stroke.erase ? BG_COLOR : stroke.color;
            ctx.strokeStyle = color;
            ctx.fillStyle = color;
            const lineWidth = Math.max(0.5, stroke.width * this.viewScale);
            const radius = Math.max(0.8, lineWidth / 2);
            ctx.lineWidth = lineWidth;
            ctx.lineCap = roundCaps ? 'round' : 'butt';
            ctx.lineJoin = 'round';
            const scale = this.viewScale;
            const offsetX = this.viewX;
            const offsetY = this.viewY;
            if (pts.length === 1) {
                ctx.beginPath();
                ctx.arc(pts[0].x * scale + offsetX, pts[0].y * scale + offsetY, radius, 0, Math.PI * 2);
                ctx.fill();
                return;
            }
            ctx.beginPath();
            const firstX = pts[0].x * scale + offsetX;
            const firstY = pts[0].y * scale + offsetY;
            ctx.moveTo(firstX, firstY);
            // 缩小/手势中按屏幕距离抽稀密集点，减少 QuickJS→原生 canvas 的调用次数。
            const minScreen = this.gestureActive ? 2.2 : 0.8;
            const min2 = minScreen * minScreen;
            const lastIndex = pts.length - 1;
            let prevX = firstX;
            let prevY = firstY;
            for (let i = 1; i <= lastIndex; i++) {
                const x = pts[i].x * scale + offsetX;
                const y = pts[i].y * scale + offsetY;
                if (i < lastIndex) {
                    const ddx = x - prevX;
                    const ddy = y - prevY;
                    if (ddx * ddx + ddy * ddy < min2) continue;
                }
                ctx.lineTo(x, y);
                prevX = x;
                prevY = y;
            }
            ctx.stroke();
            if (!roundCaps) {
                if (capStart) {
                    const second = this.toScreen(pts[1]);
                    this.drawHalfCap(ctx, { x: firstX, y: firstY }, second, radius);
                }
                if (capEnd) {
                    const last = pts[pts.length - 1];
                    const prev = pts[pts.length - 2];
                    this.drawHalfCap(ctx,
                        { x: last.x * scale + offsetX, y: last.y * scale + offsetY },
                        { x: prev.x * scale + offsetX, y: prev.y * scale + offsetY },
                        radius);
                }
            }
        },

        drawPasses(ctx: any, stroke: Stroke, passes: Point[][]) {
            if (!passes || !passes.length) return;
            if (passes.length === 1) {
                this.drawPass(ctx, stroke, passes[0], true, false, false);
                return;
            }
            for (let i = 0; i < passes.length; i++) {
                this.drawPass(ctx, stroke, passes[i], false, i === 0, i === passes.length - 1);
            }
        },

        drawStroke(ctx: any, stroke: Stroke) {
            if (!ctx) return;
            const pts = stroke.points || [];
            if (!pts.length) return;
            if (!this.isTranslucentStroke(stroke)) {
                this.drawPass(ctx, stroke, pts, true, false, false);
                return;
            }
            // 半透明笔迹按重访切成多段：同一处来回涂会叠加变深，
            // 段内单路径、段间 butt 切面共线，不会出现一串深点。
            const passes = cachedStrokePasses(stroke);
            this.drawPasses(ctx, stroke, passes);
        },

        redraw() {
            if (this.panelOpen || this.styleOpen) return;
            const ctx = this.ctx;
            if (!ctx) return;
            try {
                ctx.fillStyle = BG_COLOR;
                ctx.fillRect(0, 0, WIDTH, HEIGHT);
                for (let i = 0; i < this.strokes.length; i++) {
                    const stroke = this.strokes[i];
                    // 半透明当前笔迹：已完成的段落在底图，当前段在覆盖层上单独重绘。
                    if (this.activeOnOverlay && stroke === this.drawingStroke) {
                        const state = this.activePassState;
                if (state && state.stroke === stroke) {
                            const passes = state.passes;
                            for (let p = 0; p < passes.length - 1; p++) {
                                this.drawPass(ctx, stroke, passes[p], false, p === 0, false);
                            }
                        }
                        continue;
                    }
                    this.drawStroke(ctx, stroke);
                }
                if (this.activeCtx) {
                    this.clearActiveLayer();
                    if (this.drawingStroke && this.activeOnOverlay) this.paintActiveStroke();
                }
            } catch (e) {
                // 单帧绘制失败时保留画布状态。
            }
        },

        drawSegment(stroke: Stroke, from: Point, to: Point) {
            const ctx = this.ctx;
            if (!ctx) return;
            try {
                const color = stroke.erase ? BG_COLOR : stroke.color;
                const a = this.toScreen(from);
                const b = this.toScreen(to);
                ctx.strokeStyle = color;
                ctx.lineWidth = Math.max(0.5, stroke.width * this.viewScale);
                ctx.lineCap = 'round';
                ctx.lineJoin = 'round';
                ctx.beginPath();
                ctx.moveTo(a.x, a.y);
                ctx.lineTo(b.x, b.y);
                ctx.stroke();
            } catch (e) {
            }
        },

        clearActiveLayer() {
            const ctx = this.activeCtx;
            this.activeDirty = false;
            if (!ctx) return;
            try {
                ctx.clearRect(0, 0, WIDTH, HEIGHT);
            } catch (e) {
            }
        },

        clearRepaintTimer() {
            if (this.repaintTimer != null) {
                try {
                    clearTimeout(this.repaintTimer);
                } catch (e) {
                }
                this.repaintTimer = null;
            }
            this.repaintScheduled = false;
        },

        clearFullRedrawTimer() {
            if (this.fullRedrawTimer != null) {
                try {
                    clearTimeout(this.fullRedrawTimer);
                } catch (e) {
                }
                this.fullRedrawTimer = null;
            }
            this.fullRedrawScheduled = false;
        },

        scheduleFullRedraw() {
            if (this.fullRedrawScheduled) return;
            this.fullRedrawScheduled = true;
            const run = () => {
                this.fullRedrawScheduled = false;
                this.fullRedrawTimer = null;
                this.redraw();
            };
            try {
                this.fullRedrawTimer = setTimeout(run, 32);
            } catch (e) {
                this.fullRedrawScheduled = false;
                this.redraw();
            }
        },

        // 高频 touchmove 合并成节流重绘：每次只重画当前段，不重画已落到
        // 底图的历史段；不透明笔迹则完全增量画到底图，不走覆盖层。
        scheduleActiveRepaint() {
            if (this.repaintScheduled) return;
            this.repaintScheduled = true;
            const run = () => {
                this.repaintScheduled = false;
                this.repaintTimer = null;
                if (this.drawingStroke && this.activeOnOverlay && this.activeCtx) {
                    this.paintActiveStroke();
                }
            };
            try {
                this.repaintTimer = setTimeout(run, 24);
            } catch (e) {
                this.repaintScheduled = false;
                this.paintActiveStroke();
            }
        },

        // 覆盖层上只画当前（最后）一段：单段时整条路径圆帽；多段时
        // 段首 butt 接上一段切面，段尾补半圆圆帽。
        paintActiveStroke() {
            const ctx = this.activeCtx;
            const stroke = this.drawingStroke;
            if (!ctx || !stroke) return;
            try {
                ctx.clearRect(0, 0, WIDTH, HEIGHT);
                const state = this.activePassState;
                if (state && state.stroke === stroke && this.isTranslucentStroke(stroke)) {
                    const passes = state.passes;
                    const current = passes[passes.length - 1];
                    if (passes.length === 1) this.drawPass(ctx, stroke, current, true, false, false);
                    else this.drawPass(ctx, stroke, current, false, false, true);
                } else {
                    this.drawStroke(ctx, stroke);
                }
                this.activeDirty = true;
            } catch (e) {
                this.activeDirty = false;
            }
        },

        // 抬手时把覆盖层上的当前段画到底图并清空覆盖层。
        commitActiveStroke(stroke: Stroke) {
            if (!this.activeCtx || !this.ctx) return;
            try {
                const state = this.activePassState;
                if (this.activeOnOverlay && state && state.stroke === stroke && this.isTranslucentStroke(stroke)) {
                    const passes = state.passes;
                    const current = passes[passes.length - 1];
                    if (passes.length === 1) this.drawPass(this.ctx, stroke, current, true, false, false);
                    else this.drawPass(this.ctx, stroke, current, false, false, true);
                }
            } catch (e) {
            }
            this.clearActiveLayer();
        },

        onBoardTouchStart(e: any) {
            if (this.panelOpen || this.styleOpen || !this.ctx) return;
            this.updateActiveTouches(e, 'start');
            const pts = this.activePointList();
            if (!pts.length) return;
            if (pts.length >= 2) {
                this.beginTwoFingerGesture(pts);
                return;
            }
            if (this.gestureActive) return;
            if (this.tool === 'move') {
                this.panning = true;
                this.panLastX = pts[0].x;
                this.panLastY = pts[0].y;
                return;
            }
            if (this.drawingStroke) return;
            // 覆盖层上若还留着上一次没来得及合并的笔迹（例如侧栏/返回切换），先重画底图把它落回底图。
            if (this.activeCtx && this.activeDirty) this.redraw();
            this.clearRepaintTimer();
            this.clearFullRedrawTimer();
            const world = this.toWorld(pts[0].x, pts[0].y);
            const width = this.tool === 'eraser' ? Math.max(10, this.currentWidth * 3) : this.currentWidth;
            const stroke: Stroke = markRaw({
                color: this.currentColor,
                width,
                erase: this.tool === 'eraser',
                points: [world],
            });
            this.pendingUndo = markRaw(this.strokes.slice());
            this.strokes.push(stroke);
            this.drawingStroke = stroke;
            this.redoStack = markRaw([]);
            if (this.activeCtx && this.isTranslucentStroke(stroke)) {
                const passState: any = markRaw(createStrokePassState(stroke.points, stroke.width));
                passState.stroke = stroke;
                this.activePassState = passState;
                this.activeOnOverlay = true;
                this.paintActiveStroke();
            } else {
                this.activePassState = null;
                this.activeOnOverlay = false;
                this.drawPass(this.ctx, stroke, stroke.points, true, false, false);
            }
        },

        onBoardTouchMove(e: any) {
            if (this.panelOpen || this.styleOpen || !this.ctx) return;
            this.updateActiveTouches(e, 'move');
            const pts = this.activePointList();
            if (!pts.length) return;
            if (pts.length >= 2) {
                this.updateTwoFingerGesture(pts);
                return;
            }
            if (this.gestureActive) return;
            if (this.tool === 'move') {
                if (!this.panning) return;
                const dx = pts[0].x - this.panLastX;
                const dy = pts[0].y - this.panLastY;
                this.panLastX = pts[0].x;
                this.panLastY = pts[0].y;
                this.viewX += dx;
                this.viewY += dy;
                this.scheduleFullRedraw();
                return;
            }
            const stroke = this.drawingStroke;
            if (!stroke) return;
            const world = this.toWorld(pts[0].x, pts[0].y);
            const last = stroke.points[stroke.points.length - 1];
            const moveScreenX = Math.abs(world.x - last.x) * this.viewScale;
            const moveScreenY = Math.abs(world.y - last.y) * this.viewScale;
            // 按笔宽适当降低采样密度，减少逐帧重绘的路径点数。
            const minStep = Math.max(1.6, Math.min(4, stroke.width * this.viewScale * 0.35));
            if (moveScreenX < minStep && moveScreenY < minStep) return;
            stroke.points.push(world);
            const passState = this.activePassState;
            if (this.activeOnOverlay && passState && passState.stroke === stroke) {
                const split = appendStrokePoint(passState, world);
                if (split) {
                    // 旧段在此刻完成，直接画到底图；当前段留给覆盖层。
                    const passes = passState.passes;
                    const completedIndex = passes.length - 2;
                    if (completedIndex >= 0) {
                        this.drawPass(this.ctx, stroke, passes[completedIndex], false, completedIndex === 0, false);
                    }
                    this.paintActiveStroke();
                } else {
                    this.scheduleActiveRepaint();
                }
            } else {
                this.drawSegment(stroke, last, world);
            }
        },

        onBoardTouchEnd(e: any) {
            if (this.panelOpen || this.styleOpen) return;
            this.updateActiveTouches(e, 'end');
            const remaining = this.activePointList();
            if (!remaining.length) {
                const wasGesture = this.gestureActive;
                this.resetGestureState();
                this.finishDrawingStroke();
                if (wasGesture) {
                    this.clearFullRedrawTimer();
                    this.redraw();
                }
                return;
            }
            if (remaining.length >= 2) {
                this.gestureActive = true;
                this.pinchDist = this.touchDistance(remaining);
                this.pinchLastMidX = (remaining[0].x + remaining[1].x) / 2;
                this.pinchLastMidY = (remaining[0].y + remaining[1].y) / 2;
                return;
            }
            if (this.gestureActive) {
                this.panning = false;
                return;
            }
            if (this.tool === 'move') {
                this.panning = true;
                this.panLastX = remaining[0].x;
                this.panLastY = remaining[0].y;
                return;
            }
            this.finishDrawingStroke();
        },

        cycleTool() {
            this.drawingStroke = null;
            this.panning = false;
            this.pinchDist = 0;
            this.pinchLastMidX = 0;
            this.pinchLastMidY = 0;
            this.gestureActive = false;
            if (this.tool === 'brush') {
                this.tool = 'eraser';
            } else {
                this.tool = 'brush';
            }
            this.$forceUpdate();
        },

        openStylePage() {
            this.drawingStroke = null;
            this.resetGestureState();
            $falcon.navTo('drawBoardStyle', { color: this.colorHex, width: this.strokeWidth });
        },

        openBoardPage() {
            this.drawingStroke = null;
            this.resetGestureState();
            if (this.strokes.length > 0) this.saveCurrent(true);
            $falcon.navTo('drawBoardList', { currentId: this.currentBoardId });
        },

        openStylePanel() {
            this.drawingStroke = null;
            this.panning = false;
            this.pinchDist = 0;
            this.pinchLastMidX = 0;
            this.pinchLastMidY = 0;
            this.gestureActive = false;
            this.panelOpen = false;
            this.styleOpen = true;
            this.$forceUpdate();
        },

        closeStylePanel() {
            this.styleOpen = false;
            this.widthDragging = false;
            this.reopenCanvas();
            this.$forceUpdate();
        },

        onColorTouchStart(e: any) {
            const arr = e && e.touches && e.touches.length
                ? e.touches
                : (e && e.changedTouches && e.changedTouches.length ? e.changedTouches : null);
            const t = arr && arr.length ? arr[0] : e;
            const p = this.pointOfTouch(t);
            const inX = p.x >= COLOR_LEFT && p.x <= COLOR_LEFT + COLOR_SIZE;
            const inY = p.y >= COLOR_TOP && p.y <= COLOR_TOP + COLOR_SIZE;
            if (!inX || !inY) {
                this.colorTouchActive = false;
                return;
            }
            this.colorTouchActive = true;
            this.onColorTouch(e);
        },

        onColorTouch(e: any) {
            if (!this.colorTouchActive) return;
            const arr = e && e.touches && e.touches.length
                ? e.touches
                : (e && e.changedTouches && e.changedTouches.length ? e.changedTouches : null);
            const t = arr && arr.length ? arr[0] : e;
            const p = this.pointOfTouch(t);
            this.pickerX = clamp((p.x - COLOR_LEFT) / COLOR_SIZE, 0, 1);
            this.pickerY = clamp((p.y - COLOR_TOP) / COLOR_SIZE, 0, 1);
            this.hue = this.pickerX * 360;
            this.syncColorFromPicker();
            this.$forceUpdate();
        },

        onColorTouchEnd() {
            this.colorTouchActive = false;
        },

        syncColorFromPicker() {
            const rgb = hslToRgb(this.hue, 100, 100 - this.pickerY * 100);
            this.rgbR = String(rgb.r);
            this.rgbG = String(rgb.g);
            this.rgbB = String(rgb.b);
            this.colorHex = '#' + hex2(rgb.r) + hex2(rgb.g) + hex2(rgb.b);
        },

        editRgb(channel: string) {
            const get = () => channel === 'r' ? this.rgbR : (channel === 'g' ? this.rgbG : this.rgbB);
            openSoftKeyboard(get, (value: string) => {
                const clean = String(value || '').replace(/[^0-9]/g, '').slice(0, 3);
                let n = clean === '' ? 0 : parseInt(clean, 10);
                if (!Number.isFinite(n)) n = 0;
                n = clamp(n, 0, 255);
                if (channel === 'r') this.rgbR = String(n);
                else if (channel === 'g') this.rgbG = String(n);
                else this.rgbB = String(n);
                this.applyRgbInput();
                this.$forceUpdate();
            }, undefined, { numeric: true });
        },

        applyRgbInput() {
            const r = parseInt(this.rgbR, 10);
            const g = parseInt(this.rgbG, 10);
            const b = parseInt(this.rgbB, 10);
            if (!Number.isFinite(r) || !Number.isFinite(g) || !Number.isFinite(b)) return;
            const rr = clamp(Math.round(r), 0, 255);
            const gg = clamp(Math.round(g), 0, 255);
            const bb = clamp(Math.round(b), 0, 255);
            this.colorHex = '#' + hex2(rr) + hex2(gg) + hex2(bb);
            const hsl = rgbToHsl(rr, gg, bb);
            this.hue = hsl.h;
            this.pickerX = hsl.h / 360;
            this.pickerY = clamp((100 - hsl.l * 100) / 100, 0, 1);
            this.$forceUpdate();
        },

        sliderEventX(e: any): number {
            const arr = e && e.touches && e.touches.length
                ? e.touches
                : (e && e.changedTouches && e.changedTouches.length ? e.changedTouches : null);
            if (arr && arr.length) return this.pointOfTouch(arr[0]).x;
            return this.pointOfTouch(e).x;
        },

        updateWidthFromEvent(e: any) {
            const x = this.sliderEventX(e);
            const ratio = Math.max(0, Math.min(1, (x - TRACK_LEFT) / TRACK_WIDTH));
            const next = 1 + Math.round(ratio * (MAX_WIDTH - 1));
            if (next !== this.strokeWidth) {
                this.strokeWidth = next;
                this.$forceUpdate();
            }
        },

        onWidthTouchStart(e: any) {
            this.widthDragging = true;
            this.updateWidthFromEvent(e);
        },

        onWidthTouchMove(e: any) {
            if (!this.widthDragging) return;
            this.updateWidthFromEvent(e);
        },

        onWidthTouchEnd() {
            this.widthDragging = false;
        },

        undo() {
            if (this.drawingStroke || !this.undoStack.length) {
                if (!this.undoStack.length) showInfo('没有可撤销');
                return;
            }
            const prev = this.undoStack.pop() as Stroke[];
            this.redoStack.push(markRaw(this.strokes.slice()));
            this.strokes = markRaw(prev);
            this.redraw();
            this.$forceUpdate();
        },

        redo() {
            if (this.drawingStroke || !this.redoStack.length) {
                if (!this.redoStack.length) showInfo('没有可重做');
                return;
            }
            const next = this.redoStack.pop() as Stroke[];
            this.undoStack.push(markRaw(this.strokes.slice()));
            this.strokes = markRaw(next);
            this.redraw();
            this.$forceUpdate();
        },

        clearStrokes() {
            if (!this.strokes.length) {
                showInfo('画板已经是空的');
                return;
            }
            this.undoStack.push(markRaw(this.strokes.slice()));
            this.redoStack = markRaw([]);
            this.strokes = markRaw([]);
            this.redraw();
            showInfo('已清空');
            this.$forceUpdate();
        },

        zoomBy(factor: number) {
            const newScale = clamp(this.viewScale * factor, 0.25, 8);
            const actual = newScale / this.viewScale;
            const cx = WIDTH / 2;
            const cy = HEIGHT / 2;
            this.viewX = cx - (cx - this.viewX) * actual;
            this.viewY = cy - (cy - this.viewY) * actual;
            this.viewScale = newScale;
            this.redraw();
            this.$forceUpdate();
        },

        resetView() {
            this.viewScale = 1;
            this.viewX = 0;
            this.viewY = 0;
            this.resetGestureState();
            this.redraw();
            showInfo('视图已重置');
            this.$forceUpdate();
        },

        nextBoardNumber(): number {
            let max = 0;
            for (let i = 0; i < this.boards.length; i++) {
                const m = /^画板 (\d+)$/.exec(this.boards[i].name || '');
                if (m) {
                    const n = Number(m[1]);
                    if (Number.isFinite(n) && n > max) max = n;
                }
            }
            return max + 1;
        },

        saveCurrent(silent: boolean) {
            if (!this.strokes.length && this.currentBoardId === null) {
                if (!silent) showInfo('画板是空的');
                return false;
            }
            const now = Date.now();
            let board: SavedBoard | null = null;
            for (let i = 0; i < this.boards.length; i++) {
                if (this.boards[i].id === this.currentBoardId) { board = this.boards[i]; break; }
            }
            if (board) {
                board.strokes = cloneStrokes(this.strokes);
                board.updatedAt = now;
            } else {
                const id = now;
                const name = '画板 ' + this.nextBoardNumber();
                board = { id, name, strokes: cloneStrokes(this.strokes), updatedAt: now };
                this.boards.push(board);
                this.currentBoardId = id;
            }
            this.writeStore();
            if (!silent) showSuccess('已保存');
            this.$forceUpdate();
            return true;
        },

        newBoard() {
            if (this.strokes.length > 0) this.saveCurrent(true);
            this.currentBoardId = null;
            this.strokes = markRaw([]);
            this.undoStack = markRaw([]);
            this.redoStack = markRaw([]);
            this.drawingStroke = null;
            this.viewScale = 1;
            this.viewX = 0;
            this.viewY = 0;
            this.panelOpen = false;
            this.writeStore();
            this.reopenCanvas();
            showInfo('新画板');
            this.$forceUpdate();
        },

        deleteCurrent() {
            if (this.currentBoardId !== null) {
                const id = this.currentBoardId;
                this.boards = markRaw(this.boards.filter((b) => b.id !== id));
            }
            this.currentBoardId = null;
            this.strokes = markRaw([]);
            this.undoStack = markRaw([]);
            this.redoStack = markRaw([]);
            this.drawingStroke = null;
            this.viewScale = 1;
            this.viewX = 0;
            this.viewY = 0;
            this.panelOpen = false;
            this.writeStore();
            this.reopenCanvas();
            showInfo('已删除');
            this.$forceUpdate();
        },

        switchBoard(id: number) {
            if (id === this.currentBoardId) {
                this.panelOpen = false;
                this.$forceUpdate();
                return;
            }
            if (this.strokes.length > 0) this.saveCurrent(true);
            let board: SavedBoard | null = null;
            for (let i = 0; i < this.boards.length; i++) {
                if (this.boards[i].id === id) { board = this.boards[i]; break; }
            }
            if (!board) return;
            this.currentBoardId = id;
            this.strokes = markRaw(cloneStrokes(board.strokes));
            this.undoStack = markRaw([]);
            this.redoStack = markRaw([]);
            this.drawingStroke = null;
            this.viewScale = 1;
            this.viewX = 0;
            this.viewY = 0;
            this.panelOpen = false;
            this.writeStore();
            this.reopenCanvas();
            showInfo('已打开 ' + board.name);
            this.$forceUpdate();
        },

        deleteBoard(id: number) {
            const target = this.boards.filter((b) => b.id === id)[0];
            this.boards = markRaw(this.boards.filter((b) => b.id !== id));
            if (this.currentBoardId === id) {
                this.currentBoardId = null;
                this.strokes = markRaw([]);
                this.undoStack = markRaw([]);
                this.redoStack = markRaw([]);
                this.drawingStroke = null;
                this.viewScale = 1;
                this.viewX = 0;
                this.viewY = 0;
                this.redraw();
            }
            this.writeStore();
            showInfo('已删除 ' + (target ? target.name : '画板'));
            this.$forceUpdate();
        },

        openPanel() {
            this.drawingStroke = null;
            this.panning = false;
            this.pinchDist = 0;
            this.pinchLastMidX = 0;
            this.pinchLastMidY = 0;
            this.gestureActive = false;
            this.panelOpen = true;
            this.styleOpen = false;
            this.$forceUpdate();
        },

        closePanel() {
            this.panelOpen = false;
            this.reopenCanvas();
            this.$forceUpdate();
        },

        reopenCanvas() {
            setTimeout(() => {
                this.attachCanvas();
                this.redraw();
                this.$forceUpdate();
            }, 30);
        },
    },
});
