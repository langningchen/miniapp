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

// 半透明笔迹的「绘制段」切分：纯逻辑，便于主机单测。
//
// 同一笔里沿原路来回涂时，希望每经过一次就叠加一层透明度；但连续路径
// 在分段接缝处圆帽重叠又不能叠出深点。因此把一条笔迹切成若干段：
// 一段内部按整条路径一次描边（接缝不叠加），当新轨迹重新靠近本段
// 较早的位置时另起一段（独立描边，从而叠加颜色）。同一条路径本身
// 一次描边里自交不会叠加，靠这里的重访检测触发分段。

export interface StrokePoint {
    x: number;
    y: number;
}

interface PassEntry extends StrokePoint {
    // 沿当前段从起点累计的路径长度，用来排除刚画过的邻接点。
    s: number;
}

export interface StrokePassState {
    passes: StrokePoint[][];
    entries: PassEntry[];
    grid: Record<string, PassEntry[]>;
    cell: number;
    radius: number;
    excludeDist: number;
    lastS: number;
}

function cellKey(x: number, y: number, cell: number): string {
    return Math.floor(x / cell) + ',' + Math.floor(y / cell);
}

function addEntry(state: StrokePassState, point: StrokePoint, s: number): void {
    const entry: PassEntry = { x: point.x, y: point.y, s };
    state.entries.push(entry);
    const key = cellKey(point.x, point.y, state.cell);
    let bucket = state.grid[key];
    if (!bucket) {
        bucket = [];
        state.grid[key] = bucket;
    }
    bucket.push(entry);
}

// 返回新线段第一次重新靠近本段较早位置时的参数 t（0..1）；没有重访返回 -1。
function segmentRevisitT(state: StrokePassState, from: StrokePoint, to: StrokePoint): number {
    const dx = to.x - from.x;
    const dy = to.y - from.y;
    const segLen = Math.sqrt(dx * dx + dy * dy);
    if (segLen <= 0 || !state.entries.length) return -1;
    const stepLen = Math.max(0.5, state.radius * 0.5);
    const steps = Math.max(1, Math.ceil(segLen / stepLen));
    const r2 = state.radius * state.radius;
    for (let step = 0; step <= steps; step++) {
        const t = step / steps;
        const qx = from.x + dx * t;
        const qy = from.y + dy * t;
        // 排除距离必须按当前采样点的累计路径长度算：若按线段终点算，
        // 长线段在 t=0 就会把起点自己当成“重访”，导致每段都错误分段。
        const sAt = state.lastS + segLen * t;
        const cx = Math.floor(qx / state.cell);
        const cy = Math.floor(qy / state.cell);
        for (let ox = -1; ox <= 1; ox++) {
            for (let oy = -1; oy <= 1; oy++) {
                const bucket = state.grid[(cx + ox) + ',' + (cy + oy)];
                if (!bucket) continue;
                for (let i = 0; i < bucket.length; i++) {
                    const entry = bucket[i];
                    if (sAt - entry.s <= state.excludeDist) continue;
                    const ddx = qx - entry.x;
                    const ddy = qy - entry.y;
                    if (ddx * ddx + ddy * ddy < r2) return t;
                }
            }
        }
    }
    return -1;
}

/** 新建一条笔迹的分段状态；width 是笔宽。 */
export function createStrokePassState(points: StrokePoint[], width: number): StrokePassState {
    const radius = Math.max(1, (Number.isFinite(width) ? width : 1) * 0.6);
    const state: StrokePassState = {
        passes: [[]],
        entries: [],
        grid: {},
        cell: Math.max(1, radius),
        radius,
        excludeDist: radius + 1.5,
        lastS: 0,
    };
    for (let i = 0; i < points.length; i++) {
        if (i === 0) {
            state.passes[0].push({ x: points[0].x, y: points[0].y });
            addEntry(state, points[0], 0);
            continue;
        }
        appendStrokePoint(state, points[i]);
    }
    return state;
}

/** 追加一个点；返回是否因此开启了新的绘制段。 */
export function appendStrokePoint(state: StrokePassState, point: StrokePoint): boolean {
    const current = state.passes[state.passes.length - 1];
    const last = current[current.length - 1];
    const dx = point.x - last.x;
    const dy = point.y - last.y;
    const segLen = Math.sqrt(dx * dx + dy * dy);
    if (segLen <= 0) return false;
    const revisitT = state.entries.length > 0 ? segmentRevisitT(state, last, point) : -1;
    if (revisitT >= 0) {
        // 在线段中间切线，让上一段（butt 帽）与下一段（butt 帽）的切面
        // 共线且完全重合，不会在拐点叠出圆形深点。
        const splitT = Math.max(0.05, Math.min(0.95, revisitT));
        const split = {
            x: last.x + dx * splitT,
            y: last.y + dy * splitT,
        };
        current.push({ x: split.x, y: split.y });
        const tail = { x: point.x, y: point.y };
        state.passes.push([{ x: split.x, y: split.y }, tail]);
        state.entries = [];
        state.grid = {};
        state.lastS = 0;
        addEntry(state, split, 0);
        const tailLen = segLen * (1 - splitT);
        addEntry(state, tail, tailLen);
        state.lastS = tailLen;
        return true;
    }
    current.push({ x: point.x, y: point.y });
    state.lastS += segLen;
    addEntry(state, point, state.lastS);
    return false;
}

/** 一次算出整条笔迹的分段（用于落库/重绘/历史笔迹）。 */
export function splitStrokePasses(points: StrokePoint[], width: number): StrokePoint[][] {
    if (!points || !points.length) return [];
    return createStrokePassState(points, width).passes;
}
