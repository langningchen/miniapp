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
import { AnkiDeck } from '../../@types/langningchen';
import { showError, showSuccess } from '../../components/ToastMessage';
import { ankiErrorText, shortDeckName } from '../../utils/ankiUtils';


export type ankiDeckOptions = { deckId?: number; deckName?: string };

export default defineComponent({
    data() {
        return {
            $page: {} as FalconPage<ankiDeckOptions>,
            deckId: 0,
            deckName: '',
            deck: null as AnkiDeck | null,
            loaded: false,
            shownOnce: false,
        };
    },

    created() {
        this.$page.on('show', this.onShow);
    },

    destroyed() {
        this.$page.off('show', this.onShow);
    },

    mounted() {
        this.initPage();
    },

    methods: {
        onShow() {
            if (!this.shownOnce) {
                this.shownOnce = true;
                return;
            }
            this.refresh();
        },

        initPage() {
            const options = ((this.$page && this.$page.loadOptions) || {}) as ankiDeckOptions;
            let deckId = typeof options.deckId === 'number' ? options.deckId : Number(options.deckId);
            if (options.deckName) this.deckName = options.deckName;
            if (!Number.isFinite(deckId) || deckId === 0) {
                // 没传 deckId 时取第一个牌组，方便 CLI 直接打开牌组页测试。
                try {
                    const decks = Anki.getDecks(false);
                    if (decks && decks.length > 0) {
                        deckId = decks[0].id;
                        this.deckName = shortDeckName(decks[0].name);
                    }
                } catch (e) {
                    showError(ankiErrorText(e, '读取牌组失败'));
                }
            }
            if (!Number.isFinite(deckId) || deckId === 0) {
                showError('缺少牌组');
                this.loaded = true;
                return;
            }
            this.deckId = deckId;
            this.refresh();
        },

        refresh() {
            try {
                const list = Anki.getDecks(false) || [];
                let found: AnkiDeck | null = null;
                for (let i = 0; i < list.length; i++) {
                    if (list[i].id === this.deckId) {
                        found = list[i];
                        break;
                    }
                }
                if (!found) {
                    this.deck = null;
                    this.loaded = true;
                    showError('找不到牌组');
                    this.$forceUpdate();
                    return;
                }
                this.deck = found;
                this.deckName = found.name || this.deckName;
                // 三个数字与背诵页保持一致：统一用背诵队列的实时计数，
                // 不用牌组树里可能过期（如缓存命中）的计数。
                try {
                    const c = Anki.getDueCount(this.deckId);
                    if (c) {
                        if (typeof c.new === 'number') found.newCount = c.new;
                        if (typeof c.learn === 'number') found.learnCount = c.learn;
                        if (typeof c.review === 'number') found.reviewCount = c.review;
                    }
                } catch (e) {
                    // 读取队列计数失败时保留牌组树计数。
                }
            } catch (e) {
                this.deck = null;
                showError(ankiErrorText(e, '读取牌组失败'));
            }
            this.loaded = true;
            this.$forceUpdate();
        },

        startStudy() {
            if (!this.deck) return;
            $falcon.navTo('ankiReview', { deckId: this.deck.id, deckName: this.deck.name });
        },

        openPreset() {
            if (!this.deck || this.deck.filtered) return;
            $falcon.navTo('ankiPreset', { deckId: this.deck.id, deckName: this.deck.name });
        },

        openCustomStudy() {
            if (!this.deck || this.deck.filtered) return;
            $falcon.navTo('ankiCustomStudy', { deckId: this.deck.id, deckName: this.deck.name });
        },

        rebuildFiltered() {
            if (!this.deck || !this.deck.filtered) return;
            try {
                const count = Anki.rebuildFilteredDeck(this.deck.id);
                showSuccess(count > 0 ? '已重构筛选牌组（' + count + ' 张）' : '没有匹配的卡片');
            } catch (e) {
                showError(ankiErrorText(e, '重构筛选牌组失败'));
                return;
            }
            this.refresh();
        },

        emptyFiltered() {
            if (!this.deck || !this.deck.filtered) return;
            try {
                const count = Anki.emptyFilteredDeck(this.deck.id);
                showSuccess(count > 0 ? '已清空筛选牌组（返回 ' + count + ' 张）' : '筛选牌组已经是空的');
            } catch (e) {
                showError(ankiErrorText(e, '清空筛选牌组失败'));
                return;
            }
            this.refresh();
        },

        unburyDeck() {
            if (!this.deck) return;
            try {
                const count = Anki.unburyDeck(this.deck.id);
                showSuccess(count > 0 ? '已解除 ' + count + ' 张埋藏卡片' : '没有需要解除的埋藏卡片');
            } catch (e) {
                showError(ankiErrorText(e, '解除埋藏失败'));
                return;
            }
            this.refresh();
        },
    },
});
