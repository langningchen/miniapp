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

// 极简 protobuf 读取器（wire format 解析）。
//
// 为什么不用 protoc：Anki 2.1.50+ 的 collection（schema 18）把 note type、
// 牌组、牌组配置都以 protobuf blob 存进 SQLite 列，我们只需要**读**其中
// 十来个字段（学习步、每日上限、间隔乘数、模板 qfmt/afmt、牌组层级），
// 用 protoc 生成全部消息类型会引入几十 KB 的样板代码和构建期工具链依赖。
// 这里按 wire format 直接遍历字段，用「字段号 → 取值」的小函数读。
//
// 只支持读取：varint / fixed32 / fixed64 / length-delimited。
// 不支持：groups（proto2 的 3/4 类型，Anki 不用）。

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace AnkiProto
{
// 一个长度限定字段（string / bytes / 嵌套消息）
struct Slice
{
    const uint8_t *data = nullptr;
    size_t size = 0;

    bool empty() const { return size == 0; }
    std::string str() const { return std::string(reinterpret_cast<const char *>(data), size); }
};

// 遍历一个消息的所有字段。回调返回 false 时提前结束。
// 字段号与 wire type 都交给回调，由调用方按自己的 schema 解释。
bool forEachField(const uint8_t *data, size_t size,
                  const std::function<bool(uint32_t field, uint32_t wire, uint64_t varint,
                                            Slice slice)> &callback);

// 便捷读取：在消息里找第一个指定字段号的 varint。
bool getVarint(const uint8_t *data, size_t size, uint32_t field, uint64_t &value);
// 便捷读取：找所有指定字段号的 varint（packed 与逐个编码都支持）。
std::vector<uint64_t> getRepeatedVarint(const uint8_t *data, size_t size, uint32_t field);
// 便捷读取：找所有指定字段号的 float（packed 与逐个编码都支持）。
std::vector<float> getRepeatedFloat(const uint8_t *data, size_t size, uint32_t field);
// 便捷读取：找第一个指定字段号的 float。
bool getFloat(const uint8_t *data, size_t size, uint32_t field, float &value);
// 便捷读取：找第一个指定字段号的 bool（varint 的 0/1）。
bool getBool(const uint8_t *data, size_t size, uint32_t field, bool &value);
// 便捷读取：找第一个指定字段号的字符串 / 嵌套消息。
bool getSlice(const uint8_t *data, size_t size, uint32_t field, Slice &value);

// ── 语义层：把 blob 解析成项目需要的数据结构 ──────────────────
// 与 proto/anki/deck_config.proto 的 Config 对齐（只取排期相关字段）。
struct DeckConfigBlob
{
    std::vector<float> learnSteps;      // 单位：分钟
    std::vector<float> relearnSteps;    // 单位：分钟
    uint32_t newPerDay = 20;
    uint32_t reviewsPerDay = 200;
    float initialEase = 2.5f;
    float easyMultiplier = 1.3f;
    float hardMultiplier = 1.2f;
    float lapseMultiplier = 0.0f;
    float intervalMultiplier = 1.0f;
    uint32_t maximumReviewInterval = 36500;
    uint32_t minimumLapseInterval = 1;
    uint32_t graduatingIntervalGood = 1;
    uint32_t graduatingIntervalEasy = 4;
    float desiredRetention = 0.9f;
    bool valid = false;
};

bool parseDeckConfig(const uint8_t *data, size_t size, DeckConfigBlob &out);

// 与 proto/anki/decks.proto 的 Deck 对齐（只取背诵端需要的部分）。
struct DeckBlob
{
    int64_t configId = 1;
    uint32_t extendNew = 0;
    uint32_t extendReview = 0;
    uint32_t reviewLimit = 0;
    uint32_t newLimit = 0;
    bool hasReviewLimit = false;
    bool hasNewLimit = false;
    // Deck.Common
    bool studyCollapsed = false;
    uint32_t lastDayStudied = 0;
    int32_t newStudied = 0;
    int32_t reviewStudied = 0;
    int32_t millisecondsStudied = 0;
    // kind 是 oneof：1=normal，2=filtered；背诵端只处理 normal
    bool isFiltered = false;
    bool valid = false;
};

bool parseDeck(const uint8_t *data, size_t size, DeckBlob &out);
// 只读 Deck.Common（decks 表的 common 列）
bool parseDeckCommon(const uint8_t *data, size_t size, DeckBlob &out);

// 与 proto/anki/notetypes.proto 的 Notetype 对齐。
struct TemplateBlob
{
    uint32_t ord = 0;
    std::string name;
    std::string questionFormat;
    std::string answerFormat;
};

struct FieldBlob
{
    uint32_t ord = 0;
    std::string name;
};

bool parseTemplate(const uint8_t *data, size_t size, TemplateBlob &out);
bool parseField(const uint8_t *data, size_t size, FieldBlob &out);
// Notetype.config 里含 css 等，本应用统一用 Markdown 视图，不读取样式。
bool parseNotetypeConfig(const uint8_t *data, size_t size, int &kind, bool &isCloze);

} // namespace AnkiProto
