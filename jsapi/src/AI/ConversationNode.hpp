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
#include <nlohmann/json.hpp>
#include <chrono>

struct ConversationNode
{
    std::string id;
    enum ROLE
    {
        ROLE_USER = 0,
        ROLE_ASSISTANT = 1,
        ROLE_SYSTEM = 2,
    } role;

    enum STOP_REASON
    {
        STOP_REASON_DONE = 0,
        STOP_REASON_STOP = 1,
        STOP_REASON_LENGTH = 2,
        STOP_REASON_ERROR = 3,
        STOP_REASON_CONTENT_FILTER = 4,
        STOP_REASON_USER_STOPPED = 5,
        STOP_REASON_NONE = 6
    } stopReason;

    // content 是发送给模型的正文；reasoning 只用于界面展示思考过程，
    // 两者分开存储，回传给 API 的 messages 始终只含 content。
    std::string content;
    std::string reasoning;
    // 服务端工具调用记录（JSON 数组字符串），界面渲染成独立的“搜索/打开”行。
    // 单独存一列，避免和正文、思考混在一起。
    std::string toolCalls;
    // 参考来源（JSON 数组：[{title,url}]），单独存以便界面折叠展示。
    std::string citations;
    // 本轮 assistant 消息的原始 content 块（JSON 数组），按 API 格式原样保存。
    //
    // 为什么必须存：思考模式下继续多轮时，服务端要求把上一轮 assistant 的
    // thinking 块连同 signature 原样回传，否则报
    // "The content[].thinking in the thinking mode must be passed back to the API"。
    // 只存纯文本正文无法满足这个要求，内置工具（ask_user）续答就会 400。
    std::string rawBlocks;
    // 本轮用量与费用（JSON 对象），由 Usage::Cost::toJson 生成。
    // 单独成列，历史消息重进后仍能看到当时的 token 与花费。
    std::string usage;
    std::string parentId;
    std::vector<std::string> childIds;
    int64_t timestamp;

    ConversationNode(std::string id, ROLE role, std::string content, std::string parentId, STOP_REASON stopReason = STOP_REASON_NONE, std::string reasoning = "", std::string toolCalls = "", std::string citations = "", std::string usage = "", std::string rawBlocks = "")
        : id(id), role(role), stopReason(stopReason), content(content), reasoning(reasoning), toolCalls(toolCalls), citations(citations), rawBlocks(rawBlocks), usage(usage), parentId(parentId),
          timestamp(std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::system_clock::now().time_since_epoch())
                        .count())
    {
    }
};
