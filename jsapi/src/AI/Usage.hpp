// Copyright (C) 2025 Langning Chen
//
// This file is part of miniapp.
//
// Licensed under GPL-3.0-or-later.

#pragma once

#include <string>
#include <nlohmann/json.hpp>

// 单轮请求的用量与费用。
//
// 字段对应 DeepSeek Messages API 的 usage：
//   input_tokens                输入 token 总数（已包含缓存命中部分）
//   cache_creation_input_tokens 本轮写入缓存的 token
//   cache_read_input_tokens     命中已有缓存的 token
//   output_tokens               输出 token（含思考）
// message_start 的 usage 只覆盖第一步推理，最终值以 message_delta 为准。
namespace Usage
{
struct Cost
{
    long long inputTokens = 0;
    long long cacheCreationTokens = 0;
    long long cacheReadTokens = 0;
    long long outputTokens = 0;

    // 服务端工具调用次数（web_search / web_fetch）
    long long toolSearch = 0;
    long long toolFetch = 0;

    // 计时（毫秒）。ttft < 0 表示没测到（例如整轮无输出）。
    long long ttftMs = -1;
    long long totalMs = 0;
    long long outputChars = 0;

    // 计价（元）
    double inputCost = 0.0;
    double cacheReadCost = 0.0;
    double outputCost = 0.0;
    double totalCost = 0.0;

    // 缓存未命中的输入 token 数。input_tokens 含命中部分，
    // 拆开才能分别按两种单价计费，否则会重复收费。
    long long uncachedInputTokens() const
    {
        return inputTokens > cacheReadTokens ? inputTokens - cacheReadTokens : 0;
    }

    bool hasData() const { return inputTokens > 0 || outputTokens > 0; }

    // 输出速度：按「输出 token / 解码耗时」计算，解码耗时要扣掉首字延迟，
    // 否则等待首字的几秒会把速度拉得很低。
    double tokensPerSecond() const;

    // 界面用的一行详细说明。
    std::string summary() const;
    std::string toJson() const;
};

// 从 usage 对象读字段并合并（新值非 0 时覆盖旧值）。
void applyUsage(const nlohmann::json &usageJson, Cost &cost);

// 按模型与当前时段计算费用。
void applyPricing(Cost &cost, const std::string &model);

// 当前是否处于北京时间高峰时段。界面要显示“高峰/空闲”时也用这个。
bool isPeakHours();
} // namespace Usage
