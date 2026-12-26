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

// 牌组树：展开/收起后的先序列表 + 各牌组三色计数。
//
// 牌组名用 "A::B::C" 表达层级，与 Anki 一致。这里不建树结构，
// 直接用名字排序 + 前缀匹配算层级：同步与导入都按名字走，
// 建树反而多一层容易和同步数据对不上的映射。

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace AnkiDeck
{
struct CardCount
{
    int newCards = 0;
    int learningCards = 0;
    int reviewCards = 0;
};

struct DeckRow
{
    std::string id;
    // 完整名字，界面按这个名字定位牌组
    std::string name;
    // 最后一段，列表里只显示这一段，父级用缩进表达
    std::string leaf;
    int depth = 0;
    // 直属卡片（不含子牌组）
    CardCount direct;
    // 含所有子牌组的合计
    CardCount total;
    // 子树里是否有被折叠的牌组（用于显示展开/收起箭头）
    bool collapsible = false;
    bool collapsed = false;
    int64_t mtime = 0;
};

// 按名字校验并规范化：去掉首尾空白，段内不能为空。
// 返回 false 表示名字非法（例如 "A::" / " ::B"）。
bool normalizeName(const std::string &raw, std::string &normalized);

// 深度："" -> -1，"A" -> 0，"A::B" -> 1
int depthOf(const std::string &name);

// 名字的最后一段
std::string leafOf(const std::string &name);

// child 是否是 parent 的子孙（不含自身）
bool isDescendantOf(const std::string &child, const std::string &parent);

// 把一组牌组整理成展开状态下的先序列表。
//   decks     : id -> 名字
//   counts    : 名字 -> 直属计数（没有卡片的牌组可以不出现）
//   collapsed : 名字 -> 是否折叠
// 折叠的牌组只隐藏其子孙，自身仍然出现。
std::vector<DeckRow> buildTree(const std::map<std::string, std::string> &decks,
                               const std::map<std::string, CardCount> &counts,
                               const std::map<std::string, bool> &collapsed);

// 求某个牌组（含子孙）的合计计数。
CardCount totalCounts(const std::map<std::string, CardCount> &counts,
                      const std::string &deckName);

} // namespace AnkiDeck
