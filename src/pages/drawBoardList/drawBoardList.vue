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
    <div class="list-page">
        <div class="list-header">
            <text class="list-title">画板列表</text>
            <text class="list-new" @click="newBoard">新建画板</text>
        </div>
        <scroller class="list-scroller" :style="{ height: scrollerHeight + 'px' }" scroll-direction="vertical" :show-scrollbar="true">
            <div class="list-inner">
                <div v-if="boards.length === 0" class="list-empty">
                    <text class="list-empty-text">还没有保存的画板</text>
                </div>
                <div v-for="board in boards" :key="board.id" class="board-row">
                    <div class="board-open" @click="openBoard(board.id)">
                        <canvas :id="'preview' + board.id" :ref="'preview' + board.id" class="board-preview"
                            width="132" height="43"></canvas>
                        <div class="board-info">
                            <text :class="'board-name' + (board.id === currentId ? ' board-name-current' : '')">{{ board.name }}</text>
                            <text class="board-meta">{{ board.id === currentId ? '当前画板' : '点击打开' }}</text>
                        </div>
                    </div>
                    <text class="board-del" @click="deleteBoard(board.id)">删</text>
                </div>
            </div>
        </scroller>
    </div>
</template>

<style lang="less" scoped>
@import url('drawBoardList.less');
</style>

<script>
import drawBoardList from './drawBoardList';
export default {
    ...drawBoardList,
};
</script>
