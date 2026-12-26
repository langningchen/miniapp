// Copyright (C) 2025 Langning Chen
//
// This file is part of miniapp.
//
// miniapp is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// miniapp is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with miniapp.  If not, see <https://www.gnu.org/licenses/>.

#pragma once

#include "Database/Database.hpp"
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <string>

typedef std::vector<std::string> Pinyin;

struct Candidate
{
    Pinyin pinyin;
    std::string hanZi;
    double freq;
    // 该候选来自“键盘误触纠错”而不是原样匹配。
    // 界面据此提示用户，避免把纠错结果当成正常首选词。
    bool corrected = false;
};

// 更高效的词典条目结构
struct DictEntry
{
    std::string hanZi;
    double freq;
};

class IME
{
private:
    DATABASE database;

    std::unordered_map<std::string, std::vector<DictEntry>> pinyinDict;

    std::unordered_set<std::string> pinyinUnits;

    // 最长音节是 zhuang/chuang/shuang，6 个字母。
    // 原来是 5，导致这三个音节永远匹配不上，输入 chuang 时整串被拆成单字母，
    // 于是候选为空、什么也打不出来。
    static const size_t MAX_PINYIN_UNIT_LENGTH = 6;

    // 一次输入最多展开多少种拆法。像 "xianzhuang" 这类长串拆法会组合爆炸，
    // 限制上限既能覆盖真实输入，又不会让按键变成卡顿。
    static const size_t MAX_SPLIT_SCHEMES = 12;
    // 单个音节序列最多多少段（防止全单字母的退化解占满名额）。
    static const size_t MAX_PINYIN_UNITS = 12;

    // 追加词条但不排序：初始化时要灌 5 万多条，逐条排序会退化成 O(n² log n)。
    void appendEntry(const Pinyin &pinyin, const std::string &hanZi, double freq);
    void insert(const Pinyin &pinyin, const std::string &hanZi, double freq);
    double getFreq(const Pinyin &pinyin, const std::string &hanZi);
    // 全部候选排序：初始化结束时做一次。
    void sortAll();

    // 解析 rawdict 内置词库。
    void loadBuiltinDict();
    // 合并用户自造词（数据库里频率更高的优先）。
    void loadUserDict();

    // 枚举 raw 的所有合法音节拆法。scheme 越靠前越“贪心”（长音节优先）。
    std::vector<Pinyin> splitAll(const std::string &rawPinyin) const;
    // 从 raw 里按各种拆法收集候选。seen 用于跨拆法去重。
    void collect(const std::string &rawPinyin, bool corrected,
                 std::vector<Candidate> &out, std::unordered_set<std::string> &seen) const;
    // 相邻键纠错：把每个字母替换成键盘上挨着的字母再试一次。
    void collectCorrected(const std::string &rawPinyin,
                          std::vector<Candidate> &out, std::unordered_set<std::string> &seen) const;

public:
    bool initialized = false;

    // 已加载的词条数量，界面/日志可用来核对词库是否真的灌进去了。
    size_t entryCount = 0;

    IME();
    void initialize();
    std::vector<Candidate> getCandidates(const std::string &rawPinyin);
    void updateWordFrequency(const Pinyin &pinyin, const std::string &hanZi);
    Pinyin splitPinyin(const std::string &rawPinyin);
};
