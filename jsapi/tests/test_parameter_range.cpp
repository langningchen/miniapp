// 参数范围与“留空用默认”的请求体构造检查，取值依据 DeepSeek 官方实测。
#include <iostream>
#include <string>
#include <nlohmann/json.hpp>
#include "AI/ParameterRange.hpp"

namespace
{
int failures = 0;
void check(bool ok, const std::string &name, const std::string &extra = "")
{
    std::cout << (ok ? "PASS " : "FAIL ") << name;
    if (!ok) { std::cout << "  " << extra; ++failures; }
    std::cout << "\n";
}

// 与 AI::generateResponse 中构造请求体的规则一致
nlohmann::json buildBody(int maxTokens, double temperature, double topP, int effort)
{
    nlohmann::json body;
    body["model"] = "deepseek-chat";
    if (maxTokens > 0) body["max_tokens"] = ParameterRange::clampMaxTokens(maxTokens);
    if (temperature >= 0) body["temperature"] = ParameterRange::clampTemperature(temperature);
    if (topP > 0) body["top_p"] = ParameterRange::clampTopP(topP);
    static const char *const names[] = {"", "low", "high", "max"};
    if (effort >= 1 && effort <= 3)
        body["thinking"] = {{"type", "enabled"}, {"effort", names[effort]}};
    return body;
}
} // namespace

int main()
{
    // 官方上限
    check(ParameterRange::clampMaxTokens(393217) == 393216, "max_tokens 上限截断到 393216");
    check(ParameterRange::clampMaxTokens(0) == 1, "max_tokens 下限截断到 1");
    check(ParameterRange::clampTemperature(2.5) == 2.0, "temperature 上限 2");
    check(ParameterRange::clampTemperature(-1) == 0.0, "temperature 下限 0");
    check(ParameterRange::clampTopP(1.5) == 1.0, "top_p 上限 1");
    check(ParameterRange::clampTopP(0) > 0, "top_p 不会等于 0（官方开区间）");

    // 留空 = 不发送字段
    {
        auto body = buildBody(0, -1, 0, 0);
        check(!body.contains("max_tokens"), "留空时不发送 max_tokens");
        check(!body.contains("temperature"), "留空时不发送 temperature");
        check(!body.contains("top_p"), "留空时不发送 top_p");
        check(!body.contains("thinking"), "思考关闭时不发送 thinking");
        check(body["model"] == "deepseek-chat", "模型字段始终存在");
    }

    // 显式设置 = 发送
    {
        auto body = buildBody(8192, 0.7, 0.9, 2);
        check(body["max_tokens"] == 8192, "发送 max_tokens");
        check(body["temperature"] == 0.7, "发送 temperature");
        check(body["top_p"] == 0.9, "发送 top_p");
        check(body["thinking"]["effort"] == "high", "思考等级 high");
    }

    // 边界值合法（0 度、1 度、最高长度）
    {
        auto body = buildBody(393216, 0.0, 1.0, 3);
        check(body["temperature"] == 0.0, "temperature=0 合法并发送");
        check(body["top_p"] == 1.0, "top_p=1 合法并发送");
        check(body["max_tokens"] == 393216, "max_tokens=393216 合法");
        check(body["thinking"]["effort"] == "max", "思考等级 max");
    }

    // 越界值被截断而不是发出非法请求
    {
        auto body = buildBody(999999, 9.9, 9.9, 1);
        check(body["max_tokens"] == 393216, "越界 max_tokens 截断");
        check(body["temperature"] == 2.0, "越界 temperature 截断");
        check(body["top_p"] == 1.0, "越界 top_p 截断");
        check(body["thinking"]["effort"] == "low", "思考等级 low");
    }

    std::cout << "\n通过 " << (20 - failures) << "/20\n";
    return failures ? 1 : 0;
}
