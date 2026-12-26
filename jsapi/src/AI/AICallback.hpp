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
#include <functional>

// 增量频道：思考过程、正文与服务端工具调用分开推送，
// 界面据此画出思考折叠区、工具调用行与正文分界线。
enum class AIStreamChannel
{
    REASONING = 0,
    CONTENT = 1,
    TOOL = 2,
    // 内置工具 ask_user：载荷是一次待用户回答的提问，
    // 界面收到后弹出选项面板，用户的选择通过 submitAskUser 回传。
    ASK_USER = 3,
    // 非交互客户端工具（count_text 等）：界面执行后通过 submitToolResults 回传。
    // 与 ask_user 分开，因为后者需要用户操作，前者应立即自动闭环。
    CLIENT_TOOL = 4,
};

using AIStreamCallback = std::function<void(const std::string &messageDelta, AIStreamChannel channel)>;
