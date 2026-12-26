// Copyright (C) 2025 Langning Chen
//
// This file is part of miniapp.
//
// SseLineBuffer 的回归测试：流式响应按 curl 回调分块到达，任意切分点都不能丢 token。

#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "../src/SseLineBuffer.hpp"

namespace
{
int failures = 0;

void check(bool condition, const std::string &what, int line)
{
    if (condition)
        return;
    std::cout << "FAIL line " << line << ": " << what << '\n';
    ++failures;
}

#define CHECK(expr) check((expr), #expr, __LINE__)
} // namespace

int main()
{
    // 1) 逐字节喂入：每个 token 都必须完整出现
    {
        SseLineBuffer buffer;
        std::vector<std::string> events;
        auto callback = [&](const std::string &payload)
        { events.push_back(payload); };

        const std::string stream = "data: {\"a\":1}\n\ndata: {\"b\":2}\n\ndata: [DONE]\n\n";
        for (char character : stream)
            buffer.feed(&character, 1, callback);

        CHECK(events.size() == 3);
        if (events.size() == 3)
        {
            CHECK(events[0] == "{\"a\":1}");
            CHECK(events[1] == "{\"b\":2}");
            CHECK(events[2] == "[DONE]");
        }
    }

    // 2) 事件被切成两半时，前半段必须等到完整行才触发
    {
        SseLineBuffer buffer;
        std::vector<std::string> events;
        auto callback = [&](const std::string &payload)
        { events.push_back(payload); };

        const std::string first = "data: {\"tok";
        buffer.feed(first.data(), first.size(), callback);
        CHECK(events.empty());

        const std::string second = "en\":\"A\"}\n";
        buffer.feed(second.data(), second.size(), callback);
        CHECK(events.size() == 1);
        if (events.size() == 1)
            CHECK(events[0] == "{\"token\":\"A\"}");
    }

    // 3) 最后一条没有换行结尾时由 flush 补齐
    {
        SseLineBuffer buffer;
        std::vector<std::string> events;
        auto callback = [&](const std::string &payload)
        { events.push_back(payload); };

        const std::string head = "data: one\n";
        buffer.feed(head.data(), head.size(), callback);
        const std::string tail = "data: two";
        buffer.feed(tail.data(), tail.size(), callback);
        CHECK(events.size() == 1);

        buffer.flush(callback);
        CHECK(events.size() == 2);
        if (events.size() == 2)
            CHECK(events[1] == "two");
    }

    // 4) 注释行、事件名、空行忽略；CRLF 正确剥离
    {
        SseLineBuffer buffer;
        std::vector<std::string> events;
        auto callback = [&](const std::string &payload)
        { events.push_back(payload); };

        const std::string stream = ": ping\r\nevent: message\r\ndata:{\"c\":3}\r\n\r\n";
        buffer.feed(stream.data(), stream.size(), callback);
        CHECK(events.size() == 1);
        if (events.size() == 1)
            CHECK(events[0] == "{\"c\":3}");
    }

    // 5) 一次回调里包含多个事件，顺序必须保持
    {
        SseLineBuffer buffer;
        std::vector<std::string> events;
        auto callback = [&](const std::string &payload)
        { events.push_back(payload); };

        std::string stream;
        for (int index = 0; index < 50; ++index)
            stream += "data: " + std::to_string(index) + "\n";
        buffer.feed(stream.data(), stream.size(), callback);

        CHECK(events.size() == 50);
        for (size_t index = 0; index < events.size(); ++index)
            CHECK(events[index] == std::to_string(index));
    }

    // 6) 单个事件回调抛异常后，不能卡在同一条事件上。
    //    旧实现的 erase 在回调之后，异常一出现 pending 就永远消费不掉，
    //    之后每个分片都重复处理坏事件——正文再也追加不进去。
    {
        SseLineBuffer buffer;
        std::vector<std::string> events;
        auto callback = [&](const std::string &payload)
        {
            events.push_back(payload);
            if (payload == "bad")
                throw std::runtime_error("callback failed");
        };

        const std::string stream = "data: bad\ndata: ok\n";
        bool threw = false;
        try
        {
            buffer.feed(stream.data(), stream.size(), callback);
        }
        catch (const std::runtime_error &)
        {
            threw = true;
        }
        CHECK(threw);
        // 同一分片里排在坏事件后面的事件仍要处理
        CHECK(events.size() == 2);
        if (events.size() == 2)
        {
            CHECK(events[0] == "bad");
            CHECK(events[1] == "ok");
        }

        // 下一批分片只处理新事件，不会重放 bad
        const std::string next = "data: next\n";
        buffer.feed(next.data(), next.size(), callback);
        CHECK(events.size() == 3);
        if (events.size() == 3)
            CHECK(events[2] == "next");
    }

    if (failures == 0)
        std::cout << "all SseLineBuffer tests passed\n";
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
