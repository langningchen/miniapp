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

#include <string>

// 设备上没法接调试器：日志是唯一能看到“流到底收到了什么”的通道。
// 直接写文件而不是用平台 log 宏，原因有两个：
//   1. 平台 log 会按行分片并加上前缀，长 JSON 会被截断，无法还原原始事件；
//   2. printf 在原生产生的工作线程里没有保证，逐行落盘更可靠。
namespace DebugLog
{
// 日志文件固定路径；超过 MAX_BYTES 时滚动成 .1，避免长期运行撑爆 userdisk。
static constexpr const char *PATH = "/userdisk/langningchen-debug.log";
static constexpr long MAX_BYTES = 2 * 1024 * 1024;

// 追加一行：自动补时间戳和换行，内部串行化，多线程可直接调用。
void line(const std::string &text);
// 带 key=value 前缀的便捷写法。
void kv(const std::string &key, const std::string &value);
void kvi(const std::string &key, long long value);
// 原始 SSE 分片：转义换行，保证一条记录只占一行。
void raw(const std::string &tag, const std::string &chunk);
} // namespace DebugLog
