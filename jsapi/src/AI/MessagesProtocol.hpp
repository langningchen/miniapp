// Copyright (C) 2025 Langning Chen
//
// This file is part of miniapp.
//
// Licensed under GPL-3.0-or-later.

#pragma once

#include <string>
#include <nlohmann/json.hpp>

// Anthropic 兼容的 Messages API 事件解析。
//
// 为什么用这套协议：chat/completions 把 server_tool_calls 集中在流的最后一个
// chunk 里下发，无法在生成过程中显示检索动作。Messages API 的 content_block
// 序列本身是有序交错的：
//     thinking -> server_tool_use -> web_search_tool_result -> thinking -> ...
// 界面因此可以按真实发生时序逐步渲染，与 CmdPal 的表现一致。
namespace MessagesProtocol
{
// 单个 content_block 的解析结果。
struct BlockEvent
{
    enum Kind
    {
        NONE = 0,
        THINKING_TEXT,   // thinking_delta
        ANSWER_TEXT,     // text_delta
        TOOL_START,      // content_block_start with server_tool_use
        TOOL_RESULT,     // content_block_start with *_tool_result
        CITATION,        // citations_delta：正文里逐句标注的来源
        CLIENT_TOOL,     // 客户端内置工具的调用块开始（只有 id/name，input 还是空的）
        TOOL_INPUT_DELTA, // input_json_delta：工具参数分片，要按 index 拼接
        THINKING_SIGNATURE, // signature_delta：思考块签名，续答要原样回传
        BLOCK_STOP,      // content_block_stop：某个块结束，参数此时才完整
    };
    Kind kind = NONE;
    std::string text;      // 文本增量
    std::string toolType;  // server_tool_use.name，如 deepseek_web_search
    std::string action;    // input.action：search / open_page / find_in_page
    std::string query;     // search 的查询词（最多两条）
    std::string url;       // open_page 的地址
    std::string title;     // 结果块里的标题
    std::string toolUseId; // 调用/结果的配对 id，结果块乱序返回时靠它匹配
    int sources = 0;       // 结果块里的条目数
    bool completed = false;
    // CLIENT_TOOL 用：原始 input 对象，交由 BuiltinTools 按工具名解析。
    std::string rawInput;

    // 块序号。工具参数按 index 分片下发，必须按它归集，
    // 否则同时多个调用时会互相拼接成非法 JSON。
    int index = -1;
};

// 解析一行 SSE data（已去掉 "data: " 前缀）。
// 返回 false 表示该事件与本协议的正文/工具无关（如 ping、message_start）。
bool parseEvent(const std::string &data, BlockEvent &out);

// 从 server_tool_use 的 input 里提取展示用的短文本。
std::string summarizeInput(const nlohmann::json &input, const std::string &action);
} // namespace MessagesProtocol
