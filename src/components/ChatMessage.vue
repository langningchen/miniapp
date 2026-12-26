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

<!--
  单条消息的展示单元：思考折叠区 + 分界线 + 正文 + 操作行。
  对话页只负责列表和交互，视觉细节收敛在这个组件里。
-->
<template>
    <div class="message-block">
        <!-- 思考过程：折叠头部只占一行 -->
        <div v-if="showThinking" class="thinking">
            <div class="thinking-head" @click="$emit('toggle-thinking', message.id)">
                <text class="thinking-badge">{{ expanded ? '−' : '+' }}</text>
                <text class="thinking-label">思考 {{ reasoningLength }} 字</text>
            </div>
            <text v-if="expanded" class="thinking-body">{{ message.reasoning }}</text>
        </div>

        <!-- 思考区与正文之间的分界 -->
        <div v-if="showDivider" class="divider">
            <div class="divider-line"></div>
            <text class="divider-text">回答</text>
            <div class="divider-line"></div>
        </div>

        <text v-if="message.content" :class="'message message-' + message.role">{{ message.content }}</text>

        <!-- 只有思考、还没出正文时的占位 -->
        <text v-if="isStreaming && !message.content" class="thinking-live">思考中…</text>

        <text v-if="warningText" class="message-warning">{{ warningText }}</text>

        <div v-if="showActions" :class="message.role === ROLE_USER ? 'actions actions-user' : 'actions'">
            <text v-if="message.role === ROLE_USER" @click="$emit('edit', message.id)"
                :class="'square-btn' + (disabled ? ' square-btn-disabled' : '')">编</text>
            <text v-if="message.role === ROLE_ASSISTANT" @click="$emit('regenerate', message.id)"
                :class="'square-btn' + (disabled ? ' square-btn-disabled' : '')">重</text>
            <text @click="$emit('variant', message.id, -1)"
                :class="'square-btn' + (canPrev && !disabled ? '' : ' square-btn-disabled')">左</text>
            <text class="actions-text">{{ variantInfo }}</text>
            <text @click="$emit('variant', message.id, 1)"
                :class="'square-btn' + (canNext && !disabled ? '' : ' square-btn-disabled')">右</text>
        </div>
    </div>
</template>

<style lang="less" scoped>
@import url('./ChatMessage.less');
</style>

<script>
import chatMessage from './ChatMessage';
export default chatMessage;
</script>
