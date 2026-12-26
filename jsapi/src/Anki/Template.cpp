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

#include "Template.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>

namespace AnkiTemplate
{
namespace
{
bool isSpace(char ch) { return std::isspace(static_cast<unsigned char>(ch)) != 0; }

std::string trim(const std::string &text)
{
    size_t begin = 0;
    size_t end = text.size();
    while (begin < end && isSpace(text[begin]))
        ++begin;
    while (end > begin && isSpace(text[end - 1]))
        --end;
    return text.substr(begin, end - begin);
}

std::string lower(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char ch)
                   { return static_cast<char>(std::tolower(ch)); });
    return text;
}

// 找匹配的 {{/name}}，支持嵌套。返回闭合标记的起始位置，找不到返回 npos。
size_t findClosing(const std::string &format, size_t searchFrom, const std::string &name)
{
    const std::string openTag = "{{#" + name + "}}";
    const std::string closeTag = "{{/" + name + "}}";
    int depth = 1;
    size_t position = searchFrom;
    while (position < format.size())
    {
        const size_t nextOpen = format.find(openTag, position);
        const size_t nextClose = format.find(closeTag, position);
        if (nextClose == std::string::npos)
            return std::string::npos;
        if (nextOpen != std::string::npos && nextOpen < nextClose)
        {
            ++depth;
            position = nextOpen + openTag.size();
            continue;
        }
        --depth;
        if (depth == 0)
            return nextClose;
        position = nextClose + closeTag.size();
    }
    return std::string::npos;
}

// 把 {{c1::答案}} 里的答案按 ordinal 决定是否显示。
std::string resolveCloze(const std::string &text, int ordinal)
{
    std::string output;
    size_t position = 0;
    while (position < text.size())
    {
        const size_t open = text.find("{{c", position);
        if (open == std::string::npos)
        {
            output.append(text, position, std::string::npos);
            break;
        }
        output.append(text, position, open - position);
        // 解析序号：{{c12::
        size_t cursor = open + 3;
        int number = 0;
        while (cursor < text.size() && std::isdigit(static_cast<unsigned char>(text[cursor])))
        {
            number = number * 10 + (text[cursor] - '0');
            ++cursor;
        }
        if (cursor + 1 >= text.size() || text.compare(cursor, 2, "::") != 0)
        {
            output.append(text, open, 3);
            position = open + 3;
            continue;
        }
        const size_t bodyStart = cursor + 2;
        // 找到匹配的 }}，允许内容里含有 {{c...}} 之外的花括号。
        const size_t close = text.find("}}", bodyStart);
        if (close == std::string::npos)
        {
            output.append(text, open, std::string::npos);
            break;
        }
        const std::string body = text.substr(bodyStart, close - bodyStart);
        if (ordinal > 0 && number == ordinal)
        {
            // 当前要背的那一号：显示挖空占位
            output += "<span class=\"cloze\">[...]</span>";
        }
        else
        {
            output += body;
        }
        position = close + 2;
    }
    return output;
}
} // namespace

int maxClozeOrdinal(const std::string &text)
{
    int maximum = 0;
    size_t position = 0;
    while ((position = text.find("{{c", position)) != std::string::npos)
    {
        size_t cursor = position + 3;
        int number = 0;
        while (cursor < text.size() && std::isdigit(static_cast<unsigned char>(text[cursor])))
        {
            number = number * 10 + (text[cursor] - '0');
            ++cursor;
        }
        if (cursor + 1 < text.size() && text.compare(cursor, 2, "::") == 0)
            maximum = std::max(maximum, number);
        position += 3;
    }
    return maximum;
}

namespace
{
bool fieldPresent(const std::string &name, const Fields &fields)
{
    auto it = fields.find(name);
    if (it == fields.end())
        return false;
    const std::string value = trim(it->second);
    return !value.empty() && value != "&nbsp;";
}

std::string renderOnce(const std::string &format, const Fields &fields, const Fields &frontSide,
                       int ordinal, int depth)
{
    if (depth > 6)
        return std::string(); // 防御模板互相引用导致的无限递归
    std::string output;
    size_t position = 0;
    while (position < format.size())
    {
        const size_t open = format.find("{{", position);
        if (open == std::string::npos)
        {
            output.append(format, position, std::string::npos);
            break;
        }
        output.append(format, position, open - position);
        const size_t close = format.find("}}", open + 2);
        if (close == std::string::npos)
        {
            output.append(format, open, std::string::npos);
            break;
        }
        const std::string token = format.substr(open + 2, close - open - 2);
        position = close + 2;

        if (!token.empty() && token[0] == '!')
            continue; // {{!注释}}

        if (!token.empty() && token[0] == '#')
        {
            const std::string name = trim(token.substr(1));
            const size_t bodyStart = position;
            const size_t bodyEnd = findClosing(format, position, name);
            if (bodyEnd == std::string::npos)
                continue;
            const std::string body = format.substr(bodyStart, bodyEnd - bodyStart);
            if (fieldPresent(name, fields))
                output += renderOnce(body, fields, frontSide, ordinal, depth + 1);
            // 跳过闭合标记 {{/name}}：长度必须是 3 + name.size() + 2，
            // 早期写成 +3 会多吃一个字符，把紧跟的 "}}" 留在输出里。
            position = bodyEnd + 3 + name.size() + 2;
            continue;
        }

        if (!token.empty() && token[0] == '^')
        {
            const std::string name = trim(token.substr(1));
            const size_t bodyStart = position;
            // 反向块用 {{#name}} 找结束位置太绕，这里直接找 {{/name}}。
            const std::string closeTag = "{{/" + name + "}}";
            const size_t bodyEnd = format.find(closeTag, position);
            if (bodyEnd == std::string::npos)
                continue;
            const std::string body = format.substr(bodyStart, bodyEnd - bodyStart);
            if (!fieldPresent(name, fields))
                output += renderOnce(body, fields, frontSide, ordinal, depth + 1);
            position = bodyEnd + closeTag.size();
            continue;
        }

        if (!token.empty() && (token[0] == '/' || token[0] == '}'))
            continue; // 孤立的闭合标记

        // 普通字段：可能有过滤器，形如 "cloze:text:字段名"
        std::vector<std::string> filters;
        std::string fieldName = token;
        size_t colon = fieldName.find(':');
        while (colon != std::string::npos)
        {
            filters.push_back(trim(fieldName.substr(0, colon)));
            fieldName = fieldName.substr(colon + 1);
            colon = fieldName.find(':');
        }
        fieldName = trim(fieldName);
        if (fieldName == "FrontSide")
        {
            output += frontSide.empty() ? std::string() : frontSide.begin()->second;
            continue;
        }

        std::string value;
        auto it = fields.find(fieldName);
        if (it != fields.end())
            value = it->second;

        for (auto filterIt = filters.rbegin(); filterIt != filters.rend(); ++filterIt)
        {
            const std::string filter = lower(trim(*filterIt));
            if (filter == "cloze")
                value = resolveCloze(value, ordinal);
            else if (filter == "text")
                value = htmlToMarkdown(value);
            else if (filter == "type")
                value = value; // 作答输入框：设备上不给输入，保留答案文本
        }
        output += value;
    }
    return output;
}
} // namespace

std::string render(const std::string &format, const Fields &fields, const Fields &frontSide,
                   int ordinal)
{
    return renderOnce(format, fields, frontSide, ordinal, 0);
}

std::string stripNoise(const std::string &html)
{
    std::string output;
    size_t position = 0;
    const char *blockTags[] = {"<style", "<script", "<!--"};
    while (position < html.size())
    {
        size_t nearest = std::string::npos;
        const char *nearestTag = nullptr;
        for (const char *tag : blockTags)
        {
            const size_t found = html.find(tag, position);
            if (found != std::string::npos && (nearest == std::string::npos || found < nearest))
            {
                nearest = found;
                nearestTag = tag;
            }
        }
        if (nearest == std::string::npos)
        {
            output.append(html, position, std::string::npos);
            break;
        }
        output.append(html, position, nearest - position);
        // 对应的结束标记
        std::string closing;
        if (nearestTag[1] == '!')
            closing = "-->";
        else
            closing = std::string("</") + (nearestTag + 1) + ">";
        const size_t end = html.find(closing, nearest);
        position = end == std::string::npos ? html.size() : end + closing.size();
    }
    return output;
}

std::string replaceMedia(const std::string &html)
{
    std::string output = html;
    size_t position = 0;
    while ((position = output.find("<img", position)) != std::string::npos)
    {
        const size_t close = output.find('>', position);
        if (close == std::string::npos)
            break;
        const std::string tag = output.substr(position, close - position);
        std::string alt;
        const size_t altPosition = lower(tag).find("alt=");
        if (altPosition != std::string::npos)
        {
            size_t begin = altPosition + 4;
            if (begin < tag.size() && (tag[begin] == '"' || tag[begin] == '\''))
            {
                const char quote = tag[begin];
                const size_t end = tag.find(quote, begin + 1);
                if (end != std::string::npos)
                    alt = tag.substr(begin + 1, end - begin - 1);
            }
        }
        if (alt.empty())
            alt = "图片";
        output.replace(position, close + 1 - position, "[图片: " + alt + "]");
        position += 1;
    }
    return output;
}

std::string htmlToMarkdown(const std::string &html)
{
    std::string text = stripNoise(html);
    text = replaceMedia(text);

    // 段落/换行类标签统一折算成换行。
    struct Replacement
    {
        const char *from;
        bool openTag; // true 表示只匹配 "<b>" 这类开标签
        const char *to;
    };
    const Replacement replacements[] = {
        {"<br>", false, "\n"},
        {"<br/>", false, "\n"},
        {"<br />", false, "\n"},
        {"</div>", false, "\n"},
        {"</p>", false, "\n"},
        {"</li>", false, "\n"},
        {"<b>", false, "**"},
        {"</b>", false, "**"},
        {"<strong>", false, "**"},
        {"</strong>", false, "**"},
        {"<i>", false, "*"},
        {"</i>", false, "*"},
        {"<em>", false, "*"},
        {"</em>", false, "*"},
        {"<code>", false, "`"},
        {"</code>", false, "`"},
        {"<u>", false, "__"},
        {"</u>", false, "__"},
    };

    std::string output;
    size_t position = 0;
    while (position < text.size())
    {
        if (text[position] != '<')
        {
            output.push_back(text[position++]);
            continue;
        }
        const size_t close = text.find('>', position);
        if (close == std::string::npos)
        {
            output.append(text, position, std::string::npos);
            break;
        }
        const std::string rawTag = text.substr(position, close + 1 - position);
        const std::string tag = lower(rawTag);
        bool replaced = false;
        for (const auto &replacement : replacements)
        {
            if (tag == replacement.from)
            {
                output += replacement.to;
                replaced = true;
                break;
            }
        }
        if (!replaced)
        {
            // 其余标签（含带属性的 <div class=...>）直接丢弃。
            // 列表项开标签补一个 Markdown 项目符号，保持结构可读。
            if (tag == "<li>")
                output += "\n- ";
            else if (tag[1] == 'h' && tag.size() == 4 && std::isdigit(static_cast<unsigned char>(tag[2])))
                output += "\n";
        }
        position = close + 1;
    }

    // HTML 实体：只处理最常见的几个，避免出现 &nbsp; 之类。
    struct Entity
    {
        const char *from;
        const char *to;
    };
    const Entity entities[] = {
        {"&nbsp;", " "}, {"&amp;", "&"}, {"&lt;", "<"}, {"&gt;", ">"},
        {"&quot;", "\""}, {"&#39;", "'"}, {"&mdash;", "—"}, {"&ndash;", "–"},
    };
    for (const auto &entity : entities)
    {
        std::string::size_type found = 0;
        while ((found = output.find(entity.from, found)) != std::string::npos)
        {
            output.replace(found, std::string(entity.from).size(), entity.to);
            found += std::string(entity.to).size();
        }
    }

    // 压缩多余空行：连续 3 个以上换行折成 2 个。
    std::string compact;
    int newlines = 0;
    for (char ch : output)
    {
        if (ch == '\n')
        {
            ++newlines;
            if (newlines > 2)
                continue;
        }
        else
            newlines = 0;
        compact.push_back(ch);
    }
    return trim(compact);
}

std::string plainSummary(const std::string &html, size_t limit)
{
    std::string text = htmlToMarkdown(html);
    // 摘要用于列表里显示前若干字，带上 ** 之类的标记只会占位置，
    // 这里把它们去掉（只处理纯文本场景，不追求完整的 Markdown 解析）。
    {
        std::string stripped;
        stripped.reserve(text.size());
        for (size_t index = 0; index < text.size(); ++index)
        {
            if (text[index] == '*' || text[index] == '`')
                continue;
            if (text[index] == '_' && index + 1 < text.size() && text[index + 1] == '_')
            {
                ++index;
                continue;
            }
            stripped += text[index];
        }
        text = stripped;
    }
    std::string compact;
    bool lastSpace = true;
    for (char ch : text)
    {
        if (ch == '\n' || ch == '\r' || ch == '\t')
            ch = ' ';
        if (ch == ' ')
        {
            if (lastSpace)
                continue;
            lastSpace = true;
        }
        else
            lastSpace = false;
        compact.push_back(ch);
    }
    compact = trim(compact);
    if (compact.size() <= limit)
        return compact;
    // 按 UTF-8 字符边界截断，避免半个汉字。
    size_t cut = limit;
    while (cut > 0 && (static_cast<unsigned char>(compact[cut]) & 0xC0) == 0x80)
        --cut;
    return compact.substr(0, cut) + "…";
}

} // namespace AnkiTemplate
