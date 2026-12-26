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
import { ROLE, STOP_REASON } from '../@types/langningchen';

// 停止原因到提示文案的映射集中在这里，页面与组件共用同一份定义。
const STOP_REASON_TEXT: Record<number, string> = {
    [STOP_REASON.STOP_REASON_LENGTH]: '达到长度上限，回答被截断',
    [STOP_REASON.STOP_REASON_ERROR]: '生成时出现错误',
    [STOP_REASON.STOP_REASON_CONTENT_FILTER]: '内容被过滤',
    [STOP_REASON.STOP_REASON_USER_STOPPED]: '已手动停止',
};

export function describeStopReason(stopReason: number): string {
    return STOP_REASON_TEXT[stopReason] || '';
}

export default defineComponent({
    name: 'ChatMessage',
    props: {
        message: { type: Object, required: true },
        expanded: { type: Boolean, default: false },
        isStreaming: { type: Boolean, default: false },
        disabled: { type: Boolean, default: false },
        canPrev: { type: Boolean, default: false },
        canNext: { type: Boolean, default: false },
        variantInfo: { type: String, default: '1/1' },
    },
    emits: ['toggle-thinking', 'edit', 'regenerate', 'variant'],
    setup() {
        return { ROLE };
    },
    computed: {
        reasoningLength(): number {
            return (this.message.reasoning || '').length;
        },
        showThinking(): boolean {
            return this.message.role === ROLE.ROLE_ASSISTANT && this.reasoningLength > 0;
        },
        showDivider(): boolean {
            return this.showThinking && !!this.message.content;
        },
        showActions(): boolean {
            return this.message.role === ROLE.ROLE_USER || this.message.role === ROLE.ROLE_ASSISTANT;
        },
        warningText(): string {
            return describeStopReason(this.message.stopReason);
        },
    },
});
