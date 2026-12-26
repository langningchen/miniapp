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

// 撤销 / 重做栈。
//
// 只放「状态快照」，不放反向操作：背诵端的每个操作（答题、挂起、埋藏）
// 影响的行都很少（一条卡片 + 一条 revlog），直接存快照最稳——
// 反向操作算错了会静默改坏排期，快照恢复则天然正确。
//
// 卡片快照用文本保存，恢复时原样写回，不经过任何重新计算。

#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace AnkiUndo
{
// 一条卡片的前后状态。
struct CardSnapshot
{
    std::string cardId;
    // 卡片行的完整内容（SQL 列值，按官方列序）
    std::vector<std::string> before;
    std::vector<std::string> after;
    std::string beforeFlags;
    std::string afterFlags;
    // 本次操作追加的 revlog 行 id（撤销时删除）
    std::string revlogId;
};

// 一次用户操作。
struct UndoEntry
{
    // 界面显示的动作名，例如「评分：记得」「挂起」
    std::string label;
    int64_t timestamp = 0;
    std::vector<CardSnapshot> cards;
    // 牌组折叠状态属于界面偏好，不进撤销（与 Anki 一致）
};

class UndoStack
{
public:
    UndoStack() = default;
    // 容量上限：内存里只留最近若干步，够用且不会无限增长。
    explicit UndoStack(size_t capacity) : capacity(capacity) {}

    void clear();
    void push(const UndoEntry &entry);
    bool canUndo() const { return !undo.empty(); }
    bool canRedo() const { return !redo.empty(); }
    // 取出并移除栈顶（没有时返回 false）
    bool popUndo(UndoEntry &entry);
    // 只读栈顶，不弹出
    bool peekUndo(UndoEntry &entry) const;
    bool popRedo(UndoEntry &entry);
    // 压入 redo 栈（撤销后调用）
    void pushRedo(const UndoEntry &entry);
    // 压入 undo 栈（重做后调用，此时不应清空 redo）
    void pushUndoKeepRedo(const UndoEntry &entry);
    std::string undoLabel() const;
    std::string redoLabel() const;
    size_t undoDepth() const { return undo.size(); }
    size_t redoDepth() const { return redo.size(); }

private:
    size_t capacity = 50;
    std::deque<UndoEntry> undo;
    std::deque<UndoEntry> redo;
};

// 编码 / 解码一条快照（用于把撤销栈落盘，退出应用再进来还能撤销）。
std::string encodeEntry(const UndoEntry &entry);
bool decodeEntry(const std::string &text, UndoEntry &entry);

// 把若干行编码成一段文本：每行一串字段，用 \x1f 分隔，行之间用 \x1e。
std::string encodeRows(const std::vector<std::vector<std::string>> &rows);
std::vector<std::vector<std::string>> decodeRows(const std::string &text);

} // namespace AnkiUndo
