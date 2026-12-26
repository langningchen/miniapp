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
    <div class="color-picker">
        <!-- 色相条 + 明度条放进一个可见的方形容器，触摸事件绑在容器上（子元素无监听时事件回落到容器） -->
        <div class="color-square" :style="{ left: layout.boxLeft + 'px', top: layout.boxTop + 'px' }" @touchstart="onSurfaceTouchStart"
            @touchmove="onSurfaceTouch" @touchend="onSurfaceTouchEnd" @touchcancel="onSurfaceTouchEnd">
            <div v-for="s in hueStrips" :key="'h' + s.x" class="color-hue-strip"
                :style="{ left: s.x + 'px', backgroundColor: s.c }"></div>
            <div v-for="s in shadeStrips" :key="'s' + s.y" class="color-shade-strip"
                :style="{ top: s.y + 'px', backgroundColor: s.c, opacity: s.o }"></div>
            <div class="color-cursor" :style="{ left: colorCursorLeft + 'px', top: colorCursorTop + 'px' }"></div>
        </div>
        <text class="rgb-label rgb-r-label" :style="{ left: layout.labelLeft + 'px' }">R</text>
        <text class="rgb-input rgb-r-input" :style="{ left: layout.inputLeft + 'px' }" @click="editChannel('r')">{{ r }}</text>
        <text class="rgb-label rgb-g-label" :style="{ left: layout.labelLeft + 'px' }">G</text>
        <text class="rgb-input rgb-g-input" :style="{ left: layout.inputLeft + 'px' }" @click="editChannel('g')">{{ g }}</text>
        <text class="rgb-label rgb-b-label" :style="{ left: layout.labelLeft + 'px' }">B</text>
        <text class="rgb-input rgb-b-input" :style="{ left: layout.inputLeft + 'px' }" @click="editChannel('b')">{{ b }}</text>
        <text class="rgb-label rgb-a-label" :style="{ left: layout.labelLeft + 'px' }">A</text>
        <text class="rgb-input rgb-a-input" :style="{ left: layout.inputLeft + 'px' }" @click="editChannel('a')">{{ a }}</text>
        <div v-if="alphaSlider" class="alpha-slider-wrap" :style="{ left: layout.alphaLeft + 'px' }">
            <FlSeekbar :length="110" :height="12" :handle-size="18" :min="0" :max="255" :step="1"
                :value="Number(a)" active-color="#555555" inactive-color="#222222"
                handle-inner-color="#ffc107" handle-border-color="#ffc107"
                @change="onAlphaChange"></FlSeekbar>
        </div>
    </div>
</template>

<style lang="less" scoped>
@import url('ColorPicker.less');
</style>

<script>
import ColorPicker from './ColorPicker';
import FlSeekbar from './Seekbar.vue';
export default {
    ...ColorPicker,
    components: {
        FlSeekbar,
    },
};
</script>
