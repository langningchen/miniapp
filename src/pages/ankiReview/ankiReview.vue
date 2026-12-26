<!--
    Copyright (C) 2025 Langning Chen

    This file is part of miniapp.

    miniapp is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    miniapp is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with miniapp.  If not, see <https://www.gnu.org/licenses/>.
-->

<template>
    <div>
        <div class="container study">
            <div class="body" :style="{ height: pageHeight + 'px' }">
                <div class="main-col" :style="{ height: pageHeight + 'px' }">
                    <div class="topbar">
                        <text class="topbar-deck">{{ deckName || '牌组' }}</text>
                        <text :class="'count ' + (activeType === 'new' ? 'count-active ' : '') + (counts.newCount > 0 ? 'c-new' : 'c-idle')">{{ counts.newCount }}</text>
                        <text :class="'count ' + (activeType === 'learn' ? 'count-active ' : '') + (counts.learnCount > 0 ? 'c-learn' : 'c-idle')">{{ counts.learnCount }}</text>
                        <text :class="'count ' + (activeType === 'review' ? 'count-active ' : '') + (counts.reviewCount > 0 ? 'c-review' : 'c-idle')">{{ counts.reviewCount }}</text>
                        <text v-if="card" :class="'timer' + (timerAtMax ? ' timer-max' : '')">{{ timerText }}</text>
                        <text v-if="lastRatingLabel" class="last-rating" :style="{ backgroundColor: lastRatingColor }">{{ lastRatingLabel }}</text>
                        <div class="actions">
                            <text class="action-btn" @click="onUndo">撤</text>
                            <text class="action-btn" @click="onRedo">重</text>
                            <text class="action-btn" @click="openLastCardInfo">上</text>
                            <text class="action-btn" @click="openCardInfo">信</text>
                            <text class="action-btn action-btn-stop" @click="onSuspend">停</text>
                            <text class="action-btn" @click="onBury">埋</text>
                        </div>
                    </div>

                    <scroller class="card-scroller" scroll-direction="vertical" :show-scrollbar="true">
                        <div class="card-area" @touchstart="onCardTouchStart" @touchmove="onCardTouchMove"
                            @touchend="onCardTouchEnd" @touchcancel="onCardTouchCancel">
                        <div v-if="card" class="card">
                            <div v-if="!showAnswer" class="card-md">
                                <markdown-view :source="questionText" :table-width="tableWidth"></markdown-view>
                            </div>
                            <div v-else class="card-md card-md-answer">
                                <markdown-view :source="answerText" :table-width="tableWidth"></markdown-view>
                            </div>
                        </div>
                        <div v-else-if="complete" class="done">
                            <text class="done-text">完成!</text>
                            <text class="done-btn" @click="goBack">返回牌组</text>
                        </div>
                        <div v-else class="done">
                            <text class="done-text">加载中...</text>
                        </div>
                        </div>
                    </scroller>
                </div>

                <div class="answer-col" :style="{ height: pageHeight + 'px' }">
                    <text v-if="card && !showAnswer" class="answer-btn reveal-btn" :style="{ height: revealHeight + 'px', lineHeight: revealHeight + 'px' }" @click="onReveal">答</text>
                    <template v-if="card && showAnswer">
                        <div class="answer-btn rating-btn rating-again" @click="onAnswer(1)">
                            <text class="rating-char">忘</text>
                            <text v-if="ratingLabels[0]" class="rating-interval">{{ ratingLabels[0] }}</text>
                        </div>
                        <div class="answer-btn rating-btn rating-hard" @click="onAnswer(2)">
                            <text class="rating-char">难</text>
                            <text v-if="ratingLabels[1]" class="rating-interval">{{ ratingLabels[1] }}</text>
                        </div>
                        <div class="answer-btn rating-btn rating-good" @click="onAnswer(3)">
                            <text class="rating-char">好</text>
                            <text v-if="ratingLabels[2]" class="rating-interval">{{ ratingLabels[2] }}</text>
                        </div>
                        <div class="answer-btn rating-btn rating-easy" @click="onAnswer(4)">
                            <text class="rating-char">易</text>
                            <text v-if="ratingLabels[3]" class="rating-interval">{{ ratingLabels[3] }}</text>
                        </div>
                    </template>
                </div>

            </div>
        </div>
        <ToastMessage />
    </div>
</template>

<style lang="less" scoped>
@import url('ankiReview.less');
</style>

<script>
import ankiReview from './ankiReview';
import ToastMessage from '../../components/ToastMessage.vue';
import MarkdownView from '../../components/MarkdownView.vue';
export default {
    ...ankiReview,
    components: {
        ToastMessage,
        MarkdownView,
    }
};
</script>
