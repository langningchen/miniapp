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

#include "AI.hpp"
#include "ToolActivity.hpp"
#include "ParameterRange.hpp"
#include "MessagesProtocol.hpp"
#include "DebugLog.hpp"
#include "Usage.hpp"
#include "BuiltinTools.hpp"
#include "SearchIntent.hpp"

namespace
{
// 前端 slice() 按 UTF-16 码元计数，中文每字一个码元；
// 这里统计 UTF-8 的“字符”数（不含续字节），两边口径一致。
// 用字节数会让中文位置错成 3 倍，工具行就会插到文本外面。
size_t utf8CharCount(const std::string &text)
{
    size_t count = 0;
    for (unsigned char ch : text)
        if ((ch & 0xC0) != 0x80)
            ++count;
    return count;
}

// nlohmann 的 value(key, std::string()) 在字段存在但值为 null 时会抛
// type_error.302。DeepSeek 的 web_fetch_tool_result 里 title 可能是 null，
// 一次异常就会让 SSE 行缓冲卡在同一条事件上，整段回答永远收不到正文。
// 所有从外部 JSON 取字符串的地方都走这里，宁可空串也不抛。
std::string jsonStringOrEmpty(const nlohmann::json &object, const char *key)
{
    if (!object.is_object() || !object.contains(key) || !object[key].is_string())
        return {};
    return object[key].get<std::string>();
}
} // namespace
#include "strUtils.hpp"
#include <Exceptions/NetworkError.hpp>
#include <iostream>
#include <regex>
#include <chrono>
#include <ctime>
#include <cstdio>
#include <cstring>
#include <atomic>
#include <algorithm>
#include <map>

AI::~AI()
{
    // 先置取消位，让 curl 的进度回调尽快返回；
    // 再等在途请求结束，最后才让成员被销毁。
    // 这样退出应用期间不会出现“数据库已析构但工作线程还在写”的崩溃。
    {
        std::lock_guard<std::mutex> cancelLock(requestCancelMutex);
        if (currentRequestCancelled)
            currentRequestCancelled->store(true);
    }
    {
        std::unique_lock<std::mutex> lock(inflightMutex);
        inflightCondition.wait_for(lock, std::chrono::seconds(5),
                                   [this]()
                                   { return inflightRequests == 0; });
    }
}

AI::AI()
{
    // 构造期只读取持久化设置；不在这里加 conversationMutex，因为下面会调用
    // createConversation()，它自己也要取这把锁（重复加锁会直接死锁）。
    {
        std::lock_guard<std::mutex> settingsLock(settingsMutex);
        conversationManager.loadApiSettings(apiKey, baseUrl, model, maxTokens, temperature, topP, systemPrompt, webSearchEnabled, injectTime, thinkingEffort, protocol, askUserEnabled);
    }

    auto conversationsResponse = conversationManager.getConversationList();
    if (conversationsResponse.empty())
    {
        createConversation("默认对话");
        return;
    }

    conversationId = conversationsResponse[0].id;
    std::unique_lock<std::shared_mutex> stateLock(stateMutex);
    conversationManager.loadConversation(conversationId, nodeMap, rootNodeId, currentNodeId);
}

ConversationNode *AI::findNode(const std::string &nodeId)
{
    auto it = nodeMap.find(nodeId);
    return (it != nodeMap.end()) ? it->second.get() : nullptr;
}

std::vector<ConversationNode> AI::getPathFromRoot(const std::string &nodeId)
{
    std::vector<ConversationNode> path;
    std::string currentId = nodeId;
    while (!currentId.empty())
    {
        ConversationNode *node = findNode(currentId);
        if (!node)
            break;
        path.push_back(*node);
        currentId = node->parentId;
    }
    std::reverse(path.begin(), path.end());
    return path;
}

void AI::addNode(ConversationNode::ROLE role, std::string content)
{
    if (content.empty())
        return;
    std::unique_lock<std::shared_mutex> stateLock(stateMutex);
    std::string nodeId = strUtils::randomId();
    ConversationNode *parent = findNode(currentNodeId);
    if (parent)
        parent->childIds.push_back(nodeId);
    nodeMap[nodeId] = std::make_unique<ConversationNode>(nodeId, role, content, currentNodeId);
    currentNodeId = nodeId;
    stateLock.unlock();
    saveConversation();
}

bool AI::deleteNode(const std::string &nodeId)
{
    std::unique_lock<std::shared_mutex> stateLock(stateMutex);
    ConversationNode *node = findNode(nodeId);
    if (!node)
        return false;

    // 删除整棵子树：只摘除指针会让子节点变成孤儿，重新加载时分支会凭空消失。
    std::vector<std::string> pending{nodeId};
    std::string detachedParentId = node->parentId;
    ConversationNode *parent = findNode(node->parentId);
    if (parent)
    {
        auto it = std::find(parent->childIds.begin(), parent->childIds.end(), nodeId);
        if (it != parent->childIds.end())
            parent->childIds.erase(it);
    }
    while (!pending.empty())
    {
        std::string currentId = pending.back();
        pending.pop_back();
        auto currentIt = nodeMap.find(currentId);
        if (currentIt == nodeMap.end())
            continue;
        for (const auto &childId : currentIt->second->childIds)
            pending.push_back(childId);
        nodeMap.erase(currentIt);
    }

    // 当前节点落在被删子树里时，退回它原来的父节点。
    if (nodeMap.find(currentNodeId) == nodeMap.end())
        currentNodeId = detachedParentId;
    if (nodeMap.find(rootNodeId) == nodeMap.end())
        rootNodeId = currentNodeId;
    stateLock.unlock();
    saveConversation();
    return true;
}

bool AI::switchNode(const std::string &nodeId)
{
    std::unique_lock<std::shared_mutex> stateLock(stateMutex);
    ConversationNode *node = findNode(nodeId);
    if (node)
    {
        currentNodeId = nodeId;
        return true;
    }
    return false;
}

std::vector<std::string> AI::getChildren(const std::string &nodeId)
{
    std::shared_lock<std::shared_mutex> stateLock(stateMutex);
    ConversationNode *node = findNode(nodeId);
    if (node)
        return node->childIds;
    return {};
}

std::vector<ConversationNode> AI::getCurrentPath()
{
    // 界面用的路径：系统消息（开头那条提示词）不展示。
    // 发给模型时走 getPathFromRoot()，那里必须保留 system 节点，
    // 否则模型会丢掉人设与约束。
    std::shared_lock<std::shared_mutex> stateLock(stateMutex);
    std::vector<ConversationNode> path = getPathFromRoot(currentNodeId);
    path.erase(std::remove_if(path.begin(), path.end(),
                              [](const ConversationNode &node)
                              { return node.role == ConversationNode::ROLE_SYSTEM; }),
               path.end());
    return path;
}
std::string AI::getCurrentNodeId() const
{
    std::shared_lock<std::shared_mutex> stateLock(stateMutex);
    return currentNodeId;
}
std::string AI::getRootNodeId() const
{
    std::shared_lock<std::shared_mutex> stateLock(stateMutex);
    return rootNodeId;
}
std::string AI::getConversationId() const
{
    std::shared_lock<std::shared_mutex> stateLock(stateMutex);
    return conversationId;
}

void AI::saveConversation()
{
    std::shared_lock<std::shared_mutex> stateLock(stateMutex);
    if (!conversationId.empty())
    {
        conversationManager.saveConversation(conversationId, nodeMap);
    }
}

std::vector<ConversationInfo> AI::getConversationList()
{
    std::lock_guard<std::mutex> conversationLock(conversationMutex);
    return conversationManager.getConversationList();
}

void AI::createConversation(const std::string &title)
{
    std::lock_guard<std::mutex> conversationLock(conversationMutex);
    std::string newConversationId;
    conversationManager.createConversation(title, newConversationId);

    // 统一锁顺序 settingsMutex -> stateMutex，避免与 getSettings/setSettings 交叉；
    // 持久化放到两把锁之外，saveConversation 自己会取 stateMutex。
    std::string initialSystemPrompt;
    {
        std::lock_guard<std::mutex> settingsLock(settingsMutex);
        initialSystemPrompt = systemPrompt;
    }

    {
        std::unique_lock<std::shared_mutex> stateLock(stateMutex);
        conversationId = newConversationId;
        nodeMap.clear();
        currentNodeId = rootNodeId = strUtils::randomId();
        nodeMap[currentNodeId] = std::make_unique<ConversationNode>(
            currentNodeId, ConversationNode::ROLE_SYSTEM, initialSystemPrompt, "");
    }
    saveConversation();
}

void AI::loadConversation(const std::string &conversationId)
{
    std::lock_guard<std::mutex> conversationLock(conversationMutex);
    std::unique_lock<std::shared_mutex> stateLock(stateMutex);
    this->conversationId = conversationId;
    conversationManager.loadConversation(conversationId, nodeMap, rootNodeId, currentNodeId);
}

void AI::deleteConversation(const std::string &conversationId)
{
    if (conversationId.empty())
        return;

    std::unique_lock<std::mutex> conversationLock(conversationMutex);
    conversationManager.deleteConversation(conversationId);

    std::unique_lock<std::shared_mutex> stateLock(stateMutex);
    if (this->conversationId == conversationId)
    {
        auto conversations = conversationManager.getConversationList();
        if (!conversations.empty())
        {
            this->conversationId = conversations[0].id;
            conversationManager.loadConversation(this->conversationId, nodeMap, rootNodeId, currentNodeId);
        }
        else
        {
            this->conversationId.clear();
            nodeMap.clear();
            conversationLock.unlock();
            stateLock.unlock();
            createConversation("默认对话");
        }
    }
}

void AI::updateConversationTitle(const std::string &conversationId, const std::string &title)
{
    std::lock_guard<std::mutex> conversationLock(conversationMutex);
    conversationManager.updateConversationTitle(conversationId, title);
}

void AI::setSettings(const std::string &apiKey, const std::string &baseUrl,
                     const std::string &model, int maxTokens,
                     double temperature, double topP, std::string systemPrompt,
                     bool webSearchEnabled, bool injectTime, int thinkingEffort,
                     int protocol, bool askUserEnabled)
{
    std::lock_guard<std::mutex> settingsLock(settingsMutex);
    this->apiKey = apiKey, this->baseUrl = baseUrl;
    this->model = model, this->maxTokens = maxTokens;
    this->temperature = temperature, this->topP = topP, this->systemPrompt = systemPrompt;
    this->webSearchEnabled = webSearchEnabled;
    this->injectTime = injectTime;
    this->thinkingEffort = thinkingEffort;
    this->protocol = protocol;
    this->askUserEnabled = askUserEnabled;
    conversationManager.saveApiSettings(apiKey, baseUrl, model, maxTokens, temperature, topP, systemPrompt, webSearchEnabled, injectTime, thinkingEffort, protocol, askUserEnabled);
}
SettingsResponse AI::getSettings() const
{
    std::lock_guard<std::mutex> settingsLock(settingsMutex);
    return SettingsResponse(apiKey, baseUrl,
                            model, maxTokens,
                            temperature, topP, systemPrompt,
                            webSearchEnabled, injectTime, thinkingEffort, protocol,
                            askUserEnabled);
}

namespace
{
// 在途请求计数：用 RAII 保证任何返回/异常路径都会归零，
// 否则析构里的等待会一直卡到超时。
struct InflightGuard
{
    std::mutex &mutex;
    std::condition_variable &condition;
    int &counter;
    InflightGuard(std::mutex &m, std::condition_variable &c, int &n)
        : mutex(m), condition(c), counter(n)
    {
        std::lock_guard<std::mutex> lock(mutex);
        ++counter;
    }
    ~InflightGuard()
    {
        {
            std::lock_guard<std::mutex> lock(mutex);
            --counter;
        }
        condition.notify_all();
    }
};
} // namespace

std::string AI::generateResponse(AIStreamCallback streamCallback)
{
    InflightGuard inflight(inflightMutex, inflightCondition, inflightRequests);
    nlohmann::json requestJson;
    std::string currentApiKey, currentBaseUrl;
    bool currentWebSearch = false;
    bool currentAskUser = true;
    bool currentInjectTime = false;
    // 0 = Chat Completions，1 = Messages；由设置决定，不做自动探测。
    int currentProtocol = 1;
    {
        std::lock_guard<std::mutex> settingsLock(settingsMutex);
        requestJson["model"] = model;

        // max_tokens：留空就完全不传这个字段，由服务端自行决定上限。
        // 实测 Messages 协议不传也能正常工作（并非必填），
        // 之前硬塞 4096 反而把长回答截断了。
        if (maxTokens > 0)
            requestJson["max_tokens"] = ParameterRange::clampMaxTokens(maxTokens);

        if (temperature >= 0)
            requestJson["temperature"] = ParameterRange::clampTemperature(temperature);
        if (topP > 0)
            requestJson["top_p"] = ParameterRange::clampTopP(topP);

        static const char *const effortNames[] = {"", "low", "high", "max"};
        if (thinkingEffort >= 1 && thinkingEffort <= 3)
            requestJson["thinking"] = {
                {"type", "enabled"},
                {"effort", effortNames[thinkingEffort]},
            };
        currentApiKey = apiKey;
        currentBaseUrl = baseUrl;
        currentWebSearch = webSearchEnabled;
        currentAskUser = askUserEnabled;
        currentInjectTime = injectTime;
        currentProtocol = protocol;
    }

    requestJson["stream"] = true;

    // 最新一条用户消息决定这一轮要不要“搜索模式”。
    // 原因见 SearchIntent.hpp：多轮 + 客户端工具会让 deepseek_web_search
    // 从模型可见的工具列表里消失，用户让搜一下时模型会回答“没有搜索功能”。
    std::string latestUserText;
    {
        std::shared_lock<std::shared_mutex> stateLock(stateMutex);
        for (const auto &node : getPathFromRoot(currentNodeId))
            if (node.role == ConversationNode::ROLE_USER && !node.content.empty())
                latestUserText = node.content;
    }
    const bool searchIntent = currentWebSearch && needsWebSearch(latestUserText);
    DebugLog::kvi("req: search_intent", searchIntent ? 1 : 0);

    // 客户端工具只能在 Messages + 思考模式下声明。
    // 实测两个都声明且关闭思考会直接 400：
    //   client tools can only be used together with deepseek_web_search in thinking mode
    // 因此这里统一判断一次，工具声明和提示词注入都用同一个条件。
    const bool clientToolsAllowed = currentProtocol == 1 && requestJson.contains("thinking");

    {
        // 工具声明：
        //   服务端工具 deepseek_web_search —— 由 DeepSeek 执行，客户端只展示；
        //   客户端工具 ask_user / count_text —— 由 app 执行，结果回传后再续答。
        // Messages 协议下两者都写 name 字段；chat/completions 的服务端工具
        // 不需要 name，但客户端工具必须给 name + input_schema。
        auto tools = nlohmann::json::array();
        if (currentWebSearch)
        {
            if (currentProtocol == 1)
                tools.push_back({{"type", "deepseek_web_search"}, {"name", "deepseek_web_search"}});
            else
                tools.push_back({{"type", "deepseek_web_search"}});
        }

        // 客户端工具在两种协议里结构一致，都用标准 function 形态。
        // BuiltinTools 只支持 Messages 的 tool_use 回传，因此在
        // chat/completions 下不声明，避免模型调用后无法闭环。
        //
        // 搜索意图回合只声明服务端搜索工具：两者同时声明时，多轮对话里
        // 服务端搜索工具会被隐藏，模型反而说“我没有联网搜索功能”。
        if (clientToolsAllowed && !searchIntent)
            for (const auto &declaration : BuiltinTools::toolDeclarations(currentAskUser, true, true))
                tools.push_back(declaration);

        if (!tools.empty())
            requestJson["tools"] = tools;
    }

    // 用 const char* 而不是 string_view：目标设备的 libstdc++ 版本较旧，
    // 部分 basic_string/stringstream 符号只存在于 GLIBCXX_3.4.26，运行时会缺符号。
    static const char *const roleString[3] = {"user", "assistant", "system"};
    nlohmann::json messagesArray = nlohmann::json::array();

    {
        std::shared_lock<std::shared_mutex> stateLock(stateMutex);
        for (const auto &msg : getPathFromRoot(currentNodeId))
        {
            // 内置工具的回答节点：toolCalls 里存的是完整的
            // tool_use / tool_result 消息对，必须原样展开成两条消息。
            // 只发 content 的话服务端会因为 tool_result 缺少对应调用而报 400。
            //
            // 判断必须带上 role：assistant 节点的 toolCalls 也是 JSON 数组
            // （那是给界面画工具行的记录），按前缀判断会把它们错当成消息对。
            if (msg.role == ConversationNode::ROLE_USER && !msg.toolCalls.empty())
            {
                try
                {
                    nlohmann::json exchange = nlohmann::json::parse(msg.toolCalls);
                    if (exchange.is_array() && !exchange.empty())
                    {
                        for (const auto &item : exchange)
                            messagesArray.push_back(item);
                        continue;
                    }
                }
                catch (const nlohmann::json::parse_error &)
                {
                    // 解析失败就退回普通文本，不要让整轮请求失败
                }
            }

            // assistant 节点若带有原始 content 块，按 API 格式原样回传。
            // 思考模式下这是硬性要求：thinking 块连同 signature 必须带回，
            // 否则服务端返回 400（"thinking ... must be passed back"）。
            //
            // raw_blocks 有两种形态：
            //   1) 旧数据：content 块数组，回放成一条 assistant 消息；
            //   2) 客户端工具续答：{"messages":[...]} 转录，里面已经包含
            //      assistant(tool_use) 与 user(tool_result) 的完整往返，
            //      必须逐条回放，不能压成一条 assistant。
            if (msg.role == ConversationNode::ROLE_ASSISTANT && !msg.rawBlocks.empty())
            {
                try
                {
                    nlohmann::json raw = nlohmann::json::parse(msg.rawBlocks);
                    nlohmann::json replayed = BuiltinTools::replayMessages(
                        raw, requestJson.contains("thinking"));
                    if (!replayed.empty())
                    {
                        for (const auto &entry : replayed)
                            messagesArray.push_back(entry);
                        continue;
                    }
                }
                catch (const nlohmann::json::parse_error &)
                {
                    // 解析失败退回纯文本，保证请求仍可发出
                }
            }

            // 思考内容不回传，避免污染上下文和重复计费。
            if (msg.role == ConversationNode::ROLE_ASSISTANT && strUtils::trim(msg.content).empty())
                continue;
            messagesArray.push_back({{"role", roleString[msg.role]},
                                     {"content", msg.content}});
        }
    }

    // 历史修复：用户忽略追问选项、直接发新消息时，上一轮的 tool_use
    // 后面没有 tool_result，服务端会拒绝整轮请求（400）。这里统一补上
    // “用户未作答”，让旧对话也能继续使用，而不是只能删掉重开。
    messagesArray = BuiltinTools::repairToolUsePairs(messagesArray);

    // 上下文注入放在最前面：作为系统消息，不占用用户可见的历史节点。
    if (currentInjectTime)
    {
        std::string context = buildContextInjection();
        if (!context.empty())
        {
            nlohmann::json withContext = nlohmann::json::array();
            withContext.push_back({{"role", "system"}, {"content", context}});
            for (const auto &message : messagesArray)
                withContext.push_back(message);
            messagesArray = withContext;
        }
    }

    // 追问要求单独注入一条系统消息，而不是改进用户自己的 systemPrompt：
    // 设置里的提示词是用户自己写的，直接改写会覆盖掉他想要的风格。
    // 追加一条只针对工具行为的指令，既能保证生效，又不侵入用户内容。
    // 若用户提示词里已经写明 ask_user 规则，就不再重复注入，
    // 避免同一套要求在上下文里出现两次、白花 token。
    const bool promptAlreadyMentionsAskUser =
        requestJson.contains("messages")
        && [&]()
        {
            for (const auto &message : requestJson["messages"])
            {
                if (jsonStringOrEmpty(message, "role") != "system")
                    continue;
                if (!message.contains("content") || !message["content"].is_string())
                    continue;
                if (message["content"].get<std::string>().find("ask_user") != std::string::npos)
                    return true;
            }
            return false;
        }();

    if (clientToolsAllowed && !searchIntent && currentAskUser && !promptAlreadyMentionsAskUser)
    {
        std::string instruction =
            "你可以调用 ask_user 工具向用户提问。规则："
            "1) 当用户需求含糊（没说明主题、范围、时间、格式或目标）时，"
            "必须先调用 ask_user 提问并给出 2-5 个具体候选项，不要凭猜测作答；"
            "2) 如果已经能直接回答，就不要提问，避免多余的往返；"
            "3) 一次只问一个问题；"
            "4) 调用 ask_user 不会影响你使用联网搜索的能力，需要时照常搜索；"
            "5) 回答结束时如果要推荐接下来可以问的问题，"
            "必须调用 ask_user 把这些后续问题作为候选项交给用户点选，"
            "不要以文字列表的形式写进回答正文——正文里写出来用户无法直接点选。";
        nlohmann::json withInstruction = nlohmann::json::array();
        withInstruction.push_back({{"role", "system"}, {"content", instruction}});
        for (const auto &message : messagesArray)
            withInstruction.push_back(message);
        messagesArray = withInstruction;
    }

    requestJson["messages"] = messagesArray;

    // 请求体是排查截断的基准：有了它才能对比“发出去的”和“收回来的”差多少。
    DebugLog::kv("req: url", currentBaseUrl);
    DebugLog::kv("req: model", requestJson.value("model", std::string()));
    DebugLog::kvi("req: protocol", currentProtocol);
    DebugLog::kvi("req: max_tokens", requestJson.contains("max_tokens") ? requestJson["max_tokens"].get<long long>() : -1);
    DebugLog::kvi("req: messages", static_cast<long long>(messagesArray.size()));
    DebugLog::kv("req: body", requestJson.dump());

    std::mutex responseMutex;
    std::string fullAssistantContent, fullAssistantReasoning;
    std::vector<std::pair<std::string, std::string>> citations;
    std::vector<std::string> searchedQueries;
    std::string citationLog;
    // 工具调用按 step 合并保存：同一调用多次上报只保留最终状态。
    nlohmann::json toolCallLog = nlohmann::json::array();
    // 客户端工具（count_text 等）续答：沿用发起调用的 assistant 节点，
    // 把新一段思考/正文/工具追加到同一条消息里。否则续答会被拆成
    // 两个 assistant 节点，界面上的思考过程就被割裂成两段。
    bool continuingAssistant = false;
    nlohmann::json continuationTranscript = nlohmann::json::object();
    {
        std::shared_lock<std::shared_mutex> stateLock(stateMutex);
        ConversationNode *current = findNode(currentNodeId);
        if (current && current->role == ConversationNode::ROLE_ASSISTANT
            && !current->rawBlocks.empty())
        {
            try
            {
                nlohmann::json parsed = nlohmann::json::parse(current->rawBlocks);
                if (parsed.is_object() && parsed.contains("messages")
                    && parsed["messages"].is_array() && !parsed["messages"].empty()
                    && parsed["messages"].back().is_object()
                    && jsonStringOrEmpty(parsed["messages"].back(), "role") == "user")
                {
                    continuingAssistant = true;
                    continuationTranscript = parsed;
                    fullAssistantContent = current->content;
                    fullAssistantReasoning = current->reasoning;
                    citationLog = current->citations;
                    try
                    {
                        nlohmann::json calls = nlohmann::json::parse(current->toolCalls);
                        if (calls.is_array())
                            toolCallLog = calls;
                    }
                    catch (const nlohmann::json::parse_error &)
                    {
                    }
                    try
                    {
                        nlohmann::json existingCitations = nlohmann::json::parse(current->citations);
                        if (existingCitations.is_array())
                        {
                            for (const auto &item : existingCitations)
                            {
                                if (!item.is_object())
                                    continue;
                                citations.emplace_back(jsonStringOrEmpty(item, "title"),
                                                       jsonStringOrEmpty(item, "url"));
                            }
                        }
                    }
                    catch (const nlohmann::json::parse_error &)
                    {
                    }
                }
            }
            catch (const nlohmann::json::parse_error &)
            {
            }
        }
    }
    // 本轮待回答的内置工具请求（ask_user）。一轮最多一个：
    // 模型连续追问会让交互变得难以操作，schema 里也已约束。
    BuiltinTools::AskUserRequest pendingAskUser;
    bool hasPendingAskUser = false;
    // 是否有非交互的客户端工具（count_text 等）在等界面执行。
    // 它与 ask_user 共用 stop_reason=tool_use，但续答方式不同：
    // ask_user 等用户操作，count_text 由界面立即执行并回传结果。
    bool hasPendingClientTool = false;
    // 正在拼参数的客户端工具，按块 index 归集。
    // content_block_start 里 input 是空的，参数随后以 input_json_delta 分片下发。
    struct PendingClientTool
    {
        std::string id;
        std::string name;
        std::string json;
    };
    std::map<int, PendingClientTool> pendingClientTools;

    // 原始 content 块：思考模式下续答时必须原样回传（含 signature）。
    // 按 index 归集，块结束时定稿并追加到 rawContentBlocks。
    struct PendingBlock
    {
        std::string type;      // thinking / text / tool_use
        std::string text;      // 文本内容
        std::string signature; // thinking 块签名
        std::string toolId;
        std::string toolName;
        std::string toolJson;
    };
    std::map<int, PendingBlock> pendingBlocks;
    nlohmann::json rawContentBlocks = nlohmann::json::array();

    // 计时：ttft 指首个内容 token 到达的时刻，用于算真实解码速度；
    // 总耗时在结束时结算。
    Usage::Cost usageCost;
    std::chrono::steady_clock::time_point requestStart = std::chrono::steady_clock::now();
    bool ttftRecorded = false;

    // 同样由 curl 工作线程写、主线程读。
    std::atomic<bool> wasCancelled{false};
    // curl 工作线程会写、收尾线程会读，必须是原子量。
    // 用普通 bool 时编译器可以把它缓存在寄存器里，
    // 主线程可能永远看不到回调线程设置的值。
    std::atomic<bool> responseStarted{false};
    // 模型因等待客户端工具结果而中止本轮（stop_reason = tool_use）。
    std::atomic<bool> awaitingClientTool{false};
    std::string assistantNodeId;
    if (continuingAssistant)
    {
        // 复用原 assistant 节点：不让 ensureAssistantNode 再建一条消息。
        std::shared_lock<std::shared_mutex> stateLock(stateMutex);
        if (ConversationNode *current = findNode(currentNodeId))
            assistantNodeId = current->id;
        responseStarted.store(true);
    }
    size_t lastPersistedSize = 0;
    // 同上：回调线程写、主线程读；用原子量避免读到撕裂的值。
    std::atomic<int> finalStopReason{
        static_cast<int>(ConversationNode::STOP_REASON_NONE)};

    std::shared_ptr<std::atomic<bool>> cancellationToken;
    {
        std::lock_guard<std::mutex> cancelLock(requestCancelMutex);
        currentRequestCancelled = std::make_shared<std::atomic<bool>>(false);
        cancellationToken = currentRequestCancelled;
    }

    // 首包到达时创建 assistant 节点，之后的增量直接追加到该节点。
    // 调用方已持有 responseMutex；这里只负责真正的节点创建，不判断状态位，
    // 避免依赖外层布尔值带来的竞态。
    auto ensureAssistantNode = [&]() -> void
    {
        // 幂等：整轮生成只建一个 assistant 节点。
        // 早期版本没有这个判断，一次回复里的每个工具事件都会新建节点，
        // 结果是消息列表里出现一长串重复的回复块和操作栏，界面直接卡死。
        if (!assistantNodeId.empty())
            return;

        std::unique_lock<std::shared_mutex> stateLock(stateMutex);
        assistantNodeId = strUtils::randomId();
        ConversationNode *parent = findNode(currentNodeId);
        if (parent)
            parent->childIds.push_back(assistantNodeId);
        nodeMap[assistantNodeId] = std::make_unique<ConversationNode>(
            assistantNodeId, ConversationNode::ROLE_ASSISTANT, "", currentNodeId);
        currentNodeId = assistantNodeId;

        // 两种协议都必须在这里置位。Messages 分支走的就是这个函数，
        // 之前只有 chat/completions 分支在别处设了 responseStarted，
        // 导致 Messages 下它永远是 false，收尾代码全被
        // `if (!responseStarted) return "";` 跳过——标题不更新、
        // stop_reason 不写库、界面拿不到返回值，全是这一个标志造成的。
        responseStarted.store(true);
    };

    // 流式期间的增量落库只更新当前节点，避免每个批次都重写整张表。
    auto persistAssistantNode = [&](const std::string &content, const std::string &reasoning)
    {
        if (assistantNodeId.empty())
            return;
        conversationManager.updateNodeContent(assistantNodeId, content, reasoning,
                                              toolCallLog.empty() ? std::string() : toolCallLog.dump(),
                                              0, false);
    };

    auto publishAssistantNode = [&](const std::string &content, const std::string &reasoning)
    {
        if (assistantNodeId.empty())
            return;
        std::unique_lock<std::shared_mutex> stateLock(stateMutex);
        ConversationNode *assistantNode = findNode(assistantNodeId);
        if (assistantNode)
        {
            assistantNode->content = content;
            assistantNode->reasoning = reasoning;
            // 工具调用与正文同批落库，历史记录里能回看当时搜了什么。
            assistantNode->toolCalls = toolCallLog.empty() ? std::string() : toolCallLog.dump();
            assistantNode->citations = citationLog;
        }
    };

    // Messages 协议里工具调用没有 step 号，自己递增分配。
    int messagesToolStep = 0;
    if (continuingAssistant)
    {
        for (const auto &item : toolCallLog)
        {
            if (item.is_object() && item.contains("step") && item["step"].is_number_integer())
                messagesToolStep = std::max(messagesToolStep, item["step"].get<int>());
        }
    }

    // action 字符串 -> 界面标记
    auto markFromAction = [](const std::string &action) -> ToolMark
    {
        if (action == "search")
            return ToolMark::SEARCH;
        if (action == "open_page")
            return ToolMark::OPEN;
        if (action == "find_in_page")
            return ToolMark::READ;
        return ToolMark::OTHER;
    };

    // Messages API 事件处理：把 content_block 序列翻译成
    // 「思考增量 / 正文增量 / 工具事件」三类，走同一条推送与落库路径。
    auto handleMessagesEvent = [&](const nlohmann::json &event, const AIStreamCallback &cb)
    {
        const std::string type = jsonStringOrEmpty(event, "type");

        if (type == "error")
        {
            std::string message = "服务端返回错误";
            if (event.contains("error") && event["error"].is_object())
            {
                const std::string detail = jsonStringOrEmpty(event["error"], "message");
                if (!detail.empty())
                    message = detail;
            }
            throw std::runtime_error(message);
        }

        // message_start 的 usage 只覆盖第一步推理，先记下来；
        // message_delta 会给出最终全量值并覆盖它。
        if (type == "message_start" && event.contains("message") && event["message"].is_object())
        {
            const auto &message = event["message"];
            if (message.contains("usage"))
            {
                std::lock_guard<std::mutex> lock(responseMutex);
                Usage::applyUsage(message["usage"], usageCost);
            }
            return;
        }

        if (type == "message_delta")
        {
            std::string reason;
            if (event.contains("delta") && event["delta"].is_object())
                reason = jsonStringOrEmpty(event["delta"], "stop_reason");

            {
                // 长度统计必须与增量写入互斥，否则读到的是写了一半的状态。
                std::lock_guard<std::mutex> lock(responseMutex);
                // 最终用量以这里为准。
                if (event.contains("usage"))
                    Usage::applyUsage(event["usage"], usageCost);
                if (reason == "end_turn")
                    finalStopReason.store(static_cast<int>(ConversationNode::STOP_REASON_STOP));
                else if (reason == "tool_use")
                {
                    // 模型停下来等客户端执行工具（目前只有 ask_user）。
                    // 不能当成正常结束：界面要停在“等待作答”状态，
                    // 由用户回答后继续这一轮。
                    finalStopReason.store(static_cast<int>(ConversationNode::STOP_REASON_STOP));
                    awaitingClientTool.store(true);
                }
                else if (reason == "max_tokens")
                    finalStopReason.store(static_cast<int>(ConversationNode::STOP_REASON_LENGTH));
                else if (!reason.empty())
                    finalStopReason.store(static_cast<int>(ConversationNode::STOP_REASON_STOP));

                // 关键观测点：到这里流就结束了，把两段长度和 stop_reason 一起记下来。
                // 若 stop_reason 是 end_turn 而内容明显偏短，说明问题在解析而不在服务端。
                DebugLog::kvi("res: content_bytes", static_cast<long long>(fullAssistantContent.size()));
                DebugLog::kvi("res: reasoning_bytes", static_cast<long long>(fullAssistantReasoning.size()));
                DebugLog::kvi("res: content_chars", static_cast<long long>(utf8CharCount(fullAssistantContent)));
                DebugLog::kvi("res: tool_calls", static_cast<long long>(toolCallLog.size()));
                DebugLog::kv("res: stop_reason", reason);
            }
            return;
        }

        MessagesProtocol::BlockEvent blockEvent;
        if (!MessagesProtocol::parseEvent(event.dump(), blockEvent))
        {
            // 未识别的事件类型以前是静默丢弃。若服务端新增了块类型
            // （例如 thinking 的签名块、工具中间态），正文就会缺一段，
            // 而界面上看不出任何异常，只能靠这条日志定位。
            if (type != "content_block_stop" && type != "message_start" && type != "message_stop")
                DebugLog::kv("res: unhandled_event", event.dump());
            return;
        }

        if (blockEvent.kind == MessagesProtocol::BlockEvent::THINKING_TEXT
            || blockEvent.kind == MessagesProtocol::BlockEvent::ANSWER_TEXT)
        {
            ensureAssistantNode();

            // 与 chat/completions 分支保持一致：累计文本和计数都在
            // responseMutex 下修改。curl 工作线程与收尾线程会并发进入，
            // 不加锁时 std::string 的追加可能读取到被改写中的缓冲区，
            // 表现为正文莫名其妙少了一截（长度字段与数据不同步）。
            std::string contentSnapshot, reasoningSnapshot;
            bool shouldPersist = false;
            {
                std::lock_guard<std::mutex> lock(responseMutex);
                // 同时按 index 归集原始块，块结束时定稿用于回传。
                auto &block = pendingBlocks[blockEvent.index];
                if (block.type.empty())
                    block.type = blockEvent.kind == MessagesProtocol::BlockEvent::THINKING_TEXT
                                     ? "thinking"
                                     : "text";
                block.text += blockEvent.text;

                if (blockEvent.kind == MessagesProtocol::BlockEvent::THINKING_TEXT)
                    fullAssistantReasoning += blockEvent.text;
                else
                    fullAssistantContent += blockEvent.text;

                // 首个增量到达即记录 ttft（与 chat/completions 分支一致）。
                if (!ttftRecorded)
                {
                    ttftRecorded = true;
                    usageCost.ttftMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                           std::chrono::steady_clock::now() - requestStart)
                                           .count();
                }

                const size_t total = fullAssistantContent.size() + fullAssistantReasoning.size();
                if (total - lastPersistedSize >= PERSIST_EVERY_CHARS)
                {
                    lastPersistedSize = total;
                    shouldPersist = true;
                    contentSnapshot = fullAssistantContent;
                    reasoningSnapshot = fullAssistantReasoning;
                }
            }
            if (shouldPersist)
            {
                publishAssistantNode(contentSnapshot, reasoningSnapshot);
                persistAssistantNode(contentSnapshot, reasoningSnapshot);
            }
            if (cb)
            {
                if (blockEvent.kind == MessagesProtocol::BlockEvent::THINKING_TEXT)
                    cb(blockEvent.text, AIStreamChannel::REASONING);
                else
                    cb(blockEvent.text, AIStreamChannel::CONTENT);
            }
            return;
        }

        if (blockEvent.kind == MessagesProtocol::BlockEvent::CLIENT_TOOL)
        {
            // 这里只登记「有个客户端工具开始了」，不解析参数：
            // content_block_start 的 input 恒为空对象，真正的参数
            // 随后以 input_json_delta 分片下发，必须等 block_stop 才完整。
            std::lock_guard<std::mutex> lock(responseMutex);
            PendingClientTool pending;
            pending.id = blockEvent.toolUseId;
            pending.name = blockEvent.toolType;
            pendingClientTools[blockEvent.index] = pending;

            // 同一个块在原始记录里也要留一份，便于块结束时定稿。
            auto &block = pendingBlocks[blockEvent.index];
            block.type = "tool_use";
            block.toolId = blockEvent.toolUseId;
            block.toolName = blockEvent.toolType;
            return;
        }

        if (blockEvent.kind == MessagesProtocol::BlockEvent::THINKING_SIGNATURE)
        {
            std::lock_guard<std::mutex> lock(responseMutex);
            auto &block = pendingBlocks[blockEvent.index];
            if (block.type.empty())
                block.type = "thinking";
            block.signature = blockEvent.text;
            return;
        }

        if (blockEvent.kind == MessagesProtocol::BlockEvent::TOOL_INPUT_DELTA)
        {
            std::lock_guard<std::mutex> lock(responseMutex);
            auto it = pendingClientTools.find(blockEvent.index);
            if (it != pendingClientTools.end())
                it->second.json += blockEvent.text;
            return;
        }

        if (blockEvent.kind == MessagesProtocol::BlockEvent::BLOCK_STOP)
        {
            // 块结束：先按 API 格式定稿这一块。
            // 思考模式续答时要把这些块原样回传，缺了 signature 会被服务端拒绝。
            {
                std::lock_guard<std::mutex> lock(responseMutex);
                auto it = pendingBlocks.find(blockEvent.index);
                if (it != pendingBlocks.end())
                {
                    nlohmann::json block;
                    const auto &pending = it->second;
                    if (pending.type == "thinking")
                    {
                        block["type"] = "thinking";
                        block["thinking"] = pending.text;
                        if (!pending.signature.empty())
                            block["signature"] = pending.signature;
                        rawContentBlocks.push_back(block);
                    }
                    else if (pending.type == "text")
                    {
                        // 空的 text 块没有意义，跳过避免污染上下文
                        if (!pending.text.empty())
                        {
                            block["type"] = "text";
                            block["text"] = pending.text;
                            rawContentBlocks.push_back(block);
                        }
                    }
                    // tool_use 块在下面解析成功后补入（要等参数完整）
                    pendingBlocks.erase(it);
                }
            }

            // 块结束：参数此时才完整，可以解析并交给界面。
            std::string rawInput, toolName, toolUseId;
            bool found = false;
            {
                std::lock_guard<std::mutex> lock(responseMutex);
                auto it = pendingClientTools.find(blockEvent.index);
                if (it != pendingClientTools.end())
                {
                    rawInput = it->second.json;
                    toolName = it->second.name;
                    toolUseId = it->second.id;
                    found = true;
                    pendingClientTools.erase(it);
                }
            }

            if (!found)
                return;   // 普通文本/思考块的结束，与工具无关

            // 只有工具块、没有正文和思考的响应也必须建节点。
            // 早期这里没调用 ensureAssistantNode()，responseStarted 一直是 false，
            // 收尾会走 `if (!responseStarted) return "";`，assistant 节点和
            // raw_blocks 全都不落库。表现就是模型只调用工具时“什么都没发生”，
            // 下一次请求还会因为缺少 tool_use 而把 tool_result 降级。
            ensureAssistantNode();

            nlohmann::json block = {
                {"type", "tool_use"},
                {"id", toolUseId},
                {"name", toolName},
                {"input", nlohmann::json::object()},
            };
            if (!rawInput.empty())
            {
                try
                {
                    block["input"] = nlohmann::json::parse(rawInput);
                }
                catch (const nlohmann::json::parse_error &)
                {
                    // 参数不完整时保留空对象，让 parseAskUser 判定为无效，
                    // 至少不会把界面卡在“等待回答”上。
                    DebugLog::kv("ask_user: bad_input", rawInput);
                }
            }

            // 参数已完整，把 tool_use 块记进原始记录：
            // 续答时服务端要靠它和 tool_result 配对，缺了会直接 400。
            {
                std::lock_guard<std::mutex> lock(responseMutex);
                rawContentBlocks.push_back(block);
            }

            BuiltinTools::ClientToolCall call;
            if (!BuiltinTools::parseClientTool(block, call))
            {
                DebugLog::kv("client_tool: bad_block", block.dump());
                return;
            }

            if (call.name == "ask_user")
            {
                BuiltinTools::AskUserRequest request;
                if (BuiltinTools::parseAskUser(block, request))
                {
                    // 记下来：本轮结束后要把它作为 tool_use / tool_result
                    // 写入历史，否则下一轮会因为 tool_result 找不到调用而报错。
                    pendingAskUser = request;
                    hasPendingAskUser = true;
                    if (cb)
                    {
                        nlohmann::json askEvent = {
                            {"toolUseId", request.toolUseId},
                            {"question", request.question},
                            {"allowFreeInput", request.allowFreeInput},
                            {"multi", request.maxSelections > 1},
                            {"placeholder", request.placeholder},
                        };
                        nlohmann::json optionsJson = nlohmann::json::array();
                        for (const auto &option : request.options)
                            optionsJson.push_back({{"label", option.label},
                                                   {"value", option.value},
                                                   {"description", option.description}});
                        askEvent["options"] = optionsJson;
                        cb(askEvent.dump(), AIStreamChannel::ASK_USER);
                    }
                    return;
                }
                // 参数坏了：不让界面弹面板，改走 CLIENT_TOOL，
                // 由执行方回一个“参数无效”的 tool_result，模型仍能继续。
                DebugLog::kv("ask_user: bad_input", rawInput);
            }

            // 非交互工具：先给思考流插一行，再把调用交给界面执行。
            // 与 Codex 的 tool loop 一致：assistant(tool_use) 停下 ->
            // 客户端执行 -> user(tool_result) -> 重新请求。
            nlohmann::json entry = {
                {"order", static_cast<int>(toolCallLog.size())},
                {"step", messagesToolStep + 1},
                {"mark", static_cast<int>(ToolMark::RUN)},
                {"title", BuiltinTools::clientToolTitle(call.name, call.input)},
                {"url", std::string()},
                {"toolUseId", call.toolUseId},
                {"done", true},
                {"sources", 0},
                {"reasoningAt", static_cast<int>(utf8CharCount(fullAssistantReasoning))},
            };
            std::string contentSnapshot, reasoningSnapshot;
            {
                std::lock_guard<std::mutex> lock(responseMutex);
                messagesToolStep++;
                entry["step"] = messagesToolStep;
                toolCallLog.push_back(entry);
                contentSnapshot = fullAssistantContent;
                reasoningSnapshot = fullAssistantReasoning;
            }
            publishAssistantNode(contentSnapshot, reasoningSnapshot);
            persistAssistantNode(contentSnapshot, reasoningSnapshot);
            if (cb)
            {
                cb(entry.dump(), AIStreamChannel::TOOL);
                nlohmann::json event = {
                    {"toolUseId", call.toolUseId},
                    {"name", call.name},
                    {"input", call.input},
                };
                cb(event.dump(), AIStreamChannel::CLIENT_TOOL);
            }

            hasPendingClientTool = true;
            return;
        }

        if (blockEvent.kind == MessagesProtocol::BlockEvent::CITATION)
        {
            // 引用只登记，不追加正文。界面折叠展示，正文保持干净。
            citations.emplace_back(blockEvent.title, blockEvent.url);
            return;
        }

        if (blockEvent.kind == MessagesProtocol::BlockEvent::TOOL_START)
        {
            ensureAssistantNode();
            messagesToolStep++;
            nlohmann::json entry = {
                {"order", static_cast<int>(toolCallLog.size())},
                {"step", messagesToolStep},
                {"mark", static_cast<int>(markFromAction(blockEvent.action))},
                // open_page 的调用块里只有 URL，标题要等结果块；此处留空，
                // 否则会把链接当标题存下来，界面只能显示“页面”。
                {"title", blockEvent.action == "open_page" ? std::string() : blockEvent.query},
                {"url", blockEvent.url},
                {"toolUseId", blockEvent.toolUseId},
                {"done", false},
                {"sources", 0},
                {"reasoningAt", static_cast<int>(utf8CharCount(fullAssistantReasoning))},
            };
            std::string contentSnapshot, reasoningSnapshot;
            {
                // 工具行也要在与文本追加同一把锁下入表：否则 entry 里的
                // reasoningAt 可能对应到已被追加过的正文，界面就把工具行插错位置。
                std::lock_guard<std::mutex> lock(responseMutex);
                toolCallLog.push_back(entry);
                contentSnapshot = fullAssistantContent;
                reasoningSnapshot = fullAssistantReasoning;
            }

            // 工具事件立即落库：这是“事件”不是文本，不能等字数阈值
            publishAssistantNode(contentSnapshot, reasoningSnapshot);
            persistAssistantNode(contentSnapshot, reasoningSnapshot);
            if (cb)
                cb(entry.dump(), AIStreamChannel::TOOL);
            return;
        }

        if (blockEvent.kind == MessagesProtocol::BlockEvent::TOOL_RESULT)
        {
            // 结果块到达：回填标题与来源数。
            //
            // 服务端会一次下发多个 open_page，结果块随之乱序返回，
            // 每条结果都带 tool_use_id。必须按 id 精确匹配，
            // 只取“最近一条未完成”会把标题贴到错误的行上。
            nlohmann::json *target = nullptr;
            if (!blockEvent.toolUseId.empty())
            {
                for (auto &item : toolCallLog)
                    if (jsonStringOrEmpty(item, "toolUseId") == blockEvent.toolUseId)
                    {
                        target = &item;
                        break;
                    }
            }
            if (!target)
            {
                // 没有 id（如 content_block_stop）时退回最近一条未完成的
                for (auto item = toolCallLog.rbegin(); item != toolCallLog.rend(); ++item)
                    if (!item->value("done", false))
                    {
                        target = &(*item);
                        break;
                    }
            }
            if (target)
            {
                (*target)["done"] = true;
                if (blockEvent.sources > 0)
                    (*target)["sources"] = blockEvent.sources;
                if (!blockEvent.title.empty())
                    (*target)["title"] = blockEvent.title;

                std::string contentSnapshot, reasoningSnapshot, targetJson;
                {
                    std::lock_guard<std::mutex> lock(responseMutex);
                    contentSnapshot = fullAssistantContent;
                    reasoningSnapshot = fullAssistantReasoning;
                    targetJson = target->dump();
                }
                publishAssistantNode(contentSnapshot, reasoningSnapshot);
                persistAssistantNode(contentSnapshot, reasoningSnapshot);
                if (cb)
                    cb(targetJson, AIStreamChannel::TOOL);
            }
            return;
        }
    };

    StreamCallback packedStreamCallback = [&](const std::string &chunk)
    {
        if (cancellationToken->load())
        {
            wasCancelled.store(true);
            finalStopReason.store(static_cast<int>(ConversationNode::STOP_REASON_USER_STOPPED));
            return;
        }

        if (chunk.empty() || chunk == "[DONE]")
            return;

        nlohmann::json chunkJson;
        try
        {
            chunkJson = nlohmann::json::parse(chunk);
        }
        catch (const nlohmann::json::parse_error &)
        {
            return;
        }

        // 流中出现的错误对象必须冒泡，否则界面会停在“正在生成”。
        if (chunkJson.contains("error") && chunkJson["error"].is_object())
        {
            auto &error = chunkJson["error"];
            std::string message = jsonStringOrEmpty(error, "message");
            if (message.empty())
                message = "服务端返回错误";
            throw std::runtime_error(message);
        }

        // ── Messages API（Anthropic 兼容）事件 ──────────────────────
        // 这套协议的 content_block 序列天然交错，工具调用在生成过程中
        // 就能逐块到达，界面得以实时插入而不必等流结束。
        if (chunkJson.contains("type") && chunkJson["type"].is_string())
        {
            handleMessagesEvent(chunkJson, streamCallback);
            return;
        }

        if (!chunkJson.contains("choices") || !chunkJson["choices"].is_array() || chunkJson["choices"].empty())
            return;
        auto choice = chunkJson["choices"][0];

        if (choice.contains("finish_reason") && choice["finish_reason"].is_string())
        {
            std::string finishReason = choice["finish_reason"];
            if (finishReason == "stop")
                finalStopReason.store(static_cast<int>(ConversationNode::STOP_REASON_STOP));
            else if (finishReason == "length")
                finalStopReason.store(static_cast<int>(ConversationNode::STOP_REASON_LENGTH));
            else if (finishReason == "content_filter")
                finalStopReason.store(static_cast<int>(ConversationNode::STOP_REASON_CONTENT_FILTER));
            else if (finishReason == "tool_calls" || finishReason == "insufficient_system_resource")
                finalStopReason.store(static_cast<int>(ConversationNode::STOP_REASON_ERROR));
            else
                finalStopReason.store(static_cast<int>(ConversationNode::STOP_REASON_ERROR));
        }

        // chat/completions 的 usage 出现在最后一个 chunk（choices 可能为空）。
        if (chunkJson.contains("usage") && !chunkJson["usage"].is_null())
        {
            std::lock_guard<std::mutex> lock(responseMutex);
            Usage::applyUsage(chunkJson["usage"], usageCost);
        }

        if (!choice.contains("delta") || !choice["delta"].is_object())
            return;
        auto &delta = choice["delta"];

        std::string reasoningPiece, contentPiece;
        if (delta.contains("reasoning_content") && delta["reasoning_content"].is_string())
            reasoningPiece = delta["reasoning_content"].get<std::string>();
        if (delta.contains("content") && delta["content"].is_string())
            contentPiece = delta["content"].get<std::string>();

        // 服务端工具调用：搜索、打开页面等。逐条解析成活动记录，
        // 通过 TOOL 频道推给界面，让用户看到“搜了什么”。
        std::vector<ToolActivity> toolActivities;
        if (delta.contains("server_tool_calls") && delta["server_tool_calls"].is_array())
        {
            for (const auto &group : delta["server_tool_calls"])
            {
                if (!group.is_object() || !group.contains("calls") || !group["calls"].is_array())
                    continue;
                int outerIndex = group.contains("index") && group["index"].is_number_integer()
                                     ? group["index"].get<int>()
                                     : 0;
                for (const auto &call : group["calls"])
                {
                    ToolActivity activity = ToolActivity::fromJson(call, outerIndex);
                    toolActivities.push_back(activity);
                    if (activity.mark == ToolMark::SEARCH && !activity.title.empty())
                        searchedQueries.push_back(activity.title);

                    // 同 step 的重复上报就地覆盖，避免界面和历史里出现重复行。
                    // order 记录到达顺序，界面按它排列，不依赖字数偏移
                    // （思考可能被截断，字数偏移不可靠）。
                    nlohmann::json entry = {
                        {"order", static_cast<int>(toolCallLog.size())},
                        {"step", activity.step},
                        {"mark", static_cast<int>(activity.mark)},
                        {"title", activity.title},
                        {"url", activity.url},
                        {"done", activity.done},
                        {"sources", activity.sources},
                        {"reasoningAt", static_cast<int>(utf8CharCount(fullAssistantReasoning))},
                    };
                    bool replaced = false;
                    for (auto &existing : toolCallLog)
                        if (existing.contains("step") && existing["step"] == activity.step)
                        {
                            // 保留已经拿到的查询词和来源数，只更新完成态。
                            if (entry["title"].get<std::string>().empty())
                                entry["title"] = existing.value("title", std::string());
                            if (entry["sources"].get<int>() == 0)
                                entry["sources"] = existing.value("sources", 0);
                            // 顺序号沿用首次分配，覆盖时不能变
                            entry["order"] = existing.value("order", 0);
                            existing = entry;
                            replaced = true;
                            break;
                        }
                    if (!replaced)
                        toolCallLog.push_back(entry);
                }
            }
        }

        bool hasCitations = false;
        if (delta.contains("annotations") && delta["annotations"].is_array())
        {
            for (const auto &annotation : delta["annotations"])
            {
                if (!annotation.contains("url_citation") || !annotation["url_citation"].is_object())
                    continue;
                const auto &citation = annotation["url_citation"];
                std::string url = jsonStringOrEmpty(citation, "url");
                if (url.empty())
                    continue;
                citations.emplace_back(jsonStringOrEmpty(citation, "title"), url);
                hasCitations = true;
            }
        }

        if (reasoningPiece.empty() && contentPiece.empty() && !hasCitations && toolActivities.empty())
            return;

        bool startedNow = false;
        size_t totalSize = 0;
        bool shouldPersist = false;
        {
            std::lock_guard<std::mutex> lock(responseMutex);
            startedNow = !responseStarted.load();
            responseStarted.store(true);
            if (startedNow)
                ensureAssistantNode();
            fullAssistantReasoning += reasoningPiece;
            fullAssistantContent += contentPiece;

            // 首个增量（含思考）到达即记录 ttft：这是用户真正感知到的
            // “开始有反应”的时刻，比等正文更贴近体感。
            if (!ttftRecorded && (!reasoningPiece.empty() || !contentPiece.empty()))
            {
                ttftRecorded = true;
                usageCost.ttftMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                       std::chrono::steady_clock::now() - requestStart)
                                       .count();
            }

            // 首个增量必须落库一次，保证中途崩溃时已有节点；之后按累计长度
            // 分批持久化，避免每个 token 都重写整张表。
            totalSize = fullAssistantContent.size() + fullAssistantReasoning.size();
            // 工具调用是“事件”而非文本增量，必须立即落库：
            // 否则要等正文再攒够 PERSIST_EVERY_CHARS 字，界面重进才看得到。
            shouldPersist = startedNow || !toolActivities.empty()
                || totalSize - lastPersistedSize >= PERSIST_EVERY_CHARS;
        }

        if (shouldPersist)
        {
            std::string contentSnapshot, reasoningSnapshot;
            {
                std::lock_guard<std::mutex> lock(responseMutex);
                contentSnapshot = fullAssistantContent;
                reasoningSnapshot = fullAssistantReasoning;
                lastPersistedSize = totalSize;
            }
            publishAssistantNode(contentSnapshot, reasoningSnapshot);
            persistAssistantNode(contentSnapshot, reasoningSnapshot);
        }

        if (streamCallback)
        {
            // 两个频道分开推送：思考增量走 reasoning，正文增量走 content，
            // 前端据此画出思考区和正文分界线。
            if (!reasoningPiece.empty())
                streamCallback(reasoningPiece, AIStreamChannel::REASONING);
            if (!contentPiece.empty())
                streamCallback(contentPiece, AIStreamChannel::CONTENT);
            for (const auto &activity : toolActivities)
            {
                nlohmann::json toolEvent = {
                    {"order", static_cast<int>(toolCallLog.size())},
                    {"step", activity.step},
                    {"mark", static_cast<int>(activity.mark)},
                    {"title", activity.title},
                    {"url", activity.url},
                    {"done", activity.done},
                    {"sources", activity.sources},
                    // 该调用发生时已累积的推理字数，界面据此把工具行插到对应位置。
                    {"reasoningAt", static_cast<int>(utf8CharCount(fullAssistantReasoning))},
                };
                streamCallback(toolEvent.dump(), AIStreamChannel::TOOL);
            }
        }
    };

    // 注：早期在 chat/completions 下为“让用户尽早看到检索反馈”，
    // 会在请求前推一条假的 SEARCH 占位事件。Messages 协议本身就把
    // 工具调用按真实时序逐块下发，那条占位既不是真实调用、
    // 又会在界面上留下一条永远不结束的“搜索中”，已移除。

    std::exception_ptr streamError = nullptr;
    Response response(0, "");
    try
    {
        // 协议由用户选择，不做自动探测。
        std::string requestUrl = currentBaseUrl;
        if (requestUrl.empty() || requestUrl.back() != '/')
            requestUrl += '/';
        requestUrl += currentProtocol == 1 ? "anthropic/v1/messages" : "chat/completions";

        // Messages 用 x-api-key，Chat Completions 用 Bearer。
        std::string authHeader = currentProtocol == 1 ? "x-api-key" : "Authorization";
        std::string authValue = currentProtocol == 1 ? currentApiKey : "Bearer " + currentApiKey;

        response = Fetch::fetch(requestUrl,
                                FetchOptions("POST",
                                             {{"Content-Type", "application/json"},
                                              {authHeader, authValue},
                                              {"anthropic-version", "2023-06-01"},
                                              {"Accept", "text/event-stream"}},
                                             requestJson.dump(),
                                             true,
                                             packedStreamCallback,
                                             0,
                                             cancellationToken));
    }
    catch (...)
    {
        streamError = std::current_exception();
    }
    {
        std::lock_guard<std::mutex> cancelLock(requestCancelMutex);
        currentRequestCancelled = nullptr;
    }

    // saveConversation 会取 stateMutex；responseMutex 只在读取/写入累计文本时持有，
    // 两个锁不嵌套，避免与流式回调形成锁顺序反转。
    std::unique_lock<std::mutex> responseLock(responseMutex);

    // 失败时把已经收到的内容落库，避免整段输出丢失。
    if (streamError)
    {
        publishAssistantNode(fullAssistantContent, fullAssistantReasoning);
        persistAssistantNode(fullAssistantContent, fullAssistantReasoning);
        responseLock.unlock();
        try
        {
            std::rethrow_exception(streamError);
        }
        catch (const std::exception &e)
        {
            DebugLog::kv("done: stream_error", e.what());
            throw;
        }
        catch (...)
        {
            DebugLog::line("done: stream_error=unknown");
            throw;
        }
    }

    if (wasCancelled.load() || cancellationToken->load())
    {
        finalStopReason.store(static_cast<int>(ConversationNode::STOP_REASON_USER_STOPPED));
    }
    else if (!response.isOk())
    {
        DebugLog::kvi("done: http_error", static_cast<long long>(response.status));
        publishAssistantNode(fullAssistantContent, fullAssistantReasoning);
        persistAssistantNode(fullAssistantContent, fullAssistantReasoning);
        responseLock.unlock();
        THROW_NETWORK_ERROR(response.status);
    }

    if (!responseStarted.load())
    {
        // 没有任何正文增量：不创建空节点，直接回报给界面。
        if (finalStopReason.load() == static_cast<int>(ConversationNode::STOP_REASON_NONE))
            finalStopReason.store(static_cast<int>(ConversationNode::STOP_REASON_ERROR));
        return "";
    }

    if (finalStopReason.load() == static_cast<int>(ConversationNode::STOP_REASON_NONE))
        finalStopReason.store(static_cast<int>(ConversationNode::STOP_REASON_DONE));

    // 参考来源不再拼进正文：绝大多数时候用户不看，界面默认折叠。
    std::string answer = fullAssistantContent;
    if (!citations.empty())
        citationLog = buildCitationsJson(citations);

    publishAssistantNode(fullAssistantContent, fullAssistantReasoning);
    // 先把要返回的正文拷出来，再解锁：解锁后 fullAssistantContent 仍可能被
    // 收尾中的回调线程写入，直接用会导致返回值被截断。
    const std::string finalContent = fullAssistantContent;
    const std::string finalReasoning = fullAssistantReasoning;
    responseLock.unlock();

    // 最后一段增量往往不足一个 PERSIST_EVERY_CHARS，只在内存里。
    // 结束前必须补写一次库，否则界面刷新/重进看到的就是“短了一截”的正文。
    // 注意：curl 的工作线程可能仍在这个函数返回前做收尾，
    // 必须在 responseMutex 保护下取快照，否则读到的是被并发改写的字符串。
    {
        std::lock_guard<std::mutex> finishLock(responseMutex);
        persistAssistantNode(finalContent, finalReasoning);
    }
    {
        std::unique_lock<std::shared_mutex> stateLock(stateMutex);
        ConversationNode *assistantNode = findNode(assistantNodeId);
        if (assistantNode)
        {
            assistantNode->stopReason = static_cast<ConversationNode::STOP_REASON>(finalStopReason.load());
            // 纯 ask_user 响应可能没有任何正文：把问题本身放进 content，
            // 仅用于界面展示（回放时 raw_blocks 优先，不会把这句话再发给模型）。
            // 否则历史里会留下一个空白气泡，用户看不出模型问过什么。
            if (hasPendingAskUser && assistantNode->content.empty() && !pendingAskUser.question.empty())
                assistantNode->content = pendingAskUser.question;
            // 保存原始 content 块：思考模式下续答必须原样回传，
            // 缺 thinking/signature 会被服务端判为非法请求。
            if (!rawContentBlocks.empty())
            {
                if (continuingAssistant)
                {
                    // 续答的 assistant 块追加到已有转录末尾（前面是
                    // assistant(tool_use) + user(tool_result) 往返）。
                    nlohmann::json transcript = continuationTranscript;
                    transcript["messages"].push_back(
                        {{"role", "assistant"}, {"content", rawContentBlocks}});
                    assistantNode->rawBlocks = transcript.dump();
                }
                else
                {
                    assistantNode->rawBlocks = rawContentBlocks.dump();
                }
            }
        }
    }
    saveConversation();

    // 结算用量与费用。放在 return 之前、saveConversation 之后：
    // 节点已经落库，这里只需把 usage 写回同一条记录。
    {
        std::lock_guard<std::mutex> usageLock(responseMutex);
        usageCost.totalMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                std::chrono::steady_clock::now() - requestStart)
                                .count();
        usageCost.outputChars = static_cast<long long>(utf8CharCount(finalContent));
        Usage::applyPricing(usageCost, model);
    }
    if (!assistantNodeId.empty() && usageCost.hasData())
    {
        std::unique_lock<std::shared_mutex> stateLock(stateMutex);
        ConversationNode *assistantNode = findNode(assistantNodeId);
        if (assistantNode)
            assistantNode->usage = usageCost.toJson();
    }
    saveConversation();

    DebugLog::kv("done: stop_reason", std::to_string(finalStopReason.load()));
    DebugLog::kv("done: usage", usageCost.summary());
    DebugLog::kvi("done: started", responseStarted.load() ? 1 : 0);
    DebugLog::kvi("done: content_chars_final", static_cast<long long>(utf8CharCount(finalContent)));
    DebugLog::kvi("done: content_bytes", static_cast<long long>(fullAssistantContent.size()));
    DebugLog::kvi("done: reasoning_bytes", static_cast<long long>(fullAssistantReasoning.size()));

    if (awaitingClientTool.load())
    {
        // 这一轮还没结束：等用户回答内置工具后再继续，
        // 现在命名会把“待澄清的问题”当成主题，标题会很难看。
        DebugLog::kv("done: awaiting",
                     hasPendingAskUser ? "ask_user"
                                       : (hasPendingClientTool ? "client_tool" : "unknown"));
        return answer;
    }

    // 首轮问答结束后自动命名对话：此时才够判断整段在聊什么。
    // 放到返回前同步执行，失败也只是保留原标题。
    autoNameConversation();

    return answer;
}

void AI::submitAskUser(const std::string &toolUseId, const std::vector<std::string> &values,
                       const std::string &freeText,
                       const std::vector<BuiltinTools::ToolResult> &extraResults)
{
    // 用户回答内置工具提问后，做两件事：
    //   1) 把这次交互记录成一条**独立的用户节点**，内容就是用户的选择，
    //      界面按「追问回答」样式渲染（不去改动原来那条 assistant 消息）；
    //   2) 在 toolCalls 里存 tool_use + tool_result 的完整消息对，
    //      下一轮请求必须带上它们，否则服务端会因为 tool_result
    //      找不到对应调用而直接报 400。
    if (toolUseId.empty())
        return;

    const std::string resultText = BuiltinTools::buildResultText(values, freeText);

    nlohmann::json messages = nlohmann::json::array();
    BuiltinTools::AskUserRequest request;
    request.toolUseId = toolUseId;
    BuiltinTools::appendToolExchange(messages, request, resultText, extraResults);

    std::unique_lock<std::shared_mutex> stateLock(stateMutex);
    std::string nodeId = strUtils::randomId();
    ConversationNode *parent = findNode(currentNodeId);
    if (parent)
        parent->childIds.push_back(nodeId);

    // content 直接放用户的答案本身（不再加「已作答：」前缀），
    // 界面自己会加「追问」标记，这样历史里读起来更自然。
    auto node = std::make_unique<ConversationNode>(
        nodeId, ConversationNode::ROLE_USER, resultText, currentNodeId);
    // toolCalls 非空即表示「这是一条追问回答」，界面据此选样式。
    node->toolCalls = messages.dump();
    nodeMap[nodeId] = std::move(node);
    currentNodeId = nodeId;
    stateLock.unlock();
    saveConversation();
}

void AI::submitToolResults(const std::vector<BuiltinTools::ToolResult> &results)
{
    // 自动工具（count_text 等）执行完后的闭环：
    // 把 tool_result 追加到当前 assistant 节点的原始转录里，不新增可见节点。
    // 下一次 generateResponse() 会在同一个父节点下创建新的 assistant 节点，
    // 请求序列因此是 assistant(tool_use) -> user(tool_result) -> assistant。
    if (results.empty())
        return;

    std::unique_lock<std::shared_mutex> stateLock(stateMutex);
    ConversationNode *assistant = findNode(currentNodeId);
    // 当前节点理论上就是发起工具调用的 assistant；若被切到别处，
    // 沿父链向上找最近的一条 assistant，避免把结果挂错节点。
    for (int guard = 0; assistant && assistant->role != ConversationNode::ROLE_ASSISTANT
                           && guard < 100;
         ++guard)
        assistant = findNode(assistant->parentId);
    if (!assistant)
    {
        stateLock.unlock();
        DebugLog::line("client_tool: result dropped (no assistant node)");
        return;
    }

    nlohmann::json rawBlocks = nlohmann::json::array();
    if (!assistant->rawBlocks.empty())
    {
        try
        {
            rawBlocks = nlohmann::json::parse(assistant->rawBlocks);
        }
        catch (const nlohmann::json::parse_error &)
        {
            DebugLog::kv("client_tool: bad_raw_blocks", assistant->rawBlocks.substr(0, 80));
        }
    }
    if (rawBlocks.is_null() || rawBlocks.empty())
        DebugLog::line("client_tool: missing tool_use blocks, transcript starts empty");

    for (const auto &result : results)
        DebugLog::kv("client_tool: result", result.toolUseId + " (" +
                                                 std::to_string(result.content.size()) + " bytes)");

    assistant->rawBlocks = BuiltinTools::appendToolResults(rawBlocks, results).dump();
    assistant->stopReason = ConversationNode::STOP_REASON_STOP;
    stateLock.unlock();
    saveConversation();
}

void AI::autoNameConversation()
{
    std::string userText, assistantText, currentConversationId;
    {
        std::shared_lock<std::shared_mutex> stateLock(stateMutex);
        currentConversationId = conversationId;
        for (const auto &node : getPathFromRoot(currentNodeId))
        {
            if (node.role == ConversationNode::ROLE_USER && userText.empty())
                userText = node.content;
            if (node.role == ConversationNode::ROLE_ASSISTANT)
                assistantText = node.content;
        }
    }
    if (currentConversationId.empty() || userText.empty())
        return;

    std::string currentApiKey, currentBaseUrl, currentModel;

    {
        std::lock_guard<std::mutex> settingsLock(settingsMutex);
        currentApiKey = apiKey;
        currentBaseUrl = baseUrl;
        currentModel = model;
    }
    if (currentBaseUrl.empty() || currentApiKey.empty())
        return;

    // 只取前若干字，够模型判断主题即可，省流量也省时间。
    auto cut = [](const std::string &text, size_t limit)
    {
        if (text.size() <= limit)
            return text;
        size_t end = limit;
        // 不能切断 UTF-8 多字节序列
        while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80)
            --end;
        return text.substr(0, end);
    };

    nlohmann::json request;
    request["model"] = currentModel;
    // 32 个 token 对中文标题太紧：模型会先吐一点寒暄再写标题，
    // 结果被 max_tokens 截在半个词上，随后又被长度校验丢弃，标题就永远不更新。
    request["max_tokens"] = 64;
    request["temperature"] = 0.3;
    request["stream"] = false;
    // 关掉思考：命名只需要一句摘要，开思考会先消耗完整段推理，
    // 64 个 token 全花在思考上，content 直接是空的。
    request["thinking"] = {{"type", "disabled"}};
    request["messages"] = nlohmann::json::array({
        {{"role", "system"},
         {"content", "用不超过 12 个字概括这段对话的主题，只输出标题本身，"
                     "不要引号、不要句号、不要解释、不要 Markdown。"}},
        {{"role", "user"}, {"content", cut(userText, 400)}},
    });
    if (!assistantText.empty())
        request["messages"].push_back({{"role", "assistant"}, {"content", cut(assistantText, 400)}});

    DebugLog::kv("name: start", currentBaseUrl + " chat/completions");
    try
    {
        std::string requestUrl = currentBaseUrl;
        if (requestUrl.empty() || requestUrl.back() != '/')
            requestUrl += '/';
        // 自动命名是内部调用，固定用 chat/completions：请求体简单，
        // 且不需要思考与工具，响应快。
        requestUrl += "chat/completions";

        Response response = Fetch::fetch(requestUrl,
                                         FetchOptions("POST",
                                                      {{"Content-Type", "application/json"},
                                                       {"Authorization", "Bearer " + currentApiKey}},
                                                      request.dump(),
                                                      false, nullptr, FETCH_TIMEOUT));
        if (!response.isOk())
        {
            DebugLog::kvi("name: http_failed", static_cast<long long>(response.status));
            return;
        }

        nlohmann::json body = response.json();
        if (!body.contains("choices") || !body["choices"].is_array() || body["choices"].empty())
        {
            DebugLog::kv("name: no_choices", response.body.substr(0, 300));
            return;
        }
        const auto &message = body["choices"][0];
        if (!message.contains("message") || !message["message"].is_object())
        {
            DebugLog::kv("name: no_message", message.dump().substr(0, 300));
            return;
        }
        std::string title = jsonStringOrEmpty(message["message"], "content");
        // 服务端把标题写进 reasoning_content 时也接受，避免“返回了内容却判定为空”。
        if (strUtils::trim(title).empty())
            title = jsonStringOrEmpty(message["message"], "reasoning_content");
        // 只去掉成对的引号/书名号：旧写法按字节长度无条件切首尾，
        // 遇到单边引号会把真正的第一个字吃掉，标题看起来就像“没变”或乱码。
        title = strUtils::trim(title);
        static const std::pair<const char *, const char *> wrappers[] = {
            {"\"", "\""}, {"「", "」"}, {"“", "”"},
            {"'", "'"}, {"《", "》"}, {"`", "`"},
        };
        for (const auto &wrapper : wrappers)
        {
            const size_t openLen = std::strlen(wrapper.first);
            const size_t closeLen = std::strlen(wrapper.second);
            if (title.size() >= openLen + closeLen
                && title.compare(0, openLen, wrapper.first) == 0
                && title.compare(title.size() - closeLen, closeLen, wrapper.second) == 0)
            {
                title = strUtils::trim(title.substr(openLen, title.size() - openLen - closeLen));
                break;
            }
        }
        // 取第一行：模型偶尔会补一行解释。
        const size_t lineBreak = title.find('\n');
        if (lineBreak != std::string::npos)
            title = strUtils::trim(title.substr(0, lineBreak));
        if (title.empty() || utf8CharCount(title) > 30)
        {
            DebugLog::kv("name: rejected", title);
            return;
        }

        {
            std::lock_guard<std::mutex> conversationLock(conversationMutex);
            conversationManager.updateConversationTitle(currentConversationId, title);
        }
        DebugLog::kv("name: applied", title);
    }
    catch (const std::exception &e)
    {
        // 自动命名是锦上添花，任何异常都不应影响主流程；但必须留痕，
        // 否则“标题没变”永远分不清是接口失败还是异常被吞。
        DebugLog::kv("name: exception", e.what());
    }
    catch (...)
    {
        DebugLog::kv("name: exception", "unknown");
    }
}

std::string AI::buildContextInjection()
{
    // 模型没有时钟，不知道“今天”是哪天。这里把本地时间作为一条系统消息注入，
    // 并明确要求不要复述，避免回答里出现“现在是 X 点”这类冗余开场。
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    if (localtime_r(&now, &local) == nullptr)
        return {};

    static const char *const weekdays[] = {"周日", "周一", "周二", "周三", "周四", "周五", "周六"};
    char buffer[64] = {0};
    std::snprintf(buffer, sizeof(buffer), "%04d-%02d-%02d %02d:%02d %s",
                  local.tm_year + 1900, local.tm_mon + 1, local.tm_mday,
                  local.tm_hour, local.tm_min,
                  weekdays[(local.tm_wday + 7) % 7]);

    // 每轮都附带，措辞尽量短：说明依据 + 要求不复述。
    std::string context = "当前本地时间 ";
    context += buffer;
    context += "，请以此为准推算，无需复述。";
    return context;
}

std::string AI::buildCitationsJson(const std::vector<std::pair<std::string, std::string>> &citations)
{
    // 同一 URL 只留一条，最多 10 条，避免长回答里来源列表膨胀。
    std::vector<std::pair<std::string, std::string>> unique;
    for (const auto &citation : citations)
    {
        bool seen = false;
        for (const auto &existing : unique)
            if (existing.second == citation.second)
            {
                seen = true;
                break;
            }
        if (!seen && !citation.second.empty())
            unique.push_back(citation);
        if (unique.size() >= 10)
            break;
    }
    if (unique.empty())
        return "";

    // 输出 [{title, url}]，由界面决定折叠方式，正文里不再插入来源段落。
    nlohmann::json list = nlohmann::json::array();
    for (const auto &item : unique)
        list.push_back({{"title", item.first}, {"url", item.second}});
    return list.dump();
}

void AI::stopGeneration()
{
    std::lock_guard<std::mutex> cancelLock(requestCancelMutex);
    if (currentRequestCancelled)
        currentRequestCancelled->store(true);
}

std::vector<std::string> AI::getModels()
{
    std::string currentApiKey, currentBaseUrl;
    {
        std::lock_guard<std::mutex> settingsLock(settingsMutex);
        currentApiKey = apiKey;
        currentBaseUrl = baseUrl;
    }

    if (currentBaseUrl.empty())
        return {};

    Response response = Fetch::fetch(currentBaseUrl + "models",
                                     FetchOptions("GET",
                                                  {{"Authorization", "Bearer " + currentApiKey}},
                                                  "", false, nullptr, FETCH_TIMEOUT));
    if (!response.isOk())
        THROW_NETWORK_ERROR(response.status);

    // 服务端可能返回错误对象或结构不同的 JSON；这里逐层判断，
    // 避免 at() 抛异常穿透到 JS 线程直接终止进程。
    nlohmann::json responseJson = response.json();
    std::vector<std::string> modelIds;
    if (!responseJson.is_object() || !responseJson.contains("data") || !responseJson["data"].is_array())
        return modelIds;
    for (const auto &model : responseJson["data"])
    {
        if (!model.is_object() || !model.contains("id") || !model["id"].is_string())
            continue;
        modelIds.push_back(model["id"].get<std::string>());
    }
    return modelIds;
}

float AI::getUserBalance()
{
    std::string currentApiKey, currentBaseUrl;
    {
        std::lock_guard<std::mutex> settingsLock(settingsMutex);
        currentApiKey = apiKey;
        currentBaseUrl = baseUrl;
    }

    if (currentBaseUrl.empty())
        return 0.0f;

    Response response = Fetch::fetch(currentBaseUrl + "user/balance",
                                     FetchOptions("GET",
                                                  {{"Authorization", "Bearer " + currentApiKey}},
                                                  "", false, nullptr, FETCH_TIMEOUT));
    if (!response.isOk())
        THROW_NETWORK_ERROR(response.status);

    // 同上：非预期结构直接按 0 处理，不抛异常。
    nlohmann::json responseJson = response.json();
    if (!responseJson.is_object() || !responseJson.contains("balance_infos") ||
        !responseJson["balance_infos"].is_array())
        return 0.0f;

    for (const auto &balanceInfo : responseJson["balance_infos"])
    {
        if (!balanceInfo.is_object())
            continue;
        if (!balanceInfo.contains("currency") || balanceInfo["currency"] != "CNY")
            continue;
        if (!balanceInfo.contains("total_balance"))
            continue;
        const auto &total = balanceInfo["total_balance"];
        std::string raw = total.is_string() ? total.get<std::string>()
                                            : total.is_number() ? std::to_string(total.get<double>())
                                                                : std::string();
        if (raw.empty())
            continue;
        try
        {
            return std::stof(raw);
        }
        catch (const std::exception &)
        {
            return 0.0f;
        }
    }
    return 0.0f;
}
