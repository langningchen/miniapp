// Copyright (C) 2025 Langning Chen
//
// This file is part of miniapp.
//
// Licensed under GPL-3.0-or-later.

#include "BuiltinTools.hpp"

namespace
{
std::string stringField(const nlohmann::json &object, const char *key)
{
    if (!object.is_object() || !object.contains(key) || !object[key].is_string())
        return {};
    return object[key].get<std::string>();
}

bool boolField(const nlohmann::json &object, const char *key, bool fallback)
{
    if (!object.is_object() || !object.contains(key) || !object[key].is_boolean())
        return fallback;
    return object[key].get<bool>();
}

// count_text 的声明。工具描述里必须写清“什么时候调用”：
// 模型不会自己推断使用场景，不写就宁可自己瞎估字数。
nlohmann::json countTextDeclaration()
{
    nlohmann::json textSchema;
    textSchema["type"] = "string";
    textSchema["description"] = "要统计的文本草稿；留空则统计用户最近一条消息";

    nlohmann::json maxCharsSchema;
    maxCharsSchema["type"] = "integer";
    maxCharsSchema["description"] = "字数上限（按 charsNoWhitespace 计算）。提供时返回是否超限（fitsMax）与超出多少（overBy）";

    nlohmann::json minCharsSchema;
    minCharsSchema["type"] = "integer";
    minCharsSchema["description"] = "字数下限（按 charsNoWhitespace 计算）。提供时返回是否不足（fitsMin）与还差多少（shortBy）";

    nlohmann::json properties;
    properties["text"] = textSchema;
    properties["max_chars"] = maxCharsSchema;
    properties["min_chars"] = minCharsSchema;

    nlohmann::json inputSchema;
    inputSchema["type"] = "object";
    inputSchema["properties"] = properties;
    // 参数都可以不传：不传 text 时统计用户最近一条消息。
    inputSchema["required"] = nlohmann::json::array();

    nlohmann::json tool;
    tool["name"] = "count_text";
    tool["description"] =
        "精确统计一段文本的字数。用户问“多少字”“字数”“长度”，"
        "或要求统计某段文字时调用；不要自己估算，模型对字数的估计误差很大。"
        "text 留空则统计用户最近一条消息。"
        "当用户提出字数限制（例如“50 字以内”“不超过 30 个字”“至少 80 字”）时，"
        "必须先把拟好的文字草稿传给本工具，用 max_chars/min_chars 核对："
        "超限就改短，不足就补足，确认 fitsMax/fitsMin 为 true 后再输出最终文字；"
        "不要凭感觉估算长度。"
        "返回字段：chars（字符总数，含空白）、charsNoWhitespace（不含空白）、"
        "cjk（汉字数）、latinWords（英文单词数）、digits（数字字符数）、"
        "lines（行数）、paragraphs（段落数）；给了上限/下限时还返回 "
        "fitsMax、overBy、fitsMin、shortBy。"
        "回答用户时直接引用 chars 或 charsNoWhitespace，不要四舍五入。";
    tool["input_schema"] = inputSchema;
    return tool;
}
} // namespace

namespace BuiltinTools
{
nlohmann::json toolDeclarations(bool askUserEnabled, bool allowFreeInput,
                                bool countTextEnabled)
{
    nlohmann::json tools = nlohmann::json::array();

    if (askUserEnabled)
    {
        // 分步构造而不是一个巨型初始化列表：层级一深，括号容易配错，
        // 而且调试时完全看不出哪一层出错。
        nlohmann::json optionItem;
        optionItem["type"] = "object";
        optionItem["properties"] = {
            {"label", {{"type", "string"}, {"description", "显示给用户的文字，尽量短"}}},
            {"value", {{"type", "string"}, {"description", "回传给模型的值，可与 label 相同"}}},
            {"description", {{"type", "string"}, {"description", "可选的补充说明"}}},
        };
        optionItem["required"] = nlohmann::json::array({"label"});

        nlohmann::json allowFreeInputSchema;
        allowFreeInputSchema["type"] = "boolean";
        allowFreeInputSchema["description"] = "是否允许用户直接输入，默认 true";
        if (!allowFreeInput)
            allowFreeInputSchema["default"] = false;

        nlohmann::json multiSchema;
        multiSchema["type"] = "boolean";
        multiSchema["description"] = "是否允许多选，默认 false";

        nlohmann::json questionSchema;
        questionSchema["type"] = "string";
        questionSchema["description"] = "要问用户的问题，一句话说清";

        nlohmann::json optionsSchema;
        optionsSchema["type"] = "array";
        optionsSchema["description"] = "候选项，2-5 个";
        optionsSchema["items"] = optionItem;

        nlohmann::json properties;
        properties["question"] = questionSchema;
        properties["options"] = optionsSchema;
        properties["allow_free_input"] = allowFreeInputSchema;
        properties["multi"] = multiSchema;

        nlohmann::json inputSchema;
        inputSchema["type"] = "object";
        inputSchema["properties"] = properties;
        inputSchema["required"] = nlohmann::json::array({"question", "options"});

        nlohmann::json tool;
        tool["name"] = "ask_user";
        tool["description"] =
            "向用户提出一个问题并给出候选项，用于澄清需求、让用户做选择，"
            "或在回答结束时推荐接下来可以问的问题。"
            "当用户的要求含糊、缺少关键信息（例如主题、范围、格式、目标），"
            "或者你需要在几种做法之间让用户决定时调用它。"
            "可以在回答开头只调用它，也可以在说到一半、需要用户补充时调用；"
            "回答结束时，如果要推荐后续问题，同样用它把问题做成候选项交给用户点选，"
            "不要写成正文里的文字列表（正文里写出来用户点不了）。"
            "一次只问一个问题，选项保持精简（2-5 个）。"
            "不要用它来询问是否满意，也不要连续追问超过一次。";
        tool["input_schema"] = inputSchema;
        tools.push_back(tool);
    }

    if (countTextEnabled)
        tools.push_back(countTextDeclaration());

    return tools;
}

bool parseClientTool(const nlohmann::json &block, ClientToolCall &out)
{
    out = ClientToolCall();
    if (!block.is_object())
        return false;

    // 两种协议下的形态不同，统一收敛：
    //   Messages:  {"type":"tool_use","id":"toolu_x","name":"ask_user","input":{...}}
    //   Chat:      {"id":"call_x","function":{"name":"ask_user","arguments":"{...json...}"}}
    std::string name = stringField(block, "name");
    std::string toolUseId = stringField(block, "id");
    nlohmann::json input;

    if (block.contains("function") && block["function"].is_object())
    {
        const auto &function = block["function"];
        name = stringField(function, "name");
        const std::string arguments = stringField(function, "arguments");
        if (!arguments.empty())
        {
            try
            {
                input = nlohmann::json::parse(arguments);
            }
            catch (const nlohmann::json::parse_error &)
            {
                input = nlohmann::json::object();
            }
        }
    }
    else if (block.contains("input") && block["input"].is_object())
        input = block["input"];

    if (name.empty() || toolUseId.empty())
        return false;
    if (!input.is_object())
        input = nlohmann::json::object();

    out.name = name;
    out.toolUseId = toolUseId;
    out.input = input;
    return true;
}

bool isClientTool(const std::string &name)
{
    return name == "ask_user" || name == "count_text";
}

std::string clientToolTitle(const std::string &name, const nlohmann::json &input)
{
    if (name == "ask_user")
        return "提问";
    if (name == "count_text")
    {
        // 标题里带上统计对象，用户一眼能看出这次调了哪个工具。
        const std::string text = stringField(input, "text");
        return text.empty() ? "统计用户消息字数" : "统计字数";
    }
    return name;
}

bool parseAskUser(const nlohmann::json &block, AskUserRequest &out)
{
    out = AskUserRequest();

    ClientToolCall call;
    if (!parseClientTool(block, call) || call.name != "ask_user")
        return false;
    const nlohmann::json &input = call.input;

    out.toolUseId = call.toolUseId;
    out.question = stringField(input, "question");
    out.allowFreeInput = boolField(input, "allow_free_input", true);
    out.placeholder = stringField(input, "placeholder");
    const bool multi = boolField(input, "multi", false);
    out.minSelections = 1;
    out.maxSelections = multi ? 5 : 1;

    if (input.contains("options") && input["options"].is_array())
    {
        for (const auto &item : input["options"])
        {
            if (!item.is_object())
                continue;
            Option option;
            option.label = stringField(item, "label");
            option.value = stringField(item, "value");
            option.description = stringField(item, "description");
            if (option.label.empty())
                continue;
            if (option.value.empty())
                option.value = option.label;
            out.options.push_back(option);
            // 小屏一次显示不下太多选项，超出部分模型也能接受用户自由输入。
            if (out.options.size() >= 6)
                break;
        }
    }
    // 只有自由输入、没有选项也是合法的：模型可能只想问一句开放问题。
    if (out.options.empty() && !out.allowFreeInput)
        return false;

    return out.valid();
}

nlohmann::json appendToolResults(const nlohmann::json &rawBlocks,
                                 const std::vector<ToolResult> &results)
{
    nlohmann::json transcript = {{"messages", nlohmann::json::array()}};

    if (rawBlocks.is_object() && rawBlocks.contains("messages") && rawBlocks["messages"].is_array())
    {
        transcript = rawBlocks;
    }
    else if (rawBlocks.is_array() && !rawBlocks.empty())
    {
        nlohmann::json assistantMessage = {{"role", "assistant"}, {"content", rawBlocks}};
        transcript["messages"].push_back(assistantMessage);
    }

    nlohmann::json content = nlohmann::json::array();
    for (const auto &result : results)
    {
        nlohmann::json item = {
            {"type", "tool_result"},
            {"tool_use_id", result.toolUseId},
            {"content", result.content},
        };
        if (result.isError)
            item["is_error"] = true;
        content.push_back(item);
    }
    transcript["messages"].push_back({{"role", "user"}, {"content", content}});
    return transcript;
}

nlohmann::json repairToolUsePairs(const nlohmann::json &messages)
{
    nlohmann::json repaired = nlohmann::json::array();
    if (!messages.is_array())
        return repaired;

    auto blockString = [](const nlohmann::json &block, const char *key)
    {
        if (!block.is_object() || !block.contains(key))
            return std::string();
        const auto &value = block[key];
        if (value.is_string())
            return value.get<std::string>();
        if (!value.is_null())
            return value.dump();
        return std::string();
    };

    auto toolUseIds = [&](const nlohmann::json &message)
    {
        std::vector<std::string> ids;
        if (!message.is_object() || !message.contains("content") || !message["content"].is_array())
            return ids;
        for (const auto &block : message["content"])
        {
            if (!block.is_object())
                continue;
            if (blockString(block, "type") != "tool_use")
                continue;
            const std::string id = blockString(block, "id");
            if (!id.empty())
                ids.push_back(id);
        }
        return ids;
    };

    // 把一条 user 消息的 content 统一成块数组：
    // 纯文本也要先变成 text 块，才能和 tool_result 合并进同一条消息。
    auto contentBlocks = [&](const nlohmann::json &message)
    {
        nlohmann::json blocks = nlohmann::json::array();
        if (!message.is_object() || !message.contains("content"))
            return blocks;
        const auto &content = message["content"];
        if (content.is_string())
        {
            if (!content.get<std::string>().empty())
                blocks.push_back({{"type", "text"}, {"text", content}});
        }
        else if (content.is_array())
        {
            blocks = content;
        }
        return blocks;
    };

    // 孤儿 tool_result（对应 tool_use 不在紧邻的上一条消息里）不能原样发给
    // 服务端，否则会报 "unexpected tool_use_id found in tool_result blocks"。
    // 这里把它降级成 text 块：信息保留，协议合法。
    auto demoteOrphanResults = [&](const nlohmann::json &message,
                                   const std::vector<std::string> &expectedIds,
                                   std::vector<std::string> &matched)
    {
        nlohmann::json blocks = contentBlocks(message);
        nlohmann::json cleaned = nlohmann::json::array();
        for (const auto &block : blocks)
        {
            if (blockString(block, "type") != "tool_result")
            {
                cleaned.push_back(block);
                continue;
            }
            const std::string id = blockString(block, "tool_use_id");
            bool keep = false;
            for (const auto &expected : expectedIds)
                if (expected == id)
                    keep = true;
            if (keep)
            {
                bool alreadyMatched = false;
                for (const auto &item : matched)
                    if (item == id)
                        alreadyMatched = true;
                if (!alreadyMatched)
                {
                    matched.push_back(id);
                    cleaned.push_back(block);
                    continue;
                }
            }
            // 不匹配或重复：内容转成普通文本
            const std::string text = blockString(block, "content");
            if (!text.empty())
                cleaned.push_back({{"type", "text"}, {"text", text}});
        }
        nlohmann::json result = message;
        result["content"] = cleaned;
        return result;
    };

    for (size_t index = 0; index < messages.size(); ++index)
    {
        nlohmann::json message = messages[index];
        const std::vector<std::string> useIds = toolUseIds(message);

        if (blockString(message, "role") == "assistant" && !useIds.empty())
        {
            repaired.push_back(message);

            std::vector<std::string> matched;
            nlohmann::json missing = nlohmann::json::array();
            bool consumedNext = false;

            if (index + 1 < messages.size()
                && blockString(messages[index + 1], "role") == "user")
            {
                nlohmann::json next = messages[index + 1];
                // demoteOrphanResults 负责：保留合法结果、把孤儿/重复结果
                // 降级成文本，并在 matched 里记录已匹配的 id。
                nlohmann::json cleaned = demoteOrphanResults(next, useIds, matched);

                // 以 cleaned 里的结果块为准，为缺失的 tool_use 补结果。
                std::vector<std::string> finalMatched;
                for (const auto &block : cleaned["content"])
                    if (blockString(block, "type") == "tool_result")
                        finalMatched.push_back(blockString(block, "tool_use_id"));

                nlohmann::json final = nlohmann::json::array();
                for (const auto &useId : useIds)
                {
                    bool found = false;
                    for (const auto &item : finalMatched)
                        if (item == useId)
                            found = true;
                    if (found)
                        continue;
                    final.push_back({{"type", "tool_result"},
                                      {"tool_use_id", useId},
                                      {"content", "用户未作答，直接开始了新的请求。"}});
                }
                for (const auto &block : cleaned["content"])
                    final.push_back(block);

                next["content"] = final;
                if (!final.empty())
                    repaired.push_back(next);
                consumedNext = true;
                ++index;
            }

            if (!consumedNext)
            {
                nlohmann::json result = nlohmann::json::array();
                for (const auto &useId : useIds)
                    result.push_back({{"type", "tool_result"},
                                      {"tool_use_id", useId},
                                      {"content", "用户未作答，直接开始了新的请求。"}});
                repaired.push_back({{"role", "user"}, {"content", result}});
            }
            continue;
        }

        // 非 assistant(tool_use) 的 user 消息：里面的 tool_result 都是孤儿，
        // 统一降级成文本，避免服务端报 unexpected tool_use_id。
        if (blockString(message, "role") == "user"
            && message.contains("content") && message["content"].is_array())
        {
            std::vector<std::string> none;
            std::vector<std::string> dummy;
            message = demoteOrphanResults(message, none, dummy);
            if (message["content"].empty())
                continue;
        }
        repaired.push_back(message);
    }
    return repaired;
}

nlohmann::json replayMessages(const nlohmann::json &rawBlocks, bool thinkingEnabled)
{
    nlohmann::json messages = nlohmann::json::array();

    auto appendAssistant = [&](nlohmann::json blocks)
    {
        if (!blocks.is_array())
            return;
        if (!thinkingEnabled)
            for (auto it = blocks.begin(); it != blocks.end();)
            {
                const bool isThinking = it->is_object() && it->contains("type")
                    && (*it)["type"].is_string() && (*it)["type"].get<std::string>() == "thinking";
                if (isThinking)
                    it = blocks.erase(it);
                else
                    ++it;
            }
        if (!blocks.empty())
            messages.push_back({{"role", "assistant"}, {"content", blocks}});
    };

    if (rawBlocks.is_object() && rawBlocks.contains("messages") && rawBlocks["messages"].is_array())
    {
        for (const auto &entry : rawBlocks["messages"])
        {
            if (!entry.is_object())
                continue;
            const std::string role = entry.contains("role") && entry["role"].is_string()
                                         ? entry["role"].get<std::string>()
                                         : std::string();
            if (role == "assistant")
                appendAssistant(entry.contains("content") ? entry["content"] : nlohmann::json::array());
            else if (role == "user")
                messages.push_back(entry);
        }
    }
    else if (rawBlocks.is_array())
    {
        appendAssistant(rawBlocks);
    }
    return messages;
}

std::string buildResultText(const std::vector<std::string> &values, const std::string &freeText)
{
    std::string text;
    for (const auto &value : values)
    {
        if (value.empty())
            continue;
        if (!text.empty())
            text += "、";
        text += value;
    }
    if (!freeText.empty())
    {
        if (!text.empty())
            text += "；补充说明：";
        text += freeText;
    }
    // 用户没选也没写：明确告诉模型，避免它自行编造。
    if (text.empty())
        text = "用户未作答";
    return text;
}

void appendToolExchange(nlohmann::json &messages,
                        const AskUserRequest &request,
                        const std::string &resultText,
                        const std::vector<ToolResult> &extraResults)
{
    // 只生成 tool_result：assistant 的 tool_use 由原始 content 块回放，
    // 补造会缺 thinking 签名而被服务端拒绝。
    //
    // 同一条 assistant 消息里可能同时有 count_text 和 ask_user，
    // 两类 tool_result 必须放进同一条 user 消息，否则服务端会因为
    // tool_use/tool_result 数量对不上而报 400。
    nlohmann::json content = nlohmann::json::array();
    for (const auto &result : extraResults)
    {
        nlohmann::json item = {
            {"type", "tool_result"},
            {"tool_use_id", result.toolUseId},
            {"content", result.content},
        };
        if (result.isError)
            item["is_error"] = true;
        content.push_back(item);
    }
    content.push_back({{"type", "tool_result"},
                       {"tool_use_id", request.toolUseId},
                       {"content", resultText}});
    messages.push_back({{"role", "user"}, {"content", content}});
}
} // namespace BuiltinTools
