// 搜索意图判断：决定这一轮是否只声明 deepseek_web_search。
#include <iostream>
#include <string>
#include "AI/SearchIntent.hpp"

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
    check(needsWebSearch("你搜一下网络"), "中文“搜一下”");
    check(needsWebSearch("帮我联网查查上海天气"), "中文“联网/查查/天气”");
    check(needsWebSearch("查询最新政策"), "中文“查询/最新/政策”");
    check(needsWebSearch("这条新闻是真的吗，核实一下"), "中文“新闻/核实”");
    check(needsWebSearch("give me the latest news"), "英文 latest/news");
    check(needsWebSearch("Please look up this URL: https://example.com"), "英文 look up/url");
    check(needsWebSearch("VERIFY this fact"), "英文大小写不敏感");

    check(!needsWebSearch("解释一下什么是 s 区"), "普通知识问答不误判");
    check(!needsWebSearch("帮我写 50 字以内的介绍"), "字数限制不误判");
    check(!needsWebSearch("有没有可能 He 属于 p 区"), "模糊提问不误判");
    check(!needsWebSearch("把这段话翻译成英文"), "翻译不误判");
    check(!needsWebSearch(""), "空串");

    std::cout << (failures == 0 ? "\nALL TESTS PASSED\n" : "\nFAILED\n");
    return failures == 0 ? 0 : 1;
}
