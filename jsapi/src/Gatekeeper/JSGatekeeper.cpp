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

#include "JSGatekeeper.hpp"

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <curl/curl.h>
#include <fstream>
#include <nlohmann/json.hpp>
#include <string>
#include <thread>
#include <unistd.h>

namespace
{
const char *const GATEKEEPER_CONFIG_PATH = "/userdisk/gatekeeper_key.conf";
const char *const CA_BUNDLE_PATH = "/etc/ssl/certs/ca-certificates.crt";
const char *const BASE_URL = "https://home.langningchen.com:8888";
const char *const ORIGIN_HEADER = "Origin: https://home.langningchen.com:8888";
const char *const RESOLVE_ENTRY = "home.langningchen.com:8888:192.168.1.1";
const long REQUEST_TIMEOUT_SECONDS = 30L;
const int DESTRUCTOR_WAIT_SECONDS = 8;

std::string trimText(const std::string &text)
{
    size_t begin = 0;
    size_t end = text.size();
    while (begin < end && (text[begin] == ' ' || text[begin] == '\t' || text[begin] == '\r' || text[begin] == '\n'))
        ++begin;
    while (end > begin && (text[end - 1] == ' ' || text[end - 1] == '\t' || text[end - 1] == '\r' || text[end - 1] == '\n'))
        --end;
    std::string out = text.substr(begin, end - begin);
    if (out.size() >= 2 && ((out.front() == '"' && out.back() == '"') || (out.front() == '\'' && out.back() == '\'')))
        out = out.substr(1, out.size() - 2);
    return out;
}

std::string urlEncode(const std::string &value)
{
    static const char *hex = "0123456789ABCDEF";
    std::string out;
    for (size_t i = 0; i < value.size(); ++i)
    {
        unsigned char c = static_cast<unsigned char>(value[i]);
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~')
        {
            out.push_back(static_cast<char>(c));
        }
        else
        {
            out.push_back('%');
            out.push_back(hex[(c >> 4) & 0x0f]);
            out.push_back(hex[c & 0x0f]);
        }
    }
    return out;
}

bool loadGatekeeperKey(std::string &key, std::string &error)
{
    std::ifstream in(GATEKEEPER_CONFIG_PATH);
    if (!in.is_open())
    {
        error = std::string("未配置 GateKeeper 密钥（缺少 ") + GATEKEEPER_CONFIG_PATH + "）";
        return false;
    }
    std::string line;
    while (std::getline(in, line))
    {
        std::string text = trimText(line);
        if (text.empty() || text[0] == '#')
            continue;
        size_t eq = text.find('=');
        if (eq == std::string::npos)
            continue;
        std::string name = trimText(text.substr(0, eq));
        std::string value = trimText(text.substr(eq + 1));
        if (name == "key" && !value.empty())
        {
            key = value;
            break;
        }
    }
    if (key.empty())
    {
        error = "未配置 GateKeeper 密钥（配置缺少 key=）";
        return false;
    }
    return true;
}

bool isValidSlug(const std::string &slug)
{
    if (slug.empty() || slug.size() > 32)
        return false;
    for (size_t i = 0; i < slug.size(); ++i)
    {
        char c = slug[i];
        bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok)
            return false;
    }
    return true;
}

size_t writeCallback(char *ptr, size_t size, size_t nmemb, void *userdata)
{
    size_t total = size * nmemb;
    auto *out = static_cast<std::string *>(userdata);
    if (out->size() < 8192)
    {
        size_t room = 8192 - out->size();
        out->append(ptr, total < room ? total : room);
    }
    return total;
}

int progressCallback(void *clientp, curl_off_t, curl_off_t, curl_off_t, curl_off_t)
{
    auto *state = static_cast<GatekeeperRequestState *>(clientp);
    return (state && state->stopping.load()) ? 1 : 0;
}

struct HttpResult
{
    long status = 0;
    std::string body;
    std::string error;
};

bool postRequest(const std::string &path, const std::string &body, const std::shared_ptr<GatekeeperRequestState> &state, HttpResult &result)
{
    static std::once_flag curlInitFlag;
    std::call_once(curlInitFlag, []()
                   { curl_global_init(CURL_GLOBAL_DEFAULT); });
    CURL *curl = curl_easy_init();
    if (!curl)
    {
        result.error = "初始化请求失败";
        return false;
    }
    struct curl_slist *headers = nullptr;
    headers = curl_slist_append(headers, ORIGIN_HEADER);
    headers = curl_slist_append(headers, "Content-Type: application/x-www-form-urlencoded");
    struct curl_slist *resolveList = curl_slist_append(nullptr, RESOLVE_ENTRY);
    std::string url = std::string(BASE_URL) + path;
    std::string responseBody;
    bool ok = false;
    std::string failure;
    bool cancelled = false;
    do
    {
        if (!headers || !resolveList)
        {
            failure = "初始化请求失败";
            break;
        }
        curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
        curl_easy_setopt(curl, CURLOPT_RESOLVE, resolveList);
        curl_easy_setopt(curl, CURLOPT_POST, 1L);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.c_str());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(body.size()));
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeCallback);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &responseBody);
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 8L);
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, REQUEST_TIMEOUT_SECONDS);
        curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
        if (::access(CA_BUNDLE_PATH, R_OK) == 0)
            curl_easy_setopt(curl, CURLOPT_CAINFO, CA_BUNDLE_PATH);
        curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, progressCallback);
        curl_easy_setopt(curl, CURLOPT_XFERINFODATA, state.get());

        CURLcode code = curl_easy_perform(curl);
        if (code == CURLE_ABORTED_BY_CALLBACK && state->stopping.load())
        {
            cancelled = true;
            failure = "请求已取消";
            break;
        }
        if (code != CURLE_OK)
        {
            failure = std::string("网络请求失败：") + curl_easy_strerror(code);
            break;
        }
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &result.status);
        result.body = responseBody;
        ok = true;
    } while (false);
    if (resolveList)
        curl_slist_free_all(resolveList);
    if (headers)
        curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    if (!ok)
        result.error = cancelled ? "请求已取消" : (failure.empty() ? "请求失败" : failure);
    return ok;
}

Bson makeOkResult(bool hasOnline, bool online)
{
    Bson::object obj = {
        {"ok", true},
    };
    if (hasOnline)
        obj["online"] = online;
    return obj;
}

void finishRequest(const std::shared_ptr<GatekeeperRequestState> &state, JQAsyncInfo &info, bool success, const Bson &result, const std::string &error)
{
    std::lock_guard<std::mutex> lock(state->mutex);
    if (!state->stopping.load())
    {
        if (success)
            info.post(result);
        else
            info.postError(error.empty() ? std::string("请求失败") : error);
    }
    int remaining = state->inflight.fetch_sub(1) - 1;
    if (remaining == 0)
        state->cv.notify_all();
}
} // namespace

JSGatekeeper::JSGatekeeper() : state(std::make_shared<GatekeeperRequestState>()) {}

JSGatekeeper::~JSGatekeeper()
{
    auto st = state;
    if (!st)
        return;
    {
        std::lock_guard<std::mutex> lock(st->mutex);
        st->stopping.store(true);
    }
    std::unique_lock<std::mutex> lock(st->mutex);
    st->cv.wait_for(lock, std::chrono::seconds(DESTRUCTOR_WAIT_SECONDS), [&st]()
                    { return st->inflight.load() == 0; });
}

void JSGatekeeper::login(JQAsyncInfo &info)
{
    auto st = state;
    if (!st || st->stopping.load())
    {
        info.postError(std::string("模块正在关闭"));
        return;
    }
    std::string key;
    std::string error;
    if (!loadGatekeeperKey(key, error))
    {
        info.postError(error);
        return;
    }
    st->inflight.fetch_add(1);
    try
    {
        std::thread([st, infoCopy = info, key]() mutable
        {
            HttpResult res;
            bool ok = postRequest("/login", "key=" + urlEncode(key), st, res);
            bool success = false;
            Bson result;
            std::string failure;
            if (!ok)
            {
                failure = res.error.empty() ? "登录失败" : res.error;
            }
            else if (res.status == 200)
            {
                auto parsed = nlohmann::json::parse(res.body, nullptr, false);
                if (!parsed.is_discarded() && parsed.is_object() &&
                    parsed.contains("ok") && parsed["ok"].is_boolean() && parsed["ok"].get<bool>())
                {
                    result = makeOkResult(false, false);
                    success = true;
                }
                else
                {
                    failure = "登录失败（HTTP 200）";
                }
            }
            else if (res.status == 401 || res.status == 403)
            {
                failure = "密钥无效（HTTP " + std::to_string(res.status) + "）";
            }
            else if (res.status == 302 || res.status == 303)
            {
                failure = "密钥无效或未授权（HTTP " + std::to_string(res.status) + "）";
            }
            else
            {
                failure = "登录失败（HTTP " + std::to_string(res.status) + "）";
            }
            finishRequest(st, infoCopy, success, result, failure);
        }).detach();
    }
    catch (...)
    {
        {
            std::lock_guard<std::mutex> lock(st->mutex);
            int remaining = st->inflight.fetch_sub(1) - 1;
            if (remaining == 0)
                st->cv.notify_all();
            if (!st->stopping.load())
                info.postError(std::string("启动登录线程失败"));
        }
    }
}

void JSGatekeeper::action(JQAsyncInfo &info)
{
    auto st = state;
    if (!st || st->stopping.load())
    {
        info.postError(std::string("模块正在关闭"));
        return;
    }
    std::string slug = info.Length() >= 1 ? info[0].string_value() : "";
    std::string action = info.Length() >= 2 ? info[1].string_value() : "";
    if (!isValidSlug(slug))
    {
        info.postError(std::string("设备标识无效"));
        return;
    }
    if (action != "status" && action != "wake_once" && action != "shutdown")
    {
        info.postError(std::string("操作类型无效"));
        return;
    }
    std::string path = "/devices/" + slug;
    std::string body = "action=" + urlEncode(action);
    st->inflight.fetch_add(1);
    try
    {
        std::thread([st, infoCopy = info, path, body]() mutable
        {
            HttpResult res;
            bool ok = postRequest(path, body, st, res);
            bool success = false;
            Bson result;
            std::string failure;
            if (!ok)
            {
                failure = res.error.empty() ? "请求失败" : res.error;
            }
            else if (res.status >= 200 && res.status < 300)
            {
                bool hasOnline = false;
                bool online = false;
                auto parsed = nlohmann::json::parse(res.body, nullptr, false);
                if (!parsed.is_discarded() && parsed.is_object() &&
                    parsed.contains("online") && parsed["online"].is_boolean())
                {
                    hasOnline = true;
                    online = parsed["online"].get<bool>();
                }
                result = makeOkResult(hasOnline, online);
                success = true;
            }
            else if (res.status == 302 || res.status == 303)
            {
                failure = "未授权（HTTP " + std::to_string(res.status) + "）";
            }
            else if (res.status == 401 || res.status == 403)
            {
                failure = "未授权（HTTP " + std::to_string(res.status) + "）";
            }
            else
            {
                failure = "请求失败（HTTP " + std::to_string(res.status) + "）";
            }
            finishRequest(st, infoCopy, success, result, failure);
        }).detach();
    }
    catch (...)
    {
        {
            std::lock_guard<std::mutex> lock(st->mutex);
            int remaining = st->inflight.fetch_sub(1) - 1;
            if (remaining == 0)
                st->cv.notify_all();
            if (!st->stopping.load())
                info.postError(std::string("启动请求线程失败"));
        }
    }
}

JSValue createGatekeeper(JQModuleEnv *env)
{
    JQFunctionTemplateRef tpl = JQFunctionTemplate::New(env, "Gatekeeper");
    tpl->InstanceTemplate()->setObjectCreator([]()
                                              { return new JSGatekeeper(); });
    tpl->SetProtoMethodPromise("login", &JSGatekeeper::login);
    tpl->SetProtoMethodPromise("action", &JSGatekeeper::action);
    JSGatekeeper::InitTpl(tpl);
    return tpl->CallConstructor();
}
