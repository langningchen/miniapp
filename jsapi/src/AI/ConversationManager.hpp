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
#include <memory>
#include <unordered_map>
#include <mutex>
#include <unordered_set>
#include "Database/Database.hpp"
#include "ConversationNode.hpp"
#include "ConversationInfo.hpp"

class ConversationManager
{
private:
    DATABASE database;
    mutable std::mutex dbMutex;

    // 旧版数据库没有 reasoning / web_search 列，启动时补列并迁移已有正文。
    static constexpr const char *REASONING_SPLIT_MARKER = "\n\n---\n\n";
    bool reasoningMigrated = false;

    void migrateLegacySchema();
    std::unordered_set<std::string> tableColumns(const std::string &table);
    struct LegacyAssistantRow
    {
        std::string id;
        std::string content;
    };
    std::vector<LegacyAssistantRow> legacyAssistantContents();
    // 旧版本把“思考过程 + 回答”写在同一列且没有分隔符。这里按启发式找出
    // 二者边界：思考段通常以“最终/回答/简言之”收尾，回答段以正式陈述开头。
    static size_t detectReasoningBoundary(const std::string &content);

public:
    ConversationManager();
    ~ConversationManager() = default;

    std::vector<ConversationInfo> getConversationList();
    void createConversation(const std::string &title, std::string &outConversationId);
    void deleteConversation(const std::string &conversationId);
    void updateConversationTitle(const std::string &conversationId, const std::string &title);

    void saveConversation(const std::string &conversationId,
                          const std::unordered_map<std::string, std::unique_ptr<ConversationNode>> &nodeMap);

    // 流式生成期间每批都重写整张表代价太高：这里只更新一条节点，
    // 结束时再走完整 saveConversation。
    // 流式过程中增量写库。工具调用也要一起写：否则界面刷新/重进时
    // 只能看到完成后才出现的工具行，用户以为要等生成结束才显示。
    void updateNodeContent(const std::string &nodeId, const std::string &content,
                           const std::string &reasoning, const std::string &toolCalls,
                           int stopReason, bool hasStopReason);
    void loadConversation(const std::string &conversationId,
                          std::unordered_map<std::string, std::unique_ptr<ConversationNode>> &nodeMap,
                          std::string &rootNodeId, std::string &leafNodeId);

    void saveApiSettings(const std::string &apiKey, const std::string &baseUrl,
                         const std::string &model, int maxTokens,
                         double temperature, double topP, const std::string &systemPrompt,
                         bool webSearchEnabled, bool injectTime, int thinkingEffort, int protocol,
                         bool askUserEnabled);
    void loadApiSettings(std::string &apiKey, std::string &baseUrl,
                         std::string &model, int &maxTokens,
                         double &temperature, double &topP, std::string &systemPrompt,
                         bool &webSearchEnabled, bool &injectTime, int &thinkingEffort, int &protocol,
                         bool &askUserEnabled);
};
