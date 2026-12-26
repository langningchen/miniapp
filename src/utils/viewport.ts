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

// 屏幕分辨率适配工具。
// 老设备（Cvitek cv182x）视口 560x170，新设备（Y09 RV1106）视口 640x172。
// 运行时宽度优先取 falcon 注入的 $falcon.env.deviceWidth/deviceHeight；
// 兜底顺序：WXEnvironment -> window.innerWidth/innerHeight -> 560x170。
// 560x170 下所有页面按原始常量布局（像素级兼容）；更宽的屏幕由调用方按宽度计算。

export const BASE_VIEWPORT_WIDTH = 560;
export const BASE_VIEWPORT_HEIGHT = 170;

// 画板 / 跑马灯的逻辑画布尺寸固定为 528x170（已保存画板坐标按此设计）。
// 在更宽的屏幕上只做水平/垂直居中，不改逻辑坐标系。
export const BASE_CANVAS_WIDTH = 528;
export const BASE_CANVAS_HEIGHT = 170;
export const COLOR_SQUARE_TOP = 21;
export const COLOR_SQUARE_SIZE = 128;
// 选色圆点半径：取色容器四周留 5px 余量，否则 cursor 在边缘会被父容器裁剪。
export const COLOR_CURSOR_RADIUS = 5;
export const COLOR_BOX_SIZE = COLOR_SQUARE_SIZE + COLOR_CURSOR_RADIUS * 2;

export type ViewportSize = { width: number; height: number };

function toPositiveNumber(value: any): number {
    const n = Number(value);
    return Number.isFinite(n) && n > 0 ? n : 0;
}

function readPortraitAwareSize(rawWidth: any, rawHeight: any): ViewportSize | null {
    const w = toPositiveNumber(rawWidth);
    const h = toPositiveNumber(rawHeight);
    if (!w || !h) return null;
    // 视口始终按横屏使用：长边作宽度、短边作高度。
    // 同时校验范围，避免把 fb 物理分辨率（如 172x1120）误当视口。
    const width = Math.max(w, h);
    const height = Math.min(w, h);
    if (width < 320 || width > 900 || height < 100 || height > 400) return null;
    return { width: Math.round(width), height: Math.round(height) };
}

export function getViewportSize(): ViewportSize {
    try {
        const g: any = globalThis as any;
        const envs = [
            g.$falcon && g.$falcon.env ? g.$falcon.env : null,
            g.WXEnvironment ? g.WXEnvironment : null,
        ];
        for (let i = 0; i < envs.length; i++) {
            const env = envs[i];
            if (!env) continue;
            const size = readPortraitAwareSize(env.deviceWidth, env.deviceHeight);
            if (size) return size;
        }
        const win: any = g.window;
        if (win) {
            const size = readPortraitAwareSize(win.innerWidth, win.innerHeight);
            if (size) return size;
        }
    } catch (e) {
        // 读取失败时退回老设备基准视口
    }
    return { width: BASE_VIEWPORT_WIDTH, height: BASE_VIEWPORT_HEIGHT };
}

export function getViewportWidth(): number {
    return getViewportSize().width;
}

export function getViewportHeight(): number {
    return getViewportSize().height;
}

export function getExtraWidth(): number {
    return Math.max(0, getViewportWidth() - BASE_VIEWPORT_WIDTH);
}

export function getExtraHeight(): number {
    return Math.max(0, getViewportHeight() - BASE_VIEWPORT_HEIGHT);
}

// 画板 / 跑马灯 528x170 画布在屏幕上的左上角：
// 560x170 时保持 (0, 0)，更宽的屏幕水平居中，更高的屏幕垂直居中。
export function getBaseCanvasLeft(): number {
    const width = getViewportWidth();
    if (width <= BASE_VIEWPORT_WIDTH) return 0;
    return Math.max(0, Math.floor((width - BASE_CANVAS_WIDTH) / 2));
}

export function getBaseCanvasTop(): number {
    const height = getViewportHeight();
    if (height <= BASE_VIEWPORT_HEIGHT) return 0;
    return Math.max(0, Math.floor((height - BASE_CANVAS_HEIGHT) / 2));
}

export type ColorPickerLayout = {
    offset: number;
    left: number;
    // .color-square 触摸容器左上角（比彩色区域四周多 5px，给选色圆点留空间）。
    boxLeft: number;
    boxTop: number;
    labelLeft: number;
    inputLeft: number;
    alphaLeft: number;
};

// 颜色选择器布局（与父页面左侧面板一起整体居中）。
// 560 宽：左侧面板 left=8，取色器方形 left=216，RGB 标签 360，输入框 382（右缘 446）。
// 更宽时：把 [8, 446] 这一整组 438px 内容在屏幕中居中，组内相对位置不变。
export function getColorPickerLayout(): ColorPickerLayout {
    const width = getViewportWidth();
    let offset = 0;
    if (width > BASE_VIEWPORT_WIDTH) {
        offset = Math.max(0, Math.round((width - (446 - 8)) / 2) - 8);
    }
    return {
        offset,
        left: 216 + offset,
        boxLeft: 216 - COLOR_CURSOR_RADIUS + offset,
        boxTop: COLOR_SQUARE_TOP - COLOR_CURSOR_RADIUS,
        labelLeft: 360 + offset,
        inputLeft: 382 + offset,
        alphaLeft: 216 + offset,
    };
}

// 取色容器的触摸坐标解析（色相/明度条所在的 .color-square 监听触摸）：
// 该运行时 pageX/pageY 是相对监听组件的局部坐标（0..COLOR_BOX_SIZE=138，容器四周各 5px 余量），
// 同时兼容页面绝对坐标（boxLeft..boxLeft+138）。两个区间不重叠（boxLeft >= 211）。
// 返回值统一为彩色区域内的坐标 0..128（已减掉 5px 余量并 clamp）；不在容器内返回 null。
export function resolveColorSquarePoint(
    x: number,
    y: number,
    layout: ColorPickerLayout,
): { x: number; y: number } | null {
    const toPicker = (lx: number, ly: number) => ({
        x: Math.max(0, Math.min(COLOR_SQUARE_SIZE, lx - COLOR_CURSOR_RADIUS)),
        y: Math.max(0, Math.min(COLOR_SQUARE_SIZE, ly - COLOR_CURSOR_RADIUS)),
    });
    const absX = x - layout.boxLeft;
    const absY = y - layout.boxTop;
    if (absX >= 0 && absX <= COLOR_BOX_SIZE && absY >= 0 && absY <= COLOR_BOX_SIZE) {
        return toPicker(absX, absY);
    }
    if (x >= 0 && x <= COLOR_BOX_SIZE && y >= 0 && y <= COLOR_BOX_SIZE) {
        return toPicker(x, y);
    }
    return null;
}

// 画板/跑马灯逻辑画布坐标夹取：0..528 x 0..170。
// 画布固定在页面左上角 (0,0)，触摸局部坐标与画布坐标一致，宽屏也不偏移。
export function clampCanvasPoint(x: number, y: number): { x: number; y: number } {
    return {
        x: Math.max(0, Math.min(BASE_CANVAS_WIDTH, x)),
        y: Math.max(0, Math.min(BASE_CANVAS_HEIGHT, y)),
    };
}
