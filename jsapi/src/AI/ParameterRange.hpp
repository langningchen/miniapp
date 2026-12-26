// Copyright (C) 2025 Langning Chen
//
// This file is part of miniapp.
//
// Licensed under GPL-3.0-or-later.

#pragma once

#include <algorithm>

// DeepSeek 官方取值范围（经实际请求验证）：
//   temperature  闭区间 [0, 2]，默认 1
//   top_p        半开区间 (0, 1]，默认 1（0 会被拒绝）
//   max_tokens   闭区间 [1, 393216]，默认由模型决定
// 使用 <= 0 / < 0 之类的哨兵值表示“不发送该参数，用服务端默认”。
namespace ParameterRange
{
constexpr double TEMPERATURE_MIN = 0.0;
constexpr double TEMPERATURE_MAX = 2.0;
constexpr double TEMPERATURE_DEFAULT = 1.0;

// top_p 下界是开区间，因此用略大于 0 的最小值。
constexpr double TOP_P_MIN_EXCLUSIVE = 0.0;
constexpr double TOP_P_MAX = 1.0;
constexpr double TOP_P_DEFAULT = 1.0;

constexpr int MAX_TOKENS_MIN = 1;
constexpr int MAX_TOKENS_MAX = 393216;

inline double clampTemperature(double value)
{
    return std::min(TEMPERATURE_MAX, std::max(TEMPERATURE_MIN, value));
}

inline double clampTopP(double value)
{
    return std::min(TOP_P_MAX, std::max(0.000001, value));
}

inline int clampMaxTokens(int value)
{
    return std::min(MAX_TOKENS_MAX, std::max(MAX_TOKENS_MIN, value));
}
} // namespace ParameterRange
