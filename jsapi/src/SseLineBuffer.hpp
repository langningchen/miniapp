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
#include <functional>

// SSE 流式响应需要跨 curl 回调保留未成行的半截数据，
// 否则每次回调都会丢掉末尾被切断的 token（表现为输出偶发缺字）。
class SseLineBuffer
{
public:
    std::string pending;

    // 追加新数据，逐行回调完整事件；不完整行留到下次。
    void feed(const char *data, size_t size, const std::function<void(const std::string &)> &callback);
    // 连接结束时冲刷最后一个没有换行结尾的事件。
    void flush(const std::function<void(const std::string &)> &callback);
};
