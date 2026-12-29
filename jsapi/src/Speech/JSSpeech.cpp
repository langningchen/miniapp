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

#include "JSSpeech.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <curl/curl.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <fstream>
#include <iterator>
#include <memory>
#include <mutex>
#include <nlohmann/json.hpp>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace
{
const char *const ASR_CONFIG_PATH = "/oem/YoudaoDictPen/output/configs/speechasr/speechasr.json";
const char *const ASR_INPUT_PATH = "/tmp/audio_test.wav";
const char *const ASR_SPEEX_PATH = "/tmp/asr_input.spx";
const char *const ASR_SPEEX_LOG_PATH = "/tmp/asr_speex.log";
const char *const ASR_STREAM_LOG_PATH = "/tmp/asr_stream.log";
const char *const SPEEXENC_PATH = "/usr/bin/speexenc";
const char *const CA_BUNDLE_PATH = "/etc/ssl/certs/ca-certificates.crt";
const char *const DEVICE_IMEI = "7E82400008708261";
const char *const DEVICE_SKU = "OVERHEAD_S62_SKU_CHN_PRO";
const char *const ASR_HOST = "chat.youdao.com";
const char *const ASR_PATH = "/ws/asr";
const char *const WS_GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
const size_t MAX_WS_PAYLOAD = 2 * 1024 * 1024;

long long nowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

long long fileSize(const char *path)
{
    struct stat st;
    if (::stat(path, &st) != 0 || st.st_size < 0)
        return 0;
    return static_cast<long long>(st.st_size);
}

std::string trimText(const std::string &text)
{
    size_t begin = 0;
    size_t end = text.size();
    while (begin < end && (text[begin] == ' ' || text[begin] == '\t' || text[begin] == '\r' || text[begin] == '\n'))
        ++begin;
    while (end > begin && (text[end - 1] == ' ' || text[end - 1] == '\t' || text[end - 1] == '\r' || text[end - 1] == '\n'))
        --end;
    return text.substr(begin, end - begin);
}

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

std::string hexEncode(const unsigned char *data, size_t len)
{
    static const char *digits = "0123456789abcdef";
    std::string out;
    out.reserve(len * 2);
    for (size_t i = 0; i < len; ++i)
    {
        out.push_back(digits[(data[i] >> 4) & 0x0f]);
        out.push_back(digits[data[i] & 0x0f]);
    }
    return out;
}

std::string base64Encode(const unsigned char *data, size_t len)
{
    static const char *table = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    size_t i = 0;
    while (i + 2 < len)
    {
        uint32_t value = (static_cast<uint32_t>(data[i]) << 16) | (static_cast<uint32_t>(data[i + 1]) << 8) | data[i + 2];
        out.push_back(table[(value >> 18) & 0x3f]);
        out.push_back(table[(value >> 12) & 0x3f]);
        out.push_back(table[(value >> 6) & 0x3f]);
        out.push_back(table[value & 0x3f]);
        i += 3;
    }
    if (i < len)
    {
        uint32_t value = static_cast<uint32_t>(data[i]) << 16;
        if (i + 1 < len)
            value |= static_cast<uint32_t>(data[i + 1]) << 8;
        out.push_back(table[(value >> 18) & 0x3f]);
        out.push_back(table[(value >> 12) & 0x3f]);
        out.push_back(i + 1 < len ? table[(value >> 6) & 0x3f] : '=');
        out.push_back('=');
    }
    return out;
}

bool randomBytes(unsigned char *out, size_t len)
{
    int fd = ::open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (fd >= 0)
    {
        size_t got = 0;
        while (got < len)
        {
            ssize_t n = ::read(fd, out + got, len - got);
            if (n <= 0)
            {
                if (n < 0 && errno == EINTR)
                    continue;
                break;
            }
            got += static_cast<size_t>(n);
        }
        ::close(fd);
        if (got == len)
            return true;
    }
    static std::atomic<uint64_t> counter{0};
    uint64_t seed = static_cast<uint64_t>(::getpid()) ^
                    static_cast<uint64_t>(nowMs()) ^
                    counter.fetch_add(0x9e3779b97f4a7c15ULL);
    for (size_t i = 0; i < len; ++i)
    {
        seed ^= seed << 13;
        seed ^= seed >> 7;
        seed ^= seed << 17;
        out[i] = static_cast<unsigned char>(seed & 0xff);
    }
    return true;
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

bool sleepInterruptible(int ms, std::atomic<bool> &cancelling)
{
    long long deadline = nowMs() + ms;
    while (nowMs() < deadline)
    {
        if (cancelling.load())
            return false;
        int remain = static_cast<int>(deadline - nowMs());
        if (remain <= 0)
            break;
        ::usleep(static_cast<useconds_t>(std::min(remain, 5) * 1000));
    }
    return !cancelling.load();
}

// 内嵌 SHA-256（签名为 sha256(appKey+salt+curTime+appSecret) 十六进制）。
class Sha256
{
public:
    Sha256()
    {
        state[0] = 0x6a09e667; state[1] = 0xbb67ae85; state[2] = 0x3c6ef372; state[3] = 0xa54ff53a;
        state[4] = 0x510e527f; state[5] = 0x9b05688c; state[6] = 0x1f83d9ab; state[7] = 0x5be0cd19;
        totalBytes = 0;
        dataLen = 0;
    }

    void update(const std::string &text)
    {
        update(reinterpret_cast<const unsigned char *>(text.data()), text.size());
    }

    void update(const unsigned char *input, size_t len)
    {
        totalBytes += len;
        for (size_t i = 0; i < len; ++i)
        {
            data[dataLen++] = input[i];
            if (dataLen == 64)
            {
                transform(data);
                dataLen = 0;
            }
        }
    }

    std::string hex()
    {
        uint64_t totalBits = totalBytes * 8;
        data[dataLen++] = 0x80;
        if (dataLen > 56)
        {
            while (dataLen < 64)
                data[dataLen++] = 0;
            transform(data);
            dataLen = 0;
        }
        while (dataLen < 56)
            data[dataLen++] = 0;
        for (int i = 0; i < 8; ++i)
            data[56 + i] = static_cast<unsigned char>((totalBits >> (56 - 8 * i)) & 0xff);
        transform(data);
        std::string out;
        out.reserve(64);
        static const char *digits = "0123456789abcdef";
        for (int i = 0; i < 8; ++i)
        {
            for (int shift = 28; shift >= 0; shift -= 4)
                out.push_back(digits[(state[i] >> shift) & 0x0f]);
        }
        return out;
    }

private:
    uint32_t state[8];
    unsigned char data[64];
    size_t dataLen;
    uint64_t totalBytes;

    static uint32_t rotr(uint32_t x, uint32_t n)
    {
        return (x >> n) | (x << (32 - n));
    }

    void transform(const unsigned char *chunk)
    {
        static const uint32_t k[64] = {
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
            0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
            0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
            0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
            0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
            0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
            0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
            0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
        };
        uint32_t m[64];
        for (int i = 0; i < 16; ++i)
        {
            m[i] = (static_cast<uint32_t>(chunk[i * 4]) << 24) | (static_cast<uint32_t>(chunk[i * 4 + 1]) << 16) |
                   (static_cast<uint32_t>(chunk[i * 4 + 2]) << 8) | static_cast<uint32_t>(chunk[i * 4 + 3]);
        }
        for (int i = 16; i < 64; ++i)
        {
            uint32_t s0 = rotr(m[i - 15], 7) ^ rotr(m[i - 15], 18) ^ (m[i - 15] >> 3);
            uint32_t s1 = rotr(m[i - 2], 17) ^ rotr(m[i - 2], 19) ^ (m[i - 2] >> 10);
            m[i] = m[i - 16] + s0 + m[i - 7] + s1;
        }
        uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
        uint32_t e = state[4], f = state[5], g = state[6], h = state[7];
        for (int i = 0; i < 64; ++i)
        {
            uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            uint32_t ch = (e & f) ^ ((~e) & g);
            uint32_t temp1 = h + S1 + ch + k[i] + m[i];
            uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            uint32_t temp2 = S0 + maj;
            h = g; g = f; f = e; e = d + temp1;
            d = c; c = b; b = a; a = temp1 + temp2;
        }
        state[0] += a; state[1] += b; state[2] += c; state[3] += d;
        state[4] += e; state[5] += f; state[6] += g; state[7] += h;
    }
};

bool loadAsrCredentials(std::string &appKey, std::string &appSecret, std::string &error)
{
    std::ifstream in(ASR_CONFIG_PATH);
    if (!in.is_open())
    {
        error = std::string("未配置语音识别凭据（缺少 ") + ASR_CONFIG_PATH + "）";
        return false;
    }
    std::string raw((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    auto parsed = nlohmann::json::parse(raw, nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object())
    {
        error = "语音识别配置无效";
        return false;
    }
    if (parsed.contains("appKey") && parsed["appKey"].is_string())
        appKey = trimText(parsed["appKey"].get<std::string>());
    if (parsed.contains("appSecret") && parsed["appSecret"].is_string())
        appSecret = trimText(parsed["appSecret"].get<std::string>());
    if (appKey.empty() || appSecret.empty())
    {
        error = "未配置语音识别凭据";
        return false;
    }
    return true;
}

bool runSpeexEnc(const std::string &inputPath, const std::string &outputPath, std::atomic<bool> &cancelling, std::string &error)
{
    if (::access(SPEEXENC_PATH, X_OK) != 0)
    {
        error = "找不到语音编码程序";
        return false;
    }
    if (fileSize(inputPath.c_str()) <= 44)
    {
        error = "还没有可识别的录音";
        return false;
    }
    ::unlink(outputPath.c_str());
    ::unlink(ASR_SPEEX_LOG_PATH);
    std::string inArg = inputPath;
    std::string outArg = outputPath;
    pid_t pid = ::fork();
    if (pid < 0)
    {
        error = std::string("启动语音编码失败：") + std::strerror(errno);
        return false;
    }
    if (pid == 0)
    {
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
            if (devnull > 2)
                ::close(devnull);
        }
        int logfd = ::open(ASR_SPEEX_LOG_PATH, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (logfd >= 0)
        {
            ::dup2(logfd, STDERR_FILENO);
            if (logfd > 2)
                ::close(logfd);
        }
        char *argv[] = {
            const_cast<char *>("speexenc"),
            const_cast<char *>("--wideband"),
            const_cast<char *>("--quality"),
            const_cast<char *>("8"),
            const_cast<char *>(inArg.c_str()),
            const_cast<char *>(outArg.c_str()),
            nullptr,
        };
        ::execv(SPEEXENC_PATH, argv);
        ::execvp("speexenc", argv);
        ::_exit(127);
    }
    long long deadline = nowMs() + 10000;
    while (true)
    {
        if (cancelling.load())
        {
            ::kill(pid, SIGKILL);
            while (::waitpid(pid, nullptr, 0) < 0 && errno == EINTR)
            {
            }
            error = "已取消";
            return false;
        }
        int status = 0;
        pid_t r = ::waitpid(pid, &status, WNOHANG);
        if (r == pid || (r < 0 && errno != EINTR))
            break;
        if (nowMs() >= deadline)
        {
            ::kill(pid, SIGKILL);
            while (::waitpid(pid, nullptr, 0) < 0 && errno == EINTR)
            {
            }
            error = "语音编码超时";
            return false;
        }
        ::usleep(10000);
    }
    bool valid = false;
    if (fileSize(outputPath.c_str()) > 27)
    {
        int fd = ::open(outputPath.c_str(), O_RDONLY);
        if (fd >= 0)
        {
            char magic[4];
            valid = ::read(fd, magic, 4) == 4 && std::memcmp(magic, "OggS", 4) == 0;
            ::close(fd);
        }
    }
    if (!valid)
    {
        std::string tail = readLogTail(ASR_SPEEX_LOG_PATH);
        error = "语音编码失败";
        if (!tail.empty())
            error += "：" + tail;
        return false;
    }
    return true;
}

bool parseOggPackets(const std::string &path, std::vector<std::vector<unsigned char>> &packets, std::string &error)
{
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open())
    {
        error = "读取编码结果失败";
        return false;
    }
    std::string data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    size_t pos = 0;
    std::vector<unsigned char> current;
    int totalPackets = 0;
    while (pos + 27 <= data.size())
    {
        if (std::memcmp(data.data() + pos, "OggS", 4) != 0)
        {
            error = "编码结果格式错误";
            return false;
        }
        int segments = static_cast<unsigned char>(data[pos + 26]);
        if (pos + 27 + static_cast<size_t>(segments) > data.size())
        {
            error = "编码结果格式错误";
            return false;
        }
        size_t body = pos + 27 + static_cast<size_t>(segments);
        for (int i = 0; i < segments; ++i)
        {
            size_t segLen = static_cast<unsigned char>(data[pos + 27 + i]);
            if (body + segLen > data.size())
            {
                error = "编码结果格式错误";
                return false;
            }
            current.insert(current.end(), data.begin() + static_cast<std::ptrdiff_t>(body), data.begin() + static_cast<std::ptrdiff_t>(body + segLen));
            body += segLen;
            if (segLen < 255)
            {
                if (totalPackets >= 2 && !current.empty())
                    packets.push_back(current);
                ++totalPackets;
                current.clear();
            }
        }
        pos = body;
    }
    if (packets.empty())
    {
        error = "语音编码结果为空";
        return false;
    }
    return true;
}
struct WsIo
{
    CURL *curl = nullptr;
    std::string rx;
    size_t rxOff = 0;
    std::atomic<bool> *cancelling = nullptr;
    long long deadline = 0;
    std::string error;
};

bool wsAppendSome(WsIo &io)
{
    if (io.cancelling && io.cancelling->load())
    {
        io.error = "已取消";
        return false;
    }
    if (nowMs() >= io.deadline)
    {
        io.error = "识别超时";
        return false;
    }
    char tmp[4096];
    size_t n = 0;
    CURLcode rc = curl_easy_recv(io.curl, tmp, sizeof(tmp), &n);
    if (rc == CURLE_OK)
    {
        if (n > 0)
            io.rx.append(tmp, n);
        else
            ::usleep(1000);
        return true;
    }
    if (rc == CURLE_AGAIN)
    {
        ::usleep(1000);
        return true;
    }
    if (io.cancelling && io.cancelling->load())
    {
        io.error = "已取消";
        return false;
    }
    io.error = std::string("网络接收失败：") + curl_easy_strerror(rc);
    return false;
}

bool wsReadExact(WsIo &io, void *out, size_t len)
{
    unsigned char *dst = static_cast<unsigned char *>(out);
    size_t got = 0;
    while (got < len)
    {
        if (io.rxOff < io.rx.size())
        {
            size_t available = io.rx.size() - io.rxOff;
            size_t take = std::min(available, len - got);
            std::memcpy(dst + got, io.rx.data() + io.rxOff, take);
            io.rxOff += take;
            got += take;
            if (io.rxOff == io.rx.size())
            {
                io.rx.clear();
                io.rxOff = 0;
            }
            continue;
        }
        if (!wsAppendSome(io))
            return false;
    }
    return true;
}

bool wsSendAll(CURL *curl, const unsigned char *data, size_t len, std::atomic<bool> &cancelling, long long deadline, std::string &error)
{
    size_t sent = 0;
    while (sent < len)
    {
        if (cancelling.load())
        {
            error = "已取消";
            return false;
        }
        if (nowMs() >= deadline)
        {
            error = "识别超时";
            return false;
        }
        size_t n = 0;
        CURLcode rc = curl_easy_send(curl, data + sent, len - sent, &n);
        if (rc == CURLE_OK)
        {
            if (n == 0)
            {
                ::usleep(1000);
                continue;
            }
            sent += n;
            continue;
        }
        if (rc == CURLE_AGAIN)
        {
            ::usleep(1000);
            continue;
        }
        if (cancelling.load())
        {
            error = "已取消";
            return false;
        }
        error = std::string("网络发送失败：") + curl_easy_strerror(rc);
        return false;
    }
    return true;
}

// 客户端帧必须 mask；支持 7bit/16bit/126/127 长度。
bool wsSendFrame(CURL *curl, unsigned char opcode, const unsigned char *payload, size_t len, std::atomic<bool> &cancelling, int timeoutMs, std::string &error)
{
    unsigned char mask[4] = {0, 0, 0, 0};
    randomBytes(mask, sizeof(mask));
    std::vector<unsigned char> frame;
    frame.reserve(len + 14);
    frame.push_back(static_cast<unsigned char>(0x80 | (opcode & 0x0f)));
    if (len <= 125)
    {
        frame.push_back(static_cast<unsigned char>(0x80 | len));
    }
    else if (len <= 0xffff)
    {
        frame.push_back(0x80 | 126);
        frame.push_back(static_cast<unsigned char>((len >> 8) & 0xff));
        frame.push_back(static_cast<unsigned char>(len & 0xff));
    }
    else
    {
        frame.push_back(0x80 | 127);
        for (int shift = 56; shift >= 0; shift -= 8)
            frame.push_back(static_cast<unsigned char>((static_cast<uint64_t>(len) >> shift) & 0xff));
    }
    for (int i = 0; i < 4; ++i)
        frame.push_back(mask[i]);
    for (size_t i = 0; i < len; ++i)
        frame.push_back(payload[i] ^ mask[i % 4]);
    return wsSendAll(curl, frame.data(), frame.size(), cancelling, nowMs() + timeoutMs, error);
}

bool wsReadFrame(WsIo &io, bool &fin, unsigned char &opcode, std::string &payload)
{
    unsigned char head[2];
    if (!wsReadExact(io, head, 2))
        return false;
    fin = (head[0] & 0x80) != 0;
    opcode = head[0] & 0x0f;
    bool masked = (head[1] & 0x80) != 0;
    uint64_t len = head[1] & 0x7f;
    if (len == 126)
    {
        unsigned char ext[2];
        if (!wsReadExact(io, ext, 2))
            return false;
        len = (static_cast<uint64_t>(ext[0]) << 8) | ext[1];
    }
    else if (len == 127)
    {
        unsigned char ext[8];
        if (!wsReadExact(io, ext, 8))
            return false;
        len = 0;
        for (int i = 0; i < 8; ++i)
            len = (len << 8) | ext[i];
    }
    if (len > MAX_WS_PAYLOAD)
    {
        io.error = "语音识别响应过大";
        return false;
    }
    unsigned char mask[4] = {0, 0, 0, 0};
    if (masked && !wsReadExact(io, mask, 4))
        return false;
    payload.resize(static_cast<size_t>(len));
    if (len > 0)
    {
        if (!wsReadExact(io, &payload[0], static_cast<size_t>(len)))
            return false;
        if (masked)
        {
            for (size_t i = 0; i < payload.size(); ++i)
                payload[i] = static_cast<char>(static_cast<unsigned char>(payload[i]) ^ mask[i % 4]);
        }
    }
    return true;
}

bool wsReadMessage(WsIo &io, unsigned char &outOpcode, std::string &outPayload)
{
    bool assembling = false;
    unsigned char assembleOpcode = 0;
    std::string assembled;
    while (true)
    {
        bool fin = false;
        unsigned char opcode = 0;
        std::string payload;
        if (!wsReadFrame(io, fin, opcode, payload))
            return false;
        if (opcode == 0x9)
        {
            std::string pongError;
            if (!wsSendFrame(io.curl, 0x0a, reinterpret_cast<const unsigned char *>(payload.data()), payload.size(), *io.cancelling, 3000, pongError))
            {
                io.error = pongError;
                return false;
            }
            continue;
        }
        if (opcode == 0x0a)
            continue;
        if (opcode == 0x8)
        {
            io.error = "连接已关闭";
            return false;
        }
        if (opcode == 0x1 || opcode == 0x2)
        {
            if (fin)
            {
                outOpcode = opcode;
                outPayload = payload;
                return true;
            }
            assembling = true;
            assembleOpcode = opcode;
            assembled = payload;
            if (assembled.size() > MAX_WS_PAYLOAD)
            {
                io.error = "语音识别响应过大";
                return false;
            }
            continue;
        }
        if (opcode == 0x0)
        {
            if (!assembling)
                continue;
            assembled += payload;
            if (assembled.size() > MAX_WS_PAYLOAD)
            {
                io.error = "语音识别响应过大";
                return false;
            }
            if (fin)
            {
                outOpcode = assembleOpcode;
                outPayload = assembled;
                return true;
            }
        }
    }
}

CURL *openTlsConnection(const std::string &url, std::atomic<bool> &cancelling, std::string &error)
{
    static std::once_flag curlInitFlag;
    std::call_once(curlInitFlag, []()
                   { curl_global_init(CURL_GLOBAL_DEFAULT); });
    CURL *curl = curl_easy_init();
    if (!curl)
    {
        error = "初始化网络连接失败";
        return nullptr;
    }
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_CONNECT_ONLY, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 8L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 10L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    if (::access(CA_BUNDLE_PATH, R_OK) == 0)
        curl_easy_setopt(curl, CURLOPT_CAINFO, CA_BUNDLE_PATH);
    CURLcode rc = curl_easy_perform(curl);
    if (cancelling.load())
    {
        curl_easy_cleanup(curl);
        error = "已取消";
        return nullptr;
    }
    if (rc != CURLE_OK)
    {
        error = std::string("连接语音识别服务失败：") + curl_easy_strerror(rc);
        curl_easy_cleanup(curl);
        return nullptr;
    }
    curl_socket_t sock = CURL_SOCKET_BAD;
    curl_easy_getinfo(curl, CURLINFO_ACTIVESOCKET, &sock);
    if (sock == CURL_SOCKET_BAD)
    {
        error = "连接语音识别服务失败";
        curl_easy_cleanup(curl);
        return nullptr;
    }
    struct timeval tv;
    tv.tv_sec = 0;
    tv.tv_usec = 500000;
    ::setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    ::setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    return curl;
}
struct TempFileCleanup
{
    ~TempFileCleanup()
    {
        ::unlink(ASR_SPEEX_PATH);
        ::unlink(ASR_SPEEX_LOG_PATH);
    }
};

CURL *openAsrWebSocket(const std::string &appKey, const std::string &appSecret, WsIo &io, std::atomic<bool> &cancelling, std::string &error)
{
    unsigned char salt[16];
    unsigned char wsKey[16];
    randomBytes(salt, sizeof(salt));
    randomBytes(wsKey, sizeof(wsKey));
    std::string saltHex = hexEncode(salt, sizeof(salt));
    long long curTimeValue = std::chrono::duration_cast<std::chrono::seconds>(
                                 std::chrono::system_clock::now().time_since_epoch())
                                 .count();
    std::string curTime = std::to_string(curTimeValue);
    Sha256 sha;
    sha.update(appKey);
    sha.update(saltHex);
    sha.update(curTime);
    sha.update(appSecret);
    std::string sign = sha.hex();

    std::string query = "app_key=" + urlEncode(appKey) +
                        "&salt=" + urlEncode(saltHex) +
                        "&sign=" + urlEncode(sign) +
                        "&sign_type=v4&cur_time=" + urlEncode(curTime) +
                        "&product=dictpen&chatVersion=3.0&use_llm=false&min_stream_interval=500&imei=" + urlEncode(DEVICE_IMEI) +
                        "&device_sku=" + urlEncode(DEVICE_SKU);
    std::string target = std::string(ASR_PATH) + "?" + query;
    std::string url = std::string("https://") + ASR_HOST + target;
    CURL *rawCurl = openTlsConnection(url, cancelling, error);
    if (!rawCurl)
        return nullptr;
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curlGuard(rawCurl, &curl_easy_cleanup);

    std::string wsKeyBase64 = base64Encode(wsKey, sizeof(wsKey));
    std::string upgrade = "GET " + target + " HTTP/1.1\r\n" +
                          "Host: " + ASR_HOST + "\r\n" +
                          "Upgrade: websocket\r\n" +
                          "Connection: Upgrade\r\n" +
                          "Sec-WebSocket-Key: " + wsKeyBase64 + "\r\n" +
                          "Sec-WebSocket-Version: 13\r\n\r\n";
    io = WsIo();
    io.curl = rawCurl;
    io.cancelling = &cancelling;
    io.deadline = nowMs() + 10000;
    if (!wsSendAll(rawCurl, reinterpret_cast<const unsigned char *>(upgrade.data()), upgrade.size(), cancelling, io.deadline, error))
        return nullptr;

    size_t headerEnd = std::string::npos;
    while ((headerEnd = io.rx.find("\r\n\r\n")) == std::string::npos)
    {
        if (io.rx.size() > 16384)
        {
            error = "WebSocket 握手失败";
            return nullptr;
        }
        if (!wsAppendSome(io))
        {
            error = io.error.empty() ? "WebSocket 握手失败" : io.error;
            return nullptr;
        }
    }
    std::string header = io.rx.substr(0, headerEnd);
    io.rxOff = headerEnd + 4;
    size_t lineEnd = header.find("\r\n");
    std::string statusLine = lineEnd == std::string::npos ? header : header.substr(0, lineEnd);
    if (statusLine.find(" 101") == std::string::npos)
    {
        error = "WebSocket 握手失败（" + statusLine.substr(0, 60) + "）";
        return nullptr;
    }

    io.deadline = nowMs() + 10000;
    bool authed = false;
    while (!authed)
    {
        unsigned char opcode = 0;
        std::string payload;
        if (!wsReadMessage(io, opcode, payload))
        {
            error = io.error;
            if (error == "识别超时")
                error = "语音识别鉴权超时";
            if (error.empty())
                error = "语音识别鉴权失败";
            return nullptr;
        }
        if (opcode != 0x1)
            continue;
        auto parsed = nlohmann::json::parse(payload, nullptr, false);
        if (parsed.is_discarded() || !parsed.is_object())
            continue;
        std::string event = parsed.contains("event") && parsed["event"].is_string() ? parsed["event"].get<std::string>() : "";
        if (event == "auth.success")
        {
            authed = true;
            break;
        }
        if (event == "auth.fail" || event == "auth.failure" || event == "error")
        {
            error = "语音识别鉴权失败";
            return nullptr;
        }
    }
    return curlGuard.release();
}

bool performRecognition(const std::string &inputPath, const std::string &appKey, const std::string &appSecret, std::atomic<bool> &cancelling, std::string &text, std::string &error)
{
    TempFileCleanup cleanup;
    if (cancelling.load())
    {
        error = "已取消";
        return false;
    }
    if (!runSpeexEnc(inputPath, ASR_SPEEX_PATH, cancelling, error))
        return false;
    if (cancelling.load())
    {
        error = "已取消";
        return false;
    }
    std::vector<std::vector<unsigned char>> packets;
    if (!parseOggPackets(ASR_SPEEX_PATH, packets, error))
        return false;

    unsigned char binaryId[16];
    randomBytes(binaryId, sizeof(binaryId));
    WsIo io;
    CURL *curl = openAsrWebSocket(appKey, appSecret, io, cancelling, error);
    if (!curl)
        return false;
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curlGuard(curl, &curl_easy_cleanup);

    std::string binaryIdHex = hexEncode(binaryId, sizeof(binaryId));
    nlohmann::json startJson;
    startJson["event"] = "audio.start";
    startJson["data"] = nlohmann::json::object();
    startJson["data"]["binary_id"] = binaryIdHex;
    nlohmann::json audioConfig;
    audioConfig["audio_format"] = "speex";
    audioConfig["sample_rate"] = 16000;
    audioConfig["speex_size"] = 70;
    audioConfig["intermediate_result"] = true;
    audioConfig["enable_vad"] = true;
    audioConfig["vad_silence"] = 700;
    startJson["data"]["audio_config"] = audioConfig;
    std::string startText = startJson.dump();
    if (!wsSendFrame(curl, 0x1, reinterpret_cast<const unsigned char *>(startText.data()), startText.size(), cancelling, 5000, error))
        return false;
    if (!sleepInterruptible(200, cancelling))
    {
        error = "已取消";
        return false;
    }

    for (size_t i = 0; i < packets.size(); ++i)
    {
        if (cancelling.load())
        {
            error = "已取消";
            return false;
        }
        std::vector<unsigned char> frame(16 + packets[i].size());
        std::memcpy(frame.data(), binaryId, 16);
        if (!packets[i].empty())
            std::memcpy(frame.data() + 16, packets[i].data(), packets[i].size());
        if (!wsSendFrame(curl, 0x2, frame.data(), frame.size(), cancelling, 5000, error))
            return false;
        if (!sleepInterruptible(25, cancelling))
        {
            error = "已取消";
            return false;
        }
    }

    nlohmann::json endJson;
    endJson["event"] = "audio.end";
    endJson["data"] = nlohmann::json::object();
    endJson["data"]["binary_id"] = binaryIdHex;
    std::string endText = endJson.dump();
    if (!wsSendFrame(curl, 0x1, reinterpret_cast<const unsigned char *>(endText.data()), endText.size(), cancelling, 5000, error))
        return false;

    io.deadline = nowMs() + 20000;
    std::string lastText;
    while (true)
    {
        unsigned char opcode = 0;
        std::string payload;
        if (!wsReadMessage(io, opcode, payload))
        {
            if (cancelling.load() || io.error == "已取消")
            {
                error = "已取消";
                return false;
            }
            if (!lastText.empty())
            {
                text = trimText(lastText);
                return !text.empty();
            }
            error = io.error.empty() ? "语音识别失败" : io.error;
            return false;
        }
        if (opcode != 0x1)
            continue;
        auto parsed = nlohmann::json::parse(payload, nullptr, false);
        if (parsed.is_discarded() || !parsed.is_object())
            continue;
        std::string event = parsed.contains("event") && parsed["event"].is_string() ? parsed["event"].get<std::string>() : "";
        if (event == "asr.result")
        {
            std::string asrText;
            bool isFinal = false;
            if (parsed.contains("data") && parsed["data"].is_object())
            {
                const auto &data = parsed["data"];
                if (data.contains("asr_result") && data["asr_result"].is_string())
                    asrText = data["asr_result"].get<std::string>();
                if (data.contains("is_final") && data["is_final"].is_boolean())
                    isFinal = data["is_final"].get<bool>();
            }
            if (!asrText.empty())
                lastText = asrText;
            if (isFinal)
            {
                std::string resultText = trimText(asrText.empty() ? lastText : asrText);
                if (resultText.empty())
                {
                    error = "未识别到语音";
                    return false;
                }
                text = resultText;
                return true;
            }
        }
        else if (event == "error" || event == "asr.error")
        {
            if (!lastText.empty())
            {
                text = trimText(lastText);
                return !text.empty();
            }
            std::string msg;
            if (parsed.contains("msg") && parsed["msg"].is_string())
                msg = parsed["msg"].get<std::string>();
            else if (parsed.contains("errmsg") && parsed["errmsg"].is_string())
                msg = parsed["errmsg"].get<std::string>();
            error = msg.empty() ? "语音识别失败" : ("语音识别失败：" + msg);
            return false;
        }
    }
}
struct SpeexBitsData
{
    char *chars;
    int nbBits;
    int charPtr;
    int bitPtr;
    int owner;
    int overflow;
    int buf_size;
    int reserved1;
    void *reserved2;
};

struct SpeexApi
{
    void *handle = nullptr;
    const void *(*lib_get_mode)(int) = nullptr;
    void *(*encoder_init)(const void *) = nullptr;
    int (*encoder_ctl)(void *, int, void *) = nullptr;
    int (*encode_int)(void *, int16_t *, SpeexBitsData *) = nullptr;
    void (*bits_init)(SpeexBitsData *) = nullptr;
    void (*bits_reset)(SpeexBitsData *) = nullptr;
    int (*bits_write)(SpeexBitsData *, char *, int) = nullptr;
    void (*bits_destroy)(SpeexBitsData *) = nullptr;
    void (*encoder_destroy)(void *) = nullptr;

    bool load(std::string &error)
    {
        const char *candidates[] = {"/usr/lib/libspeex.so.1.5.1", "/usr/lib/libspeex.so.1", "libspeex.so.1"};
        for (int i = 0; i < 3 && !handle; ++i)
            handle = ::dlopen(candidates[i], RTLD_NOW | RTLD_LOCAL);
        if (!handle)
        {
            error = "找不到语音编码库";
            return false;
        }
        lib_get_mode = reinterpret_cast<const void *(*)(int)>(::dlsym(handle, "speex_lib_get_mode"));
        encoder_init = reinterpret_cast<void *(*)(const void *)>(::dlsym(handle, "speex_encoder_init"));
        encoder_ctl = reinterpret_cast<int (*)(void *, int, void *)>(::dlsym(handle, "speex_encoder_ctl"));
        encode_int = reinterpret_cast<int (*)(void *, int16_t *, SpeexBitsData *)>(::dlsym(handle, "speex_encode_int"));
        bits_init = reinterpret_cast<void (*)(SpeexBitsData *)>(::dlsym(handle, "speex_bits_init"));
        bits_reset = reinterpret_cast<void (*)(SpeexBitsData *)>(::dlsym(handle, "speex_bits_reset"));
        bits_write = reinterpret_cast<int (*)(SpeexBitsData *, char *, int)>(::dlsym(handle, "speex_bits_write"));
        bits_destroy = reinterpret_cast<void (*)(SpeexBitsData *)>(::dlsym(handle, "speex_bits_destroy"));
        encoder_destroy = reinterpret_cast<void (*)(void *)>(::dlsym(handle, "speex_encoder_destroy"));
        if (!lib_get_mode || !encoder_init || !encoder_ctl || !encode_int || !bits_init || !bits_reset || !bits_write || !bits_destroy || !encoder_destroy)
        {
            error = "语音编码库不完整";
            unload();
            return false;
        }
        return true;
    }

    void unload()
    {
        if (handle)
        {
            ::dlclose(handle);
            handle = nullptr;
        }
    }
};

bool spawnArecordRaw(pid_t &pidOut, int &fdOut, const std::shared_ptr<SpeechStreamSession> &session, std::string &error)
{
    pidOut = -1;
    fdOut = -1;
    if (::access("/usr/bin/arecord", X_OK) != 0)
    {
        error = "找不到录音程序";
        return false;
    }
    int pipeFds[2];
    if (::pipe(pipeFds) != 0)
    {
        error = std::string("创建录音管道失败：") + std::strerror(errno);
        return false;
    }
    ::unlink(ASR_STREAM_LOG_PATH);
    pid_t pid = ::fork();
    if (pid < 0)
    {
        error = std::string("启动录音失败：") + std::strerror(errno);
        ::close(pipeFds[0]);
        ::close(pipeFds[1]);
        return false;
    }
    if (pid == 0)
    {
        ::close(pipeFds[0]);
        struct sigaction sa;
        std::memset(&sa, 0, sizeof(sa));
        sa.sa_handler = SIG_DFL;
        ::sigemptyset(&sa.sa_mask);
        ::sigaction(SIGINT, &sa, nullptr);
        ::sigaction(SIGTERM, &sa, nullptr);
        ::sigaction(SIGQUIT, &sa, nullptr);
        if (::dup2(pipeFds[1], STDOUT_FILENO) < 0)
            ::_exit(127);
        if (pipeFds[1] > 2)
            ::close(pipeFds[1]);
        int devnull = ::open("/dev/null", O_RDONLY);
        if (devnull >= 0)
        {
            ::dup2(devnull, STDIN_FILENO);
            if (devnull > 2)
                ::close(devnull);
        }
        int logfd = ::open(ASR_STREAM_LOG_PATH, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (logfd >= 0)
        {
            ::dup2(logfd, STDERR_FILENO);
            if (logfd > 2)
                ::close(logfd);
        }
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
            const_cast<char *>("raw"),
            nullptr,
        };
        ::execv("/usr/bin/arecord", argv);
        ::execvp("arecord", argv);
        ::_exit(127);
    }
    ::close(pipeFds[1]);
    int flags = ::fcntl(pipeFds[0], F_GETFL, 0);
    if (flags >= 0)
        ::fcntl(pipeFds[0], F_SETFL, flags | O_NONBLOCK);
    fdOut = pipeFds[0];
    pidOut = pid;
    session->recordPid.store(static_cast<int>(pid));
    int status = 0;
    for (int i = 0; i < 3; ++i)
    {
        ::usleep(10000);
        pid_t r = ::waitpid(pid, &status, WNOHANG);
        if (r == pid || (r < 0 && errno != EINTR))
        {
            std::string tail = readLogTail(ASR_STREAM_LOG_PATH);
            error = "录音启动失败";
            if (!tail.empty())
                error += "：" + tail;
            ::close(fdOut);
            fdOut = -1;
            session->recordPid.store(-1);
            pidOut = -1;
            return false;
        }
    }
    return true;
}

void stopArecordChild(pid_t pid, int &fd, const std::shared_ptr<SpeechStreamSession> &session)
{
    if (fd >= 0)
    {
        ::close(fd);
        fd = -1;
    }
    if (pid > 0)
    {
        bool reaped = false;
        ::kill(pid, SIGINT);
        for (int i = 0; i < 50 && !reaped; ++i)
        {
            int status = 0;
            pid_t r = ::waitpid(pid, &status, WNOHANG);
            if (r == pid || (r < 0 && errno != EINTR))
                reaped = true;
            else
                ::usleep(10000);
        }
        if (!reaped)
        {
            ::kill(pid, SIGTERM);
            for (int i = 0; i < 20 && !reaped; ++i)
            {
                int status = 0;
                pid_t r = ::waitpid(pid, &status, WNOHANG);
                if (r == pid || (r < 0 && errno != EINTR))
                    reaped = true;
                else
                    ::usleep(10000);
            }
        }
        if (!reaped)
        {
            ::kill(pid, SIGKILL);
            while (::waitpid(pid, nullptr, 0) < 0 && errno == EINTR)
            {
            }
        }
    }
    if (session)
        session->recordPid.store(-1);
}

// 从 io.rx 的非阻塞缓冲中解析一个完整帧：1=成功，0=数据不足，-1=错误。
int parseFrameFromBuffer(WsIo &io, bool &fin, unsigned char &opcode, std::string &payload, std::string &error)
{
    size_t avail = io.rx.size() - io.rxOff;
    if (avail < 2)
        return 0;
    const unsigned char *p = reinterpret_cast<const unsigned char *>(io.rx.data() + io.rxOff);
    fin = (p[0] & 0x80) != 0;
    opcode = p[0] & 0x0f;
    bool masked = (p[1] & 0x80) != 0;
    uint64_t len = p[1] & 0x7f;
    size_t header = 2;
    if (len == 126)
    {
        if (avail < 4)
            return 0;
        len = (static_cast<uint64_t>(p[2]) << 8) | p[3];
        header = 4;
    }
    else if (len == 127)
    {
        if (avail < 10)
            return 0;
        len = 0;
        for (int i = 0; i < 8; ++i)
            len = (len << 8) | p[2 + i];
        header = 10;
    }
    if (len > MAX_WS_PAYLOAD)
    {
        error = "语音识别响应过大";
        return -1;
    }
    size_t maskLen = masked ? 4 : 0;
    uint64_t total = header + maskLen + len;
    if (static_cast<uint64_t>(avail) < total)
        return 0;
    payload.assign(reinterpret_cast<const char *>(p + header + maskLen), static_cast<size_t>(len));
    if (masked)
    {
        const unsigned char *mask = p + header;
        for (size_t i = 0; i < payload.size(); ++i)
            payload[i] = static_cast<char>(static_cast<unsigned char>(payload[i]) ^ mask[i % 4]);
    }
    io.rxOff += static_cast<size_t>(total);
    if (io.rxOff == io.rx.size())
    {
        io.rx.clear();
        io.rxOff = 0;
    }
    return 1;
}

int handleAsrMessageJson(const std::string &payload, const std::shared_ptr<SpeechStreamSession> &session, bool &finalReceived, std::string &error)
{
    auto parsed = nlohmann::json::parse(payload, nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object())
        return 0;
    std::string event = parsed.contains("event") && parsed["event"].is_string() ? parsed["event"].get<std::string>() : "";
    if (event == "asr.result")
    {
        std::string asrText;
        bool isFinal = false;
        if (parsed.contains("data") && parsed["data"].is_object())
        {
            const auto &data = parsed["data"];
            if (data.contains("asr_result") && data["asr_result"].is_string())
                asrText = data["asr_result"].get<std::string>();
            if (data.contains("is_final") && data["is_final"].is_boolean())
                isFinal = data["is_final"].get<bool>();
        }
        std::string trimmed = trimText(asrText);
        std::lock_guard<std::mutex> lock(session->mutex);
        if (!trimmed.empty())
            session->partialText = trimmed;
        if (isFinal)
        {
            finalReceived = true;
            session->finalText = trimmed.empty() ? session->partialText : trimmed;
        }
        return 1;
    }
    if (event == "error" || event == "asr.error")
    {
        std::string msg;
        if (parsed.contains("msg") && parsed["msg"].is_string())
            msg = parsed["msg"].get<std::string>();
        else if (parsed.contains("errmsg") && parsed["errmsg"].is_string())
            msg = parsed["errmsg"].get<std::string>();
        error = msg.empty() ? "语音识别失败" : ("语音识别失败：" + msg);
        return -1;
    }
    return 0;
}

struct StreamMessageState
{
    bool assembling = false;
    unsigned char opcode = 0;
    std::string data;
};

bool processStreamFrame(WsIo &io, bool fin, unsigned char opcode, const std::string &payload, StreamMessageState &msgState, const std::shared_ptr<SpeechStreamSession> &session, bool &finalReceived, std::string &error)
{
    if (opcode == 0x9)
    {
        std::string pongError;
        if (!wsSendFrame(io.curl, 0x0a, reinterpret_cast<const unsigned char *>(payload.data()), payload.size(), *io.cancelling, 1000, pongError))
        {
            error = pongError;
            return false;
        }
        return true;
    }
    if (opcode == 0x0a)
        return true;
    if (opcode == 0x8)
    {
        error = "连接已关闭";
        return false;
    }
    if (opcode == 0x1 || opcode == 0x2)
    {
        if (fin)
        {
            if (opcode == 0x1)
                return handleAsrMessageJson(payload, session, finalReceived, error) >= 0;
            return true;
        }
        msgState.assembling = true;
        msgState.opcode = opcode;
        msgState.data = payload;
        if (msgState.data.size() > MAX_WS_PAYLOAD)
        {
            error = "语音识别响应过大";
            return false;
        }
        return true;
    }
    if (opcode == 0x0)
    {
        if (!msgState.assembling)
            return true;
        msgState.data += payload;
        if (msgState.data.size() > MAX_WS_PAYLOAD)
        {
            error = "语音识别响应过大";
            return false;
        }
        if (fin)
        {
            msgState.assembling = false;
            if (msgState.opcode == 0x1)
                return handleAsrMessageJson(msgState.data, session, finalReceived, error) >= 0;
        }
    }
    return true;
}

bool streamPollIncoming(WsIo &io, StreamMessageState &msgState, const std::shared_ptr<SpeechStreamSession> &session, bool &finalReceived, std::string &error)
{
    if (session->cancelRequested.load())
        return true;
    char tmp[4096];
    size_t n = 0;
    CURLcode rc = curl_easy_recv(io.curl, tmp, sizeof(tmp), &n);
    if (rc == CURLE_OK)
    {
        if (n > 0)
            io.rx.append(tmp, n);
    }
    else if (rc == CURLE_AGAIN)
    {
    }
    else
    {
        error = std::string("网络接收失败：") + curl_easy_strerror(rc);
        return false;
    }
    while (true)
    {
        bool fin = false;
        unsigned char opcode = 0;
        std::string payload;
        std::string perr;
        int r = parseFrameFromBuffer(io, fin, opcode, payload, perr);
        if (r < 0)
        {
            error = perr;
            return false;
        }
        if (r == 0)
            break;
        if (!processStreamFrame(io, fin, opcode, payload, msgState, session, finalReceived, error))
            return false;
    }
    return true;
}

void setSocketTimeoutMs(CURL *curl, int recvMs, int sendMs)
{
    curl_socket_t sock = CURL_SOCKET_BAD;
    if (curl_easy_getinfo(curl, CURLINFO_ACTIVESOCKET, &sock) != CURLE_OK || sock == CURL_SOCKET_BAD)
        return;
    struct timeval rtv, stv;
    rtv.tv_sec = recvMs / 1000;
    rtv.tv_usec = (recvMs % 1000) * 1000;
    stv.tv_sec = sendMs / 1000;
    stv.tv_usec = (sendMs % 1000) * 1000;
    ::setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &rtv, sizeof(rtv));
    ::setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &stv, sizeof(stv));
}

Bson makeStreamState(const std::shared_ptr<SpeechStreamSession> &session)
{
    Bson::object obj = {
        {"ok", true},
        {"recording", false},
        {"recognizing", false},
        {"done", true},
        {"partialText", std::string("")},
        {"finalText", std::string("")},
        {"error", std::string("")},
    };
    if (session)
    {
        std::lock_guard<std::mutex> lock(session->mutex);
        obj["recording"] = session->recording;
        obj["recognizing"] = session->recognizing;
        obj["done"] = session->done;
        obj["partialText"] = session->partialText;
        obj["finalText"] = session->finalText;
        obj["error"] = session->error;
    }
    return obj;
}
void runStreamWorker(std::shared_ptr<SpeechStreamSession> session, std::shared_ptr<SpeechStreamRuntime> runtime, const std::string &appKey, const std::string &appSecret)
{
    auto setError = [&](const std::string &msg)
    {
        std::lock_guard<std::mutex> lock(session->mutex);
        if (session->error.empty())
            session->error = msg;
    };
    auto isCancelled = [&]()
    {
        return session->cancelRequested.load() || runtime->stopping.load();
    };

    SpeexApi speex;
    pid_t recordPid = -1;
    int pcmFd = -1;
    std::string error;

    do
    {
        if (!speex.load(error))
        {
            setError(error);
            break;
        }
        if (!spawnArecordRaw(recordPid, pcmFd, session, error))
        {
            setError(error);
            break;
        }

        WsIo io;
        CURL *rawCurl = openAsrWebSocket(appKey, appSecret, io, session->cancelRequested, error);
        if (!rawCurl)
        {
            setError(error);
            break;
        }
        std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curlGuard(rawCurl, &curl_easy_cleanup);
        CURL *curl = rawCurl;
        setSocketTimeoutMs(curl, 5, 100);
        if (isCancelled())
            break;

        unsigned char binaryId[16];
        randomBytes(binaryId, sizeof(binaryId));
        std::string binaryIdHex = hexEncode(binaryId, sizeof(binaryId));
        nlohmann::json startJson;
        startJson["event"] = "audio.start";
        startJson["data"] = nlohmann::json::object();
        startJson["data"]["binary_id"] = binaryIdHex;
        nlohmann::json audioConfig;
        audioConfig["audio_format"] = "speex";
        audioConfig["sample_rate"] = 16000;
        audioConfig["speex_size"] = 70;
        audioConfig["intermediate_result"] = true;
        audioConfig["enable_vad"] = true;
        audioConfig["vad_silence"] = 700;
        startJson["data"]["audio_config"] = audioConfig;
        std::string startText = startJson.dump();
        if (!wsSendFrame(curl, 0x1, reinterpret_cast<const unsigned char *>(startText.data()), startText.size(), session->cancelRequested, 5000, error))
        {
            setError(error);
            break;
        }
        if (!sleepInterruptible(200, session->cancelRequested) || isCancelled())
            break;

        const void *mode = speex.lib_get_mode(1);
        void *encoder = mode ? speex.encoder_init(mode) : nullptr;
        if (!encoder)
        {
            setError("语音编码初始化失败");
            break;
        }
        int quality = 8;
        int vbr = 0;
        int frameSize = 0;
        speex.encoder_ctl(encoder, 4, &quality);
        speex.encoder_ctl(encoder, 12, &vbr);
        speex.encoder_ctl(encoder, 3, &frameSize);
        if (frameSize <= 0 || frameSize > 2000)
        {
            speex.encoder_destroy(encoder);
            setError("语音编码参数无效");
            break;
        }
        size_t frameBytes = static_cast<size_t>(frameSize) * 2;
        SpeexBitsData bits;
        speex.bits_init(&bits);

        std::vector<unsigned char> pcmBuffer;
        pcmBuffer.reserve(frameBytes * 4);
        StreamMessageState msgState;
        bool finalReceived = false;
        bool stopLoop = false;

        while (!stopLoop)
        {
            if (isCancelled())
                break;
            bool stopNow = session->stopRequested.load();
            if (!stopNow)
            {
                struct pollfd pfd;
                pfd.fd = pcmFd;
                pfd.events = POLLIN;
                pfd.revents = 0;
                int pr = ::poll(&pfd, 1, 8);
                if (pr > 0)
                {
                    unsigned char buf[4096];
                    for (int k = 0; k < 4; ++k)
                    {
                        ssize_t n = ::read(pcmFd, buf, sizeof(buf));
                        if (n > 0)
                            pcmBuffer.insert(pcmBuffer.end(), buf, buf + n);
                        else if (n < 0 && errno == EINTR)
                            continue;
                        else
                            break;
                    }
                    if ((pfd.revents & (POLLHUP | POLLERR | POLLNVAL)) && pcmBuffer.size() < frameBytes &&
                        !session->stopRequested.load() && !isCancelled())
                    {
                        std::string tail = readLogTail(ASR_STREAM_LOG_PATH);
                        error = "录音意外结束";
                        if (!tail.empty())
                            error += "：" + tail;
                        setError(error);
                        stopLoop = true;
                        break;
                    }
                }
                else if (pr < 0 && errno != EINTR)
                {
                    setError("读取录音失败");
                    stopLoop = true;
                    break;
                }
            }

            while (pcmBuffer.size() >= frameBytes)
            {
                if (isCancelled() || session->stopRequested.load())
                    break;
                speex.bits_reset(&bits);
                int encRes = speex.encode_int(encoder, reinterpret_cast<int16_t *>(pcmBuffer.data()), &bits);
                char encoded[256];
                int encodedLen = speex.bits_write(&bits, encoded, sizeof(encoded));
                pcmBuffer.erase(pcmBuffer.begin(), pcmBuffer.begin() + static_cast<std::ptrdiff_t>(frameBytes));
                if (encRes == 0 || encodedLen != 70)
                {
                    setError("语音编码失败");
                    stopLoop = true;
                    break;
                }
                std::vector<unsigned char> frame(16 + static_cast<size_t>(encodedLen));
                std::memcpy(frame.data(), binaryId, 16);
                std::memcpy(frame.data() + 16, encoded, static_cast<size_t>(encodedLen));
                if (!wsSendFrame(curl, 0x2, frame.data(), frame.size(), session->cancelRequested, 5000, error))
                {
                    setError(error);
                    stopLoop = true;
                    break;
                }
            }
            if (stopLoop)
                break;
            if (!streamPollIncoming(io, msgState, session, finalReceived, error))
            {
                if (!isCancelled())
                    setError(error);
                stopLoop = true;
                break;
            }
            if (isCancelled())
                break;
            if (session->stopRequested.load())
                break;
        }

        bool wasCancelled = isCancelled();
        bool stopped = session->stopRequested.load();
        if (!wasCancelled && error.empty() && stopped)
        {
            nlohmann::json endJson;
            endJson["event"] = "audio.end";
            endJson["data"] = nlohmann::json::object();
            endJson["data"]["binary_id"] = binaryIdHex;
            std::string endText = endJson.dump();
            if (!wsSendFrame(curl, 0x1, reinterpret_cast<const unsigned char *>(endText.data()), endText.size(), session->cancelRequested, 5000, error))
            {
                setError(error);
            }
            else if (!finalReceived)
            {
                io.deadline = nowMs() + 8000;
                while (!isCancelled() && !finalReceived)
                {
                    unsigned char opcode = 0;
                    std::string payload;
                    if (!wsReadMessage(io, opcode, payload))
                        break;
                    if (opcode != 0x1)
                        continue;
                    int hr = handleAsrMessageJson(payload, session, finalReceived, error);
                    if (hr < 0)
                    {
                        setError(error);
                        break;
                    }
                }
            }
        }
        speex.bits_destroy(&bits);
        speex.encoder_destroy(encoder);

        if (!isCancelled() && stopped && error.empty())
        {
            std::lock_guard<std::mutex> lock(session->mutex);
            if (session->finalText.empty() && !session->partialText.empty() && session->error.empty())
                session->finalText = session->partialText;
            if (session->finalText.empty() && session->error.empty())
            {
                if (!io.error.empty())
                    session->error = io.error;
                else
                    session->error = "识别超时";
            }
        }
        else if (!isCancelled() && !error.empty())
        {
            setError(error);
        }
    } while (false);

    stopArecordChild(recordPid, pcmFd, session);
    speex.unload();
    ::unlink(ASR_STREAM_LOG_PATH);
    bool cancelledFinal = isCancelled();
    {
        std::lock_guard<std::mutex> lock(session->mutex);
        session->recording = false;
        session->recognizing = false;
        session->done = true;
        if (cancelledFinal)
        {
            session->partialText.clear();
            session->finalText.clear();
            session->error.clear();
        }
    }
}
} // namespace

JSSpeech::JSSpeech() : streamRuntime(std::make_shared<SpeechStreamRuntime>()) {}

JSSpeech::~JSSpeech()
{
    cancelling.store(true);
    std::shared_ptr<SpeechStreamSession> session;
    {
        std::lock_guard<std::mutex> lock(streamMutex);
        session = currentSession;
        if (session)
        {
            session->stopRequested.store(true);
            session->cancelRequested.store(true);
        }
    }
    if (session)
    {
        pid_t pid = static_cast<pid_t>(session->recordPid.load());
        if (pid > 0)
            ::kill(pid, SIGTERM);
    }
    auto runtime = streamRuntime;
    if (runtime)
    {
        std::unique_lock<std::mutex> lock(runtime->mutex);
        runtime->stopping.store(true);
        runtime->cv.wait_for(lock, std::chrono::seconds(10), [&runtime]()
                             { return runtime->inflight == 0; });
    }
    if (worker.joinable())
        worker.join();
}

void JSSpeech::recognize(JQAsyncInfo &info)
{
    if (running.load())
    {
        info.postError(std::string("正在识别，请稍候"));
        return;
    }
    // 上一次线程可能刚结束但还没回收；先 join 再复用成员。
    if (worker.joinable())
        worker.join();
    std::string inputPath = info.Length() >= 1 ? info[0].string_value() : std::string(ASR_INPUT_PATH);
    if (inputPath.empty())
        inputPath = ASR_INPUT_PATH;
    if (fileSize(inputPath.c_str()) <= 44)
    {
        info.postError(std::string("还没有可识别的录音"));
        return;
    }
    std::string appKey;
    std::string appSecret;
    std::string error;
    if (!loadAsrCredentials(appKey, appSecret, error))
    {
        info.postError(error);
        return;
    }
    cancelling.store(false);
    running.store(true);
    try
    {
        worker = std::thread([this, infoCopy = info, inputPath, appKey, appSecret]() mutable
        {
            std::string text;
            std::string speechError;
            bool ok = false;
            try
            {
                ok = performRecognition(inputPath, appKey, appSecret, cancelling, text, speechError);
            }
            catch (const std::exception &e)
            {
                speechError = std::string("语音识别失败：") + e.what();
            }
            catch (...)
            {
                speechError = "语音识别失败";
            }
            running.store(false);
            if (cancelling.load())
                return;
            if (ok)
            {
                Bson::object result = {
                    {"ok", true},
                    {"text", text},
                };
                infoCopy.post(result);
            }
            else
            {
                infoCopy.postError(speechError.empty() ? std::string("语音识别失败") : speechError);
            }
        });
    }
    catch (...)
    {
        running.store(false);
        info.postError(std::string("启动识别线程失败"));
    }
}

void JSSpeech::startStreamInternal(JQFunctionInfo &info)
{
    std::string appKey;
    std::string appSecret;
    std::string error;
    if (!loadAsrCredentials(appKey, appSecret, error))
    {
        Bson::object result = {
            {"ok", false},
            {"error", error},
        };
        info.GetReturnValue().Set(result);
        return;
    }
    if (::access("/usr/bin/arecord", X_OK) != 0)
    {
        Bson::object result = {
            {"ok", false},
            {"error", std::string("找不到录音程序")},
        };
        info.GetReturnValue().Set(result);
        return;
    }
    if (::access("/usr/lib/libspeex.so.1.5.1", R_OK) != 0 && ::access("/usr/lib/libspeex.so.1", R_OK) != 0)
    {
        Bson::object result = {
            {"ok", false},
            {"error", std::string("找不到语音编码库")},
        };
        info.GetReturnValue().Set(result);
        return;
    }
    auto runtime = streamRuntime;
    if (!runtime || runtime->stopping.load())
    {
        Bson::object result = {
            {"ok", false},
            {"error", std::string("模块正在关闭")},
        };
        info.GetReturnValue().Set(result);
        return;
    }
    auto session = std::make_shared<SpeechStreamSession>();
    {
        std::lock_guard<std::mutex> lock(session->mutex);
        session->recording = true;
        session->recognizing = true;
        session->done = false;
        session->partialText.clear();
        session->finalText.clear();
        session->error.clear();
    }
    {
        std::lock_guard<std::mutex> lock(streamMutex);
        if (currentSession)
            currentSession->cancelRequested.store(true);
        currentSession = session;
    }
    {
        std::lock_guard<std::mutex> lock(runtime->mutex);
        runtime->inflight++;
    }
    try
    {
        std::thread([session, runtime, appKey, appSecret]() mutable
        {
            std::string workerError;
            try
            {
                runStreamWorker(session, runtime, appKey, appSecret);
            }
            catch (const std::exception &e)
            {
                workerError = std::string("语音识别失败：") + e.what();
            }
            catch (...)
            {
                workerError = "语音识别失败";
            }
            if (!workerError.empty())
            {
                bool cancelled = session->cancelRequested.load() || runtime->stopping.load();
                std::lock_guard<std::mutex> lock(session->mutex);
                if (!cancelled && session->error.empty())
                    session->error = workerError;
                session->recording = false;
                session->recognizing = false;
                session->done = true;
                if (cancelled)
                {
                    session->partialText.clear();
                    session->finalText.clear();
                    session->error.clear();
                }
            }
            {
                std::lock_guard<std::mutex> lock(runtime->mutex);
                runtime->inflight--;
                if (runtime->inflight == 0)
                    runtime->cv.notify_all();
            }
        }).detach();
    }
    catch (...)
    {
        {
            std::lock_guard<std::mutex> lock(runtime->mutex);
            runtime->inflight--;
            if (runtime->inflight == 0)
                runtime->cv.notify_all();
        }
        {
            std::lock_guard<std::mutex> lock(session->mutex);
            session->recording = false;
            session->recognizing = false;
            session->done = true;
            session->error = "启动录音线程失败";
        }
        {
            std::lock_guard<std::mutex> lock(streamMutex);
            if (currentSession == session)
                currentSession = nullptr;
        }
        Bson::object result = {
            {"ok", false},
            {"error", std::string("启动录音线程失败")},
        };
        info.GetReturnValue().Set(result);
        return;
    }
    info.GetReturnValue().Set(Bson::object{{"ok", true}});
}

void JSSpeech::startStream(JQFunctionInfo &info)
{
    startStreamInternal(info);
}

void JSSpeech::stopStream(JQFunctionInfo &info)
{
    std::shared_ptr<SpeechStreamSession> session;
    {
        std::lock_guard<std::mutex> lock(streamMutex);
        session = currentSession;
    }
    if (session)
        session->stopRequested.store(true);
    info.GetReturnValue().Set(makeStreamState(session));
}

void JSSpeech::cancelStream(JQFunctionInfo &info)
{
    std::shared_ptr<SpeechStreamSession> session;
    {
        std::lock_guard<std::mutex> lock(streamMutex);
        session = currentSession;
    }
    if (session)
    {
        session->stopRequested.store(true);
        session->cancelRequested.store(true);
        pid_t pid = static_cast<pid_t>(session->recordPid.load());
        if (pid > 0)
            ::kill(pid, SIGTERM);
    }
    info.GetReturnValue().Set(makeStreamState(session));
}

void JSSpeech::getStreamState(JQFunctionInfo &info)
{
    std::shared_ptr<SpeechStreamSession> session;
    {
        std::lock_guard<std::mutex> lock(streamMutex);
        session = currentSession;
    }
    info.GetReturnValue().Set(makeStreamState(session));
}

JSValue createSpeech(JQModuleEnv *env)
{
    JQFunctionTemplateRef tpl = JQFunctionTemplate::New(env, "Speech");
    tpl->InstanceTemplate()->setObjectCreator([]()
                                              { return new JSSpeech(); });
    tpl->SetProtoMethodPromise("recognize", &JSSpeech::recognize);
    tpl->SetProtoMethod("startStream", &JSSpeech::startStream);
    tpl->SetProtoMethod("stopStream", &JSSpeech::stopStream);
    tpl->SetProtoMethod("cancelStream", &JSSpeech::cancelStream);
    tpl->SetProtoMethod("getStreamState", &JSSpeech::getStreamState);
    JSSpeech::InitTpl(tpl);
    return tpl->CallConstructor();
}
