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
    <div class="marquee-page">
        <canvas id="marqueeCanvas" ref="marqueeCanvas" width="528" height="170"
            :style="{ position: 'absolute', left: canvasLeft + 'px', top: canvasTop + 'px', width: '528px', height: '170px' }"></canvas>
        <div class="side-col">
            <text class="side-btn" @click="editText">文</text>
            <text class="side-btn" @click="editSpeed">速</text>
            <text class="side-btn" @click="editGap">隔</text>
            <text class="side-btn" @click="openColorPage">色</text>
            <text class="side-btn" @click="cycleEffect">效</text>
            <text class="side-btn" @click="editStrokeWidth">描</text>
            <text class="side-btn" @click="togglePause">{{ paused ? '走' : '停' }}</text>
        </div>
        <ToastMessage />
    </div>
</template>

<style lang="less" scoped>
@import url('marquee.less');
</style>

<script>
import marquee from './marquee';
import ToastMessage from '../../components/ToastMessage.vue';
export default {
    ...marquee,
    components: {
        ToastMessage,
    },
};
</script>
