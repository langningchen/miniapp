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

export enum ROLE {
    ROLE_USER = 0,
    ROLE_ASSISTANT = 1,
    ROLE_SYSTEM = 2
}

export enum STOP_REASON {
    STOP_REASON_DONE = 0,
    STOP_REASON_STOP = 1,
    STOP_REASON_LENGTH = 2,
    STOP_REASON_ERROR = 3,
    STOP_REASON_CONTENT_FILTER = 4,
    STOP_REASON_USER_STOPPED = 5,
    STOP_REASON_NONE = 6
}

export interface ConversationNode {
    id: string;
    role: ROLE;
    // content 是正文，reasoning 是模型返回的思考过程，界面分区展示。
    content: string;
    reasoning: string;
    // 服务端工具调用记录（JSON 数组字符串），如联网搜索。
    toolCalls: string;
    // 参考来源 JSON 数组：[{title, url}]
    citations: string;
    // 本轮用量与费用（JSON 对象字符串），由原生层 Usage::Cost 生成。
    // 历史消息重进后仍能看到当时的 token 与花费。
    usage: string;
    parentId: string;
    childIds: string[];
    timestamp: string;
    stopReason: STOP_REASON;
}

// 一轮请求的用量与费用。字段与原生 Usage::Cost::toJson 一一对应。
export interface UsageInfo {
    inputTokens: number;
    cacheReadTokens: number;
    cacheCreationTokens: number;
    outputTokens: number;
    toolSearch: number;
    toolFetch: number;
    ttftMs: number;
    totalMs: number;
    outputChars: number;
    tps: number;
    inputCost: number;
    cacheReadCost: number;
    outputCost: number;
    totalCost: number;
}

// 内置工具 ask_user 的提问载荷。
export interface AskUserOption {
    label: string;
    value: string;
    description: string;
}

export interface AskUserRequest {
    toolUseId: string;
    question: string;
    options: AskUserOption[];
    allowFreeInput: boolean;
    multi: boolean;
    placeholder: string;
}

// 非交互客户端工具的调用（原生层通过 ai_client_tool 推送）。
export interface ClientToolRequest {
    toolUseId: string;
    name: string;
    input: Record<string, unknown>;
}

// 执行结果。原生层把它拼成 tool_result 后继续请求模型。
export interface ClientToolResult {
    toolUseId: string;
    content: string;
    isError: boolean;
}

export enum STREAM_CHANNEL {
    STREAM_CHANNEL_REASONING = 0,
    STREAM_CHANNEL_CONTENT = 1,
}

export interface ConversationInfo {
    id: string;
    title: string;
    createdAt: number;
    updatedAt: number;
}


// 思考等级，与原生侧 thinkingEffort 编码一致。
export enum THINKING_EFFORT {
    THINKING_OFF = 0,
    THINKING_LOW = 1,
    THINKING_HIGH = 2,
    THINKING_MAX = 3,
}

// 接口协议。由用户手动选择，不做自动探测。
//   CHAT = chat/completions，工具调用集中在流末尾
//   MESSAGES = Anthropic 兼容，工具与思考交错下发，可实时显示
export enum API_PROTOCOL {
    PROTOCOL_CHAT = 0,
    PROTOCOL_MESSAGES = 1,
}

export interface SettingsResponse {
    apiKey: string;
    baseUrl: string;
    modelName: string;
    maxTokens: number;
    temperature: number;
    topP: number;
    systemPrompt: string;
    webSearchEnabled: boolean;
    injectTime: boolean;
    thinkingEffort: number;
    protocol: number;
    // 是否允许模型调用内置工具 ask_user
    askUserEnabled: boolean;
}

// 服务端工具调用的种类，与原生侧 ToolMark 一一对应。
export enum TOOL_MARK {
    TOOL_MARK_SEARCH = 0,
    TOOL_MARK_OPEN = 1,
    TOOL_MARK_READ = 2,
    TOOL_MARK_RUN = 3,
    TOOL_MARK_OTHER = 4,
}

export interface Citation {
    title: string;
    url: string;
}

export interface ToolCall {
    step: number;
    mark: TOOL_MARK;
    title: string;
    url: string;
    done: boolean;
    sources: number;
    // 到达顺序号：界面据此排列，不依赖字数偏移。
    order: number;
    // 该调用发生时已累积的推理字数（仅作参考，思考可能被截断）。
    reasoningAt: number;
}


export type Pinyin = string[]
export interface Candidate {
    pinyin: Pinyin;
    hanZi: string;
    freq: number;
    // 该候选由「键盘误触纠错」得到，不是原样匹配的结果。
    // 界面加个标记，避免用户以为输入法认得自己打错的字。
    corrected?: boolean;
}


// ── Anki 背诵 ────────────────────────────────────────────────────
// 与 jsapi 原生 Anki 模块的返回值一一对应（同步调用，失败抛异常）。

export interface AnkiDeck {
    id: number;
    // 当前层级名，按 depth 缩进显示
    name: string;
    depth: number;
    newCount: number;
    learnCount: number;
    reviewCount: number;
    buriedCount?: number;
    newTotal?: number;
    learnTotal?: number;
    reviewTotal?: number;
    total?: number;
    doneToday?: number;
    suspended?: number;
    presetName?: string;
    unseen?: number;
    unseenLater?: number;
    learningNow?: number;
    learningLaterToday?: number;
    learningFuture?: number;
    learningLater?: number;
    learningCard?: number;
    reviewDue?: number;
    reviewLater?: number;
    reviewedToday?: number;
    repeatedToday?: number;
    repeated?: number;
    dueTomorrow?: number;
    mature?: number;
    young?: number;
    notes?: number;
    todayCount?: number;
    cells?: any[];
    nameColor?: string;
    collapsed?: boolean;
    filtered?: boolean;
    hasChildren?: boolean;
}

export interface AnkiDueCount {
    new: number;
    learn: number;
    review: number;
}

export interface AnkiCard {
    id: number;
    // 0 新卡 / 1 学习 / 2 复习
    cardType: number;
    deckName: string;
    // HTML，界面用 Anki.renderCardHtml 转成纯文本显示
    question: string;
    answer: string;
    css: string;
    reps: number;
    lapses: number;
    interval: number;
    due: number;
    queue: number;
    fsrsStability?: number;
    fsrsDifficulty?: number;
    desiredRetention?: number;
    retrievability?: number;
    noteId?: number;
    deckId?: number;
    ord?: number;
    addedTime?: number;
    fullDeckName?: string;
    presetName?: string;
    noteType?: string;
    position?: number;
    customData?: string;
    firstReviewTime?: number;
    latestReviewTime?: number;
    reviewLogCount?: number;
    totalTimeMs?: number;
    averageTimeMs?: number;
    daysElapsed?: number;
    tags: string;
    newCount?: number;
    learnCount?: number;
    reviewCount?: number;
}

export interface AnkiAnswerResult {
    card_id: number;
    ease: number;
    next_ivl_days: number;
    next_text: string;
    nextReviewText: string;
    retrievability: number;
}

export interface AnkiReviewLog {
    time: number;
    timeText: string;
    ease: number;
    ivl: number;
    lastIvl: number;
    factor: number;
    timeTaken: number;
    type: number;
}

export interface AnkiDeckPreset {
    id: number;
    name: string;
    newPerDay: number;
    reviewsPerDay: number;
    learnSteps: string;
    relearnSteps: string;
    desiredRetention: number;
    maximumInterval: number;
    graduatingGood: number;
    graduatingEasy: number;
    minimumLapseInterval: number;
    easyMultiplier: number;
    hardMultiplier: number;
    intervalMultiplier: number;
    newLimit: number;
    reviewLimit: number;
    newLimitToday: number;
    reviewLimitToday: number;
}

export interface AnkiDeckPresetEntry {
    id: number;
    name: string;
}

export interface AnkiSyncSettings {
    url: string;
    email: string;
    password: string;
}

export interface AudioTestState {
    ok: boolean;
    recording: boolean;
    uploading: boolean;
    hasFile: boolean;
    fileSize: number;
    durationMs: number;
    path: string;
    error: string;
}

export interface AudioTestUploadResult {
    ok: boolean;
    status: number;
    response: string;
}

export interface GatekeeperResult {
    ok: boolean;
    online?: boolean;
}

export interface SpeechResult {
    ok: boolean;
    text: string;
}

export interface SpeechStreamState {
    ok: boolean;
    recording: boolean;
    recognizing: boolean;
    done: boolean;
    partialText: string;
    finalText: string;
    error: string;
}
