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

import { AI } from 'langningchen';
import { ConversationNode, SettingsResponse } from '../@types/langningchen';
import { showError } from '../components/ToastMessage';

// 每个页面都开一次 AI 会让原生层重建实例（数据库连接、流式状态全部重置）。
// 统一在这里初始化一次，所有页面共享同一个原生 AI 对象。
let initialized = false;

/**
 * 幂等初始化：重复调用不会重建原生实例。
 * 失败时返回 false，并把原因交给调用方的错误提示。
 */
export function ensureAI(): boolean {
    if (initialized) return true;
    AI.initialize();
    initialized = true;
    return true;
}

/**
 * 把“初始化 + 读取”的重复模式收敛成一个调用点：
 * 原生异常、数据库异常都以同一种方式呈现，页面不必各写一遍 try/catch。
 */
export function withAI<T>(operation: () => T, fallbackMessage: string): T | undefined {
    try {
        ensureAI();
        return operation();
    } catch (e) {
        showError(normalizeError(e, fallbackMessage));
        return undefined;
    }
}

/**
 * 异步版本：把 Promise 的 rejection 也收进同一个错误通道。
 */
export async function withAIAsync<T>(
    operation: () => Promise<T>,
    fallbackMessage: string
): Promise<T | undefined> {
    try {
        ensureAI();
        return await operation();
    } catch (e) {
        showError(normalizeError(e, fallbackMessage));
        return undefined;
    }
}

/**
 * 原生层抛出的字符串已经是可读的中文提示时直接使用，
 * 否则退回调用方给的兜底文案，避免界面上出现 "undefined"。
 */
export function normalizeError(error: unknown, fallback: string): string {
    if (typeof error === 'string' && error.trim()) return error;
    if (error instanceof Error && error.message) return error.message;
    return fallback;
}

/** 当前对话链，补齐旧数据里可能缺失的字段。 */
export function getMessagePath(): ConversationNode[] {
    return AI.getCurrentPath().map((node: ConversationNode) => ({
        ...node,
        childIds: [...(node.childIds || [])],
        content: node.content || '',
        reasoning: node.reasoning || '',
    }));
}

export function getSettings(): SettingsResponse | undefined {
    return withAI(() => AI.getSettings(), '加载设置失败');
}

export function saveSettings(settings: SettingsResponse): boolean {
    try {
        ensureAI();
        AI.setSettings(
            settings.apiKey, settings.baseUrl, settings.modelName,
            settings.maxTokens, settings.temperature, settings.topP,
            settings.systemPrompt, settings.webSearchEnabled, settings.injectTime,
            settings.thinkingEffort, settings.protocol, settings.askUserEnabled !== false
        );
        return true;
    } catch (e) {
        showError(normalizeError(e, '保存设置失败'));
        return false;
    }
}
