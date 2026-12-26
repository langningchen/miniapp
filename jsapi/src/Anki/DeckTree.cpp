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

#include "DeckTree.hpp"

#include <algorithm>
#include <cctype>

namespace AnkiDeck
{
namespace
{
// Anki 牌组层级分隔符有两代：
//   schema 11 及更早：可见的 "::"（"A::B::C"）
//   schema 18（2.1.50+）：不可见的 ASCII 0x1F（"A\x1fB\x1fC"）
// 官方桌面端显示时把 0x1F 渲染成 "::"；这里两者都接受，
// 内部统一按 0x1F 处理，输出给界面时再转回 "::"。
constexpr const char *SEPARATOR = "::";
constexpr size_t SEPARATOR_LEN = 2;
constexpr char SEARCH_SEPARATOR = '\x1f';

std::string trim(const std::string &text)
{
    size_t begin = 0;
    size_t end = text.size();
    while (begin < end && std::isspace(static_cast<unsigned char>(text[begin])))
        ++begin;
    while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1])))
        --end;
    return text.substr(begin, end - begin);
}
} // namespace

int depthOf(const std::string &name)
{
    if (name.empty())
        return -1;
    int depth = 0;
    // 两种分隔符都算一层
    for (size_t index = 0; index < name.size(); ++index)
    {
        if (name[index] == SEARCH_SEPARATOR)
            ++depth;
        else if (name[index] == ':' && index + 1 < name.size() && name[index + 1] == ':')
        {
            ++depth;
            ++index;
        }
    }
    return depth;
}

std::string leafOf(const std::string &name)
{
    // 取最后一个分隔符之后的部分（两种分隔符都支持）
    size_t cut = 0;
    for (size_t index = 0; index < name.size(); ++index)
    {
        if (name[index] == SEARCH_SEPARATOR || (name[index] == ':' && index + 1 < name.size() &&
                                                name[index + 1] == ':'))
        {
            cut = index + (name[index] == SEARCH_SEPARATOR ? 1 : 2);
            if (name[index] == ':')
                ++index;
        }
    }
    return name.substr(cut);
}

bool normalizeName(const std::string &raw, std::string &normalized)
{
    const std::string trimmed = trim(raw);
    if (trimmed.empty())
        return false;
    // 先把 0x1F 归一成 "::"，后面按同一套逻辑处理。
    std::string canonical;
    canonical.reserve(trimmed.size());
    for (char ch : trimmed)
    {
        if (ch == SEARCH_SEPARATOR)
            canonical += SEPARATOR;
        else
            canonical += ch;
    }
    std::string result;
    size_t start = 0;
    while (true)
    {
        const size_t position = canonical.find(SEPARATOR, start);
        const std::string segment =
            trim(position == std::string::npos ? canonical.substr(start)
                                               : canonical.substr(start, position - start));
        // 空段说明名字里有 "A::" / "::A" / "A::::B"，Anki 会拒绝这种牌组。
        if (segment.empty())
            return false;
        if (!result.empty())
            result += SEPARATOR;
        result += segment;
        if (position == std::string::npos)
            break;
        start = position + SEPARATOR_LEN;
    }
    normalized = result;
    return true;
}

bool isDescendantOf(const std::string &child, const std::string &parent)
{
    if (parent.empty() || child.size() <= parent.size())
        return false;
    if (child.compare(0, parent.size(), parent) != 0)
        return false;
    // 紧接着父名的必须是分隔符，否则 "ABC" 会被当成 "AB" 的子孙。
    // 两种分隔符都要认（schema 18 用 0x1F）。
    const char next = child[parent.size()];
    if (next == SEARCH_SEPARATOR)
        return true;
    return next == ':' && parent.size() + 1 < child.size() && child[parent.size() + 1] == ':';
}

namespace
{
CardCount sumCounts(const std::map<std::string, CardCount> &counts,
                    const std::string &deckName, bool includeDescendants)
{
    CardCount total;
    auto self = counts.find(deckName);
    if (self != counts.end())
        total = self->second;
    if (!includeDescendants)
        return total;
    for (const auto &item : counts)
    {
        if (!isDescendantOf(item.first, deckName))
            continue;
        total.newCards += item.second.newCards;
        total.learningCards += item.second.learningCards;
        total.reviewCards += item.second.reviewCards;
    }
    return total;
}
} // namespace

CardCount totalCounts(const std::map<std::string, CardCount> &counts,
                      const std::string &deckName)
{
    return sumCounts(counts, deckName, true);
}

std::vector<DeckRow> buildTree(const std::map<std::string, std::string> &decks,
                               const std::map<std::string, CardCount> &counts,
                               const std::map<std::string, bool> &collapsed)
{
    // 名字自带层级前缀，字典序恰好就是「深度优先先序」，不必真建树。
    std::vector<std::pair<std::string, std::string>> ordered; // (name, id)
    ordered.reserve(decks.size());
    for (const auto &item : decks)
        ordered.emplace_back(item.second, item.first);
    // 与桌面端一致：不区分大小写的字典序（"A" 与 "a" 相邻）。
    // 用原始字典序会把大写排到小写前面，折叠后看起来像乱序。
    std::sort(ordered.begin(), ordered.end(),
              [](const std::pair<std::string, std::string> &left,
                 const std::pair<std::string, std::string> &right)
              {
                  size_t index = 0;
                  while (index < left.first.size() && index < right.first.size())
                  {
                      const unsigned char a = static_cast<unsigned char>(left.first[index]);
                      const unsigned char b = static_cast<unsigned char>(right.first[index]);
                      const int lowerA = std::tolower(a);
                      const int lowerB = std::tolower(b);
                      if (lowerA != lowerB)
                          return lowerA < lowerB;
                      ++index;
                  }
                  if (left.first.size() != right.first.size())
                      return left.first.size() < right.first.size();
                  return left.first < right.first;
              });

    // 先算出每个名字有没有子牌组，供折叠箭头使用。
    // 必须拿「全部牌组名」去比对：在收起状态下子孙恰好被跳过时，
    // 用相邻元素判断会把父级误判成叶子节点，箭头就消失了。
    std::map<std::string, bool> hasChildren;
    for (const auto &parent : ordered)
    {
        for (const auto &candidate : ordered)
        {
            if (isDescendantOf(candidate.first, parent.first))
            {
                hasChildren[parent.first] = true;
                break;
            }
        }
    }

    std::vector<DeckRow> rows;
    rows.reserve(ordered.size());
    // 注意：调用方传进来的 collapsed 只有靠名字判断的折叠标记，
    // 行内的 collapsed 字段必须在「被跳过之前」就填好——折叠的牌组自身
    // 仍然要出现在列表里（只是不展开子孙），所以下面先判折叠再判跳过。
    // 折叠后要隐藏的深度（含）：1000 表示当前没有任何折叠生效。
    int hiddenBelowDepth = 1000;

    for (const auto &item : ordered)
    {
        const std::string &name = item.first;
        const int depth = depthOf(name);
        // 遇到深度回到折叠层之外的名字，折叠就结束了。
        if (depth < hiddenBelowDepth)
            hiddenBelowDepth = 1000;
        if (depth >= hiddenBelowDepth)
            continue;

        DeckRow row;
        row.id = item.second;
        row.name = name;
        row.leaf = leafOf(name);
        row.depth = depth;
        row.direct = sumCounts(counts, name, false);
        row.total = sumCounts(counts, name, true);
        row.collapsible = hasChildren[name];
        auto collapsedIt = collapsed.find(name);
        row.collapsed = collapsedIt != collapsed.end() && collapsedIt->second;
        // 折叠只隐藏子孙，自身仍然显示。
        if (row.collapsed)
            hiddenBelowDepth = depth + 1;

        rows.push_back(row);
    }
    return rows;
}

} // namespace AnkiDeck
