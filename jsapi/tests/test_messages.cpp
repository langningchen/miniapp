// Messages 协议事件解析：验证交错块能被正确翻译成界面事件。
#include <iostream>
#include <string>
#include "AI/MessagesProtocol.hpp"

namespace
{
int failures = 0;
void check(bool ok, const std::string &name, const std::string &extra = "")
{
    std::cout << (ok ? "PASS " : "FAIL ") << name;
    if (!ok) { std::cout << "  " << extra; ++failures; }
    std::cout << "\n";
}

MessagesProtocol::BlockEvent parse(const std::string &json)
{
    MessagesProtocol::BlockEvent e;
    MessagesProtocol::parseEvent(json, e);
    return e;
}
} // namespace

int main()
{
    // 思考增量
    {
        auto e = parse(R"({"type":"content_block_delta","delta":{"type":"thinking_delta","thinking":"想一想"}})");
        check(e.kind == MessagesProtocol::BlockEvent::THINKING_TEXT, "识别 thinking_delta");
        check(e.text == "想一想", "提取思考文本", e.text);
    }

    // 正文增量
    {
        auto e = parse(R"({"type":"content_block_delta","delta":{"type":"text_delta","text":"答案"}})");
        check(e.kind == MessagesProtocol::BlockEvent::ANSWER_TEXT, "识别 text_delta");
        check(e.text == "答案", "提取正文文本", e.text);
    }

    // 搜索调用
    {
        auto e = parse(R"({"type":"content_block_start","content_block":{"type":"server_tool_use",
            "name":"deepseek_web_search","input":{"action":"search","queries":["北京天气","明天"]}}})");
        check(e.kind == MessagesProtocol::BlockEvent::TOOL_START, "识别搜索调用");
        check(e.action == "search", "action=search", e.action);
        check(e.query == "北京天气、明天", "合并查询词", e.query);
    }

    // 打开页面
    {
        auto e = parse(R"({"type":"content_block_start","content_block":{"type":"server_tool_use",
            "name":"deepseek_web_search","input":{"action":"open_page","url":"https://x.com"}}})");
        check(e.action == "open_page", "action=open_page", e.action);
        check(e.url == "https://x.com", "提取 URL", e.url);
    }

    // 页内查找
    {
        auto e = parse(R"({"type":"content_block_start","content_block":{"type":"server_tool_use",
            "name":"deepseek_web_search","input":{"action":"find_in_page","pattern":"330"}}})");
        check(e.action == "find_in_page", "action=find_in_page", e.action);
        check(e.query == "330", "提取查找词", e.query);
    }

    // 搜索结果块
    {
        auto e = parse(R"({"type":"content_block_start","content_block":{"type":"web_search_tool_result",
            "content":[{"a":1},{"b":2},{"c":3}]}})");
        check(e.kind == MessagesProtocol::BlockEvent::TOOL_RESULT, "识别搜索结果块");
        check(e.sources == 3, "统计来源数", std::to_string(e.sources));
        check(e.completed, "标记完成");
    }

    // 抓取结果块（单个对象）
    {
        auto e = parse(R"({"type":"content_block_start","content_block":{"type":"web_fetch_tool_result",
            "content":{"type":"web_fetch_result","url":"https://x"}}})");
        check(e.kind == MessagesProtocol::BlockEvent::TOOL_RESULT, "识别抓取结果块");
        check(e.sources == 1, "抓取结果算 1 条", std::to_string(e.sources));
    }

    // 抓取结果块要带上标题（open_page 的标题只能从这里拿到）
    {
        auto e = parse(R"({"type":"content_block_start","content_block":{"type":"web_fetch_tool_result",
            "content":{"type":"web_fetch_result","url":"https://x",
            "content":{"type":"document","title":"东京塔介绍"}}}})");
        check(e.kind == MessagesProtocol::BlockEvent::TOOL_RESULT, "抓取结果识别");
        check(e.title == "东京塔介绍", "提取页面标题", e.title);
    }

    // 搜索结果块取首条标题
    {
        auto e = parse(R"({"type":"content_block_start","content_block":{"type":"web_search_tool_result",
            "content":[{"title":"头条新闻","url":"https://a"},{"title":"第二条"}]}})");
        check(e.sources == 2, "两条结果", std::to_string(e.sources));
        check(e.title == "头条新闻", "取首条标题", e.title);
    }

    // 结果块要带 tool_use_id，用于乱序匹配
    {
        auto e = parse(R"({"type":"content_block_start","content_block":{"type":"web_fetch_tool_result",
            "tool_use_id":"srvtoolu_03","content":{"type":"web_fetch_result","url":"https://x"}}})");
        check(e.toolUseId == "srvtoolu_03", "结果块带 tool_use_id", e.toolUseId);
    }
    // 调用块也要带 id
    {
        auto e = parse(R"({"type":"content_block_start","content_block":{"type":"server_tool_use",
            "id":"srvtoolu_03","name":"deepseek_web_search","input":{"action":"open_page","url":"https://x"}}})");
        check(e.toolUseId == "srvtoolu_03", "调用块带 id", e.toolUseId);
        check(e.url == "https://x", "open_page 的 url 不混入 query", e.url);
        check(e.query.empty(), "open_page 的 query 为空", e.query);
    }
    // content_block_stop 不是工具结果（否则会出现两行），
    // 但它现在是有意义的：客户端工具的参数要等这一刻才拼完整，
    // 因此解析成 BLOCK_STOP 交给上层按 index 处理。
    {
        auto e = parse(R"({"type":"content_block_stop","index":1})");
        check(e.kind == MessagesProtocol::BlockEvent::BLOCK_STOP, "content_block_stop 解析为 BLOCK_STOP");
        check(e.text.empty(), "BLOCK_STOP 不带文本");
        check(e.sources == 0, "BLOCK_STOP 不算来源");
    }

    // 客户端工具：参数分片必须靠 index 归集
    // 真实响应里 content_block_start 的 input 恒为空对象，
    // 真正的参数随后以 input_json_delta 分片下发。
    {
        auto start = parse(R"({"type":"content_block_start","index":1,
            "content_block":{"type":"tool_use","id":"call_00_x","name":"ask_user","input":{}}})");
        check(start.kind == MessagesProtocol::BlockEvent::CLIENT_TOOL, "识别客户端工具开始");
        check(start.index == 1, "记录块序号", std::to_string(start.index));
        check(start.toolUseId == "call_00_x", "记录 tool_use_id", start.toolUseId);
        check(start.toolType == "ask_user", "记录工具名", start.toolType);

        auto delta = parse(R"({"type":"content_block_delta","index":1,
            "delta":{"type":"input_json_delta","partial_json":"{\"question\": \"哪类新闻？\""}})");
        check(delta.kind == MessagesProtocol::BlockEvent::TOOL_INPUT_DELTA, "识别参数分片");
        check(delta.index == 1, "参数分片带序号", std::to_string(delta.index));
        check(delta.text.find("哪类新闻") != std::string::npos, "参数分片带内容", delta.text);
    }

    // message_delta 由上层直接处理，不进 parseEvent
    {
        auto e = parse(R"({"type":"message_delta","delta":{"stop_reason":"tool_use"}})");
        check(e.kind == MessagesProtocol::BlockEvent::NONE, "message_delta 不进 parseEvent");
    }

    // 无关事件应被忽略
    {
        auto e = parse(R"({"type":"ping"})");
        check(e.kind == MessagesProtocol::BlockEvent::NONE, "忽略 ping");
    }
    // signature_delta 不是无关事件：思考模式续答必须把签名原样回传，
    // 上层要按 index 归集到对应的 thinking 块。
    {
        auto e = parse(R"({"type":"content_block_delta","index":0,"delta":{"type":"signature_delta","signature":"abc"}})");
        check(e.kind == MessagesProtocol::BlockEvent::THINKING_SIGNATURE, "signature_delta 解析为签名");
        check(e.text == "abc", "提取签名", e.text);
        check(e.index == 0, "签名带块序号", std::to_string(e.index));
    }
    // 坏 JSON 不崩溃
    {
        auto e = parse("{bad json");
        check(e.kind == MessagesProtocol::BlockEvent::NONE, "坏 JSON 返回 NONE");
    }

    // 服务端真实返回里 title 可能是 null（web_fetch_tool_result 抓取失败时）。
    // 旧实现用 value(key, std::string()) 取它，null 会抛 type_error.302，
    // SSE 行缓冲卡在同一条事件上，整段回答丢失（历史库里出现过空白回答）。
    {
        auto e = parse(R"({"type":"content_block_start","content_block":{"type":"web_fetch_tool_result",
            "content":{"type":"web_fetch_result","url":"https://x",
            "content":{"type":"document","title":null}}}})");
        check(e.kind == MessagesProtocol::BlockEvent::TOOL_RESULT, "null title 仍能识别结果块");
        check(e.title.empty(), "null title 按空串处理");
    }
    {
        auto e = parse(R"({"type":"content_block_start","content_block":{"type":"web_search_tool_result",
            "content":[{"title":null,"url":"https://a"}]}})");
        check(e.sources == 1, "搜索结果 null title 不抛异常");
        check(e.title.empty(), "搜索结果 null title 为空");
    }
    // 文本增量里的 text 为 null 时同样不能抛异常
    {
        auto e = parse(R"({"type":"content_block_delta","delta":{"type":"text_delta","text":null}})");
        check(e.text.empty(), "null text 安全忽略");
    }

    std::cout << "\n通过 " <<  (38 - failures)  << "/38\n";
    return failures ? 1 : 0;
}
