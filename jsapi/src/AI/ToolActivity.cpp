// Copyright (C) 2025 Langning Chen
//
// This file is part of miniapp.
//
// Licensed under GPL-3.0-or-later. See the file header in ToolActivity.hpp.

#include "ToolActivity.hpp"

namespace
{
std::string stringField(const nlohmann::json &object, const char *key)
{
    if (!object.is_object() || !object.contains(key) || !object[key].is_string())
        return {};
    return object[key].get<std::string>();
}

// "search" / "open_page" / "read_page" -> ToolMark
ToolMark markFromKind(const std::string &kind)
{
    if (kind == "search")
        return ToolMark::SEARCH;
    if (kind == "open_page" || kind == "open")
        return ToolMark::OPEN;
    if (kind == "read_page" || kind == "read" || kind == "find_in_page")
        return ToolMark::READ;
    if (kind == "run" || kind == "code")
        return ToolMark::RUN;
    return ToolMark::OTHER;
}

// queries 是数组，小屏只放得下前两条，多出来的用省略号提示。
std::string joinQueries(const nlohmann::json &action)
{
    if (!action.is_object() || !action.contains("queries") || !action["queries"].is_array())
        return {};
    std::string joined;
    int shown = 0;
    for (const auto &query : action["queries"])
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
} // namespace

ToolActivity ToolActivity::fromJson(const nlohmann::json &call, int outerIndex)
{
    ToolActivity activity;
    activity.step = outerIndex;

    if (!call.is_object())
        return activity;

    if (call.contains("index") && call["index"].is_number_integer())
        activity.step = call["index"].get<int>();

    const std::string kind = stringField(call, "kind");
    const std::string type = stringField(call, "type");

    // action.type 比 kind 更具体，优先用它判断行为。
    std::string actionType;
    if (call.contains("action") && call["action"].is_object())
        actionType = stringField(call["action"], "type");

    activity.mark = markFromKind(actionType.empty() ? (kind.empty() ? type : kind) : actionType);

    // 搜索类：标题取查询词，来源数取 sources 长度。
    if (activity.mark == ToolMark::SEARCH)
    {
        activity.title = joinQueries(call.contains("action") ? call["action"] : nlohmann::json());
        if (call.contains("sources") && call["sources"].is_array())
            activity.sources = static_cast<int>(call["sources"].size());
    }
    else if (activity.mark == ToolMark::OPEN || activity.mark == ToolMark::READ)
    {
        if (call.contains("page") && call["page"].is_object())
        {
            activity.title = stringField(call["page"], "title");
            activity.url = stringField(call["page"], "url");
        }
        if (activity.url.empty())
            activity.url = stringField(call, "url");
    }

    // status 缺失时按已完成处理：流式分片里 completed 已经是终态。
    const std::string status = stringField(call, "status");
    activity.done = status.empty() || status == "completed" || status == "done";

    // step 为负时退回外层下标，保证界面仍能合并。
    if (activity.step < 0)
        activity.step = outerIndex;

    return activity;
}
