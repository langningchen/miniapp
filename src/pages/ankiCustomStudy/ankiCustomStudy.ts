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
import { showError, showSuccess } from '../../components/ToastMessage';
import { openSoftKeyboard } from '../../utils/softKeyboardUtils';
import { ankiErrorText } from '../../utils/ankiUtils';
import { getExtraWidth } from '../../utils/viewport';


export type ankiCustomStudyOptions = { deckId?: number; deckName?: string };

export default defineComponent({
    data() {
        return {
            $page: {} as FalconPage<ankiCustomStudyOptions>,
            deckId: 0,
            deckName: '',
            loaded: false,
            busy: false,
            options: [
                { key: 'newLimit', label: '增加今日新卡上限' },
                { key: 'reviewLimit', label: '增加今日复习上限' },
                { key: 'forgot', label: '复习忘记的卡片' },
                { key: 'ahead', label: '提前复习' },
                { key: 'preview', label: '预览新卡' },
                { key: 'cram', label: '按状态或标签学习' },
            ],
            selected: 'newLimit',
            newDelta: 20,
            reviewDelta: 50,
            forgotDays: 1,
            aheadDays: 3,
            previewDays: 7,
            cramLimit: 100,
            cramTag: '',
            cramState: 'all',
            cramStates: [
                { key: 'new', label: '新卡' },
                { key: 'due', label: '到期' },
                { key: 'review', label: '复习卡' },
                { key: 'all', label: '全部' },
            ],
        };
    },

    computed: {
        // 560 宽时按钮 270、宽输入框 260；宽屏按多出来的宽度伸展，保持两列排布铺满。
        optBtnWidth(): number {
            return 270 + Math.floor(getExtraWidth() / 2);
        },
        valueWideWidth(): number {
            return 260 + getExtraWidth();
        },
    },

    mounted() {
        this.initPage();
    },

    methods: {
        initPage() {
            const options = ((this.$page && this.$page.loadOptions) || {}) as ankiCustomStudyOptions;
            let deckId = typeof options.deckId === 'number' ? options.deckId : Number(options.deckId);
            if (!Number.isFinite(deckId) || deckId === 0) {
                try {
                    const decks = Anki.getDecks(false);
                    if (decks && decks.length > 0) {
                        for (let i = 0; i < decks.length; i++) {
                            if (!decks[i].filtered) {
                                deckId = decks[i].id;
                                if (!options.deckName) this.deckName = decks[i].name;
                                break;
                            }
                        }
                    }
                } catch (e) {
                    // 忽略，下面统一报缺少牌组。
                }
            }
            if (!Number.isFinite(deckId) || deckId === 0) {
                showError('缺少牌组');
                this.loaded = true;
                return;
            }
            this.deckId = deckId;
            this.deckName = options.deckName || '';
            this.loaded = true;
            this.$forceUpdate();
        },

        goBack() {
            this.$page.finish();
        },

        selectOption(key: string) {
            this.selected = key;
            this.$forceUpdate();
        },

        editNumber(field: string, min: number, max: number) {
            openSoftKeyboard(
                () => String((this as any)[field]),
                (value: string) => {
                    (this as any)[field] = Number(value.trim());
                    this.$forceUpdate();
                },
                (value: string) => {
                    const n = Number(value.trim());
                    if (!Number.isFinite(n) || Math.floor(n) !== n) return '请输入整数';
                    if (n < min || n > max) return '请输入 ' + String(min) + ' 到 ' + String(max) + ' 之间的整数';
                    return undefined;
                },
                { numeric: true }
            );
        },

        editTag() {
            openSoftKeyboard(
                () => this.cramTag,
                (value: string) => {
                    this.cramTag = value.trim();
                    this.$forceUpdate();
                }
            );
        },

        setCramState(key: string) {
            this.cramState = key;
            this.$forceUpdate();
        },

        submit() {
            if (this.busy || !this.deckId) return;
            this.busy = true;
            try {
                if (this.selected === 'newLimit') {
                    const delta = Number(this.newDelta);
                    if (!Number.isFinite(delta) || delta <= 0) throw new Error('输入无效');
                    Anki.customStudyLimit(this.deckId, delta, 0);
                    showSuccess('今日新卡上限已增加 ' + String(delta) + ' 张');
                } else if (this.selected === 'reviewLimit') {
                    const delta = Number(this.reviewDelta);
                    if (!Number.isFinite(delta) || delta <= 0) throw new Error('输入无效');
                    Anki.customStudyLimit(this.deckId, 0, delta);
                    showSuccess('今日复习上限已增加 ' + String(delta) + ' 张');
                } else {
                    let searchExtra = '';
                    let reschedule = 0;
                    let order = 1;
                    let limit = 99999;
                    if (this.selected === 'forgot') {
                        searchExtra = 'rated:' + String(this.forgotDays) + ':1';
                        reschedule = 0;
                        order = 1;
                    } else if (this.selected === 'ahead') {
                        searchExtra = 'prop:due<=' + String(this.aheadDays);
                        reschedule = 1;
                        order = 6;
                    } else if (this.selected === 'preview') {
                        searchExtra = 'is:new added:' + String(this.previewDays);
                        reschedule = 0;
                        order = 5;
                    } else if (this.selected === 'cram') {
                        if (this.cramState === 'new') {
                            searchExtra = 'is:new';
                            reschedule = 1;
                            order = 5;
                        } else if (this.cramState === 'due') {
                            searchExtra = 'is:due';
                            reschedule = 1;
                            order = 6;
                        } else if (this.cramState === 'review') {
                            searchExtra = '-is:new';
                            reschedule = 1;
                            order = 1;
                        } else {
                            searchExtra = '';
                            reschedule = 0;
                            order = 1;
                        }
                        const tag = this.cramTag.trim();
                        if (tag) {
                            searchExtra = (searchExtra ? searchExtra + ' ' : '') + 'tag:"' + tag + '"';
                        }
                        limit = Number(this.cramLimit);
                        if (!Number.isFinite(limit) || limit <= 0) throw new Error('输入无效');
                    }
                    const result = Anki.customStudyCreate(this.deckId, searchExtra, reschedule, order, limit);
                    const count = result && typeof result.count === 'number' ? result.count : 0;
                    showSuccess('已创建自定义学习牌组（' + String(count) + ' 张）');
                    this.busy = false;
                    if (result && result.deckId) {
                        $falcon.navTo('ankiReview', { deckId: result.deckId, deckName: result.name || '自定义学习' });
                        return;
                    }
                }
                this.busy = false;
                this.$page.finish();
            } catch (e) {
                this.busy = false;
                showError(ankiErrorText(e, '自定义学习失败'));
                this.$forceUpdate();
            }
        },
    },
});
