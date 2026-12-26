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

#include "ProtoReader.hpp"

#include <functional>

#include <cstring>

namespace AnkiProto
{
namespace
{
// wire type
enum Wire : uint32_t
{
    WIRE_VARINT = 0,
    WIRE_FIXED64 = 1,
    WIRE_LEN = 2,
    WIRE_FIXED32 = 5,
};

// 读一个 varint（最多 10 字节）
bool readVarint(const uint8_t *data, size_t size, size_t &cursor, uint64_t &value)
{
    value = 0;
    int shift = 0;
    while (cursor < size && shift <= 63)
    {
        const uint8_t byte = data[cursor++];
        value |= static_cast<uint64_t>(byte & 0x7F) << shift;
        if ((byte & 0x80) == 0)
            return true;
        shift += 7;
    }
    return false;
}

float decodeFloat(uint32_t raw)
{
    float value = 0;
    std::memcpy(&value, &raw, sizeof(value));
    return value;
}
} // namespace

bool forEachField(const uint8_t *data, size_t size,
                  const std::function<bool(uint32_t, uint32_t, uint64_t, Slice)> &callback)
{
    if (!data || size == 0)
        return false;
    size_t cursor = 0;
    while (cursor < size)
    {
        uint64_t key = 0;
        if (!readVarint(data, size, cursor, key))
            return false;
        const uint32_t field = static_cast<uint32_t>(key >> 3);
        const uint32_t wire = static_cast<uint32_t>(key & 0x7);
        uint64_t varint = 0;
        Slice slice;
        switch (wire)
        {
        case WIRE_VARINT:
            if (!readVarint(data, size, cursor, varint))
                return false;
            break;
        case WIRE_FIXED64:
            if (cursor + 8 > size)
                return false;
            std::memcpy(&varint, data + cursor, 8);
            cursor += 8;
            break;
        case WIRE_FIXED32:
            if (cursor + 4 > size)
                return false;
            std::memcpy(&varint, data + cursor, 4);
            cursor += 4;
            break;
        case WIRE_LEN:
        {
            uint64_t length = 0;
            if (!readVarint(data, size, cursor, length))
                return false;
            if (cursor + length > size)
                return false;
            slice.data = data + cursor;
            slice.size = static_cast<size_t>(length);
            cursor += static_cast<size_t>(length);
            break;
        }
        default:
            // groups（3/4）与保留类型不支持：Anki 的数据里不会出现
            return false;
        }
        if (!callback(field, wire, varint, slice))
            return false;
    }
    return true;
}

bool getVarint(const uint8_t *data, size_t size, uint32_t field, uint64_t &value)
{
    bool found = false;
    forEachField(data, size, [&](uint32_t number, uint32_t wire, uint64_t varint, Slice)
                 {
                     if (number != field)
                         return true;
                     if (wire != WIRE_VARINT && wire != WIRE_FIXED32 && wire != WIRE_FIXED64)
                         return true;
                     value = varint;
                     found = true;
                     return false;
                 });
    return found;
}

std::vector<uint64_t> getRepeatedVarint(const uint8_t *data, size_t size, uint32_t field)
{
    std::vector<uint64_t> values;
    forEachField(data, size, [&](uint32_t number, uint32_t wire, uint64_t varint, Slice slice)
                 {
                     if (number != field)
                         return true;
                     if (wire == WIRE_VARINT)
                     {
                         values.push_back(varint);
                         return true;
                     }
                     // packed：长度限定字段里是一串 varint
                     if (wire == WIRE_LEN)
                     {
                         size_t cursor = 0;
                         while (cursor < slice.size)
                         {
                             uint64_t value = 0;
                             if (!readVarint(slice.data, slice.size, cursor, value))
                                 break;
                             values.push_back(value);
                         }
                     }
                     return true;
                 });
    return values;
}

std::vector<float> getRepeatedFloat(const uint8_t *data, size_t size, uint32_t field)
{
    std::vector<float> values;
    forEachField(data, size, [&](uint32_t number, uint32_t wire, uint64_t varint, Slice slice)
                 {
                     if (number != field)
                         return true;
                     if (wire == WIRE_FIXED32)
                     {
                         values.push_back(decodeFloat(static_cast<uint32_t>(varint)));
                         return true;
                     }
                     if (wire == WIRE_LEN)
                     {
                         // packed float：每 4 字节一个
                         for (size_t cursor = 0; cursor + 4 <= slice.size; cursor += 4)
                         {
                             uint32_t raw = 0;
                             std::memcpy(&raw, slice.data + cursor, 4);
                             values.push_back(decodeFloat(raw));
                         }
                     }
                     return true;
                 });
    return values;
}

bool getFloat(const uint8_t *data, size_t size, uint32_t field, float &value)
{
    forEachField(data, size, [&](uint32_t number, uint32_t wire, uint64_t varint, Slice)
                 {
                     if (number != field)
                         return true;
                     if (wire == WIRE_FIXED32)
                     {
                         value = decodeFloat(static_cast<uint32_t>(varint));
                         return false;
                     }
                     return true;
                 });
    return false;
}

bool getBool(const uint8_t *data, size_t size, uint32_t field, bool &value)
{
    uint64_t varint = 0;
    if (!getVarint(data, size, field, varint))
        return false;
    value = varint != 0;
    return true;
}

bool getSlice(const uint8_t *data, size_t size, uint32_t field, Slice &value)
{
    bool found = false;
    forEachField(data, size, [&](uint32_t number, uint32_t wire, uint64_t, Slice slice)
                 {
                     if (number != field || wire != WIRE_LEN)
                         return true;
                     value = slice;
                     found = true;
                     return false;
                 });
    return found;
}

// ── 语义层 ─────────────────────────────────────────────────────

bool parseDeckConfig(const uint8_t *data, size_t size, DeckConfigBlob &out)
{
    out = DeckConfigBlob{};
    if (!data || size == 0)
        return false;
    bool sawAny = false;
    forEachField(data, size, [&](uint32_t field, uint32_t wire, uint64_t varint, Slice slice)
                 {
                     sawAny = true;
                     switch (field)
                     {
                     case 1: // repeated float learn_steps
                     case 2: // repeated float relearn_steps
                     {
                         std::vector<float> steps;
                         if (wire == WIRE_FIXED32)
                             steps.push_back(decodeFloat(static_cast<uint32_t>(varint)));
                         else if (wire == WIRE_LEN)
                             for (size_t cursor = 0; cursor + 4 <= slice.size; cursor += 4)
                             {
                                 uint32_t raw = 0;
                                 std::memcpy(&raw, slice.data + cursor, 4);
                                 steps.push_back(decodeFloat(raw));
                             }
                         if (field == 1)
                             out.learnSteps = steps;
                         else
                             out.relearnSteps = steps;
                         break;
                     }
                     case 9:
                         out.newPerDay = static_cast<uint32_t>(varint);
                         break;
                     case 10:
                         out.reviewsPerDay = static_cast<uint32_t>(varint);
                         break;
                     case 11:
                         if (wire == WIRE_FIXED32)
                             out.initialEase = decodeFloat(static_cast<uint32_t>(varint));
                         break;
                     case 12:
                         if (wire == WIRE_FIXED32)
                             out.easyMultiplier = decodeFloat(static_cast<uint32_t>(varint));
                         break;
                     case 13:
                         if (wire == WIRE_FIXED32)
                             out.hardMultiplier = decodeFloat(static_cast<uint32_t>(varint));
                         break;
                     case 14:
                         if (wire == WIRE_FIXED32)
                             out.lapseMultiplier = decodeFloat(static_cast<uint32_t>(varint));
                         break;
                     case 15:
                         if (wire == WIRE_FIXED32)
                             out.intervalMultiplier = decodeFloat(static_cast<uint32_t>(varint));
                         break;
                     case 16:
                         out.maximumReviewInterval = static_cast<uint32_t>(varint);
                         break;
                     case 17:
                         out.minimumLapseInterval = static_cast<uint32_t>(varint);
                         break;
                     case 18:
                         out.graduatingIntervalGood = static_cast<uint32_t>(varint);
                         break;
                     case 19:
                         out.graduatingIntervalEasy = static_cast<uint32_t>(varint);
                         break;
                     case 37:
                         if (wire == WIRE_FIXED32)
                             out.desiredRetention = decodeFloat(static_cast<uint32_t>(varint));
                         break;
                     default:
                         break;
                     }
                     return true;
                 });
    out.valid = sawAny;
    return sawAny;
}

bool parseDeckCommon(const uint8_t *data, size_t size, DeckBlob &out)
{
    if (!data || size == 0)
        return false;
    forEachField(data, size, [&](uint32_t field, uint32_t wire, uint64_t varint, Slice)
                 {
                     (void)wire; (void)varint;
                     switch (field)
                     {
                     case 1:
                         out.studyCollapsed = varint != 0;
                         break;
                     case 3:
                         out.lastDayStudied = static_cast<uint32_t>(varint);
                         break;
                     case 4:
                         out.newStudied = static_cast<int32_t>(varint);
                         break;
                     case 5:
                         out.reviewStudied = static_cast<int32_t>(varint);
                         break;
                     case 7:
                         out.millisecondsStudied = static_cast<int32_t>(varint);
                         break;
                     default:
                         break;
                     }
                     return true;
                 });
    return true;
}

bool parseDeck(const uint8_t *data, size_t size, DeckBlob &out)
{
    out = DeckBlob{};
    if (!data || size == 0)
        return false;
    bool sawAny = false;
    forEachField(data, size, [&](uint32_t field, uint32_t wire, uint64_t varint, Slice slice)
                 {
                     sawAny = true;
                     switch (field)
                     {
                     case 5: // common
                         if (wire == WIRE_LEN)
                             parseDeckCommon(slice.data, slice.size, out);
                         break;
                     case 6: // oneof kind.normal
                     case 2: // 旧编码里的 filtered
                     {
                         if (wire != WIRE_LEN)
                             break;
                         if (field == 2)
                             out.isFiltered = true;
                         // Normal 子消息
                         forEachField(slice.data, slice.size,
                                      [&](uint32_t subField, uint32_t subWire, uint64_t subVarint, Slice) {
                                          if (subWire != WIRE_VARINT)
                                              return true;
                                          switch (subField)
                                          {
                                          case 1:
                                              out.configId = static_cast<int64_t>(subVarint);
                                              break;
                                          case 2:
                                              out.extendNew = static_cast<uint32_t>(subVarint);
                                              break;
                                          case 3:
                                              out.extendReview = static_cast<uint32_t>(subVarint);
                                              break;
                                          case 6:
                                              out.reviewLimit = static_cast<uint32_t>(subVarint);
                                              out.hasReviewLimit = true;
                                              break;
                                          case 7:
                                              out.newLimit = static_cast<uint32_t>(subVarint);
                                              out.hasNewLimit = true;
                                              break;
                                          default:
                                              break;
                                          }
                                          return true;
                                      });
                         break;
                     }
                     default:
                         break;
                     }
                     return true;
                 });
    out.valid = sawAny;
    return sawAny;
}

bool parseTemplate(const uint8_t *data, size_t size, TemplateBlob &out)
{
    out = TemplateBlob{};
    if (!data || size == 0)
        return false;
    bool sawAny = false;
    // 注意：字段 2 是 name（字符串），字段 5 才是 config（嵌套消息）。
    // 早期把「field==2 当 q_format」的写法弄反了，会把模板名当成格式串，
    // 结果四张卡片的 qfmt/afmt 全空——这种错位在真实库上一眼可辨，
    // 单靠自造的测试数据是发现不了的。
    forEachField(data, size, [&](uint32_t field, uint32_t wire, uint64_t varint, Slice slice)
                 {
                     sawAny = true;
                     if (wire == WIRE_VARINT && field == 1)
                         out.ord = static_cast<uint32_t>(varint);
                     // 真实库（schema 18）的 templates.config 是平铺结构：
                     //   field 1 = q_format，field 2 = a_format（都不是嵌套消息）。
                     // 兼容工具生成的嵌套形态（field 5 = Config）只是防御性写法，
                     // 前提是 field 2 的内容看起来像模板（含 "{{"）。
                     else if (wire == WIRE_LEN && field == 2)
                     {
                         const std::string text = slice.str();
                         if (text.find("{{") != std::string::npos)
                             out.answerFormat = text;
                         else
                             out.name = text;
                     }
                     else if (wire == WIRE_LEN && field == 1 && slice.size > 0 &&
                              slice.data[0] == '{')
                         out.questionFormat = slice.str();
                     else if (wire == WIRE_LEN && field == 5)
                     {
                         Slice qFormat;
                         Slice aFormat;
                         if (getSlice(slice.data, slice.size, 1, qFormat))
                             out.questionFormat = qFormat.str();
                         if (getSlice(slice.data, slice.size, 2, aFormat))
                             out.answerFormat = aFormat.str();
                     }
                     return true;
                 });
    return sawAny;
}

bool parseField(const uint8_t *data, size_t size, FieldBlob &out)
{
    out = FieldBlob{};
    if (!data || size == 0)
        return false;
    bool sawAny = false;
    forEachField(data, size, [&](uint32_t field, uint32_t wire, uint64_t varint, Slice slice)
                 {
                     sawAny = true;
                     if (field == 1 && wire == WIRE_VARINT)
                         out.ord = static_cast<uint32_t>(varint);
                     else if (field == 2 && wire == WIRE_LEN)
                         out.name = slice.str();
                     return true;
                 });
    return sawAny;
}

bool parseNotetypeConfig(const uint8_t *data, size_t size, int &kind, bool &isCloze)
{
    kind = 0;
    isCloze = false;
    if (!data || size == 0)
        return false;
    uint64_t value = 0;
    if (getVarint(data, size, 1, value))
    {
        kind = static_cast<int>(value);
        isCloze = value == 1;
    }
    return true;
}

} // namespace AnkiProto
