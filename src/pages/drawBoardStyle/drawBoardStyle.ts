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
import { readStyle, writeStyle } from '../../utils/drawBoardStore';
import { parseColorString, colorHexString } from '../../utils/colorUtils';
import { getColorPickerLayout } from '../../utils/viewport';

export type drawBoardStyleOptions = { color?: string; width?: number };
type Point = { x: number; y: number };

const MAX_WIDTH = 32;

function clamp(v: number, min: number, max: number): number {
    if (v < min) return min;
    if (v > max) return max;
    return v;
}

function isColorString(input: any): boolean {
    const s = String(input || '').trim();
    return /^#[0-9a-fA-F]{6}([0-9a-fA-F]{2})?$/.test(s) || /^rgba?\([^)]*\)$/.test(s);
}

export default defineComponent({
    data() {
        return {
            $page: {} as FalconPage<drawBoardStyleOptions>,
            colorHex: '#ffffff',
            strokeWidth: 4,
        };
    },

    computed: {
        // 与 ColorPicker 一起整体居中：560 宽时保持 left=8
        panelLeft(): number {
            return 8 + getColorPickerLayout().offset;
        },
        previewSize(): number {
            return Math.min(64, Math.max(8, this.strokeWidth * 2));
        },
        previewHex(): string {
            return colorHexString(parseColorString(this.colorHex));
        },
    },

    mounted() {
        const fallback = readStyle();
        const raw: any = this.$page.loadOptions || {};
        const opts = raw && typeof raw === 'object' ? raw : {};
        this.colorHex = isColorString(opts.color) ? String(opts.color).trim() : fallback.color;
        let width = Number(opts.width);
        if (!Number.isFinite(width)) width = fallback.width;
        this.strokeWidth = clamp(Math.round(width), 1, MAX_WIDTH);
        this.emitStyle();
    },

    methods: {
        // 页面隐藏/卸载时再兜底保存并通知一次，确保手势返回后配置已落盘。
        onHide() {
            this.emitStyle();
        },

        onUnload() {
            this.emitStyle();
        },

        emitStyle() {
            const style = { color: this.colorHex, width: this.strokeWidth };
            writeStyle(style);
            $falcon.trigger<any>('drawBoardStyle', style);
        },

        onColorChange(color: string) {
            if (!isColorString(color)) return;
            this.colorHex = String(color).trim();
            this.emitStyle();
            this.$forceUpdate();
        },

        onWidthChange(value: number) {
            const next = clamp(Math.round(Number(value) || 1), 1, MAX_WIDTH);
            if (next === this.strokeWidth) return;
            this.strokeWidth = next;
            this.emitStyle();
            this.$forceUpdate();
        },
    },
});
