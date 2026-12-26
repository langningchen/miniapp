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
import { AnkiAnswerResult, AnkiCard, AnkiReviewLog } from '../../@types/langningchen';
import { showError } from '../../components/ToastMessage';
import { ankiErrorText } from '../../utils/ankiUtils';


export type cardInfoOptions = {
    cardId?: number;
    deckName?: string;
    result?: AnkiAnswerResult | null;
};

function pad2(value: number): string {
    return value < 10 ? '0' + String(value) : String(value);
}

function formatDate(ms: any): string {
    const n = Number(ms);
    if (!Number.isFinite(n) || n <= 0) return '—';
    const d = new Date(n);
    return d.getFullYear() + '-' + pad2(d.getMonth() + 1) + '-' + pad2(d.getDate());
}

function formatDateTime(ms: any): string {
    const n = Number(ms);
    if (!Number.isFinite(n) || n <= 0) return '—';
    const d = new Date(n);
    return formatDate(n) + ' @ ' + pad2(d.getHours()) + ':' + pad2(d.getMinutes());
}

function formatIntervalDays(value: any): string {
    const n = Number(value);
    if (!Number.isFinite(n) || n <= 0) return '—';
    if (n >= 1) {
        const days = Math.round(n);
        return days + ' 天';
    }
    const hours = Math.round(n * 24);
    if (hours >= 1) return hours + ' 小时';
    const minutes = Math.round(n * 24 * 60);
    return minutes + ' 分钟';
}

function formatDuration(ms: any): string {
    const n = Number(ms);
    if (!Number.isFinite(n) || n <= 0) return '—';
    if (n < 60000) return (n / 1000).toFixed(2) + ' 秒';
    return (n / 60000).toFixed(2) + ' 分钟';
}

function formatHistoryTime(ms: any): string {
    const n = Number(ms);
    if (!Number.isFinite(n) || n <= 0) return '—';
    if (n < 60000) return (n / 1000).toFixed(2) + ' 秒';
    return (n / 60000).toFixed(2) + ' 分钟';
}

function formatHistoryInterval(ivl: any): string {
    const n = Number(ivl);
    if (!Number.isFinite(n)) return '—';
    if (n < 0) {
        const sec = -n;
        if (sec < 60) return sec + ' 秒';
        const mins = sec / 60;
        if (sec % 60 === 0) return Math.round(mins) + ' 分钟';
        return (Math.round(mins * 10) / 10).toFixed(1) + ' 分钟';
    }
    if (n === 0) return '0 天';
    const days = Math.round(n);
    return days + ' 天';
}

function typeLabel(type: any): string {
    const n = Number(type);
    if (n === 0) return '学习';
    if (n === 1) return '复习';
    if (n === 2) return '重学';
    if (n === 3) return '筛选';
    if (n === 4) return '手动';
    return '—';
}

export default defineComponent({
    data() {
        return {
            $page: {} as FalconPage<cardInfoOptions>,
            card: null as AnkiCard | null,
            deckName: '',
            result: null as AnkiAnswerResult | null,
            history: [] as AnkiReviewLog[],
            loaded: false,
        };
    },

    computed: {
        infoRows(): any[] {
            const card = this.card;
            if (!card) return [];
            const rows: any[] = [];
            rows.push({ label: '添加日期', value: formatDate(card.addedTime || card.id) });
            rows.push({ label: '首次复习', value: card.firstReviewTime ? formatDate(card.firstReviewTime) : '—' });
            rows.push({ label: '最近复习', value: card.latestReviewTime ? formatDate(card.latestReviewTime) : '—' });
            rows.push({ label: '到期', value: this.dueText(card) });
            rows.push({ label: '位置', value: typeof card.position === 'number' ? String(card.position) : '—' });
            rows.push({ label: '间隔', value: formatIntervalDays(card.interval) });
            rows.push({ label: '稳定性', value: formatIntervalDays(card.fsrsStability) });
            rows.push({ label: '难度', value: this.difficultyText(card.fsrsDifficulty) });
            rows.push({ label: '可提取性', value: this.retrievabilityText(card) });
            const reviews = typeof card.reviewLogCount === 'number' ? card.reviewLogCount : Number(card.reps || 0);
            rows.push({ label: '复习次数', value: String(Number.isFinite(reviews) ? reviews : 0) });
            rows.push({ label: '遗忘次数', value: String(Number.isFinite(Number(card.lapses)) ? Number(card.lapses) : 0) });
            rows.push({ label: '平均用时', value: formatDuration(card.averageTimeMs) });
            rows.push({ label: '总用时', value: formatDuration(card.totalTimeMs) });
            rows.push({ label: '卡片类型', value: '卡片 ' + String((Number(card.ord) || 0) + 1) });
            rows.push({ label: '笔记类型', value: card.noteType || '—' });
            rows.push({ label: '牌组', value: this.cleanDeckName(card.fullDeckName || card.deckName || this.deckName) });
            rows.push({ label: '预设', value: card.presetName || '—' });
            rows.push({ label: '卡片 ID', value: String(card.id) });
            rows.push({ label: '笔记 ID', value: String(card.noteId || card.id) });
            rows.push({ label: '自定义数据', value: card.customData || '—' });
            return rows;
        },
        historyRows(): any[] {
            const rows: any[] = [];
            for (let i = 0; i < this.history.length; i++) {
                const log = this.history[i];
                rows.push({
                    date: formatDateTime(log.time),
                    type: typeLabel(log.type),
                    rating: String(log.ease),
                    interval: formatHistoryInterval(log.ivl),
                    ease: this.historyEase(log),
                    time: formatHistoryTime(log.timeTaken),
                });
            }
            return rows;
        },
    },

    mounted() {
        this.loadCard();
    },

    methods: {
        loadCard() {
            const options = ((this.$page && this.$page.loadOptions) || {}) as cardInfoOptions;
            this.deckName = options.deckName || '';
            this.result = options.result || null;
            const rawCardId = options.cardId;
            let cardId = typeof rawCardId === 'number' ? rawCardId : Number(rawCardId);
            if (!Number.isFinite(cardId) || cardId === 0) {
                // 没传 cardId 时取第一个牌组的当前到期卡，方便 CLI 直接打开卡片信息页测试。
                try {
                    const decks = Anki.getDecks(false);
                    if (decks && decks.length > 0) {
                        const cards = Anki.getDueCards(decks[0].id, 1);
                        if (cards && cards.length > 0) cardId = cards[0].id;
                    }
                } catch (e) {
                    // 忽略，下面统一报缺少卡片ID。
                }
            }
            if (!Number.isFinite(cardId) || cardId === 0) {
                showError('缺少卡片ID');
                this.loaded = true;
                return;
            }
            let card: AnkiCard | null = null;
            try {
                card = Anki.getCard(cardId);
            } catch (e) {
                showError(ankiErrorText(e, '读取卡片失败'));
                this.loaded = true;
                return;
            }
            if (!card) {
                showError('卡片不存在');
                this.loaded = true;
                return;
            }
            this.card = card;
            if (!this.deckName && card.deckName) this.deckName = card.deckName;
            this.history = [];
            try {
                this.history = Anki.getCardHistory(cardId) || [];
            } catch (e) {
                this.history = [];
            }
            this.loaded = true;
            this.$forceUpdate();
        },

        cleanDeckName(name: string): string {
            if (!name) return '—';
            return String(name).split('\u200b').join('');
        },

        dueText(card: AnkiCard): string {
            const queue = Number(card.queue);
            const due = Number(card.due);
            if (!Number.isFinite(due)) return '—';
            if (queue === 2 || queue === 3) {
                const today = Number(card.daysElapsed);
                if (!Number.isFinite(today)) return '—';
                const d = new Date();
                d.setHours(0, 0, 0, 0);
                d.setDate(d.getDate() + (due - today));
                return formatDate(d.getTime());
            }
            if (queue === 1 || queue === 4) {
                if (due > 1000000000) return formatDate(due * 1000);
                return '—';
            }
            return '—';
        },

        difficultyText(value: any): string {
            const n = Number(value);
            if (!Number.isFinite(n) || n <= 0) return '—';
            return Math.round(((n - 1) / 9) * 100) + '%';
        },

        retrievabilityText(card: AnkiCard): string {
            let r: any = card.retrievability;
            if (typeof r !== 'number' || !Number.isFinite(r)) {
                if (this.result && typeof this.result.retrievability === 'number') r = this.result.retrievability;
            }
            if (typeof r !== 'number' || !Number.isFinite(r)) return '—';
            const pct = r <= 1 ? r * 100 : r;
            return Math.round(pct) + '%';
        },

        historyEase(log: AnkiReviewLog): string {
            const factor = Number(log.factor);
            if (!Number.isFinite(factor) || factor <= 0) return '—';
            if (factor < 1500) return 'D:' + String(Math.round((factor - 100) / 10)) + '%';
            return 'E:' + String(Math.round(factor / 10)) + '%';
        },

        close() {
            this.$page.finish();
        },
    },
});
