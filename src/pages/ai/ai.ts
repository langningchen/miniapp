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
import { AI, ScanInput } from 'langningchen';
import { ROLE, ConversationNode, STOP_REASON } from '../../@types/langningchen';
import { showError } from '../../components/ToastMessage';
import { hideLoading, showLoading } from '../../components/Loading';
import { openSoftKeyboard } from '../../utils/softKeyboardUtils';
import { ensureAI, getMessagePath, normalizeError } from '../../services/aiService';
import { Citation, TOOL_MARK, ToolCall } from '../../@types/langningchen';
import { describeToolCall, parseCitations, parseToolCalls, truncate } from '../../utils/toolCallFormat';
import { describeUsage, parseUsage } from '../../utils/usageFormat';
import { AskUserRequest, ClientToolRequest, ClientToolResult } from '../../@types/langningchen';
import { executeClientTool } from '../../utils/clientTools';
import { getViewportWidth } from '../../utils/viewport';


export type aiOptions = {};

// 流式状态收敛成一个对象：正文、思考、占位节点三者总是同步变化。
type StreamState = {
    content: string;
    reasoning: string;
    nodeId: string;
    // 本次生成中已发生的工具调用，按 step 合并。
    tools: ToolCall[];
};

// 单次渲染的字数上限：正文与思考分开计算，展开后不再截断。
const CONTENT_CHUNK = 1200;
// 思考区折叠阈值：比正文更短。
// 思考是过程信息，用户多数只看开头几行，
// 默认渲染太长会白占 e-ink 的排版时间，也把小屏上的正文挤下去。
const REASONING_CHUNK = 400;
// 单轮里自动工具的续答次数上限。防止模型来回调用同一个工具把
// 界面卡在无限循环里；超过后直接把错误结果回给它，让模型收尾。
const MAX_TOOL_ROUNDS = 4;

const emptyStream = (): StreamState => ({ content: '', reasoning: '', nodeId: '', tools: [] });

const ai = defineComponent({
    data() {
        return {
            $page: {} as FalconPage<aiOptions>,
            aiReady: false,
            // 当前对话 id：页面从历史页切到其他对话后，清理旧对话的界面状态。
            conversationId: '',
            currentInput: '',
            stream: emptyStream(),
            pendingStream: false,
            flushTimer: null as ReturnType<typeof setInterval> | null,
            isStreaming: false,
            storedMessages: [] as ConversationNode[],
            expandedThinking: {} as Record<string, boolean>,
            // 超长内容默认截断，点开后加入这里的 id 集合
            expandedContent: {} as Record<string, boolean>,
            // 参考来源默认收起：绝大多数时候用不到
            expandedCitations: {} as Record<string, boolean>,
            jumpToMessageId: '',
            // 只渲染最近这么多轮，更早的按需展开，避免长对话一次性布局卡顿。
            visibleTurns: 6,
            // 设备支持本地 OCR 时才显示扫描键
            scanAvailable: false,
            // 扫描去重基准：记录上一次收到的整体文本
            scanBase: '',
            // thinkingFlow 的缓存：模板每帧都会调它，重算代价很大。
            // 以「节点 id + 内容长度 + 工具数」为键，内容没变就复用结果。
            flowCache: {} as Record<string, { key: string, flow: Array<{ kind: string, text: string, mark?: number }> }>,
            // 当前待回答的内置工具提问；null 表示没有。
            askUser: null as AskUserRequest | null,
            // 是否正在通过底部输入框自由回答当前提问；默认否，
            // 此时发送的新文本会作为忽略提问后的新消息。
            askAnswerMode: false,
            // 已选中的选项值（多选时是一组）。
            askUserSelected: [] as string[],
            // 本轮里模型发起、等待客户端执行的非交互工具。
            // 事件可能在流式期间到达，必须等 generateResponse 结束再执行，
            // 否则会在原生请求仍在跑的时候改历史。
            pendingToolCalls: [] as ClientToolRequest[],
            // 执行完但还没回传的结果（例如同一轮里还有 ask_user 在等用户）。
            pendingToolResults: [] as ClientToolResult[],
            // 本轮已经自动续答了几次。
            toolRounds: 0,
        };
    },

    created() {
        this.$page.on('show', this.onPageShow);
    },
    destroyed() {
        this.$page.off('show', this.onPageShow);
        if (this.flushTimer !== null) {
            clearInterval(this.flushTimer);
            this.flushTimer = null;
        }
    },

    mounted() {
        try {
            ensureAI();
            this.aiReady = true;
            this.conversationId = AI.getCurrentConversationId();
        } catch (e) {
            showError(normalizeError(e, 'AI 初始化失败'));
            return;
        }

        this.refreshMessages();
        this.probeScan();

        // 两个频道分开接收：思考增量走 reasoning，正文增量走 content。
        AI.on('ai_stream', (data: string) => {
            this.attachStreamingNode();
            this.stream.content += data;
            this.pendingStream = true;
        });
        AI.on('ai_reasoning_stream', (data: string) => {
            this.attachStreamingNode();
            this.stream.reasoning += data;
            this.pendingStream = true;
        });

        // 工具调用：同一 step 多次上报时覆盖成最新状态，不新增行。
        // 走和持久化相同的归一化路径，保证 reasoningAt 等字段一定有值。
        AI.on('ai_tool_stream', (data: string) => {
            try {
                this.attachStreamingNode();
                const incoming = parseToolCalls('[' + data + ']')[0];
                if (!incoming) return;
                const index = this.stream.tools.findIndex((item) => item.step === incoming.step);
                if (index === -1) this.stream.tools = [...this.stream.tools, incoming];
                else this.stream.tools = this.stream.tools.map((item, i) => (i === index ? incoming : item));
                this.pendingStream = true;
            } catch {
                // 单条格式异常不影响整段生成
            }
        });

        // 内置工具 ask_user：模型发来一个待回答的问题，
        // 界面弹出选项面板；用户选完后通过 submitAskUser 回传。
        AI.on('ai_ask_user', (data: string) => {
            try {
                this.attachStreamingNode();
                const request = JSON.parse(data);
                if (!request || typeof request !== 'object' || !request.toolUseId) return;
                this.askUser = {
                    toolUseId: request.toolUseId,
                    question: request.question || '',
                    options: Array.isArray(request.options) ? request.options : [],
                    allowFreeInput: request.allowFreeInput !== false,
                    multi: request.multi === true,
                    placeholder: request.placeholder || '',
                };
                this.askUserSelected = [];
                this.askAnswerMode = false;
                this.pendingStream = true;
                // 面板在滚动区末尾，自动滚到底否则小屏上根本看不见它。
                this.scrollToAskPanel();
            } catch {
                // 单个载荷异常不影响整段生成
            }
        });

        // 非交互客户端工具（count_text 等）：先排队，等本轮流结束再执行。
        // 在流中途调用 submitToolResults 会与仍在进行的原生请求并发改历史。
        AI.on('ai_client_tool', (data: string) => {
            try {
                const request = JSON.parse(data);
                if (!request || typeof request !== 'object') return;
                if (!request.toolUseId || !request.name) return;
                this.pendingToolCalls = [...this.pendingToolCalls, {
                    toolUseId: String(request.toolUseId),
                    name: String(request.name),
                    input: request.input && typeof request.input === 'object' ? request.input : {},
                }];
            } catch {
                // 单个载荷异常不影响整段生成
            }
        });

        // e-ink 刷新慢：增量合并成固定节奏的重绘，避免每个 token 刷一次屏。
        this.flushTimer = setInterval(() => {
            if (!this.pendingStream) return;
            this.pendingStream = false;
            this.$forceUpdate();
        }, 250);

        $falcon.on<string>('jump', this.jumpHandler);
    },

    computed: {
        // 助手 Markdown 气泡的确定宽度：560 宽时 400，更宽时增加同样差值（640 → 480）。
        markdownWidth(): number {
            return Math.max(200, getViewportWidth() - 160);
        },
        // 560 宽时返回 0，让 Markdown 渲染沿用原来的表格可用宽度 520。
        // 更宽时表格列宽按气泡内宽重新分配，避免仍按 520 溢出。
        markdownTableWidth(): number {
            return getViewportWidth() > 560 ? this.markdownWidth : 0;
        },
        // 纯函数：绝不修改 this.storedMessages，避免 Vue 变更检测陷入循环。
        messages(): ConversationNode[] {
            let list = this.visibleWindow();
            if (this.jumpToMessageId) {
                const index = list.findIndex((m) => m.id === this.jumpToMessageId);
                if (index !== -1) list = list.slice(index);
            }
            if (!this.isStreaming) return list;
            if (!this.stream.content && !this.stream.reasoning && !this.stream.tools.length) return list;

            const last = list[list.length - 1];
            if (last && last.role === ROLE.ROLE_ASSISTANT) {
                // 原生层已在首包时建好节点，这里只覆盖显示用的副本。
                return [...list.slice(0, -1), {
                    ...last,
                    content: this.stream.content,
                    reasoning: this.stream.reasoning,
                    toolCalls: this.stream.tools.length ? JSON.stringify(this.stream.tools) : last.toolCalls,
                }];
            }

            return [...list, {
                id: this.stream.nodeId || 'streaming-placeholder',
                role: ROLE.ROLE_ASSISTANT,
                content: this.stream.content,
                reasoning: this.stream.reasoning,
                toolCalls: this.stream.tools.length ? JSON.stringify(this.stream.tools) : '',
                parentId: last ? last.id : '',
                childIds: [],
                timestamp: String(Date.now()),
                stopReason: STOP_REASON.STOP_REASON_NONE,
            }];
        },
        canSendMessage(): boolean {
            return this.aiReady && !this.isStreaming && this.currentInput.trim().length > 0;
        },
        composerPlaceholder(): string {
            if (!this.askUser) return '点击输入…';
            return this.askAnswerMode ? '输入回答…' : '输入新消息…';
        },
        // 还有更早的消息没显示时，界面给出“加载更早”的入口。
        hiddenCountText(): number {
            return Math.max(0, this.storedMessages.length - this.visibleWindow().length);
        },
    },

    methods: {
        /**
         * 只保留最近 visibleTurns 轮（一轮 = 一条用户消息 + 其后内容）。
         * 长对话里全量渲染会让 Weex 布局时间线性增长，滚动明显掉帧。
         */
        visibleWindow(): ConversationNode[] {
            const all = this.storedMessages;
            if (this.visibleTurns <= 0) return all;

            // 从尾部往前数用户消息，数够 visibleTurns 条就停。
            let seen = 0;
            let start = 0;
            for (let i = all.length - 1; i >= 0; i--) {
                if (all[i].role === ROLE.ROLE_USER) {
                    seen++;
                    if (seen === this.visibleTurns) {
                        start = i;
                        break;
                    }
                }
            }
            return start > 0 ? all.slice(start) : all;
        },

        loadEarlier() {
            this.visibleTurns += 6;
            this.$forceUpdate();
        },

        onPageShow() {
            let currentId = '';
            try {
                currentId = AI.getCurrentConversationId();
            } catch {
                // 读取失败时只刷新消息，不影响当前界面
            }
            if (currentId && currentId !== this.conversationId) {
                this.conversationId = currentId;
                this.resetConversationState();
            } else if (currentId) {
                this.conversationId = currentId;
            }
            this.refreshMessages();
        },

        /** 切换/新建对话时清掉属于上一对话的临时界面状态。 */
        resetConversationState() {
            this.stream = emptyStream();
            this.pendingStream = false;
            this.isStreaming = false;
            this.askUser = null;
            this.askAnswerMode = false;
            this.askUserSelected = [];
            this.pendingToolCalls = [];
            this.pendingToolResults = [];
            this.toolRounds = 0;
            this.expandedThinking = {};
            this.expandedContent = {};
            this.expandedCitations = {};
            this.jumpToMessageId = '';
            this.visibleTurns = 6;
            this.flowCache = {};
            this.currentInput = '';
        },

        jumpHandler(e: { data: string }) {
            this.jumpToMessageId = e.data;
            this.$forceUpdate();
        },

        refreshMessages() {
            // 消息集合变化后旧缓存失效
            this.flowCache = {};
            try {
                this.storedMessages = getMessagePath();
            // 新消息进来时确保它落在可见窗口内。
            this.visibleTurns = Math.max(this.visibleTurns, 6);
            } catch (e) {
                showError(normalizeError(e, '获取消息失败'));
            }
        },

        /**
         * 流式首包到达时把原生层刚建好的 assistant 节点读进消息列表，
         * 让流式覆盖和折叠状态都使用真实的节点 id。
         * 否则首轮显示用占位 id，续答/收尾刷新后 id 变化，
         * expandedThinking 里记录的手动折叠状态会丢失并重新展开。
         */
        attachStreamingNode(): void {
            if (this.stream.nodeId) return;
            try {
                const path = getMessagePath();
                this.storedMessages = path;
                this.visibleTurns = Math.max(this.visibleTurns, 6);
                this.flowCache = {};
                const last = path[path.length - 1];
                if (last && last.role === ROLE.ROLE_ASSISTANT)
                    this.stream.nodeId = last.id;
            } catch {
                // 读取失败时保留占位显示，下一包再试
            }
        },

        /** 用最后一条 assistant 节点初始化流式状态（工具续答沿用同一节点）。 */
        seedStreamFromLast(): void {
            this.stream = emptyStream();
            const last = this.storedMessages[this.storedMessages.length - 1];
            if (!last || last.role !== ROLE.ROLE_ASSISTANT) return;
            this.stream = {
                content: last.content || '',
                reasoning: last.reasoning || '',
                nodeId: last.id,
                tools: parseToolCalls(last.toolCalls || ''),
            };
        },

        findMessage(messageId: string): ConversationNode | undefined {
            return this.messages.find((m) => m.id === messageId);
        },

        isThinkingExpanded(message: ConversationNode): boolean {
            const explicit = this.expandedThinking[message.id];
            if (explicit !== undefined) return explicit;
            // 生成中的当前助手消息默认展开以便观察检索与推理；历史消息默认收起。
            // 不再依据 content 是否为空判断：工具续答、正文开始流式时都保持展开，
            // 避免 count_text 往返或首字到达时折叠区突然收放造成界面跳动。
            if (!this.isStreaming) return false;
            const list = this.messages;
            const last = list[list.length - 1];
            return !!last && last.role === ROLE.ROLE_ASSISTANT && last.id === message.id;
        },

        toggleThinking(messageId: string) {
            const message = this.findMessage(messageId);
            if (!message) return;
            this.expandedThinking = {
                ...this.expandedThinking,
                [messageId]: !this.isThinkingExpanded(message),
            };
            this.$forceUpdate();
        },

        sendMessage(rawInput: string) {
            const text = (rawInput || '').trim();
            if (!this.aiReady || this.isStreaming || !text) return;

            this.currentInput = '';

            // 有待回答的问题时，只有用户明确点了“其他”才把输入当作回答；
            // 否则按忽略提问、直接发新消息处理，由原生层为未配对的
            // tool_use 补上“用户未作答”，不把新提示词误当成问题答案。
            if (this.askUser) {
                if (this.askAnswerMode) {
                    this.askAnswerMode = false;
                    this.submitAskUser(text);
                    return;
                }
                this.askUser = null;
                this.askUserSelected = [];
                this.askAnswerMode = false;
                this.pendingToolCalls = [];
                this.pendingToolResults = [];
                this.$forceUpdate();
            }

            // 新一轮：清掉上一轮可能残留的自动工具状态。
            this.askUser = null;
            this.pendingToolCalls = [];
            this.pendingToolResults = [];
            this.toolRounds = 0;
            this.stream = emptyStream();

            ensureAI();
            AI.addUserMessage(text)
                .then(() => {
                    this.refreshMessages();
                    this.$forceUpdate();
                    return this.generateResponse();
                })
                .catch((e: unknown) => showError(normalizeError(e, '发送失败')));
        },

        async generateResponse(continueExisting = false) {
            this.stream = emptyStream();
            if (continueExisting) this.seedStreamFromLast();
            this.isStreaming = true;
            try {
                // 自动客户端工具（count_text 等）的往返都在同一个生成过程中完成：
                // 全程保持 isStreaming=true，避免每轮结束先折叠再展开导致界面突然 Shift。
                while (true) {
                    await AI.generateResponse();
                    if (!this.pendingToolCalls.length) break;

                    const userText = this.lastUserText();
                    const calls = this.pendingToolCalls;
                    this.pendingToolCalls = [];
                    const results = calls.map((call) => executeClientTool(call, userText));

                    // 同一条 assistant 消息里还有 ask_user 等用户作答时，
                    // 先把自动工具结果存起来，用户提交回答时一起回传。
                    if (this.askUser) {
                        this.pendingToolResults = [...this.pendingToolResults, ...results];
                        break;
                    }
                    if (this.toolRounds >= MAX_TOOL_ROUNDS) {
                        showError('工具调用次数过多，已停止');
                        this.pendingToolResults = [];
                        break;
                    }
                    this.toolRounds++;

                    await AI.submitToolResults(results);
                    this.refreshMessages();
                    this.seedStreamFromLast();
                    this.$forceUpdate();
                }
            } catch (e) {
                // 流中途失败时，没来得及闭环的工具调用不要留到下一轮，
                // 否则会给已经不存在的 tool_use 回传结果。
                this.pendingToolCalls = [];
                this.pendingToolResults = [];
                showError(normalizeError(e, '生成失败'));
            } finally {
                this.isStreaming = false;
                this.stream = emptyStream();
                this.refreshMessages();
                this.$forceUpdate();
            }
        },

        /** 当前对话里最近一条用户消息，count_text 留空时统计它。 */
        lastUserText(): string {
            for (let index = this.storedMessages.length - 1; index >= 0; index--) {
                const message = this.storedMessages[index];
                if (message.role === ROLE.ROLE_USER)
                    return message.content || '';
            }
            return '';
        },

        stopGeneration() {
            if (!this.isStreaming) return;
            AI.stopGeneration();
        },

        loadSoftKeyboard() {
            if (this.isStreaming) return;
            openSoftKeyboard(
                () => this.currentInput,
                (value) => { this.currentInput = value; this.$forceUpdate(); }
            );
        },

        openSettings() {
            if (this.isStreaming) return;
            $falcon.navTo('aiSettings', {});
        },

        openHistory() {
            if (this.isStreaming) return;
            $falcon.navTo('aiHistory', {});
        },

        openMessageNavigation() {
            if (this.isStreaming) return;
            $falcon.navTo('aiNav', {});
        },

        regenerateMessage(messageId: string) {
            if (this.isStreaming) return;
            const message = this.findMessage(messageId);
            if (!message) return;
            this.askUser = null;
            this.pendingToolCalls = [];
            this.pendingToolResults = [];
            this.toolRounds = 0;
            try {
                AI.switchToNode(message.parentId);
                this.refreshMessages();
                this.generateResponse();
            } catch (e) {
                showError(normalizeError(e, '重试失败'));
            }
        },

        switchVariant(messageId: string, direction: number) {
            if (this.isStreaming) return;
            const message = this.findMessage(messageId);
            if (!message) return;
            const parent = this.findMessage(message.parentId);
            if (!parent) return;

            const index = parent.childIds.indexOf(messageId);
            const next = index + direction;
            if (index < 0 || next < 0 || next >= parent.childIds.length) return;

            try {
                // 顺着最新分支走到叶子，保持“对话末尾”语义。
                let target = parent.childIds[next];
                for (let guard = 0; guard < 1000; guard++) {
                    const children = AI.getChildNodes(target);
                    if (!children.length) break;
                    target = children[children.length - 1];
                }
                AI.switchToNode(target);
                this.refreshMessages();
                this.$forceUpdate();
            } catch (e) {
                showError(normalizeError(e, '切换消息失败'));
            }
        },

        canGoVariant(messageId: string, direction: number): boolean {
            if (this.isStreaming) return false;
            const message = this.findMessage(messageId);
            if (!message) return false;
            const parent = this.findMessage(message.parentId);
            if (!parent) return false;
            const index = parent.childIds.indexOf(messageId);
            if (index < 0) return false;
            return direction < 0 ? index > 0 : index < parent.childIds.length - 1;
        },

        editUserMessage(messageId: string) {
            if (this.isStreaming) return;
            const message = this.findMessage(messageId);
            if (!message) return;
            openSoftKeyboard(
                () => message.content,
                (text) => {
                    if (text.trim() === message.content.trim()) return;
                    try {
                        AI.switchToNode(message.parentId);
                        this.sendMessage(text);
                    } catch (e) {
                        showError(normalizeError(e, '编辑失败'));
                    }
                }
            );
        },

        /**
         * 探测扫描能力。YOCRManager 在部分机型/进程上取不到实例，
         * 取不到就隐藏扫描键，不干扰普通输入。
         */
        probeScan() {
            try {
                ScanInput.available()
                    .then((ok: boolean) => {
                        this.scanAvailable = ok === true;
                        this.$forceUpdate();
                    })
                    .catch(() => { this.scanAvailable = false; });
            } catch {
                this.scanAvailable = false;
            }
        },

        /**
         * 扫描输入：触发一次本地 OCR，把识别结果填进输入框。
         * 之前靠轮询 history.db 猜词条，现在直接读 OCR 结果，长句也能拿到。
         */
        /**
         * 扫描输入：触发本地 OCR，并把结果流式追加到输入框。
         *
         * OCR 是渐进式返回的（先半句、后整句），所以每轮只补新增部分，
         * 否则会出现「今天天气今天天气不错」这种重复。
         */
        scanInput() {
            if (this.isStreaming) return;
            try {
                ScanInput.start(true)
                    .then((ok: boolean) => {
                        if (!ok) {
                            showError('当前环境不支持扫描');
                            return;
                        }
                        // 持续读取，识别过程中界面就跟着长文字
                        const timer = setInterval(() => {
                            ScanInput.currentText()
                                .then((text: string) => {
                                    if (!text) return;
                                    const addition = this.scanIncrement(text);
                                    if (!addition) return;
                                    this.currentInput = (this.currentInput || '') + addition;
                                    this.$forceUpdate();
                                })
                                .catch(() => { });
                        }, 200);
                        // 3.5 秒后停止读取并结束扫描状态
                        setTimeout(() => {
                            clearInterval(timer);
                            ScanInput.stop().catch(() => { });
                        }, 3500);
                    })
                    .catch((e: unknown) => showError(normalizeError(e, '扫描失败')));
            } catch (e) {
                showError(normalizeError(e, '扫描失败'));
            }
        },

        /**
         * 工具行 bullet 的配色：按动作类型区分，
         * 让“搜索了”“打开了”“读了”一眼可辨，不必读完整行。
         */
        /**
         * 计算本次应该追加的文字。
         * OCR 每次返回的都是“目前为止的完整结果”，因此只取比上次多出的后缀，
         * 否则会拼出「今天天气今天天气不错」。
         */
        scanIncrement(text: string): string {
            const incoming = (text || '').replace(/\r/g, '');
            if (!incoming) return '';
            if (!this.scanBase) {
                this.scanBase = incoming;
                return incoming;
            }
            if (incoming === this.scanBase) return '';
            if (incoming.startsWith(this.scanBase)) {
                const addition = incoming.slice(this.scanBase.length);
                this.scanBase = incoming;
                return addition;
            }
            // 结果被整体替换（例如换了下一行），按新的重新记
            this.scanBase = incoming;
            return incoming;
        },

        toolDotClass(mark: number): string {
            switch (mark) {
                case TOOL_MARK.TOOL_MARK_SEARCH: return 'tool-dot-search';
                case TOOL_MARK.TOOL_MARK_OPEN: return 'tool-dot-open';
                case TOOL_MARK.TOOL_MARK_READ: return 'tool-dot-read';
                default: return 'tool-dot-other';
            }
        },

        // ── 参考来源（默认折叠）────────────────────────────────
        citationsOf(message: ConversationNode): Citation[] {
            return parseCitations(message.citations);
        },

        isCitationsExpanded(message: ConversationNode): boolean {
            return this.expandedCitations[message.id] === true;
        },

        toggleCitations(messageId: string) {
            this.expandedCitations = {
                ...this.expandedCitations,
                [messageId]: !this.expandedCitations[messageId],
            };
            this.$forceUpdate();
        },

        // ── 超长文本分页显示 ────────────────────────────────────
        // Weex 一次性排布几万字会明显卡顿，先渲染前 CONTENT_CHUNK 字，
        // 用户点“展开全文”再补上全部内容。Markdown 渲染也吃这个上限。
        displayedContent(message: ConversationNode): string {
            const text = message.content || '';
            if (this.expandedContent[message.id] || text.length <= CONTENT_CHUNK) return text;
            return text.slice(0, CONTENT_CHUNK);
        },

        /**
         * 正文超出折叠阈值时，末尾给一行居中小字用于展开/收起。
         * 展开后仍保留，方便一键收起（长回答滚动回去很费劲）。
         */
        tailToggleText(message: ConversationNode): string {
            const total = (message.content || '').length;
            if (total <= CONTENT_CHUNK) return '';
            return this.expandedContent[message.id]
                ? '收起'
                : `还有 ${total - CONTENT_CHUNK} 字未展开 · 点击展开`;
        },

        // 思考区的展开/收起，与正文用同一套居中小字
        reasoningToggleText(message: ConversationNode): string {
            const total = (message.reasoning || '').length;
            if (total <= REASONING_CHUNK) return '';
            return this.expandedContent['r-' + message.id] ? '收起' : `展开全部（${total} 字）`;
        },

        toggleReasoning(messageId: string) {
            this.expandedContent = {
                ...this.expandedContent,
                ['r-' + messageId]: !this.expandedContent['r-' + messageId],
            };
            this.$forceUpdate();
        },

        toggleContent(messageId: string) {
            this.expandedContent = {
                ...this.expandedContent,
                [messageId]: !this.expandedContent[messageId],
            };
            this.$forceUpdate();
        },

        isContentTruncated(message: ConversationNode): boolean {
            return !this.expandedContent[message.id] && (message.content || '').length > CONTENT_CHUNK;
        },

        expandContent(messageId: string) {
            this.expandedContent = { ...this.expandedContent, [messageId]: true };
            this.$forceUpdate();
        },

        displayedReasoning(message: ConversationNode): string {
            const text = message.reasoning || '';
            if (this.expandedContent['r-' + message.id] || text.length <= REASONING_CHUNK) return text;
            return text.slice(0, REASONING_CHUNK);
        },

        isReasoningTruncated(message: ConversationNode): boolean {
            return !this.expandedContent['r-' + message.id]
                && (message.reasoning || '').length > REASONING_CHUNK;
        },

        expandReasoning(messageId: string) {
            this.expandedContent = { ...this.expandedContent, ['r-' + messageId]: true };
            this.$forceUpdate();
        },

        // 工具调用：历史消息从存储的 JSON 解析，流式时用内存中的实时状态。
        toolCallsOf(message: ConversationNode): ToolCall[] {
            return parseToolCalls(message.toolCalls);
        },

        // 有思考或有工具调用，才需要这个折叠区。
        hasThinkingArea(message: ConversationNode): boolean {
            if (message.role !== ROLE.ROLE_ASSISTANT) return false;
            return !!(message.reasoning) || this.toolCallsOf(message).length > 0;
        },

        /**
         * 折叠状态下的一行摘要：把“搜了什么、看了几个页面”压缩成短句，
         * 让用户不展开也知道这一步干了什么。
         */
        // 底部操作行是否需要显示
        hasFooterActions(message: ConversationNode): boolean {
            return this.isContentTruncated(message) || this.citationsOf(message).length > 0;
        },

        // 标题栏右侧的计数：让“思考 X 字”这类信息始终可见，
        // 同时把整行做成点击区域，手指更容易命中。
        thinkingCountText(message: ConversationNode): string {
            const calls = this.toolCallsOf(message).length;
            const chars = (message.reasoning || '').length;
            const parts: string[] = [];
            if (calls > 0) parts.push(`${calls} 步`);
            if (chars > 0) parts.push(`${chars} 字`);
            return parts.join(' · ');
        },

        /**
         * 折叠标题。展开与折叠时必须完全一致：只用两类固定短词，
         * 不掺入“联网”“页面”这类会随展开状态改变内容的信息。
         */
        thinkingSummary(message: ConversationNode): string {
            const parts: string[] = [];
            const steps = this.toolCallsOf(message).length;
            if (steps > 0) parts.push('工具调用');
            if (message.reasoning) parts.push('思考');
            return parts.join(' · ') || '过程';
        },

        /**
         * 把思考文本和工具调用按发生顺序拼成交错的行序列，
         * 对齐 CmdPal 的 ReasoningTranscript：一条调用一行，不合并、不折叠计数。
         *
         * 用每条调用的 reasoningAt（发生时的推理字数）切成段落，
         * 没有该字段的旧数据统一放在最前面。
         */
        thinkingFlow(message: ConversationNode): Array<{ kind: string, text: string, mark?: number }> {
            // Weex 会在每次 $forceUpdate 时重新执行模板里的方法调用，
            // 流式刷新是 250ms 一次。这里用内容指纹做缓存，
            // 避免每帧都重新切分文本、重建数组（长回答下会直接卡死）。
            const callsRef = message.toolCalls || '';
            const cacheKey = `${(message.reasoning || '').length}|${(message.content || '').length}|`
                + `${callsRef}|${this.expandedContent[message.id] ? 1 : 0}`
                + `|${this.expandedContent['r-' + message.id] ? 1 : 0}`;
            const cached = this.flowCache[message.id];
            if (cached && cached.key === cacheKey) return cached.flow;

            const flow = this.buildThinkingFlow(message);
            // 缓存只保留最近若干条，避免长会话里无限增长
            const cache = this.flowCache;
            const keys = Object.keys(cache);
            if (keys.length > 30 && !cache[message.id]) {
                delete cache[keys[0]];
            }
            cache[message.id] = { key: cacheKey, flow };
            return flow;
        },

        buildThinkingFlow(message: ConversationNode): Array<{ kind: string, text: string, mark?: number }> {
            const fullReasoning = message.reasoning || '';
            const reasoning = this.displayedReasoning(message) || '';
            // 思考超过折叠阈值且未展开时，后半段推理被隐藏；
            // 落在被隐藏部分里的工具调用也要一起折叠，
            // 等用户点“展开全部”后再显示。
            const reasoningFolded = !this.expandedContent['r-' + message.id]
                && fullReasoning.length > REASONING_CHUNK;
            const calls = this.toolCallsOf(message);
            const flow: Array<{ kind: string, text: string, mark?: number }> = [];

            if (!calls.length) {
                if (reasoning) flow.push({ kind: 'text', text: reasoning });
                return flow;
            }
            // 有工具调用但推理为空（某些模型不返回 reasoning）：只列工具行。

            // 位置来自 reasoningAt（该调用发生时已产生的思考字数），
            // 原生层已按字符计数，与这里 slice() 的单位一致。
            // 同位置的多条按 order 保持到达顺序；旧数据缺字段时退回下标。
            const positioned = calls
                .map((call, index) => ({
                    call,
                    at: call.reasoningAt >= 0 ? call.reasoningAt : 0,
                    index,
                    seq: call.order >= 0 ? call.order : index,
                }))
                .sort((a, b) => (a.at - b.at) || (a.seq - b.seq) || (a.index - b.index));

            let cursor = 0;
            for (const item of positioned) {
                if (reasoningFolded && item.at >= reasoning.length) continue;
                // 位置可能超出已渲染部分（推理被截断或数据缺失），落在末尾即可。
                const cut = Math.min(reasoning.length, Math.max(item.at, cursor));
                if (cut > cursor) {
                    flow.push({ kind: 'text', text: reasoning.slice(cursor, cut) });
                    cursor = cut;
                }
                flow.push({ kind: 'tool', text: describeToolCall(item.call), mark: item.call.mark });
            }
            if (cursor < reasoning.length) flow.push({ kind: 'text', text: reasoning.slice(cursor) });
            return flow;
        },

        /**
         * 当轮的用量与费用说明，放在操作行最右侧。
         * 流式生成中还没有用量（服务端要到 message_delta 才给），
         * 这时返回空串，整行自动隐藏。
         */
        /**
         * 是否为「追问回答」节点。
         *
         * 判定条件：role 是用户，但带着 toolCalls。
         * 普通用户消息不带 toolCalls（那是 assistant 的工具行记录），
         * 只有 submitAskUser 写出来的节点才同时具备这两点。
         * 这样不必新增数据库列，历史记录重进后样式也一致。
         */
        isAskAnswer(message: ConversationNode): boolean {
            return message.role === ROLE.ROLE_USER && !!(message.toolCalls || '').trim();
        },

        usageText(message: ConversationNode): string {
            return describeUsage(parseUsage(message.usage));
        },

        // ── 内置工具 ask_user ──────────────────────────────────

        /**
         * 把追问面板滚动到可见位置。
         *
         * 面板在 scroller 内部，出现时如果不在视口内，用户会以为没反应。
         * Weex 的 scroller 只在挂载后才有 scrollToElement，
         * 因此延后一帧调用，并且整段用 try 包住——滚动失败绝不能让交互中断。
         */
        scrollToAskPanel(): void {
            const scroll = () => {
                try {
                    const scroller = (this.$refs as any).messageScroller;
                    const panel = (this.$refs as any).askPanel;
                    if (!scroller || !panel) return;
                    scroller.scrollToElement(panel, { offset: 0 });
                } catch {
                    // 滚动只是体验优化，失败时保持原位
                }
            };
            try {
                setTimeout(scroll, 120);
            } catch {
                // 忽略
            }
        },

        isAskSelected(value: string): boolean {
            return this.askUserSelected.indexOf(value) >= 0;
        },

        /**
         * 点选项：单选时替换，多选时切换。
         * 单选的“点第二次取消”没有意义，所以只做替换。
         */
        toggleAskOption(value: string): void {
            // 流还没结束就提交会和仍在跑的请求抢 currentNodeId，等一拍再点。
            if (!this.askUser || this.isStreaming) return;
            if (!this.askUser.multi) {
                this.askUserSelected = [value];
                this.submitAskUser();
                return;
            }
            const index = this.askUserSelected.indexOf(value);
            this.askUserSelected = index >= 0
                ? this.askUserSelected.filter((item) => item !== value)
                : [...this.askUserSelected, value];
            this.$forceUpdate();
        },

        /**
         * 提交对模型提问的回答。
         * 底部输入框只有在用户点了“其他”后才走这里（见 sendMessage）。
         */
        submitAskUser(freeText?: string): void {
            const request = this.askUser;
            if (!request || this.isStreaming) return;

            const values = this.askUserSelected.slice();
            // 同一条 assistant 消息里可能还调用了 count_text 等自动工具，
            // 它们的结果必须和本次回答一起回传，否则服务端数量对不上。
            const extraResults = this.pendingToolResults.slice();
            this.askUser = null;
            this.askUserSelected = [];
            this.askAnswerMode = false;
            this.pendingToolResults = [];
            this.pendingToolCalls = [];
            this.$forceUpdate();

            AI.submitAskUser(request.toolUseId, values, freeText || '', extraResults)
                .then(() => {
                    // 关键：必须先把「追问回答」这条节点读进来再继续生成。
                    // 否则 storedMessages 末尾还是刚才那条提问的 assistant，
                    // 而流式占位是“替换最后一条 assistant”，
                    // 新一轮的思考就会画到上一条消息里，看起来像串了。
                    this.refreshMessages();
                    this.$forceUpdate();
                    // 把这次交互写进历史后，接着让模型继续这一轮。
                    return this.generateResponse();
                })
                .catch((e: unknown) => showError(normalizeError(e, '提交回答失败')));
        },

        /** 点“其他”后打开键盘，发送时把输入作为本题的自由回答。 */
        startAskAnswer(): void {
            if (!this.askUser || this.isStreaming) return;
            this.askAnswerMode = true;
            this.$forceUpdate();
            openSoftKeyboard(
                () => this.currentInput,
                (value) => { this.currentInput = value; this.$forceUpdate(); }
            );
        },

        // 停止原因提示：正常结束不显示任何东西
        warningOf(message: ConversationNode): string {
            // 历史里已经出现过“流收到一半断掉、收尾却按正常结束写库”的
            // 空白回答。正文为空但节点还在时给一句可操作的提示，
            // 比让用户对着空白气泡猜要强。
            if (message.role === ROLE.ROLE_ASSISTANT
                && !(message.content || '').trim()
                && message.stopReason === STOP_REASON.STOP_REASON_DONE) {
                return '本轮未生成正文，可点「重」重试';
            }
            switch (message.stopReason) {
                case STOP_REASON.STOP_REASON_LENGTH: return '达到长度上限，回答被截断';
                case STOP_REASON.STOP_REASON_ERROR: return '生成失败';
                case STOP_REASON.STOP_REASON_CONTENT_FILTER: return '内容被过滤';
                case STOP_REASON.STOP_REASON_USER_STOPPED: return '已停止';
                default: return '';
            }
        },

        getVariantInfo(messageId: string): string {
            const message = this.findMessage(messageId);
            if (!message) return '1/1';
            const parent = this.findMessage(message.parentId);
            if (!parent) return '1/1';
            const index = parent.childIds.indexOf(messageId);
            if (index < 0) return '1/1';
            return `${index + 1}/${parent.childIds.length}`;
        },
    },
});

export default ai;
