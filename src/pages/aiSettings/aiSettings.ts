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
import { API_PROTOCOL, SettingsResponse, THINKING_EFFORT } from '../../@types/langningchen';
import { showError, showSuccess } from '../../components/ToastMessage';
import { hideLoading, showLoading } from '../../components/Loading';
import {
    ensureAI, getSettings, saveSettings, normalizeError, withAI,
} from '../../services/aiService';
import { editField, textField } from '../../services/fieldEditor';


export type aiSettingsOptions = {};

type SettingsData = {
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
    // 是否允许模型调用内置工具 ask_user（提问并给选项）
    askUserEnabled: boolean;
};

// 与 DeepSeek 官方一致（经实际请求验证，见 jsapi/src/AI/ParameterRange.hpp）：
//   temperature ∈ [0, 2]，top_p ∈ (0, 1]，max_tokens ∈ [1, 393216]
// 留空（0 / 负数）表示不发送该字段，使用服务端默认值。
export const PARAM_LIMITS = {
    temperature: { min: 0, max: 2, label: '温度' },
    topP: { min: 0.01, max: 1, label: 'TopP' },
    maxTokens: { min: 1, max: 393216, label: '最大长度' },
};

// 空值友好：留空即“默认”，返回 0 作为哨兵。
function parseOptionalNumber(text: string): number {
    const trimmed = (text || '').trim();
    if (!trimmed) return 0;
    const parsed = Number(trimmed);
    return Number.isFinite(parsed) ? parsed : 0;
}

/**
 * 数字字段的编辑规格。
 *
 * 留空是合法输入：表示“不传这个参数，用服务端默认”。
 * 因此 format 把 0 显示成空串，parse 把空串还原成 0，
 * validate 对空串直接放行——这三处必须一致，
 * 否则用户永远填不出空白状态。
 */
function optionalNumberField(
    key: keyof SettingsData & string,
    limits: { min: number, max: number, label: string },
    integer: boolean,
    allowZero: boolean,
) {
    return {
        key,
        numeric: true,
        format: (value: any) => {
            const num = Number(value);
            if (!Number.isFinite(num)) return '';
            // allowZero 为假时（如 top_p 不接受 0），0 也视为“留空”
            if (num === 0 && !allowZero) return '';
            if (num === 0) return '0';
            return String(num);
        },
        parse: (text: string) => {
            const trimmed = (text || '').trim();
            if (!trimmed) return 0;   // 空 = 0 = 不发送
            const parsed = Number(trimmed);
            return Number.isFinite(parsed) ? parsed : 0;
        },
        validate: (text: string) => {
            const trimmed = (text || '').trim();
            // 留空合法，直接放行
            if (!trimmed) return undefined;
            const parsed = Number(trimmed);
            if (!Number.isFinite(parsed)) return '请输入数字';
            if (integer && !/^\d+$/.test(trimmed)) return '请输入整数';
            // 填 0 一律当作“留空用默认”：用户想表达“不设置”，
            // 而不是想传一个非法的 0。直接放行，由 parse() 归零后不发送。
            if (parsed === 0) return undefined;
            if (parsed < 0) return `${limits.label}不能为负数`;
            if (parsed < limits.min) return `${limits.label}需不小于 ${limits.min}`;
            if (parsed > limits.max) return `${limits.label}需不超过 ${limits.max}`;
            return undefined;
        },
    };
}

const FIELDS = {
    apiKey: textField<SettingsData>('apiKey'),
    baseUrl: textField<SettingsData>('baseUrl', (text) => (text.trim() && !text.endsWith('/') ? text + '/' : text)),
    // 温度允许 0（官方闭区间），所以 allowZero 为真
    temperature: optionalNumberField('temperature', PARAM_LIMITS.temperature, false, true),
    // top_p 是开区间 (0,1]，0 非法，填 0 等同留空
    topP: optionalNumberField('topP', PARAM_LIMITS.topP, false, false),
    maxTokens: optionalNumberField('maxTokens', PARAM_LIMITS.maxTokens, true, false),
    systemPrompt: textField<SettingsData>('systemPrompt'),
};

// 思考等级用循环切换，避免在窄屏上铺开四个按钮。
const EFFORT_ORDER = [
    THINKING_EFFORT.THINKING_OFF,
    THINKING_EFFORT.THINKING_LOW,
    THINKING_EFFORT.THINKING_HIGH,
    THINKING_EFFORT.THINKING_MAX,
];
const EFFORT_LABEL: Record<number, string> = {
    [THINKING_EFFORT.THINKING_OFF]: '关闭',
    [THINKING_EFFORT.THINKING_LOW]: '低',
    [THINKING_EFFORT.THINKING_HIGH]: '高',
    [THINKING_EFFORT.THINKING_MAX]: '最高',
};

const aiSettings = defineComponent({
    data() {
        return {
            $page: {} as FalconPage<aiSettingsOptions>,

            apiKey: '',
            baseUrl: '',
            modelName: '',

            maxTokens: 0,
            temperature: 0,
            topP: 0,
            systemPrompt: '',
            webSearchEnabled: true,
            injectTime: true,
            askUserEnabled: true,
            thinkingEffort: THINKING_EFFORT.THINKING_HIGH,
            protocol: API_PROTOCOL.PROTOCOL_MESSAGES,

            shownOnce: false,
            userBalance: 0.0,
            availableModels: [] as string[],
            balanceUnavailable: false,
            maskedApiKey: '',
        };
    },

    created() {
        // 从软键盘等子页面返回时也重新拉一次，避免显示过期余额。
        this.$page.on('show', this.onPageShow);
    },
    destroyed() {
        this.$page.off('show', this.onPageShow);
    },

    mounted() {
        if (!withAI(() => true, 'AI 初始化失败')) return;
        this.loadSettings();
        this.refreshBalance();
        this.refreshModels();
    },

    methods: {
        onPageShow() {
            // 首次显示由 mounted 负责，这里只在返回时补刷，避免重复请求。
            if (!this.shownOnce) {
                this.shownOnce = true;
                return;
            }
            this.refreshBalance();
        },

        loadSettings() {
            const settings = getSettings();
            if (!settings) return;
            this.applySettings(settings);
        },

        applySettings(settings: SettingsResponse) {
            this.apiKey = settings.apiKey || '';
            this.maskedApiKey = this.apiKey ? this.apiKey.replace(/./g, '*') : '';
            this.baseUrl = settings.baseUrl || '';
            this.modelName = settings.modelName || '';
            this.temperature = Number(settings.temperature) || 0;
            this.topP = Number(settings.topP) || 0;
            this.maxTokens = Number(settings.maxTokens) || 0;
            this.systemPrompt = settings.systemPrompt || '';
            this.webSearchEnabled = settings.webSearchEnabled !== false;
            this.injectTime = settings.injectTime !== false;
            this.askUserEnabled = settings.askUserEnabled !== false;
            this.thinkingEffort = Number(settings.thinkingEffort);
            if (!Number.isFinite(this.thinkingEffort)) this.thinkingEffort = THINKING_EFFORT.THINKING_HIGH;
            this.protocol = Number(settings.protocol);
            if (!Number.isFinite(this.protocol)) this.protocol = API_PROTOCOL.PROTOCOL_MESSAGES;
            this.$forceUpdate();
        },

        refreshBalance() {
            this.userBalance = 0.0;
            this.balanceUnavailable = false;
            showLoading();
            ensureAI();
            AI.getUserBalance()
                .then((balance: number) => {
                    this.userBalance = Number(balance) || 0;
                    this.balanceUnavailable = this.userBalance <= 0;
                })
                .catch((e: unknown) => {
                    this.balanceUnavailable = true;
                    showError(normalizeError(e, '获取余额失败'));
                })
                .finally(() => hideLoading());
        },

        refreshModels() {
            this.availableModels = [];
            showLoading();
            ensureAI();
            AI.getModels()
                .then((models: string[]) => {
                    this.availableModels = models || [];
                    this.$forceUpdate();
                })
                .catch((e: unknown) => {
                    showError(normalizeError(e, '获取模型列表失败'));
                })
                .finally(() => hideLoading());
        },

        selectModel(model: string) {
            this.modelName = model;
            this.$forceUpdate();
        },

        toggleWebSearch() {
            this.webSearchEnabled = !this.webSearchEnabled;
            this.$forceUpdate();
        },

        toggleInjectTime() {
            this.injectTime = !this.injectTime;
            this.$forceUpdate();
        },

        toggleAskUser() {
            // 内置工具 ask_user：关掉后模型不再主动提问，
            // 一律一次性作答。原生层只在 Messages 协议下声明该工具。
            this.askUserEnabled = !this.askUserEnabled;
            this.$forceUpdate();
        },

        // 协议二选一：Messages 能实时显示检索过程，Chat 兼容性更好。
        toggleProtocol() {
            this.protocol = this.protocol === API_PROTOCOL.PROTOCOL_MESSAGES
                ? API_PROTOCOL.PROTOCOL_CHAT
                : API_PROTOCOL.PROTOCOL_MESSAGES;
            this.$forceUpdate();
        },

        protocolLabel(): string {
            return this.protocol === API_PROTOCOL.PROTOCOL_MESSAGES ? 'Messages' : 'Chat';
        },

        cycleEffort() {
            const index = EFFORT_ORDER.indexOf(this.thinkingEffort);
            this.thinkingEffort = EFFORT_ORDER[(index + 1) % EFFORT_ORDER.length];
            this.$forceUpdate();
        },

        effortLabel(): string {
            return EFFORT_LABEL[this.thinkingEffort] || '高';
        },

        // 留空字段在界面上显示为“默认”
        displayOptional(value: number, digits: number): string {
            if (!(value > 0)) return '默认';
            return digits > 0 ? value.toFixed(digits) : String(value);
        },

        saveSettings() {
            const saved = saveSettings({
                apiKey: this.apiKey,
                baseUrl: this.baseUrl,
                modelName: this.modelName,
                maxTokens: this.maxTokens,
                temperature: this.temperature,
                topP: this.topP,
                systemPrompt: this.systemPrompt,
                webSearchEnabled: this.webSearchEnabled,
                injectTime: this.injectTime,
                thinkingEffort: this.thinkingEffort,
                protocol: this.protocol,
                askUserEnabled: this.askUserEnabled,
            });
            if (saved) showSuccess('已保存');
        },

        edit(field: keyof typeof FIELDS) {
            // 防御：字段表里没有的键直接忽略，避免把 undefined 当规格传下去
            const spec = FIELDS[field];
            if (!spec) return;
            editField<SettingsData>(this as any, spec);
        },
    }
});

export default aiSettings;
