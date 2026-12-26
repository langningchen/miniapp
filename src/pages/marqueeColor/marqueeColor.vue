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
    <div class="marquee-color-page">
        <ColorPicker :key="active" :value="activeColor" @change="onColorChange" />
        <div :class="'color-slot slot-fore' + (active === 'fore' ? ' color-slot-active' : '')" :style="{ left: slotLeft + 'px' }" @click="selectSlot('fore')">
            <div class="slot-swatch" :style="{ backgroundColor: foreHex }"></div>
            <text class="slot-label">前景</text>
        </div>
        <div :class="'color-slot slot-stroke' + (active === 'stroke' ? ' color-slot-active' : '')" :style="{ left: slotLeft + 'px' }" @click="selectSlot('stroke')">
            <div class="slot-swatch" :style="{ backgroundColor: strokeHex }"></div>
            <text class="slot-label">描边</text>
        </div>
    </div>
</template>

<style lang="less" scoped>
@import url('marqueeColor.less');
</style>

<script>
import marqueeColor from './marqueeColor';
import ColorPicker from '../../components/ColorPicker.vue';
export default {
    ...marqueeColor,
    components: {
        ColorPicker,
    },
};
</script>
