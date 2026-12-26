// Copyright (C) 2025 Langning Chen
//
// This file is part of miniapp.
//
// Licensed under GPL-3.0-or-later.

#include "PinyinSplit.hpp"
#include <cstring>

namespace
{
// QWERTY 三排。误触几乎都发生在同排相邻或上下排错位，
// 因此只取这两种关系，变体数量可控。
const char *const ROW_TOP = "qwertyuiop";
const char *const ROW_HOME = "asdfghjkl";
const char *const ROW_BOTTOM = "zxcvbnm";

void pushSameRow(const std::string &raw, size_t index, size_t position,
                 const char *row, size_t rowLength,
                 std::vector<std::string> &variants)
{
    if (position > 0)
    {
        std::string variant = raw;
        variant[index] = row[position - 1];
        variants.push_back(std::move(variant));
    }
    if (position + 1 < rowLength)
    {
        std::string variant = raw;
        variant[index] = row[position + 1];
        variants.push_back(std::move(variant));
    }
}

void pushCrossRow(const std::string &raw, size_t index, size_t position,
                  const char *otherRow, std::vector<std::string> &variants)
{
    const size_t otherLength = std::strlen(otherRow);
    for (size_t delta = 0; delta < 2; ++delta)
    {
        const size_t column = position + delta;
        if (column >= otherLength)
            continue;
        std::string variant = raw;
        variant[index] = otherRow[column];
        variants.push_back(std::move(variant));
    }
}
} // namespace

namespace PinyinSplit
{
std::vector<std::vector<std::string>> splitAll(
    const std::string &raw,
    const std::unordered_set<std::string> &units,
    size_t maxSchemes,
    size_t maxUnits)
{
    std::vector<std::vector<std::string>> schemes;
    if (raw.empty())
        return schemes;

    // 可达性剪枝：先算出“从某位置能不能走到结尾”，
    // 否则长串会生成大量注定失败的中间状态。
    std::vector<bool> reachable(raw.size() + 1, false);
    reachable[raw.size()] = true;
    for (size_t position = raw.size(); position-- > 0;)
    {
        for (size_t len = 1; len <= MAX_UNIT_LENGTH && position + len <= raw.size(); ++len)
        {
            if (reachable[position + len]
                && units.find(raw.substr(position, len)) != units.end())
            {
                reachable[position] = true;
                break;
            }
        }
    }

    if (!reachable[0])
    {
        // 拆不通（多半是打错字母）：退化为单字母序列，
        // 让上层仍能拿去比对词库（词库里没有就自然没候选）。
        std::vector<std::string> single;
        for (char ch : raw)
            single.push_back(std::string(1, ch));
        schemes.push_back(std::move(single));
        return schemes;
    }

    struct Frame
    {
        std::vector<std::string> current;
        size_t position;
        size_t nextLength;
    };
    std::vector<Frame> stack;
    stack.push_back({std::vector<std::string>(), 0, MAX_UNIT_LENGTH});

    while (!stack.empty() && schemes.size() < maxSchemes)
    {
        Frame &frame = stack.back();

        if (frame.position == raw.size())
        {
            if (!frame.current.empty())
                schemes.push_back(frame.current);
            stack.pop_back();
            continue;
        }

        if (frame.current.size() >= maxUnits || frame.nextLength == 0)
        {
            stack.pop_back();
            continue;
        }

        const size_t len = frame.nextLength;
        frame.nextLength = len - 1;

        if (len > raw.size() - frame.position)
            continue;
        if (!reachable[frame.position + len])
            continue;
        const std::string segment = raw.substr(frame.position, len);
        if (units.find(segment) == units.end())
            continue;

        std::vector<std::string> next = frame.current;
        next.push_back(segment);
        stack.push_back({std::move(next), frame.position + len, MAX_UNIT_LENGTH});
    }

    return schemes;
}

std::vector<std::string> splitBest(const std::string &raw,
                                   const std::unordered_set<std::string> &units)
{
    auto schemes = splitAll(raw, units);
    if (schemes.empty())
    {
        std::vector<std::string> single;
        for (char ch : raw)
            single.push_back(std::string(1, ch));
        return single;
    }
    return schemes.front();
}

std::vector<std::string> neighborVariants(const std::string &raw, size_t maxVariants)
{
    std::vector<std::string> variants;
    const char *const rows[3] = {ROW_TOP, ROW_HOME, ROW_BOTTOM};

    for (size_t index = 0; index < raw.size(); ++index)
    {
        const char target = raw[index];
        for (int rowIndex = 0; rowIndex < 3; ++rowIndex)
        {
            const char *row = rows[rowIndex];
            const char *hit = std::strchr(row, target);
            if (!hit)
                continue;
            const size_t position = static_cast<size_t>(hit - row);

            pushSameRow(raw, index, position, row, std::strlen(row), variants);
            if (rowIndex > 0)
                pushCrossRow(raw, index, position, rows[rowIndex - 1], variants);
            if (rowIndex + 1 < 3)
                pushCrossRow(raw, index, position, rows[rowIndex + 1], variants);

            // 每个字母最多推 6 个变体，中途可能略微超出上限，
            // 统一在返回前裁剪，保证调用方拿到的数量可控。
            if (variants.size() >= maxVariants)
            {
                if (variants.size() > maxVariants)
                    variants.resize(maxVariants);
                return variants;
            }
        }
    }
    if (variants.size() > maxVariants)
        variants.resize(maxVariants);
    return variants;
}

std::vector<std::string> fuzzyVariants(const std::string &raw)
{
    std::vector<std::string> variants;
    static const char *const pairs[][2] = {
        {"zh", "z"}, {"ch", "c"}, {"sh", "s"},
        {"ang", "an"}, {"eng", "en"}, {"ing", "in"},
        {"n", "l"}, {"l", "n"},
    };

    for (const auto &pair : pairs)
    {
        const std::string from = pair[0];
        const std::string to = pair[1];

        // 把长形式换成短形式（zh → z）
        size_t position = raw.find(from);
        while (position != std::string::npos)
        {
            std::string variant = raw;
            variant.replace(position, from.size(), to);
            variants.push_back(std::move(variant));
            position = raw.find(from, position + 1);
        }

        // 反向补全：开头是 z/c/s 时试 zh/ch/sh
        if (from.size() > to.size() && raw.compare(0, to.size(), to) == 0)
            variants.push_back(from + raw.substr(to.size()));
    }
    return variants;
}
} // namespace PinyinSplit
