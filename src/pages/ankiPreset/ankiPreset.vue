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
        <scroller class="container" scroll-direction="vertical" :show-scrollbar="true">
            <div class="section">
                <text class="section-title">牌组预设</text>
                <text class="preset-name">{{ deckName }} · {{ presetName || '预设' }}</text>
                <text class="hint">共享预设改动会影响所有使用该预设的牌组；保存后立即生效。</text>
                <div class="btn-row">
                    <text class="btn btn-info" @click="openPresetPicker">切换预设</text>
                    <text class="btn btn-info btn-gap" @click="clonePreset">另存为当前牌组专用预设</text>
                </div>
            </div>

            <div class="section">
                <text class="section-title">每日上限</text>
                <div class="tab-row">
                    <text :class="'limit-tab' + (limitTab === 'preset' ? ' limit-tab-active' : '')" @click="selectLimitTab('preset')">预设</text>
                    <text :class="'limit-tab' + (limitTab === 'deck' ? ' limit-tab-active' : '')" @click="selectLimitTab('deck')">本牌组</text>
                    <text :class="'limit-tab' + (limitTab === 'today' ? ' limit-tab-active' : '')" @click="selectLimitTab('today')">今日</text>
                </div>
                <template v-if="limitTab === 'preset'">
                    <div class="row">
                        <text class="row-label">新卡/天</text>
                        <text class="row-value" @click="editNonNegative('newPerDay')">{{ newPerDay }}</text>
                    </div>
                    <div class="row">
                        <text class="row-label">复习上限/天</text>
                        <text class="row-value" @click="editNonNegative('reviewsPerDay')">{{ reviewsPerDay }}</text>
                    </div>
                    <text class="hint">这些值保存在共享预设中，作用于所有使用该预设的牌组。</text>
                </template>
                <template v-else-if="limitTab === 'deck'">
                    <div class="row">
                        <text class="row-label">本牌组新卡</text>
                        <text class="row-value" @click="editDeckLimit('newLimit')">{{ displayLimit('newLimit') }}</text>
                    </div>
                    <div class="row">
                        <text class="row-label">本牌组复习</text>
                        <text class="row-value" @click="editDeckLimit('reviewLimit')">{{ displayLimit('reviewLimit') }}</text>
                    </div>
                    <text class="hint">仅覆盖当前牌组；留空表示跟随预设。</text>
                </template>
                <template v-else>
                    <div class="row">
                        <text class="row-label">今日新卡</text>
                        <text class="row-value" @click="editDeckLimit('newLimitToday')">{{ displayLimit('newLimitToday') }}</text>
                    </div>
                    <div class="row">
                        <text class="row-label">今日复习</text>
                        <text class="row-value" @click="editDeckLimit('reviewLimitToday')">{{ displayLimit('reviewLimitToday') }}</text>
                    </div>
                    <text class="hint">仅在今天生效；留空表示跟随预设。</text>
                </template>
            </div>

            <div class="section">
                <text class="section-title">学习步长与间隔</text>
                <div class="row">
                    <text class="row-label">学习步长</text>
                    <text class="row-value" @click="editLearnSteps">{{ learnSteps || '点击设置' }}</text>
                </div>
                <div class="row">
                    <text class="row-label">重学步长</text>
                    <text class="row-value" @click="editRelearnSteps">{{ relearnSteps || '点击设置' }}</text>
                </div>
                <div class="row">
                    <text class="row-label">最大间隔</text>
                    <text class="row-value" @click="editPositive('maximumInterval')">{{ maximumInterval }} 天</text>
                </div>
                <div class="row">
                    <text class="row-label">最小重学间隔</text>
                    <text class="row-value" @click="editPositive('minimumLapseInterval')">{{ minimumLapseInterval }} 天</text>
                </div>
                <div class="btn-row">
                    <text class="btn btn-primary" @click="savePreset">保存预设</text>
                </div>
            </div>
        </scroller>
        <div v-if="showPresetPicker" class="preset-overlay">
            <div class="preset-panel">
                <text class="preset-panel-title">选择预设</text>
                <scroller class="preset-list" scroll-direction="vertical" :show-scrollbar="true">
                    <div v-for="p in presets" :key="p.id" class="preset-option" @click="switchPreset(p)">
                        <text :class="'preset-option-name' + (p.id === currentPresetId ? ' preset-option-active' : '')">{{ p.name }}{{ p.id === currentPresetId ? '（当前）' : '' }}</text>
                    </div>
                </scroller>
                <text class="preset-cancel" @click="closePresetPicker">取消</text>
            </div>
        </div>
        <ToastMessage />
    </div>
</template>

<style lang="less" scoped>
@import url('ankiPreset.less');
</style>

<script>
import ankiPreset from './ankiPreset';
import ToastMessage from '../../components/ToastMessage.vue';
export default {
    ...ankiPreset,
    components: {
        ToastMessage,
    }
};
</script>
