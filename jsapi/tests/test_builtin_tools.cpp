// 内置工具 ask_user 的解析与 tool_result 构造。
#include <iostream>
#include <string>
#include <nlohmann/json.hpp>
#include "AI/BuiltinTools.hpp"

namespace
{
int failures = 0;
void check(bool ok, const std::string &name, const std::string &extra = "")
{
    std::cout << (ok ? "PASS " : "FAIL ") << name;
    if (!ok) { std::cout << "  " << extra; ++failures; }
    std::cout << "\n";
}
} // namespace

int main()
{
    // ── 两个开关都关闭时不声明任何工具 ──────────────────────
    {
        auto tools = BuiltinTools::toolDeclarations(false, true, false);
        check(tools.is_array() && tools.empty(), "全部关闭时返回空数组");
    }

    // ── ask_user 关闭、count_text 开启：仍要声明字数工具 ──────
    {
        auto tools = BuiltinTools::toolDeclarations(false, true, true);
        check(tools.is_array() && tools.size() == 1, "仅声明 count_text");
        check(tools[0]["name"] == "count_text", "工具名为 count_text");
    }

    // ── 开启时声明 ask_user + count_text ─────────────────────
    {
        auto tools = BuiltinTools::toolDeclarations(true, true);
        check(tools.is_array() && tools.size() == 2, "开启时声明两个工具");
        const auto &tool = tools[0];
        check(tool["name"] == "ask_user", "第一个工具是 ask_user");
        check(tool.contains("input_schema"), "带 input_schema");
        check(tool["input_schema"]["properties"].contains("question"), "schema 含 question");
        check(tool["input_schema"]["properties"].contains("options"), "schema 含 options");
        check(tool["input_schema"]["required"].size() == 2, "question 与 options 必填");
        // 描述必须写清使用场景，否则模型不会主动调用
        const std::string description = tool["description"];
        check(description.find("含糊") != std::string::npos, "描述写明含糊时调用");
        // 描述里必须明确允许“说到一半再问”，否则模型只会在开头追问。
        check(description.find("说到一半") != std::string::npos, "描述允许中途追问");

        // count_text：参数可以全部省略（默认统计用户最近一条消息）
        const auto &countTool = tools[1];
        check(countTool["name"] == "count_text", "第二个工具是 count_text");
        check(countTool.contains("input_schema"), "字数工具带 schema");
        check(countTool["input_schema"]["properties"].contains("text"), "schema 含 text");
        check(countTool["input_schema"]["required"].empty(), "字数工具无需必填参数");
        const std::string countDescription = countTool["description"];
        check(countDescription.find("多少字") != std::string::npos, "描述写明何时统计");
        check(countDescription.find("不要自己估算") != std::string::npos, "禁止模型估算");
    }

    // ── 解析 Messages 协议的 tool_use 块 ────────────────────
    {
        nlohmann::json block = {
            {"type", "tool_use"},
            {"id", "toolu_abc"},
            {"name", "ask_user"},
            {"input", {
                {"question", "你想关注哪类新闻？"},
                {"options", nlohmann::json::array({
                    {{"label", "科技"}, {"value", "tech"}},
                    {{"label", "财经"}},
                })},
                {"allow_free_input", true},
            }},
        };
        BuiltinTools::AskUserRequest request;
        check(BuiltinTools::parseAskUser(block, request), "解析成功");
        check(request.toolUseId == "toolu_abc", "tool_use_id 正确");
        check(request.question == "你想关注哪类新闻？", "问题正确");
        check(request.options.size() == 2, "选项数正确");
        check(request.options[0].value == "tech", "显式 value 保留");
        // 缺 value 时回退到 label，否则回传的是空值
        check(request.options[1].value == "财经", "缺 value 时用 label");
        check(request.allowFreeInput, "允许自由输入");
    }

    // ── 非 ask_user 的块要放过 ──────────────────────────────
    {
        nlohmann::json block = {
            {"type", "tool_use"}, {"id", "x"}, {"name", "other_tool"},
            {"input", {{"question", "q"}, {"options", nlohmann::json::array()}}},
        };
        BuiltinTools::AskUserRequest request;
        check(!BuiltinTools::parseAskUser(block, request), "其他工具不误判");
    }

    // ── 缺 question 视为无效 ────────────────────────────────
    {
        nlohmann::json block = {
            {"type", "tool_use"}, {"id", "x"}, {"name", "ask_user"},
            {"input", {{"options", nlohmann::json::array({{{"label", "a"}}})}}},
        };
        BuiltinTools::AskUserRequest request;
        check(!BuiltinTools::parseAskUser(block, request), "缺 question 无效");
    }

    // ── chat/completions 形态（arguments 是 JSON 字符串）───
    {
        nlohmann::json block = {
            {"id", "call_1"},
            {"function", {
                {"name", "ask_user"},
                {"arguments", "{\"question\":\"要哪种格式？\",\"options\":[{\"label\":\"表格\"}]}"},
            }},
        };
        BuiltinTools::AskUserRequest request;
        check(BuiltinTools::parseAskUser(block, request), "chat 形态解析成功");
        check(request.question == "要哪种格式？", "chat 形态问题正确");
        check(request.options.size() == 1, "chat 形态选项数正确");
    }

    // ── 用户回答的文本拼接 ──────────────────────────────────
    {
        check(BuiltinTools::buildResultText({"科技"}, "") == "科技", "单选");
        check(BuiltinTools::buildResultText({"科技", "财经"}, "") == "科技、财经", "多选");
        check(BuiltinTools::buildResultText({"科技"}, "只看国内") == "科技；补充说明：只看国内",
              "选项加自由输入");
        check(BuiltinTools::buildResultText({}, "随便") == "随便", "仅自由输入");
        // 用户什么都没做时必须明确告知，否则模型会自己编答案
        check(BuiltinTools::buildResultText({}, "") == "用户未作答", "未作答显式标注");
    }

    // ── tool_use / tool_result 消息对 ───────────────────────
    {
        BuiltinTools::AskUserRequest request;
        request.toolUseId = "toolu_abc";
        request.question = "你想关注哪类新闻？";

        nlohmann::json messages = nlohmann::json::array();
        BuiltinTools::appendToolExchange(messages, request, "科技");
        // 只生成 tool_result：assistant 的 tool_use 由原始 content 块回放，
        // 补造会缺 thinking 签名而被服务端拒绝。
        check(messages.size() == 1, "只生成 tool_result 一条");
        check(messages[1 - 1]["role"] == "user", "这一条是 user");
        check(messages[0]["content"][0]["type"] == "tool_result", "带 tool_result");
        // tool_result 必须引用同一个 id，否则服务端报 400
        check(messages[0]["content"][0]["tool_use_id"] == "toolu_abc", "tool_use_id 配对");
        check(messages[0]["content"][0]["content"] == "科技", "结果内容正确");
    }

    // ── 通用客户端工具解析（不止 ask_user）─────────────────
    {
        nlohmann::json block = {
            {"type", "tool_use"}, {"id", "call_count"},
            {"name", "count_text"},
            {"input", {{"text", "你好世界"}}},
        };
        BuiltinTools::ClientToolCall call;
        check(BuiltinTools::parseClientTool(block, call), "解析 count_text 调用");
        check(call.toolUseId == "call_count", "通用解析保留 id");
        check(call.name == "count_text", "通用解析保留工具名");
        check(call.input["text"] == "你好世界", "通用解析保留参数");
        check(BuiltinTools::isClientTool("count_text"), "count_text 被识别为客户端工具");
        check(!BuiltinTools::isClientTool("deepseek_web_search"), "服务端工具不误判");
        check(BuiltinTools::clientToolTitle("count_text", call.input) == "统计字数",
              "显式文本的工具行标题");
    }
    {
        nlohmann::json block = {
            {"type", "tool_use"}, {"id", "call_count2"},
            {"name", "count_text"}, {"input", nlohmann::json::object()},
        };
        BuiltinTools::ClientToolCall call;
        check(BuiltinTools::parseClientTool(block, call), "空参数也能解析");
        check(BuiltinTools::clientToolTitle("count_text", call.input) == "统计用户消息字数",
              "留空时标题说明统计对象");
    }

    // ── tool_result 转录：assistant -> user -> assistant 的闭环 ──
    {
        nlohmann::json blocks = nlohmann::json::array({
            {{"type", "thinking"}, {"thinking", "先数一下"}, {"signature", "sig"}},
            {{"type", "text"}, {"text", "我来统计。"}},
            {{"type", "tool_use"}, {"id", "call_count"}, {"name", "count_text"},
             {"input", nlohmann::json::object()}},
        });
        BuiltinTools::ToolResult result;
        result.toolUseId = "call_count";
        result.content = "{\"chars\":3}";
        const auto transcript = BuiltinTools::appendToolResults(blocks, {result});
        check(transcript["messages"].size() == 2, "追加后两条消息");
        check(transcript["messages"][0]["role"] == "assistant", "第一条是 assistant");
        check(transcript["messages"][0]["content"].size() == 3, "原始块完整保留");
        check(transcript["messages"][1]["role"] == "user", "第二条是 user");
        check(transcript["messages"][1]["content"][0]["type"] == "tool_result", "带 tool_result");
        check(transcript["messages"][1]["content"][0]["tool_use_id"] == "call_count", "id 配对");
        check(transcript["messages"][1]["content"][0]["content"] == "{\"chars\":3}", "内容回传");

        // 已有转录时只追加，不重复包一层 assistant
        const auto appended = BuiltinTools::appendToolResults(transcript, {result});
        check(appended["messages"].size() == 3, "二次追加仍递增");
        check(appended["messages"][1]["role"] == "user" &&
              appended["messages"][2]["role"] == "user", "继续追加 user 结果");
    }

    // ── 回放：思考模式保留 thinking，非思考模式剔除 ──────────
    {
        nlohmann::json blocks = nlohmann::json::array({
            {{"type", "thinking"}, {"thinking", "想"}, {"signature", "sig"}},
            {{"type", "text"}, {"text", "答"}},
            {{"type", "tool_use"}, {"id", "x"}, {"name", "count_text"},
             {"input", nlohmann::json::object()}},
        });
        const auto withThinking = BuiltinTools::replayMessages(blocks, true);
        check(withThinking.size() == 1, "旧数据回放成一条 assistant");
        check(withThinking[0]["content"].size() == 3, "思考模式保留 thinking");

        const auto withoutThinking = BuiltinTools::replayMessages(blocks, false);
        check(withoutThinking.size() == 1, "非思考仍回放 assistant");
        check(withoutThinking[0]["content"].size() == 2, "非思考剔除 thinking");
        check(withoutThinking[0]["content"][0]["type"] == "text", "正文保留");
        check(withoutThinking[0]["content"][1]["type"] == "tool_use", "tool_use 保留");
    }

    // 转录回放按顺序展开，user(tool_result) 不能被压进 assistant
    {
        nlohmann::json transcript = {{"messages", nlohmann::json::array({
            {{"role", "assistant"}, {"content", nlohmann::json::array({
                {{"type", "tool_use"}, {"id", "x"}, {"name", "count_text"},
                 {"input", nlohmann::json::object()}},
            })}},
            {{"role", "user"}, {"content", nlohmann::json::array({
                {{"type", "tool_result"}, {"tool_use_id", "x"}, {"content", "ok"}},
            })}},
        })}};
        const auto replayed = BuiltinTools::replayMessages(transcript, true);
        check(replayed.size() == 2, "转录逐条回放");
        check(replayed[0]["role"] == "assistant", "第一条 assistant");
        check(replayed[1]["role"] == "user", "第二条 user");
        check(replayed[1]["content"][0]["tool_use_id"] == "x", "tool_result 原样保留");
    }

    // ── 历史修复：忽略追问选项后直接发新消息 ──────────────────
    {
        nlohmann::json messages = nlohmann::json::array({
            {{"role", "user"}, {"content", "你好"}},
            {{"role", "assistant"}, {"content", nlohmann::json::array({
                {{"type", "tool_use"}, {"id", "call_orphan"}, {"name", "ask_user"},
                 {"input", {{"question", "选哪个？"}}}},
            })}},
            {{"role", "user"}, {"content", "不选了，直接讲下一个"}},
        });
        const auto repaired = BuiltinTools::repairToolUsePairs(messages);
        check(repaired.size() == 3, "缺结果时合并进下一条 user");
        check(repaired[1]["role"] == "assistant", "assistant 位置不变");
        check(repaired[2]["role"] == "user", "结果与原消息合并");
        check(repaired[2]["content"][0]["type"] == "tool_result", "补的是 tool_result");
        check(repaired[2]["content"][0]["tool_use_id"] == "call_orphan", "id 对得上");
        check(repaired[2]["content"][1]["type"] == "text", "原用户文字保留");
        check(repaired[2]["content"][1]["text"] == "不选了，直接讲下一个", "原文未改动");
    }
    {
        nlohmann::json messages = nlohmann::json::array({
            {{"role", "assistant"}, {"content", nlohmann::json::array({
                {{"type", "tool_use"}, {"id", "call_ok"}, {"name", "count_text"},
                 {"input", nlohmann::json::object()}},
            })}},
            {{"role", "user"}, {"content", nlohmann::json::array({
                {{"type", "tool_result"}, {"tool_use_id", "call_ok"}, {"content", "ok"}},
            })}},
        });
        const auto repaired = BuiltinTools::repairToolUsePairs(messages);
        check(repaired.size() == 2, "已有结果时不重复补");
        check(repaired[1]["content"][0]["tool_use_id"] == "call_ok", "原结果保留");
    }
    {
        nlohmann::json messages = nlohmann::json::array({
            {{"role", "assistant"}, {"content", nlohmann::json::array({
                {{"type", "tool_use"}, {"id", "call_last"}, {"name", "count_text"},
                 {"input", nlohmann::json::object()}},
            })}},
        });
        const auto repaired = BuiltinTools::repairToolUsePairs(messages);
        check(repaired.size() == 2, "末尾缺结果也要补");
        check(repaired[1]["role"] == "user", "末尾补 user");
        check(repaired[1]["content"][0]["tool_use_id"] == "call_last", "末尾 id 配对");
    }

    // 孤儿 tool_result：tool_use 不在紧邻的上一消息里，要降级成文本
    {
        nlohmann::json messages = nlohmann::json::array({
            {{"role", "assistant"}, {"content", nlohmann::json::array({
                {{"type", "tool_use"}, {"id", "call_a"}, {"name", "ask_user"},
                 {"input", {{"question", "选哪个？"}}}},
            })}},
            {{"role", "user"}, {"content", "不选了"}},
            {{"role", "user"}, {"content", nlohmann::json::array({
                {{"type", "tool_result"}, {"tool_use_id", "call_a"}, {"content", "用户未作答"}},
            })}},
        });
        const auto repaired = BuiltinTools::repairToolUsePairs(messages);
        check(repaired.size() == 3, "孤儿结果不额外增加消息");
        check(repaired[1]["content"][0]["type"] == "tool_result", "紧邻的补结果保留");
        check(repaired[2]["content"][0]["type"] == "text", "孤儿结果降级为文本");
        check(repaired[2]["content"][0]["text"] == "用户未作答", "孤儿结果内容保留");
    }

    std::cout << (failures == 0 ? "\nALL TESTS PASSED\n" : "\nFAILED\n");
    return failures == 0 ? 0 : 1;
}
