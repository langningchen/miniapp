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
                <text class="section-title">对话管理</text>

                <div class="row">
                    <text class="search" @click="editSearchKeyword">{{ searchKeyword || '搜索…' }}</text>
                    <text v-if="searchKeyword" class="mini" @click="clearSearch">清</text>
                    <text class="mini mini-ok" @click="createConversation">新</text>
                </div>
            </div>

            <div class="section">
                <text class="section-title">对话（{{ filteredConversations.length }}）</text>

                <div v-for="conversation in filteredConversations" :key="conversation.id" class="conv">
                    <div class="conv-head" @click="loadConversation(conversation.id)">
                        <text v-if="conversation.id === currentConversationId" class="dot">·</text>
                        <text class="conv-title">{{ conversation.title }}</text>
                        <text class="conv-time">{{ formatTime(conversation.updatedAt) }}</text>
                    </div>
                    <div class="conv-actions">
                        <text class="mini" @click="editConversationTitle(conversation.id, conversation.title)">改</text>
                        <text class="mini mini-danger" @click="deleteConversation(conversation.id)">删</text>
                    </div>
                </div>

                <div v-if="filteredConversations.length === 0" class="empty">
                    <text class="empty-text">{{ searchKeyword ? '没有匹配' : '还没有对话' }}</text>
                </div>
            </div>
        </scroller>
        <Loading />
        <ToastMessage />
    </div>
</template>

<style lang="less" scoped>
@import url('aiHistory.less');
</style>

<script>
import aiHistory from './aiHistory';
import Loading from '../../components/Loading.vue';
import ToastMessage from '../../components/ToastMessage.vue';
export default {
    ...aiHistory,
    components: {
        Loading,
        ToastMessage,
    }
};
</script>
