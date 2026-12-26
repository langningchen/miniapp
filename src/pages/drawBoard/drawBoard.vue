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
    <div class="draw-page">
        <div class="board-layer">
            <canvas id="board" ref="board" width="528" height="170"
                style="width:528px;height:170px;"
                @touchstart="onBoardTouchStart" @touchmove="onBoardTouchMove"
                @touchend="onBoardTouchEnd" @touchcancel="onBoardTouchEnd"></canvas>
            <!-- 当前正在画的笔迹单独画在透明覆盖层上，按重访拆成多段描边；
                 段内单路径不叠圆帽，段间重访叠加透明色。 -->
            <canvas id="board-active" ref="boardActive" class="board-active" width="528" height="170"></canvas>
            <div class="board-touch" @touchstart="onBoardTouchStart" @touchmove="onBoardTouchMove"
                @touchend="onBoardTouchEnd" @touchcancel="onBoardTouchEnd"></div>
        </div>
        <div class="side-col">
            <text class="side-btn" @click="cycleTool">{{ toolLabel }}</text>
            <text class="side-btn" @click="openStylePage">色</text>
            <text class="side-btn" @click="openBoardPage">板</text>
        </div>
        <ToastMessage />
    </div>
</template>

<style lang="less" scoped>
@import url('drawBoard.less');
</style>

<script>
import drawBoard from './drawBoard';
import ToastMessage from '../../components/ToastMessage.vue';
export default {
    ...drawBoard,
    components: {
        ToastMessage,
    },
};
</script>
