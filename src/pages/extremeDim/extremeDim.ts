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
import { Anki, Brightness } from 'langningchen';
import { getViewportWidth } from '../../utils/viewport';

export type extremeDimOptions = {};

const STORAGE_KEY = 'extremeDim';

function clamp(value: number, min: number, max: number): number {
    if (!Number.isFinite(value)) return min;
    return Math.min(max, Math.max(min, value));
}

export default defineComponent({
    data() {
        return {
            $page: {} as FalconPage<extremeDimOptions>,
            enabled: false,
            value: 1,
            maxRaw: 255,
            currentRaw: 0,
            savedRaw: 0,
            error: '',
        };
    },

    computed: {
        // 560 宽时内容宽 536、滑条长 460；更宽时按视口宽度铺满。
        contentWidth(): number {
            return Math.max(320, getViewportWidth() - 24);
        },
        sliderLength(): number {
            return Math.max(240, getViewportWidth() - 100);
        },
        sliderWrapWidth(): number {
            return this.sliderLength + 36;
        },
        meterText(): string {
            if (!this.currentRaw) return '背光读取中';
            return '背光 ' + this.currentRaw + ' / ' + this.maxRaw;
        },
        descText(): string {
            if (this.enabled) return '已低于系统亮度下限；拖动滑块可继续调低，最低到 1。';
            return '系统最低亮度仍偏亮时，开启极暗模式可把背光调到系统下限以下。';
        },
        hintText(): string {
            if (this.enabled) return '离开本页仍保持极暗；随时回来点「恢复系统亮度」。';
            return '开启后离开本页仍生效，不会自动恢复系统亮度。';
        },
    },

    mounted() {
        this.refresh();
        if (this.$page && typeof this.$page.on === 'function') {
            this.$page.on('show', this.onPageShow);
        }
    },

    destroyed() {
        if (this.$page && typeof this.$page.off === 'function') {
            this.$page.off('show', this.onPageShow);
        }
    },

    methods: {
        readStored(): any {
            try {
                const raw = Anki.storageGet(STORAGE_KEY);
                if (!raw) return {};
                return JSON.parse(raw) || {};
            } catch (e) {
                return {};
            }
        },

        saveStored() {
            try {
                Anki.storageSet(STORAGE_KEY, JSON.stringify({
                    enabled: this.enabled,
                    value: this.value,
                    savedRaw: this.savedRaw,
                }));
            } catch (e) {
                // 存储失败不影响当前亮度控制
            }
        },

        readHardware(): any {
            try {
                return Brightness.getState() || {};
            } catch (e) {
                return { ok: false, error: '读取背光失败' };
            }
        },

        applyValue(target: number, hold: boolean = true): boolean {
            let ret: any = null;
            try {
                ret = (hold ? Brightness.holdBrightness(target) : Brightness.setBrightness(target)) || {};
            } catch (e) {
                ret = { ok: false, error: '写入背光失败' };
            }
            if (!ret.ok) {
                this.error = ret.error || '写入背光失败';
                return false;
            }
            const max = Number(ret.max);
            if (Number.isFinite(max) && max > 0) this.maxRaw = Math.max(1, Math.round(max));
            const actual = Number(ret.value);
            const next = Number.isFinite(actual) && actual > 0 ? actual : target;
            this.currentRaw = clamp(Math.round(next), 1, this.maxRaw);
            this.value = this.currentRaw;
            this.error = ret.error ? String(ret.error) : '';
            return true;
        },

        refresh() {
            const hw = this.readHardware();
            if (!hw.ok) {
                this.error = hw.error || '未找到背光设备';
                return;
            }
            const max = Number(hw.max);
            this.maxRaw = Math.max(1, Number.isFinite(max) && max > 0 ? Math.round(max) : 255);
            const current = clamp(Math.round(Number(hw.current) || 1), 1, this.maxRaw);
            this.currentRaw = current;
            const stored = this.readStored();
            const storedValue = Number(stored.value);
            const storedSaved = Number(stored.savedRaw);
            if (stored.enabled === true && Number.isFinite(storedValue) && storedValue > 0) {
                this.savedRaw = clamp(
                    Number.isFinite(storedSaved) && storedSaved > 0 ? Math.round(storedSaved) : current,
                    1,
                    this.maxRaw
                );
                this.enabled = true;
                this.value = clamp(Math.round(storedValue), 1, this.maxRaw);
                this.applyValue(this.value);
            } else {
                this.enabled = false;
                this.savedRaw = current;
                this.value = current;
                this.error = '';
            }
            this.$forceUpdate();
        },

        enable() {
            if (this.enabled) return;
            const hw = this.readHardware();
            if (!hw.ok) {
                this.error = hw.error || '未找到背光设备';
                return;
            }
            const max = Number(hw.max);
            this.maxRaw = Math.max(1, Number.isFinite(max) && max > 0 ? Math.round(max) : 255);
            const current = clamp(Math.round(Number(hw.current) || 1), 1, this.maxRaw);
            this.currentRaw = current;
            this.savedRaw = current;
            let target = Math.max(1, Math.min(this.maxRaw, Math.round(current / 4)));
            if (current > 1 && target >= current) target = current - 1;
            if (current <= 1) target = 1;
            this.enabled = true;
            this.value = target;
            if (!this.applyValue(target)) {
                this.enabled = false;
                this.value = current;
                this.$forceUpdate();
                return;
            }
            this.saveStored();
            this.$forceUpdate();
        },

        onDimChange(rawValue: number) {
            if (!this.enabled) return;
            const target = clamp(Math.round(Number(rawValue) || 1), 1, this.maxRaw);
            if (target === this.value) return;
            const previous = this.value;
            this.value = target;
            if (!this.applyValue(target)) {
                this.value = previous;
                this.$forceUpdate();
                return;
            }
            this.saveStored();
            this.$forceUpdate();
        },

        restore() {
            if (!this.enabled) return;
            const target = clamp(this.savedRaw || 1, 1, this.maxRaw);
            let ret: any = null;
            try {
                Brightness.releaseBrightness();
                ret = Brightness.setBrightness(target) || {};
            } catch (e) {
                ret = { ok: false, error: '恢复亮度失败' };
            }
            if (!ret.ok) {
                this.error = ret.error || '恢复亮度失败';
                try {
                    Brightness.holdBrightness(this.value);
                } catch (e) {
                    // 恢复失败时尽量保持当前极暗值
                }
                return;
            }
            const actual = Number(ret.value);
            const next = Number.isFinite(actual) && actual > 0 ? actual : target;
            this.currentRaw = clamp(Math.round(next), 1, this.maxRaw);
            this.enabled = false;
            this.value = this.currentRaw;
            this.savedRaw = this.currentRaw;
            this.error = ret.error ? String(ret.error) : '';
            this.saveStored();
            this.$forceUpdate();
        },

        onPageShow() {
            if (this.enabled) {
                // 从其他页面返回时重新写入极暗亮度，避免被系统亮度服务改回。
                const hw = this.readHardware();
                if (hw.ok) {
                    const max = Number(hw.max);
                    if (Number.isFinite(max) && max > 0) this.maxRaw = Math.max(1, Math.round(max));
                }
                const target = clamp(this.value, 1, this.maxRaw);
                this.applyValue(target);
                this.$forceUpdate();
            } else {
                const hw = this.readHardware();
                if (!hw.ok) return;
                const max = Number(hw.max);
                if (Number.isFinite(max) && max > 0) this.maxRaw = Math.max(1, Math.round(max));
                const current = clamp(Math.round(Number(hw.current) || 1), 1, this.maxRaw);
                this.currentRaw = current;
                this.value = current;
                this.savedRaw = current;
                this.$forceUpdate();
            }
        },
    },
});
