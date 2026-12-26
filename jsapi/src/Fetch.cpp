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

#include "Fetch.hpp"
#include "SseLineBuffer.hpp"
#include "DebugLog.hpp"
#include "strUtils.hpp"
#include <iostream>
#include <mutex>
// 旧版 glibc++ 没有 basic_string::data() 的非 const 重载（GLIBCXX_3.4.26），
// 通过宏把它显式指向 &str[0]，避免链接出运行时缺失的符号。
#if defined(__GLIBCXX__) && !defined(_GLIBCXX_HAVE_STD_STRING_DATA_CXX11)
#endif

// 传值参数在旧版 libstdc++ 的 C++17 模式下会隐式调用 basic_string::data()，
// 而目标设备只导出到 GLIBCXX_3.4.22。改为 const 引用再显式赋值。
Response::Response(int status, const std::string &body) : status(status), body(body), ok(status >= 200 && status < 300) {}
nlohmann::json Response::json()
{
    try
    {
        return nlohmann::json::parse(body);
    }
    catch (const nlohmann::json::parse_error &e)
    {
        throw std::runtime_error("Failed to parse JSON: " + std::string(e.what()));
    }
}
std::string Response::text() { return body; }
bool Response::isOk() { return ok; }

size_t Fetch::WriteCallback(void *contents, size_t size, size_t nmemb, std::string *data)
{
    size_t totalSize = size * nmemb;
    data->append((char *)contents, totalSize);
    return totalSize;
}

static int xferinfo(void *clientp, curl_off_t dltotal, curl_off_t dlnow, curl_off_t ultotal, curl_off_t ulnow)
{
    const FetchOptions *options = static_cast<const FetchOptions *>(clientp);
    if (options && options->cancelled && options->cancelled->load())
        return 1;
    return 0;
}
size_t Fetch::StreamWriteCallback(void *contents, size_t size, size_t nmemb, void *userdata)
{
    size_t totalSize = size * nmemb;
    try
    {
        const FetchOptions *options = static_cast<const FetchOptions *>(userdata);
        if (options && options->cancelled && options->cancelled->load())
        {
            // 取消是用户主动中止，但仍要记一笔：否则日志里会看到流突然中断。
            DebugLog::line("stream: cancelled by user");
            return 0;
        }
        if (options && options->streamCallback)
        {
            // 原始分片先落盘再解析：解析失败时还能靠原文定位丢在哪一步。
            DebugLog::raw("chunk", std::string(static_cast<const char *>(contents), totalSize));
            options->lineBuffer.feed(static_cast<const char *>(contents), totalSize, options->streamCallback);
        }
    }
    catch (const std::exception &e)
    {
        // 解析异常以前只打到 stderr，设备上根本看不到；
        // 而包装函数一旦吞掉异常，流就会悄无声息地停在半个事件上。
        DebugLog::kv("stream: callback exception", e.what());
        std::cerr << "Stream write callback error: " << e.what() << std::endl;
    }
    return totalSize;
}

// 就地解析 header 行：跳过前导空白，按第一个 ':' 拆成键值，
// 去掉尾部 CR/LF 和值前空白。不构造临时子串对象。
bool Fetch::ReadHeaderInto(const std::string &rawHeader, std::string &key, std::string &value)
{
    const char *begin = rawHeader.c_str();
    const char *end = begin + rawHeader.size();

    while (begin < end && (*begin == ' ' || *begin == '\t'))
        ++begin;

    const char *colon = nullptr;
    for (const char *cursor = begin; cursor < end; ++cursor)
    {
        if (*cursor == ':')
        {
            colon = cursor;
            break;
        }
    }
    if (!colon)
        return false;

    const char *keyEnd = colon;
    while (keyEnd > begin && (keyEnd[-1] == ' ' || keyEnd[-1] == '\t'))
        --keyEnd;

    const char *valueBegin = colon + 1;
    while (valueBegin < end && (*valueBegin == ' ' || *valueBegin == '\t'))
        ++valueBegin;

    const char *valueEnd = end;
    while (valueEnd > valueBegin && (valueEnd[-1] == '\r' || valueEnd[-1] == '\n'))
        --valueEnd;

    key.assign(begin, static_cast<size_t>(keyEnd - begin));
    value.assign(valueBegin, static_cast<size_t>(valueEnd - valueBegin));
    return !key.empty();
}

size_t Fetch::HeaderCallback(char *buffer, size_t size, size_t nitems, std::unordered_map<std::string, std::string> *headers)
{
    size_t totalSize = size * nitems;
    if (!headers)
        return totalSize;

    const std::string rawHeader(buffer, totalSize);
    std::string key, value;
    if (ReadHeaderInto(rawHeader, key, value))
        (*headers)[key] = value;
    return totalSize;
}

// 在库加载时完成全局初始化：curl/OpenSSL 的多线程安全依赖它，
// 放到首次请求时再初始化会和模块线程池里的并发调用产生竞争。
__attribute__((constructor)) static void initCurlGlobally()
{
    curl_global_init(CURL_GLOBAL_DEFAULT);
}

void Fetch::ensureGlobalInit()
{
    // 构造函数已处理；这里只做兜底，避免静态初始化顺序问题。
    static std::once_flag flag;
    std::call_once(flag, []()
                   { curl_global_init(CURL_GLOBAL_DEFAULT); });
}

Response Fetch::fetch(const std::string &url, const FetchOptions &options)
{
    ensureGlobalInit();

    CURL *curl = curl_easy_init();
    if (!curl)
        THROW_CURL_ERROR(CURLE_FAILED_INIT);

    long responseCode = 0;
    std::string responseBody;
    std::unordered_map<std::string, std::string> responseHeaders;

    ASSERT_CURL_OK(curl_easy_setopt(curl, CURLOPT_URL, url.c_str()));
    ASSERT_CURL_OK(curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, HeaderCallback));
    ASSERT_CURL_OK(curl_easy_setopt(curl, CURLOPT_HEADERDATA, &responseHeaders));
    // 超时策略：
    //   非流式请求设总超时，避免无响应时线程长期挂起；
    //   流式请求禁用总超时，只保留“连接/无数据”超时。
    //       长回答要几十秒甚至更久，CURLOPT_TIMEOUT 会把它拦腰砍断，
    //       收到的事件就止于半个句子——这正是“最后几个 token 没输出”的成因。
    if (options.stream)
    {
        ASSERT_CURL_OK(curl_easy_setopt(curl, CURLOPT_TIMEOUT, 0L));
        ASSERT_CURL_OK(curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, options.timeout > 0 ? options.timeout : 15));
        // CURLOPT_LOW_SPEED_* 只在真的断流时才触发，不会误伤思考阶段的长静默。
        ASSERT_CURL_OK(curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L));
        ASSERT_CURL_OK(curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 120L));
        // SSE 必须关掉缓冲：否则 curl 会把小分片攒大再交回调，
        // 事件到达时间被推迟，思考与工具行的实时性也就没了。
        ASSERT_CURL_OK(curl_easy_setopt(curl, CURLOPT_BUFFERSIZE, 1024L));
        ASSERT_CURL_OK(curl_easy_setopt(curl, CURLOPT_TCP_NODELAY, 1L));
    }
    else if (options.timeout > 0)
        ASSERT_CURL_OK(curl_easy_setopt(curl, CURLOPT_TIMEOUT, options.timeout));
    ASSERT_CURL_OK(curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, options.followRedirects ? 1L : 0L));
    ASSERT_CURL_OK(curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L));
    ASSERT_CURL_OK(curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L));

    if (options.cancelled)
    {
        ASSERT_CURL_OK(curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, xferinfo));
        ASSERT_CURL_OK(curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &options));
        ASSERT_CURL_OK(curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L));
    }

    if (options.stream && options.streamCallback)
    {
        ASSERT_CURL_OK(curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, StreamWriteCallback));
        ASSERT_CURL_OK(curl_easy_setopt(curl, CURLOPT_WRITEDATA, &options));
    }
    else
    {
        ASSERT_CURL_OK(curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, WriteCallback));
        ASSERT_CURL_OK(curl_easy_setopt(curl, CURLOPT_WRITEDATA, &responseBody));
    }

    // 请求体可能是二进制（同步协议里的 zstd 帧遍布 0x00）。
    // CURLOPT_POSTFIELDS 在未显式给长度时按 strlen 截断，
    // 二进制 body 会被砍成第一个 NUL 之前的几字节——服务端解压失败，
    // 表面现象是「HTTP 400 / Unknown frame descriptor」，很容易误判成协议不兼容。
    // 因此这里必须同时设置 CURLOPT_POSTFIELDSIZE_LARGE。
    const auto setBody = [&curl, &options]()
    {
        if (options.body.empty())
            return;
        ASSERT_CURL_OK(curl_easy_setopt(curl, CURLOPT_POSTFIELDS, options.body.data()));
        ASSERT_CURL_OK(curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE,
                                        static_cast<curl_off_t>(options.body.size())));
    };

    if (options.method == "GET")
        ASSERT_CURL_OK(curl_easy_setopt(curl, CURLOPT_HTTPGET, 1L));
    else if (options.method == "POST")
    {
        ASSERT_CURL_OK(curl_easy_setopt(curl, CURLOPT_POST, 1L));
        setBody();
    }
    else
    {
        ASSERT_CURL_OK(curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, options.method.c_str()));
        setBody();
    }

    struct curl_slist *headers = nullptr;
    for (const auto &header : options.headers)
        headers = curl_slist_append(headers, std::string(header.first + ": " + header.second).c_str());
    if (headers)
        ASSERT_CURL_OK(curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers));

    // 被取消时 curl 返回 CURLE_ABORTED_BY_CALLBACK，这里按正常结束处理，
    // 已接收的内容仍然算数；剩下的半行也冲刷出去。
    CURLcode performResult = curl_easy_perform(curl);
    bool aborted = performResult == CURLE_ABORTED_BY_CALLBACK;
    if (options.stream && options.streamCallback)
    {
        // 连接结束时残留的半行必须冲刷，否则最后一个事件（通常就是
        // content_block_stop / message_delta）会丢，正文看似被截断。
        const size_t pendingSize = options.lineBuffer.pending.size();
        if (pendingSize > 0)
            DebugLog::raw("flush", options.lineBuffer.pending);
        options.lineBuffer.flush(options.streamCallback);
    }
    DebugLog::kv("http: perform", std::string(curl_easy_strerror(performResult)));
    DebugLog::kvi("http: aborted", aborted ? 1 : 0);

    long responseCodeLong = 0;
    ASSERT_CURL_OK(curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &responseCodeLong));
    responseCode = responseCodeLong;

    if (headers)
        curl_slist_free_all(headers);
    curl_easy_cleanup(curl);

    DebugLog::kvi("http: status", static_cast<long long>(responseCode));
    if (!aborted)
        ASSERT_CURL_OK(performResult);

    Response response(responseCode, responseBody);
    response.headers = responseHeaders;
    return response;
}
