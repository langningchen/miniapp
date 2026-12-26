// Copyright (C) 2025 Langning Chen
//
// This file is part of miniapp.
//
// Licensed under GPL-3.0-or-later.

#pragma once

#include <string>
#include <vector>
#include <nlohmann/json.hpp>

// 客户端内置工具：由 app 自己执行，不经过服务端。
//
// 目前只有一个：ask_user —— 让模型在回答中途或结尾向用户提一个问题，
// 并给出若干选项（或允许自由输入）。它的意义是把「一次问答」变成
// 「可交互的追问」，模型不必在信息不足时硬猜。
//
// 与服务端工具（deepseek_web_search 等）的区别：
//   服务端工具在响应里直接给出结果，客户端只负责展示；
//   内置工具需要客户端真正执行（弹界面、等用户点选）再把结果回传，
//   因此要以 tool_use / tool_result 的消息对参与下一轮请求。
namespace BuiltinTools
{
// 一个可选项
struct Option
{
    std::string label;     // 显示文字
    std::string value;     // 回传给模型的值，缺省时用 label
    std::string description; // 可选的一行补充说明
};

// 客户端工具的执行结果。由界面执行完工具后回传，原生层把它拼成
// tool_result 消息写进历史；下一轮请求靠它闭环。
struct ToolResult
{
    std::string toolUseId;
    std::string content;
    bool isError = false;
};

// 一个客户端工具调用（ask_user / count_text / 以后新增的工具）。
// 与 AskUserRequest 的区别是它不假定参数结构，参数原样保留给执行方。
struct ClientToolCall
{
    std::string toolUseId;
    std::string name;
    nlohmann::json input = nlohmann::json::object();
    bool valid() const { return !toolUseId.empty() && !name.empty(); }
};

// 一次 ask_user 调用
struct AskUserRequest
{
    std::string toolUseId;   // 与 tool_result 配对
    std::string question;    // 问题正文
    std::vector<Option> options;
    bool allowFreeInput = true;   // 是否允许用户不选、直接输入
    std::string placeholder;      // 自由输入的提示语
    int minSelections = 1;
    int maxSelections = 1;
    bool valid() const { return !toolUseId.empty() && !question.empty(); }
};

// 给模型的工具声明（Messages 协议格式）。
// askUserEnabled 控制 ask_user，countTextEnabled 控制 count_text；
// 两者都关闭时返回空数组，调用方直接不 append 即可。
nlohmann::json toolDeclarations(bool askUserEnabled, bool allowFreeInput,
                                bool countTextEnabled = true);

// 泛化解析 content_block_start / chat tool_calls 里的客户端工具调用。
// 只负责取 id、name、input，不校验具体工具的参数结构。
bool parseClientTool(const nlohmann::json &block, ClientToolCall &out);

// 工具名是否由客户端执行（ask_user / count_text）。
bool isClientTool(const std::string &name);

// 界面工具行的一行标题，例如“统计字数”。
std::string clientToolTitle(const std::string &name, const nlohmann::json &input);

// 解析 content_block_start 里的 server_tool_use 形态；
// 或 chat/completions 的 tool_calls[] 条目。
// 识别不了（不是 ask_user）时返回 false。
bool parseAskUser(const nlohmann::json &block, AskUserRequest &out);

// 把用户的选择拼成 tool_result 的 content 文本。
// 多选时用顿号连接；自由输入直接原样返回。
std::string buildResultText(const std::vector<std::string> &values, const std::string &freeText);

// 把 tool_result 追加到 assistant 节点的 raw_blocks 转录里。
// raw_blocks 可能是旧的 content 块数组，也可能是已经带 messages 的转录；
// 两种形态都统一成 {"messages": [...]}，返回新的 JSON（不修改入参）。
nlohmann::json appendToolResults(const nlohmann::json &rawBlocks,
                                 const std::vector<ToolResult> &results);

// 修复历史里“assistant 发了 tool_use、但下一条 user 消息没有对应
// tool_result”的断裂。用户不点选项、直接发新消息时会产生这种历史，
// 服务端会在下一次请求直接 400（tool_use ids were found without tool_result）。
// 这里为缺失的调用补一条“用户未作答”的结果；返回新的 messages 数组。
nlohmann::json repairToolUsePairs(const nlohmann::json &messages);

// 把 raw_blocks 展开成 API messages。
// thinkingEnabled 为 false 时剔除 thinking 块（非思考模式不接受它）。
nlohmann::json replayMessages(const nlohmann::json &rawBlocks, bool thinkingEnabled);

// 把 ask_user 的调用与结果拼成 Messages 协议需要的两条消息。
// 追加到 messages 后即可发起下一轮，历史因此保持自洽。
// extraResults：同一条 assistant 消息里还调用了别的客户端工具时，
// 它们的 tool_result 必须和 ask_user 的结果放在同一条 user 消息里，
// 否则服务端会因为 tool_result 数量对不上而报 400。
void appendToolExchange(nlohmann::json &messages,
                        const AskUserRequest &request,
                        const std::string &resultText,
                        const std::vector<ToolResult> &extraResults = {});
} // namespace BuiltinTools
