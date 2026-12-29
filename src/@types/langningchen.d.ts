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

import * as langningchen from './langningchen';

export declare class AI {
    static initialize(): void;
    static getCurrentPath(): langningchen.ConversationNode[];
    static getChildNodes(nodeId: string): string[];
    static switchToNode(nodeId: string): void;
    static getCurrentNodeId(): string;
    static getRootNodeId(): string;
    static getCurrentConversationId(): string;

    static addUserMessage(message: string): Promise<void>;
    static generateResponse(): Promise<string>;
    // 用户回答内置工具提问后调用：把这次交互写进历史，
    // 随后界面再调一次 generateResponse() 继续这一轮。
    // extraResults 用于同一条回复里还调用了 count_text 等自动工具的情况。
    static submitAskUser(toolUseId: string, values: string[], freeText: string,
        extraResults?: langningchen.ClientToolResult[]): Promise<boolean>;
    // 自动工具执行完成后调用：追加 tool_result，随后再调 generateResponse()。
    static submitToolResults(results: langningchen.ClientToolResult[]): Promise<boolean>;
    static stopGeneration(): void;
    static getModels(): Promise<string[]>;
    static getUserBalance(): Promise<number>;

    static getConversationList(): Promise<langningchen.ConversationInfo[]>;
    static createConversation(title?: string): Promise<void>;
    static loadConversation(conversationId: string): Promise<void>;
    static deleteConversation(conversationId: string): Promise<void>;
    static updateConversationTitle(conversationId: string, title: string): Promise<void>;

    static setSettings(apiKey: string, baseUrl: string, modelName: string, maxTokens: number, temperature: number, topP: number, systemPrompt: string, webSearchEnabled: boolean, injectTime: boolean, thinkingEffort: number, protocol: number, askUserEnabled: boolean): void;
    static getSettings(): langningchen.SettingsResponse;

    static on(event: 'ai_stream', callback: (data: string) => void): void;
    static on(event: 'ai_reasoning_stream', callback: (data: string) => void): void;
    static on(event: 'ai_tool_stream', callback: (data: string) => void): void;
    static on(event: 'ai_ask_user', callback: (data: string) => void): void;
    static on(event: 'ai_client_tool', callback: (data: string) => void): void;
}

export declare class Anki {
    // 牌组 / 卡片查询（同步，失败抛异常）
    static getDecks(force?: boolean, allowStale?: boolean): langningchen.AnkiDeck[];
    static isDecksCacheStale(): boolean;
    static getDueCards(deckId: number, limit?: number): langningchen.AnkiCard[];
    static getDueCount(deckId: number): langningchen.AnkiDueCount;
    static getNextDueCard(deckId: number, excludeCardId: number): langningchen.AnkiCard | null;
    static getCard(cardId: number): langningchen.AnkiCard;
    static getNextLabels(cardId: number): string[];
    static getStudiedToday(): string;
    static renderCardHtml(html: string): string;
    static getCardHistory(cardId: number): langningchen.AnkiReviewLog[];
    static getDeckPresets(): langningchen.AnkiDeckPresetEntry[];
    static setDeckCollapsed(deckId: number, collapsed: number): boolean;
    static unburyDeck(deckId: number): number;
    static rebuildFilteredDeck(deckId: number): number;
    static emptyFilteredDeck(deckId: number): number;
    static customStudyLimit(deckId: number, newDelta: number, reviewDelta: number): boolean;
    static customStudyCreate(deckId: number, searchExtra: string, reschedule: number, order: number, limit: number): { deckId: number; count: number; name: string };
    static getDeckPreset(deckId: number): langningchen.AnkiDeckPreset;
    static setDeckPreset(deckId: number, presetJson: string): boolean;
    static setDeckLimits(deckId: number, newLimit: number, reviewLimit: number, newLimitToday: number, reviewLimitToday: number): boolean;
    static setDeckPresetId(deckId: number, presetId: number): boolean;
    static cloneDeckPreset(deckId: number, name: string): number;
    static trace(message: string): boolean;

    // 作答与卡片操作
    static answerCard(cardId: number, ease: 1 | 2 | 3 | 4, elapsedMs?: number): langningchen.AnkiAnswerResult;
    static undoLastAnswer(): boolean;
    static redoLastAnswer(): boolean;
    static suspendCard(cardId: number): boolean;
    static buryCard(cardId: number): boolean;

    // 同步状态与设置
    static isLoggedIn(): boolean;
    static hasUnsyncedReviews(): boolean;
    static getSyncSettings(): langningchen.AnkiSyncSettings;
    static getNewSteps(): string;
    static setNewSteps(steps: string): void;
    static getRelearnSteps(): string;
    static setRelearnSteps(steps: string): void;
    static getDesiredRetention(): number;
    static setDesiredRetention(retention: number): void;
    static getTimerMaxSeconds(): number;
    static setTimerMaxSeconds(seconds: number): number;
    static storageGet(key: string): string;
    static storageSet(key: string, value: string): boolean;

    // 同步（异步，成功 resolve true，失败 reject）
    static syncLogin(url: string, email: string, password: string): Promise<boolean>;
    static syncNormal(): Promise<boolean>;
    static syncFull(): Promise<boolean>;
    static syncForceDownload(): Promise<boolean>;
    static syncUpload(): Promise<boolean>;
}


export declare class IME {
    static initialize(): Promise<void>;
    static getCandidates(rawPinyin: string): langningchen.Candidate[];
    static updateWordFrequency(pinyin: langningchen.Pinyin, hanZi: string): void;
    static splitPinyin(rawPinyin: string): langningchen.Pinyin;
}

export declare class Brightness {
    static getState(): {
        ok: boolean;
        current: number;
        max: number;
        path: string;
        error: string;
    };
    static setBrightness(value: number): {
        ok: boolean;
        value: number;
        max: number;
        path: string;
        error: string;
    };
    static holdBrightness(value: number): {
        ok: boolean;
        value: number;
        max: number;
        path: string;
        error: string;
    };
    static releaseBrightness(): { ok: boolean; error: string };
}

export declare class ScanInput {
    static initialize(): Promise<void>;
    static deinitialize(): Promise<void>;
    // 主动触发扫描（复用笔自带的本地 OCR）
    static start(continuous?: boolean): Promise<boolean>;
    static stop(): Promise<boolean>;
    // 当前环境是否支持（YOCRManager 能否取到）
    static available(): Promise<boolean>;
    // 立即读取最近一次识别结果，不等待
    static currentText(): Promise<string>;
    static imagePath(): Promise<string>;
    static on(event: 'scan_input', callback: (data: string) => void): void;
}

export declare class AudioTest {
    static startRecord(): langningchen.AudioTestState;
    static stopRecord(): langningchen.AudioTestState;
    static getState(): langningchen.AudioTestState;
    // 把 /tmp/audio_test.wav 上传到设备本地配置的 WebHook 地址。
    static uploadRecording(): Promise<langningchen.AudioTestUploadResult>;
}

export declare class Gatekeeper {
    // 读取设备本地密钥并向路由器 GateKeeper 登录（加入白名单）。
    static login(): Promise<langningchen.GatekeeperResult>;
    // slug: powerhp | dell7060 | nas；action: status | wake_once | shutdown
    static action(slug: string, action: string): Promise<langningchen.GatekeeperResult>;
}

export declare class Speech {
    // 识别最近一次录音（默认 /tmp/audio_test.wav，可传可选路径）。
    static recognize(path?: string): Promise<langningchen.SpeechResult>;
    // 流式识别：startStream 同步返回 {ok} / {ok:false,error}。
    static startStream(): { ok: boolean; error?: string };
    static stopStream(): langningchen.SpeechStreamState;
    static cancelStream(): langningchen.SpeechStreamState;
    static getStreamState(): langningchen.SpeechStreamState;
}
