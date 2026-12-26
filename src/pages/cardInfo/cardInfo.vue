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
        <div class="container page">
            <div class="topbar">
                <text class="title">卡片信息</text>
                <text class="deck">{{ deckName }}</text>
            </div>
            <scroller class="body" scroll-direction="vertical" :show-scrollbar="true">
                <div v-if="card" class="content">
                    <div class="info-list">
                        <div v-for="row in infoRows" :key="row.label" class="info-row">
                            <text class="info-label">{{ row.label }}</text>
                            <text class="info-value">{{ row.value }}</text>
                        </div>
                    </div>
                    <div class="history">
                        <text class="part-title">复习历史</text>
                        <div class="history-head">
                            <text class="col-date">日期</text>
                            <text class="col-type">类型</text>
                            <text class="col-rating">评分</text>
                            <text class="col-interval">间隔</text>
                            <text class="col-ease">难度</text>
                            <text class="col-time">用时</text>
                        </div>
                        <div v-if="historyRows.length === 0" class="history-empty">
                            <text class="part-line">暂无学习记录</text>
                        </div>
                        <div v-for="(row, i) in historyRows" :key="i" class="history-row">
                            <text class="col-date">{{ row.date }}</text>
                            <text class="col-type">{{ row.type }}</text>
                            <text class="col-rating">{{ row.rating }}</text>
                            <text class="col-interval">{{ row.interval }}</text>
                            <text class="col-ease">{{ row.ease }}</text>
                            <text class="col-time">{{ row.time }}</text>
                        </div>
                    </div>
                </div>
                <div v-else class="empty">
                    <text class="empty-text">没有卡片信息</text>
                </div>
            </scroller>
        </div>
        <ToastMessage />
    </div>
</template>

<style lang="less" scoped>
@import url('cardInfo.less');
</style>

<script>
import cardInfo from './cardInfo';
import ToastMessage from '../../components/ToastMessage.vue';
export default {
    ...cardInfo,
    components: {
        ToastMessage,
    }
};
</script>
