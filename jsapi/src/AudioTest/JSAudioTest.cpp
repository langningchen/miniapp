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

#include "JSAudioTest.hpp"

#include <cerrno>
#include <csignal>
#include <cstdint>
#include <cstring>
#include <curl/curl.h>
#include <fcntl.h>
#include <fstream>
#include <nlohmann/json.hpp>
#include <string>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

namespace
{
// 固定录到同一个文件，松手后上传最近一次录音。
const char *const AUDIO_PATH = "/tmp/audio_test.wav";
const char *const CHILD_LOG_PATH = "/tmp/audio_test_child.log";
const char *const ARECORD_PATH = "/usr/bin/arecord";
// WebHook 地址（含 key）放在设备本地配置里，避免密钥进入源码和安装包。
const char *const WEBHOOK_CONFIG_PATH = "/userdisk/audio_webhook.conf";
const char *const CA_BUNDLE_PATH = "/etc/ssl/certs/ca-certificates.crt";
const long long MAX_VOICE_BYTES = 2 * 1024 * 1024;
// 16kHz、单声道、S16_LE：32000 字节/秒。
const int BYTES_PER_SECOND = 16000 * 2;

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

// 读取 /userdisk/audio_webhook.conf 里的 url=...（值为完整 WebHook 地址，可含 key）。
bool loadWebhookUrl(std::string &url, std::string &error)
{
    std::ifstream in(WEBHOOK_CONFIG_PATH);
    if (!in.is_open())
    {
        error = std::string("未配置 WebHook 地址（缺少 ") + WEBHOOK_CONFIG_PATH + "）";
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
        std::string key = trimText(text.substr(0, eq));
        std::string value = trimText(text.substr(eq + 1));
        if (key == "url" && !value.empty())
        {
            url = value;
            break;
        }
    }
    if (url.empty())
    {
        error = "WebHook 配置缺少 url=";
        return false;
    }
    if (url.compare(0, 7, "http://") != 0 && url.compare(0, 8, "https://") != 0)
    {
        error = "WebHook 地址必须以 http:// 或 https:// 开头";
        return false;
    }
    // 只允许发给 langningchen 这一个用户：路径必须是 /webhook/langningchen，
    // 避免配置成 /webhook 时按服务器默认收件人（可能是 @all）群发。
    size_t queryPos = url.find('?');
    std::string basePath = queryPos == std::string::npos ? url : url.substr(0, queryPos);
    size_t schemeEnd = basePath.find("://");
    size_t pathStart = schemeEnd == std::string::npos ? std::string::npos : basePath.find('/', schemeEnd + 3);
    std::string path = pathStart == std::string::npos ? "" : basePath.substr(pathStart);
    if (path != "/webhook/langningchen")
    {
        error = "WebHook 地址必须指向 /webhook/langningchen（只发给 langningchen）";
        return false;
    }
    return true;
}

size_t uploadWriteCallback(char *ptr, size_t size, size_t nmemb, void *userdata)
{
    size_t total = size * nmemb;
    auto *out = static_cast<std::string *>(userdata);
    if (out->size() < 4096)
    {
        size_t room = 4096 - out->size();
        out->append(ptr, total < room ? total : room);
    }
    return total;
}

int uploadProgressCallback(void *clientp, curl_off_t, curl_off_t, curl_off_t, curl_off_t)
{
    auto *cancelling = static_cast<std::atomic<bool> *>(clientp);
    return (cancelling && cancelling->load()) ? 1 : 0;
}

long long fileSize(const char *path)
{
    struct stat st;
    if (::stat(path, &st) != 0 || st.st_size < 0)
        return 0;
    return static_cast<long long>(st.st_size);
}

// 读取子进程 stderr 尾部作为错误提示（去掉换行、压缩重复空白）。
std::string readLogTail(const char *path)
{
    int fd = ::open(path, O_RDONLY);
    if (fd < 0)
        return "";
    char buffer[256];
    off_t end = ::lseek(fd, 0, SEEK_END);
    std::string raw;
    if (end > 0)
    {
        off_t start = end > static_cast<off_t>(sizeof(buffer) - 1) ? end - static_cast<off_t>(sizeof(buffer) - 1) : 0;
        ssize_t n = ::pread(fd, buffer, sizeof(buffer) - 1, start);
        if (n > 0)
            raw.assign(buffer, static_cast<size_t>(n));
    }
    ::close(fd);
    std::string clean;
    bool lastSpace = true;
    for (size_t i = 0; i < raw.size(); ++i)
    {
        char c = raw[i];
        if (c == '\r' || c == '\n' || c == '\t')
            c = ' ';
        if (c == ' ')
        {
            if (lastSpace)
                continue;
            lastSpace = true;
        }
        else
        {
            lastSpace = false;
        }
        clean.push_back(c);
    }
    while (!clean.empty() && clean.back() == ' ')
        clean.pop_back();
    while (!clean.empty() && clean.front() == ' ')
        clean.erase(clean.begin());
    if (clean.size() > 120)
        clean = clean.substr(0, 120) + "...";
    return clean;
}

// arecord 不加 -d 时 WAV 头里的长度是流式占位值（0x80000000），
// 停止后按实际文件大小回填 RIFF/data 块长度。
void patchWavHeader(const char *path)
{
    int fd = ::open(path, O_RDWR | O_CLOEXEC);
    if (fd < 0)
        return;
    unsigned char head[44];
    if (::pread(fd, head, sizeof(head), 0) == static_cast<ssize_t>(sizeof(head)) &&
        std::memcmp(head, "RIFF", 4) == 0 &&
        std::memcmp(head + 8, "WAVE", 4) == 0 &&
        std::memcmp(head + 36, "data", 4) == 0)
    {
        struct stat st;
        if (::fstat(fd, &st) == 0 && st.st_size >= 44)
        {
            uint32_t riffSize = static_cast<uint32_t>(st.st_size - 8);
            uint32_t dataSize = static_cast<uint32_t>(st.st_size - 44);
            unsigned char buf[4];
            buf[0] = static_cast<unsigned char>(riffSize & 0xff);
            buf[1] = static_cast<unsigned char>((riffSize >> 8) & 0xff);
            buf[2] = static_cast<unsigned char>((riffSize >> 16) & 0xff);
            buf[3] = static_cast<unsigned char>((riffSize >> 24) & 0xff);
            (void)::pwrite(fd, buf, 4, 4);
            buf[0] = static_cast<unsigned char>(dataSize & 0xff);
            buf[1] = static_cast<unsigned char>((dataSize >> 8) & 0xff);
            buf[2] = static_cast<unsigned char>((dataSize >> 16) & 0xff);
            buf[3] = static_cast<unsigned char>((dataSize >> 24) & 0xff);
            (void)::pwrite(fd, buf, 4, 40);
        }
    }
    ::close(fd);
}

// fork/exec 子进程；子进程里只调用 async-signal-safe 接口。
pid_t spawnChild(const char *tool, char *const argv[], const char *fallbackName, std::string &error)
{
    pid_t pid = ::fork();
    if (pid < 0)
    {
        error = std::string("创建子进程失败：") + std::strerror(errno);
        return -1;
    }
    if (pid == 0)
    {
        // 宿主进程忽略了 SIGINT/SIGQUIT，子进程恢复默认处置，
        // 否则 kill(SIGINT) 无法让 arecord 退出并写完 WAV。
        struct sigaction sa;
        std::memset(&sa, 0, sizeof(sa));
        sa.sa_handler = SIG_DFL;
        ::sigemptyset(&sa.sa_mask);
        ::sigaction(SIGINT, &sa, nullptr);
        ::sigaction(SIGTERM, &sa, nullptr);
        ::sigaction(SIGQUIT, &sa, nullptr);
        int devnull = ::open("/dev/null", O_RDWR);
        if (devnull >= 0)
        {
            ::dup2(devnull, STDIN_FILENO);
            ::dup2(devnull, STDOUT_FILENO);
            if (devnull > STDERR_FILENO)
                ::close(devnull);
        }
        int logfd = ::open(CHILD_LOG_PATH, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (logfd >= 0)
        {
            ::dup2(logfd, STDERR_FILENO);
            if (logfd > STDERR_FILENO)
                ::close(logfd);
        }
        ::execv(tool, argv);
        if (fallbackName)
            ::execvp(fallbackName, argv);
        ::_exit(127);
    }
    // 短暂观察是否立即失败（程序缺失/设备打开失败），给出明确错误。
    int status = 0;
    for (int i = 0; i < 3; ++i)
    {
        ::usleep(10000);
        pid_t r = ::waitpid(pid, &status, WNOHANG);
        if (r == pid)
        {
            if (WIFEXITED(status) && WEXITSTATUS(status) == 127)
            {
                error = std::string("找不到程序 ") + tool;
            }
            else
            {
                std::string tail = readLogTail(CHILD_LOG_PATH);
                error = "启动失败";
                if (!tail.empty())
                    error += "：" + tail;
            }
            return -1;
        }
        if (r < 0 && errno != EINTR)
        {
            // 宿主忽略 SIGCHLD 时子进程会被自动回收，这里只会拿到 ECHILD；
            // 启动阶段就查不到子进程说明它已经提前退出。
            std::string tail = readLogTail(CHILD_LOG_PATH);
            error = "启动失败";
            if (!tail.empty())
                error += "：" + tail;
            else
                error += "（进程提前退出）";
            return -1;
        }
        if (r < 0 && errno == EINTR)
            continue;
    }
    return pid;
}

pid_t spawnArecord(std::string &error)
{
    if (::access(ARECORD_PATH, X_OK) != 0)
    {
        error = std::string("找不到录音程序 ") + ARECORD_PATH;
        return -1;
    }
    // 新录音覆盖旧文件，避免失败时误把旧文件当成本次结果。
    ::unlink(AUDIO_PATH);
    char pathArg[] = "/tmp/audio_test.wav";
    char *argv[] = {
        const_cast<char *>("arecord"),
        const_cast<char *>("-q"),
        const_cast<char *>("-f"),
        const_cast<char *>("S16_LE"),
        const_cast<char *>("-r"),
        const_cast<char *>("16000"),
        const_cast<char *>("-c"),
        const_cast<char *>("1"),
        const_cast<char *>("-t"),
        const_cast<char *>("wav"),
        pathArg,
        nullptr,
    };
    return spawnChild(ARECORD_PATH, argv, "arecord", error);
}

bool waitReap(pid_t pid, int &status, int timeoutMs)
{
    int loops = timeoutMs / 10;
    for (int i = 0; i < loops; ++i)
    {
        pid_t r = ::waitpid(pid, &status, WNOHANG);
        if (r == pid)
            return true;
        if (r < 0 && errno != EINTR)
            return true;
        ::usleep(10000);
    }
    return false;
}

// 先 SIGINT 让 arecord 正常收尾，再逐步升级；最终一定 waitpid 回收，避免僵尸进程。
void stopRecordProcess(pid_t pid, int &status, bool &forced)
{
    forced = false;
    ::kill(pid, SIGINT);
    if (waitReap(pid, status, 1000))
        return;
    ::kill(pid, SIGTERM);
    if (waitReap(pid, status, 300))
        return;
    forced = true;
    ::kill(pid, SIGKILL);
    while (::waitpid(pid, &status, 0) < 0 && errno == EINTR)
    {
    }
}

bool uploadOnce(const std::string &url, std::atomic<bool> &cancelling, Bson &result, std::string &error)
{
    long long size = fileSize(AUDIO_PATH);
    if (size <= 44)
    {
        error = "还没有可上传的录音";
        return false;
    }
    if (size > MAX_VOICE_BYTES)
    {
        error = "录音过长（超过 2MB），请缩短录音时间";
        return false;
    }

    static std::once_flag curlInitFlag;
    std::call_once(curlInitFlag, []()
                   { curl_global_init(CURL_GLOBAL_DEFAULT); });

    CURL *curl = curl_easy_init();
    if (!curl)
    {
        error = "初始化上传失败";
        return false;
    }
    curl_mime *mime = nullptr;
    bool ok = false;
    bool cancelled = false;
    long httpStatus = 0;
    std::string responseBody;
    std::string failure;
    do
    {
        mime = curl_mime_init(curl);
        if (!mime)
        {
            failure = "初始化上传失败";
            break;
        }
        curl_mimepart *part = curl_mime_addpart(mime);
        if (!part)
        {
            failure = "初始化上传失败";
            break;
        }
        curl_mime_name(part, "msgtype");
        curl_mime_data(part, "voice", CURL_ZERO_TERMINATED);
        part = curl_mime_addpart(mime);
        if (!part)
        {
            failure = "初始化上传失败";
            break;
        }
        curl_mime_name(part, "voice");
        curl_mime_filedata(part, AUDIO_PATH);
        curl_mime_filename(part, "audio.wav");
        curl_mime_type(part, "audio/wav");

        curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl, CURLOPT_MIMEPOST, mime);
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, uploadWriteCallback);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &responseBody);
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 8L);
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, 45L);
        curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 3L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
        if (::access(CA_BUNDLE_PATH, R_OK) == 0)
            curl_easy_setopt(curl, CURLOPT_CAINFO, CA_BUNDLE_PATH);
        curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, uploadProgressCallback);
        curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &cancelling);

        CURLcode code = curl_easy_perform(curl);
        if (code == CURLE_ABORTED_BY_CALLBACK && cancelling.load())
        {
            cancelled = true;
            failure = "上传已取消";
            break;
        }
        if (code != CURLE_OK)
        {
            failure = std::string("上传失败：") + curl_easy_strerror(code);
            break;
        }
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpStatus);

        auto parsed = nlohmann::json::parse(responseBody, nullptr, false);
        int errcode = -1;
        std::string errmsg;
        if (!parsed.is_discarded() && parsed.is_object())
        {
            if (parsed.contains("errcode") && parsed["errcode"].is_number_integer())
                errcode = parsed["errcode"].get<int>();
            if (parsed.contains("errmsg") && parsed["errmsg"].is_string())
                errmsg = parsed["errmsg"].get<std::string>();
        }
        if (httpStatus >= 200 && httpStatus < 300 && errcode == 0)
        {
            Bson::object success = {
                {"ok", true},
                {"status", static_cast<int>(httpStatus)},
                {"response", responseBody.substr(0, 500)},
            };
            result = success;
            ok = true;
            break;
        }
        failure = "上传失败（HTTP " + std::to_string(httpStatus) + "）";
        if (!errmsg.empty())
            failure += "：" + errmsg;
        else if (!responseBody.empty())
            failure += "：" + responseBody.substr(0, 160);
        break;
    } while (false);
    if (mime)
        curl_mime_free(mime);
    curl_easy_cleanup(curl);
    if (!ok && !cancelled)
        error = failure.empty() ? "上传失败" : failure;
    return ok;
}
} // namespace

JSAudioTest::JSAudioTest() {}

JSAudioTest::~JSAudioTest()
{
    uploadCancelling.store(true);
    pid_t rp = -1;
    {
        std::lock_guard<std::mutex> lock(mutex);
        rp = recordPid;
        recordPid = -1;
    }
    if (rp > 0)
    {
        int status = 0;
        bool forced = false;
        stopRecordProcess(rp, status, forced);
        patchWavHeader(AUDIO_PATH);
    }
    // 上传线程取消后可能还在等 curl 返回；必须 join 完再析构对象。
    if (uploadThread.joinable())
        uploadThread.join();
}

Bson JSAudioTest::makeState(bool ok, const std::string &error)
{
    bool recording = false;
    std::string effectiveError = error;
    {
        std::lock_guard<std::mutex> lock(mutex);
        recording = recordPid > 0;
        if (effectiveError.empty() && !recordError.empty())
            effectiveError = recordError;
    }
    bool uploading = uploadRunning.load();
    long long size = fileSize(AUDIO_PATH);
    long long dataBytes = size > 44 ? size - 44 : 0;
    int clampedSize = static_cast<int>(size > 0x7fffffffLL ? 0x7fffffffLL : size);
    Bson::object result = {
        {"ok", ok},
        {"recording", recording},
        {"uploading", uploading},
        {"path", std::string(AUDIO_PATH)},
        {"hasFile", dataBytes > 0},
        {"fileSize", clampedSize},
        {"durationMs", static_cast<int>(dataBytes * 1000 / BYTES_PER_SECOND)},
        {"error", effectiveError},
    };
    return result;
}

void JSAudioTest::startRecord(JQFunctionInfo &info)
{
    bool recording = false;
    {
        std::lock_guard<std::mutex> lock(mutex);
        recording = recordPid > 0;
    }
    if (recording)
    {
        info.GetReturnValue().Set(makeState(false, "已经在录音"));
        return;
    }
    if (uploadRunning.load())
    {
        info.GetReturnValue().Set(makeState(false, "正在上传，请稍候"));
        return;
    }
    std::string error;
    pid_t pid = spawnArecord(error);
    if (pid <= 0)
    {
        info.GetReturnValue().Set(makeState(false, error.empty() ? std::string("启动录音失败") : error));
        return;
    }
    {
        std::lock_guard<std::mutex> lock(mutex);
        recordPid = pid;
        recordError.clear();
    }
    info.GetReturnValue().Set(makeState(true, ""));
}

void JSAudioTest::stopRecord(JQFunctionInfo &info)
{
    pid_t pid = -1;
    {
        std::lock_guard<std::mutex> lock(mutex);
        pid = recordPid;
    }
    if (pid <= 0)
    {
        info.GetReturnValue().Set(makeState(false, "当前未在录音"));
        return;
    }
    int status = 0;
    bool forced = false;
    stopRecordProcess(pid, status, forced);
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (recordPid == pid)
            recordPid = -1;
        recordError.clear();
    }
    patchWavHeader(AUDIO_PATH);
    long long size = fileSize(AUDIO_PATH);
    bool ok = size > 44;
    std::string error;
    if (!ok)
    {
        error = "录音太短或未录到声音";
        std::string tail = readLogTail(CHILD_LOG_PATH);
        if (!tail.empty())
            error += "：" + tail;
        std::lock_guard<std::mutex> lock(mutex);
        recordError = error;
    }
    info.GetReturnValue().Set(makeState(ok, error));
}

void JSAudioTest::getState(JQFunctionInfo &info)
{
    bool finished = false;
    bool failed = false;
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (recordPid > 0)
        {
            int status = 0;
            pid_t r = ::waitpid(recordPid, &status, WNOHANG);
            if (r == recordPid || (r < 0 && errno == ECHILD))
            {
                recordPid = -1;
                finished = true;
                failed = !(r == recordPid && WIFEXITED(status) && WEXITSTATUS(status) == 0);
            }
        }
    }
    if (finished)
    {
        patchWavHeader(AUDIO_PATH);
        std::string error;
        if (failed)
        {
            error = "录音意外结束";
            std::string tail = readLogTail(CHILD_LOG_PATH);
            if (!tail.empty())
                error += "：" + tail;
        }
        {
            std::lock_guard<std::mutex> lock(mutex);
            recordError = error;
        }
    }
    info.GetReturnValue().Set(makeState(!failed, ""));
}

void JSAudioTest::uploadRecording(JQAsyncInfo &info)
{
    if (uploadRunning.load())
    {
        info.postError(std::string("正在上传，请稍候"));
        return;
    }
    // 上一次上传线程可能刚结束但还没回收；先 join 再复用成员。
    if (uploadThread.joinable())
        uploadThread.join();

    std::string url;
    std::string error;
    if (!loadWebhookUrl(url, error))
    {
        info.postError(error);
        return;
    }
    long long size = fileSize(AUDIO_PATH);
    if (size <= 44)
    {
        info.postError(std::string("还没有可上传的录音"));
        return;
    }
    if (size > MAX_VOICE_BYTES)
    {
        info.postError(std::string("录音过长（超过 2MB），请缩短录音时间"));
        return;
    }

    uploadCancelling.store(false);
    uploadRunning.store(true);
    try
    {
        uploadThread = std::thread([this, infoCopy = info, url]() mutable
        {
            Bson result;
            std::string uploadError;
            bool ok = false;
            try
            {
                ok = uploadOnce(url, uploadCancelling, result, uploadError);
            }
            catch (const std::exception &e)
            {
                uploadError = std::string("上传失败：") + e.what();
            }
            catch (...)
            {
                uploadError = "上传失败";
            }
            uploadRunning.store(false);
            // 析构取消时不再回调 JS，避免模块卸载期间访问已销毁对象。
            if (uploadCancelling.load())
                return;
            if (ok)
                infoCopy.post(result);
            else
                infoCopy.postError(uploadError.empty() ? std::string("上传失败") : uploadError);
        });
    }
    catch (...)
    {
        uploadRunning.store(false);
        info.postError(std::string("启动上传线程失败"));
    }
}

JSValue createAudioTest(JQModuleEnv *env)
{
    JQFunctionTemplateRef tpl = JQFunctionTemplate::New(env, "AudioTest");
    tpl->InstanceTemplate()->setObjectCreator([]()
                                              { return new JSAudioTest(); });
    tpl->SetProtoMethod("startRecord", &JSAudioTest::startRecord);
    tpl->SetProtoMethod("stopRecord", &JSAudioTest::stopRecord);
    tpl->SetProtoMethod("getState", &JSAudioTest::getState);
    tpl->SetProtoMethodPromise("uploadRecording", &JSAudioTest::uploadRecording);
    JSAudioTest::InitTpl(tpl);
    return tpl->CallConstructor();
}
