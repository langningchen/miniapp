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
import { Anki } from 'langningchen';

export type Tool = 'brush' | 'eraser';
export type Point = { x: number; y: number };
export type Stroke = { color: string; width: number; erase: boolean; points: Point[] };
export type SavedBoard = { id: number; name: string; strokes: Stroke[]; updatedAt: number };
export type DrawStyle = { color: string; width: number };

export const BOARD_WIDTH = 528;
export const BOARD_HEIGHT = 170;
export const BOARD_STORAGE_KEY = 'drawBoards';
export const BOARD_STYLE_KEY = 'drawBoardStyle';
export const BOARD_BG_COLOR = '#111111';
export const DEFAULT_STYLE: DrawStyle = { color: '#ffffff', width: 4 };

export function cloneStrokes(strokes: Stroke[]): Stroke[] {
    const out: Stroke[] = [];
    for (let i = 0; i < (strokes || []).length; i++) {
        const s = strokes[i];
        if (!s || !Array.isArray(s.points)) continue;
        const pts: Point[] = [];
        for (let j = 0; j < s.points.length; j++) {
            pts.push({ x: Number(s.points[j].x) || 0, y: Number(s.points[j].y) || 0 });
        }
        out.push({ color: String(s.color || '#ffffff'), width: Number(s.width) || 1, erase: !!s.erase, points: pts });
    }
    return out;
}

export function readBoards(): { boards: SavedBoard[]; currentId: number | null } {
    try {
        const raw = Anki.storageGet(BOARD_STORAGE_KEY);
        if (!raw) return { boards: [], currentId: null };
        const store = JSON.parse(raw);
        const boards: SavedBoard[] = [];
        if (store && Array.isArray(store.boards)) {
            for (let i = 0; i < store.boards.length; i++) {
                const b = store.boards[i];
                if (!b || typeof b.id !== 'number') continue;
                boards.push({
                    id: b.id,
                    name: String(b.name || ('画板 ' + (i + 1))),
                    strokes: cloneStrokes(b.strokes || []),
                    updatedAt: Number(b.updatedAt) || 0,
                });
            }
        }
        return {
            boards,
            currentId: store && typeof store.currentId === 'number' ? store.currentId : null,
        };
    } catch (e) {
        return { boards: [], currentId: null };
    }
}

export function writeBoards(boards: SavedBoard[], currentId: number | null): void {
    Anki.storageSet(BOARD_STORAGE_KEY, JSON.stringify({ boards, currentId }));
}

export function nextBoardNumber(boards: SavedBoard[]): number {
    let max = 0;
    for (let i = 0; i < boards.length; i++) {
        const m = /^画板 (\d+)$/.exec(boards[i].name || '');
        if (m) {
            const n = Number(m[1]);
            if (Number.isFinite(n) && n > max) max = n;
        }
    }
    return max + 1;
}

export function readStyle(): DrawStyle {
    try {
        const raw = Anki.storageGet(BOARD_STYLE_KEY);
        if (!raw) return { color: DEFAULT_STYLE.color, width: DEFAULT_STYLE.width };
        const s = JSON.parse(raw);
        const rawColor = s && typeof s.color === 'string' ? s.color.trim() : '';
        const color = /^#[0-9a-fA-F]{6}([0-9a-fA-F]{2})?$/.test(rawColor) || /^rgba?\([^)]*\)$/.test(rawColor)
            ? rawColor
            : DEFAULT_STYLE.color;
        let width = Number(s && s.width);
        if (!Number.isFinite(width)) width = DEFAULT_STYLE.width;
        width = Math.max(1, Math.min(32, Math.round(width)));
        return { color, width };
    } catch (e) {
        return { color: DEFAULT_STYLE.color, width: DEFAULT_STYLE.width };
    }
}

export function writeStyle(style: DrawStyle): void {
    try {
        Anki.storageSet(BOARD_STYLE_KEY, JSON.stringify({ color: style.color, width: style.width }));
    } catch (e) {
        // 样式保存失败不影响当前绘制
    }
}

export function drawBoardPreview(ctx: any, strokes: Stroke[], width: number, height: number): void {
    if (!ctx) return;
    const scale = Math.min(width / BOARD_WIDTH, height / BOARD_HEIGHT);
    const offX = (width - BOARD_WIDTH * scale) / 2;
    const offY = (height - BOARD_HEIGHT * scale) / 2;
    try {
        ctx.fillStyle = BOARD_BG_COLOR;
        ctx.fillRect(0, 0, width, height);
        for (let i = 0; i < (strokes || []).length; i++) {
            const stroke = strokes[i];
            const pts = stroke.points || [];
            if (!pts.length) continue;
            const color = stroke.erase ? BOARD_BG_COLOR : stroke.color;
            ctx.strokeStyle = color;
            ctx.fillStyle = color;
            ctx.lineWidth = Math.max(0.5, stroke.width * scale);
            ctx.lineCap = 'round';
            ctx.lineJoin = 'round';
            if (pts.length === 1) {
                ctx.beginPath();
                ctx.arc(offX + pts[0].x * scale, offY + pts[0].y * scale, Math.max(0.6, stroke.width * scale / 2), 0, Math.PI * 2);
                ctx.fill();
                continue;
            }
            ctx.beginPath();
            ctx.moveTo(offX + pts[0].x * scale, offY + pts[0].y * scale);
            for (let j = 1; j < pts.length; j++) {
                ctx.lineTo(offX + pts[j].x * scale, offY + pts[j].y * scale);
            }
            ctx.stroke();
        }
    } catch (e) {
        // 单个预览失败不阻塞整个列表
    }
}
