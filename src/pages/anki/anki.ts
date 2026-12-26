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
import { hideLoading, showLoading } from '../../components/Loading';
import { ankiErrorText } from '../../utils/ankiUtils';
import { getExtraWidth } from '../../utils/viewport';


const ZERO_COLOR = '#424242';
const EMPTY_NAME_COLOR = '#BDBDBD';
const BAR_WIDTH = 88;

function countOf(value: any): number {
    const n = Number(value);
    if (!Number.isFinite(n) || n <= 0) return 0;
    return Math.round(n);
}

function formatCount(value: any): string {
    const s = String(countOf(value));
    let out = '';
    for (let i = 0; i < s.length; i++) {
        if (i > 0 && (s.length - i) % 3 === 0) out += ',';
        out += s.charAt(i);
    }
    return out;
}

function nowLaterText(first: any, second: any): string {
    const a = countOf(first);
    const b = countOf(second);
    let out = '';
    if (a > 0) out += formatCount(a);
    if (b > 0) out += '(+' + formatCount(b) + ')';
    return out;
}

function pairText(first: any, second: any): string {
    const a = countOf(first);
    const b = countOf(second);
    if (a === 0 && b === 0) return '';
    return (a > 0 ? formatCount(a) : '') + '/' + (b > 0 ? formatCount(b) : '');
}

function textCell(text: string, color: string, width: number): any {
    const isZero = !text || text === '0';
    return {
        type: 'text',
        text: isZero ? '0' : text,
        color: isZero ? ZERO_COLOR : color,
        width: width,
    };
}

function barCell(segments: any[], width: number): any {
    let total = 0;
    for (let i = 0; i < segments.length; i++) {
        segments[i].value = countOf(segments[i].value);
        total += segments[i].value;
    }
    if (total === 0) return textCell('', ZERO_COLOR, width);
    const parts: any[] = [];
    for (let i = 0; i < segments.length; i++) {
        const seg = segments[i];
        if (seg.value <= 0) continue;
        parts.push({
            width: (seg.value / total) * BAR_WIDTH,
            color: seg.color,
        });
    }
    return { type: 'bar', width: width, segments: parts };
}

function decorateDeck(deck: AnkiDeck): AnkiDeck {
    deck.cells = [
        textCell(nowLaterText(deck.newCount, deck.unseenLater), '#03A9F4', 80),
        textCell(nowLaterText(deck.learningNow, deck.learningLater), '#EF5350', 82),
        textCell(nowLaterText(deck.reviewCount, deck.reviewLater), '#8BC34A', 82),
        textCell(countOf(deck.todayCount) > 0 ? formatCount(deck.todayCount) : '', '#5E35B1', 44),
        textCell(pairText(deck.reviewedToday, deck.repeatedToday), '#00BCD4', 78),
        textCell(countOf(deck.dueTomorrow) > 0 ? formatCount(deck.dueTomorrow) : '', '#2196F3', 56),
        textCell(pairText(deck.mature, deck.young), '#009688', 82),
        textCell(pairText(deck.buriedCount, deck.suspended), '#795548', 66),
        textCell(countOf(deck.repeated) > 0 ? formatCount(deck.repeated) : '', '#CDDC39', 62),
        textCell(pairText(deck.notes, deck.total), '#F5F5F5', 82),
        barCell([
            { value: deck.reviewedToday, color: '#009688' },
            { value: deck.learningNow, color: '#EF5350' },
            { value: deck.learningLater, color: '#B71C1C' },
            { value: deck.reviewCount, color: '#8BC34A' },
            { value: deck.newCount, color: '#03A9F4' },
        ], 100),
        barCell([
            { value: deck.mature, color: '#43A047' },
            { value: deck.young, color: '#66BB6A' },
            { value: deck.learningCard, color: '#c00' },
            { value: deck.unseen, color: '#5E35B1' },
            { value: deck.buriedCount, color: '#8D6E63' },
            { value: deck.suspended, color: '#6D4C41' },
        ], 100),
    ];
    return deck;
}

export type ankiOptions = {};

export default defineComponent({
    data() {
        return {
            $page: {} as FalconPage<ankiOptions>,
            decks: [] as AnkiDeck[],
            allDecks: [] as AnkiDeck[],
            loggedIn: false,
            hasUnsynced: false,
            todaySummary: '',
            loaded: false,
            syncing: false,
            shownOnce: false,
            lastRefreshAt: 0,
            staleRefreshTimer: 0 as any,
            statColumns: [
                { header: '新卡', width: 80 },
                { header: '学习', width: 82 },
                { header: '复习', width: 82 },
                { header: '今日', width: 44 },
                { header: '今日完成', width: 78 },
                { header: '明日', width: 56 },
                { header: '已毕业', width: 82 },
                { header: '不活跃', width: 66 },
                { header: '重复', width: 62 },
                { header: '总计', width: 82 },
                { header: '今日进度', width: 100 },
                { header: '总计进度', width: 100 },
            ],
        };
    },

    computed: {
        // 560 宽时 360，640 时 440（不超出表格内容宽度）。
        todaySummaryWidth(): number {
            return 360 + getExtraWidth();
        },
    },

    created() {
        // 从背诵页 / 设置页返回时刷新（首次显示由 mounted 负责）。
        this.$page.on('show', this.onShow);
    },

    destroyed() {
        this.$page.off('show', this.onShow);
        if (this.staleRefreshTimer) {
            clearTimeout(this.staleRefreshTimer);
            this.staleRefreshTimer = 0;
        }
    },

    mounted() {
        this.refresh();
    },

    methods: {
        onShow() {
            if (!this.shownOnce) {
                this.shownOnce = true;
                return;
            }
            this.refresh();
        },

        refresh(force = false) {
            const now = Date.now();
            if (!force && now - this.lastRefreshAt < 500) return;
            this.lastRefreshAt = now;
            let loggedIn = false;
            try {
                loggedIn = Anki.isLoggedIn();
            } catch (e) {
                loggedIn = false;
            }
            this.loggedIn = loggedIn;

            let unsynced = false;
            if (loggedIn) {
                try {
                    unsynced = Anki.hasUnsyncedReviews();
                } catch (e) {
                    unsynced = false;
                }
            }
            this.hasUnsynced = unsynced;

            if (!loggedIn) {
                // 未登录时没有本地集合，直接显示登录提示，不弹错误。
                this.allDecks = [];
                this.decks = [];
                this.todaySummary = '';
                this.loaded = true;
                this.$forceUpdate();
                return;
            }

            try {
                // 首次进入传 force=false, allowStale=true：脏缓存先秒开，再由 isDecksCacheStale() 触发强制刷新。
                const list = Anki.getDecks(force, !force);
                this.allDecks = list || [];
                this.rebuildDecks();
            } catch (e) {
                this.allDecks = [];
                this.decks = [];
                showError(ankiErrorText(e, '读取牌组失败'));
            }
            try {
                this.todaySummary = Anki.getStudiedToday() || '';
            } catch (e) {
                this.todaySummary = '';
            }
            this.loaded = true;
            this.$forceUpdate();
            // 如果拿到的是旧缓存，先让页面显示出来，再强制刷新一次拿最新计数。
            if (!force && typeof Anki.isDecksCacheStale === 'function' && Anki.isDecksCacheStale()) {
                if (this.staleRefreshTimer) clearTimeout(this.staleRefreshTimer);
                this.staleRefreshTimer = setTimeout(() => {
                    this.staleRefreshTimer = 0;
                    this.refresh(true);
                }, 60);
            }
        },

        rebuildDecks() {
            const all = this.allDecks || [];
            const emptyDescendant: boolean[] = [];
            for (let i = all.length - 1; i >= 0; i--) {
                const depth = Number(all[i].depth) || 0;
                let empty = countOf(all[i].unseen) === 0;
                for (let j = i + 1; j < all.length && (Number(all[j].depth) || 0) > depth; j++) {
                    if (emptyDescendant[j]) {
                        empty = true;
                        break;
                    }
                }
                emptyDescendant[i] = empty;
            }
            const rows: AnkiDeck[] = [];
            let hiddenDepth = -1;
            for (let i = 0; i < all.length; i++) {
                const deck = all[i];
                const next = all[i + 1];
                const depth = Number(deck.depth) || 0;
                deck.hasChildren = !!next && (Number(next.depth) || 0) > depth;
                if (hiddenDepth >= 0) {
                    if (depth > hiddenDepth) continue;
                    hiddenDepth = -1;
                }
                deck.nameColor = emptyDescendant[i] ? EMPTY_NAME_COLOR : '#ffffff';
                rows.push(decorateDeck(deck));
                if (deck.hasChildren && deck.collapsed) hiddenDepth = depth;
            }
            this.decks = rows;
            this.$forceUpdate();
        },

        forceRefresh() {
            this.lastRefreshAt = 0;
            this.refresh();
        },

        onToggleCollapse(deck: AnkiDeck) {
            if (!deck || !deck.hasChildren) return;
            const collapsed = !deck.collapsed;
            try {
                Anki.setDeckCollapsed(deck.id, collapsed ? 1 : 0);
            } catch (e) {
                showError(ankiErrorText(e, '保存折叠状态失败'));
                return;
            }
            deck.collapsed = collapsed;
            const all = this.allDecks || [];
            for (let i = 0; i < all.length; i++) {
                if (all[i].id === deck.id) all[i].collapsed = collapsed;
            }
            this.rebuildDecks();
        },

        onUnburyDeck(deck: AnkiDeck) {
            if (!deck) return;
            try {
                const count = Anki.unburyDeck(deck.id);
                showSuccess(count > 0 ? '已解除 ' + count + ' 张埋藏卡片' : '没有需要解除的埋藏卡片');
            } catch (e) {
                showError(ankiErrorText(e, '解除埋藏失败'));
                return;
            }
            this.forceRefresh();
        },

        onRebuildFiltered(deck: AnkiDeck) {
            if (!deck) return;
            try {
                const count = Anki.rebuildFilteredDeck(deck.id);
                showSuccess(count > 0 ? '已重构筛选牌组（' + count + ' 张）' : '没有匹配的卡片');
            } catch (e) {
                showError(ankiErrorText(e, '重构筛选牌组失败'));
                return;
            }
            this.forceRefresh();
        },

        onEmptyFiltered(deck: AnkiDeck) {
            if (!deck) return;
            try {
                const count = Anki.emptyFilteredDeck(deck.id);
                showSuccess(count > 0 ? '已清空筛选牌组（返回 ' + count + ' 张）' : '筛选牌组已经是空的');
            } catch (e) {
                showError(ankiErrorText(e, '清空筛选牌组失败'));
                return;
            }
            this.forceRefresh();
        },

        onDeckTap(deck: AnkiDeck) {
            $falcon.navTo('ankiDeck', { deckId: deck.id, deckName: deck.name });
        },

        openSettings() {
            $falcon.navTo('ankiSettings', {});
        },

        async onSync() {
            if (this.syncing) return;
            let loggedIn = false;
            try {
                loggedIn = Anki.isLoggedIn();
            } catch (e) {
                loggedIn = false;
            }
            if (!loggedIn) {
                this.openSettings();
                return;
            }
            let unsynced = false;
            try {
                unsynced = Anki.hasUnsyncedReviews();
            } catch (e) {
                unsynced = false;
            }
            this.syncing = true;
            showLoading();
            try {
                // 日常同步始终走增量同步：只有真正需要完整同步时后端才会报错，
                // 以前按“是否有未同步本地复习”在 normal/full 之间切换，
                // 导致没有本地新复习时每次都整库下载（设备上约 8 秒）。
                await Anki.syncNormal();
                showSuccess('同步完成');
            } catch (e) {
                const raw = e && (e as any).message ? String((e as any).message) : String(e || '');
                const match = /FullSyncRequired:(\d+)/.exec(raw);
                if (match) {
                    // 服务器要求完整同步：根据服务端给出的方向选择上传或下载，
                    // 双方都允许时按本地是否有未同步复习决定。
                    try {
                        const code = match[1];
                        if (code === '4' || (code === '2' && unsynced)) await Anki.syncUpload();
                        else await Anki.syncFull();
                        showSuccess('完整同步完成');
                    } catch (e2) {
                        showError(ankiErrorText(e2, '同步失败'));
                    }
                } else {
                    showError(ankiErrorText(e, '同步失败'));
                }
            } finally {
                this.syncing = false;
                hideLoading();
                this.forceRefresh();
            }
        },

        goHome() {
            this.$page.finish();
        },
    },
});
