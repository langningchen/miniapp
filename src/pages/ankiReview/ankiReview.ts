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
import { AnkiAnswerResult, AnkiCard } from '../../@types/langningchen';
import { showError } from '../../components/ToastMessage';
import { ankiErrorText, shortDeckName } from '../../utils/ankiUtils';
import { getViewportHeight, getViewportWidth } from '../../utils/viewport';


export type ankiReviewOptions = { deckId?: number; deckName?: string };

type ReviewCounts = { newCount: number; learnCount: number; reviewCount: number };

export default defineComponent({
    data() {
        return {
            $page: {} as FalconPage<ankiReviewOptions>,
            deckId: 0,
            deckName: '',
            card: null as AnkiCard | null,
            lastCard: null as AnkiCard | null,
            lastResult: null as AnkiAnswerResult | null,
            questionText: '',
            answerText: '',
            showAnswer: false,
            complete: false,
            statusText: '',
            counts: { newCount: 0, learnCount: 0, reviewCount: 0 } as ReviewCounts,
            // 已作答卡片的历史与游标：游标前的卡片处于「已作答」状态，游标后的
            // 是已撤销、可重做的卡片。撤销/重做只移动游标，不再破坏历史顺序。
            historyIds: [] as number[],
            historyCursor: 0,
            busy: false,
            loaded: false,
            cardShownAt: 0,
            lastRatingColor: '',
            lastRatingLabel: '',
            lastRatingTimer: 0 as any,
            revealElapsedMs: -1,
            timerText: '0:00',
            timerSeconds: -1,
            timerHandle: 0 as any,
            timerMaxSeconds: 60,
            timerAtMax: false,
            answerCardId: 0,
            labelsTimer: 0 as any,
            gestureActive: false,
            gestureStartX: 0,
            gestureStartY: 0,
            gestureStartAt: 0,
            gestureLastX: 0,
            gestureLastY: 0,
            gestureTapTimer: 0 as any,
            gestureLastTapAt: 0,
            gestureTapZone: '',
            ratingLabels: ['', '', '', ''] as string[],
        };
    },

    computed: {
        // 560x170 时保持原高度 170 / 168；更高屏幕（172）铺满。
        pageHeight(): number {
            return getViewportHeight();
        },
        revealHeight(): number {
            return Math.max(120, this.pageHeight - 2);
        },
        // 560 宽时返回 0，Markdown 表格沿用默认 520；宽屏按正文容器可用宽度分配。
        tableWidth(): number {
            const width = getViewportWidth();
            return width > 560 ? Math.max(200, Math.floor(width - 63)) : 0;
        },
        // 点按分区阈值：560 宽时保持 130/383 原值，更宽按视口宽度等比缩放。
        gestureLeftLimit(): number {
            return Math.round(getViewportWidth() * 130 / 560);
        },
        gestureRightLimit(): number {
            return Math.round(getViewportWidth() * 383 / 560);
        },
        activeType(): string {
            const card = this.card;
            if (!card) return '';
            if (card.cardType === 0) return 'new';
            // 3 = 重学（relearning），在界面上归入“学习中”
            if (card.cardType === 1 || card.cardType === 3) return 'learn';
            if (card.cardType === 2) return 'review';
            return '';
        },
    },

    mounted() {
        this.initPage();
    },

    destroyed() {
        if (this.lastRatingTimer) {
            clearTimeout(this.lastRatingTimer);
            this.lastRatingTimer = 0;
        }
        this.stopTimer();
        if (this.labelsTimer) {
            clearTimeout(this.labelsTimer);
            this.labelsTimer = 0;
        }
        this.cancelGestureTap();
    },

    methods: {
        initPage() {
            const options = ((this.$page && this.$page.loadOptions) || {}) as ankiReviewOptions;
            let deckId = typeof options.deckId === 'number' ? options.deckId : Number(options.deckId);
            if (!Number.isFinite(deckId) || deckId === 0) {
                // 没传 deckId 时取第一个牌组，方便 CLI 直接打开背诵页测试。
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
            if (options.deckName) this.deckName = shortDeckName(options.deckName);
            if (!Number.isFinite(deckId) || deckId === 0) {
                this.complete = true;
                this.statusText = '没有可复习的牌组';
                this.loaded = true;
                this.$forceUpdate();
                return;
            }
            this.deckId = deckId;
            try {
                const maxSeconds = Number(Anki.getTimerMaxSeconds());
                this.timerMaxSeconds = Number.isFinite(maxSeconds) && maxSeconds >= 0 ? Math.floor(maxSeconds) : 60;
            } catch (e) {
                this.timerMaxSeconds = 60;
            }
            this.loaded = true;
            this.loadFirstCard();
        },

        loadFirstCard() {
            try {
                const cards = Anki.getDueCards(this.deckId, 1);
                if (cards && cards.length > 0) {
                    this.applyCard(cards[0]);
                    this.refreshCounts();
                } else {
                    this.card = null;
                    this.complete = true;
                    this.showAnswer = false;
                    this.counts = { newCount: 0, learnCount: 0, reviewCount: 0 };
                }
            } catch (e) {
                this.card = null;
                this.complete = true;
                showError(ankiErrorText(e, '加载卡片失败'));
            }
            this.$forceUpdate();
        },

        applyCard(card: AnkiCard) {
            this.card = card;
            this.complete = false;
            this.showAnswer = false;
            this.cardShownAt = Date.now();
            this.revealElapsedMs = -1;
            this.timerSeconds = 0;
            this.timerText = '0:00';
            this.timerAtMax = false;
            this.answerCardId = 0;
            this.answerText = '';
            this.cancelGestureTap();
            this.gestureActive = false;
            if (this.labelsTimer) {
                clearTimeout(this.labelsTimer);
                this.labelsTimer = 0;
            }
            this.ratingLabels = ['', '', '', ''];
            this.startTimer();
            if (card && card.deckName) this.deckName = shortDeckName(card.deckName);
            this.questionText = this.renderHtml(card && card.question ? card.question : '');
        },

        renderHtml(html: string): string {
            try {
                return Anki.renderCardHtml(html || '') || '';
            } catch (e) {
                showError(ankiErrorText(e, '渲染卡片失败'));
                return '';
            }
        },

        formatTimer(seconds: number): string {
            const total = seconds > 0 ? Math.floor(seconds) : 0;
            const minutes = Math.floor(total / 60);
            const rest = total % 60;
            return minutes + ':' + (rest < 10 ? '0' : '') + rest;
        },

        capElapsedMs(elapsedMs: number): number {
            const max = this.timerMaxSeconds;
            if (max > 0 && elapsedMs > max * 1000) return max * 1000;
            return elapsedMs;
        },

        startTimer() {
            this.stopTimer();
            const tick = () => {
                if (!this.card || this.showAnswer) return;
                const raw = this.cardShownAt > 0 ? Math.max(0, Date.now() - this.cardShownAt) : 0;
                const max = this.timerMaxSeconds;
                if (max > 0 && raw >= max * 1000) {
                    this.stopTimer();
                    if (this.timerSeconds !== max || !this.timerAtMax) {
                        this.timerSeconds = max;
                        this.timerAtMax = true;
                        this.timerText = this.formatTimer(max);
                        this.$forceUpdate();
                    }
                    return;
                }
                const elapsed = raw;
                const seconds = Math.floor(elapsed / 1000);
                if (seconds !== this.timerSeconds) {
                    this.timerSeconds = seconds;
                    this.timerText = this.formatTimer(seconds);
                    this.$forceUpdate();
                }
            };
            tick();
            this.timerHandle = setInterval(tick, 250);
        },

        stopTimer() {
            if (this.timerHandle) {
                clearInterval(this.timerHandle);
                this.timerHandle = 0;
            }
        },

        refreshCounts() {
            // 与牌组详情页使用同一来源（getDueCount 的队列计数），避免两边
            // 各自使用牌组树/卡片快照计数导致三个数字不一致。
            try {
                const c = Anki.getDueCount(this.deckId);
                if (c) {
                    this.counts = {
                        newCount: typeof c.new === 'number' ? c.new : 0,
                        learnCount: typeof c.learn === 'number' ? c.learn : 0,
                        reviewCount: typeof c.review === 'number' ? c.review : 0,
                    };
                    return;
                }
            } catch (e) {
                // 计数失败时退回卡片自带计数。
            }
            const card = this.card;
            if (card && typeof card.newCount === 'number' && typeof card.learnCount === 'number' && typeof card.reviewCount === 'number') {
                this.counts = {
                    newCount: card.newCount,
                    learnCount: card.learnCount,
                    reviewCount: card.reviewCount,
                };
                return;
            }
            if (card) {
                this.counts = {
                    newCount: typeof card.newCount === 'number' ? card.newCount : 0,
                    learnCount: typeof card.learnCount === 'number' ? card.learnCount : 0,
                    reviewCount: typeof card.reviewCount === 'number' ? card.reviewCount : 0,
                };
            }
        },

        onReveal() {
            if (!this.card || this.showAnswer || this.busy) return;
            this.cancelGestureTap();
            if (this.revealElapsedMs < 0) {
                const raw = this.cardShownAt > 0 ? Math.max(0, Date.now() - this.cardShownAt) : 0;
                this.revealElapsedMs = this.capElapsedMs(raw);
                this.timerSeconds = Math.floor(this.revealElapsedMs / 1000);
                this.timerAtMax = this.timerMaxSeconds > 0 && raw >= this.timerMaxSeconds * 1000;
                this.timerText = this.formatTimer(this.timerSeconds);
            }
            this.stopTimer();
            const card = this.card;
            if (this.answerCardId !== card.id) {
                this.answerText = this.renderHtml(card.answer ? card.answer : '');
                this.answerCardId = card.id;
            }
            this.showAnswer = true;
            this.$forceUpdate();
            // 答案先显示出来，间隔标签在下一轮事件循环再计算，避免翻面等待原生排期。
            if (this.labelsTimer) clearTimeout(this.labelsTimer);
            const cardId = card.id;
            this.labelsTimer = setTimeout(() => {
                this.labelsTimer = 0;
                if (!this.card || this.card.id !== cardId || !this.showAnswer) return;
                try {
                    const labels = Anki.getNextLabels(cardId) || [];
                    this.ratingLabels = [
                        labels[0] || '',
                        labels[1] || '',
                        labels[2] || '',
                        labels[3] || '',
                    ];
                } catch (e) {
                    this.ratingLabels = ['', '', '', ''];
                }
                this.$forceUpdate();
            }, 0);
        },

        onAnswer(ease: number) {
            if (!this.card || !this.showAnswer || this.busy || this.complete) return;
            this.cancelGestureTap();
            const answeredId = this.card.id;
            const answeredCard = this.card;
            const rawElapsedMs = this.revealElapsedMs >= 0
                ? this.revealElapsedMs
                : (this.cardShownAt > 0 ? Math.max(0, Date.now() - this.cardShownAt) : -1);
            const elapsedMs = rawElapsedMs >= 0 ? this.capElapsedMs(rawElapsedMs) : -1;
            this.busy = true;
            let result: AnkiAnswerResult | null = null;
            try {
                result = Anki.answerCard(answeredId, ease as 1 | 2 | 3 | 4, elapsedMs);
            } catch (e) {
                this.busy = false;
                showError(ankiErrorText(e, '提交答案失败'));
                this.$forceUpdate();
                return;
            }
            this.lastCard = answeredCard;
            this.lastResult = result;
            if (this.historyCursor < this.historyIds.length) {
                this.historyIds = this.historyIds.slice(0, this.historyCursor);
            }
            this.historyIds.push(answeredId);
            this.historyCursor = this.historyIds.length;
            this.showPreviousRating(ease);
            if (result && result.nextReviewText) this.statusText = result.nextReviewText;
            // 立即切到下一张，不留计时器：否则用户在此窗口点「信」会被异步切换打断。
            this.showAnswer = false;
            this.busy = false;
            this.fetchNext(answeredId);
            this.$forceUpdate();
        },

        showPreviousRating(ease: number) {
            const labels: { [key: number]: string } = { 1: '忘', 2: '难', 3: '好', 4: '易' };
            const colors: { [key: number]: string } = { 1: '#d73a49', 2: '#e36209', 3: '#28a745', 4: '#007acc' };
            this.lastRatingLabel = labels[ease] || '';
            this.lastRatingColor = colors[ease] || '#555555';
            if (this.lastRatingTimer) {
                clearTimeout(this.lastRatingTimer);
                this.lastRatingTimer = 0;
            }
            this.lastRatingTimer = setTimeout(() => {
                this.lastRatingTimer = 0;
                this.lastRatingLabel = '';
                this.lastRatingColor = '';
                this.$forceUpdate();
            }, 1600);
            this.$forceUpdate();
        },

        fetchNext(excludeId: number) {
            let card: AnkiCard | null = null;
            try {
                card = Anki.getNextDueCard(this.deckId, excludeId);
            } catch (e) {
                showError(ankiErrorText(e, '获取下一张失败'));
                this.stopTimer();
                this.card = null;
                this.complete = true;
                this.showAnswer = false;
                this.statusText = '';
                this.$forceUpdate();
                return;
            }
            if (!card || typeof card.id !== 'number') {
                this.stopTimer();
                this.card = null;
                this.complete = true;
                this.showAnswer = false;
                this.statusText = '';
                this.counts = { newCount: 0, learnCount: 0, reviewCount: 0 };
                this.$forceUpdate();
                return;
            }
            this.applyCard(card);
            this.refreshCounts();
            this.$forceUpdate();
        },

        gesturePoint(e: any): { x: number; y: number } {
            let t: any = null;
            if (e) {
                if (e.changedTouches && e.changedTouches.length) t = e.changedTouches[0];
                else if (e.touches && e.touches.length) t = e.touches[0];
                else if (e.changedTouches && typeof e.changedTouches === 'object') t = e.changedTouches;
                else t = e;
            }
            const toNum = (v: any): number => {
                const n = Number(v);
                return Number.isFinite(n) ? Math.round(n) : 0;
            };
            let x = 0;
            let y = 0;
            if (t) {
                if (t.pageX != null) x = toNum(t.pageX);
                else if (t.clientX != null) x = toNum(t.clientX);
                else if (t.x != null) x = toNum(t.x);
                else if (t.screenX != null) x = toNum(t.screenX);
                if (t.pageY != null) y = toNum(t.pageY);
                else if (t.clientY != null) y = toNum(t.clientY);
                else if (t.y != null) y = toNum(t.y);
                else if (t.screenY != null) y = toNum(t.screenY);
            }
            return { x, y };
        },

        cancelGestureTap() {
            if (this.gestureTapTimer) {
                clearTimeout(this.gestureTapTimer);
                this.gestureTapTimer = 0;
            }
            this.gestureLastTapAt = 0;
            this.gestureTapZone = '';
        },

        onCardTouchStart(e: any) {
            if (!this.card || this.complete) return;
            const p = this.gesturePoint(e);
            this.gestureActive = true;
            this.gestureStartX = p.x;
            this.gestureStartY = p.y;
            this.gestureLastX = p.x;
            this.gestureLastY = p.y;
            this.gestureStartAt = Date.now();
        },

        onCardTouchMove(e: any) {
            if (!this.gestureActive) return;
            const p = this.gesturePoint(e);
            this.gestureLastX = p.x;
            this.gestureLastY = p.y;
        },

        onCardTouchEnd(e: any) {
            if (!this.gestureActive) return;
            this.gestureActive = false;
            const p = this.gesturePoint(e);
            const dx = p.x - this.gestureStartX;
            const dy = p.y - this.gestureStartY;
            const dt = Date.now() - this.gestureStartAt;
            const absX = Math.abs(dx);
            const absY = Math.abs(dy);
            if (dt <= 2000 && absX >= 30 && absX > absY * 1.2) {
                this.cancelGestureTap();
                if (dx < 0) this.onUndo();
                else this.onRedo();
                this.$forceUpdate();
                return;
            }
            if (dt <= 2000 && dy <= -30 && absY > absX * 1.2) {
                this.cancelGestureTap();
                if (!this.showAnswer) this.onReveal();
                else this.onAnswer(3);
                this.$forceUpdate();
                return;
            }
            if (!this.showAnswer) return;
            if (dt > 700 || absX >= 18 || absY >= 18) return;
            const now = Date.now();
            if (this.gestureTapTimer && now - this.gestureLastTapAt <= 400) {
                this.cancelGestureTap();
                void this.onAnswer(4);
                this.$forceUpdate();
                return;
            }
            this.cancelGestureTap();
            this.gestureLastTapAt = now;
            this.gestureTapZone = p.x < this.gestureLeftLimit ? 'left' : (p.x > this.gestureRightLimit ? 'right' : 'center');
            this.gestureTapTimer = setTimeout(() => {
                this.gestureTapTimer = 0;
                const zone = this.gestureTapZone;
                this.gestureTapZone = '';
                this.gestureLastTapAt = 0;
                if (!this.card || !this.showAnswer || this.busy || this.complete) return;
                if (zone === 'center') this.onAnswer(1);
                else this.onAnswer(2);
                this.$forceUpdate();
            }, 360);
        },

        onCardTouchCancel() {
            this.gestureActive = false;
            this.cancelGestureTap();
        },

        onUndo() {
            if (this.busy) return;
            let ok = false;
            try {
                ok = Anki.undoLastAnswer();
            } catch (e) {
                showError(ankiErrorText(e, '撤销失败'));
                return;
            }
            if (!ok) {
                showError('没有可撤销的操作');
                return;
            }
            if (this.historyCursor <= 0) {
                // 本页没记录过答案（例如上次会话留下的撤销栈）时重新取当前卡。
                this.historyIds = [];
                this.historyCursor = 0;
                this.loadFirstCard();
                return;
            }
            this.historyCursor -= 1;
            const lastId = this.historyIds[this.historyCursor];
            try {
                const card = Anki.getCard(lastId);
                if (!card) {
                    showError('撤销后找不到卡片');
                    return;
                }
                this.applyCard(card);
                this.refreshCounts();
            } catch (e) {
                showError(ankiErrorText(e, '撤销后读取卡片失败'));
            }
            this.$forceUpdate();
        },

        onRedo() {
            if (this.busy) return;
            let ok = false;
            try {
                ok = Anki.redoLastAnswer();
            } catch (e) {
                showError(ankiErrorText(e, '重做失败'));
                return;
            }
            if (!ok) {
                showError('没有可重做的操作');
                return;
            }
            this.showAnswer = false;
            if (this.historyCursor < this.historyIds.length) {
                this.historyCursor += 1;
                const redoneId = this.historyIds[this.historyCursor - 1];
                this.fetchNext(redoneId);
            } else {
                const currentId = this.card ? this.card.id : 0;
                if (currentId > 0) {
                    this.fetchNext(currentId);
                } else {
                    this.loadFirstCard();
                }
            }
            this.$forceUpdate();
        },

        onSuspend() {
            if (!this.card || this.busy) return;
            const id = this.card.id;
            try {
                Anki.suspendCard(id);
            } catch (e) {
                showError(ankiErrorText(e, '暂停失败'));
                return;
            }
            this.fetchNext(id);
        },

        onBury() {
            if (!this.card || this.busy) return;
            const id = this.card.id;
            try {
                Anki.buryCard(id);
            } catch (e) {
                showError(ankiErrorText(e, '埋藏失败'));
                return;
            }
            this.fetchNext(id);
        },

        openCardInfo() {
            const card = this.card || this.lastCard;
            if (!card) {
                showError('当前没有卡片');
                return;
            }
            $falcon.navTo('cardInfo', {
                cardId: card.id,
                deckName: this.deckName,
                result: this.lastResult || null,
            });
        },

        openLastCardInfo() {
            if (!this.lastCard) {
                showError('还没有上一张卡片');
                return;
            }
            $falcon.navTo('cardInfo', {
                cardId: this.lastCard.id,
                deckName: this.lastCard.deckName || this.deckName,
                result: this.lastResult || null,
            });
        },

        goBack() {
            this.$page.finish();
        },
    },
});
