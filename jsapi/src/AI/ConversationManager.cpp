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

#include "ConversationManager.hpp"
#include "ConversationNode.hpp"
#include "strUtils.hpp"
#include <cstring>

namespace
{
// 历史数据可能因旧版本写入空值或非数字，std::stoi/stoll/stod 会直接抛异常。
// 统一走安全解析，坏数据退回默认值而不是让应用闪退。
int safeInt(const std::string &value, int fallback = 0)
{
    try
    {
        return std::stoi(value);
    }
    catch (const std::exception &)
    {
        return fallback;
    }
}

long long safeLongLong(const std::string &value, long long fallback = 0)
{
    try
    {
        return std::stoll(value);
    }
    catch (const std::exception &)
    {
        return fallback;
    }
}

double safeDouble(const std::string &value, double fallback = 0.0)
{
    try
    {
        return std::stod(value);
    }
    catch (const std::exception &)
    {
        return fallback;
    }
}

// 列缺失时 at() 会抛 out_of_range，统一退回空串。
std::string safeString(const std::unordered_map<std::string, std::string> &row,
                       const std::string &key)
{
    auto it = row.find(key);
    return it == row.end() ? std::string() : it->second;
}
} // namespace
#include <chrono>
#include <algorithm>
#include <stdexcept>

ConversationManager::ConversationManager() : database("/userdisk/database/langningchen-ai.db")
{
    database.table("conversations")
        .column("id", TABLE::TEXT, TABLE::PRIMARY_KEY)
        .column("title", TABLE::TEXT, TABLE::NOT_NULL)
        .column("created_at", TABLE::INTEGER, TABLE::NOT_NULL)
        .column("updated_at", TABLE::INTEGER, TABLE::NOT_NULL)
        .execute();
    database.table("conversation_nodes")
        .column("id", TABLE::TEXT, TABLE::PRIMARY_KEY)
        .column("conversation_id", TABLE::TEXT, TABLE::NOT_NULL)
        .column("parent_id", TABLE::TEXT)
        .column("role", TABLE::INTEGER, TABLE::NOT_NULL)
        .column("content", TABLE::TEXT, TABLE::NOT_NULL)
        .column("reasoning", TABLE::TEXT, TABLE::NOT_NULL)
        .column("tool_calls", TABLE::TEXT, TABLE::NOT_NULL)
        .column("citations", TABLE::TEXT, TABLE::NOT_NULL)
        .column("usage", TABLE::TEXT, TABLE::NOT_NULL)
        .column("raw_blocks", TABLE::TEXT, TABLE::NOT_NULL)
        .column("stop_reason", TABLE::INTEGER, TABLE::NOT_NULL)
        .column("created_at", TABLE::INTEGER, TABLE::NOT_NULL)
        .execute();
    database.table("api_settings")
        .column("id", TABLE::TEXT, TABLE::PRIMARY_KEY)
        .column("api_key", TABLE::TEXT, TABLE::NOT_NULL)
        .column("base_url", TABLE::TEXT, TABLE::NOT_NULL)
        .column("model", TABLE::TEXT)
        .column("max_tokens", TABLE::INTEGER, TABLE::NOT_NULL)
        .column("temperature", TABLE::REAL, TABLE::NOT_NULL)
        .column("top_p", TABLE::REAL, TABLE::NOT_NULL)
        .column("system_prompt", TABLE::TEXT, TABLE::NOT_NULL)
        .column("web_search", TABLE::INTEGER, TABLE::NOT_NULL)
        .column("inject_time", TABLE::INTEGER, TABLE::NOT_NULL)
        .column("thinking_effort", TABLE::INTEGER, TABLE::NOT_NULL)
        .column("protocol", TABLE::INTEGER, TABLE::NOT_NULL)
        .column("ask_user", TABLE::INTEGER, TABLE::NOT_NULL)
        .execute();

    migrateLegacySchema();
}

void ConversationManager::migrateLegacySchema()
{
    std::lock_guard<std::mutex> lock(dbMutex);

    // 旧版本把思考内容和正文写在同一列，且没有 web_search 开关；
    // CREATE TABLE IF NOT EXISTS 不会补列，这里按需 ALTER。
    auto nodeColumns = tableColumns("conversation_nodes");
    if (nodeColumns.count("reasoning") == 0)
        database.exec("ALTER TABLE conversation_nodes ADD COLUMN reasoning TEXT NOT NULL DEFAULT ''");

    if (nodeColumns.count("tool_calls") == 0)
        database.exec("ALTER TABLE conversation_nodes ADD COLUMN tool_calls TEXT NOT NULL DEFAULT ''");

    if (nodeColumns.count("citations") == 0)
        database.exec("ALTER TABLE conversation_nodes ADD COLUMN citations TEXT NOT NULL DEFAULT ''");

    if (nodeColumns.count("usage") == 0)
        database.exec("ALTER TABLE conversation_nodes ADD COLUMN usage TEXT NOT NULL DEFAULT ''");

    if (nodeColumns.count("raw_blocks") == 0)
        database.exec("ALTER TABLE conversation_nodes ADD COLUMN raw_blocks TEXT NOT NULL DEFAULT ''");

    auto settingsColumns = tableColumns("api_settings");
    if (settingsColumns.count("web_search") == 0)
        database.exec("ALTER TABLE api_settings ADD COLUMN web_search INTEGER NOT NULL DEFAULT 1");
    if (settingsColumns.count("inject_time") == 0)
        database.exec("ALTER TABLE api_settings ADD COLUMN inject_time INTEGER NOT NULL DEFAULT 1");
    if (settingsColumns.count("thinking_effort") == 0)
        database.exec("ALTER TABLE api_settings ADD COLUMN thinking_effort INTEGER NOT NULL DEFAULT 2");
    if (settingsColumns.count("protocol") == 0)
        database.exec("ALTER TABLE api_settings ADD COLUMN protocol INTEGER NOT NULL DEFAULT 1");
    if (settingsColumns.count("ask_user") == 0)
        database.exec("ALTER TABLE api_settings ADD COLUMN ask_user INTEGER NOT NULL DEFAULT 1");

    // 老库里存的是用户手写的 system_prompt，改默认值对它无效，
    // 设置页看起来就像“提示词没更新”。这里一次性补上追问要求：
    // 以是否包含 ask_user 作为幂等标记，不会重复追加。
    {
        auto rows = database.select("api_settings").select("system_prompt").execute();
        for (const auto &row : rows)
        {
            const std::string prompt = safeString(row, "system_prompt");
            if (prompt.find("ask_user") != std::string::npos)
                continue;
            const std::string appended =
                prompt + "；当用户的需求含糊（没有说明主题、范围、时间、格式或目标）时，"
                         "先调用 ask_user 追问并给出候选项，不要凭猜测作答";
            database.update("api_settings")
                .set("system_prompt", appended)
                .where("id", "default")
                .execute();
        }
    }

    // 第二条迁移：要求模型把"后续可以问什么"也通过工具给成选项，
    // 而不是写进正文。老提示词里已经有 ask_user 字样，
    // 所以用另一个更具体的标记判断是否需要追加。
    {
        auto rows = database.select("api_settings").select("system_prompt").execute();
        for (const auto &row : rows)
        {
            const std::string prompt = safeString(row, "system_prompt");
            if (prompt.empty() || prompt.find("推荐接下来") != std::string::npos)
                continue;
            const std::string appended =
                prompt + "；回答结束时如果要推荐接下来可以问的问题，"
                         "也用 ask_user 把这些后续问题作为候选项给用户点选，不要写在正文里";
            database.update("api_settings")
                .set("system_prompt", appended)
                .where("id", "default")
                .execute();
        }
    }

    // 旧版把思考内容和正文写在同一列，且没有任何标识；
    // 优先使用显式分隔标记，否则按启发式边界拆分。
    if (!reasoningMigrated)
    {
        for (const auto &row : legacyAssistantContents())
        {
            size_t boundary = row.content.find(REASONING_SPLIT_MARKER);
            size_t skip = std::string(REASONING_SPLIT_MARKER).size();
            if (boundary == std::string::npos)
            {
                boundary = detectReasoningBoundary(row.content);
                skip = 0;
            }
            // 边界太靠前或太靠后都不可靠，宁可保留原样也不误拆。
            if (boundary == std::string::npos || boundary < 20 || row.content.size() - boundary < 20)
                continue;
            database.update("conversation_nodes")
                .set("reasoning", row.content.substr(0, boundary))
                .set("content", row.content.substr(boundary + skip))
                .where("id", row.id)
                .execute();
        }
        reasoningMigrated = true;
    }
}

size_t ConversationManager::detectReasoningBoundary(const std::string &content)
{
    // 思考段常用“最终/综上/简言之/因此”之类收尾，紧接着是正式回答。
    // 取最后一次出现的位置，避免正文里偶然提到这些词时误判。
    static const char *const cues[] = {
        "最终", "综上", "简言之", "因此", "所以", "最后",
        "回答", "答案", "结论",
    };
    size_t best = std::string::npos;
    for (const char *cue : cues)
    {
        size_t searchFrom = 0;
        size_t found = std::string::npos;
        while (true)
        {
            size_t position = content.find(cue, searchFrom);
            if (position == std::string::npos)
                break;
            found = position;
            searchFrom = position + std::strlen(cue);
        }
        if (found == std::string::npos)
            continue;
        // 边界落在句号/换行之后更自然。
        size_t boundary = found;
        // 中文全角标点是 3 字节：用单引号字符常量会变成多字符常量，
        // GCC 只取最后一个字节，边界判断因此失效。这里按字符串前缀比较。
        static const char *const trailings[] = {"。", "：", "；", "\n", ":", " "};
        bool advanced = true;
        while (advanced && boundary < content.size())
        {
            advanced = false;
            for (const char *trailing : trailings)
            {
                const size_t len = std::strlen(trailing);
                if (content.compare(boundary, len, trailing) == 0)
                {
                    boundary += len;
                    advanced = true;
                    break;
                }
            }
        }
        if (best == std::string::npos || boundary > best)
            best = boundary;
    }
    return best;
}

std::unordered_set<std::string> ConversationManager::tableColumns(const std::string &table)
{
    std::unordered_set<std::string> columns;
    for (const auto &row : database.query("PRAGMA table_info(\"" + table + "\")"))
    {
        auto it = row.find("name");
        if (it != row.end())
            columns.insert(it->second);
    }
    return columns;
}

std::vector<ConversationManager::LegacyAssistantRow> ConversationManager::legacyAssistantContents()
{
    std::vector<LegacyAssistantRow> rows;
    // 只取还没有 reasoning 的旧记录，避免重复迁移。
    for (const auto &row : database.query("SELECT id, content FROM conversation_nodes WHERE role = 1 AND (reasoning IS NULL OR reasoning = '')"))
        rows.push_back({safeString(row, "id"), safeString(row, "content")});
    return rows;
}

std::vector<ConversationInfo> ConversationManager::getConversationList()
{
    std::lock_guard<std::mutex> lock(dbMutex);
    std::vector<ConversationInfo> conversations;
    auto results = database.select("conversations")
                       .select("id")
                       .select("title")
                       .select("created_at")
                       .select("updated_at")
                       .order("updated_at", false)
                       .execute();
    for (const auto &row : results)
        conversations.push_back(ConversationInfo(
            safeString(row, "id"),
            safeString(row, "title"),
            safeLongLong(safeString(row, "created_at")),
            safeLongLong(safeString(row, "updated_at"))));
    return conversations;
}

void ConversationManager::createConversation(const std::string &title, std::string &outConversationId)
{
    std::lock_guard<std::mutex> lock(dbMutex);
    outConversationId = strUtils::randomId();
    auto currentTime = std::chrono::duration_cast<std::chrono::seconds>(
                           std::chrono::system_clock::now().time_since_epoch())
                           .count();
    database.insert("conversations")
        .value("id", outConversationId)
        .value("title", title)
        .value("created_at", currentTime)
        .value("updated_at", currentTime)
        .execute();
}
void ConversationManager::deleteConversation(const std::string &conversationId)
{
    std::lock_guard<std::mutex> lock(dbMutex);
    database.remove("conversation_nodes")
        .where("conversation_id", conversationId)
        .execute();
    database.remove("conversations")
        .where("id", conversationId)
        .execute();
}
void ConversationManager::updateConversationTitle(const std::string &conversationId, const std::string &title)
{
    std::lock_guard<std::mutex> lock(dbMutex);
    database.update("conversations")
        .set("title", title)
        .where("id", conversationId)
        .execute();
}

void ConversationManager::saveConversation(const std::string &conversationId,
                                           const std::unordered_map<std::string, std::unique_ptr<ConversationNode>> &nodeMap)
{
    std::lock_guard<std::mutex> lock(dbMutex);
    auto currentTime = std::chrono::duration_cast<std::chrono::seconds>(
                           std::chrono::system_clock::now().time_since_epoch())
                           .count();

    database.update("conversations")
        .set("updated_at", currentTime)
        .where("id", conversationId)
        .execute();

    database.remove("conversation_nodes")
        .where("conversation_id", conversationId)
        .execute();

    for (const auto &pair : nodeMap)
    {
        const auto &node = pair.second;
        if (!node)
            continue;
        // 空正文的 assistant 节点（例如首包只到 thinking、随后断流）不要写库：
        // 回放时它会被当成一条“空白回答”，用户看到的就是回答消失。
        // raw_blocks 也必须算“有内容”：模型只返回 tool_use、没有正文和
        // 思考时，toolCalls 可能是空的（例如纯 ask_user）。旧判断会把这种
        // 节点整条丢掉，下一轮的 tool_result 就找不到对应的 tool_use。
        if (node->role == ConversationNode::ROLE_ASSISTANT
            && node->content.empty() && node->reasoning.empty()
            && node->toolCalls.empty() && node->rawBlocks.empty())
            continue;

        database.insert("conversation_nodes")
            .value("id", node->id)
            .value("conversation_id", conversationId)
            .value("parent_id", node->parentId)
            .value("role", (int)node->role)
            .value("content", node->content)
            .value("reasoning", node->reasoning)
            .value("tool_calls", node->toolCalls)
            .value("citations", node->citations)
            .value("usage", node->usage)
            .value("raw_blocks", node->rawBlocks)
            .value("stop_reason", (int)node->stopReason)
            .value("created_at", currentTime)
            .execute();
    }
}
void ConversationManager::updateNodeContent(const std::string &nodeId, const std::string &content,
                                            const std::string &reasoning, const std::string &toolCalls,
                                            int stopReason, bool hasStopReason)
{
    std::lock_guard<std::mutex> lock(dbMutex);

    auto update = database.update("conversation_nodes")
                      .set("content", content)
                      .set("reasoning", reasoning)
                      .set("tool_calls", toolCalls)
                      .where("id", nodeId);
    if (hasStopReason)
        (void)update.set("stop_reason", stopReason);
    update.execute();
}

void ConversationManager::loadConversation(const std::string &conversationId,
                                           std::unordered_map<std::string, std::unique_ptr<ConversationNode>> &nodeMap,
                                           std::string &rootNodeId, std::string &leafNodeId)
{
    std::lock_guard<std::mutex> lock(dbMutex);
    nodeMap.clear();
    rootNodeId.clear();

    auto nodeResults = database.select("conversation_nodes")
                           .where("conversation_id", conversationId)
                           .execute();

    std::unordered_map<std::string, std::vector<std::string>> parentToChildren;

    for (const auto &row : nodeResults)
    {
        std::string nodeId = safeString(row, "id");
        std::string parentId = safeString(row, "parent_id");
        int role = safeInt(safeString(row, "role"), (int)ConversationNode::ROLE_USER);
        std::string content = safeString(row, "content");
        std::string reasoning = safeString(row, "reasoning");
        std::string toolCalls = safeString(row, "tool_calls");
        std::string citations = safeString(row, "citations");
        std::string usage = safeString(row, "usage");
        std::string rawBlocks = safeString(row, "raw_blocks");
        int stopReason = safeInt(safeString(row, "stop_reason"), 6); // Default to STOP_REASON_NONE

        nodeMap[nodeId] = std::make_unique<ConversationNode>(
            nodeId, static_cast<ConversationNode::ROLE>(role), content, parentId,
            static_cast<ConversationNode::STOP_REASON>(stopReason), reasoning, toolCalls, citations, usage, rawBlocks);

        if (!parentId.empty())
            parentToChildren[parentId].push_back(nodeId);
        else
            rootNodeId = nodeId;
    }

    for (const auto &pair : parentToChildren)
        if (nodeMap.find(pair.first) != nodeMap.end())
            nodeMap[pair.first]->childIds = pair.second;

    // 空会话（或数据损坏导致没有根节点）时必须安全返回：
    // 直接 nodeMap[rootNodeId] 在 rootNodeId 为空时会解引用空指针，直接闪退。
    leafNodeId = rootNodeId;
    for (size_t guard = 0; guard < nodeMap.size() + 1; ++guard)
    {
        auto it = nodeMap.find(leafNodeId);
        if (it == nodeMap.end() || !it->second || it->second->childIds.empty())
            break;
        const std::string &nextId = it->second->childIds.back();
        if (nodeMap.find(nextId) == nodeMap.end())
            break;
        leafNodeId = nextId;
    }
}

void ConversationManager::saveApiSettings(const std::string &apiKey, const std::string &baseUrl,
                                          const std::string &model, int maxTokens,
                                          double temperature, double topP, const std::string &systemPrompt,
                                          bool webSearchEnabled, bool injectTime, int thinkingEffort, int protocol,
                                          bool askUserEnabled)
{
    std::lock_guard<std::mutex> lock(dbMutex);
    database.remove("api_settings").execute();
    database.insert("api_settings")
        .value("id", "default")
        .value("api_key", apiKey)
        .value("base_url", baseUrl)
        .value("model", model)
        .value("max_tokens", maxTokens)
        .value("temperature", temperature)
        .value("top_p", topP)
        .value("system_prompt", systemPrompt)
        .value("web_search", webSearchEnabled ? 1 : 0)
        .value("inject_time", injectTime ? 1 : 0)
        .value("thinking_effort", thinkingEffort)
        .value("protocol", protocol)
        .value("ask_user", askUserEnabled ? 1 : 0)
        .execute();
}

void ConversationManager::loadApiSettings(std::string &apiKey, std::string &baseUrl,
                                          std::string &model, int &maxTokens,
                                          double &temperature, double &topP, std::string &systemPrompt,
                                          bool &webSearchEnabled, bool &injectTime, int &thinkingEffort, int &protocol,
                                          bool &askUserEnabled)
{
    std::lock_guard<std::mutex> lock(dbMutex);
    auto results = database.select("api_settings")
                       .where("id", "default")
                       .execute();

    if (!results.empty())
    {
        const auto &row = results[0];
        apiKey = safeString(row, "api_key");
        baseUrl = safeString(row, "base_url");
        model = safeString(row, "model");
        maxTokens = safeInt(safeString(row, "max_tokens"), 1000);
        temperature = safeDouble(safeString(row, "temperature"), 0.7);
        topP = safeDouble(safeString(row, "top_p"), 1.0);
        systemPrompt = safeString(row, "system_prompt");
        auto webSearchIt = row.find("web_search");
        webSearchEnabled = webSearchIt == row.end() ? true : safeInt(webSearchIt->second, 1) != 0;
        auto injectTimeIt = row.find("inject_time");
        injectTime = injectTimeIt == row.end() ? true : safeInt(injectTimeIt->second, 1) != 0;
        auto effortIt = row.find("thinking_effort");
        thinkingEffort = effortIt == row.end() ? 2 : safeInt(effortIt->second, 2);
        auto protocolIt = row.find("protocol");
        protocol = protocolIt == row.end() ? 1 : safeInt(protocolIt->second, 1);
        auto askUserIt = row.find("ask_user");
        askUserEnabled = askUserIt == row.end() ? true : safeInt(askUserIt->second, 1) != 0;
    }
}
