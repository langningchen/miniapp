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
        <div class="container chat-layout">
            <div class="chat-body">
                <scroller ref="messageScroller" class="messages-scroller" scroll-direction="vertical"
                    :show-scrollbar="true">
                    <div v-if="messages.length === 0" class="chat-empty">
                        <text class="chat-empty-text">还没有消息，点击下方输入开始</text>
                    </div>

                    <!-- 更早的消息不常看，按需展开，避免长对话一次性布局 -->
                    <div v-if="hiddenCountText > 0" class="earlier" @click="loadEarlier">
                        <text class="earlier-text">加载更早的 {{ hiddenCountText }} 条</text>
                    </div>

                    <div v-for="message in messages" :key="message.id" class="msg-block">
                        <!-- 思考折叠区：思考与工具调用一起收起，折叠时只留一行摘要 -->
                        <div v-if="hasThinkingArea(message)" class="thinking">
                            <div class="thinking-head" @click="toggleThinking(message.id)">
                                <text class="thinking-badge">{{ isThinkingExpanded(message) ? '−' : '+' }}</text>
                                <text class="thinking-summary">{{ thinkingSummary(message) }}</text>
                                <text class="thinking-count">{{ thinkingCountText(message) }}</text>
                            </div>

                            <template v-if="isThinkingExpanded(message)">
                                <!-- 思考与工具调用按发生顺序交错排列，与 CmdPal 一致 -->
                                <template v-for="(item, index) in thinkingFlow(message)" :key="'flow-' + index">
                                    <!-- 工具调用用独立 bullet 与配色，和普通思考拉开层次 -->
                                    <div v-if="item.kind === 'tool'" class="tool-row">
                                        <text :class="'tool-dot ' + toolDotClass(item.mark)">•</text>
                                        <text class="tool-line">{{ item.text }}</text>
                                    </div>
                                    <text v-else class="thinking-body">{{ item.text }}</text>
                                </template>

                                <!-- 思考折叠提示：居中小字，与正文的折叠提示同一套 -->
                                <div v-if="reasoningToggleText(message)" class="tail-hint"
                                    @click="toggleReasoning(message.id)">
                                    <text class="tail-hint-text">{{ reasoningToggleText(message) }}</text>
                                </div>
                            </template>
                        </div>

                        <!-- 思考与正文之间的细线（不带文字，省一行高度） -->
                        <div v-if="hasThinkingArea(message) && message.content" class="divider"></div>

                        <!-- 追问回答：模型提问后用户的选择，作为独立的用户条展示。
                             用 toolCalls 非空且 role 为用户来判定，不改动原 assistant 条。 -->
                        <!-- 追问回答：只用背景色区分，不加文字标签，
                             小屏上多一个标签就多占一截宽度。 -->
                        <div v-if="isAskAnswer(message)" class="ask-answer">
                            <text class="ask-answer-text">{{ message.content }}</text>
                        </div>
                        <!-- 正文用 Markdown 渲染：标题/列表/代码/表格/引用都按
                             语义排版。用户消息不带 Markdown，仍是纯文本气泡。 -->
                        <div v-else-if="message.content" :class="'msg msg-' + message.role">
                            <div class="msg-markdown" v-if="message.role === 1" :style="{ width: markdownWidth + 'px' }">
                                <markdown-view :source="displayedContent(message)" :table-width="markdownTableWidth"></markdown-view>
                            </div>
                            <text v-else class="msg-plain">{{ displayedContent(message) }}</text>
                        </div>

                        <!-- 参考来源列表（按钮在操作行里） -->
                        <div v-if="citationsOf(message).length && isCitationsExpanded(message)" class="cite-list">
                            <text v-for="(cite, index) in citationsOf(message)" :key="'cite-' + index"
                                class="cite-title">{{ index + 1 }}. {{ cite.title || cite.url }}</text>
                        </div>

                        <!-- 折叠/展开切换：居中小字，和思考折叠同一套视觉语言 -->
                        <div v-if="tailToggleText(message)" class="tail-hint" @click="toggleContent(message.id)">
                            <text class="tail-hint-text">{{ tailToggleText(message) }}</text>
                        </div>
                        <text v-if="warningOf(message)" class="msg-warning">{{ warningOf(message) }}</text>

                        <!-- 操作行：用户可编辑，助手可重试，两侧切换变体 -->
                        <div v-if="message.role === 0" class="msg-actions msg-actions-user">
                            <text @click="editUserMessage(message.id)"
                                :class="'mini-btn' + (isStreaming ? ' mini-btn-off' : '')">编</text>
                            <text @click="switchVariant(message.id, -1)"
                                :class="'mini-btn' + (canGoVariant(message.id, -1) ? '' : ' mini-btn-off')">左</text>
                            <text class="mini-info">{{ getVariantInfo(message.id) }}</text>
                            <text @click="switchVariant(message.id, 1)"
                                :class="'mini-btn' + (canGoVariant(message.id, 1) ? '' : ' mini-btn-off')">右</text>
                        </div>
                        <div v-else-if="message.role === 1" class="msg-actions">
                            <text @click="regenerateMessage(message.id)"
                                :class="'mini-btn' + (isStreaming ? ' mini-btn-off' : '')">重</text>
                            <text @click="switchVariant(message.id, -1)"
                                :class="'mini-btn' + (canGoVariant(message.id, -1) ? '' : ' mini-btn-off')">左</text>
                            <text class="mini-info">{{ getVariantInfo(message.id) }}</text>
                            <text @click="switchVariant(message.id, 1)"
                                :class="'mini-btn' + (canGoVariant(message.id, 1) ? '' : ' mini-btn-off')">右</text>
                            <!-- 来源折叠按钮；展开正文的入口在正文末尾，这里不再重复 -->
                            <text v-if="citationsOf(message).length" class="mini-btn"
                                @click="toggleCitations(message.id)">源</text>
                            <!-- 用量与费用：放在所有按钮右侧，一行说明当轮消耗 -->
                            <text v-if="usageText(message)" class="mini-usage">{{ usageText(message) }}</text>
                        </div>
                    </div>

                    <!-- 内置工具 ask_user：模型提问，用户在选项里作答。
                         放在滚动区末尾而不是全局区域，理由有两条：
                         1) 它属于对话内容的一部分，跟着消息一起滚动，
                            不会把输入框和小屏有限的正文区再挤小一块；
                         2) 用户能一边看着前面的上下文一边作答。 -->
                    <div v-if="askUser" ref="askPanel" class="ask-panel">
                        <text class="ask-question">{{ askUser.question }}</text>
                        <div v-if="askUser.options.length" class="ask-options">
                            <text v-for="(option, index) in askUser.options" :key="'ask-' + index"
                                :class="'ask-option' + (isAskSelected(option.value) ? ' ask-option-on' : '')"
                                @click="toggleAskOption(option.value)">{{ option.label }}</text>
                        </div>
                        <!-- 点“其他”后用底部输入框自由回答；直接发消息则忽略本题。 -->
                        <div v-if="askUser.allowFreeInput" class="ask-other-row">
                            <text class="ask-other-btn" @click="startAskAnswer">其他</text>
                        </div>
                    </div>
                </scroller>

                <div class="side-buttons">
                    <text @click="openHistory" :class="'square-btn' + (isStreaming ? ' square-btn-disabled' : '')">历</text>
                    <text @click="openMessageNavigation"
                        :class="'square-btn' + (isStreaming ? ' square-btn-disabled' : '')">导</text>
                    <text @click="openSettings"
                        :class="'square-btn' + (isStreaming ? ' square-btn-disabled' : '')">设</text>
                </div>
            </div>

            <div class="composer">
                <text :class="'composer-input' + (isStreaming ? ' composer-input-disabled' : '')" @click="loadSoftKeyboard">{{
                    currentInput || composerPlaceholder }}</text>
                <text v-if="!isStreaming" @click="sendMessage(currentInput)"
                    :class="'square-btn square-btn-' + (canSendMessage ? 'primary' : 'disabled')">发</text>
                <text v-else @click="stopGeneration" class="square-btn square-btn-danger">停</text>
            </div>
        </div>
        <ToastMessage />
    </div>
</template>

<style lang="less" scoped>
@import url('ai.less');
</style>

<script>
import ToastMessage from '../../components/ToastMessage.vue';
import MarkdownView from '../../components/MarkdownView.vue';
import ai from './ai';
export default {
    ...ai,
    components: {
        ToastMessage,
        MarkdownView,
    }
}
</script>
