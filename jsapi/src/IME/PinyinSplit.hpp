// Copyright (C) 2025 Langning Chen
//
// This file is part of miniapp.
//
// Licensed under GPL-3.0-or-later.

#pragma once

#include <string>
#include <unordered_set>
#include <vector>

// 拼音拆分的纯逻辑：不依赖数据库、不依赖平台，便于单独测试。
//
// 拆成独立模块的原因：IME 里混着 SQLite 会话和词库加载，
// 想验证“chuang 能不能拆出来”就得连设备数据库一起跑，主机上根本测不了。
namespace PinyinSplit
{
// 最长音节是 zhuang / chuang / shuang，6 个字母。
// 早期把上限写成 5，这三个音节永远匹配不到，输入 chuang 时
// 整串被拆成 c|h|u|a|n|g，词库查不到，候选为空——即“打不出来”。
constexpr size_t MAX_UNIT_LENGTH = 6;
// 一次输入最多枚举多少种拆法，避免组合爆炸。
constexpr size_t MAX_SCHEMES = 12;
// 单个方案最多多少段，排除全单字母的退化解占满名额。
constexpr size_t MAX_UNITS = 12;

// 枚举 raw 的全部合法拆法（每段都必须是已知音节）。
// 结果按“长音节优先”排列，第一个就是传统的最长匹配结果。
// 拆不通时返回只含单字母序列的一个方案，交由上层判定为无候选。
std::vector<std::vector<std::string>> splitAll(
    const std::string &raw,
    const std::unordered_set<std::string> &units,
    size_t maxSchemes = MAX_SCHEMES,
    size_t maxUnits = MAX_UNITS);

// 首选拆分（最长音节优先）。兼容只需要一条结果的调用方。
std::vector<std::string> splitBest(const std::string &raw,
                                   const std::unordered_set<std::string> &units);

// 键盘相邻键替换得到的变体（误触纠错）。
// 返回的每个字符串都是把 raw 中一个字母换成相邻字母的结果。
std::vector<std::string> neighborVariants(const std::string &raw,
                                          size_t maxVariants);

// 发音习惯类混淆变体：zh/z、ch/c、sh/s、ang/an、eng/en、ing/in、n/l。
std::vector<std::string> fuzzyVariants(const std::string &raw);
} // namespace PinyinSplit
