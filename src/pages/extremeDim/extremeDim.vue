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
    <div class="dim-page">
        <div class="dim-head" :style="{ width: contentWidth + 'px' }">
            <text class="dim-title">极暗模式</text>
            <text class="dim-meter">{{ meterText }}</text>
        </div>
        <text class="dim-desc" :style="{ width: contentWidth + 'px' }">{{ descText }}</text>
        <div v-if="enabled && maxRaw > 1" class="dim-slider-wrap" :style="{ width: sliderWrapWidth + 'px' }">
            <FlSeekbar :length="sliderLength" :height="22" :handle-size="36" :min="1" :max="maxRaw" :step="1"
                :value="value" active-color="#555555" inactive-color="#222222"
                handle-inner-color="#ffc107" handle-border-color="#ffc107"
                @change="onDimChange"></FlSeekbar>
        </div>
        <text v-else-if="enabled" class="dim-min">已是最低背光 1</text>
        <div class="dim-action-row" :style="{ width: contentWidth + 'px' }">
            <div v-if="!enabled" class="dim-btn dim-btn-on" @click="enable">
                <text class="dim-btn-text-on">开启极暗模式</text>
            </div>
            <div v-else class="dim-btn dim-btn-off" @click="restore">
                <text class="dim-btn-text-off">恢复系统亮度</text>
            </div>
            <text class="dim-hint">{{ hintText }}</text>
        </div>
        <text v-if="error" class="dim-error" :style="{ width: contentWidth + 'px' }">{{ error }}</text>
    </div>
</template>

<style lang="less" scoped>
@import url('extremeDim.less');
</style>

<script>
import extremeDim from './extremeDim';
import FlSeekbar from '../../components/Seekbar.vue';
export default {
    ...extremeDim,
    components: {
        FlSeekbar,
    },
};
</script>
