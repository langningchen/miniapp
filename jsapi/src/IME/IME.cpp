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

#include "IME.hpp"
#include "strUtils.hpp"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include "rawdict_data.hpp"
#include "PinyinSplit.hpp"

IME::IME() : database("/userdisk/database/langningchen-ime.db")
{
    database.table("ime_dict")
        .column("pinyin", TABLE::TEXT, TABLE::NOT_NULL)
        .column("hanZi", TABLE::TEXT, TABLE::NOT_NULL | TABLE::UNIQUE)
        .column("freq", TABLE::REAL, TABLE::NOT_NULL)
        .execute();

    // 实测词库有 39017 个不同拼音键、55320 条词条，按此预留避免反复 rehash。
    pinyinDict.reserve(40000);
    pinyinUnits.reserve(512);
}

void IME::appendEntry(const Pinyin &pinyin, const std::string &hanZi, double freq)
{
    // 初始化路径专用：只追加，不排序、不去重（词库本身已按频次排好）。
    pinyinDict[strUtils::join(pinyin, " ")].emplace_back(DictEntry{hanZi, freq});
    ++entryCount;
}

void IME::insert(const Pinyin &pinyin, const std::string &hanZi, double freq)
{
    std::string pinyinStr = strUtils::join(pinyin, " ");
    auto &entries = pinyinDict[pinyinStr];
    auto it = std::find_if(entries.begin(), entries.end(),
                           [&hanZi](const DictEntry &entry)
                           { return entry.hanZi == hanZi; });
    if (it != entries.end())
        it->freq = freq;
    else
        entries.push_back({hanZi, freq});
    std::sort(entries.begin(), entries.end(),
              [](const DictEntry &a, const DictEntry &b)
              { return a.freq > b.freq; });
}

double IME::getFreq(const Pinyin &pinyin, const std::string &hanZi)
{
    std::string pinyinStr = strUtils::join(pinyin, " ");
    auto it = pinyinDict.find(pinyinStr);
    if (it == pinyinDict.end())
        return 0;

    for (const auto &entry : it->second)
        if (entry.hanZi == hanZi)
            return entry.freq;
    return 0;
}

void IME::sortAll()
{
    for (auto &bucket : pinyinDict)
        std::sort(bucket.second.begin(), bucket.second.end(),
                  [](const DictEntry &a, const DictEntry &b)
                  { return a.freq > b.freq; });
}

void IME::loadBuiltinDict()
{
    // 原来的实现是逐字符状态机，每遇到一个音节就构造一次 std::string，
    // 再拼进 pinyinStr。55320 行 × 平均 3 个音节 = 十几万次小对象分配，
    // 在 armv7 上就是用户感觉到的“词库加载太慢”。
    //
    // 现在的做法：整行按空格切成固定几段，拼音部分直接取行内子串。
    // 词库里的拼音分隔符本来就是单个空格，正好等于 map 的 key 格式，
    // 因此不需要逐音节拼接——这是最大的省时点。
    const std::string &data = RAWDICT_DATA;
    size_t position = 0;
    const size_t size = data.size();

    while (position < size)
    {
        size_t lineEnd = data.find('\n', position);
        if (lineEnd == std::string::npos)
            lineEnd = size;

        // 行格式：汉字 空格 频次 空格 flag 空格 拼音（拼音内部再以空格分隔）
        size_t firstSpace = data.find(' ', position);
        if (firstSpace == std::string::npos || firstSpace >= lineEnd)
        {
            position = lineEnd + 1;
            continue;
        }
        size_t secondSpace = data.find(' ', firstSpace + 1);
        if (secondSpace == std::string::npos || secondSpace >= lineEnd)
        {
            position = lineEnd + 1;
            continue;
        }
        size_t thirdSpace = data.find(' ', secondSpace + 1);
        if (thirdSpace == std::string::npos || thirdSpace >= lineEnd)
        {
            position = lineEnd + 1;
            continue;
        }

        // flag 非 0 的行没有可用拼音（词库里占比约 15%），直接跳过。
        // 用长度和字符判断，避免为 flag 构造 string。
        const bool usable = (thirdSpace == secondSpace + 2 && data[secondSpace + 1] == '0');
        if (!usable)
        {
            position = lineEnd + 1;
            continue;
        }

        const std::string hanZi = data.substr(position, firstSpace - position);
        const double freq = std::strtod(data.c_str() + firstSpace + 1, nullptr);

        // 拼音部分：从 thirdSpace+1 到行尾，形如 "chuang tai"。
        // 直接整段作为 key，不拆分、不拼接。
        const std::string pinyinStr = data.substr(thirdSpace + 1, lineEnd - thirdSpace - 1);
        pinyinDict[pinyinStr].emplace_back(DictEntry{hanZi, freq});
        ++entryCount;

        // 音节集合单独扫一遍空格即可，只为了 splitAll 的合法性判断。
        size_t unitStart = thirdSpace + 1;
        while (unitStart < lineEnd)
        {
            size_t unitEnd = data.find(' ', unitStart);
            if (unitEnd == std::string::npos || unitEnd > lineEnd)
                unitEnd = lineEnd;
            pinyinUnits.emplace(data, unitStart, unitEnd - unitStart);
            unitStart = unitEnd + 1;
        }

        position = lineEnd + 1;
    }
}

void IME::loadUserDict()
{
    auto rows = database.select("ime_dict").select("pinyin").select("hanZi").select("freq").execute();
    for (const auto &row : rows)
    {
        auto pinyinIt = row.find("pinyin");
        auto hanZiIt = row.find("hanZi");
        if (pinyinIt == row.end() || hanZiIt == row.end())
            continue;
        Pinyin pinyin = strUtils::split(pinyinIt->second, " ");
        for (const auto &pinyinUnit : pinyin)
            pinyinUnits.insert(pinyinUnit);
        double freq = 0;
        auto freqIt = row.find("freq");
        if (freqIt != row.end())
        {
            try
            {
                freq = std::stod(freqIt->second);
            }
            catch (const std::exception &)
            {
                freq = 0;
            }
        }
        // 用户词单独插，频率通常高于内置词，insert 会就地覆盖同名词条。
        insert(pinyin, hanZiIt->second, freq);
    }
}

void IME::initialize()
{
    if (initialized)
        return;

    loadBuiltinDict();
    sortAll();
    loadUserDict();

    initialized = true;
}

std::vector<Pinyin> IME::splitAll(const std::string &rawPinyin) const
{
    // 具体枚举逻辑放在 PinyinSplit 里：它是纯函数，不碰数据库，
    // 因此主机上可以直接跑单测（IME 本身依赖 SQLite，没法脱离设备测）。
    return PinyinSplit::splitAll(rawPinyin, pinyinUnits,
                                 MAX_SPLIT_SCHEMES, MAX_PINYIN_UNITS);
}

Pinyin IME::splitPinyin(const std::string &rawPinyin)
{
    return PinyinSplit::splitBest(rawPinyin, pinyinUnits);
}

void IME::collect(const std::string &rawPinyin, bool corrected,
                  std::vector<Candidate> &out, std::unordered_set<std::string> &seen) const
{
    auto schemes = splitAll(rawPinyin);

    for (size_t schemeIndex = 0; schemeIndex < schemes.size(); ++schemeIndex)
    {
        const Pinyin &scheme = schemes[schemeIndex];

        // 从整串往前缀递推：能匹配越长一段输入的候选越靠前，
        // 这是所有拼音输入法的通行排序。
        for (size_t unitCount = scheme.size(); unitCount > 0; --unitCount)
        {
            Pinyin prefixPinyin(scheme.begin(), scheme.begin() + unitCount);
            const std::string key = strUtils::join(prefixPinyin, " ");

            auto dictIt = pinyinDict.find(key);
            if (dictIt == pinyinDict.end())
                continue;

            size_t consumed = 0;
            for (const auto &unit : prefixPinyin)
                consumed += unit.size();

            for (const auto &entry : dictIt->second)
            {
                // 同一词条可能由多种拆法得到，只保留一份。
                std::string signature = entry.hanZi;
                signature += '\x01';
                signature += key;
                if (!seen.insert(std::move(signature)).second)
                    continue;
                out.push_back({prefixPinyin, entry.hanZi, entry.freq, corrected});
                // 单次输入不需要上千条候选，界面一页只显示 9 个。
                if (out.size() >= 200)
                    return;
            }

            (void)consumed;
        }
    }
}

void IME::collectCorrected(const std::string &rawPinyin,
                           std::vector<Candidate> &out, std::unordered_set<std::string> &seen) const
{
    // 只在原样匹配不到任何候选时才做纠错：既省时间，
    // 也避免把正常输入“纠正”成别的词。
    // 变体数量随输入长度增长，限制上限保证按键响应稳定。
    const size_t MAX_VARIANTS = 24;
    std::vector<std::string> variants =
        PinyinSplit::neighborVariants(rawPinyin, MAX_VARIANTS);

    for (const auto &variant : variants)
    {
        std::vector<Candidate> temporary;
        std::unordered_set<std::string> localSeen;
        collect(variant, true, temporary, localSeen);
        for (auto &candidate : temporary)
        {
            std::string signature = candidate.hanZi;
            signature += '\x01';
            signature += strUtils::join(candidate.pinyin, " ");
            if (!seen.insert(std::move(signature)).second)
                continue;
            out.push_back(std::move(candidate));
            if (out.size() >= 200)
                return;
        }
        if (!temporary.empty())
            break;   // 找到一批就够，不做全量穷举
    }

    if (!out.empty())
        return;

    // 还没有：再试发音习惯类混淆（zh/z、ang/an 等）。
    for (const auto &variant : PinyinSplit::fuzzyVariants(rawPinyin))
    {
        std::vector<Candidate> temporary;
        std::unordered_set<std::string> localSeen;
        collect(variant, true, temporary, localSeen);
        for (auto &candidate : temporary)
        {
            std::string signature = candidate.hanZi;
            signature += '\x01';
            signature += strUtils::join(candidate.pinyin, " ");
            if (!seen.insert(std::move(signature)).second)
                continue;
            out.push_back(std::move(candidate));
            if (out.size() >= 200)
                return;
        }
        if (!temporary.empty())
            break;
    }
}

std::vector<Candidate> IME::getCandidates(const std::string &rawPinyin)
{
    if (rawPinyin.empty())
        return {};

    std::vector<Candidate> candidates;
    std::unordered_set<std::string> seen;
    candidates.reserve(64);

    collect(rawPinyin, false, candidates, seen);
    if (candidates.empty())
        collectCorrected(rawPinyin, candidates, seen);

    // 排序口径：
    //   1) 吃掉的输入字母越多越靠前（长词优先，符合输入法直觉）；
    //   2) 词频高的靠前；
    //   3) 非纠错结果优先于纠错结果；
    //   4) 最后按词面稳定排序，保证同样输入每次顺序一致。
    std::sort(candidates.begin(), candidates.end(),
              [](const Candidate &a, const Candidate &b)
              {
                  size_t consumedA = 0, consumedB = 0;
                  for (const auto &unit : a.pinyin)
                      consumedA += unit.size();
                  for (const auto &unit : b.pinyin)
                      consumedB += unit.size();
                  if (consumedA != consumedB)
                      return consumedA > consumedB;
                  if (a.corrected != b.corrected)
                      return !a.corrected;
                  if (a.freq != b.freq)
                      return a.freq > b.freq;
                  return a.hanZi < b.hanZi;
              });

    return candidates;
}

void IME::updateWordFrequency(const Pinyin &pinyin, const std::string &hanZi)
{
    // 学习到的词要能真正顶到最前面。
    // 内置词库里常用词频次动辄上千（如「爸爸」9814），
    // 原来固定 +100 / 起手 500 的规则永远追不上，等于学不到东西。
    // 改成"至少越过当前桶的最高频次"，用户选过一次就排到第一，
    // 之后继续累加，反复使用的词会稳定留在前排。
    double freq = getFreq(pinyin, hanZi);
    double bucketTop = 0;
    auto bucketIt = pinyinDict.find(strUtils::join(pinyin, " "));
    if (bucketIt != pinyinDict.end() && !bucketIt->second.empty())
        bucketTop = bucketIt->second.front().freq;

    const double step = 100.0;
    double newFreq = freq > 0 ? freq + step : std::max(500.0, bucketTop + step);
    if (freq > 0 && newFreq <= bucketTop)
        newFreq = bucketTop + step;
    insert(pinyin, hanZi, newFreq);

    std::string pinyinStr = strUtils::join(pinyin, " ");
    auto data = database.select("ime_dict").where("pinyin", pinyinStr).where("hanZi", hanZi).execute();
    if (data.empty())
    {
        database.insert("ime_dict")
            .value("pinyin", pinyinStr)
            .value("hanZi", hanZi)
            .value("freq", newFreq)
            .execute();
    }
    else
    {
        database.update("ime_dict")
            .set("freq", std::to_string(newFreq))
            .where("pinyin", pinyinStr)
            .where("hanZi", hanZi)
            .execute();
    }
}
