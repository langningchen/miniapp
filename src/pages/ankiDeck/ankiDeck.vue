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
        <div class="container deck-page">
            <div class="topbar">
                <text class="title">{{ deckName || '牌组' }}</text>
            </div>
            <div v-if="deck" class="content">
                <div class="main-panel">
                    <div class="stats-row">
                        <div class="stat-block stat-new">
                            <text class="stat-value stat-value-new">{{ deck.newCount }}</text>
                            <text class="stat-label">新卡</text>
                        </div>
                        <div class="stat-block stat-learn">
                            <text class="stat-value stat-value-learn">{{ deck.learnCount }}</text>
                            <text class="stat-label">学习中</text>
                        </div>
                        <div class="stat-block stat-review">
                            <text class="stat-value stat-value-review">{{ deck.reviewCount }}</text>
                            <text class="stat-label">待复习</text>
                        </div>
                    </div>
                    <text class="study-btn" @click="startStudy">开始学习</text>
                </div>
            </div>
            <div class="side-col">
                <text v-if="deck && !deck.filtered" class="side-btn" @click="openPreset">预</text>
                <text v-if="deck && !deck.filtered && (deck.buriedCount || 0) > 0" class="side-btn" @click="unburyDeck">解</text>
                <text v-if="deck && !deck.filtered" class="side-btn" @click="openCustomStudy">自</text>
                <text v-if="deck && deck.filtered" class="side-btn" @click="rebuildFiltered">重</text>
                <text v-if="deck && deck.filtered" class="side-btn" @click="emptyFiltered">清</text>
            </div>
            <div v-else-if="loaded" class="empty">
                <text class="empty-text">没有找到这个牌组</text>
            </div>
        </div>
        <ToastMessage />
    </div>
</template>

<style lang="less" scoped>
@import url('ankiDeck.less');
</style>

<script>
import ankiDeck from './ankiDeck';
import ToastMessage from '../../components/ToastMessage.vue';
export default {
    ...ankiDeck,
    components: {
        ToastMessage,
    }
};
</script>
