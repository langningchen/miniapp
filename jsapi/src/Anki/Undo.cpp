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

#include "Undo.hpp"

#include <cstdlib>
#include <sstream>

namespace AnkiUndo
{
namespace
{
// 编码格式（长度前缀，彻底避免分隔符冲突）：
//   [varint label长度][label]
//   [varint timestamp]
//   [varint 卡片数]
//   每张卡片：
//     [varint cardId长度][cardId]
//     [varint before列数]（每列：[varint 长度][内容]）
//     [varint after列数]（同上）
//     [varint beforeFlags长度][beforeFlags]
//     [varint afterFlags长度][afterFlags]
//     [varint revlogId长度][revlogId]
//
// 为什么不用分隔符：卡片行是任意文本（包含控制字符），任何分隔符方案
// 都要配一套转义，而转义一旦有疏漏就静默丢数据——长度前缀没有这个问题。
void appendVarint(std::string &out, uint64_t value)
{
    while (value >= 0x80)
    {
        out.push_back(static_cast<char>((value & 0x7F) | 0x80));
        value >>= 7;
    }
    out.push_back(static_cast<char>(value));
}

bool readVarint(const std::string &text, size_t &cursor, uint64_t &value)
{
    value = 0;
    int shift = 0;
    while (cursor < text.size())
    {
        const uint8_t byte = static_cast<uint8_t>(text[cursor++]);
        value |= static_cast<uint64_t>(byte & 0x7F) << shift;
        if ((byte & 0x80) == 0)
            return true;
        shift += 7;
        if (shift > 63)
            return false;
    }
    return false;
}

void appendString(std::string &out, const std::string &text)
{
    appendVarint(out, text.size());
    out += text;
}

bool readString(const std::string &text, size_t &cursor, std::string &value)
{
    uint64_t length = 0;
    if (!readVarint(text, cursor, length))
        return false;
    if (cursor + length > text.size())
        return false;
    value.assign(text, cursor, static_cast<size_t>(length));
    cursor += static_cast<size_t>(length);
    return true;
}

void appendColumns(std::string &out, const std::vector<std::string> &columns)
{
    appendVarint(out, columns.size());
    for (const auto &column : columns)
        appendString(out, column);
}

bool readColumns(const std::string &text, size_t &cursor, std::vector<std::string> &columns)
{
    uint64_t count = 0;
    if (!readVarint(text, cursor, count))
        return false;
    if (count > 4096)
        return false;
    columns.clear();
    for (uint64_t index = 0; index < count; ++index)
    {
        std::string value;
        if (!readString(text, cursor, value))
            return false;
        columns.push_back(std::move(value));
    }
    return true;
}
} // namespace

void UndoStack::clear()
{
    undo.clear();
    redo.clear();
}

void UndoStack::push(const UndoEntry &entry)
{
    // 新操作到来时清空 redo：与所有编辑器一致，
    // 撤销后又做了新动作，原来的分支就不该还能前进。
    redo.clear();
    undo.push_back(entry);
    while (undo.size() > capacity)
        undo.pop_front();
}

void UndoStack::pushRedo(const UndoEntry &entry)
{
    redo.push_back(entry);
    while (redo.size() > capacity)
        redo.pop_front();
}

void UndoStack::pushUndoKeepRedo(const UndoEntry &entry)
{
    undo.push_back(entry);
    while (undo.size() > capacity)
        undo.pop_front();
}

bool UndoStack::popUndo(UndoEntry &entry)
{
    if (undo.empty())
        return false;
    entry = undo.back();
    undo.pop_back();
    return true;
}

bool UndoStack::peekUndo(UndoEntry &entry) const
{
    if (undo.empty())
        return false;
    entry = undo.back();
    return true;
}

bool UndoStack::popRedo(UndoEntry &entry)
{
    if (redo.empty())
        return false;
    entry = redo.back();
    redo.pop_back();
    return true;
}

std::string UndoStack::undoLabel() const
{
    return undo.empty() ? std::string() : undo.back().label;
}

std::string UndoStack::redoLabel() const
{
    return redo.empty() ? std::string() : redo.back().label;
}

std::string encodeRows(const std::vector<std::vector<std::string>> &rows)
{
    std::string out;
    appendColumns(out, rows.empty() ? std::vector<std::string>{} : rows.front());
    return out;
}

std::vector<std::vector<std::string>> decodeRows(const std::string &text)
{
    std::vector<std::vector<std::string>> rows;
    size_t cursor = 0;
    std::vector<std::string> columns;
    if (readColumns(text, cursor, columns))
        rows.push_back(std::move(columns));
    return rows;
}

std::string encodeEntry(const UndoEntry &entry)
{
    std::string out;
    appendString(out, entry.label);
    appendVarint(out, static_cast<uint64_t>(entry.timestamp));
    appendVarint(out, entry.cards.size());
    for (const auto &card : entry.cards)
    {
        appendString(out, card.cardId);
        appendColumns(out, card.before);
        appendColumns(out, card.after);
        appendString(out, card.beforeFlags);
        appendString(out, card.afterFlags);
        appendString(out, card.revlogId);
    }
    return out;
}

bool decodeEntry(const std::string &text, UndoEntry &entry)
{
    entry = UndoEntry{};
    size_t cursor = 0;
    if (!readString(text, cursor, entry.label))
        return false;
    uint64_t timestamp = 0;
    if (!readVarint(text, cursor, timestamp))
        return false;
    entry.timestamp = static_cast<int64_t>(timestamp);
    uint64_t cardCount = 0;
    if (!readVarint(text, cursor, cardCount))
        return false;
    if (cardCount > 10000)
        return false;
    for (uint64_t index = 0; index < cardCount; ++index)
    {
        CardSnapshot snapshot;
        if (!readString(text, cursor, snapshot.cardId))
            return false;
        if (!readColumns(text, cursor, snapshot.before))
            return false;
        if (!readColumns(text, cursor, snapshot.after))
            return false;
        if (!readString(text, cursor, snapshot.beforeFlags))
            return false;
        if (!readString(text, cursor, snapshot.afterFlags))
            return false;
        if (!readString(text, cursor, snapshot.revlogId))
            return false;
        entry.cards.push_back(std::move(snapshot));
    }
    return true;
}

} // namespace AnkiUndo
