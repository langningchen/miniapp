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
import { ROLE, ConversationNode } from '../../@types/langningchen';
import { showError } from '../../components/ToastMessage';
import { formatTime } from '../../utils/timeUtils';
import { ensureAI, getMessagePath, normalizeError } from '../../services/aiService';

export type aiNavOptions = {};

// 角色到展示信息的映射，避免在模板里散落魔法数字和字符串。
// Weex 只支持单类名选择器，这里直接给出完整的 class 名
const ROLE_META: Record<number, { label: string; className: string }> = {
    [ROLE.ROLE_USER]: { label: '用户', className: 'nav-role-user' },
    [ROLE.ROLE_ASSISTANT]: { label: '助手', className: 'nav-role-assistant' },
    [ROLE.ROLE_SYSTEM]: { label: '系统', className: 'nav-role-system' },
};

export default defineComponent({
    data() {
        return {
            $page: {} as FalconPage<aiNavOptions>,
            messages: [] as ConversationNode[],
            ready: false,
        };
    },

    mounted() {
        try {
            ensureAI();
            this.messages = getMessagePath();
            this.ready = true;
        } catch (e) {
            showError(normalizeError(e, '初始化失败'));
        }
    },

    methods: {
        roleLabel(role: number): string {
            return ROLE_META[role]?.label ?? '未知';
        },

        roleClass(role: number): string {
            return ROLE_META[role]?.className ?? 'nav-role-system';
        },

        // 小屏导航只保留一行的信息量，换行会挤掉后面的条目。
        summarize(content: string): string {
            const text = (content || '').replace(/\s+/g, ' ').trim();
            if (!text) return '';
            return text.length > 22 ? text.slice(0, 22) + '…' : text;
        },

        /**
         * 点击某条消息后跳到“它所属那一轮”的用户提问。
         * 助手回复是用户提问的结果，直接选中回复本身没有可操作的意义；
         * 定位到对应的提问才能立刻编辑或重发。
         */
        jumpToMessage(messageId: string) {
            if (!this.ready) return;
            try {
                const target = this.resolveTurnStart(messageId);
                $falcon.trigger<string>('jump', target);
                this.$page.finish();
            } catch (e) {
                showError(normalizeError(e, '跳转失败'));
            }
        },

        /**
         * 从 messageId 向前找到最近的一条用户消息；本身是用户消息则原样返回。
         * 找不到（例如整段都是系统消息）时退回自己，保证点击总有响应。
         */
        resolveTurnStart(messageId: string): string {
            const index = this.messages.findIndex((m) => m.id === messageId);
            if (index === -1) return messageId;
            for (let i = index; i >= 0; i--) {
                if (this.messages[i].role === ROLE.ROLE_USER) return this.messages[i].id;
            }
            return messageId;
        },

        formatTime,
    },
});
