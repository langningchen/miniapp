// Copyright (C) 2025 Langning Chen
//
// This file is part of miniapp.
//
// Licensed under GPL-3.0-or-later.

#include "Usage.hpp"
#include <cstdio>
#include <ctime>

namespace
{
long long readLong(const nlohmann::json &object, const char *key)
{
    if (!object.contains(key))
        return 0;
    const auto &value = object[key];
    if (value.is_number_integer())
        return value.get<long long>();
    if (value.is_number())
        return static_cast<long long>(value.get<double>());
    if (value.is_string())
    {
        try
        {
            return std::stoll(value.get<std::string>());
        }
        catch (const std::exception &)
        {
            return 0;
        }
    }
    return 0;
}

double perMillion(long long tokens, double pricePerMillion)
{
    return static_cast<double>(tokens) / 1000000.0 * pricePerMillion;
}

// 单次对话通常只有几分钱，按量级选择小数位，避免显示成 0.00。
std::string formatYuan(double value)
{
    char buffer[32] = {0};
    if (value >= 1.0)
        std::snprintf(buffer, sizeof(buffer), "%.2f", value);
    else if (value >= 0.01)
        std::snprintf(buffer, sizeof(buffer), "%.3f", value);
    else
        std::snprintf(buffer, sizeof(buffer), "%.4f", value);
    return buffer;
}

// token 数量按量级换算单位，避免一行里出现 1594 这种满是数字的写法。
// 小于 1000 直接给原数，千位用 K，百万位用 M；整数不带小数点（1K 而不是 1.0K）。
std::string formatTokenCount(long long value)
{
    char buffer[32] = {0};
    if (value < 1000)
    {
        std::snprintf(buffer, sizeof(buffer), "%lld", value);
        return buffer;
    }
    double scaled = value < 1000000LL ? static_cast<double>(value) / 1000.0
                                      : static_cast<double>(value) / 1000000.0;
    const char *unit = value < 1000000LL ? "K" : "M";
    std::snprintf(buffer, sizeof(buffer), "%.1f", scaled);
    std::string text = buffer;
    if (text.size() >= 2 && text.compare(text.size() - 2, 2, ".0") == 0)
        text.erase(text.size() - 2);
    return text + unit;
}

std::string formatNumber(double value, int decimals)
{
    char buffer[32] = {0};
    std::snprintf(buffer, sizeof(buffer), "%.*f", decimals, value);
    return buffer;
}
} // namespace

namespace Usage
{
bool isPeakHours()
{
    // 官方定义：北京时间周一至周五 9:00-12:00、14:00-18:00 为高峰，
    // 其余时间（含周末）为半价的空闲时段。
    // 客户端判断不了法定节假日，节假日的这一处会按高峰估算，偏保守。
    const std::time_t now = std::time(nullptr);
    std::tm utc{};
    if (gmtime_r(&now, &utc) == nullptr)
        return true;
    const int hour = (utc.tm_hour + 8) % 24;  // 北京时间
    const int weekday = utc.tm_wday;           // 0 = 周日
    if (weekday == 0 || weekday == 6)
        return false;
    return (hour >= 9 && hour < 12) || (hour >= 14 && hour < 18);
}

double Cost::tokensPerSecond() const
{
    if (totalMs <= 0)
        return 0.0;
    const double decodeMs = static_cast<double>(totalMs - (ttftMs > 0 ? ttftMs : 0));
    if (decodeMs <= 0)
        return 0.0;
    // 把 token 数换算成每秒。outputTokens 缺失时用字符数兜底
    // （中文大致一字一 token，误差可接受，总比不显示好）。
    const long long tokens = outputTokens > 0 ? outputTokens : outputChars;
    return static_cast<double>(tokens) * 1000.0 / decodeMs;
}

void applyUsage(const nlohmann::json &usageJson, Cost &cost)
{
    if (!usageJson.is_object())
        return;
    // 只在新值非 0 时覆盖：message_start 会给一版部分用量，
    // message_delta 给最终全量，这样两次都能正确处理。
    const long long inputTokens = readLong(usageJson, "input_tokens");
    if (inputTokens > 0)
        cost.inputTokens = inputTokens;
    const long long cacheRead = readLong(usageJson, "cache_read_input_tokens");
    if (cacheRead > 0)
        cost.cacheReadTokens = cacheRead;
    const long long cacheCreation = readLong(usageJson, "cache_creation_input_tokens");
    if (cacheCreation > 0)
        cost.cacheCreationTokens = cacheCreation;
    const long long outputTokens = readLong(usageJson, "output_tokens");
    if (outputTokens > 0)
        cost.outputTokens = outputTokens;

    // 两个字段应当自洽（缓存命中含在输入总量里）。服务端在
    // message_start 与 message_delta 两次上报之间可能出现不一致，
    // 这里夹一下，避免界面出现「缓 1.3K / 入 1K」这种矛盾数字。
    if (cost.inputTokens > 0 && cost.cacheReadTokens > cost.inputTokens)
        cost.cacheReadTokens = cost.inputTokens;

    if (usageJson.contains("server_tool_use") && usageJson["server_tool_use"].is_object())
    {
        const auto &tools = usageJson["server_tool_use"];
        const long long search = readLong(tools, "web_search_requests");
        const long long fetch = readLong(tools, "web_fetch_requests");
        if (search > 0)
            cost.toolSearch = search;
        if (fetch > 0)
            cost.toolFetch = fetch;
    }
}

void applyPricing(Cost &cost, const std::string &model)
{
    // 单价（元 / 百万 token），来自官方模型价格页。
    // deepseek-v4-pro 约为 flash 的 4.5 倍；空闲时段一律是高峰的一半。
    const bool pro = model.find("pro") != std::string::npos;
    double cacheMissPrice, cacheHitPrice, outputPrice;
    if (pro)
    {
        cacheMissPrice = 9.0;
        cacheHitPrice = 0.30;
        outputPrice = 27.0;
    }
    else
    {
        cacheMissPrice = 2.0;
        cacheHitPrice = 0.04;
        outputPrice = 8.0;
    }
    if (!isPeakHours())
    {
        cacheMissPrice /= 2;
        cacheHitPrice /= 2;
        outputPrice /= 2;
    }

    const long long hit = cost.cacheReadTokens;
    const long long miss = cost.uncachedInputTokens();
    cost.inputCost = perMillion(miss, cacheMissPrice);
    cost.cacheReadCost = perMillion(hit, cacheHitPrice);
    cost.outputCost = perMillion(cost.outputTokens, outputPrice);
    // 服务端工具调用自 2026-11-18 起不再单独计费，
    // 其结果已拼进上下文按 token 收费，所以总价只含三项 token 费用。
    cost.totalCost = cost.inputCost + cost.cacheReadCost + cost.outputCost;
}

std::string Cost::summary() const
{
    if (!hasData())
        return {};

    std::string text;

    // 速度：t/s（每秒 token 数）
    const double tps = tokensPerSecond();
    if (tps > 0)
    {
        text += formatNumber(tps, tps >= 10 ? 0 : 1);
        text += " t/s";
    }

    // 首字延迟：固定毫秒
    if (ttftMs >= 0)
    {
        if (!text.empty())
            text += " · ";
        text += "首 " + std::to_string(ttftMs) + "ms";
    }

    // token 明细：入 / 缓 / 出
    if (!text.empty())
        text += " · ";
    text += "入 " + formatTokenCount(inputTokens);
    text += " · 缓 " + formatTokenCount(cacheReadTokens);

    text += " · 出 " + formatTokenCount(outputTokens);

    // 费用（元）。高峰/空闲单价不同，但界面上标峰谷容易被误解成
    // “这次算贵了”，所以只给最终金额。
    if (totalCost > 0)
        text += " · ￥" + formatYuan(totalCost);

    return text;
}

std::string Cost::toJson() const
{
    nlohmann::json json;
    json["inputTokens"] = inputTokens;
    json["cacheReadTokens"] = cacheReadTokens;
    json["cacheCreationTokens"] = cacheCreationTokens;
    json["outputTokens"] = outputTokens;
    json["toolSearch"] = toolSearch;
    json["toolFetch"] = toolFetch;
    json["ttftMs"] = ttftMs;
    json["totalMs"] = totalMs;
    json["outputChars"] = outputChars;
    json["tps"] = tokensPerSecond();
    json["inputCost"] = inputCost;
    json["cacheReadCost"] = cacheReadCost;
    json["outputCost"] = outputCost;
    json["totalCost"] = totalCost;
    return json.dump();
}
} // namespace Usage
