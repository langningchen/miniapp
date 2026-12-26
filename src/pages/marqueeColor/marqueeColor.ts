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
import { parseColorString, colorHexString } from '../../utils/colorUtils';
import { getColorPickerLayout } from '../../utils/viewport';

export type marqueeColorOptions = { foreColor?: string; strokeColor?: string; active?: string };
const STORAGE_KEY = 'marqueeSettings';
const PALETTE = ['#ffffff', '#ffc107', '#40c4ff', '#4caf50', '#ff5252', '#ff9800', '#b388ff', '#ff4081'];

function isColorString(input: any): boolean {
    const s = String(input || '').trim();
    return /^#[0-9a-fA-F]{6}([0-9a-fA-F]{2})?$/.test(s) || /^rgba?\([^)]*\)$/.test(s);
}

export default defineComponent({
    data() {
        return {
            $page: {} as FalconPage<marqueeColorOptions>,
            foreColor: '#ffc107',
            strokeColor: '#ffffff',
            active: 'fore' as 'fore' | 'stroke',
        };
    },

    computed: {
        // 前景/描边色块与 ColorPicker 一起整体居中：560 宽时保持 left=8
        slotLeft(): number {
            return 8 + getColorPickerLayout().offset;
        },
        activeColor(): string {
            return this.active === 'stroke' ? this.strokeColor : this.foreColor;
        },
        foreHex(): string {
            return colorHexString(parseColorString(this.foreColor));
        },
        strokeHex(): string {
            return colorHexString(parseColorString(this.strokeColor));
        },
    },

    mounted() {
        let data: any = {};
        try {
            const raw = Anki.storageGet(STORAGE_KEY);
            if (raw) data = JSON.parse(raw) || {};
        } catch (e) {
            data = {};
        }
        const opts: any = this.$page.loadOptions && typeof this.$page.loadOptions === 'object' ? this.$page.loadOptions : {};
        if (isColorString(opts.foreColor)) this.foreColor = String(opts.foreColor).trim();
        else if (isColorString(data.foreColor)) this.foreColor = String(data.foreColor).trim();
        else if (typeof data.colorIndex === 'number' && data.colorIndex >= 0 && data.colorIndex < PALETTE.length) this.foreColor = PALETTE[Math.floor(data.colorIndex)];
        if (isColorString(opts.strokeColor)) this.strokeColor = String(opts.strokeColor).trim();
        else if (isColorString(data.strokeColor)) this.strokeColor = String(data.strokeColor).trim();
        this.active = opts.active === 'stroke' ? 'stroke' : 'fore';
    },

    methods: {
        // 页面隐藏/卸载时再兜底保存并通知一次，确保手势返回后配置已生效。
        onHide() {
            this.saveColors();
        },

        onUnload() {
            this.saveColors();
        },

        selectSlot(slot: 'fore' | 'stroke') {
            if (this.active === slot) return;
            this.active = slot;
            this.$forceUpdate();
        },

        saveColors() {
            let data: any = {};
            try {
                const raw = Anki.storageGet(STORAGE_KEY);
                if (raw) data = JSON.parse(raw) || {};
            } catch (e) {
                data = {};
            }
            data.foreColor = this.foreColor;
            data.strokeColor = this.strokeColor;
            try {
                Anki.storageSet(STORAGE_KEY, JSON.stringify(data));
            } catch (e) {
                // 保存失败不阻塞当前编辑
            }
            $falcon.trigger<any>('marqueeColor', { foreColor: this.foreColor, strokeColor: this.strokeColor });
        },

        onColorChange(color: string) {
            if (!isColorString(color)) return;
            if (this.active === 'stroke') this.strokeColor = String(color).trim();
            else this.foreColor = String(color).trim();
            this.saveColors();
            this.$forceUpdate();
        },
    },
});
