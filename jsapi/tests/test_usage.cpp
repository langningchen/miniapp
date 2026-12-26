// 用量解析与费用计算：覆盖真实 usage 结构、缓存拆分与边界值。
#include <iostream>
#include <string>
#include <nlohmann/json.hpp>
#include "AI/Usage.hpp"

namespace
{
int failures = 0;
void check(bool ok, const std::string &name, const std::string &extra = "")
{
    std::cout << (ok ? "PASS " : "FAIL ") << name;
    if (!ok) { std::cout << "  " << extra; ++failures; }
    std::cout << "\n";
}

void checkLong(long long actual, long long expected, const std::string &name)
{
    check(actual == expected, name,
          "expected=" + std::to_string(expected) + " actual=" + std::to_string(actual));
}

void checkDouble(double actual, double expected, const std::string &name)
{
    const double diff = actual > expected ? actual - expected : expected - actual;
    check(diff < 1e-9, name,
          "expected=" + std::to_string(expected) + " actual=" + std::to_string(actual));
}
} // namespace

int main()
{
    // ── 解析 message_delta 的完整 usage ──────────────────────
    {
        Usage::Cost cost;
        nlohmann::json usage = {
            {"input_tokens", 1905},
            {"cache_creation_input_tokens", 0},
            {"cache_read_input_tokens", 1280},
            {"output_tokens", 72},
            {"server_tool_use", {{"web_search_requests", 2}, {"web_fetch_requests", 1}}},
        };
        Usage::applyUsage(usage, cost);
        checkLong(cost.inputTokens, 1905, "input_tokens 读取");
        checkLong(cost.cacheReadTokens, 1280, "cache_read 读取");
        checkLong(cost.outputTokens, 72, "output_tokens 读取");
        checkLong(cost.toolSearch, 2, "搜索次数读取");
        checkLong(cost.toolFetch, 1, "抓取次数读取");
        // 未命中 = 总输入 - 缓存命中，不能直接把总输入按未命中价收费
        checkLong(cost.uncachedInputTokens(), 625, "未命中输入拆分");
    }

    // ── message_start 先给部分值，message_delta 覆盖 ────────
    {
        Usage::Cost cost;
        Usage::applyUsage({{"input_tokens", 100}, {"output_tokens", 8}}, cost);
        checkLong(cost.inputTokens, 100, "首包 input 计入");
        // 第二包给出最终值，应覆盖而不是累加
        Usage::applyUsage({{"input_tokens", 1905}, {"output_tokens", 260}}, cost);
        checkLong(cost.inputTokens, 1905, "终包覆盖 input");
        checkLong(cost.outputTokens, 260, "终包覆盖 output");
    }

    // ── 字段缺失 / 类型异常 ──────────────────────────────────
    {
        Usage::Cost cost;
        nlohmann::json usage = {{"input_tokens", "123"}, {"output_tokens", 0}};
        Usage::applyUsage(usage, cost);
        checkLong(cost.inputTokens, 123, "字符串数字也能读");
        checkLong(cost.outputTokens, 0, "0 不被覆盖");
        Usage::applyUsage(nlohmann::json::array(), cost);
        checkLong(cost.inputTokens, 123, "非对象忽略");
    }

    // ── 费用计算：缓存命中与未命中分别计价 ──────────────────
    {
        Usage::Cost cost;
        cost.inputTokens = 1000000;   // 1M 输入
        cost.cacheReadTokens = 800000; // 其中 0.8M 命中
        cost.outputTokens = 100000;    // 0.1M 输出
        Usage::applyPricing(cost, "deepseek-flash");
        // 不管峰谷，三项费用都应大于 0，且总价等于三项之和
        check(cost.inputCost > 0, "未命中输入有费用");
        check(cost.cacheReadCost > 0, "缓存命中输入有费用");
        check(cost.outputCost > 0, "输出有费用");
        checkDouble(cost.totalCost, cost.inputCost + cost.cacheReadCost + cost.outputCost,
                    "总价等于三项之和");
        // 缓存命中单价必须低于未命中单价：同为 1M 时费用更小
        check(cost.cacheReadCost < cost.inputCost, "缓存命中比未命中便宜");
    }

    // ── 高级模型价格更高 ────────────────────────────────────
    {
        Usage::Cost flash, pro;
        flash.inputTokens = pro.inputTokens = 1000000;
        flash.outputTokens = pro.outputTokens = 1000000;
        Usage::applyPricing(flash, "deepseek-flash");
        Usage::applyPricing(pro, "deepseek-v4-pro");
        check(pro.totalCost > flash.totalCost, "pro 比 flash 贵");
    }

    // ── 速度计算：ttft 要从总耗时里扣掉 ─────────────────────
    {
        Usage::Cost cost;
        cost.outputTokens = 900;
        cost.totalMs = 3000;
        cost.ttftMs = 0;   // 无首字延迟
        checkDouble(cost.tokensPerSecond(), 300.0, "扣掉 ttft 后的速度");

        Usage::Cost withTtft;
        withTtft.outputTokens = 900;
        withTtft.totalMs = 3000;
        withTtft.ttftMs = 1000;  // 首字花了 1s，解码只用了 2s
        checkDouble(withTtft.tokensPerSecond(), 450.0, "首字延迟降低 tps");

        Usage::Cost noTime;
        checkDouble(noTime.tokensPerSecond(), 0.0, "无耗时返回 0");
    }

    // ── 无用量时不产生说明文字 ──────────────────────────────
    {
        Usage::Cost empty;
        check(empty.summary().empty(), "无数据时摘要为空");
        check(!empty.hasData(), "无数据时 hasData 为假");
    }

    // ── 摘要包含关键字段名 ──────────────────────────────────
    {
        Usage::Cost cost;
        cost.inputTokens = 1200;
        cost.cacheReadTokens = 960;
        cost.outputTokens = 260;
        cost.ttftMs = 320;
        cost.totalMs = 8600;
        Usage::applyPricing(cost, "deepseek-flash");
        const std::string summary = cost.summary();
        check(summary.find("t/s") != std::string::npos, "摘要含速度");
        check(summary.find("首 320ms") != std::string::npos, "摘要含首字延迟");
        check(summary.find("入 1.2K") != std::string::npos, "输入按 K 换算");
        check(summary.find("缓 960") != std::string::npos, "缓存命中数");
        check(summary.find("出 260") != std::string::npos, "输出 token");
        check(summary.find("(峰)") == std::string::npos, "不显示峰谷标记");
        check(summary.find("%") == std::string::npos, "不再显示命中率百分比");
        check(summary.find("￥") != std::string::npos, "摘要含费用");

        // 单位换算边界
        check(summary.find("K") < summary.find("M") || summary.find("M") == std::string::npos,
              "小数值不用 M");
    }

    std::cout << (failures == 0 ? "\nALL TESTS PASSED\n" : "\nFAILED\n");
    return failures == 0 ? 0 : 1;
}
