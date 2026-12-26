// ToolActivity 解析回归测试：用真实 DeepSeek 响应结构验证。
#include <iostream>
#include <fstream>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>
#include "AI/ToolActivity.hpp"

namespace
{
int failures = 0;

void check(bool ok, const std::string &name, const std::string &extra = "")
{
    std::cout << (ok ? "PASS " : "FAIL ") << name;
    if (!ok)
    {
        std::cout << "  " << extra;
        ++failures;
    }
    std::cout << "\n";
}
} // namespace

int main(int argc, char **argv)
{
    const std::string fixture = argc > 1 ? argv[1] : "jsapi/tests/fixtures/deepseek_web_search.json";
    std::ifstream in(fixture);
    if (!in)
    {
        std::cout << "SKIP: 找不到 " << fixture << "\n";
        return 0;
    }
    std::stringstream buffer;
    buffer << in.rdbuf();
    const auto response = nlohmann::json::parse(buffer.str());

    const auto &groups = response["choices"][0]["message"]["server_tool_calls"];
    std::vector<ToolActivity> activities;
    for (const auto &group : groups)
        for (const auto &call : group["calls"])
            activities.push_back(ToolActivity::fromJson(call, group.value("index", 0)));

    check(!activities.empty(), "真实响应包含工具调用");
    if (!activities.empty())
    {
        const auto &first = activities.front();
        check(first.mark == ToolMark::SEARCH, "类型识别为搜索");
        check(first.done, "状态识别为已完成");
        check(first.sources > 0, "来源数大于 0", std::to_string(first.sources));
        check(!first.title.empty(), "提取到查询词", first.title);
        check(first.title.find("、") == std::string::npos || first.title.size() < 80,
              "查询词截断到两条以内", first.title);
    }

    // 未知结构要降级为 OTHER，而不是崩溃或静默丢弃
    {
        const auto unknown = nlohmann::json::parse(R"({"index":3,"type":"mystery_tool"})");
        ToolActivity activity = ToolActivity::fromJson(unknown, 0);
        check(activity.mark == ToolMark::OTHER, "未知工具降级为 OTHER");
        check(activity.step == 3, "使用服务端 index");
    }

    // 非对象输入不崩溃
    {
        ToolActivity activity = ToolActivity::fromJson(nlohmann::json::array(), 7);
        check(activity.step == 7, "非法输入退回外层下标");
    }

    // 查询词多于两条时只保留前两条
    {
        const auto many = nlohmann::json::parse(
            R"({"index":0,"kind":"search","action":{"type":"search","queries":["a","b","c","d"]}})");
        ToolActivity activity = ToolActivity::fromJson(many, 0);
        check(activity.title == "a、b", "查询词最多两条", activity.title);
    }

    std::cout << "\n通过 " << (10 - failures) << "/10\n";
    return failures ? 1 : 0;
}
