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
import { AnkiDeckPresetEntry } from '../../@types/langningchen';
import { showError, showSuccess } from '../../components/ToastMessage';
import { openSoftKeyboard } from '../../utils/softKeyboardUtils';
import { ankiErrorText } from '../../utils/ankiUtils';


export type ankiPresetOptions = { deckId?: number; deckName?: string };

export default defineComponent({
    data() {
        return {
            $page: {} as FalconPage<ankiPresetOptions>,
            deckId: 0,
            deckName: '',
            presetName: '',
            currentPresetId: 0,
            presets: [] as AnkiDeckPresetEntry[],
            newPerDay: 20,
            reviewsPerDay: 200,
            learnSteps: '1 10',
            relearnSteps: '10',
            retention: 0.9,
            maximumInterval: 36500,
            graduatingGood: 1,
            graduatingEasy: 4,
            minimumLapseInterval: 1,
            easyMultiplier: 1.3,
            hardMultiplier: 1.2,
            intervalMultiplier: 1.0,
            newLimit: -1,
            reviewLimit: -1,
            newLimitToday: -1,
            reviewLimitToday: -1,
            limitTab: 'preset' as 'preset' | 'deck' | 'today',
            showPresetPicker: false,
            loaded: false,
        };
    },

    mounted() {
        this.initPage();
    },

    methods: {
        initPage() {
            const options = ((this.$page && this.$page.loadOptions) || {}) as ankiPresetOptions;
            let deckId = typeof options.deckId === 'number' ? options.deckId : Number(options.deckId);
            if (!Number.isFinite(deckId) || deckId === 0) {
                try {
                    const decks = Anki.getDecks(false);
                    if (decks && decks.length > 0) {
                        deckId = decks[0].id;
                        this.deckName = decks[0].name;
                    }
                } catch (e) {
                    showError(ankiErrorText(e, '读取牌组失败'));
                }
            }
            if (options.deckName) this.deckName = options.deckName;
            if (!Number.isFinite(deckId) || deckId === 0) {
                showError('缺少牌组');
                this.loaded = true;
                return;
            }
            this.deckId = deckId;
            this.loadPreset();
        },

        loadPreset() {
            try {
                const preset = Anki.getDeckPreset(this.deckId);
                if (preset) {
                    this.currentPresetId = Number(preset.id) || 0;
                    this.presetName = preset.name || '';
                    this.newPerDay = Number(preset.newPerDay) || 0;
                    this.reviewsPerDay = Number(preset.reviewsPerDay) || 0;
                    this.learnSteps = String(preset.learnSteps || '');
                    this.relearnSteps = String(preset.relearnSteps || '');
                    const r = Number(preset.desiredRetention);
                    if (Number.isFinite(r) && r > 0) this.retention = r;
                    this.maximumInterval = Number(preset.maximumInterval) || 36500;
                    this.graduatingGood = Number(preset.graduatingGood) || 1;
                    this.graduatingEasy = Number(preset.graduatingEasy) || 4;
                    this.minimumLapseInterval = Number(preset.minimumLapseInterval) || 1;
                    this.easyMultiplier = Number(preset.easyMultiplier) || 1.3;
                    this.hardMultiplier = Number(preset.hardMultiplier) || 1.2;
                    this.intervalMultiplier = Number(preset.intervalMultiplier) || 1;
                    this.newLimit = typeof preset.newLimit === 'number' ? preset.newLimit : -1;
                    this.reviewLimit = typeof preset.reviewLimit === 'number' ? preset.reviewLimit : -1;
                    this.newLimitToday = typeof preset.newLimitToday === 'number' ? preset.newLimitToday : -1;
                    this.reviewLimitToday = typeof preset.reviewLimitToday === 'number' ? preset.reviewLimitToday : -1;
                }
                const list = Anki.getDeckPresets();
                this.presets = list || [];
            } catch (e) {
                showError(ankiErrorText(e, '读取牌组预设失败'));
            }
            this.loaded = true;
            this.$forceUpdate();
        },

        validateSteps(value: string): string | undefined {
            const trimmed = value.trim();
            if (!trimmed) return '步长不能为空';
            const parts = trimmed.split(/[\s,;]+/).filter((item: string) => item.length > 0);
            if (parts.length === 0) return '步长不能为空';
            for (let i = 0; i < parts.length; i++) {
                if (!/^\d+(?:\.\d+)?[mMdDhH]?$/.test(parts[i])) {
                    return '步长格式示例：1 10 30 或 1m 10m';
                }
            }
            return undefined;
        },

        editLearnSteps() {
            openSoftKeyboard(
                () => this.learnSteps,
                (value: string) => {
                    this.learnSteps = value.trim();
                    this.$forceUpdate();
                },
                (value: string) => this.validateSteps(value)
            );
        },

        editRelearnSteps() {
            openSoftKeyboard(
                () => this.relearnSteps,
                (value: string) => {
                    this.relearnSteps = value.trim();
                    this.$forceUpdate();
                },
                (value: string) => this.validateSteps(value)
            );
        },

        editNonNegative(key: string) {
            const current = Number((this as any)[key]);
            openSoftKeyboard(
                () => String(current),
                (value: string) => {
                    const n = Number(value.trim());
                    if (!Number.isFinite(n) || n < 0 || Math.floor(n) !== n) {
                        showError('请输入非负整数');
                        return;
                    }
                    (this as any)[key] = n;
                    this.$forceUpdate();
                },
                undefined,
                { numeric: true }
            );
        },

        editPositive(key: string) {
            const current = Number((this as any)[key]);
            openSoftKeyboard(
                () => String(current),
                (value: string) => {
                    const n = Number(value.trim());
                    if (!Number.isFinite(n) || n < 1 || Math.floor(n) !== n) {
                        showError('请输入大于 0 的整数');
                        return;
                    }
                    (this as any)[key] = n;
                    this.$forceUpdate();
                },
                undefined,
                { numeric: true }
            );
        },

        editPositiveFloat(key: string) {
            const current = Number((this as any)[key]);
            openSoftKeyboard(
                () => String(current),
                (value: string) => {
                    const n = Number(value.trim());
                    if (!Number.isFinite(n) || n <= 0) {
                        showError('请输入大于 0 的数字');
                        return;
                    }
                    (this as any)[key] = n;
                    this.$forceUpdate();
                },
                undefined,
                { numeric: true }
            );
        },

        displayLimit(key: string): string {
            const value = Number((this as any)[key]);
            return Number.isFinite(value) && value >= 0 ? String(value) : '跟随预设';
        },

        editDeckLimit(key: string) {
            const current = Number((this as any)[key]);
            openSoftKeyboard(
                () => (Number.isFinite(current) && current >= 0 ? String(current) : ''),
                (value: string) => {
                    const trimmed = value.trim();
                    if (!trimmed) {
                        (this as any)[key] = -1;
                        this.$forceUpdate();
                        return;
                    }
                    const n = Number(trimmed);
                    if (!Number.isFinite(n) || n < 0 || Math.floor(n) !== n) {
                        showError('请输入非负整数，留空表示跟随预设');
                        return;
                    }
                    (this as any)[key] = n;
                    this.$forceUpdate();
                },
                undefined,
                { numeric: true }
            );
        },

        selectLimitTab(tab: string) {
            if (tab === 'preset' || tab === 'deck' || tab === 'today') {
                this.limitTab = tab;
            }
            this.$forceUpdate();
        },

        openPresetPicker() {
            this.showPresetPicker = true;
            this.$forceUpdate();
        },

        closePresetPicker() {
            this.showPresetPicker = false;
            this.$forceUpdate();
        },

        savePreset() {
            try {
                const payload = {
                    newPerDay: this.newPerDay,
                    reviewsPerDay: this.reviewsPerDay,
                    learnSteps: this.learnSteps,
                    relearnSteps: this.relearnSteps,
                    desiredRetention: this.retention,
                    maximumInterval: this.maximumInterval,
                    graduatingGood: this.graduatingGood,
                    graduatingEasy: this.graduatingEasy,
                    minimumLapseInterval: this.minimumLapseInterval,
                    easyMultiplier: this.easyMultiplier,
                    hardMultiplier: this.hardMultiplier,
                    intervalMultiplier: this.intervalMultiplier,
                };
                Anki.setDeckPreset(this.deckId, JSON.stringify(payload));
                Anki.setDeckLimits(
                    this.deckId,
                    this.newLimit,
                    this.reviewLimit,
                    this.newLimitToday,
                    this.reviewLimitToday
                );
                showSuccess('预设已保存');
                this.loadPreset();
            } catch (e) {
                showError(ankiErrorText(e, '保存预设失败'));
            }
        },

        switchPreset(preset: AnkiDeckPresetEntry) {
            if (!preset || preset.id === this.currentPresetId) {
                this.closePresetPicker();
                return;
            }
            try {
                Anki.setDeckPresetId(this.deckId, preset.id);
                this.showPresetPicker = false;
                showSuccess('已切换预设');
                this.loadPreset();
            } catch (e) {
                showError(ankiErrorText(e, '切换预设失败'));
            }
        },

        clonePreset() {
            const baseName = (this.presetName || '预设') + ' - ' + (this.deckName || '当前牌组');
            openSoftKeyboard(
                () => baseName,
                (value: string) => {
                    try {
                        Anki.cloneDeckPreset(this.deckId, value.trim());
                        showSuccess('已创建仅当前牌组使用的预设');
                        this.loadPreset();
                    } catch (e) {
                        showError(ankiErrorText(e, '创建预设失败'));
                    }
                }
            );
        },
    },
});
