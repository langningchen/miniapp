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
        <div class="container">
            <div class="section">
                <div class="head-row">
                    <text class="section-title head-title">牌组</text>
                    <text class="scroll-hint">左右滑动看列</text>
                </div>

                <scroller class="table-hscroll" scroll-direction="horizontal" :show-scrollbar="true">
                    <div class="table-wrap">
                        <div class="deck-head">
                            <text class="name-head">牌组</text>
                            <div v-for="(col, ci) in statColumns" :key="'h' + ci" class="head-cell" :style="{ width: col.width + 'px' }">
                                <text class="head-text">{{ col.header }}</text>
                            </div>
                            <text class="option-head"></text>
                        </div>
                        <scroller class="table-vscroll" scroll-direction="vertical" :show-scrollbar="true">
                            <div>
                                <div v-for="deck in decks" :key="deck.id" class="deck-row">
                                    <div class="name-cell">
                                        <text class="deck-toggle" @click="onToggleCollapse(deck)">{{ deck.hasChildren ? (deck.collapsed ? '+' : '-') : '' }}</text>
                                        <div class="name-click" @click="onDeckTap(deck)">
                                            <text class="deck-indent" :style="{ width: (deck.depth || 0) * 8 + 'px' }"></text>
                                            <text class="deck-name" :style="{ color: deck.nameColor || '#ffffff' }">{{ deck.name }}</text>
                                        </div>
                                    </div>
                                    <div v-for="(cell, ci) in deck.cells" :key="'c' + ci" class="data-cell" :style="{ width: cell.width + 'px' }" @click="onDeckTap(deck)">
                                        <text v-if="cell.type === 'text'" class="cell-text" :style="{ color: cell.color }">{{ cell.text }}</text>
                                        <div v-else class="bar-cell">
                                            <div v-for="(seg, si) in cell.segments" :key="'s' + si" class="bar-seg" :style="{ width: seg.width + 'px', backgroundColor: seg.color }"></div>
                                        </div>
                                    </div>
                                    <text class="option-cell" @click="onDeckTap(deck)">{{ deck.presetName || '' }}</text>
                                </div>
                                <text v-if="todaySummary" class="today-summary" :style="{ width: todaySummaryWidth + 'px' }">{{ todaySummary }}</text>
                            </div>
                        </scroller>
                    </div>
                </scroller>

            <div v-if="loaded && decks.length === 0" class="empty">
                    <text class="empty-text">还没有牌组</text>
                    <text class="empty-hint">{{ loggedIn ? '点「同」同步牌组' : '先点「设」登录并同步' }}</text>
                </div>
            </div>
        </div>

        <div class="actions">
            <text :class="'square-btn' + (syncing ? ' square-btn-off' : (loggedIn && hasUnsynced ? ' square-btn-unsynced' : ''))" @click="onSync">同</text>
            <text class="square-btn" @click="openSettings">设</text>
        </div>

        <Loading />
        <ToastMessage />
    </div>
</template>

<style lang="less" scoped>
@import url('anki.less');
</style>

<script>
import anki from './anki';
import Loading from '../../components/Loading.vue';
import ToastMessage from '../../components/ToastMessage.vue';
export default {
    ...anki,
    components: {
        Loading,
        ToastMessage,
    }
};
</script>
