// Copyright (C) 2025 Langning Chen
//
// This file is part of miniapp.
//
// Licensed under GPL-3.0-or-later.

#include "MessagesProtocol.hpp"

namespace MessagesProtocol
{
namespace
{
// 服务端字段可能是 null（例如 web_fetch_tool_result 的 content.content.title）。
// nlohmann 的 value(key, std::string()) 在“键存在但值为 null”时会抛
// type_error.302，异常从 SSE 回调里冒出来会让行缓冲卡死，整段回答丢失。
// 外部 JSON 一律走这个取值函数。
std::string stringOrEmpty(const nlohmann::json &object, const char *key)
{
    if (!object.is_object() || !object.contains(key) || !object[key].is_string())
        return {};
    return object[key].get<std::string>();
}
} // namespace

std::string summarizeInput(const nlohmann::json &input, const std::string &action)
{
    if (!input.is_object())
        return {};

    if (action == "search" || action.empty())
    {
        if (input.contains("queries") && input["queries"].is_array())
        {
            // 小屏放不下太多查询词，最多两条。
            std::string joined;
            int shown = 0;
            for (const auto &query : input["queries"])
            {
                if (!query.is_string())
                    continue;
                const std::string text = query.get<std::string>();
                if (text.empty())
                    continue;
                if (shown > 0)
                    joined += "、";
                joined += text;
                if (++shown == 2)
                    break;
            }
            return joined;
        }
        return {};
    }

    if (action == "open_page")
        return stringOrEmpty(input, "url");

    if (action == "find_in_page")
        return stringOrEmpty(input, "pattern");

    return {};
}

bool parseEvent(const std::string &data, BlockEvent &out)
{
    out = BlockEvent();

    nlohmann::json event;
    try
    {
        event = nlohmann::json::parse(data);
    }
    catch (...)
    {
        return false;
    }
    if (!event.is_object())
        return false;

    const std::string type = stringOrEmpty(event, "type");

    // 每个事件都带上块序号，工具参数要靠它归集。
    if (event.contains("index") && event["index"].is_number_integer())
        out.index = event["index"].get<int>();

    if (type == "content_block_stop")
    {
        // 只有块结束时，工具参数才拼完整。客户端工具要等这一刻才解析。
        out.kind = BlockEvent::BLOCK_STOP;
        return true;
    }

    if (type == "content_block_start")
    {
        if (!event.contains("content_block") || !event["content_block"].is_object())
            return false;
        const auto &block = event["content_block"];
        const std::string blockType = stringOrEmpty(block, "type");

        // 客户端内置工具：模型主动发起、由 app 执行（如提问用户）。
        // 与 server_tool_use 分开走，因为它需要客户端真正执行后才能产出结果。
        if (blockType == "tool_use")
        {
            out.kind = BlockEvent::CLIENT_TOOL;
            out.toolType = stringOrEmpty(block, "name");
            out.toolUseId = stringOrEmpty(block, "id");
            if (block.contains("input"))
                out.rawInput = block["input"].dump();
            return !out.toolType.empty();
        }

        if (blockType == "server_tool_use")
        {
            out.kind = BlockEvent::TOOL_START;
            out.toolType = stringOrEmpty(block, "name");
            // id 用于和结果块配对：open_page 可能批量下发、结果乱序返回。
            out.toolUseId = stringOrEmpty(block, "id");
            if (block.contains("input") && block["input"].is_object())
            {
                out.action = stringOrEmpty(block["input"], "action");
                // open_page / find_in_page 的实际值不是“查询词”，
                // 分别放到 url 和 pattern 上，避免下游混淆。
                if (out.action == "open_page")
                    out.url = stringOrEmpty(block["input"], "url");
                else
                    out.query = summarizeInput(block["input"], out.action);
            }
            return true;
        }

        if (blockType == "web_search_tool_result" || blockType == "web_fetch_tool_result")
        {
            out.kind = BlockEvent::TOOL_RESULT;
            out.completed = true;
            out.toolUseId = stringOrEmpty(block, "tool_use_id");
            // web_search_tool_result.content 是结果数组；fetch 是单个对象。
            if (block.contains("content"))
            {
                const auto &content = block["content"];
                if (content.is_array())
                {
                    out.sources = static_cast<int>(content.size());
                    // 取第一条结果的标题作为这次检索的代表标题
                    if (!content.empty() && content[0].is_object())
                        out.title = stringOrEmpty(content[0], "title");
                }
                else if (content.is_object())
                {
                    out.sources = 1;
                    // fetch 结果的标题在 content.content.title
                    // （外层 content 是 web_fetch_result，内层 content 是 document）
                    if (content.contains("content") && content["content"].is_object())
                        out.title = stringOrEmpty(content["content"], "title");
                    if (out.title.empty())
                        out.title = stringOrEmpty(content, "title");
                    if (out.url.empty())
                        out.url = stringOrEmpty(content, "url");
                }
            }
            return true;
        }
        return false;
    }

    if (type == "content_block_delta")
    {
        if (!event.contains("delta") || !event["delta"].is_object())
            return false;
        const auto &delta = event["delta"];
        const std::string deltaType = stringOrEmpty(delta, "type");
        if (deltaType == "thinking_delta")
        {
            out.kind = BlockEvent::THINKING_TEXT;
            out.text = stringOrEmpty(delta, "thinking");
            return !out.text.empty();
        }
        // 思考签名：续答时必须原样回传，否则服务端报
        // "The content[].thinking in the thinking mode must be passed back"。
        if (deltaType == "signature_delta")
        {
            out.kind = BlockEvent::THINKING_SIGNATURE;
            out.text = stringOrEmpty(delta, "signature");
            return !out.text.empty();
        }
        if (deltaType == "text_delta")
        {
            out.kind = BlockEvent::ANSWER_TEXT;
            out.text = stringOrEmpty(delta, "text");
            return !out.text.empty();
        }
        // 工具参数分片：content_block_start 里的 input 是空对象，
        // 真正的参数随后以 partial_json 逐片下发，必须累加后才能解析。
        if (deltaType == "input_json_delta")
        {
            out.kind = BlockEvent::TOOL_INPUT_DELTA;
            out.text = stringOrEmpty(delta, "partial_json");
            return true;
        }

        // 引用块：服务端在正文里逐句标注来源，正文本身仍走 text_delta，
        // 所以这里只登记来源，不能把 cited_text 当正文追加，否则会重复。
        if (deltaType == "citations_delta")
        {
            if (!delta.contains("citation") || !delta["citation"].is_object())
                return false;
            const auto &citation = delta["citation"];
            out.kind = BlockEvent::CITATION;
            out.url = stringOrEmpty(citation, "url");
            out.title = stringOrEmpty(citation, "title");
            return !out.url.empty();
        }
        return false;
    }

    // content_block_stop 对每个块都会发（包括 thinking/text），
    // 不能当成工具结果，否则同一调用会先被 stop 标完成、
    // 结果块又生成一行，界面上就出现“搜索”和“搜索完成”两行。
    return false;

    return false;
}
} // namespace MessagesProtocol
