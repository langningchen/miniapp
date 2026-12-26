// Copyright (C) 2025 Langning Chen
//
// This file is part of miniapp.
//
// Licensed under GPL-3.0-or-later.

#include "SearchIntent.hpp"
#include <algorithm>
#include <cctype>

namespace
{
// 只放“明确要去网上找”的词，避免把普通提问误判成搜索。
// 例如“有没有”太泛，可能只是让模型判断有没有某个概念，不放进来。
const char *const kChineseKeywords[] = {
    "联网", "搜索", "搜一下", "搜下", "搜搜", "帮我搜",
    "查一下", "查查", "查询", "检索", "上网", "网页", "官网",
    "最新", "实时", "新闻", "今天", "近日", "最近", "目前",
    "链接", "出处", "原文", "核实", "查证", "求证",
    "天气", "股价", "汇率", "金价", "油价", "价格", "多少钱",
    "政策", "发布", "公告", "赛况", "比分", "票房", "热搜",
};

const char *const kEnglishKeywords[] = {
    "search", "google", "bing", "look up", "lookup",
    "latest", "news", "current", "today", "recent",
    "verify", "fact check", "source", "website", "webpage",
    "url", "http://", "https://",
};

bool containsIgnoreCase(const std::string &text, const char *keyword)
{
    const std::string needle(keyword);
    if (needle.empty())
        return false;
    auto it = std::search(
        text.begin(), text.end(), needle.begin(), needle.end(),
        [](char left, char right)
        {
            return std::tolower(static_cast<unsigned char>(left))
                == std::tolower(static_cast<unsigned char>(right));
        });
    return it != text.end();
}
} // namespace

bool needsWebSearch(const std::string &text)
{
    if (text.empty())
        return false;
    for (const char *keyword : kChineseKeywords)
        if (text.find(keyword) != std::string::npos)
            return true;
    for (const char *keyword : kEnglishKeywords)
        if (containsIgnoreCase(text, keyword))
            return true;
    return false;
}
