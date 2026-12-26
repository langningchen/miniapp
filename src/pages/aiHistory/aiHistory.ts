// Copyright (C) 2025 Langning Chen
// 
// This file is part of miniapp.
// 
// miniapp is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
// 
// miniapp is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
// 
// You should have received a copy of the GNU General Public License
// along with miniapp.  If not, see <https://www.gnu.org/licenses/>.

import { defineComponent } from 'vue';
import { AI } from 'langningchen';
import { ConversationInfo } from '../../@types/langningchen';
import { showError, showSuccess } from '../../components/ToastMessage';
import { hideLoading, showLoading } from '../../components/Loading';
import { openSoftKeyboard } from '../../utils/softKeyboardUtils';
import { formatTime } from '../../utils/timeUtils';
import { ensureAI, normalizeError } from '../../services/aiService';


export type aiHistoryOptions = {};

const aiHistory = defineComponent({
    data() {
        return {
            $page: {} as FalconPage<aiHistoryOptions>,
            conversations: [] as ConversationInfo[],
            currentConversationId: '',
            searchKeyword: '',
        };
    },

    mounted() {
        try {
            ensureAI();
        } catch (e) {
            showError(normalizeError(e, 'AI 初始化失败'));
            return;
        }
        this.loadConversationList();
    },

    computed: {
        filteredConversations(): ConversationInfo[] {
            const keyword = this.searchKeyword.trim().toLowerCase();
            const list = keyword
                ? this.conversations.filter((c) => (c.title || '').toLowerCase().indexOf(keyword) !== -1)
                : [...this.conversations];
            return list.sort((a, b) => b.updatedAt - a.updatedAt);
        },
    },

    methods: {
        loadConversationList() {
            showLoading();
            AI.getConversationList()
                .then((list: ConversationInfo[]) => {
                    this.conversations = list || [];
                    this.currentConversationId = AI.getCurrentConversationId();
                    this.$forceUpdate();
                })
                .catch((e: unknown) => showError(normalizeError(e, '加载对话列表失败')))
                .finally(() => hideLoading());
        },

        createConversation() {
            AI.createConversation(`新对话 ${Date.now()}`)
                .then(() => { this.loadConversationList(); this.$page.finish(); })
                .catch((e: unknown) => showError(normalizeError(e, '创建对话失败')));
        },

        loadConversation(conversationId: string) {
            AI.loadConversation(conversationId)
                .then(() => { this.currentConversationId = conversationId; this.$page.finish(); })
                .catch((e: unknown) => showError(normalizeError(e, '加载对话失败')));
        },

        deleteConversation(conversationId: string) {
            AI.deleteConversation(conversationId)
                .then(() => {
                    showSuccess('已删除');
                    this.loadConversationList();
                    this.currentConversationId = AI.getCurrentConversationId();
                })
                .catch((e: unknown) => showError(normalizeError(e, '删除对话失败')));
        },

        editConversationTitle(conversationId: string, currentTitle: string) {
            openSoftKeyboard(
                () => currentTitle,
                (text) => {
                    const title = text.trim();
                    if (!title || title === currentTitle) return;
                    AI.updateConversationTitle(conversationId, title)
                        .then(() => { showSuccess('标题已修改'); this.loadConversationList(); })
                        .catch((e: unknown) => showError(normalizeError(e, '修改标题失败')));
                },
                (text) => (text.trim() ? undefined : '标题不能为空')
            );
        },

        editSearchKeyword() {
            openSoftKeyboard(
                () => this.searchKeyword,
                (text) => { this.searchKeyword = text; this.$forceUpdate(); }
            );
        },

        clearSearch() {
            this.searchKeyword = '';
            this.$forceUpdate();
        },

        formatTime,
    },
});

export default aiHistory;
