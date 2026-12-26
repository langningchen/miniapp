// 时间注入文本的格式与边界检查。
#include <cstdio>
#include <ctime>
#include <string>
#include <iostream>

// 与 AI::buildContextInjection 相同的实现，用于独立验证。
static std::string buildContextInjection()
{
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    if (localtime_r(&now, &local) == nullptr)
        return {};
    static const char *const weekdays[] = {"周日", "周一", "周二", "周三", "周四", "周五", "周六"};
    char buffer[64] = {0};
    std::snprintf(buffer, sizeof(buffer), "%04d-%02d-%02d %02d:%02d %s",
                  local.tm_year + 1900, local.tm_mon + 1, local.tm_mday,
                  local.tm_hour, local.tm_min,
                  weekdays[(local.tm_wday + 7) % 7]);
    std::string context = "当前本地时间 ";
    context += buffer;
    context += "，请以此为准推算，无需复述。";
    return context;
}

int main()
{
    int fail = 0;
    auto check = [&](const char *name, bool ok, const std::string &extra = "")
    {
        std::cout << (ok ? "PASS " : "FAIL ") << name << (ok ? "" : (" " + extra)) << "\n";
        if (!ok) ++fail;
    };

    const std::string text = buildContextInjection();
    check("非空", !text.empty());
    check("包含时间前缀", text.find("当前本地时间 ") == 0, text);
    std::time_t now = std::time(nullptr);
    const int year = std::localtime(&now)->tm_year + 1900;
    check("包含年份", text.find(std::to_string(year)) != std::string::npos, text);
    check("包含星期", text.find("周") != std::string::npos, text);
    check("要求不复述", text.find("无需复述") != std::string::npos, text);
    // 长度要短：这是每轮都附加的上下文，不能挤占 token 预算
    check("长度可控", text.size() < 120, std::to_string(text.size()));

    std::cout << "\n样例: " << text << "\n";
    std::cout << "\n通过 " << (6 - fail) << "/6\n";
    return fail ? 1 : 0;
}
