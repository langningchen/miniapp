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
    <div class="style-page">
        <ColorPicker :value="colorHex" @change="onColorChange" />
        <div class="width-preview-wrap" :style="{ left: panelLeft + 'px' }">
            <div class="width-preview" :style="{ width: previewSize + 'px', height: previewSize + 'px', borderRadius: (previewSize / 2) + 'px', backgroundColor: previewHex }"></div>
        </div>
        <div class="width-slider-wrap" :style="{ left: panelLeft + 'px' }">
            <FlSeekbar :length="170" :height="20" :handle-size="30" :min="1" :max="32" :step="1"
                :value="strokeWidth" active-color="#555555" inactive-color="#222222"
                handle-inner-color="#ffc107" handle-border-color="#ffc107"
                @change="onWidthChange"></FlSeekbar>
        </div>
    </div>
</template>

<style lang="less" scoped>
@import url('drawBoardStyle.less');
</style>

<script>
import drawBoardStyle from './drawBoardStyle';
import ColorPicker from '../../components/ColorPicker.vue';
import FlSeekbar from '../../components/Seekbar.vue';
export default {
    ...drawBoardStyle,
    components: {
        ColorPicker,
        FlSeekbar,
    },
};
</script>
