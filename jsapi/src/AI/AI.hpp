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

#pragma once

#include <string>
#include <vector>
#include <functional>
#include <memory>
#include <unordered_map>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include <shared_mutex>
#include <nlohmann/json.hpp>
#include "Fetch.hpp"
#include "ConversationInfo.hpp"
#include "AICallback.hpp"
#include "ConversationInfo.hpp"
#include "ConversationManager.hpp"
#include "SettingsResponse.hpp"
#include "BuiltinTools.hpp"

class AI
{
private:
    ConversationManager conversationManager;
    std::string apiKey, baseUrl;
    std::string model = "deepseek-chat";
    int maxTokens = 1000;
    double temperature = 0.7;
    double topP = 1.0;
    // 默认人设。末尾两句专门要求模型先追问再作答：
    // 小屏上“答错方向”要重来一次的代价很大，先问清再输出更划算。
    std::string systemPrompt =
        "你是一个人工智能助手。请不要使用任何 Markdown 语法或者表情符号等特殊字符来格式化回答。"
        "在开始作答之前，如果用户的需求存在含糊之处（例如没有说明主题、范围、时间、格式或目标），"
        "必须先调用 ask_user 工具向用户提问并给出候选项，等用户回答后再继续作答；"
        "不要凭猜测直接给出通用答案。"
        "回答结束时，如果要给用户推荐接下来可以问的问题，也必须调用 ask_user 工具"
        "把这些后续问题作为候选项交给用户点选，不要把它们写进回答正文。";
    bool webSearchEnabled = true;
    // 是否在每次请求里附上当前本地时间（模型本身没有时钟）。
    bool injectTime = true;
    // 是否允许模型调用内置工具 ask_user（向用户提问并给选项）。
    // 默认开启；关掉后模型只能一次性作答。
    bool askUserEnabled = true;
    // 思考等级：0=关闭，1=low，2=high，3=max；默认 high。
    int thinkingEffort = 2;
    // 接口协议由用户选择，不做自动探测：
    //   0 = Chat Completions（工具集中在流末尾，实时性差但兼容性最好）
    //   1 = Messages（Anthropic 兼容，工具与思考交错下发，可实时显示）
    int protocol = 1;

    std::unordered_map<std::string, std::unique_ptr<ConversationNode>> nodeMap;
    std::string currentNodeId, rootNodeId;
    std::string conversationId;

    mutable std::shared_mutex stateMutex;
    mutable std::mutex settingsMutex;
    mutable std::mutex conversationMutex;

    std::shared_ptr<std::atomic<bool>> currentRequestCancelled;
    std::mutex requestCancelMutex;
    // 在途请求计数：析构时等它归零，确保没有线程还在碰成员。
    std::mutex inflightMutex;
    std::condition_variable inflightCondition;
    int inflightRequests = 0;

    // 流式响应每积累这么多字符才落库一次，避免每个 token 重写整张表。
    static constexpr size_t PERSIST_EVERY_CHARS = 256;
    // 非流式请求（模型列表、余额）的超时秒数，避免无响应时线程长期挂起。
    static constexpr size_t FETCH_TIMEOUT = 15;

    ConversationNode *findNode(const std::string &nodeId);
    // 把来源整理成 JSON 数组，交给界面按需展开。
    static std::string buildCitationsJson(const std::vector<std::pair<std::string, std::string>> &citations);
    // 生成本地上下文片段（目前只有时间），没有内容时返回空串。
    static std::string buildContextInjection();
    std::vector<ConversationNode> getPathFromRoot(const std::string &nodeId);

    void saveConversation();

public:
    AI();
    // 析构时先叫停正在进行的请求。
    // 否则退出应用/销毁模块时，curl 工作线程还在往 conversationManager
    // 的 database 里写，对象已经析构，就是典型的 use-after-free，
    // 现象是整个 miniapp 进程闪退重启。
    ~AI();

    void addNode(ConversationNode::ROLE role, std::string content);
    bool deleteNode(const std::string &nodeId);
    bool switchNode(const std::string &nodeId);

    std::vector<std::string> getChildren(const std::string &nodeId);
    std::vector<ConversationNode> getCurrentPath();
    std::string getCurrentNodeId() const;
    std::string getRootNodeId() const;
    std::string getConversationId() const;

    std::vector<ConversationInfo> getConversationList();
    void createConversation(const std::string &title);
    void loadConversation(const std::string &conversationId);
    void deleteConversation(const std::string &conversationId);
    void updateConversationTitle(const std::string &conversationId, const std::string &title);
    // 依据首轮问答自动命名当前对话。失败时保持原标题，不打扰用户。
    void autoNameConversation();

    void setSettings(const std::string &apiKey, const std::string &baseUrl,
                     const std::string &model, int maxTokens,
                     double temperature, double topP, std::string systemPrompt,
                     bool webSearchEnabled, bool injectTime, int thinkingEffort,
                     int protocol, bool askUserEnabled);
    SettingsResponse getSettings() const;

    // 用户回答内置工具提问后，把 tool_use/tool_result 写入历史，
    // 由界面随后调用 generateResponse() 继续这一轮。
    // extraResults 用于同一条 assistant 消息里还调用了 count_text 等
    // 自动工具的情况：它们的 tool_result 要和本次回答放进同一条 user 消息。
    void submitAskUser(const std::string &toolUseId, const std::vector<std::string> &values,
                       const std::string &freeText,
                       const std::vector<BuiltinTools::ToolResult> &extraResults = {});

    // 自动工具执行完成后回传结果。它把 tool_result 追加到当前 assistant
    // 节点的 raw_blocks 转录里（不新增可见节点），随后界面再调
    // generateResponse() 让模型继续作答。这样二次续答与 Codex 的
    // tool loop 一致：assistant(tool_use) -> user(tool_result) -> assistant。
    void submitToolResults(const std::vector<BuiltinTools::ToolResult> &results);

    std::string generateResponse(AIStreamCallback streamCallback);
    void stopGeneration();
    std::vector<std::string> getModels();
    float getUserBalance();
};
