// Copyright (C) 2025 Langning Chen
//
// This file is part of miniapp.

#include "SseLineBuffer.hpp"
#include "strUtils.hpp"
#include <exception>

void SseLineBuffer::feed(const char *data, size_t size, const std::function<void(const std::string &)> &callback)
{
    pending.append(data, size);

    // 一条事件解析失败时不能让整条流卡死。
    //
    // 旧实现把 callback 放在 erase 之前：一旦回调抛出（例如服务端某个
    // title 是 null，取值时 nlohmann 抛 type_error.302），pending 里的
    // 坏事件不会被消费，之后每个新分片都会重新处理同一条事件并再次抛出，
    // 于是正文永远追加不进去——现象就是“有概率突然停止、没有答案”。
    //
    // 现在先消费掉整行再回调；单个事件出错只记录异常，继续处理同一分片里
    // 后面的事件，最后把第一个异常抛给 Fetch 记日志。
    size_t consumed = 0;
    std::exception_ptr firstError;
    while (true)
    {
        const size_t lineEnd = pending.find('\n', consumed);
        if (lineEnd == std::string::npos)
            break;

        std::string line = pending.substr(consumed, lineEnd - consumed);
        consumed = lineEnd + 1;
        line = strUtils::trimEnd(line);
        if (line.empty())
            continue;
        // 兼容 "data: xxx" 与 "data:xxx" 两种写法。
        if (line.compare(0, 5, "data:") == 0)
        {
            std::string payload = strUtils::trimStart(line.substr(5));
            if (!payload.empty() && callback)
            {
                try
                {
                    callback(payload);
                }
                catch (...)
                {
                    if (!firstError)
                        firstError = std::current_exception();
                }
            }
        }
    }
    pending.erase(0, consumed);
    if (firstError)
        std::rethrow_exception(firstError);
}

void SseLineBuffer::flush(const std::function<void(const std::string &)> &callback)
{
    if (pending.empty())
        return;
    std::string line = strUtils::trimEnd(pending);
    pending.clear();
    if (line.compare(0, 5, "data:") == 0)
    {
        std::string payload = strUtils::trimStart(line.substr(5));
        if (!payload.empty() && callback)
            callback(payload);
    }
}

