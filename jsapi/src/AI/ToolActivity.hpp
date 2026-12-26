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
#include <nlohmann/json.hpp>

// 服务端工具调用的种类。DeepSeek 目前只会返回 search，
// 保留 open/read/other 以便后续协议扩展时界面无需改动。
enum class ToolMark
{
    SEARCH = 0,
    OPEN = 1,
    READ = 2,
    RUN = 3,
    OTHER = 4,
};

// 一次工具调用的快照。同一个调用会先以 running 出现、再以 completed 出现；
// step 用服务端自己的 index，界面据此把完成态合并回同一行而不是新增一行。
struct ToolActivity
{
    int step = -1;
    ToolMark mark = ToolMark::OTHER;
    std::string title;   // 查询词或页面标题
    std::string url;     // 打开/阅读的页面地址
    bool done = false;
    int sources = 0;     // 本次搜索命中的来源数

    // 把服务端 server_tool_calls[] 里的一条 call 解析成 ToolActivity。
    // 结构不认识时返回 other 标记，界面仍会显示一行而不会静默丢弃。
    static ToolActivity fromJson(const nlohmann::json &call, int outerIndex);
};
