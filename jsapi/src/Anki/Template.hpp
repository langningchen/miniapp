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

// 卡片模板：把 note 的字段填进 qfmt / afmt。
//
// 只实现背诵需要的子集，取舍如下：
//   支持：{{字段名}}、{{FrontSide}}、{{#字段}}…{{/字段}}、{{^字段}}…{{/字段}}、
//         {{!注释}}、自定义过滤器 {{text:}} / {{type:}} / {{cloze:}}（cloze 去掉挖空标记）
//   不支持：{{includes}}、卡片样式 CSS（样式在界面里统一处理）、
//           模板脚本、媒体文件（卡片里的图片按 Markdown 图片语法交给渲染器，
//           渲染器本身也只显示 alt 与地址，不联网加载）
//
// 为什么不支持 CSS：这台设备的 Weex 环境没有 WebView，
// 卡片样式无法安全执行；界面用统一的 Markdown 视图呈现，视觉更一致。

#include <map>
#include <string>
#include <vector>

namespace AnkiTemplate
{
// 字段名 -> 内容。字段名来自模板，可能是中文。
using Fields = std::map<std::string, std::string>;

// 一组卡片模板（同一 note type 下可能有多张卡，这里只取第一张用于背诵）。
struct CardTemplate
{
    std::string name;
    std::string questionFormat;
    std::string answerFormat;
};

// 填空（cloze）笔记类型的最大序号：{{c1::...}} -> 1。
int maxClozeOrdinal(const std::string &text);

// 渲染模板。ordinal 用于 cloze（0 表示不处理 cloze）。
// fieldNames 是模板里出现过的字段名集合，用于给计数型条件块 {{#field}} 判断。
std::string render(const std::string &format, const Fields &fields, const Fields &frontSide,
                   int ordinal);

// 把 HTML 粗加工成 Markdown：<br> / <div> / </p> 转换行，
// <b>/<strong> 转 **，<i> 转 *，<code> 转反引号，去掉其余标签。
// 卡片字段里 HTML 很常见（导入 Anki 时编辑器存的就是 HTML），
// 直接丢给 Markdown 渲染器会把标签原样显示出来。
std::string htmlToMarkdown(const std::string &html);

// 取纯文本摘要（去标签、压空白、截断），用于牌组列表与卡片信息面板。
std::string plainSummary(const std::string &html, size_t limit);

// 剥掉 <style> / <script> / 注释块，这些内容在设备上没有意义。
std::string stripNoise(const std::string &html);

// 把媒体引用（<img src>）替换成「[图片: alt]」，避免渲染出空框。
std::string replaceMedia(const std::string &html);

} // namespace AnkiTemplate
