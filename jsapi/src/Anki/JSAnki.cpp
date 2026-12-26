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

#include "JSAnki.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dlfcn.h>
#include <functional>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <regex>
#include <sqlite3/sqlite3.h>
#include <stdexcept>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "../DebugLog.hpp"
#include "../nlohmann/json.hpp"

using json = nlohmann::json;

namespace
{
constexpr const char *COLLECTION_PATH = "/userdisk/database/anki_collection.db";
constexpr const char *CONFIG_DB_PATH = "/userdisk/database/langningchen-anki.db";
constexpr const char *DECKS_CACHE_PATH = "/userdisk/database/anki_decks_cache.json";
constexpr const char *REVLOG_CACHE_PATH = "/userdisk/database/anki_revlog_cache.json";

long long epochMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

long long perfElapsedMs(const std::chrono::steady_clock::time_point &start)
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
}

unsigned long long fnv1a(unsigned long long hash, const void *data, size_t len)
{
    const unsigned char *bytes = static_cast<const unsigned char *>(data);
    for (size_t i = 0; i < len; ++i)
    {
        hash ^= bytes[i];
        hash *= 1099511628211ULL;
    }
    return hash;
}

std::string friendlyError(const std::string &raw)
{
    if (raw.empty())
        return "Anki 后端错误";
    if (raw.find("FsrsParamsInvalid") != std::string::npos)
        return "FSRS 参数无效";
    if (raw.find("ProtoError") != std::string::npos)
        return "Anki 后端协议错误";
    if (raw.find("UndoEmpty") != std::string::npos)
        return "没有可撤销的操作";
    if (raw.find("open collection failed") != std::string::npos)
        return "无法打开 Anki 集合数据库";
    if (raw.find("not logged in") != std::string::npos)
        return "尚未登录同步账号";
    if (raw.find("NetworkError") != std::string::npos)
        return "同步网络错误（请检查设备网络连接）";
    if (raw.find("DbError") != std::string::npos)
        return "Anki 数据库错误";
    return raw;
}

std::string trim(const std::string &input)
{
    size_t start = 0;
    size_t end = input.size();
    while (start < end && (input[start] == ' ' || input[start] == '\t' || input[start] == '\r' || input[start] == '\n'))
        ++start;
    while (end > start && (input[end - 1] == ' ' || input[end - 1] == '\t' || input[end - 1] == '\r' || input[end - 1] == '\n'))
        --end;
    return input.substr(start, end - start);
}

// 新版 Anki 的间隔文本会带 Unicode 双向控制字符（如 ⁨30⁩ 分），设备字体
// 没有这些字形，会显示成方块或乱码，这里统一去掉。
std::string stripBidiControls(const std::string &input)
{
    std::string out;
    out.reserve(input.size());
    for (size_t i = 0; i < input.size();)
    {
        const unsigned char *p = reinterpret_cast<const unsigned char *>(input.data() + i);
        size_t remaining = input.size() - i;
        if (remaining >= 3 && p[0] == 0xE2 && p[1] == 0x81 && p[2] >= 0xA6 && p[2] <= 0xA9)
        {
            i += 3;
            continue;
        }
        if (remaining >= 3 && p[0] == 0xE2 && p[1] == 0x80 && p[2] >= 0xAA && p[2] <= 0xAE)
        {
            i += 3;
            continue;
        }
        if (remaining >= 3 && p[0] == 0xE2 && p[1] == 0x80 && (p[2] == 0x8E || p[2] == 0x8F))
        {
            i += 3;
            continue;
        }
        if (remaining >= 2 && p[0] == 0xD8 && p[1] == 0x9C)
        {
            i += 2;
            continue;
        }
        out.push_back(input[i]);
        ++i;
    }
    return out;
}

// ── HTML 转纯文本：旧版 renderCardHtml 的作用 ────────────────────────────
// 设备上没有 WebView，卡片里的 HTML/script/style/audio 都不能直接显示。
// 这里按块级标签换行、剥掉其余标签、解码常见实体，结果交给 <text>。
std::string toLower(std::string s)
{
    for (char &c : s)
    {
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

bool startsWithIgnoreCase(const std::string &text, size_t pos, const std::string &prefix)
{
    if (pos + prefix.size() > text.size())
        return false;
    for (size_t i = 0; i < prefix.size(); ++i)
    {
        char a = text[pos + i];
        char b = prefix[i];
        if (a >= 'A' && a <= 'Z')
            a = static_cast<char>(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z')
            b = static_cast<char>(b - 'A' + 'a');
        if (a != b)
            return false;
    }
    return true;
}

size_t findIgnoreCase(const std::string &text, const std::string &needle, size_t from)
{
    if (needle.empty() || from >= text.size())
        return std::string::npos;
    for (size_t i = from; i + needle.size() <= text.size(); ++i)
    {
        if (startsWithIgnoreCase(text, i, needle))
            return i;
    }
    return std::string::npos;
}

void appendUtf8(std::string &out, uint32_t cp)
{
    if (cp == 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
        return;
    if (cp < 0x80)
        out.push_back(static_cast<char>(cp));
    else if (cp < 0x800)
    {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
    else if (cp < 0x10000)
    {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
    else
    {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

std::string decodeEntities(const std::string &input)
{
    std::string out;
    out.reserve(input.size());
    for (size_t i = 0; i < input.size();)
    {
        if (input[i] != '&')
        {
            out.push_back(input[i++]);
            continue;
        }
        size_t semi = input.find(';', i + 1);
        if (semi == std::string::npos || semi - i > 12)
        {
            out.push_back(input[i++]);
            continue;
        }
        std::string name = input.substr(i + 1, semi - i - 1);
        bool handled = true;
        if (name == "nbsp")
            out += ' ';
        else if (name == "amp")
            out += '&';
        else if (name == "lt")
            out += '<';
        else if (name == "gt")
            out += '>';
        else if (name == "quot")
            out += '"';
        else if (name == "apos" || name == "#39")
            out += '\'';
        else if (!name.empty() && name[0] == '#')
        {
            uint32_t cp = 0;
            bool ok = false;
            if (name.size() > 2 && (name[1] == 'x' || name[1] == 'X'))
            {
                char *end = nullptr;
                cp = static_cast<uint32_t>(std::strtoul(name.c_str() + 2, &end, 16));
                ok = end && *end == '\0';
            }
            else
            {
                char *end = nullptr;
                cp = static_cast<uint32_t>(std::strtoul(name.c_str() + 1, &end, 10));
                ok = end && *end == '\0';
            }
            if (ok)
                appendUtf8(out, cp);
            else
                handled = false;
        }
        else
            handled = false;
        if (handled)
            i = semi + 1;
        else
            out.push_back(input[i++]);
    }
    return out;
}

std::string htmlToText(const std::string &html)
{
    std::string out;
    out.reserve(html.size());
    size_t i = 0;
    while (i < html.size())
    {
        if (html[i] != '<')
        {
            out.push_back(html[i++]);
            continue;
        }
        {
            char next = i + 1 < html.size() ? html[i + 1] : '\0';
            bool tagStart = (next >= 'a' && next <= 'z') || (next >= 'A' && next <= 'Z') || next == '/' || next == '!' || next == '?';
            if (!tagStart)
            {
                out.push_back(html[i++]);
                continue;
            }
        }
        if (startsWithIgnoreCase(html, i, "<!--"))
        {
            size_t end = html.find("-->", i + 4);
            i = end == std::string::npos ? html.size() : end + 3;
            continue;
        }
        size_t close = html.find('>', i + 1);
        if (close == std::string::npos)
        {
            out.append(html, i, std::string::npos);
            break;
        }
        std::string inner = html.substr(i + 1, close - i - 1);
        size_t p = 0;
        bool closing = false;
        while (p < inner.size() && (inner[p] == ' ' || inner[p] == '\t' || inner[p] == '\r' || inner[p] == '\n'))
            ++p;
        if (p < inner.size() && inner[p] == '/')
        {
            closing = true;
            ++p;
        }
        size_t nameStart = p;
        while (p < inner.size() && ((inner[p] >= 'a' && inner[p] <= 'z') || (inner[p] >= 'A' && inner[p] <= 'Z') || (inner[p] >= '0' && inner[p] <= '9')))
            ++p;
        std::string name = toLower(inner.substr(nameStart, p - nameStart));

        if (!closing && (name == "style" || name == "script" || name == "audio" || name == "head"))
        {
            std::string closingTag = "</" + name;
            size_t end = findIgnoreCase(html, closingTag, close + 1);
            if (end == std::string::npos)
            {
                if (name == "audio")
                {
                    i = close + 1;
                    continue;
                }
                i = html.size();
                break;
            }
            size_t endClose = html.find('>', end);
            i = endClose == std::string::npos ? html.size() : endClose + 1;
            continue;
        }

        if (name == "br")
            out += '\n';
        else if (name == "hr")
            out += "\n--------\n";
        else if (name == "p" || name == "div" || name == "li" || name == "tr" || name == "section" ||
                 name == "article" || name == "h1" || name == "h2" || name == "h3" || name == "h4" ||
                 name == "h5" || name == "h6" || name == "table" || name == "ul" || name == "ol")
            out += '\n';
        else if (name == "td" || name == "th")
            out += ' ';
        // img 等媒体标签在纯文本里直接丢弃；卡片里的图片无法在设备上显示。
        i = close + 1;
    }

    std::string decoded = decodeEntities(out);
    std::string normalized;
    normalized.reserve(decoded.size());
    std::string line;
    int blank = 0;
    auto flushLine = [&]()
    {
        std::string t = trim(line);
        line.clear();
        if (t.empty())
        {
            ++blank;
            if (blank <= 1 && !normalized.empty())
                normalized += '\n';
            return;
        }
        blank = 0;
        normalized += t;
        normalized += '\n';
    };
    for (char c : decoded)
    {
        if (c == '\n')
            flushLine();
        else if (c != '\r')
            line.push_back(c);
    }
    flushLine();
    while (!normalized.empty() && normalized.back() == '\n')
        normalized.pop_back();
    return normalized;
}

// ── 老配置库 ─────────────────────────────────────────────────────────────
// 旧版把设置/同步凭据放在 /userdisk/database/langningchen-anki.db 的 config 表。
// 新后端（libanki）管理真正的集合 /userdisk/database/anki_collection.db。
void ensureConfigTable(sqlite3 *db)
{
    sqlite3_exec(db,
                 "CREATE TABLE IF NOT EXISTS config (key TEXT, value TEXT);"
                 "CREATE TABLE IF NOT EXISTS review_state (cardId INTEGER, fsrsStability REAL, fsrsDifficulty REAL, lastReview INTEGER, nextDue INTEGER, reps INTEGER, lapses INTEGER);",
                 nullptr, nullptr, nullptr);
}

std::mutex configCacheMutex;
bool configCacheLoaded = false;
std::map<std::string, std::string> configCache;

void loadConfigCacheLocked()
{
    if (configCacheLoaded)
        return;
    configCacheLoaded = true;
    sqlite3 *db = nullptr;
    if (sqlite3_open_v2(CONFIG_DB_PATH, &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr) != SQLITE_OK)
    {
        if (db)
            sqlite3_close(db);
        return;
    }
    sqlite3_busy_timeout(db, 2000);
    ensureConfigTable(db);
    sqlite3_stmt *stmt = nullptr;
    if (sqlite3_prepare_v2(db, "SELECT key, value FROM config", -1, &stmt, nullptr) == SQLITE_OK)
    {
        while (sqlite3_step(stmt) == SQLITE_ROW)
        {
            const unsigned char *k = sqlite3_column_text(stmt, 0);
            const unsigned char *v = sqlite3_column_text(stmt, 1);
            if (k && v)
                configCache[reinterpret_cast<const char *>(k)] = reinterpret_cast<const char *>(v);
        }
        sqlite3_finalize(stmt);
    }
    sqlite3_close(db);
}

// 配置库很小、读多写少（isLoggedIn / hasUnsyncedReviews / 设置页每次打开都要读）。
// 一次全量读进内存，写入时同步落库并更新缓存，避免每次读都 open/close SQLite。
std::string configGet(const std::string &key, const std::string &fallback)
{
    std::lock_guard<std::mutex> lock(configCacheMutex);
    loadConfigCacheLocked();
    auto it = configCache.find(key);
    return it != configCache.end() ? it->second : fallback;
}

void configSet(const std::string &key, const std::string &value)
{
    std::lock_guard<std::mutex> lock(configCacheMutex);
    loadConfigCacheLocked();
    sqlite3 *db = nullptr;
    if (sqlite3_open_v2(CONFIG_DB_PATH, &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr) != SQLITE_OK)
    {
        if (db)
            sqlite3_close(db);
        configCache[key] = value;
        return;
    }
    sqlite3_busy_timeout(db, 2000);
    ensureConfigTable(db);
    sqlite3_stmt *stmt = nullptr;
    sqlite3_exec(db, "BEGIN IMMEDIATE", nullptr, nullptr, nullptr);
    if (sqlite3_prepare_v2(db, "DELETE FROM config WHERE key=?", -1, &stmt, nullptr) == SQLITE_OK)
    {
        sqlite3_bind_text(stmt, 1, key.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_step(stmt);
        sqlite3_finalize(stmt);
    }
    if (sqlite3_prepare_v2(db, "INSERT INTO config (key, value) VALUES (?, ?)", -1, &stmt, nullptr) == SQLITE_OK)
    {
        sqlite3_bind_text(stmt, 1, key.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, value.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_step(stmt);
        sqlite3_finalize(stmt);
    }
    sqlite3_exec(db, "COMMIT", nullptr, nullptr, nullptr);
    sqlite3_close(db);
    configCache[key] = value;
}

// ── protobuf 小工具：只做 wire 层字段替换，不依赖 .proto ──────────────────
bool readVarint(const std::string &data, size_t &pos, uint64_t &value)
{
    value = 0;
    int shift = 0;
    while (pos < data.size())
    {
        uint8_t b = static_cast<uint8_t>(data[pos++]);
        value |= static_cast<uint64_t>(b & 0x7F) << shift;
        if (!(b & 0x80))
            return true;
        shift += 7;
        if (shift > 63)
            return false;
    }
    return false;
}

void appendVarint(std::string &out, uint64_t value)
{
    while (value >= 0x80)
    {
        out.push_back(static_cast<char>((value & 0x7F) | 0x80));
        value >>= 7;
    }
    out.push_back(static_cast<char>(value));
}

struct ProtoField
{
    uint32_t number = 0;
    uint32_t wire = 0;
    std::string raw;    // 完整字段（含 tag）
    std::string payload; // wire type 2 的内容
    size_t payloadLen = 0;
    uint64_t varint = 0;
};

bool parseProtoFields(const std::string &data, std::vector<ProtoField> &out)
{
    size_t pos = 0;
    while (pos < data.size())
    {
        size_t start = pos;
        uint64_t key = 0;
        if (!readVarint(data, pos, key))
            return false;
        ProtoField f;
        f.number = static_cast<uint32_t>(key >> 3);
        f.wire = static_cast<uint32_t>(key & 7);
        if (f.wire == 0)
        {
            uint64_t v = 0;
            if (!readVarint(data, pos, v))
                return false;
            f.varint = v;
        }
        else if (f.wire == 2)
        {
            uint64_t len = 0;
            if (!readVarint(data, pos, len) || pos + len > data.size())
                return false;
            f.payloadLen = static_cast<size_t>(len);
            f.payload.assign(data, pos, f.payloadLen);
            pos += f.payloadLen;
        }
        else if (f.wire == 5)
        {
            if (pos + 4 > data.size())
                return false;
            f.payload.assign(data, pos, 4);
            pos += 4;
        }
        else if (f.wire == 1)
        {
            if (pos + 8 > data.size())
                return false;
            f.payload.assign(data, pos, 8);
            pos += 8;
        }
        else
            return false;
        f.raw.assign(data, start, pos - start);
        out.push_back(std::move(f));
    }
    return true;
}

std::string encodeFloatField(uint32_t number, float value)
{
    std::string out;
    appendVarint(out, (static_cast<uint64_t>(number) << 3) | 5);
    uint32_t bits = 0;
    std::memcpy(&bits, &value, 4);
    out.push_back(static_cast<char>(bits & 0xFF));
    out.push_back(static_cast<char>((bits >> 8) & 0xFF));
    out.push_back(static_cast<char>((bits >> 16) & 0xFF));
    out.push_back(static_cast<char>((bits >> 24) & 0xFF));
    return out;
}

std::string encodeVarintField(uint32_t number, uint64_t value)
{
    std::string out;
    appendVarint(out, (static_cast<uint64_t>(number) << 3) | 0);
    appendVarint(out, value);
    return out;
}

std::string encodeBytesField(uint32_t number, const std::string &payload)
{
    std::string out;
    appendVarint(out, (static_cast<uint64_t>(number) << 3) | 2);
    appendVarint(out, payload.size());
    out += payload;
    return out;
}

std::string encodePackedFloatField(uint32_t number, const std::vector<float> &values)
{
    std::string payload;
    for (float value : values)
    {
        uint32_t bits = 0;
        std::memcpy(&bits, &value, 4);
        payload.push_back(static_cast<char>(bits & 0xFF));
        payload.push_back(static_cast<char>((bits >> 8) & 0xFF));
        payload.push_back(static_cast<char>((bits >> 16) & 0xFF));
        payload.push_back(static_cast<char>((bits >> 24) & 0xFF));
    }
    std::string out;
    appendVarint(out, (static_cast<uint64_t>(number) << 3) | 2);
    appendVarint(out, payload.size());
    out += payload;
    return out;
}

std::vector<float> decodePackedFloats(const std::string &payload)
{
    std::vector<float> out;
    for (size_t i = 0; i + 4 <= payload.size(); i += 4)
    {
        uint32_t bits = static_cast<uint8_t>(payload[i]) |
                        (static_cast<uint32_t>(static_cast<uint8_t>(payload[i + 1])) << 8) |
                        (static_cast<uint32_t>(static_cast<uint8_t>(payload[i + 2])) << 16) |
                        (static_cast<uint32_t>(static_cast<uint8_t>(payload[i + 3])) << 24);
        float f = 0;
        std::memcpy(&f, &bits, 4);
        out.push_back(f);
    }
    return out;
}

float decodeFloat(const std::string &payload)
{
    if (payload.size() != 4)
        return 0;
    uint32_t bits = static_cast<uint8_t>(payload[0]) |
                    (static_cast<uint32_t>(static_cast<uint8_t>(payload[1])) << 8) |
                    (static_cast<uint32_t>(static_cast<uint8_t>(payload[2])) << 16) |
                    (static_cast<uint32_t>(static_cast<uint8_t>(payload[3])) << 24);
    float f = 0;
    std::memcpy(&f, &bits, 4);
    return f;
}

std::string formatSteps(const std::vector<float> &steps)
{
    std::string out;
    for (size_t i = 0; i < steps.size(); ++i)
    {
        if (i)
            out += ' ';
        char buf[32];
        double v = steps[i];
        if (std::fabs(v - std::round(v)) < 1e-4)
            std::snprintf(buf, sizeof(buf), "%.0f", v);
        else
            std::snprintf(buf, sizeof(buf), "%.2f", v);
        out += buf;
    }
    return out;
}

std::vector<float> parseSteps(const std::string &raw)
{
    std::vector<float> out;
    const char *p = raw.c_str();
    while (*p)
    {
        if (*p == ' ' || *p == '\t' || *p == ',' || *p == ';' || *p == '\n')
        {
            ++p;
            continue;
        }
        char *end = nullptr;
        double value = std::strtod(p, &end);
        if (end == p)
        {
            ++p;
            continue;
        }
        p = end;
        while (*p == ' ')
            ++p;
        if (*p == 'm' || *p == 'M')
            ++p;
        else if (*p == 'h' || *p == 'H')
            value *= 60;
        else if (*p == 'd' || *p == 'D')
            value *= 1440;
        if (value > 0)
            out.push_back(static_cast<float>(value));
    }
    return out;
}

std::string sqlQuote(const std::string &value)
{
    std::string out;
    out.reserve(value.size() + 2);
    out.push_back('\'');
    for (char c : value)
    {
        if (c == '\'')
            out += "''";
        else
            out.push_back(c);
    }
    out.push_back('\'');
    return out;
}

std::string sqlLikePattern(const std::string &pattern)
{
    std::string out;
    for (char c : pattern)
    {
        if (c == '*')
            out.push_back('%');
        else if (c == '%' || c == '_' || c == '\\')
        {
            out.push_back('\\');
            out.push_back(c);
        }
        else
            out.push_back(c);
    }
    return out;
}

std::string deckSearchName(const std::string &pattern)
{
    std::string out;
    for (size_t i = 0; i < pattern.size(); ++i)
    {
        if (pattern[i] == ':' && i + 1 < pattern.size() && pattern[i + 1] == ':')
        {
            out.push_back('\x1f');
            ++i;
        }
        else
            out.push_back(pattern[i]);
    }
    return out;
}

int unicaseCompare(void *, int len1, const void *data1, int len2, const void *data2)
{
    const unsigned char *a = static_cast<const unsigned char *>(data1);
    const unsigned char *b = static_cast<const unsigned char *>(data2);
    int i = 0;
    int j = 0;
    while (i < len1 && j < len2)
    {
        unsigned char ca = a[i];
        unsigned char cb = b[j];
        if (ca >= 'A' && ca <= 'Z')
            ca = static_cast<unsigned char>(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z')
            cb = static_cast<unsigned char>(cb - 'A' + 'a');
        if (ca != cb)
            return ca < cb ? -1 : 1;
        ++i;
        ++j;
    }
    if (i < len1)
        return 1;
    if (j < len2)
        return -1;
    return 0;
}

void registerUnicaseCollation(sqlite3 *db)
{
    sqlite3_create_collation(db, "unicase", SQLITE_UTF8, nullptr, unicaseCompare);
}

std::string sqliteTextArg(sqlite3_value *value)
{
    const unsigned char *text = sqlite3_value_text(value);
    int bytes = sqlite3_value_bytes(value);
    if (!text || bytes <= 0)
        return std::string();
    return std::string(reinterpret_cast<const char *>(text), static_cast<size_t>(bytes));
}

uint32_t saturatingSubU32(uint32_t a, uint32_t b)
{
    return a > b ? a - b : 0;
}

// 官方 Anki 的搜索 SQL 依赖这几个自定义 SQLite 函数；这里按相同语义注册到
// 我们自己的只读/读写连接上，筛选条件里的 prop:s / prop:d / prop:r / prop:cdn /
// prop:cds / has-cd / 字段搜索才能直接复用同一套 SQL。
void extractCustomDataFunc(sqlite3_context *ctx, int argc, sqlite3_value **argv)
{
    if (argc != 2 || sqlite3_value_type(argv[0]) == SQLITE_NULL || sqlite3_value_type(argv[1]) == SQLITE_NULL)
    {
        sqlite3_result_null(ctx);
        return;
    }
    std::string dataText = sqliteTextArg(argv[0]);
    std::string key = sqliteTextArg(argv[1]);
    if (dataText.empty() || key.empty())
    {
        sqlite3_result_null(ctx);
        return;
    }
    json data = json::parse(dataText, nullptr, false);
    if (data.is_discarded() || !data.is_object() || !data.contains("cd"))
    {
        sqlite3_result_null(ctx);
        return;
    }
    json custom = data["cd"];
    if (custom.is_string())
    {
        json parsed = json::parse(custom.get<std::string>(), nullptr, false);
        if (parsed.is_discarded() || !parsed.is_object())
        {
            sqlite3_result_null(ctx);
            return;
        }
        custom = parsed;
    }
    if (!custom.is_object())
    {
        sqlite3_result_null(ctx);
        return;
    }
    auto it = custom.find(key);
    if (it == custom.end())
    {
        sqlite3_result_null(ctx);
        return;
    }
    std::string out = it->is_string() ? it->get<std::string>() : it->dump();
    sqlite3_result_text(ctx, out.c_str(), static_cast<int>(out.size()), SQLITE_TRANSIENT);
}

void extractFsrsVariableFunc(sqlite3_context *ctx, int argc, sqlite3_value **argv)
{
    if (argc != 2 || sqlite3_value_type(argv[0]) == SQLITE_NULL || sqlite3_value_type(argv[1]) == SQLITE_NULL)
    {
        sqlite3_result_null(ctx);
        return;
    }
    std::string dataText = sqliteTextArg(argv[0]);
    std::string key = sqliteTextArg(argv[1]);
    if (dataText.empty() || key.empty())
    {
        sqlite3_result_null(ctx);
        return;
    }
    json data = json::parse(dataText, nullptr, false);
    if (data.is_discarded() || !data.is_object() || !data.contains(key) || !data[key].is_number())
    {
        sqlite3_result_null(ctx);
        return;
    }
    sqlite3_result_double(ctx, data[key].get<double>());
}

// 与 Anki rslib/src/storage/sqlite.rs 的 extract_fsrs_retrievability 保持一致。
void extractFsrsRetrievabilityFunc(sqlite3_context *ctx, int argc, sqlite3_value **argv)
{
    if (argc != 6)
    {
        sqlite3_result_null(ctx);
        return;
    }
    for (int i = 0; i < 6; ++i)
    {
        if (sqlite3_value_type(argv[i]) == SQLITE_NULL)
        {
            sqlite3_result_null(ctx);
            return;
        }
    }
    std::string dataText = sqliteTextArg(argv[0]);
    if (dataText.empty())
    {
        sqlite3_result_null(ctx);
        return;
    }
    long long due = sqlite3_value_int64(argv[1]);
    long long ivl = sqlite3_value_int64(argv[2]);
    long long today = sqlite3_value_int64(argv[3]);
    long long now = sqlite3_value_int64(argv[5]);
    json data = json::parse(dataText, nullptr, false);
    if (data.is_discarded() || !data.is_object())
    {
        sqlite3_result_null(ctx);
        return;
    }
    uint32_t nowU = static_cast<uint32_t>(now);
    uint32_t secondsElapsed = 0;
    if (data.contains("lrt") && data["lrt"].is_number())
    {
        uint32_t lastReview = static_cast<uint32_t>(static_cast<long long>(data["lrt"].get<double>()));
        secondsElapsed = saturatingSubU32(nowU, lastReview);
    }
    else if (due > 365000)
    {
        uint32_t lastReview = saturatingSubU32(static_cast<uint32_t>(due), static_cast<uint32_t>(ivl));
        secondsElapsed = saturatingSubU32(nowU, lastReview);
    }
    else
    {
        uint32_t reviewDay = saturatingSubU32(static_cast<uint32_t>(due), static_cast<uint32_t>(ivl));
        secondsElapsed = saturatingSubU32(static_cast<uint32_t>(today), reviewDay) * 86400u;
    }
    if (!data.contains("s") || !data["s"].is_number())
    {
        sqlite3_result_null(ctx);
        return;
    }
    double stability = data["s"].get<double>();
    if (!(stability > 0))
    {
        sqlite3_result_null(ctx);
        return;
    }
    double decay = 0.5;
    if (data.contains("decay") && data["decay"].is_number())
        decay = data["decay"].get<double>();
    if (!(decay > 0))
        decay = 0.5;
    double factor = std::pow(0.9, 1.0 / -decay) - 1.0;
    double daysElapsed = static_cast<double>(secondsElapsed) / 86400.0;
    double retrievability = std::pow(daysElapsed / stability * factor + 1.0, -decay);
    sqlite3_result_double(ctx, retrievability);
}

void fieldAtFunc(sqlite3_context *ctx, int argc, sqlite3_value **argv)
{
    if (argc != 2 || sqlite3_value_type(argv[0]) == SQLITE_NULL || sqlite3_value_type(argv[1]) == SQLITE_NULL)
    {
        sqlite3_result_null(ctx);
        return;
    }
    std::string flds = sqliteTextArg(argv[0]);
    long long ord = sqlite3_value_int64(argv[1]);
    if (ord < 0)
    {
        sqlite3_result_null(ctx);
        return;
    }
    size_t start = 0;
    long long index = 0;
    for (size_t i = 0; i <= flds.size(); ++i)
    {
        if (i == flds.size() || flds[i] == '\x1f')
        {
            if (index == ord)
            {
                std::string value = flds.substr(start, i - start);
                sqlite3_result_text(ctx, value.c_str(), static_cast<int>(value.size()), SQLITE_TRANSIENT);
                return;
            }
            ++index;
            start = i + 1;
        }
    }
    sqlite3_result_null(ctx);
}

void regexpFunc(sqlite3_context *ctx, int argc, sqlite3_value **argv)
{
    if (argc != 2 || sqlite3_value_type(argv[0]) == SQLITE_NULL || sqlite3_value_type(argv[1]) == SQLITE_NULL)
    {
        sqlite3_result_int(ctx, 0);
        return;
    }
    std::string pattern = sqliteTextArg(argv[0]);
    std::string text = sqliteTextArg(argv[1]);
    try
    {
        std::regex re(pattern, std::regex::ECMAScript | std::regex::icase);
        sqlite3_result_int(ctx, std::regex_search(text, re) ? 1 : 0);
    }
    catch (const std::regex_error &)
    {
        sqlite3_result_int(ctx, 0);
    }
}

void registerAnkiSqlFunctions(sqlite3 *db)
{
    sqlite3_create_function_v2(db, "extract_custom_data", 2, SQLITE_UTF8 | SQLITE_DETERMINISTIC, nullptr, extractCustomDataFunc, nullptr, nullptr, nullptr);
    sqlite3_create_function_v2(db, "extract_fsrs_variable", 2, SQLITE_UTF8 | SQLITE_DETERMINISTIC, nullptr, extractFsrsVariableFunc, nullptr, nullptr, nullptr);
    sqlite3_create_function_v2(db, "extract_fsrs_retrievability", 6, SQLITE_UTF8 | SQLITE_DETERMINISTIC, nullptr, extractFsrsRetrievabilityFunc, nullptr, nullptr, nullptr);
    sqlite3_create_function_v2(db, "field_at", 2, SQLITE_UTF8 | SQLITE_DETERMINISTIC, nullptr, fieldAtFunc, nullptr, nullptr, nullptr);
    sqlite3_create_function_v2(db, "regexp", 2, SQLITE_UTF8, nullptr, regexpFunc, nullptr, nullptr, nullptr);
}

int readConfigIntValue(sqlite3 *db, const char *key, int fallback)
{
    int result = fallback;
    sqlite3_stmt *stmt = nullptr;
    if (sqlite3_prepare_v2(db, "SELECT val FROM config WHERE key=?", -1, &stmt, nullptr) == SQLITE_OK)
    {
        sqlite3_bind_text(stmt, 1, key, -1, SQLITE_TRANSIENT);
        if (sqlite3_step(stmt) == SQLITE_ROW)
        {
            std::string text = sqliteTextArg(sqlite3_column_value(stmt, 0));
            if (!text.empty())
            {
                char *end = nullptr;
                long long value = std::strtoll(text.c_str(), &end, 10);
                if (end != text.c_str())
                    result = static_cast<int>(value);
            }
        }
        sqlite3_finalize(stmt);
    }
    return result;
}

long long computeNextDayAt(long long nowSecs, int rolloverHour)
{
    std::time_t now = static_cast<std::time_t>(nowSecs);
    struct tm local;
    std::memset(&local, 0, sizeof(local));
    localtime_r(&now, &local);
    struct tm rollover = local;
    rollover.tm_hour = ((rolloverHour % 24) + 24) % 24;
    rollover.tm_min = 0;
    rollover.tm_sec = 0;
    std::time_t candidate = std::mktime(&rollover);
    if (candidate <= now)
        candidate += 86400;
    return static_cast<long long>(candidate);
}

struct FilteredTermConfig
{
    std::string search;
    long long limit = 0;
    int order = 0;
};

struct FilteredDeckConfig
{
    bool reschedule = false;
    std::vector<FilteredTermConfig> terms;
};

bool parseFilteredDeckKind(const std::string &kindBlob, FilteredDeckConfig &config)
{
    std::vector<ProtoField> outer;
    if (!parseProtoFields(kindBlob, outer))
        return false;
    config = FilteredDeckConfig{};
    bool found = false;
    for (const auto &f : outer)
    {
        if (f.number != 2 || f.wire != 2)
            continue;
        found = true;
        std::vector<ProtoField> inner;
        if (!parseProtoFields(f.payload, inner))
            return false;
        for (const auto &g : inner)
        {
            if (g.number == 1 && g.wire == 0)
                config.reschedule = g.varint != 0;
            else if (g.number == 2 && g.wire == 2)
            {
                FilteredTermConfig term;
                std::vector<ProtoField> tf;
                if (parseProtoFields(g.payload, tf))
                {
                    for (const auto &h : tf)
                    {
                        if (h.number == 1 && h.wire == 2)
                            term.search = h.payload;
                        else if (h.number == 2 && h.wire == 0)
                            term.limit = static_cast<long long>(h.varint);
                        else if (h.number == 3 && h.wire == 0)
                            term.order = static_cast<int>(h.varint);
                    }
                }
                config.terms.push_back(std::move(term));
            }
        }
    }
    return found;
}

bool buildSearchCondition(sqlite3 *db, const std::string &search, int today, long long nowSecs, long long nextDayAt, int learnAheadSecs, std::string &condition, std::string &error)
{
    std::vector<std::string> tokens;
    std::string current;
    bool inQuote = false;
    bool hasToken = false;
    for (char c : search)
    {
        if (c == '"')
        {
            inQuote = !inQuote;
            hasToken = true;
            continue;
        }
        if (!inQuote && (c == '(' || c == ')'))
        {
            if (hasToken && !current.empty())
                tokens.push_back(current);
            current.clear();
            hasToken = false;
            tokens.emplace_back(1, c);
            continue;
        }
        if (!inQuote && (c == ' ' || c == '\t' || c == '\r' || c == '\n'))
        {
            if (hasToken && !current.empty())
                tokens.push_back(current);
            current.clear();
            hasToken = false;
            continue;
        }
        current.push_back(c);
        hasToken = true;
    }
    if (hasToken && !current.empty())
        tokens.push_back(current);

    auto parseInt = [](const std::string &text, long long &value, bool allowNegative) -> bool
    {
        if (text.empty())
            return false;
        char *end = nullptr;
        long long parsed = std::strtoll(text.c_str(), &end, 10);
        if (end == text.c_str() || *end != '\0')
            return false;
        if (!allowNegative && parsed < 0)
            return false;
        value = parsed;
        return true;
    };
    auto parseDouble = [](const std::string &text, double &value) -> bool
    {
        if (text.empty())
            return false;
        char *end = nullptr;
        double parsed = std::strtod(text.c_str(), &end);
        if (end == text.c_str() || *end != '\0' || !std::isfinite(parsed))
            return false;
        value = parsed;
        return true;
    };
    auto formatDouble = [](double value) -> std::string
    {
        char buffer[64];
        std::snprintf(buffer, sizeof(buffer), "%.10g", value);
        return std::string(buffer);
    };
    auto writeRated = [&](const std::string &op, long long days, int easeMode) -> std::string
    {
        long long targetMs = (nextDayAt + 86400LL * days) * 1000LL;
        long long beforeMs = (nextDayAt + 86400LL * (days - 1)) * 1000LL;
        std::string sql = "c.id IN (SELECT cid FROM revlog WHERE id ";
        if (op == ">")
            sql += ">= " + std::to_string(targetMs);
        else if (op == ">=")
            sql += ">= " + std::to_string(beforeMs);
        else if (op == "<")
            sql += "< " + std::to_string(beforeMs);
        else if (op == "<=")
            sql += "< " + std::to_string(targetMs);
        else if (op == "=")
            sql += "BETWEEN " + std::to_string(beforeMs) + " AND " + std::to_string(targetMs - 1);
        else
            sql += "NOT BETWEEN " + std::to_string(beforeMs) + " AND " + std::to_string(targetMs - 1);
        if (easeMode < 0)
            sql += " AND ease > 0";
        else
            sql += " AND ease = " + std::to_string(easeMode);
        sql += ")";
        return sql;
    };

    auto buildProp = [&](const std::string &propText, std::string &outSql, std::string &errText) -> bool
    {
        size_t opPos = std::string::npos;
        std::string op;
        const char *candidates[] = {"<=", ">=", "!=", "=", "<", ">"};
        for (const char *candidate : candidates)
        {
            size_t p = propText.find(candidate);
            if (p != std::string::npos && (opPos == std::string::npos || p < opPos))
            {
                opPos = p;
                op = candidate;
            }
        }
        if (opPos == std::string::npos)
        {
            errText = "prop 条件缺少比较符号: prop:" + propText;
            return false;
        }
        std::string propRaw = propText.substr(0, opPos);
        std::string prop = toLower(propRaw);
        std::string value = propText.substr(opPos + op.size());
        std::string dueExpr = "(CASE WHEN c.odue != 0 THEN c.odue ELSE c.due END)";
        long long intValue = 0;
        double doubleValue = 0;
        if (prop == "due")
        {
            if (!parseInt(value, intValue, true))
            {
                errText = "prop:due 的数值无效: " + value;
                return false;
            }
            long long dayThreshold = static_cast<long long>(today) + intValue;
            outSql = "((c.queue IN (2, 3) AND " + dueExpr + " " + op + " " + std::to_string(dayThreshold) +
                     ") OR (c.queue IN (1, 4) AND ((" + dueExpr + " - " + std::to_string(nextDayAt) + ") / 86400) " + op + " " + std::to_string(intValue) + "))";
            return true;
        }
        if (prop == "pos")
        {
            if (!parseInt(value, intValue, false))
            {
                errText = "prop:pos 的数值无效: " + value;
                return false;
            }
            outSql = "(c.type = 0 AND " + dueExpr + " " + op + " " + std::to_string(intValue) + ")";
            return true;
        }
        if (prop == "ivl" || prop == "reps" || prop == "lapses")
        {
            if (!parseInt(value, intValue, false))
            {
                errText = "prop:" + prop + " 的数值无效: " + value;
                return false;
            }
            outSql = "c." + prop + " " + op + " " + std::to_string(intValue);
            return true;
        }
        if (prop == "ease")
        {
            if (!parseDouble(value, doubleValue))
            {
                errText = "prop:ease 的数值无效: " + value;
                return false;
            }
            long long factorValue = static_cast<long long>(doubleValue * 1000.0);
            outSql = "c.factor " + op + " " + std::to_string(factorValue);
            return true;
        }
        if (prop == "rated" || prop == "resched")
        {
            std::string daysPart = value;
            std::string easePart;
            int easeMode = 0;
            if (prop == "rated")
            {
                easeMode = -1;
                size_t colon = value.find(':');
                if (colon != std::string::npos)
                {
                    daysPart = value.substr(0, colon);
                    easePart = value.substr(colon + 1);
                    long long easeValue = 0;
                    if (!parseInt(easePart, easeValue, false) || easeValue < 1 || easeValue > 4)
                    {
                        errText = "prop:rated 的评分无效: " + value;
                        return false;
                    }
                    easeMode = static_cast<int>(easeValue);
                }
            }
            if (!parseInt(daysPart, intValue, true))
            {
                errText = "prop:" + prop + " 的天数无效: " + value;
                return false;
            }
            outSql = writeRated(op, intValue, easeMode);
            return true;
        }
        if (prop == "s" || prop == "d" || prop == "r")
        {
            if (!parseDouble(value, doubleValue))
            {
                errText = "prop:" + prop + " 的数值无效: " + value;
                return false;
            }
            if (prop == "s")
            {
                outSql = "extract_fsrs_variable(c.data, 's') " + op + " " + formatDouble(doubleValue);
                return true;
            }
            if (prop == "d")
            {
                double converted = doubleValue * 9.0 + 1.0;
                outSql = "extract_fsrs_variable(c.data, 'd') " + op + " " + formatDouble(converted);
                return true;
            }
            outSql = "(CASE WHEN c.type = 0 THEN 0 ELSE (extract_fsrs_retrievability(c.data, " + dueExpr + ", c.ivl, " +
                     std::to_string(today) + ", " + std::to_string(nextDayAt) + ", " + std::to_string(nowSecs) + ") " + op + " " +
                     formatDouble(doubleValue) + ") END)";
            return true;
        }
        if (prop.rfind("cdn:", 0) == 0 || prop.rfind("cds:", 0) == 0)
        {
            std::string dataKey = propRaw.substr(4);
            if (dataKey.empty())
            {
                errText = "prop:cdn/cds 缺少键名: " + propText;
                return false;
            }
            if (prop.rfind("cdn:", 0) == 0)
            {
                if (!parseDouble(value, doubleValue))
                {
                    errText = "prop:cdn 的数值无效: " + value;
                    return false;
                }
                outSql = "CAST(extract_custom_data(c.data, " + sqlQuote(dataKey) + ") AS REAL) " + op + " " + formatDouble(doubleValue);
            }
            else
                outSql = "extract_custom_data(c.data, " + sqlQuote(dataKey) + ") " + op + " " + sqlQuote(value);
            return true;
        }
        errText = "不支持的 prop 属性: prop:" + propRaw;
        return false;
    };

    auto buildTerm = [&](const std::string &token, std::string &out, std::string &err) -> bool
    {
        if (token.empty())
        {
            err = "搜索条件为空";
            return false;
        }
        size_t colon = token.find(':');
        if (colon == std::string::npos)
        {
            std::string like = sqlLikePattern(token);
            out = "EXISTS (SELECT 1 FROM notes n WHERE n.id = c.nid AND n.flds LIKE " + sqlQuote("%" + like + "%") + " ESCAPE '\\')";
            return true;
        }
        std::string key = toLower(token.substr(0, colon));
        std::string value = token.substr(colon + 1);
        std::string lowerValue = toLower(value);
        if (key == "re")
        {
            out = "EXISTS (SELECT 1 FROM notes n WHERE n.id = c.nid AND (n.flds REGEXP " + sqlQuote(value) +
                  " OR CAST(n.sfld AS TEXT) REGEXP " + sqlQuote(value) + "))";
            return true;
        }
        if (key == "nc" || key == "sc" || key == "w" || key == "dupe")
        {
            err = "暂不支持筛选条件: " + token;
            return false;
        }
        if (key == "is")
        {
            if (lowerValue == "new")
                out = "c.type = 0";
            else if (lowerValue == "learn")
                out = "c.type IN (1, 3)";
            else if (lowerValue == "review")
                out = "c.type IN (2, 3)";
            else if (lowerValue == "due")
                out = "((c.queue IN (2, 3) AND c.due <= " + std::to_string(today) + ") OR (c.queue IN (1, 4) AND c.due <= " +
                      std::to_string(nowSecs + learnAheadSecs) + "))";
            else if (lowerValue == "suspended")
                out = "c.queue = -1";
            else if (lowerValue == "buried")
                out = "c.queue IN (-2, -3)";
            else if (lowerValue == "buried-manually")
                out = "c.queue = -3";
            else if (lowerValue == "buried-sibling")
                out = "c.queue = -2";
            else if (lowerValue == "filtered")
                out = "c.odid != 0";
            else
            {
                err = "不支持的卡片状态: is:" + value;
                return false;
            }
            return true;
        }
        if (key == "deck")
        {
            if (value == "*")
            {
                out = "1 = 1";
                return true;
            }
            if (lowerValue == "filtered")
            {
                out = "c.odid != 0";
                return true;
            }
            std::string nativeName = deckSearchName(value);
            std::string like = sqlLikePattern(nativeName);
            out = "EXISTS (SELECT 1 FROM decks d WHERE (d.id = c.did OR (c.odid != 0 AND d.id = c.odid)) AND (d.name COLLATE BINARY = " +
                  sqlQuote(nativeName) + " OR d.name COLLATE BINARY LIKE " + sqlQuote(like) + " ESCAPE '\\' OR d.name COLLATE BINARY LIKE " +
                  sqlQuote(like + "\x1f%") + " ESCAPE '\\'))";
            return true;
        }
        if (key == "tag")
        {
            if (lowerValue == "none")
                out = "EXISTS (SELECT 1 FROM notes n WHERE n.id = c.nid AND trim(n.tags) = '')";
            else if (value == "*")
                out = "1 = 1";
            else if (lowerValue.rfind("re:", 0) == 0)
                out = "EXISTS (SELECT 1 FROM notes n WHERE n.id = c.nid AND n.tags REGEXP " + sqlQuote(value.substr(3)) + ")";
            else
            {
                std::string like = sqlLikePattern(value);
                out = "EXISTS (SELECT 1 FROM notes n WHERE n.id = c.nid AND ((' ' || n.tags || ' ') LIKE " +
                      sqlQuote("% " + like + " %") + " ESCAPE '\\' OR (' ' || n.tags || ' ') LIKE " +
                      sqlQuote("% " + like + "::%") + " ESCAPE '\\'))";
            }
            return true;
        }
        if (key == "note" || key == "notetype")
        {
            std::string like = sqlLikePattern(value);
            out = "EXISTS (SELECT 1 FROM notes n JOIN notetypes nt ON nt.id = n.mid WHERE n.id = c.nid AND nt.name LIKE " +
                  sqlQuote(like) + " ESCAPE '\\')";
            return true;
        }
        if (key == "card")
        {
            long long ordinal = 0;
            if (parseInt(value, ordinal, false))
            {
                if (ordinal < 1)
                    ordinal = 1;
                out = "c.ord = " + std::to_string(ordinal - 1);
            }
            else
                out = "c.ord IN (SELECT t.ord FROM templates t JOIN notes n ON n.mid = t.ntid WHERE n.id = c.nid AND t.name = " +
                      sqlQuote(value) + " COLLATE NOCASE)";
            return true;
        }
        if (key == "flag")
        {
            long long flag = 0;
            if (!parseInt(value, flag, false) || flag > 7)
            {
                err = "flag 值无效: " + token;
                return false;
            }
            out = "(c.flags & 7) = " + std::to_string(flag);
            return true;
        }
        if (key == "rated" || key == "resched")
        {
            std::string daysPart = value;
            std::string easePart;
            int easeMode = 0;
            if (key == "rated")
            {
                easeMode = -1;
                size_t easeColon = value.find(':');
                if (easeColon != std::string::npos)
                {
                    daysPart = value.substr(0, easeColon);
                    easePart = value.substr(easeColon + 1);
                    long long easeValue = 0;
                    if (!parseInt(easePart, easeValue, false) || easeValue < 1 || easeValue > 4)
                    {
                        err = "rated 的评分无效: " + token;
                        return false;
                    }
                    easeMode = static_cast<int>(easeValue);
                }
            }
            long long days = 0;
            if (!parseInt(daysPart, days, false))
            {
                err = "天数无效: " + token;
                return false;
            }
            if (days < 1)
                days = 1;
            out = writeRated(">", -days, easeMode);
            return true;
        }
        if (key == "added" || key == "edited" || key == "introduced")
        {
            long long days = 0;
            if (!parseInt(value, days, false))
            {
                err = "天数无效: " + token;
                return false;
            }
            if (days < 1)
                days = 1;
            long long cutoffSec = nextDayAt - days * 86400LL;
            long long cutoffMs = cutoffSec * 1000LL;
            if (key == "added")
                out = "c.id > " + std::to_string(cutoffMs);
            else if (key == "edited")
                out = "EXISTS (SELECT 1 FROM notes n WHERE n.id = c.nid AND n.mod > " + std::to_string(cutoffSec) + ")";
            else
                out = "EXISTS (SELECT 1 FROM revlog r WHERE r.cid = c.id AND r.ease != 0 GROUP BY r.cid HAVING MIN(r.id) > " + std::to_string(cutoffMs) + ")";
            return true;
        }
        if (key == "prop")
        {
            return buildProp(value, out, err);
        }
        if (key == "has-cd")
        {
            out = "extract_custom_data(c.data, " + sqlQuote(value) + ") IS NOT NULL";
            return true;
        }
        if (key == "cid" || key == "nid" || key == "did")
        {
            bool validList = !value.empty();
            bool lastDigit = false;
            for (char c : value)
            {
                if (c >= '0' && c <= '9')
                    lastDigit = true;
                else if (c == ',' && lastDigit)
                    lastDigit = false;
                else
                {
                    validList = false;
                    break;
                }
            }
            if (!lastDigit)
                validList = false;
            if (!validList)
            {
                err = "ID 列表无效: " + token;
                return false;
            }
            if (key == "cid")
                out = "c.id IN (" + value + ")";
            else if (key == "nid")
                out = "c.nid IN (" + value + ")";
            else
                out = "(c.did IN (" + value + ") OR (c.odid != 0 AND c.odid IN (" + value + ")))";
            return true;
        }
        if (key == "mid")
        {
            long long mid = 0;
            if (!parseInt(value, mid, false))
            {
                err = "mid 数值无效: " + token;
                return false;
            }
            out = "EXISTS (SELECT 1 FROM notes n WHERE n.id = c.nid AND n.mid = " + std::to_string(mid) + ")";
            return true;
        }
        if (key == "preset")
        {
            long long configId = 0;
            bool foundConfig = false;
            sqlite3_stmt *st = nullptr;
            if (sqlite3_prepare_v2(db, "SELECT id FROM deck_config WHERE name = ? COLLATE NOCASE", -1, &st, nullptr) == SQLITE_OK)
            {
                sqlite3_bind_text(st, 1, value.c_str(), -1, SQLITE_TRANSIENT);
                if (sqlite3_step(st) == SQLITE_ROW)
                {
                    configId = sqlite3_column_int64(st, 0);
                    foundConfig = true;
                }
                sqlite3_finalize(st);
            }
            std::vector<long long> ids;
            if (foundConfig && sqlite3_prepare_v2(db, "SELECT id, kind FROM decks", -1, &st, nullptr) == SQLITE_OK)
            {
                while (sqlite3_step(st) == SQLITE_ROW)
                {
                    long long deckId = sqlite3_column_int64(st, 0);
                    const unsigned char *blob = static_cast<const unsigned char *>(sqlite3_column_blob(st, 1));
                    int bytes = sqlite3_column_bytes(st, 1);
                    if (!blob || bytes <= 0)
                        continue;
                    std::vector<ProtoField> outerFields;
                    if (!parseProtoFields(std::string(reinterpret_cast<const char *>(blob), static_cast<size_t>(bytes)), outerFields))
                        continue;
                    long long deckConfigId = 0;
                    bool isFiltered = false;
                    for (const auto &f : outerFields)
                    {
                        if (f.number == 2 && f.wire == 2)
                            isFiltered = true;
                        else if (f.number == 1 && f.wire == 2)
                        {
                            std::vector<ProtoField> inner;
                            if (parseProtoFields(f.payload, inner))
                            {
                                for (const auto &nf : inner)
                                {
                                    if (nf.number == 1 && nf.wire == 0)
                                        deckConfigId = static_cast<long long>(nf.varint);
                                }
                            }
                        }
                    }
                    if (!isFiltered && deckConfigId == configId)
                        ids.push_back(deckId);
                }
                sqlite3_finalize(st);
            }
            if (ids.empty())
                out = "0 = 1";
            else
            {
                std::string list;
                for (size_t i = 0; i < ids.size(); ++i)
                {
                    if (i)
                        list += ",";
                    list += std::to_string(ids[i]);
                }
                out = "(c.did IN (" + list + ") OR (c.odid != 0 AND c.odid IN (" + list + ")))";
            }
            return true;
        }
        // 其他 key:val 当作笔记字段搜索，与官方 front:xxx 等语法一致。
        bool fieldExists = false;
        sqlite3_stmt *fieldStmt = nullptr;
        if (sqlite3_prepare_v2(db, "SELECT 1 FROM fields WHERE name = ? COLLATE NOCASE LIMIT 1", -1, &fieldStmt, nullptr) == SQLITE_OK)
        {
            sqlite3_bind_text(fieldStmt, 1, key.c_str(), -1, SQLITE_TRANSIENT);
            fieldExists = sqlite3_step(fieldStmt) == SQLITE_ROW;
            sqlite3_finalize(fieldStmt);
        }
        if (!fieldExists)
        {
            err = "未知字段或筛选条件: " + token;
            return false;
        }
        std::string like = sqlLikePattern(value);
        out = "EXISTS (SELECT 1 FROM notes n WHERE n.id = c.nid AND EXISTS (SELECT 1 FROM fields f WHERE f.ntid = n.mid AND f.name = " +
              sqlQuote(key) + " COLLATE NOCASE AND field_at(n.flds, f.ord) LIKE " + sqlQuote("%" + like + "%") + " ESCAPE '\\'))";
        return true;
    };

    size_t pos = 0;
    bool failed = false;
    std::string parseError;
    std::function<std::string()> parseOr, parseAnd, parseUnary;
    parseUnary = [&]() -> std::string
    {
        if (failed || pos >= tokens.size())
            return "1 = 1";
        std::string tok = tokens[pos];
        std::string lowerTok = toLower(tok);
        if (tok == "-")
        {
            ++pos;
            std::string inner = parseUnary();
            return "NOT (" + inner + ")";
        }
        if (tok == "(")
        {
            ++pos;
            std::string inner = parseOr();
            if (pos < tokens.size() && tokens[pos] == ")")
                ++pos;
            else
            {
                failed = true;
                parseError = "搜索条件的括号不匹配";
            }
            return "(" + inner + ")";
        }
        if (tok == ")" || lowerTok == "or" || lowerTok == "and")
        {
            failed = true;
            parseError = "搜索条件格式错误: " + tok;
            return "1 = 1";
        }
        ++pos;
        if (tok.size() > 1 && tok[0] == '-')
        {
            std::string termSql, termErr;
            if (!buildTerm(tok.substr(1), termSql, termErr))
            {
                failed = true;
                parseError = termErr;
                return "1 = 1";
            }
            return "NOT (" + termSql + ")";
        }
        std::string termSql, termErr;
        if (!buildTerm(tok, termSql, termErr))
        {
            failed = true;
            parseError = termErr;
            return "1 = 1";
        }
        return termSql;
    };
    parseAnd = [&]() -> std::string
    {
        std::vector<std::string> parts;
        while (pos < tokens.size() && !failed)
        {
            std::string lowerTok = toLower(tokens[pos]);
            if (lowerTok == "or" || tokens[pos] == ")")
                break;
            if (lowerTok == "and")
            {
                ++pos;
                continue;
            }
            parts.push_back(parseUnary());
        }
        if (parts.empty())
            return "1 = 1";
        if (parts.size() == 1)
            return parts[0];
        std::string sql;
        for (size_t i = 0; i < parts.size(); ++i)
        {
            if (i)
                sql += " AND ";
            sql += "(" + parts[i] + ")";
        }
        return "(" + sql + ")";
    };
    parseOr = [&]() -> std::string
    {
        std::vector<std::string> groups;
        while (pos < tokens.size() && !failed)
        {
            groups.push_back(parseAnd());
            if (pos < tokens.size() && toLower(tokens[pos]) == "or")
            {
                ++pos;
                continue;
            }
            break;
        }
        if (groups.empty())
            return "1 = 1";
        if (groups.size() == 1)
            return groups[0];
        std::string sql;
        for (size_t i = 0; i < groups.size(); ++i)
        {
            if (i)
                sql += " OR ";
            sql += "(" + groups[i] + ")";
        }
        return "(" + sql + ")";
    };
    std::string result = parseOr();
    if (failed)
    {
        error = parseError;
        return false;
    }
    if (pos < tokens.size())
    {
        error = "搜索条件格式错误: " + tokens[pos];
        return false;
    }
    condition = result.empty() ? "1 = 1" : result;
    return true;
}


int64_t jsonToInt64(const json &value)
{
    if (value.is_number_integer())
        return value.get<long long>();
    if (value.is_number_unsigned())
        return static_cast<long long>(value.get<unsigned long long>());
    if (value.is_number_float())
        return static_cast<long long>(value.get<double>());
    if (value.is_string())
    {
        const std::string s = value.get<std::string>();
        if (!s.empty())
            return std::strtoll(s.c_str(), nullptr, 10);
    }
    if (value.is_boolean())
        return value.get<bool>() ? 1 : 0;
    return 0;
}

std::string jsonToString(const json &value, const std::string &fallback = "")
{
    if (value.is_string())
        return value.get<std::string>();
    if (value.is_null())
        return fallback;
    return value.dump();
}
} // namespace

struct JSAnki::Impl
{
    static Impl &instance()
    {
        static Impl instance;
        return instance;
    }

    std::recursive_mutex mutex;
    void *handle = nullptr;

    char *(*fnInit)(const char *, const char *) = nullptr;
    char *(*fnGetDecks)(void) = nullptr;
    char *(*fnGetDueCards)(long long) = nullptr;
    char *(*fnGetDueCardsLimit)(long long, long long) = nullptr;
    char *(*fnGetDueCounts)(long long) = nullptr;
    char *(*fnGetNextCard)(long long) = nullptr;
    char *(*fnGetCard)(long long) = nullptr;
    char *(*fnAnswerCard)(long long, unsigned char) = nullptr;
    char *(*fnAnswerCardWithTime)(long long, unsigned char, long long) = nullptr;
    char *(*fnGetNextLabels)(long long) = nullptr;
    char *(*fnGetStudiedToday)(void) = nullptr;
    char *(*fnSuspendCard)(long long) = nullptr;
    char *(*fnBuryCard)(long long) = nullptr;
    char *(*fnUndoAnswer)(void) = nullptr;
    char *(*fnRedo)(void) = nullptr;
    char *(*fnSyncLogin)(const char *, const char *, const char *) = nullptr;
    char *(*fnSyncNormal)(const char *, const char *) = nullptr;
    char *(*fnSyncFull)(const char *, const char *) = nullptr;
    char *(*fnSyncUpload)(const char *, const char *) = nullptr;
    char *(*fnDebugState)(void) = nullptr;
    void (*fnFreeString)(char *) = nullptr;
    int (*fnDestroy)(void) = nullptr;

    bool initialized = false;
    bool queuePrimed = false;
    long long activeDeckId = 0;
    // 本模块链接的是 SQLite 3.33，而 libanki 内核内嵌了另一份 SQLite。
    // 两份 SQLite 在同一个进程里分别打开同一个 WAL 数据库时，临时连接关闭
    // 会被当作“最后一个连接”而清理 WAL/shm，导致内核正在使用的数据库损坏。
    // 因此本模块始终保留一个常驻只读连接，保证临时连接关闭时不会触发 WAL 清理。
    sqlite3 *anchorDb = nullptr;
    int rawWriteDepth = 0;

    // 所有直接写集合库的操作都必须在后端完全关闭时进行：本模块与 libanki
    // 各自内嵌一份 SQLite，两份 SQLite 同时打开同一个 WAL 库写会损坏数据库。
    // 写之前 shutdownBackend()，写完再重新打开后端。
    void beginRawWrite()
    {
        if (rawWriteDepth++ == 0)
            shutdownBackend();
    }

    void endRawWrite()
    {
        if (--rawWriteDepth == 0)
        {
            invalidateDeckCounts();
            try
            {
                ensureInitLocked();
            }
            catch (...)
            {
            }
        }
    }

    struct RawWriteGuard
    {
        Impl *impl;
        explicit RawWriteGuard(Impl *instance) : impl(instance) { impl->beginRawWrite(); }
        ~RawWriteGuard() { impl->endRawWrite(); }
        RawWriteGuard(const RawWriteGuard &) = delete;
        RawWriteGuard &operator=(const RawWriteGuard &) = delete;
    };

    void ensureRawAnchor()
    {
        if (anchorDb)
            return;
        sqlite3 *probe = nullptr;
        if (sqlite3_open_v2(COLLECTION_PATH, &probe, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK)
        {
            sqlite3_busy_timeout(probe, 1000);
            anchorDb = probe;
        }
        else if (probe)
            sqlite3_close(probe);
    }

    void closeRawAnchor()
    {
        if (anchorDb)
        {
            sqlite3_close(anchorDb);
            anchorDb = nullptr;
        }
    }

    struct DeckCountEntry
    {
        int newCount = 0;
        int learnCount = 0;
        int reviewCount = 0;
    };
    std::map<long long, DeckCountEntry> deckCountCache;
    bool deckCountCacheValid = false;
    std::time_t deckCountCacheTime = 0;
    Bson cachedDecksResult;
    bool decksResultValid = false;
    bool decksResultDirty = false;
    std::time_t decksResultTime = 0;
    int cachedDecksCount = 0;

    void invalidateDeckCounts()
    {
        deckCountCacheValid = false;
        decksResultValid = false;
        decksResultDirty = false;
        std::remove(DECKS_CACHE_PATH);
    }

    // 作答/埋藏/暂停/撤销只改变计数，不清掉旧结果：页面先用旧列表秒开，
    // 再在后台强制刷新，避免每次从背诵页回来都卡 300ms。
    void markDeckCountsStale()
    {
        deckCountCacheValid = false;
        if (decksResultValid)
            decksResultDirty = true;
    }

    bool isDecksStale() const
    {
        if (!decksResultValid || decksResultDirty)
            return true;
        return std::time(nullptr) - decksResultTime >= 30;
    }

    // 每个牌组的 revlog 累计/今日条数。全量 join 扫 9.7 万行在设备上要 ~90ms；
    // 作答只会追加 revlog 行，所以缓存上次统计，之后只处理 id > maxId 的新行。
    struct RevlogCountsCache
    {
        bool valid = false;
        unsigned long long cardsHash = 0;
        long long count = 0;
        long long maxId = 0;
        long long todayStartMs = 0;
        std::map<long long, int> repeated;
        std::map<long long, int> repeatedToday;
    };
    RevlogCountsCache revlogCounts;
    bool revlogCountsLoaded = false;

    void loadRevlogCounts()
    {
        revlogCountsLoaded = true;
        revlogCounts = RevlogCountsCache();
        std::ifstream in(REVLOG_CACHE_PATH, std::ios::binary);
        if (!in)
            return;
        std::string header;
        if (!std::getline(in, header))
            return;
        std::vector<std::string> parts;
        size_t start = 0;
        while (start <= header.size())
        {
            size_t bar = header.find('|', start);
            if (bar == std::string::npos)
            {
                parts.push_back(header.substr(start));
                break;
            }
            parts.push_back(header.substr(start, bar - start));
            start = bar + 1;
        }
        if (parts.size() != 5 || parts[0] != "v1")
            return;
        RevlogCountsCache loaded;
        loaded.cardsHash = std::strtoull(parts[1].c_str(), nullptr, 10);
        loaded.maxId = std::strtoll(parts[2].c_str(), nullptr, 10);
        loaded.count = std::strtoll(parts[3].c_str(), nullptr, 10);
        loaded.todayStartMs = std::strtoll(parts[4].c_str(), nullptr, 10);
        std::string line;
        while (std::getline(in, line))
        {
            long long did = 0, repeated = 0, repeatedToday = 0;
            if (std::sscanf(line.c_str(), "%lld %lld %lld", &did, &repeated, &repeatedToday) == 3)
            {
                loaded.repeated[did] = static_cast<int>(repeated);
                loaded.repeatedToday[did] = static_cast<int>(repeatedToday);
            }
        }
        loaded.valid = true;
        revlogCounts = std::move(loaded);
    }

    void saveRevlogCounts() const
    {
        if (!revlogCounts.valid)
            return;
        std::ofstream out(REVLOG_CACHE_PATH, std::ios::binary | std::ios::trunc);
        if (!out)
            return;
        out << "v1|" << revlogCounts.cardsHash << '|' << revlogCounts.maxId << '|' << revlogCounts.count << '|' << revlogCounts.todayStartMs << '\n';
        for (const auto &pair : revlogCounts.repeated)
        {
            auto todayIt = revlogCounts.repeatedToday.find(pair.first);
            out << pair.first << ' ' << pair.second << ' ' << (todayIt != revlogCounts.repeatedToday.end() ? todayIt->second : 0) << '\n';
        }
    }

    template <typename T>
    void loadSymbol(const char *name, T &target)
    {
        void *symbol = dlsym(handle, name);
        if (!symbol)
            throw std::runtime_error(std::string("libanki.so 缺少符号: ") + name);
        *reinterpret_cast<void **>(&target) = symbol;
    }

    void loadLibrary()
    {
        if (handle)
            return;
        const char *paths[] = {"/userdisk/libanki.so", "/userdisk/jsapi/libanki.so", "./libanki.so"};
        std::string errors;
        for (const char *path : paths)
        {
            handle = dlopen(path, RTLD_LAZY);
            if (handle)
            {
                DebugLog::kv("anki-rust:load", path);
                break;
            }
            const char *err = dlerror();
            if (err)
            {
                errors += path;
                errors += ": ";
                errors += err;
                errors += "; ";
            }
        }
        if (!handle)
            throw std::runtime_error("找不到 Anki 后端 libanki.so（旧版 Anki 内核未安装）");
        loadSymbol("anki_init", fnInit);
        loadSymbol("anki_get_decks", fnGetDecks);
        loadSymbol("anki_get_due_cards", fnGetDueCards);
        loadSymbol("anki_get_due_counts", fnGetDueCounts);
        loadSymbol("anki_get_next_card", fnGetNextCard);
        loadSymbol("anki_get_card", fnGetCard);
        loadSymbol("anki_answer_card", fnAnswerCard);
        {
            void *withTime = dlsym(handle, "anki_answer_card_with_time");
            if (withTime)
                *reinterpret_cast<void **>(&fnAnswerCardWithTime) = withTime;
            void *labels = dlsym(handle, "anki_get_next_labels");
            if (labels)
                *reinterpret_cast<void **>(&fnGetNextLabels) = labels;
            void *studied = dlsym(handle, "anki_studied_today");
            if (studied)
                *reinterpret_cast<void **>(&fnGetStudiedToday) = studied;
            void *dueLimit = dlsym(handle, "anki_get_due_cards_limit");
            if (dueLimit)
                *reinterpret_cast<void **>(&fnGetDueCardsLimit) = dueLimit;
        }
        loadSymbol("anki_suspend_card", fnSuspendCard);
        loadSymbol("anki_bury_card", fnBuryCard);
        loadSymbol("anki_undo_answer", fnUndoAnswer);
        {
            void *redo = dlsym(handle, "anki_redo");
            if (redo)
                *reinterpret_cast<void **>(&fnRedo) = redo;
        }
        loadSymbol("anki_sync_login", fnSyncLogin);
        loadSymbol("anki_sync_normal", fnSyncNormal);
        loadSymbol("anki_sync_full", fnSyncFull);
        loadSymbol("anki_sync_upload", fnSyncUpload);
        loadSymbol("anki_debug_state", fnDebugState);
        loadSymbol("anki_free_string", fnFreeString);
        loadSymbol("anki_destroy", fnDestroy);
    }

    std::string takeString(char *raw)
    {
        if (!raw)
            return "";
        std::string result(raw);
        if (fnFreeString)
            fnFreeString(raw);
        return result;
    }

    // 修复旧集合里遗留的非法 FSRS 字段：
    // 某些 deck_config 的 fsrs_params_4/5 只存了一个 float（如 Default），
    // 新 Anki 内核校验参数长度失败会报 FsrsParamsInvalid。
    bool isInvalidLegacyField(const ProtoField &f)
    {
        if (f.number == 3)
            return f.wire != 2 || f.payloadLen != 17 * 4;
        if (f.number == 5)
            return f.wire != 2 || f.payloadLen != 19 * 4;
        if (f.number == 6)
            return f.wire != 2 || f.payloadLen != 21 * 4;
        return false;
    }

    int normalizeDeckConfigs()
    {
        sqlite3 *db = nullptr;
        ensureRawAnchor();
        if (sqlite3_open_v2(COLLECTION_PATH, &db, SQLITE_OPEN_READWRITE, nullptr) != SQLITE_OK)
        {
            if (db)
                sqlite3_close(db);
            DebugLog::kv("anki-rust:normalize", "open collection failed");
            return 0;
        }
        sqlite3_busy_timeout(db, 3000);
        std::vector<std::pair<long long, std::string>> updates;
        sqlite3_stmt *stmt = nullptr;
        if (sqlite3_prepare_v2(db, "SELECT id, config FROM deck_config", -1, &stmt, nullptr) == SQLITE_OK)
        {
            while (sqlite3_step(stmt) == SQLITE_ROW)
            {
                long long id = sqlite3_column_int64(stmt, 0);
                const unsigned char *blob = static_cast<const unsigned char *>(sqlite3_column_blob(stmt, 1));
                int bytes = sqlite3_column_bytes(stmt, 1);
                if (!blob || bytes <= 0)
                    continue;
                std::string raw(reinterpret_cast<const char *>(blob), static_cast<size_t>(bytes));
                std::vector<ProtoField> fields;
                if (!parseProtoFields(raw, fields))
                    continue;
                bool hasFsrs6 = raw.find("fsrsParams6") != std::string::npos;
                std::string rebuilt;
                bool changed = false;
                for (const auto &f : fields)
                {
                    bool drop = false;
                    if (f.number == 3 || f.number == 5)
                        drop = hasFsrs6 || isInvalidLegacyField(f);
                    else if (f.number == 6)
                        drop = isInvalidLegacyField(f);
                    if (drop)
                    {
                        changed = true;
                        continue;
                    }
                    rebuilt += f.raw;
                }
                if (changed)
                    updates.emplace_back(id, rebuilt);
            }
            sqlite3_finalize(stmt);
        }
        if (updates.empty())
        {
            sqlite3_close(db);
            return 0;
        }
        sqlite3_exec(db, "BEGIN IMMEDIATE", nullptr, nullptr, nullptr);
        for (const auto &entry : updates)
        {
            if (sqlite3_prepare_v2(db, "UPDATE deck_config SET config=? WHERE id=?", -1, &stmt, nullptr) == SQLITE_OK)
            {
                sqlite3_bind_blob(stmt, 1, entry.second.data(), static_cast<int>(entry.second.size()), SQLITE_TRANSIENT);
                sqlite3_bind_int64(stmt, 2, entry.first);
                sqlite3_step(stmt);
                sqlite3_finalize(stmt);
            }
        }
        sqlite3_exec(db, "COMMIT", nullptr, nullptr, nullptr);
        sqlite3_close(db);
        DebugLog::kvi("anki-rust:normalize", static_cast<long long>(updates.size()));
        return static_cast<int>(updates.size());
    }

    void shutdownBackend()
    {
        if (initialized && fnDestroy)
            fnDestroy();
        // 等内核连接关闭后再关常驻连接，避免两边对 WAL 的跟踪错位。
        closeRawAnchor();
        initialized = false;
        queuePrimed = false;
        activeDeckId = 0;
    }

    void ensureInitLocked()
    {
        if (initialized)
            return;
        const auto initStart = std::chrono::steady_clock::now();
        loadLibrary();
        const auto afterLoad = std::chrono::steady_clock::now();
        try
        {
            normalizeDeckConfigs();
        }
        catch (...)
        {
        }
        const auto afterNormalize = std::chrono::steady_clock::now();
        // 打开内核连接前，本模块自己的 SQLite 连接全部关闭，避免两份 SQLite 同时挂载同一个库。
        closeRawAnchor();
        char *raw = fnInit(COLLECTION_PATH, "zh-CN");
        const auto afterFnInit = std::chrono::steady_clock::now();
        std::string text = takeString(raw);
        json response = json::parse(text, nullptr, false);
        if (response.is_discarded())
            throw std::runtime_error("Anki 后端初始化返回无法解析");
        if (!response.value("ok", false))
        {
            std::string err = response.value("error", "未知错误");
            DebugLog::kv("anki-rust:init-fail", err);
            throw std::runtime_error(friendlyError(err));
        }
        initialized = true;
        queuePrimed = false;
        activeDeckId = 0;
        ensureRawAnchor();
        DebugLog::kv("anki-rust:init", "ok");
        auto ms = [](const auto &a, const auto &b) { return std::chrono::duration_cast<std::chrono::milliseconds>(b - a).count(); };
        DebugLog::kv("anki-rust:init-phase", "load=" + std::to_string(ms(initStart, afterLoad)) + " normalize=" + std::to_string(ms(afterLoad, afterNormalize)) + " fninit=" + std::to_string(ms(afterNormalize, afterFnInit)) + " anchor=" + std::to_string(ms(afterFnInit, std::chrono::steady_clock::now())));
    }

    json callBackend(const char *what, const std::function<char *()> &call, bool allowRepair = true)
    {
        for (int attempt = 0; attempt < 2; ++attempt)
        {
            ensureInitLocked();
            const auto rpcStart = std::chrono::steady_clock::now();
            char *raw = call();
            DebugLog::kv("anki-rpc", std::string(what) + " ms=" + std::to_string(perfElapsedMs(rpcStart)) + " at=" + std::to_string(epochMs()));
            std::string text = raw ? std::string(raw) : "";
            if (raw)
                fnFreeString(raw);
            json response = json::parse(text, nullptr, false);
            if (response.is_discarded())
                throw std::runtime_error(std::string("解析后端返回失败: ") + what);
            if (response.value("ok", false))
                return response.contains("data") ? response["data"] : json();
            std::string err = response.value("error", "未知错误");
            if (allowRepair && attempt == 0 && err == "FsrsParamsInvalid")
            {
                DebugLog::kv("anki-rust:repair", err);
                {
                    RawWriteGuard guard(this);
                    normalizeDeckConfigs();
                }
                continue;
            }
            if (attempt == 0 && err.find("CollectionNotOpen") != std::string::npos)
            {
                DebugLog::kv("anki-rust:reopen", std::string(what) + ": " + err);
                shutdownBackend();
                continue;
            }
            DebugLog::kv("anki-rust:error", std::string(what) + ": " + err);
            throw std::runtime_error(friendlyError(err));
        }
        throw std::runtime_error("Anki 后端调用失败");
    }

    json callVoid(const char *what, char *(*fn)(void))
    {
        return callBackend(what, [&]() { return fn(); });
    }

    json callI64(const char *what, char *(*fn)(long long), long long value, bool allowRepair = true)
    {
        return callBackend(what, [&]() { return fn(value); }, allowRepair);
    }

    json callAnswer(long long cardId, unsigned char ease, long long elapsedMs)
    {
        if (fnAnswerCardWithTime && elapsedMs >= 0)
            return callBackend("answerCard", [&]() { return fnAnswerCardWithTime(cardId, ease, elapsedMs); });
        return callBackend("answerCard", [&]() { return fnAnswerCard(cardId, ease); });
    }

    Bson getNextLabels(long long cardId)
    {
        primeForCard(cardId);
        Bson::array arr;
        if (!fnGetNextLabels)
        {
            for (int i = 0; i < 4; ++i)
                arr.push_back(Bson(""));
            return Bson(arr);
        }
        json data = callBackend("getNextLabels", [&]() { return fnGetNextLabels(cardId); });
        if (data.contains("labels") && data["labels"].is_array())
        {
            for (const auto &item : data["labels"])
                arr.push_back(Bson(stripBidiControls(jsonToString(item))));
        }
        while (static_cast<int>(arr.size()) < 4)
            arr.push_back(Bson(""));
        if (arr.size() > 4)
            arr.resize(4);
        return Bson(arr);
    }

    Bson studiedToday()
    {
        if (!fnGetStudiedToday)
            return Bson("");
        json data = callBackend("studiedToday", [&]() { return fnGetStudiedToday(); });
        return Bson(stripBidiControls(jsonToString(data.value("text", json("")))));
    }

    // 从集合库反查卡片所在牌组；answer/suspend 需要先让内核建立队列。
    long long deckIdOfCard(long long cardId)
    {
        sqlite3 *db = nullptr;
        ensureRawAnchor();
        if (sqlite3_open_v2(COLLECTION_PATH, &db, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK)
        {
            if (db)
                sqlite3_close(db);
            return 0;
        }
        long long result = 0;
        sqlite3_stmt *stmt = nullptr;
        if (sqlite3_prepare_v2(db, "SELECT did FROM cards WHERE id=?", -1, &stmt, nullptr) == SQLITE_OK)
        {
            sqlite3_bind_int64(stmt, 1, cardId);
            if (sqlite3_step(stmt) == SQLITE_ROW)
                result = sqlite3_column_int64(stmt, 0);
            sqlite3_finalize(stmt);
        }
        sqlite3_close(db);
        return result;
    }

    void primeQueue(long long deckId)
    {
        if (deckId <= 0)
            return;
        if (queuePrimed && activeDeckId == deckId)
            return;
        // 只需要让内核把当前牌组队列建好并拿到计数，不能调用 getDueCards：
        // 旧内核的 getDueCards 会把整个队列的每张卡都渲染成 HTML，卡多时会卡好几秒。
        callI64("primeDueCounts", fnGetDueCounts, deckId, false);
        activeDeckId = deckId;
        queuePrimed = true;
    }

    void ensureQueueForDeck(long long deckId)
    {
        if (deckId > 0)
            primeQueue(deckId);
    }

    bool readDeckKindRaw(long long deckId, std::string &outer)
    {
        sqlite3 *db = nullptr;
        ensureRawAnchor();
        if (sqlite3_open_v2(COLLECTION_PATH, &db, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK)
        {
            if (db)
                sqlite3_close(db);
            return false;
        }
        sqlite3_busy_timeout(db, 2000);
        sqlite3_stmt *stmt = nullptr;
        bool ok = false;
        if (sqlite3_prepare_v2(db, "SELECT kind FROM decks WHERE id=?", -1, &stmt, nullptr) == SQLITE_OK)
        {
            sqlite3_bind_int64(stmt, 1, deckId);
            if (sqlite3_step(stmt) == SQLITE_ROW)
            {
                const unsigned char *blob = static_cast<const unsigned char *>(sqlite3_column_blob(stmt, 0));
                int bytes = sqlite3_column_bytes(stmt, 0);
                if (blob && bytes > 0)
                {
                    outer.assign(reinterpret_cast<const char *>(blob), static_cast<size_t>(bytes));
                    ok = true;
                }
            }
            sqlite3_finalize(stmt);
        }
        sqlite3_close(db);
        return ok;
    }

    bool extractDeckNormal(const std::string &outer, std::string &inner, std::string &otherOuter)
    {
        std::vector<ProtoField> fields;
        if (!parseProtoFields(outer, fields))
            return false;
        bool found = false;
        otherOuter.clear();
        for (const auto &f : fields)
        {
            if (f.number == 1 && f.wire == 2)
            {
                inner = f.payload;
                found = true;
            }
            else
                otherOuter += f.raw;
        }
        return found;
    }

    long long configIdForDeck(long long deckId)
    {
        std::string outer;
        if (!readDeckKindRaw(deckId, outer))
            return 1;
        std::string inner, other;
        if (!extractDeckNormal(outer, inner, other))
            return 1;
        std::vector<ProtoField> fields;
        if (!parseProtoFields(inner, fields))
            return 1;
        for (const auto &f : fields)
        {
            if (f.number == 1 && f.wire == 0 && f.varint > 0)
                return static_cast<long long>(f.varint);
        }
        return 1;
    }

    int currentDaysElapsed()
    {
        ensureInitLocked();
        if (!fnDebugState)
            return 0;
        char *raw = fnDebugState();
        std::string text = raw ? std::string(raw) : std::string();
        if (raw)
            fnFreeString(raw);
        json response = json::parse(text, nullptr, false);
        if (response.is_discarded() || !response.value("ok", false))
            return 0;
        json data = response.contains("data") ? response["data"] : json();
        return static_cast<int>(jsonToInt64(data.value("days_elapsed", json(0))));
    }

    Bson deckPresets()
    {
        sqlite3 *db = nullptr;
        ensureRawAnchor();
        if (sqlite3_open_v2(COLLECTION_PATH, &db, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK)
        {
            if (db)
                sqlite3_close(db);
            throw std::runtime_error("无法打开 Anki 集合数据库");
        }
        sqlite3_busy_timeout(db, 2000);
        // name 列在 Anki schema 里声明为 COLLATE unicase，而本连接没有注册这个
        // 排序规则；在 SQL 里 ORDER BY name 会直接让 prepare 失败。改为取回后
        // 在 C++ 侧排序。
        std::vector<std::pair<std::string, long long>> rows;
        sqlite3_stmt *stmt = nullptr;
        if (sqlite3_prepare_v2(db, "SELECT id, name FROM deck_config", -1, &stmt, nullptr) == SQLITE_OK)
        {
            while (sqlite3_step(stmt) == SQLITE_ROW)
            {
                long long id = sqlite3_column_int64(stmt, 0);
                const unsigned char *nameText = sqlite3_column_text(stmt, 1);
                rows.emplace_back(nameText ? std::string(reinterpret_cast<const char *>(nameText)) : std::string(), id);
            }
            sqlite3_finalize(stmt);
        }
        sqlite3_close(db);
        std::sort(rows.begin(), rows.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
        Bson::array arr;
        for (const auto &row : rows)
        {
            Bson::object o;
            o["id"] = Bson(static_cast<double>(row.second));
            o["name"] = Bson(row.first);
            arr.push_back(Bson(o));
        }
        return Bson(arr);
    }

    Bson deckPreset(long long deckId)
    {
        long long configId = configIdForDeck(deckId);
        std::string name;
        int newPerDay = 20;
        int reviewsPerDay = 200;
        int maximumInterval = 36500;
        int graduatingGood = 1;
        int graduatingEasy = 4;
        int minimumLapseInterval = 1;
        double desiredRetention = 0.9;
        double easyMultiplier = 1.3;
        double hardMultiplier = 1.2;
        double intervalMultiplier = 1.0;
        std::string learnSteps = "1 10";
        std::string relearnSteps = "10";
        int newLimit = -1;
        int reviewLimit = -1;
        int newLimitToday = -1;
        int reviewLimitToday = -1;

        sqlite3 *db = nullptr;
        ensureRawAnchor();
        if (sqlite3_open_v2(COLLECTION_PATH, &db, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK)
        {
            if (db)
                sqlite3_close(db);
            throw std::runtime_error("无法打开 Anki 集合数据库");
        }
        sqlite3_busy_timeout(db, 2000);
        sqlite3_stmt *stmt = nullptr;
        if (sqlite3_prepare_v2(db, "SELECT name, config FROM deck_config WHERE id=?", -1, &stmt, nullptr) == SQLITE_OK)
        {
            sqlite3_bind_int64(stmt, 1, configId);
            if (sqlite3_step(stmt) == SQLITE_ROW)
            {
                const unsigned char *nameText = sqlite3_column_text(stmt, 0);
                if (nameText)
                    name = reinterpret_cast<const char *>(nameText);
                const unsigned char *blob = static_cast<const unsigned char *>(sqlite3_column_blob(stmt, 1));
                int bytes = sqlite3_column_bytes(stmt, 1);
                if (blob && bytes > 0)
                {
                    std::string raw(reinterpret_cast<const char *>(blob), static_cast<size_t>(bytes));
                    std::vector<ProtoField> fields;
                    if (parseProtoFields(raw, fields))
                    {
                        for (const auto &f : fields)
                        {
                            if (f.number == 1 && f.wire == 2)
                                learnSteps = formatSteps(decodePackedFloats(f.payload));
                            else if (f.number == 2 && f.wire == 2)
                                relearnSteps = formatSteps(decodePackedFloats(f.payload));
                            else if (f.number == 9 && f.wire == 0)
                                newPerDay = static_cast<int>(f.varint);
                            else if (f.number == 10 && f.wire == 0)
                                reviewsPerDay = static_cast<int>(f.varint);
                            else if (f.number == 12 && f.wire == 5)
                                easyMultiplier = static_cast<double>(decodeFloat(f.payload));
                            else if (f.number == 13 && f.wire == 5)
                                hardMultiplier = static_cast<double>(decodeFloat(f.payload));
                            else if (f.number == 15 && f.wire == 5)
                                intervalMultiplier = static_cast<double>(decodeFloat(f.payload));
                            else if (f.number == 16 && f.wire == 0)
                                maximumInterval = static_cast<int>(f.varint);
                            else if (f.number == 17 && f.wire == 0)
                                minimumLapseInterval = static_cast<int>(f.varint);
                            else if (f.number == 18 && f.wire == 0)
                                graduatingGood = static_cast<int>(f.varint);
                            else if (f.number == 19 && f.wire == 0)
                                graduatingEasy = static_cast<int>(f.varint);
                            else if (f.number == 37 && f.wire == 5)
                                desiredRetention = static_cast<double>(decodeFloat(f.payload));
                        }
                    }
                }
            }
            sqlite3_finalize(stmt);
        }
        sqlite3_close(db);

        const int today = currentDaysElapsed();
        std::string outer;
        if (readDeckKindRaw(deckId, outer))
        {
            std::string inner, other;
            if (extractDeckNormal(outer, inner, other))
            {
                std::vector<ProtoField> fields;
                if (parseProtoFields(inner, fields))
                {
                    for (const auto &f : fields)
                    {
                        if (f.number == 6 && f.wire == 0)
                            reviewLimit = static_cast<int>(f.varint);
                        else if (f.number == 7 && f.wire == 0)
                            newLimit = static_cast<int>(f.varint);
                        else if ((f.number == 8 || f.number == 9) && f.wire == 2)
                        {
                            std::vector<ProtoField> dayFields;
                            if (parseProtoFields(f.payload, dayFields))
                            {
                                int limit = -1;
                                int day = -1;
                                for (const auto &g : dayFields)
                                {
                                    if (g.number == 1 && g.wire == 0)
                                        limit = static_cast<int>(g.varint);
                                    else if (g.number == 2 && g.wire == 0)
                                        day = static_cast<int>(g.varint);
                                }
                                if (limit >= 0 && day == today)
                                {
                                    if (f.number == 8)
                                        reviewLimitToday = limit;
                                    else
                                        newLimitToday = limit;
                                }
                            }
                        }
                    }
                }
            }
        }

        Bson::object o;
        o["id"] = Bson(static_cast<double>(configId));
        o["name"] = Bson(name);
        o["newPerDay"] = Bson(newPerDay);
        o["reviewsPerDay"] = Bson(reviewsPerDay);
        o["learnSteps"] = Bson(learnSteps);
        o["relearnSteps"] = Bson(relearnSteps);
        o["desiredRetention"] = Bson(desiredRetention);
        o["maximumInterval"] = Bson(maximumInterval);
        o["graduatingGood"] = Bson(graduatingGood);
        o["graduatingEasy"] = Bson(graduatingEasy);
        o["minimumLapseInterval"] = Bson(minimumLapseInterval);
        o["easyMultiplier"] = Bson(easyMultiplier);
        o["hardMultiplier"] = Bson(hardMultiplier);
        o["intervalMultiplier"] = Bson(intervalMultiplier);
        o["newLimit"] = Bson(newLimit);
        o["reviewLimit"] = Bson(reviewLimit);
        o["newLimitToday"] = Bson(newLimitToday);
        o["reviewLimitToday"] = Bson(reviewLimitToday);
        return Bson(o);
    }

    void saveDeckPreset(long long deckId, const std::string &jsonText)
    {
        RawWriteGuard guard(this);
        json p = json::parse(jsonText, nullptr, false);
        if (p.is_discarded() || !p.is_object())
            throw std::runtime_error("预设参数格式错误");
        auto getInt = [&](const char *key, int fallback) {
            return p.contains(key) ? static_cast<int>(jsonToInt64(p[key])) : fallback;
        };
        auto getDouble = [&](const char *key, double fallback) {
            return p.contains(key) && p[key].is_number() ? p[key].get<double>() : fallback;
        };
        auto getString = [&](const char *key, const std::string &fallback) {
            return p.contains(key) ? jsonToString(p[key], fallback) : fallback;
        };
        int newPerDay = getInt("newPerDay", 20);
        int reviewsPerDay = getInt("reviewsPerDay", 200);
        int maximumInterval = getInt("maximumInterval", 36500);
        int graduatingGood = getInt("graduatingGood", 1);
        int graduatingEasy = getInt("graduatingEasy", 4);
        int minimumLapseInterval = getInt("minimumLapseInterval", 1);
        double desiredRetention = getDouble("desiredRetention", 0.9);
        double easyMultiplier = getDouble("easyMultiplier", 1.3);
        double hardMultiplier = getDouble("hardMultiplier", 1.2);
        double intervalMultiplier = getDouble("intervalMultiplier", 1.0);
        std::string learnSteps = getString("learnSteps", "1 10");
        std::string relearnSteps = getString("relearnSteps", "10");
        if (newPerDay < 0 || newPerDay > 99999)
            throw std::runtime_error("每日新卡上限无效");
        if (reviewsPerDay < 0 || reviewsPerDay > 99999)
            throw std::runtime_error("每日复习上限无效");
        if (maximumInterval < 1 || maximumInterval > 365000)
            throw std::runtime_error("最大间隔无效");
        if (graduatingGood < 1 || graduatingEasy < 1 || minimumLapseInterval < 1)
            throw std::runtime_error("间隔设置无效");
        if (desiredRetention <= 0 || desiredRetention > 1)
            throw std::runtime_error("目标记忆率必须在 0~1 之间");
        if (easyMultiplier <= 0 || hardMultiplier <= 0 || intervalMultiplier <= 0)
            throw std::runtime_error("间隔乘数无效");

        long long configId = configIdForDeck(deckId);
        sqlite3 *db = nullptr;
        ensureRawAnchor();
        if (sqlite3_open_v2(COLLECTION_PATH, &db, SQLITE_OPEN_READWRITE, nullptr) != SQLITE_OK)
        {
            if (db)
                sqlite3_close(db);
            throw std::runtime_error("无法打开 Anki 集合数据库");
        }
        sqlite3_busy_timeout(db, 3000);
        std::string oldRaw;
        sqlite3_stmt *stmt = nullptr;
        if (sqlite3_prepare_v2(db, "SELECT config FROM deck_config WHERE id=?", -1, &stmt, nullptr) == SQLITE_OK)
        {
            sqlite3_bind_int64(stmt, 1, configId);
            if (sqlite3_step(stmt) == SQLITE_ROW)
            {
                const unsigned char *blob = static_cast<const unsigned char *>(sqlite3_column_blob(stmt, 0));
                int bytes = sqlite3_column_bytes(stmt, 0);
                if (blob && bytes > 0)
                    oldRaw.assign(reinterpret_cast<const char *>(blob), static_cast<size_t>(bytes));
            }
            sqlite3_finalize(stmt);
        }
        if (oldRaw.empty())
        {
            sqlite3_close(db);
            throw std::runtime_error("找不到牌组预设");
        }
        std::vector<ProtoField> fields;
        if (!parseProtoFields(oldRaw, fields))
        {
            sqlite3_close(db);
            throw std::runtime_error("牌组预设格式错误");
        }
        std::string rebuilt;
        for (const auto &f : fields)
        {
            if (f.number == 1 || f.number == 2 || f.number == 9 || f.number == 10 || f.number == 12 ||
                f.number == 13 || f.number == 15 || f.number == 16 || f.number == 17 || f.number == 18 ||
                f.number == 19 || f.number == 37)
                continue;
            rebuilt += f.raw;
        }
        std::vector<float> learn = parseSteps(learnSteps);
        if (!learn.empty())
            rebuilt += encodePackedFloatField(1, learn);
        std::vector<float> relearn = parseSteps(relearnSteps);
        if (!relearn.empty())
            rebuilt += encodePackedFloatField(2, relearn);
        rebuilt += encodeVarintField(9, static_cast<uint64_t>(newPerDay));
        rebuilt += encodeVarintField(10, static_cast<uint64_t>(reviewsPerDay));
        rebuilt += encodeFloatField(12, static_cast<float>(easyMultiplier));
        rebuilt += encodeFloatField(13, static_cast<float>(hardMultiplier));
        rebuilt += encodeFloatField(15, static_cast<float>(intervalMultiplier));
        rebuilt += encodeVarintField(16, static_cast<uint64_t>(maximumInterval));
        rebuilt += encodeVarintField(17, static_cast<uint64_t>(minimumLapseInterval));
        rebuilt += encodeVarintField(18, static_cast<uint64_t>(graduatingGood));
        rebuilt += encodeVarintField(19, static_cast<uint64_t>(graduatingEasy));
        rebuilt += encodeFloatField(37, static_cast<float>(desiredRetention));
        sqlite3_exec(db, "BEGIN IMMEDIATE", nullptr, nullptr, nullptr);
        if (sqlite3_prepare_v2(db, "UPDATE deck_config SET config=?, mtime_secs=?, usn=-1 WHERE id=?", -1, &stmt, nullptr) == SQLITE_OK)
        {
            sqlite3_bind_blob(stmt, 1, rebuilt.data(), static_cast<int>(rebuilt.size()), SQLITE_TRANSIENT);
            sqlite3_bind_int64(stmt, 2, static_cast<long long>(std::time(nullptr)));
            sqlite3_bind_int64(stmt, 3, configId);
            sqlite3_step(stmt);
            sqlite3_finalize(stmt);
        }
        sqlite3_exec(db, "COMMIT", nullptr, nullptr, nullptr);
        sqlite3_close(db);
        DebugLog::kv("anki-rust:preset-save", "deck=" + std::to_string(deckId) + " cfg=" + std::to_string(configId));
        invalidateDeckCounts();
        restartBackendLocked();
    }

    void setDeckLimits(long long deckId, long long newLimit, long long reviewLimit, long long newLimitToday, long long reviewLimitToday)
    {
        if (newLimit < -1 || reviewLimit < -1 || newLimitToday < -1 || reviewLimitToday < -1)
            throw std::runtime_error("牌组限制不能为负数");
        const int today = currentDaysElapsed();
        RawWriteGuard guard(this);
        std::string outer;
        if (!readDeckKindRaw(deckId, outer))
            throw std::runtime_error("找不到牌组");
        std::string inner, otherOuter;
        if (!extractDeckNormal(outer, inner, otherOuter))
            throw std::runtime_error("仅普通牌组支持每日限制");
        std::vector<ProtoField> fields;
        if (!parseProtoFields(inner, fields))
            throw std::runtime_error("牌组格式错误");
        std::string rebuilt;
        for (const auto &f : fields)
        {
            if (f.number == 6 || f.number == 7 || f.number == 8 || f.number == 9)
                continue;
            rebuilt += f.raw;
        }
        if (reviewLimit >= 0)
            rebuilt += encodeVarintField(6, static_cast<uint64_t>(reviewLimit));
        if (newLimit >= 0)
            rebuilt += encodeVarintField(7, static_cast<uint64_t>(newLimit));
        if (reviewLimitToday >= 0)
        {
            std::string dayLimit;
            dayLimit += encodeVarintField(1, static_cast<uint64_t>(reviewLimitToday));
            dayLimit += encodeVarintField(2, static_cast<uint64_t>(today));
            rebuilt += encodeBytesField(8, dayLimit);
        }
        if (newLimitToday >= 0)
        {
            std::string dayLimit;
            dayLimit += encodeVarintField(1, static_cast<uint64_t>(newLimitToday));
            dayLimit += encodeVarintField(2, static_cast<uint64_t>(today));
            rebuilt += encodeBytesField(9, dayLimit);
        }
        std::string newOuter = encodeBytesField(1, rebuilt) + otherOuter;
        sqlite3 *db = nullptr;
        ensureRawAnchor();
        if (sqlite3_open_v2(COLLECTION_PATH, &db, SQLITE_OPEN_READWRITE, nullptr) != SQLITE_OK)
        {
            if (db)
                sqlite3_close(db);
            throw std::runtime_error("无法打开 Anki 集合数据库");
        }
        sqlite3_busy_timeout(db, 3000);
        sqlite3_exec(db, "BEGIN IMMEDIATE", nullptr, nullptr, nullptr);
        sqlite3_stmt *stmt = nullptr;
        if (sqlite3_prepare_v2(db, "UPDATE decks SET kind=?, mtime_secs=?, usn=-1 WHERE id=?", -1, &stmt, nullptr) == SQLITE_OK)
        {
            sqlite3_bind_blob(stmt, 1, newOuter.data(), static_cast<int>(newOuter.size()), SQLITE_TRANSIENT);
            sqlite3_bind_int64(stmt, 2, static_cast<long long>(std::time(nullptr)));
            sqlite3_bind_int64(stmt, 3, deckId);
            sqlite3_step(stmt);
            sqlite3_finalize(stmt);
        }
        sqlite3_exec(db, "COMMIT", nullptr, nullptr, nullptr);
        sqlite3_close(db);
        DebugLog::kv("anki-rust:limits-save", "deck=" + std::to_string(deckId));
        invalidateDeckCounts();
        restartBackendLocked();
    }

    void customStudyLimit(long long deckId, long long newDelta, long long reviewDelta)
    {
        if (newDelta < 0 || reviewDelta < 0 || (newDelta == 0 && reviewDelta == 0))
            throw std::runtime_error("增加数量必须大于 0");
        if (newDelta > 100000 || reviewDelta > 100000)
            throw std::runtime_error("增加数量过大");
        const int today = currentDaysElapsed();
        RawWriteGuard guard(this);
        std::string outerKind;
        if (!readDeckKindRaw(deckId, outerKind))
            throw std::runtime_error("找不到牌组");
        std::string kindInner, otherOuter;
        if (!extractDeckNormal(outerKind, kindInner, otherOuter))
            throw std::runtime_error("仅普通牌组支持自定义学习");
        sqlite3 *db = nullptr;
        ensureRawAnchor();
        if (sqlite3_open_v2(COLLECTION_PATH, &db, SQLITE_OPEN_READWRITE, nullptr) != SQLITE_OK)
        {
            if (db)
                sqlite3_close(db);
            throw std::runtime_error("无法打开 Anki 集合数据库");
        }
        sqlite3_busy_timeout(db, 3000);
        std::string common;
        bool found = false;
        sqlite3_stmt *stmt = nullptr;
        if (sqlite3_prepare_v2(db, "SELECT common FROM decks WHERE id=?", -1, &stmt, nullptr) == SQLITE_OK)
        {
            sqlite3_bind_int64(stmt, 1, deckId);
            if (sqlite3_step(stmt) == SQLITE_ROW)
            {
                found = true;
                const unsigned char *blob = static_cast<const unsigned char *>(sqlite3_column_blob(stmt, 0));
                int bytes = sqlite3_column_bytes(stmt, 0);
                if (blob && bytes > 0)
                    common.assign(reinterpret_cast<const char *>(blob), static_cast<size_t>(bytes));
            }
            sqlite3_finalize(stmt);
        }
        if (!found)
        {
            sqlite3_close(db);
            throw std::runtime_error("找不到牌组");
        }
        std::vector<ProtoField> commonFields;
        if (!common.empty() && !parseProtoFields(common, commonFields))
        {
            sqlite3_close(db);
            throw std::runtime_error("牌组格式错误");
        }
        int lastDay = -1;
        int newStudied = 0;
        int reviewStudied = 0;
        std::string rebuiltCommon;
        for (const auto &f : commonFields)
        {
            if (f.number == 3 && f.wire == 0)
            {
                lastDay = static_cast<int>(static_cast<int32_t>(f.varint));
                continue;
            }
            if (f.number == 4 && f.wire == 0)
            {
                newStudied = static_cast<int>(static_cast<int32_t>(f.varint));
                continue;
            }
            if (f.number == 5 && f.wire == 0)
            {
                reviewStudied = static_cast<int>(static_cast<int32_t>(f.varint));
                continue;
            }
            rebuiltCommon += f.raw;
        }
        if (lastDay != today)
        {
            newStudied = 0;
            reviewStudied = 0;
        }
        int newValue = newStudied - static_cast<int>(newDelta);
        int reviewValue = reviewStudied - static_cast<int>(reviewDelta);
        rebuiltCommon += encodeVarintField(3, static_cast<uint64_t>(today));
        rebuiltCommon += encodeVarintField(4, static_cast<uint64_t>(static_cast<int64_t>(newValue)));
        rebuiltCommon += encodeVarintField(5, static_cast<uint64_t>(static_cast<int64_t>(reviewValue)));
        std::vector<ProtoField> normalFields;
        if (!parseProtoFields(kindInner, normalFields))
        {
            sqlite3_close(db);
            throw std::runtime_error("牌组格式错误");
        }
        std::string rebuiltNormal;
        for (const auto &f : normalFields)
        {
            if (f.number == 2 && newDelta > 0)
                continue;
            if (f.number == 3 && reviewDelta > 0)
                continue;
            rebuiltNormal += f.raw;
        }
        if (newDelta > 0)
            rebuiltNormal += encodeVarintField(2, static_cast<uint64_t>(newDelta));
        if (reviewDelta > 0)
            rebuiltNormal += encodeVarintField(3, static_cast<uint64_t>(reviewDelta));
        std::string newKind = encodeBytesField(1, rebuiltNormal) + otherOuter;
        sqlite3_exec(db, "BEGIN IMMEDIATE", nullptr, nullptr, nullptr);
        if (sqlite3_prepare_v2(db, "UPDATE decks SET common=?, kind=?, mtime_secs=?, usn=-1 WHERE id=?", -1, &stmt, nullptr) == SQLITE_OK)
        {
            sqlite3_bind_blob(stmt, 1, rebuiltCommon.data(), static_cast<int>(rebuiltCommon.size()), SQLITE_TRANSIENT);
            sqlite3_bind_blob(stmt, 2, newKind.data(), static_cast<int>(newKind.size()), SQLITE_TRANSIENT);
            sqlite3_bind_int64(stmt, 3, static_cast<long long>(std::time(nullptr)));
            sqlite3_bind_int64(stmt, 4, deckId);
            sqlite3_step(stmt);
            sqlite3_finalize(stmt);
        }
        sqlite3_exec(db, "COMMIT", nullptr, nullptr, nullptr);
        sqlite3_close(db);
        DebugLog::kv("anki-rust:custom-limit", "deck=" + std::to_string(deckId) + " new=" + std::to_string(newDelta) + " review=" + std::to_string(reviewDelta));
        invalidateDeckCounts();
        restartBackendLocked();
    }

    Bson customStudyCreate(long long deckId, const std::string &searchExtra, int reschedule, int order, long long limit)
    {
        const int today = currentDaysElapsed();
        RawWriteGuard guard(this);
        sqlite3 *db = nullptr;
        ensureRawAnchor();
        if (sqlite3_open_v2(COLLECTION_PATH, &db, SQLITE_OPEN_READWRITE, nullptr) != SQLITE_OK)
        {
            if (db)
                sqlite3_close(db);
            throw std::runtime_error("无法打开 Anki 集合数据库");
        }
        sqlite3_busy_timeout(db, 3000);
        registerUnicaseCollation(db);
        registerAnkiSqlFunctions(db);
        std::string fullName;
        bool found = false;
        bool sourceFiltered = false;
        sqlite3_stmt *stmt = nullptr;
        if (sqlite3_prepare_v2(db, "SELECT name, kind FROM decks WHERE id=?", -1, &stmt, nullptr) == SQLITE_OK)
        {
            sqlite3_bind_int64(stmt, 1, deckId);
            if (sqlite3_step(stmt) == SQLITE_ROW)
            {
                found = true;
                const unsigned char *nameText = sqlite3_column_text(stmt, 0);
                if (nameText)
                    fullName = reinterpret_cast<const char *>(nameText);
                const unsigned char *kindBlob = static_cast<const unsigned char *>(sqlite3_column_blob(stmt, 1));
                int kindBytes = sqlite3_column_bytes(stmt, 1);
                if (kindBlob && kindBytes > 0)
                {
                    std::vector<ProtoField> outer;
                    if (parseProtoFields(std::string(reinterpret_cast<const char *>(kindBlob), static_cast<size_t>(kindBytes)), outer))
                    {
                        for (const auto &f : outer)
                        {
                            if (f.number == 2 && f.wire == 2)
                                sourceFiltered = true;
                        }
                    }
                }
            }
            sqlite3_finalize(stmt);
        }
        if (!found)
        {
            sqlite3_close(db);
            throw std::runtime_error("找不到牌组");
        }
        if (sourceFiltered)
        {
            sqlite3_close(db);
            throw std::runtime_error("筛选牌组不支持自定义学习");
        }
        std::string searchName;
        for (char c : fullName)
        {
            if (c == '\x1f')
                searchName += "::";
            else
                searchName.push_back(c);
        }
        std::string search = "deck:\"" + searchName + "\"";
        if (!searchExtra.empty())
            search += " " + searchExtra;
        if (limit <= 0)
            limit = 99999;
        if (limit > 100000)
            limit = 100000;
        if (order < 0)
            order = 1;
        long long nowSecs = static_cast<long long>(std::time(nullptr));
        long long nextDayAt = computeNextDayAt(nowSecs, readConfigIntValue(db, "rollover", 4));
        int learnAheadSecs = readConfigIntValue(db, "learnAheadSecs", 1200);
        std::string condition, err;
        if (!buildSearchCondition(db, search, today, nowSecs, nextDayAt, learnAheadSecs, condition, err))
        {
            sqlite3_close(db);
            throw std::runtime_error(err);
        }
        std::string term = encodeBytesField(1, search);
        term += encodeVarintField(2, static_cast<uint64_t>(limit));
        term += encodeVarintField(3, static_cast<uint64_t>(order));
        std::string filtered;
        if (reschedule != 0)
            filtered += encodeVarintField(1, 1);
        filtered += encodeBytesField(2, term);
        filtered += encodeVarintField(5, 600);
        filtered += encodeVarintField(7, 60);
        std::string kind = encodeBytesField(2, filtered);
        const std::string customName = "\xE8\x87\xAA\xE5\xAE\x9A\xE4\xB9\x89\xE5\xAD\xA6\xE4\xB9\xA0";
        long long targetId = 0;
        bool existing = false;
        bool existingFiltered = false;
        if (sqlite3_prepare_v2(db, "SELECT id, kind FROM decks WHERE name COLLATE BINARY = ?", -1, &stmt, nullptr) == SQLITE_OK)
        {
            sqlite3_bind_text(stmt, 1, customName.c_str(), -1, SQLITE_TRANSIENT);
            if (sqlite3_step(stmt) == SQLITE_ROW)
            {
                existing = true;
                targetId = sqlite3_column_int64(stmt, 0);
                const unsigned char *kindBlob = static_cast<const unsigned char *>(sqlite3_column_blob(stmt, 1));
                int kindBytes = sqlite3_column_bytes(stmt, 1);
                if (kindBlob && kindBytes > 0)
                {
                    std::vector<ProtoField> outer;
                    if (parseProtoFields(std::string(reinterpret_cast<const char *>(kindBlob), static_cast<size_t>(kindBytes)), outer))
                    {
                        for (const auto &f : outer)
                        {
                            if (f.number == 2 && f.wire == 2)
                                existingFiltered = true;
                        }
                    }
                }
            }
            sqlite3_finalize(stmt);
        }
        if (existing && !existingFiltered)
        {
            sqlite3_close(db);
            throw std::runtime_error("已存在同名的普通牌组");
        }
        sqlite3_exec(db, "BEGIN IMMEDIATE", nullptr, nullptr, nullptr);
        bool created = false;
        if (existing)
        {
            if (sqlite3_prepare_v2(db, "UPDATE decks SET kind=?, mtime_secs=?, usn=-1 WHERE id=?", -1, &stmt, nullptr) == SQLITE_OK)
            {
                sqlite3_bind_blob(stmt, 1, kind.data(), static_cast<int>(kind.size()), SQLITE_TRANSIENT);
                sqlite3_bind_int64(stmt, 2, static_cast<long long>(std::time(nullptr)));
                sqlite3_bind_int64(stmt, 3, targetId);
                sqlite3_step(stmt);
                sqlite3_finalize(stmt);
            }
        }
        else
        {
            targetId = static_cast<long long>(std::time(nullptr)) * 1000;
            while (true)
            {
                bool idTaken = false;
                sqlite3_stmt *idStmt = nullptr;
                if (sqlite3_prepare_v2(db, "SELECT 1 FROM decks WHERE id=?", -1, &idStmt, nullptr) == SQLITE_OK)
                {
                    sqlite3_bind_int64(idStmt, 1, targetId);
                    idTaken = sqlite3_step(idStmt) == SQLITE_ROW;
                    sqlite3_finalize(idStmt);
                }
                if (!idTaken)
                    break;
                ++targetId;
            }
            if (sqlite3_prepare_v2(db, "INSERT INTO decks (id, name, mtime_secs, usn, common, kind) VALUES (?, ?, ?, -1, ?, ?)", -1, &stmt, nullptr) == SQLITE_OK)
            {
                sqlite3_bind_int64(stmt, 1, targetId);
                sqlite3_bind_text(stmt, 2, customName.c_str(), -1, SQLITE_TRANSIENT);
                sqlite3_bind_int64(stmt, 3, static_cast<long long>(std::time(nullptr)));
                sqlite3_bind_blob(stmt, 4, "", 0, SQLITE_STATIC);
                sqlite3_bind_blob(stmt, 5, kind.data(), static_cast<int>(kind.size()), SQLITE_TRANSIENT);
                sqlite3_step(stmt);
                sqlite3_finalize(stmt);
                created = true;
            }
        }
        sqlite3_exec(db, "COMMIT", nullptr, nullptr, nullptr);
        sqlite3_close(db);
        auto removeCreated = [&]()
        {
            if (!created)
                return;
            sqlite3 *cleanupDb = nullptr;
            ensureRawAnchor();
            if (sqlite3_open_v2(COLLECTION_PATH, &cleanupDb, SQLITE_OPEN_READWRITE, nullptr) == SQLITE_OK)
            {
                sqlite3_busy_timeout(cleanupDb, 2000);
                sqlite3_stmt *del = nullptr;
                if (sqlite3_prepare_v2(cleanupDb, "DELETE FROM decks WHERE id=?", -1, &del, nullptr) == SQLITE_OK)
                {
                    sqlite3_bind_int64(del, 1, targetId);
                    sqlite3_step(del);
                    sqlite3_finalize(del);
                }
                sqlite3_close(cleanupDb);
            }
        };
        int count = 0;
        try
        {
            count = rebuildFilteredDeckCount(targetId, today);
        }
        catch (...)
        {
            removeCreated();
            throw;
        }
        if (count <= 0)
        {
            removeCreated();
            throw std::runtime_error("没有符合条件的卡片");
        }
        Bson::object o;
        o["deckId"] = Bson(static_cast<double>(targetId));
        o["count"] = Bson(count);
        o["name"] = Bson(customName);
        DebugLog::kv("anki-rust:custom-study", "deck=" + std::to_string(targetId) + " count=" + std::to_string(count) + " search=" + search);
        return Bson(o);
    }

    void setDeckPresetId(long long deckId, long long presetId)
    {
        RawWriteGuard guard(this);
        sqlite3 *db = nullptr;
        ensureRawAnchor();
        if (sqlite3_open_v2(COLLECTION_PATH, &db, SQLITE_OPEN_READWRITE, nullptr) != SQLITE_OK)
        {
            if (db)
                sqlite3_close(db);
            throw std::runtime_error("无法打开 Anki 集合数据库");
        }
        sqlite3_busy_timeout(db, 3000);
        sqlite3_stmt *stmt = nullptr;
        bool exists = false;
        if (sqlite3_prepare_v2(db, "SELECT 1 FROM deck_config WHERE id=?", -1, &stmt, nullptr) == SQLITE_OK)
        {
            sqlite3_bind_int64(stmt, 1, presetId);
            exists = sqlite3_step(stmt) == SQLITE_ROW;
            sqlite3_finalize(stmt);
        }
        if (!exists)
        {
            sqlite3_close(db);
            throw std::runtime_error("预设不存在");
        }
        std::string outer;
        if (!readDeckKindRaw(deckId, outer))
        {
            sqlite3_close(db);
            throw std::runtime_error("找不到牌组");
        }
        std::string inner, otherOuter;
        if (!extractDeckNormal(outer, inner, otherOuter))
        {
            sqlite3_close(db);
            throw std::runtime_error("仅普通牌组支持切换预设");
        }
        std::vector<ProtoField> fields;
        if (!parseProtoFields(inner, fields))
        {
            sqlite3_close(db);
            throw std::runtime_error("牌组格式错误");
        }
        std::string rebuilt;
        for (const auto &f : fields)
        {
            if (f.number == 1)
                continue;
            rebuilt += f.raw;
        }
        rebuilt += encodeVarintField(1, static_cast<uint64_t>(presetId));
        std::string newOuter = encodeBytesField(1, rebuilt) + otherOuter;
        sqlite3_exec(db, "BEGIN IMMEDIATE", nullptr, nullptr, nullptr);
        if (sqlite3_prepare_v2(db, "UPDATE decks SET kind=?, mtime_secs=?, usn=-1 WHERE id=?", -1, &stmt, nullptr) == SQLITE_OK)
        {
            sqlite3_bind_blob(stmt, 1, newOuter.data(), static_cast<int>(newOuter.size()), SQLITE_TRANSIENT);
            sqlite3_bind_int64(stmt, 2, static_cast<long long>(std::time(nullptr)));
            sqlite3_bind_int64(stmt, 3, deckId);
            sqlite3_step(stmt);
            sqlite3_finalize(stmt);
        }
        sqlite3_exec(db, "COMMIT", nullptr, nullptr, nullptr);
        sqlite3_close(db);
        DebugLog::kv("anki-rust:preset-switch", "deck=" + std::to_string(deckId) + " cfg=" + std::to_string(presetId));
        invalidateDeckCounts();
        restartBackendLocked();
    }

    long long cloneDeckPreset(long long deckId, const std::string &newName)
    {
        RawWriteGuard guard(this);
        long long configId = configIdForDeck(deckId);
        std::string outer;
        if (!readDeckKindRaw(deckId, outer))
            throw std::runtime_error("找不到牌组");
        std::string inner, otherOuter;
        if (!extractDeckNormal(outer, inner, otherOuter))
            throw std::runtime_error("仅普通牌组支持复制预设");
        sqlite3 *db = nullptr;
        ensureRawAnchor();
        if (sqlite3_open_v2(COLLECTION_PATH, &db, SQLITE_OPEN_READWRITE, nullptr) != SQLITE_OK)
        {
            if (db)
                sqlite3_close(db);
            throw std::runtime_error("无法打开 Anki 集合数据库");
        }
        sqlite3_busy_timeout(db, 3000);
        sqlite3_stmt *stmt = nullptr;
        std::string oldName;
        std::string oldConfig;
        if (sqlite3_prepare_v2(db, "SELECT name, config FROM deck_config WHERE id=?", -1, &stmt, nullptr) == SQLITE_OK)
        {
            sqlite3_bind_int64(stmt, 1, configId);
            if (sqlite3_step(stmt) == SQLITE_ROW)
            {
                const unsigned char *nameText = sqlite3_column_text(stmt, 0);
                if (nameText)
                    oldName = reinterpret_cast<const char *>(nameText);
                const unsigned char *blob = static_cast<const unsigned char *>(sqlite3_column_blob(stmt, 1));
                int bytes = sqlite3_column_bytes(stmt, 1);
                if (blob && bytes > 0)
                    oldConfig.assign(reinterpret_cast<const char *>(blob), static_cast<size_t>(bytes));
            }
            sqlite3_finalize(stmt);
        }
        if (oldConfig.empty())
        {
            sqlite3_close(db);
            throw std::runtime_error("找不到当前预设");
        }
        std::string name = trim(newName);
        if (name.empty())
            name = oldName + " 副本";
        long long newId = static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::system_clock::now().time_since_epoch()).count());
        for (int attempt = 0; attempt < 20; ++attempt)
        {
            sqlite3_stmt *check = nullptr;
            bool exists = false;
            if (sqlite3_prepare_v2(db, "SELECT 1 FROM deck_config WHERE id=?", -1, &check, nullptr) == SQLITE_OK)
            {
                sqlite3_bind_int64(check, 1, newId);
                exists = sqlite3_step(check) == SQLITE_ROW;
                sqlite3_finalize(check);
            }
            if (!exists)
                break;
            ++newId;
        }
        std::vector<ProtoField> innerFields;
        if (!parseProtoFields(inner, innerFields))
        {
            sqlite3_close(db);
            throw std::runtime_error("牌组格式错误");
        }
        std::string newInner;
        for (const auto &f : innerFields)
        {
            if (f.number == 1)
                continue;
            newInner += f.raw;
        }
        newInner += encodeVarintField(1, static_cast<uint64_t>(newId));
        std::string newOuter = encodeBytesField(1, newInner) + otherOuter;
        sqlite3_exec(db, "BEGIN IMMEDIATE", nullptr, nullptr, nullptr);
        if (sqlite3_prepare_v2(db, "INSERT INTO deck_config (id, name, mtime_secs, usn, config) VALUES (?, ?, ?, ?, ?)", -1, &stmt, nullptr) == SQLITE_OK)
        {
            sqlite3_bind_int64(stmt, 1, newId);
            sqlite3_bind_text(stmt, 2, name.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_int64(stmt, 3, static_cast<long long>(std::time(nullptr)));
            sqlite3_bind_int64(stmt, 4, -1);
            sqlite3_bind_blob(stmt, 5, oldConfig.data(), static_cast<int>(oldConfig.size()), SQLITE_TRANSIENT);
            sqlite3_step(stmt);
            sqlite3_finalize(stmt);
        }
        if (sqlite3_prepare_v2(db, "UPDATE decks SET kind=?, mtime_secs=?, usn=-1 WHERE id=?", -1, &stmt, nullptr) == SQLITE_OK)
        {
            sqlite3_bind_blob(stmt, 1, newOuter.data(), static_cast<int>(newOuter.size()), SQLITE_TRANSIENT);
            sqlite3_bind_int64(stmt, 2, static_cast<long long>(std::time(nullptr)));
            sqlite3_bind_int64(stmt, 3, deckId);
            sqlite3_step(stmt);
            sqlite3_finalize(stmt);
        }
        sqlite3_exec(db, "COMMIT", nullptr, nullptr, nullptr);
        sqlite3_close(db);
        DebugLog::kv("anki-rust:preset-clone", "deck=" + std::to_string(deckId) + " cfg=" + std::to_string(newId));
        invalidateDeckCounts();
        restartBackendLocked();
        return newId;
    }

    Bson cardHistory(long long cardId)
    {
        sqlite3 *db = nullptr;
        ensureRawAnchor();
        if (sqlite3_open_v2(COLLECTION_PATH, &db, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK)
        {
            if (db)
                sqlite3_close(db);
            throw std::runtime_error("无法打开 Anki 集合数据库");
        }
        sqlite3_busy_timeout(db, 2000);
        Bson::array arr;
        sqlite3_stmt *stmt = nullptr;
        if (sqlite3_prepare_v2(db, "SELECT id, ease, ivl, lastIvl, factor, time, type FROM revlog WHERE cid=? ORDER BY id DESC LIMIT 200", -1, &stmt, nullptr) == SQLITE_OK)
        {
            sqlite3_bind_int64(stmt, 1, cardId);
            while (sqlite3_step(stmt) == SQLITE_ROW)
            {
                long long id = sqlite3_column_int64(stmt, 0);
                int ease = sqlite3_column_int(stmt, 1);
                int ivl = sqlite3_column_int(stmt, 2);
                int lastIvl = sqlite3_column_int(stmt, 3);
                int factor = sqlite3_column_int(stmt, 4);
                int timeTaken = sqlite3_column_int(stmt, 5);
                int type = sqlite3_column_int(stmt, 6);
                time_t secs = static_cast<time_t>(id / 1000);
                struct tm tmv;
                std::memset(&tmv, 0, sizeof(tmv));
                localtime_r(&secs, &tmv);
                char buf[32];
                std::strftime(buf, sizeof(buf), "%Y-%m-%d @ %H:%M", &tmv);
                Bson::object o;
                o["time"] = Bson(static_cast<double>(id));
                o["timeText"] = Bson(std::string(buf));
                o["ease"] = Bson(ease);
                o["ivl"] = Bson(ivl);
                o["lastIvl"] = Bson(lastIvl);
                o["factor"] = Bson(factor);
                o["timeTaken"] = Bson(timeTaken);
                o["type"] = Bson(type);
                arr.push_back(Bson(o));
            }
            sqlite3_finalize(stmt);
        }
        sqlite3_close(db);
        return Bson(arr);
    }

        std::vector<long long> deckSubtreeIds(sqlite3 *db, long long deckId)
    {
        std::string baseName;
        sqlite3_stmt *stmt = nullptr;
        if (sqlite3_prepare_v2(db, "SELECT name FROM decks WHERE id=?", -1, &stmt, nullptr) == SQLITE_OK)
        {
            sqlite3_bind_int64(stmt, 1, deckId);
            if (sqlite3_step(stmt) == SQLITE_ROW)
            {
                const unsigned char *text = sqlite3_column_text(stmt, 0);
                if (text)
                    baseName = reinterpret_cast<const char *>(text);
            }
            sqlite3_finalize(stmt);
        }
        if (baseName.empty())
            throw std::runtime_error("找不到牌组");
        std::vector<long long> ids;
        if (sqlite3_prepare_v2(db, "SELECT id, name FROM decks", -1, &stmt, nullptr) == SQLITE_OK)
        {
            while (sqlite3_step(stmt) == SQLITE_ROW)
            {
                long long id = sqlite3_column_int64(stmt, 0);
                const unsigned char *text = sqlite3_column_text(stmt, 1);
                if (!text)
                    continue;
                std::string name(reinterpret_cast<const char *>(text));
                if (id == deckId || (name.size() > baseName.size() && name.compare(0, baseName.size(), baseName) == 0 && name[baseName.size()] == '\x1f'))
                    ids.push_back(id);
            }
            sqlite3_finalize(stmt);
        }
        return ids;
    }

    bool readFilteredDeckConfig(sqlite3 *db, long long deckId, FilteredDeckConfig &config)
    {
        sqlite3_stmt *stmt = nullptr;
        if (sqlite3_prepare_v2(db, "SELECT kind FROM decks WHERE id=?", -1, &stmt, nullptr) != SQLITE_OK)
            return false;
        sqlite3_bind_int64(stmt, 1, deckId);
        bool ok = false;
        if (sqlite3_step(stmt) == SQLITE_ROW)
        {
            const unsigned char *blob = static_cast<const unsigned char *>(sqlite3_column_blob(stmt, 0));
            int bytes = sqlite3_column_bytes(stmt, 0);
            if (blob && bytes > 0)
                ok = parseFilteredDeckKind(std::string(reinterpret_cast<const char *>(blob), static_cast<size_t>(bytes)), config);
        }
        sqlite3_finalize(stmt);
        return ok;
    }

    int returnFilteredCards(sqlite3 *db, long long deckId, long long nowSecs)
    {
        std::string sql =
            "UPDATE cards SET did = odid, "
            "due = CASE WHEN odue != 0 THEN odue ELSE due END, "
            "queue = CASE WHEN queue >= 0 THEN (CASE WHEN type = 0 THEN 0 WHEN type = 2 THEN 2 "
            "WHEN (CASE WHEN odue != 0 THEN odue ELSE due END) > 1000000000 THEN 1 ELSE 3 END) ELSE queue END, "
            "odid = 0, odue = 0, mod = ?, usn = -1 WHERE did = ? AND odid != 0";
        sqlite3_stmt *stmt = nullptr;
        if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK)
            throw std::runtime_error("清空筛选牌组失败: " + std::string(sqlite3_errmsg(db)));
        sqlite3_bind_int64(stmt, 1, nowSecs);
        sqlite3_bind_int64(stmt, 2, deckId);
        int rc = sqlite3_step(stmt);
        int changed = sqlite3_changes(db);
        sqlite3_finalize(stmt);
        if (rc != SQLITE_DONE)
            throw std::runtime_error("清空筛选牌组失败: " + std::string(sqlite3_errmsg(db)));
        return changed;
    }

    Bson setDeckCollapsed(long long deckId, bool collapsed)
    {
        RawWriteGuard guard(this);
        sqlite3 *db = nullptr;
        ensureRawAnchor();
        if (sqlite3_open_v2(COLLECTION_PATH, &db, SQLITE_OPEN_READWRITE, nullptr) != SQLITE_OK)
        {
            if (db)
                sqlite3_close(db);
            throw std::runtime_error("无法打开 Anki 集合数据库");
        }
        sqlite3_busy_timeout(db, 3000);
        sqlite3_stmt *stmt = nullptr;
        std::string common;
        bool found = false;
        if (sqlite3_prepare_v2(db, "SELECT common FROM decks WHERE id=?", -1, &stmt, nullptr) == SQLITE_OK)
        {
            sqlite3_bind_int64(stmt, 1, deckId);
            if (sqlite3_step(stmt) == SQLITE_ROW)
            {
                found = true;
                const unsigned char *blob = static_cast<const unsigned char *>(sqlite3_column_blob(stmt, 0));
                int bytes = sqlite3_column_bytes(stmt, 0);
                if (blob && bytes > 0)
                    common.assign(reinterpret_cast<const char *>(blob), static_cast<size_t>(bytes));
            }
            sqlite3_finalize(stmt);
        }
        if (!found)
        {
            sqlite3_close(db);
            throw std::runtime_error("找不到牌组");
        }
        std::vector<ProtoField> fields;
        std::string rebuilt;
        if (!common.empty() && !parseProtoFields(common, fields))
        {
            sqlite3_close(db);
            throw std::runtime_error("牌组格式错误");
        }
        for (const auto &f : fields)
        {
            if (f.number != 1)
                rebuilt += f.raw;
        }
        if (collapsed)
            rebuilt += encodeVarintField(1, 1);
        sqlite3_exec(db, "BEGIN IMMEDIATE", nullptr, nullptr, nullptr);
        if (sqlite3_prepare_v2(db, "UPDATE decks SET common=?, mtime_secs=?, usn=-1 WHERE id=?", -1, &stmt, nullptr) == SQLITE_OK)
        {
            sqlite3_bind_blob(stmt, 1, rebuilt.data(), static_cast<int>(rebuilt.size()), SQLITE_TRANSIENT);
            sqlite3_bind_int64(stmt, 2, static_cast<long long>(std::time(nullptr)));
            sqlite3_bind_int64(stmt, 3, deckId);
            sqlite3_step(stmt);
            sqlite3_finalize(stmt);
        }
        sqlite3_exec(db, "COMMIT", nullptr, nullptr, nullptr);
        sqlite3_close(db);
        invalidateDeckCounts();
        return Bson(true);
    }

    Bson unburyDeck(long long deckId)
    {
        RawWriteGuard guard(this);
        sqlite3 *db = nullptr;
        ensureRawAnchor();
        if (sqlite3_open_v2(COLLECTION_PATH, &db, SQLITE_OPEN_READWRITE, nullptr) != SQLITE_OK)
        {
            if (db)
                sqlite3_close(db);
            throw std::runtime_error("无法打开 Anki 集合数据库");
        }
        sqlite3_busy_timeout(db, 3000);
        std::vector<long long> ids;
        try
        {
            ids = deckSubtreeIds(db, deckId);
        }
        catch (...)
        {
            sqlite3_close(db);
            throw;
        }
        std::string placeholders;
        for (size_t i = 0; i < ids.size(); ++i)
        {
            if (i)
                placeholders += ",";
            placeholders += std::to_string(ids[i]);
        }
        std::string sql = "UPDATE cards SET queue = CASE WHEN type = 0 THEN 0 WHEN type = 2 THEN 2 WHEN due > 1000000000 THEN 1 ELSE 3 END, mod = ?, usn = -1 WHERE queue IN (-2, -3) AND did IN (" + placeholders + ")";
        sqlite3_exec(db, "BEGIN IMMEDIATE", nullptr, nullptr, nullptr);
        sqlite3_stmt *stmt = nullptr;
        int changed = 0;
        if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK)
        {
            std::string msg = sqlite3_errmsg(db);
            sqlite3_exec(db, "ROLLBACK", nullptr, nullptr, nullptr);
            sqlite3_close(db);
            throw std::runtime_error("解除埋藏失败: " + msg);
        }
        sqlite3_bind_int64(stmt, 1, static_cast<long long>(std::time(nullptr)));
        if (sqlite3_step(stmt) == SQLITE_DONE)
            changed = sqlite3_changes(db);
        sqlite3_finalize(stmt);
        sqlite3_exec(db, "COMMIT", nullptr, nullptr, nullptr);
        sqlite3_close(db);
        DebugLog::kv("anki-rust:unbury-deck", "deck=" + std::to_string(deckId) + " count=" + std::to_string(changed));
        queuePrimed = false;
        invalidateDeckCounts();
        restartBackendLocked();
        return Bson(changed);
    }

    Bson emptyFilteredDeck(long long deckId)
    {
        RawWriteGuard guard(this);
        sqlite3 *db = nullptr;
        ensureRawAnchor();
        if (sqlite3_open_v2(COLLECTION_PATH, &db, SQLITE_OPEN_READWRITE, nullptr) != SQLITE_OK)
        {
            if (db)
                sqlite3_close(db);
            throw std::runtime_error("无法打开 Anki 集合数据库");
        }
        sqlite3_busy_timeout(db, 3000);
        registerUnicaseCollation(db);
        registerAnkiSqlFunctions(db);
        FilteredDeckConfig config;
        if (!readFilteredDeckConfig(db, deckId, config))
        {
            sqlite3_close(db);
            throw std::runtime_error("当前牌组不是筛选牌组");
        }
        sqlite3_exec(db, "BEGIN IMMEDIATE", nullptr, nullptr, nullptr);
        int changed = 0;
        try
        {
            changed = returnFilteredCards(db, deckId, static_cast<long long>(std::time(nullptr)));
        }
        catch (...)
        {
            sqlite3_exec(db, "ROLLBACK", nullptr, nullptr, nullptr);
            sqlite3_close(db);
            throw;
        }
        sqlite3_exec(db, "COMMIT", nullptr, nullptr, nullptr);
        sqlite3_close(db);
        DebugLog::kv("anki-rust:filtered-empty", "deck=" + std::to_string(deckId) + " count=" + std::to_string(changed));
        queuePrimed = false;
        invalidateDeckCounts();
        restartBackendLocked();
        return Bson(changed);
    }

    int rebuildFilteredDeckCount(long long deckId, int todayOverride = -1)
    {
        const int today = todayOverride >= 0 ? todayOverride : currentDaysElapsed();
        RawWriteGuard guard(this);
        sqlite3 *db = nullptr;
        ensureRawAnchor();
        if (sqlite3_open_v2(COLLECTION_PATH, &db, SQLITE_OPEN_READWRITE, nullptr) != SQLITE_OK)
        {
            if (db)
                sqlite3_close(db);
            throw std::runtime_error("无法打开 Anki 集合数据库");
        }
        sqlite3_busy_timeout(db, 3000);
        FilteredDeckConfig config;
        if (!readFilteredDeckConfig(db, deckId, config))
        {
            sqlite3_close(db);
            throw std::runtime_error("当前牌组不是筛选牌组");
        }
        if (config.terms.empty())
        {
            sqlite3_close(db);
            throw std::runtime_error("筛选牌组没有搜索条件");
        }
        long long nowSecs = static_cast<long long>(std::time(nullptr));
        long long nextDayAt = computeNextDayAt(nowSecs, readConfigIntValue(db, "rollover", 4));
        int learnAheadSecs = readConfigIntValue(db, "learnAheadSecs", 1200);
        sqlite3_exec(db, "BEGIN IMMEDIATE", nullptr, nullptr, nullptr);
        int total = 0;
        int position = -100000;
        try
        {
            returnFilteredCards(db, deckId, nowSecs);
            int termCount = 0;
            for (const auto &term : config.terms)
            {
                if (termCount >= 2)
                    break;
                ++termCount;
                std::string condition, err;
                if (!buildSearchCondition(db, term.search, today, nowSecs, nextDayAt, learnAheadSecs, condition, err))
                    throw std::runtime_error(err);
                std::string orderSql;
                switch (term.order)
                {
                case 0: orderSql = "(SELECT MAX(r.id) FROM revlog r WHERE r.cid = c.id) ASC, c.id ASC"; break;
                case 1: orderSql = "RANDOM()"; break;
                case 2: orderSql = "c.ivl ASC, c.id ASC"; break;
                case 3: orderSql = "c.ivl DESC, c.id ASC"; break;
                case 4: orderSql = "c.lapses DESC, c.id ASC"; break;
                case 5: orderSql = "c.id ASC"; break;
                case 6: orderSql = "c.due ASC, c.id ASC"; break;
                case 7: orderSql = "c.id DESC"; break;
                case 8:
                case 9:
                case 10: orderSql = "c.due ASC, c.id ASC"; break;
                default: orderSql = "c.due ASC, c.id ASC";
                }
                std::string sql = "SELECT c.id, c.due, c.did, c.queue FROM cards c WHERE c.odid = 0 AND c.queue NOT IN (-1, -2, -3) AND (" + condition + ") ORDER BY " + orderSql;
                if (term.limit > 0)
                    sql += " LIMIT " + std::to_string(term.limit);
                sqlite3_stmt *stmt = nullptr;
                if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK)
                    throw std::runtime_error("重构筛选牌组失败: " + std::string(sqlite3_errmsg(db)));
                struct PendingCard
                {
                    long long id;
                    long long due;
                    long long did;
                    int queue;
                };
                std::vector<PendingCard> cards;
                while (sqlite3_step(stmt) == SQLITE_ROW)
                    cards.push_back({sqlite3_column_int64(stmt, 0), sqlite3_column_int64(stmt, 1), sqlite3_column_int64(stmt, 2), sqlite3_column_int(stmt, 3)});
                sqlite3_finalize(stmt);
                for (const auto &card : cards)
                {
                    long long newDue = card.due > 0 ? static_cast<long long>(position) : card.due;
                    int newQueue = config.reschedule ? card.queue : 2;
                    sqlite3_stmt *upd = nullptr;
                    if (sqlite3_prepare_v2(db, "UPDATE cards SET odid = ?, did = ?, odue = ?, due = ?, queue = ?, mod = ?, usn = -1 WHERE id = ?", -1, &upd, nullptr) != SQLITE_OK)
                        throw std::runtime_error("重构筛选牌组失败: " + std::string(sqlite3_errmsg(db)));
                    sqlite3_bind_int64(upd, 1, card.did);
                    sqlite3_bind_int64(upd, 2, deckId);
                    sqlite3_bind_int64(upd, 3, card.due);
                    sqlite3_bind_int64(upd, 4, newDue);
                    sqlite3_bind_int64(upd, 5, newQueue);
                    sqlite3_bind_int64(upd, 6, nowSecs);
                    sqlite3_bind_int64(upd, 7, card.id);
                    if (sqlite3_step(upd) != SQLITE_DONE)
                    {
                        std::string msg = sqlite3_errmsg(db);
                        sqlite3_finalize(upd);
                        throw std::runtime_error("重构筛选牌组失败: " + msg);
                    }
                    sqlite3_finalize(upd);
                    ++position;
                    ++total;
                }
            }
        }
        catch (...)
        {
            sqlite3_exec(db, "ROLLBACK", nullptr, nullptr, nullptr);
            sqlite3_close(db);
            throw;
        }
        sqlite3_exec(db, "COMMIT", nullptr, nullptr, nullptr);
        sqlite3_close(db);
        DebugLog::kv("anki-rust:filtered-rebuild", "deck=" + std::to_string(deckId) + " count=" + std::to_string(total));
        queuePrimed = false;
        invalidateDeckCounts();
        restartBackendLocked();
        return total;
    }

    Bson rebuildFilteredDeck(long long deckId)
    {
        return Bson(rebuildFilteredDeckCount(deckId));
    }

    Bson decks(bool force = false, bool allowStale = false)
    {
        ensureInitLocked();
        const std::time_t cacheCheckTime = std::time(nullptr);
        // 页面之间来回切换（牌组列表 → 概览 → 预设/自定义学习）会反复取牌组列表；
        // 完整结果在 30 秒内直接复用，任何作答/修改/同步都会让缓存失效。
        if (decksResultValid && !force)
        {
            if (!decksResultDirty && (cacheCheckTime - decksResultTime) < 30)
            {
                DebugLog::kvi("anki-rust:decks", cachedDecksCount);
                return cachedDecksResult;
            }
            if (decksResultDirty && allowStale && (cacheCheckTime - decksResultTime) < 600)
            {
                DebugLog::kvi("anki-rust:decks-stale", cachedDecksCount);
                return cachedDecksResult;
            }
        }
        const auto decksStart = std::chrono::steady_clock::now();
        long long sqlMs = 0, prepMs = 0, statsMs = 0, countsMs = 0, buildMs = 0;
        long long decksQueryMs = 0, cfgMs = 0, cardsMs = 0, revlogMs = 0, closeMs = 0;
        const int today = currentDaysElapsed();
        struct DeckEntry
        {
            long long id = 0;
            long long configId = 0;
            std::string full;
            std::string leaf;
            std::string presetName;
            int depth = 0;
            int newCount = 0;
            int learnCount = 0;
            int reviewCount = 0;
            int buriedCount = 0;
            int newTotal = 0;
            int learnTotal = 0;
            int reviewTotal = 0;
            int total = 0;
            int doneToday = 0;
            int suspended = 0;
            int unseen = 0;
            int unseenLater = 0;
            int learningNow = 0;
            int learningLaterToday = 0;
            int learningFuture = 0;
            int learningLater = 0;
            int learningCard = 0;
            int reviewDue = 0;
            int reviewLater = 0;
            int reviewedToday = 0;
            int repeatedToday = 0;
            int repeated = 0;
            int dueTomorrow = 0;
            int mature = 0;
            int young = 0;
            int notes = 0;
            int todayCount = 0;
            bool collapsed = false;
            bool filtered = false;
        };
        std::vector<DeckEntry> entries;
        sqlite3 *db = nullptr;
        ensureRawAnchor();
        if (sqlite3_open_v2(COLLECTION_PATH, &db, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK)
        {
            if (db)
                sqlite3_close(db);
            throw std::runtime_error("无法打开 Anki 集合数据库");
        }
        sqlite3_busy_timeout(db, 2000);
        registerUnicaseCollation(db);
        // 缓存签名：集合的聚合值 + 牌组/预设行哈希 + config（rollover/collapseTime）。
        // 签名一致就说明数据库与上次写入缓存时完全相同，内存/磁盘缓存都可以直接复用，
        // 不再依赖 30 秒 TTL（否则每次打开主页都要白算一遍）。
        std::string diskSignature;
        long long sigMs = 0;
        const auto sigStart = std::chrono::steady_clock::now();
        {
            sqlite3_stmt *sigStmt = nullptr;
            const char *sigSql = "SELECT (SELECT IFNULL(MAX(id),0) FROM cards), (SELECT IFNULL(MAX(mod),0) FROM cards),"
                                 " (SELECT IFNULL(MAX(id),0) FROM revlog), (SELECT IFNULL(MAX(usn),0) FROM revlog),"
                                 " (SELECT COUNT(*) FROM decks), (SELECT IFNULL(MAX(id),0) FROM decks), (SELECT IFNULL(MAX(mtime_secs),0) FROM decks),"
                                 " (SELECT COUNT(*) FROM deck_config), (SELECT IFNULL(SUM(id),0) FROM deck_config), (SELECT IFNULL(SUM(mtime_secs),0) FROM deck_config),"
                                 " (SELECT COUNT(*) FROM cards), (SELECT COUNT(*) FROM cards WHERE usn<0),"
                                 " (SELECT COUNT(*) FROM revlog), (SELECT COUNT(*) FROM revlog WHERE usn<0)";
            if (sqlite3_prepare_v2(db, sigSql, -1, &sigStmt, nullptr) == SQLITE_OK)
            {
                if (sqlite3_step(sigStmt) == SQLITE_ROW)
                {
                    diskSignature = "v2|d" + std::to_string(today);
                    int cols = sqlite3_column_count(sigStmt);
                    for (int i = 0; i < cols; ++i)
                        diskSignature += "|" + std::to_string(sqlite3_column_int64(sigStmt, i));
                }
                sqlite3_finalize(sigStmt);
            }
            else
            {
                DebugLog::kv("anki-rust:decks-sig", std::string("prepare-failed: ") + sqlite3_errmsg(db));
            }
        }
        {
            // 牌组（折叠状态在 common 里）、预设（config blob）与 rollover/collapseTime
            // 不在上面的索引聚合里，逐行哈希；行数很少（77 / 5 / 2）。
            unsigned long long rowHash = 1469598103934665603ULL;
            auto hashInt = [&](long long value) { rowHash = fnv1a(rowHash, &value, sizeof(value)); };
            auto hashText = [&](const unsigned char *text) {
                if (!text)
                {
                    unsigned char zero = 0;
                    rowHash = fnv1a(rowHash, &zero, 1);
                    return;
                }
                rowHash = fnv1a(rowHash, text, std::strlen(reinterpret_cast<const char *>(text)));
                unsigned char separator = 0x1f;
                rowHash = fnv1a(rowHash, &separator, 1);
            };
            sqlite3_stmt *hs = nullptr;
            if (sqlite3_prepare_v2(db, "SELECT id, mtime_secs, usn, common, kind FROM decks ORDER BY id", -1, &hs, nullptr) == SQLITE_OK)
            {
                while (sqlite3_step(hs) == SQLITE_ROW)
                {
                    hashInt(sqlite3_column_int64(hs, 0));
                    hashInt(sqlite3_column_int64(hs, 1));
                    hashInt(sqlite3_column_int64(hs, 2));
                    const unsigned char *common = static_cast<const unsigned char *>(sqlite3_column_blob(hs, 3));
                    int commonBytes = sqlite3_column_bytes(hs, 3);
                    hashInt(commonBytes);
                    if (common && commonBytes > 0)
                        rowHash = fnv1a(rowHash, common, static_cast<size_t>(commonBytes));
                    const unsigned char *kind = static_cast<const unsigned char *>(sqlite3_column_blob(hs, 4));
                    int kindBytes = sqlite3_column_bytes(hs, 4);
                    hashInt(kindBytes);
                    if (kind && kindBytes > 0)
                        rowHash = fnv1a(rowHash, kind, static_cast<size_t>(kindBytes));
                }
                sqlite3_finalize(hs);
            }
            if (sqlite3_prepare_v2(db, "SELECT id, mtime_secs, usn, config FROM deck_config ORDER BY id", -1, &hs, nullptr) == SQLITE_OK)
            {
                while (sqlite3_step(hs) == SQLITE_ROW)
                {
                    hashInt(sqlite3_column_int64(hs, 0));
                    hashInt(sqlite3_column_int64(hs, 1));
                    hashInt(sqlite3_column_int64(hs, 2));
                    const unsigned char *config = static_cast<const unsigned char *>(sqlite3_column_blob(hs, 3));
                    int configBytes = sqlite3_column_bytes(hs, 3);
                    hashInt(configBytes);
                    if (config && configBytes > 0)
                        rowHash = fnv1a(rowHash, config, static_cast<size_t>(configBytes));
                }
                sqlite3_finalize(hs);
            }
            if (sqlite3_prepare_v2(db, "SELECT key, val FROM config WHERE key IN ('collapseTime','rollover') ORDER BY key", -1, &hs, nullptr) == SQLITE_OK)
            {
                while (sqlite3_step(hs) == SQLITE_ROW)
                {
                    hashText(sqlite3_column_text(hs, 0));
                    hashText(sqlite3_column_text(hs, 1));
                }
                sqlite3_finalize(hs);
            }
            hashInt(today);
            diskSignature += "|h" + std::to_string(rowHash);
        }
        sigMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - sigStart).count();
        if (!force && !diskSignature.empty())
        {
            std::ifstream cacheIn(DECKS_CACHE_PATH, std::ios::binary);
            if (cacheIn)
            {
                // 文件格式：<签名>|<写入时间>\n<Bson JSON 数组>
                // 直接交给 Bson::parse，避免再经过一次 nlohmann 解析/序列化。
                std::string header;
                std::getline(cacheIn, header);
                const size_t bar = header.rfind('|');
                if (bar != std::string::npos && header.substr(0, bar) == diskSignature)
                {
                    if (decksResultValid && !decksResultDirty)
                    {
                        // 内存里已有同一签名的结果，校验后直接用，省去解析 45KB 缓存文件。
                        cacheIn.close();
                        sqlite3_close(db);
                        decksResultTime = cacheCheckTime;
                        DebugLog::kv("anki-rust:decks-verify", "mem=1 count=" + std::to_string(cachedDecksCount) + " sig=" + std::to_string(sigMs) + " total=" + std::to_string(perfElapsedMs(decksStart)));
                        return cachedDecksResult;
                    }
                    std::string content((std::istreambuf_iterator<char>(cacheIn)), std::istreambuf_iterator<char>());
                    cacheIn.close();
                    std::string parseErr;
                    Bson parsed = Bson::parse(content, parseErr);
                    if (parseErr.empty())
                    {
                        sqlite3_close(db);
                        cachedDecksResult = parsed;
                        cachedDecksCount = static_cast<int>(parsed.array_items().size());
                        decksResultValid = true;
                        decksResultDirty = false;
                        decksResultTime = cacheCheckTime;
                        DebugLog::kv("anki-rust:decks-verify", "mem=0 count=" + std::to_string(cachedDecksCount) + " sig=" + std::to_string(sigMs) + " total=" + std::to_string(perfElapsedMs(decksStart)));
                        return cachedDecksResult;
                    }
                }
            }
        }
        long long defaultCards = 0;
        sqlite3_stmt *stmt = nullptr;
        if (sqlite3_prepare_v2(db, "SELECT COUNT(*) FROM cards WHERE did=1", -1, &stmt, nullptr) == SQLITE_OK)
        {
            if (sqlite3_step(stmt) == SQLITE_ROW)
                defaultCards = sqlite3_column_int64(stmt, 0);
            sqlite3_finalize(stmt);
        }
        if (sqlite3_prepare_v2(db, "SELECT id, name, common, kind FROM decks", -1, &stmt, nullptr) == SQLITE_OK)
        {
            while (sqlite3_step(stmt) == SQLITE_ROW)
            {
                long long id = sqlite3_column_int64(stmt, 0);
                const unsigned char *nameText = sqlite3_column_text(stmt, 1);
                if (!nameText)
                    continue;
                std::string name(reinterpret_cast<const char *>(nameText));
                std::vector<std::string> parts;
                size_t start = 0;
                while (start <= name.size())
                {
                    size_t sep = name.find('\x1f', start);
                    if (sep == std::string::npos)
                    {
                        parts.push_back(name.substr(start));
                        break;
                    }
                    parts.push_back(name.substr(start, sep - start));
                    start = sep + 1;
                }
                if (parts.empty())
                    continue;
                if (id == 1 && defaultCards == 0 && parts.size() == 1 && parts[0] == "Default")
                    continue;
                DeckEntry entry;
                entry.id = id;
                entry.full = name;
                entry.leaf = parts.back();
                entry.depth = static_cast<int>(parts.size()) - 1;
                const unsigned char *commonBlob = static_cast<const unsigned char *>(sqlite3_column_blob(stmt, 2));
                int commonBytes = sqlite3_column_bytes(stmt, 2);
                if (commonBlob && commonBytes > 0)
                {
                    std::vector<ProtoField> commonFields;
                    if (parseProtoFields(std::string(reinterpret_cast<const char *>(commonBlob), static_cast<size_t>(commonBytes)), commonFields))
                    {
                        for (const auto &f : commonFields)
                        {
                            if (f.number == 1 && f.wire == 0)
                                entry.collapsed = f.varint != 0;
                        }
                    }
                }
                const unsigned char *kindBlob = static_cast<const unsigned char *>(sqlite3_column_blob(stmt, 3));
                int kindBytes = sqlite3_column_bytes(stmt, 3);
                if (kindBlob && kindBytes > 0)
                {
                    std::vector<ProtoField> kindFields;
                    if (parseProtoFields(std::string(reinterpret_cast<const char *>(kindBlob), static_cast<size_t>(kindBytes)), kindFields))
                    {
                        for (const auto &f : kindFields)
                        {
                            if (f.number == 2 && f.wire == 2)
                                entry.filtered = true;
                            else if (f.number == 1 && f.wire == 2)
                            {
                                std::vector<ProtoField> normalFields;
                                if (parseProtoFields(f.payload, normalFields))
                                {
                                    for (const auto &nf : normalFields)
                                    {
                                        if (nf.number == 1 && nf.wire == 0)
                                            entry.configId = static_cast<long long>(nf.varint);
                                    }
                                }
                            }
                        }
                    }
                }
                entries.push_back(std::move(entry));
            }
            sqlite3_finalize(stmt);
        }
        decksQueryMs = perfElapsedMs(decksStart);
        auto readConfigString = [&](const char *key) -> std::string
        {
            std::string out;
            sqlite3_stmt *s = nullptr;
            if (sqlite3_prepare_v2(db, "SELECT val FROM config WHERE key=?", -1, &s, nullptr) == SQLITE_OK)
            {
                sqlite3_bind_text(s, 1, key, -1, SQLITE_TRANSIENT);
                if (sqlite3_step(s) == SQLITE_ROW)
                {
                    const unsigned char *value = sqlite3_column_text(s, 0);
                    int bytes = sqlite3_column_bytes(s, 0);
                    if (value && bytes > 0)
                        out.assign(reinterpret_cast<const char *>(value), static_cast<size_t>(bytes));
                }
                sqlite3_finalize(s);
            }
            return out;
        };
        auto parseConfigInt = [](const std::string &text, int fallback) -> int
        {
            if (text.empty())
                return fallback;
            char *end = nullptr;
            long long value = std::strtoll(text.c_str(), &end, 10);
            if (end == text.c_str())
                return fallback;
            return static_cast<int>(value);
        };
        const int collapseSeconds = parseConfigInt(readConfigString("collapseTime"), 1200);
        const int rolloverHour = parseConfigInt(readConfigString("rollover"), 4);
        std::map<long long, std::string> deckConfigNames;
        if (sqlite3_prepare_v2(db, "SELECT id, name FROM deck_config", -1, &stmt, nullptr) == SQLITE_OK)
        {
            while (sqlite3_step(stmt) == SQLITE_ROW)
            {
                const unsigned char *text = sqlite3_column_text(stmt, 1);
                if (text)
                    deckConfigNames[sqlite3_column_int64(stmt, 0)] = reinterpret_cast<const char *>(text);
            }
            sqlite3_finalize(stmt);
        }
        std::time_t nowSecs = std::time(nullptr);
        long long repeatCutoff = static_cast<long long>(nowSecs) + collapseSeconds;
        long long todayStartMs = 0;
        {
            struct tm nowTm;
            std::memset(&nowTm, 0, sizeof(nowTm));
            localtime_r(&nowSecs, &nowTm);
            struct tm dayStart = nowTm;
            dayStart.tm_hour = rolloverHour;
            dayStart.tm_min = 0;
            dayStart.tm_sec = 0;
            std::time_t dayStartSecs = std::mktime(&dayStart);
            if (dayStartSecs > nowSecs)
                dayStartSecs -= 86400;
            todayStartMs = static_cast<long long>(dayStartSecs) * 1000;
        }
        cfgMs = perfElapsedMs(decksStart);
        struct DirectCardStats
        {
            int cards = 0;
            int typeNew = 0;
            int typeLearn = 0;
            int typeReview = 0;
            int unseen = 0;
            int learningNow = 0;
            int learningLaterToday = 0;
            int learningFuture = 0;
            int reviewDue = 0;
            int reviewedToday = 0;
            int dueTomorrow = 0;
            int mature = 0;
            int young = 0;
            int buried = 0;
            int suspended = 0;
        };
        std::unordered_map<long long, DirectCardStats> direct;
        std::unordered_map<long long, std::vector<int>> noteIndexesByDeck;
        std::unordered_map<long long, int> noteIndex;
        std::vector<std::pair<long long, long long>> cardDeck; // (cardId, did)，按 id 升序（cards 按 rowid 扫描）
        direct.reserve(64);
        noteIndexesByDeck.reserve(64);
        noteIndex.reserve(32768);
        cardDeck.reserve(20000);
        unsigned long long cardsHash = 1469598103934665603ULL;
        if (sqlite3_prepare_v2(db, "SELECT id, did, nid, queue, type, due, ivl FROM cards", -1, &stmt, nullptr) == SQLITE_OK)
        {
            while (sqlite3_step(stmt) == SQLITE_ROW)
            {
                long long cardId = sqlite3_column_int64(stmt, 0);
                long long did = sqlite3_column_int64(stmt, 1);
                long long nid = sqlite3_column_int64(stmt, 2);
                int queue = sqlite3_column_int(stmt, 3);
                int type = sqlite3_column_int(stmt, 4);
                long long due = sqlite3_column_int64(stmt, 5);
                int ivl = sqlite3_column_int(stmt, 6);
                cardDeck.emplace_back(cardId, did);
                long long cardPair[2] = {cardId, did};
                cardsHash = fnv1a(cardsHash, cardPair, sizeof(cardPair));
                auto &s = direct[did];
                s.cards++;
                if (type == 0)
                    s.typeNew++;
                else if (type == 1 || type == 3)
                    s.typeLearn++;
                else if (type == 2)
                    s.typeReview++;
                if (queue == 0)
                    s.unseen++;
                if (queue == -2 || queue == -3)
                    s.buried++;
                if (queue == -1)
                    s.suspended++;
                if (queue == 1)
                {
                    if (due <= repeatCutoff)
                        s.learningNow++;
                    else
                        s.learningLaterToday++;
                }
                else if (queue == 3)
                {
                    if (due <= today)
                        s.learningNow++;
                    else
                        s.learningFuture++;
                }
                if (queue == 2)
                {
                    if (due <= today)
                        s.reviewDue++;
                    if (due > 0 && due - static_cast<long long>(ivl) == today)
                        s.reviewedToday++;
                    if (ivl >= 21)
                        s.mature++;
                    if (ivl > 0 && ivl < 21)
                        s.young++;
                }
                if ((queue == 2 || queue == 3) && due == static_cast<long long>(today) + 1)
                    s.dueTomorrow++;
                auto noteIt = noteIndex.find(nid);
                int noteIdx;
                if (noteIt == noteIndex.end())
                {
                    noteIdx = static_cast<int>(noteIndex.size());
                    noteIndex.emplace(nid, noteIdx);
                }
                else
                    noteIdx = noteIt->second;
                noteIndexesByDeck[did].push_back(noteIdx);
            }
            sqlite3_finalize(stmt);
        }
        cardsMs = perfElapsedMs(decksStart);
        // cardId -> did（升序 lower_bound，避免 1.6 万条 unordered_map 节点分配）
        auto deckOfCard = [&](long long cardId) -> long long {
            auto it = std::lower_bound(cardDeck.begin(), cardDeck.end(), cardId,
                                       [](const std::pair<long long, long long> &entry, long long value) {
                                           return entry.first < value;
                                       });
            return (it != cardDeck.end() && it->first == cardId) ? it->second : 0;
        };
        std::map<long long, int> repeatedByDeck, repeatedTodayByDeck;
        {
            // revlog 累计/今日条数：缓存上次结果（内存 + anki_revlog_cache.json），
            // 作答只追加 revlog 行，所以正常情况下只读 id > 上次 maxId 的几行（<1ms）。
            // 卡片移组（cardsHash 变）、撤销/删除（count 对不上）、跨天或同步全量变化时
            // 退回到一次 join 全量统计（~90ms）。
            if (!revlogCountsLoaded)
                loadRevlogCounts();
            long long revlogCount = 0, revlogMaxId = 0;
            sqlite3_stmt *s = nullptr;
            if (sqlite3_prepare_v2(db, "SELECT COUNT(*) FROM revlog", -1, &s, nullptr) == SQLITE_OK)
            {
                if (sqlite3_step(s) == SQLITE_ROW)
                    revlogCount = sqlite3_column_int64(s, 0);
                sqlite3_finalize(s);
            }
            if (sqlite3_prepare_v2(db, "SELECT IFNULL(MAX(id),0) FROM revlog", -1, &s, nullptr) == SQLITE_OK)
            {
                if (sqlite3_step(s) == SQLITE_ROW)
                    revlogMaxId = sqlite3_column_int64(s, 0);
                sqlite3_finalize(s);
            }
            bool reuse = revlogCounts.valid && revlogCounts.cardsHash == cardsHash &&
                         revlogCounts.todayStartMs == todayStartMs &&
                         revlogMaxId >= revlogCounts.maxId && revlogCount >= revlogCounts.count;
            long long newRevlogRows = 0;
            if (reuse)
            {
                if (sqlite3_prepare_v2(db, "SELECT COUNT(*) FROM revlog WHERE id > ?", -1, &s, nullptr) == SQLITE_OK)
                {
                    sqlite3_bind_int64(s, 1, revlogCounts.maxId);
                    if (sqlite3_step(s) == SQLITE_ROW)
                        newRevlogRows = sqlite3_column_int64(s, 0);
                    sqlite3_finalize(s);
                }
                if (revlogCount - revlogCounts.count != newRevlogRows)
                    reuse = false;
            }
            if (reuse)
            {
                repeatedByDeck = revlogCounts.repeated;
                repeatedTodayByDeck = revlogCounts.repeatedToday;
                if (newRevlogRows > 0)
                {
                    if (sqlite3_prepare_v2(db, "SELECT id, cid FROM revlog WHERE id > ?", -1, &s, nullptr) == SQLITE_OK)
                    {
                        sqlite3_bind_int64(s, 1, revlogCounts.maxId);
                        while (sqlite3_step(s) == SQLITE_ROW)
                        {
                            long long rowId = sqlite3_column_int64(s, 0);
                            long long cid = sqlite3_column_int64(s, 1);
                            long long did = deckOfCard(cid);
                            if (did == 0)
                                continue;
                            repeatedByDeck[did] += 1;
                            if (rowId > todayStartMs)
                                repeatedTodayByDeck[did] += 1;
                        }
                        sqlite3_finalize(s);
                    }
                }
                revlogCounts.cardsHash = cardsHash;
                revlogCounts.count = revlogCount;
                revlogCounts.maxId = revlogMaxId;
                revlogCounts.todayStartMs = todayStartMs;
                revlogCounts.repeated = repeatedByDeck;
                revlogCounts.repeatedToday = repeatedTodayByDeck;
                revlogCounts.valid = true;
                revlogCountsLoaded = true;
                if (newRevlogRows > 0)
                    saveRevlogCounts();
            }
            else
            {
                if (sqlite3_prepare_v2(db, "SELECT c.did, COUNT(*) FROM revlog r JOIN cards c ON c.id = r.cid GROUP BY c.did", -1, &s, nullptr) == SQLITE_OK)
                {
                    while (sqlite3_step(s) == SQLITE_ROW)
                        repeatedByDeck[sqlite3_column_int64(s, 0)] = sqlite3_column_int(s, 1);
                    sqlite3_finalize(s);
                }
                // 今日复习数只看今天的 revlog 行（走 id 主键范围扫描，几百行）。
                if (sqlite3_prepare_v2(db, "SELECT id, cid FROM revlog WHERE id > ?", -1, &s, nullptr) == SQLITE_OK)
                {
                    sqlite3_bind_int64(s, 1, todayStartMs);
                    while (sqlite3_step(s) == SQLITE_ROW)
                    {
                        long long rowId = sqlite3_column_int64(s, 0);
                        long long cid = sqlite3_column_int64(s, 1);
                        long long did = deckOfCard(cid);
                        if (did == 0)
                            continue;
                        if (rowId > todayStartMs)
                            repeatedTodayByDeck[did] += 1;
                    }
                    sqlite3_finalize(s);
                }
                revlogCounts = RevlogCountsCache();
                revlogCounts.valid = true;
                revlogCounts.cardsHash = cardsHash;
                revlogCounts.count = revlogCount;
                revlogCounts.maxId = revlogMaxId;
                revlogCounts.todayStartMs = todayStartMs;
                revlogCounts.repeated = repeatedByDeck;
                revlogCounts.repeatedToday = repeatedTodayByDeck;
                revlogCountsLoaded = true;
                saveRevlogCounts();
            }
        }
        revlogMs = perfElapsedMs(decksStart);
        revlogMs = perfElapsedMs(decksStart);
        sqlite3_close(db);
        closeMs = perfElapsedMs(decksStart);
        sqlMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - decksStart).count();
        std::sort(entries.begin(), entries.end(), [](const DeckEntry &a, const DeckEntry &b) {
            return a.full < b.full;
        });
        std::map<long long, std::string> deckFullNames;
        for (const auto &entry : entries)
            deckFullNames[entry.id] = entry.full;
        // 统计牌组子树的笔记数：以前每个牌组都把子树的 nid 拷进 vector 再排序去重，
        // 46 个牌组在设备上要花近 200ms。改成全局 nid→下标 + 标记数组，只做一次
        // 线性扫描。
        std::vector<int> noteSeen(noteIndex.size(), 0);
        int noteStamp = 0;
        prepMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - decksStart).count();
        for (auto &entry : entries)
        {
            auto inSubtree = [&](long long deckId) -> bool
            {
                auto it = deckFullNames.find(deckId);
                if (it == deckFullNames.end())
                    return false;
                const std::string &cardDeckName = it->second;
                return cardDeckName == entry.full ||
                       (cardDeckName.size() > entry.full.size() && cardDeckName.compare(0, entry.full.size(), entry.full) == 0 && cardDeckName[entry.full.size()] == '\x1f');
            };
            // 一次遍历同时累加所有字段；以前每个字段都单独遍历一遍 direct，
            // 46 个牌组 × 16 个字段在设备上会多花上百毫秒。
            DirectCardStats totals;
            for (const auto &pair : direct)
            {
                if (!inSubtree(pair.first))
                    continue;
                const DirectCardStats &s = pair.second;
                totals.cards += s.cards;
                totals.typeNew += s.typeNew;
                totals.typeLearn += s.typeLearn;
                totals.typeReview += s.typeReview;
                totals.unseen += s.unseen;
                totals.learningNow += s.learningNow;
                totals.learningLaterToday += s.learningLaterToday;
                totals.learningFuture += s.learningFuture;
                totals.reviewDue += s.reviewDue;
                totals.reviewedToday += s.reviewedToday;
                totals.dueTomorrow += s.dueTomorrow;
                totals.mature += s.mature;
                totals.young += s.young;
                totals.buried += s.buried;
                totals.suspended += s.suspended;
            }
            int repeatedSum = 0;
            for (const auto &pair : repeatedByDeck)
            {
                if (inSubtree(pair.first))
                    repeatedSum += pair.second;
            }
            int repeatedTodaySum = 0;
            for (const auto &pair : repeatedTodayByDeck)
            {
                if (inSubtree(pair.first))
                    repeatedTodaySum += pair.second;
            }
            entry.total = totals.cards;
            entry.newTotal = totals.typeNew;
            entry.learnTotal = totals.typeLearn;
            entry.reviewTotal = totals.typeReview;
            entry.unseen = totals.unseen;
            entry.buriedCount = totals.buried;
            entry.suspended = totals.suspended;
            entry.learningNow = totals.learningNow;
            entry.learningLaterToday = totals.learningLaterToday;
            entry.learningFuture = totals.learningFuture;
            entry.learningLater = entry.learningLaterToday + entry.learningFuture;
            entry.learningCard = entry.learningNow + entry.learningLater;
            entry.reviewDue = totals.reviewDue;
            entry.reviewedToday = totals.reviewedToday;
            entry.dueTomorrow = totals.dueTomorrow;
            entry.mature = totals.mature;
            entry.young = totals.young;
            entry.repeated = repeatedSum;
            entry.repeatedToday = repeatedTodaySum;
            entry.doneToday = entry.repeatedToday;
            if (entry.filtered)
                entry.presetName = "Filtered";
            else
            {
                auto configIt = deckConfigNames.find(entry.configId);
                entry.presetName = configIt != deckConfigNames.end() ? configIt->second : "Default";
            }
            ++noteStamp;
            int noteCount = 0;
            for (const auto &pair : noteIndexesByDeck)
            {
                if (!inSubtree(pair.first))
                    continue;
                for (int index : pair.second)
                {
                    if (noteSeen[index] != noteStamp)
                    {
                        noteSeen[index] = noteStamp;
                        ++noteCount;
                    }
                }
            }
            entry.notes = noteCount;
        }
        statsMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - decksStart).count();
        const std::time_t cacheNow = std::time(nullptr);
        const bool useCache = deckCountCacheValid && (cacheNow - deckCountCacheTime) < 30;
        if (!useCache)
        {
            deckCountCache.clear();
            // 旧实现为每个牌组调用一次 anki_get_due_counts，每次都切换当前牌组并
            // 重建调度队列；46 个牌组在设备上要好几秒。牌组树的计数本来就是
            // 所有牌组一次算好的，调用一次 anki_get_decks 即可。
            bool treeCountsLoaded = false;
            try
            {
                json tree = callBackend("getDecks", [&]() { return fnGetDecks(); });
                if (tree.is_array())
                {
                    for (const auto &item : tree)
                    {
                        if (!item.is_object())
                            continue;
                        long long id = jsonToInt64(item.value("id", json(0)));
                        if (id == 0)
                            continue;
                        DeckCountEntry cached;
                        cached.newCount = static_cast<int>(jsonToInt64(item.value("newCount", json(0))));
                        cached.learnCount = static_cast<int>(jsonToInt64(item.value("learnCount", json(0))));
                        cached.reviewCount = static_cast<int>(jsonToInt64(item.value("reviewCount", json(0))));
                        deckCountCache[id] = cached;
                    }
                    treeCountsLoaded = !deckCountCache.empty();
                }
            }
            catch (const std::exception &exception)
            {
                DebugLog::kv("anki-rust:deck-tree-error", exception.what());
            }
            if (!treeCountsLoaded)
            {
                for (const auto &entry : entries)
                {
                    DeckCountEntry cached;
                    try
                    {
                        json counts = callI64("getDeckCounts", fnGetDueCounts, entry.id);
                        cached.newCount = static_cast<int>(jsonToInt64(counts.value("new", json(0))));
                        cached.learnCount = static_cast<int>(jsonToInt64(counts.value("learn", json(0))));
                        cached.reviewCount = static_cast<int>(jsonToInt64(counts.value("review", json(0))));
                    }
                    catch (const std::exception &exception)
                    {
                        DebugLog::kv("anki-rust:deck-count-error", std::to_string(entry.id) + ": " + exception.what());
                    }
                    deckCountCache[entry.id] = cached;
                }
            }
            deckCountCacheValid = true;
            deckCountCacheTime = cacheNow;
        }
        countsMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - decksStart).count();
        for (auto &entry : entries)
        {
            auto it = deckCountCache.find(entry.id);
            if (it != deckCountCache.end())
            {
                entry.newCount = it->second.newCount;
                entry.learnCount = it->second.learnCount;
                entry.reviewCount = it->second.reviewCount;
            }
            entry.unseenLater = std::max(0, entry.unseen - entry.newCount);
            entry.reviewLater = std::max(0, entry.reviewDue - entry.reviewCount);
            entry.todayCount = entry.newCount + entry.learningNow + entry.learningLaterToday + entry.reviewCount;
        }
        Bson::array arr;
        for (const auto &entry : entries)
        {
            Bson::object o;
            o["id"] = Bson(static_cast<double>(entry.id));
            o["name"] = Bson(entry.leaf);
            o["presetName"] = Bson(entry.presetName);
            o["depth"] = Bson(entry.depth);
            o["newCount"] = Bson(entry.newCount);
            o["learnCount"] = Bson(entry.learnCount);
            o["reviewCount"] = Bson(entry.reviewCount);
            o["buriedCount"] = Bson(entry.buriedCount);
            o["newTotal"] = Bson(entry.newTotal);
            o["learnTotal"] = Bson(entry.learnTotal);
            o["reviewTotal"] = Bson(entry.reviewTotal);
            o["total"] = Bson(entry.total);
            o["doneToday"] = Bson(entry.doneToday);
            o["suspended"] = Bson(entry.suspended);
            o["unseen"] = Bson(entry.unseen);
            o["unseenLater"] = Bson(entry.unseenLater);
            o["learningNow"] = Bson(entry.learningNow);
            o["learningLaterToday"] = Bson(entry.learningLaterToday);
            o["learningFuture"] = Bson(entry.learningFuture);
            o["learningLater"] = Bson(entry.learningLater);
            o["learningCard"] = Bson(entry.learningCard);
            o["reviewDue"] = Bson(entry.reviewDue);
            o["reviewLater"] = Bson(entry.reviewLater);
            o["reviewedToday"] = Bson(entry.reviewedToday);
            o["repeatedToday"] = Bson(entry.repeatedToday);
            o["repeated"] = Bson(entry.repeated);
            o["dueTomorrow"] = Bson(entry.dueTomorrow);
            o["mature"] = Bson(entry.mature);
            o["young"] = Bson(entry.young);
            o["notes"] = Bson(entry.notes);
            o["todayCount"] = Bson(entry.todayCount);
            o["collapsed"] = Bson(entry.collapsed);
            o["filtered"] = Bson(entry.filtered);
            arr.push_back(Bson(o));
        }
        DebugLog::kvi("anki-rust:decks", static_cast<long long>(arr.size()));
        buildMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - decksStart).count();
        DebugLog::kv("anki-rust:decks-phase", "sql=" + std::to_string(sqlMs) + " sig=" + std::to_string(sigMs) + " prep=" + std::to_string(prepMs) + " stats=" + std::to_string(statsMs) + " counts=" + std::to_string(countsMs) + " build=" + std::to_string(buildMs) + " decksq=" + std::to_string(decksQueryMs) + " cfg=" + std::to_string(cfgMs) + " cards=" + std::to_string(cardsMs) + " revlog=" + std::to_string(revlogMs) + " close=" + std::to_string(closeMs));
        cachedDecksResult = Bson(arr);
        decksResultValid = true;
        decksResultDirty = false;
        decksResultTime = cacheCheckTime;
        cachedDecksCount = static_cast<int>(arr.size());
        if (!diskSignature.empty())
        {
            std::ofstream cacheOut(DECKS_CACHE_PATH, std::ios::binary | std::ios::trunc);
            bool wrote = false;
            if (cacheOut)
            {
                cacheOut << diskSignature << '|' << static_cast<long long>(cacheCheckTime) << '\n' << cachedDecksResult.dump();
                wrote = static_cast<bool>(cacheOut);
            }
            (void)wrote;
        }
        return cachedDecksResult;
    }

    void addCardInfo(Bson::object &o, long long cardId)
    {
        sqlite3 *db = nullptr;
        ensureRawAnchor();
        if (sqlite3_open_v2(COLLECTION_PATH, &db, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK)
        {
            if (db)
                sqlite3_close(db);
            return;
        }
        sqlite3_busy_timeout(db, 2000);
        sqlite3_stmt *stmt = nullptr;
        long long noteId = 0;
        long long deckId = 0;
        long long mid = 0;
        int ord = 0;
        std::string dataText;
        std::string deckPath;
        bool filtered = false;
        long long configId = 1;
        if (sqlite3_prepare_v2(db, "SELECT c.data, n.tags, c.nid, c.did, c.ord, n.mid, d.name, d.kind FROM cards c JOIN notes n ON c.nid=n.id JOIN decks d ON c.did=d.id WHERE c.id=?", -1, &stmt, nullptr) == SQLITE_OK)
        {
            sqlite3_bind_int64(stmt, 1, cardId);
            if (sqlite3_step(stmt) == SQLITE_ROW)
            {
                const unsigned char *data = sqlite3_column_text(stmt, 0);
                const unsigned char *tags = sqlite3_column_text(stmt, 1);
                noteId = sqlite3_column_int64(stmt, 2);
                deckId = sqlite3_column_int64(stmt, 3);
                ord = sqlite3_column_int(stmt, 4);
                mid = sqlite3_column_int64(stmt, 5);
                const unsigned char *deckName = sqlite3_column_text(stmt, 6);
                const unsigned char *kindBlob = static_cast<const unsigned char *>(sqlite3_column_blob(stmt, 7));
                int kindBytes = sqlite3_column_bytes(stmt, 7);
                if (data)
                    dataText.assign(reinterpret_cast<const char *>(data));
                if (tags)
                    o["tags"] = Bson(reinterpret_cast<const char *>(tags));
                if (deckName)
                {
                    std::string raw(reinterpret_cast<const char *>(deckName));
                    std::string cleaned;
                    for (size_t i = 0; i < raw.size();)
                    {
                        unsigned char c = static_cast<unsigned char>(raw[i]);
                        if (c == 0x1f)
                        {
                            cleaned += "::";
                            ++i;
                        }
                        else if (c == 0xE2 && i + 2 < raw.size() &&
                                 static_cast<unsigned char>(raw[i + 1]) == 0x80 &&
                                 static_cast<unsigned char>(raw[i + 2]) == 0x8B)
                        {
                            i += 3;
                        }
                        else
                        {
                            cleaned.push_back(raw[i]);
                            ++i;
                        }
                    }
                    deckPath = cleaned;
                }
                if (kindBlob && kindBytes > 0)
                {
                    std::vector<ProtoField> kindFields;
                    if (parseProtoFields(std::string(reinterpret_cast<const char *>(kindBlob), static_cast<size_t>(kindBytes)), kindFields))
                    {
                        for (const auto &f : kindFields)
                        {
                            if (f.number == 2 && f.wire == 2)
                                filtered = true;
                            else if (f.number == 1 && f.wire == 2)
                            {
                                std::vector<ProtoField> normalFields;
                                if (parseProtoFields(f.payload, normalFields))
                                {
                                    for (const auto &nf : normalFields)
                                    {
                                        if (nf.number == 1 && nf.wire == 0 && nf.varint > 0)
                                            configId = static_cast<long long>(nf.varint);
                                    }
                                }
                            }
                        }
                    }
                }
            }
            sqlite3_finalize(stmt);
        }
        o["noteId"] = Bson(static_cast<double>(noteId));
        o["deckId"] = Bson(static_cast<double>(deckId));
        o["ord"] = Bson(ord);
        o["addedTime"] = Bson(static_cast<double>(cardId));
        if (!deckPath.empty())
            o["fullDeckName"] = Bson(deckPath);
        if (filtered)
            o["presetName"] = Bson(std::string("Filtered"));
        else
        {
            sqlite3_stmt *cfgStmt = nullptr;
            if (sqlite3_prepare_v2(db, "SELECT name FROM deck_config WHERE id=?", -1, &cfgStmt, nullptr) == SQLITE_OK)
            {
                sqlite3_bind_int64(cfgStmt, 1, configId);
                if (sqlite3_step(cfgStmt) == SQLITE_ROW)
                {
                    const unsigned char *cfgName = sqlite3_column_text(cfgStmt, 0);
                    if (cfgName)
                        o["presetName"] = Bson(reinterpret_cast<const char *>(cfgName));
                }
                sqlite3_finalize(cfgStmt);
            }
        }
        if (mid > 0)
        {
            sqlite3_stmt *ntStmt = nullptr;
            if (sqlite3_prepare_v2(db, "SELECT name FROM notetypes WHERE id=?", -1, &ntStmt, nullptr) == SQLITE_OK)
            {
                sqlite3_bind_int64(ntStmt, 1, mid);
                if (sqlite3_step(ntStmt) == SQLITE_ROW)
                {
                    const unsigned char *ntName = sqlite3_column_text(ntStmt, 0);
                    if (ntName)
                        o["noteType"] = Bson(reinterpret_cast<const char *>(ntName));
                }
                sqlite3_finalize(ntStmt);
            }
        }
        bool hasStability = false;
        double stability = 0.0;
        long long latestReview = 0;
        if (!dataText.empty())
        {
            json data = json::parse(dataText, nullptr, false);
            if (!data.is_discarded() && data.is_object())
            {
                if (data.contains("s") && data["s"].is_number())
                {
                    stability = data["s"].get<double>();
                    hasStability = true;
                    o["fsrsStability"] = Bson(stability);
                }
                if (data.contains("d") && data["d"].is_number())
                    o["fsrsDifficulty"] = Bson(data["d"].get<double>());
                if (data.contains("dr") && data["dr"].is_number())
                    o["desiredRetention"] = Bson(data["dr"].get<double>());
                if (data.contains("pos") && data["pos"].is_number())
                    o["position"] = Bson(static_cast<int>(data["pos"].get<double>()));
                if (data.contains("cd"))
                {
                    std::string cdText;
                    if (data["cd"].is_string())
                        cdText = data["cd"].get<std::string>();
                    else if (data["cd"].is_object())
                        cdText = data["cd"].dump();
                    if (!cdText.empty())
                    {
                        json cd = json::parse(cdText, nullptr, false);
                        if (!cd.is_discarded() && cd.is_object())
                        {
                            std::string joined;
                            for (auto it = cd.begin(); it != cd.end(); ++it)
                            {
                                if (!joined.empty())
                                    joined += ", ";
                                joined += it.key() + "=";
                                if (it.value().is_string())
                                    joined += it.value().get<std::string>();
                                else
                                    joined += it.value().dump();
                            }
                            o["customData"] = Bson(joined);
                        }
                        else
                            o["customData"] = Bson(cdText);
                    }
                }
            }
        }
        std::string sql = "SELECT MIN(id), MAX(id), COUNT(*), COALESCE(SUM(time), 0), COALESCE(SUM(CASE WHEN time > 0 THEN 1 ELSE 0 END), 0) FROM revlog WHERE cid=?";
        if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) == SQLITE_OK)
        {
            sqlite3_bind_int64(stmt, 1, cardId);
            if (sqlite3_step(stmt) == SQLITE_ROW && sqlite3_column_type(stmt, 0) != SQLITE_NULL)
            {
                long long firstReview = sqlite3_column_int64(stmt, 0);
                latestReview = sqlite3_column_int64(stmt, 1);
                int reviewLogCount = sqlite3_column_int(stmt, 2);
                long long totalTimeMs = sqlite3_column_int64(stmt, 3);
                int timeCount = sqlite3_column_int(stmt, 4);
                o["firstReviewTime"] = Bson(static_cast<double>(firstReview));
                o["latestReviewTime"] = Bson(static_cast<double>(latestReview));
                o["reviewLogCount"] = Bson(reviewLogCount);
                o["totalTimeMs"] = Bson(static_cast<double>(totalTimeMs));
                o["averageTimeMs"] = Bson(timeCount > 0 ? static_cast<double>(totalTimeMs) / timeCount : 0.0);
            }
            sqlite3_finalize(stmt);
        }
        o["daysElapsed"] = Bson(currentDaysElapsed());
        if (hasStability && stability > 0.0 && latestReview > 0)
        {
            long long nowMs = static_cast<long long>(std::time(nullptr)) * 1000;
            double elapsedDays = static_cast<double>(std::max(0LL, nowMs - latestReview)) / 86400000.0;
            const double decay = 0.5;
            const double factor = std::pow(0.9, 1.0 / -decay) - 1.0;
            double retrievability = std::pow(elapsedDays / stability * factor + 1.0, -decay);
            if (std::isfinite(retrievability))
                o["retrievability"] = Bson(retrievability);
        }
        sqlite3_close(db);
    }

    Bson cardFromJson(const json &item, bool withInfo)
    {
        Bson::object o;
        long long cardId = jsonToInt64(item.value("id", json(0)));
        o["id"] = Bson(static_cast<double>(cardId));
        long long cardType = jsonToInt64(item.contains("ctype") ? item["ctype"] : item.value("cardType", json(0)));
        o["cardType"] = Bson(static_cast<int>(cardType));
        o["deckName"] = Bson(jsonToString(item.contains("deck_name") ? item["deck_name"] : item.value("deckName", json(""))));
        if (item.contains("deck_id"))
            o["deckId"] = Bson(static_cast<double>(jsonToInt64(item["deck_id"])));
        o["question"] = Bson(jsonToString(item.value("question", json(""))));
        o["answer"] = Bson(jsonToString(item.value("answer", json(""))));
        o["css"] = Bson(jsonToString(item.value("css", json(""))));
        o["reps"] = Bson(static_cast<int>(jsonToInt64(item.value("reps", json(0)))));
        o["lapses"] = Bson(static_cast<int>(jsonToInt64(item.value("lapses", json(0)))));
        long long ivl = jsonToInt64(item.value("ivl", json(0)));
        o["interval"] = Bson(static_cast<int>(ivl));
        o["due"] = Bson(static_cast<double>(jsonToInt64(item.value("due", json(0)))));
        o["queue"] = Bson(static_cast<int>(jsonToInt64(item.value("queue", json(0)))));
        if (item.contains("new_count"))
            o["newCount"] = Bson(static_cast<int>(jsonToInt64(item["new_count"])));
        if (item.contains("learning_count"))
            o["learnCount"] = Bson(static_cast<int>(jsonToInt64(item["learning_count"])));
        if (item.contains("review_count"))
            o["reviewCount"] = Bson(static_cast<int>(jsonToInt64(item["review_count"])));
        if (item.contains("newCount"))
            o["newCount"] = Bson(static_cast<int>(jsonToInt64(item["newCount"])));
        if (item.contains("learnCount"))
            o["learnCount"] = Bson(static_cast<int>(jsonToInt64(item["learnCount"])));
        if (item.contains("reviewCount"))
            o["reviewCount"] = Bson(static_cast<int>(jsonToInt64(item["reviewCount"])));
        if (withInfo)
            addCardInfo(o, cardId);
        return Bson(o);
    }

    Bson dueCards(long long deckId, long long limit)
    {
        if (limit == 1)
        {
            // 只取一张时走 get_next_card：旧内核的 getDueCards 会把整个队列的
            // 每张卡都渲染一遍，复习页首次打开会因此慢好几秒。
            json data = callI64("getNextDueCard", fnGetNextCard, deckId, false);
            activeDeckId = deckId;
            queuePrimed = true;
            Bson::array arr;
            if (data.is_object() && data.contains("id") && jsonToInt64(data["id"]) != 0)
                arr.push_back(cardFromJson(data, false));
            DebugLog::kvi("anki-rust:due-cards", static_cast<long long>(arr.size()));
            return Bson(arr);
        }
        json data;
        if (limit > 0 && fnGetDueCardsLimit)
            data = callBackend("getDueCardsLimit", [&]() { return fnGetDueCardsLimit(deckId, limit); }, false);
        else
            data = callI64("getDueCards", fnGetDueCards, deckId);
        activeDeckId = deckId;
        queuePrimed = true;
        Bson::array arr;
        if (data.is_array())
        {
            long long converted = 0;
            for (const auto &item : data)
            {
                if (limit > 0 && converted >= limit)
                    break;
                arr.push_back(cardFromJson(item, false));
                ++converted;
            }
            DebugLog::kvi("anki-rust:due-cards", static_cast<long long>(arr.size()));
        }
        return Bson(arr);
    }

    Bson dueCount(long long deckId)
    {
        json data = callI64("getDueCount", fnGetDueCounts, deckId);
        Bson::object o;
        long long newCount = jsonToInt64(data.value("new", json(0)));
        long long learnCount = jsonToInt64(data.value("learn", json(0)));
        long long reviewCount = jsonToInt64(data.value("review", json(0)));
        o["new"] = Bson(static_cast<int>(newCount));
        o["learn"] = Bson(static_cast<int>(learnCount));
        o["review"] = Bson(static_cast<int>(reviewCount));
        DebugLog::kv("anki-rust:counts", "new=" + std::to_string(newCount) + " learn=" + std::to_string(learnCount) + " review=" + std::to_string(reviewCount));
        return Bson(o);
    }

    Bson nextDueCard(long long deckId, long long excludeCardId)
    {
        json data = callI64("getNextDueCard", fnGetNextCard, deckId, false);
        long long resultId = 0;
        if (data.is_object() && data.contains("id"))
            resultId = jsonToInt64(data["id"]);
        if (resultId != 0 && resultId != excludeCardId)
        {
            activeDeckId = deckId;
            queuePrimed = true;
            return cardFromJson(data, false);
        }

        // 内核队列在 suspend/bury/undo 后可能仍返回刚才那张卡；退回到按 due 列表取下一张。
        json due;
        if (fnGetDueCardsLimit)
            due = callBackend("getDueCardsLimit", [&]() { return fnGetDueCardsLimit(deckId, 2); }, false);
        else
            due = callI64("getDueCards", fnGetDueCards, deckId);
        activeDeckId = deckId;
        queuePrimed = true;
        if (due.is_array())
        {
            for (const auto &item : due)
            {
                long long id = jsonToInt64(item.value("id", json(0)));
                if (id != 0 && id != excludeCardId)
                    return cardFromJson(item, false);
            }
        }
        return Bson();
    }

    Bson card(long long cardId)
    {
        json data = callI64("getCard", fnGetCard, cardId);
        return cardFromJson(data, true);
    }

    void primeForCard(long long cardId)
    {
        if (queuePrimed)
            return;
        long long deckId = activeDeckId > 0 ? activeDeckId : deckIdOfCard(cardId);
        if (deckId > 0)
        {
            callI64("primeDueCounts", fnGetDueCounts, deckId, false);
            activeDeckId = deckId;
            queuePrimed = true;
        }
    }

    Bson answer(long long cardId, unsigned char ease, long long elapsedMs = -1)
    {
        const auto answerStart = std::chrono::steady_clock::now();
        primeForCard(cardId);
        const long long afterPrimeMs = perfElapsedMs(answerStart);
        const long long callStartMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        const bool elapsedHandledByBackend = fnAnswerCardWithTime != nullptr && elapsedMs >= 0;
        auto revlogCommittedSince = [&](long long sinceMs) -> bool
        {
            bool committed = false;
            sqlite3 *db = nullptr;
            ensureRawAnchor();
            if (sqlite3_open_v2(COLLECTION_PATH, &db, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK)
            {
                sqlite3_busy_timeout(db, 1000);
                sqlite3_stmt *stmt = nullptr;
                if (sqlite3_prepare_v2(db, "SELECT 1 FROM revlog WHERE cid=? AND id>=? LIMIT 1", -1, &stmt, nullptr) == SQLITE_OK)
                {
                    sqlite3_bind_int64(stmt, 1, cardId);
                    sqlite3_bind_int64(stmt, 2, sinceMs);
                    committed = sqlite3_step(stmt) == SQLITE_ROW;
                    sqlite3_finalize(stmt);
                }
                sqlite3_close(db);
            }
            return committed;
        };
        json data;
        for (int attempt = 0; attempt < 2; ++attempt)
        {
            try
            {
                data = callAnswer(cardId, ease, elapsedMs);
                break;
            }
            catch (const std::exception &exception)
            {
                // 偶发 InvalidInput 来自「卡片状态在两次 RPC 之间变化」：
                // 例如学习卡刚好跨过到期时间，或正在结算时状态被刷新。
                // ProtoError 则是后端 RPC 的协议编解码偶发失败（旧内核只返回
                // 错误类型名）。两者重新读取一次状态再提交即可，用户手动重试
                // 也是这个效果。
                std::string message = exception.what();
                bool stateConflict = message.find("InvalidInput") != std::string::npos ||
                                     message.find("card was modified") != std::string::npos ||
                                     message.find("not at top of queue") != std::string::npos;
                bool protoError = message.find("ProtoError") != std::string::npos;
                if (attempt == 0 && (stateConflict || protoError))
                {
                    if (protoError && revlogCommittedSince(callStartMs - 2000))
                    {
                        // 极少数情况下后端已经写入 revlog，只是回包解码失败；
                        // 这时不能再重试，否则同一张卡会被回答两次。
                        DebugLog::kv("anki-rust:answer-committed", "card=" + std::to_string(cardId) + " " + message);
                        data = json::object();
                        data["card_id"] = cardId;
                        data["next_ivl_days"] = 0;
                        data["next_text"] = "";
                        break;
                    }
                    DebugLog::kv("anki-rust:answer-retry", "card=" + std::to_string(cardId) + " ease=" + std::to_string(static_cast<int>(ease)) + " " + message);
                    if (protoError)
                        std::this_thread::sleep_for(std::chrono::milliseconds(30));
                    continue;
                }
                throw;
            }
        }
        if (elapsedMs >= 0 && !elapsedHandledByBackend)
        {
            RawWriteGuard guard(this);
            if (elapsedMs > 3600000)
                elapsedMs = 3600000;
            sqlite3 *db = nullptr;
            ensureRawAnchor();
            if (sqlite3_open_v2(COLLECTION_PATH, &db, SQLITE_OPEN_READWRITE, nullptr) == SQLITE_OK)
            {
                sqlite3_busy_timeout(db, 2000);
                sqlite3_stmt *stmt = nullptr;
                if (sqlite3_prepare_v2(db, "UPDATE revlog SET time=? WHERE id=(SELECT MAX(id) FROM revlog WHERE cid=?)", -1, &stmt, nullptr) == SQLITE_OK)
                {
                    sqlite3_bind_int(stmt, 1, static_cast<int>(elapsedMs));
                    sqlite3_bind_int64(stmt, 2, cardId);
                    sqlite3_step(stmt);
                    sqlite3_finalize(stmt);
                }
                sqlite3_close(db);
            }
        }
        const long long afterBackendMs = perfElapsedMs(answerStart);
        Bson::object o;
        o["card_id"] = Bson(static_cast<double>(jsonToInt64(data.value("card_id", json(cardId)))));
        o["ease"] = Bson(static_cast<int>(ease));
        o["next_ivl_days"] = Bson(static_cast<double>(jsonToInt64(data.value("next_ivl_days", json(0)))));
        std::string nextText = stripBidiControls(jsonToString(data.value("next_text", json(""))));
        o["next_text"] = Bson(nextText);
        o["nextReviewText"] = Bson(nextText);
        DebugLog::kv("anki-rust:answer", "card=" + std::to_string(cardId) + " ease=" + std::to_string(static_cast<int>(ease)) + " next=" + nextText + " time=" + std::to_string(elapsedMs));
        if (data.contains("retrievability") && data["retrievability"].is_number())
            o["retrievability"] = Bson(data["retrievability"].get<double>());
        configSet("lastAnswerTime", std::to_string(static_cast<long long>(std::time(nullptr))));
        markDeckCountsStale();
        const long long answerTotalMs = perfElapsedMs(answerStart);
        DebugLog::kv("anki-rust:answer-phase", "prime=" + std::to_string(afterPrimeMs) + " rpc=" + std::to_string(afterBackendMs - afterPrimeMs) + " post=" + std::to_string(answerTotalMs - afterBackendMs) + " total=" + std::to_string(answerTotalMs));
        return Bson(o);
    }

    bool undoAnswer()
    {
        ensureInitLocked();
        char *raw = fnUndoAnswer();
        std::string text = takeString(raw);
        json response = json::parse(text, nullptr, false);
        if (response.is_discarded())
            return false;
        if (response.value("ok", false))
        {
            queuePrimed = false;
            markDeckCountsStale();
            return true;
        }
        std::string err = response.value("error", "");
        if (err == "UndoEmpty")
            return false;
        throw std::runtime_error(friendlyError(err));
    }

    bool redoAnswer()
    {
        ensureInitLocked();
        if (!fnRedo)
            return false;
        char *raw = fnRedo();
        std::string text = takeString(raw);
        json response = json::parse(text, nullptr, false);
        if (response.is_discarded())
            return false;
        if (response.value("ok", false))
        {
            queuePrimed = false;
            markDeckCountsStale();
            return true;
        }
        std::string err = response.value("error", "");
        if (err == "UndoEmpty")
            return false;
        throw std::runtime_error(friendlyError(err));
    }

    Bson suspend(long long cardId)
    {
        primeForCard(cardId);
        callI64("suspendCard", fnSuspendCard, cardId);
        markDeckCountsStale();
        return Bson(true);
    }

    Bson bury(long long cardId)
    {
        primeForCard(cardId);
        callI64("buryCard", fnBuryCard, cardId);
        markDeckCountsStale();
        return Bson(true);
    }

    // ── 设置 ─────────────────────────────────────────────────────────────
    float defaultConfigFieldFloat(uint32_t fieldNumber)
    {
        sqlite3 *db = nullptr;
        ensureRawAnchor();
        if (sqlite3_open_v2(COLLECTION_PATH, &db, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK)
        {
            if (db)
                sqlite3_close(db);
            return 0;
        }
        float result = 0;
        sqlite3_stmt *stmt = nullptr;
        if (sqlite3_prepare_v2(db, "SELECT config FROM deck_config WHERE id=1", -1, &stmt, nullptr) == SQLITE_OK)
        {
            if (sqlite3_step(stmt) == SQLITE_ROW)
            {
                const unsigned char *blob = static_cast<const unsigned char *>(sqlite3_column_blob(stmt, 0));
                int bytes = sqlite3_column_bytes(stmt, 0);
                if (blob && bytes > 0)
                {
                    std::string raw(reinterpret_cast<const char *>(blob), static_cast<size_t>(bytes));
                    std::vector<ProtoField> fields;
                    if (parseProtoFields(raw, fields))
                    {
                        for (const auto &f : fields)
                        {
                            if (f.number == fieldNumber && f.wire == 5)
                                result = decodeFloat(f.payload);
                        }
                    }
                }
            }
            sqlite3_finalize(stmt);
        }
        sqlite3_close(db);
        return result;
    }

    std::vector<float> defaultConfigFieldFloats(uint32_t fieldNumber)
    {
        sqlite3 *db = nullptr;
        ensureRawAnchor();
        if (sqlite3_open_v2(COLLECTION_PATH, &db, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK)
        {
            if (db)
                sqlite3_close(db);
            return {};
        }
        std::vector<float> result;
        sqlite3_stmt *stmt = nullptr;
        if (sqlite3_prepare_v2(db, "SELECT config FROM deck_config WHERE id=1", -1, &stmt, nullptr) == SQLITE_OK)
        {
            if (sqlite3_step(stmt) == SQLITE_ROW)
            {
                const unsigned char *blob = static_cast<const unsigned char *>(sqlite3_column_blob(stmt, 0));
                int bytes = sqlite3_column_bytes(stmt, 0);
                if (blob && bytes > 0)
                {
                    std::string raw(reinterpret_cast<const char *>(blob), static_cast<size_t>(bytes));
                    std::vector<ProtoField> fields;
                    if (parseProtoFields(raw, fields))
                    {
                        for (const auto &f : fields)
                        {
                            if (f.number == fieldNumber && f.wire == 2)
                                result = decodePackedFloats(f.payload);
                        }
                    }
                }
            }
            sqlite3_finalize(stmt);
        }
        sqlite3_close(db);
        return result;
    }

    // 把某个设置字段写进所有 deck_config 的 Config 消息（用 protobuf wire 层替换）。
    void updateAllDeckConfigs(uint32_t fieldNumber, const std::string &encodedField, bool removeOnly = false)
    {
        RawWriteGuard guard(this);
        sqlite3 *db = nullptr;
        ensureRawAnchor();
        if (sqlite3_open_v2(COLLECTION_PATH, &db, SQLITE_OPEN_READWRITE, nullptr) != SQLITE_OK)
        {
            if (db)
                sqlite3_close(db);
            throw std::runtime_error("无法打开 Anki 集合数据库");
        }
        sqlite3_busy_timeout(db, 3000);
        std::vector<std::pair<long long, std::string>> updates;
        sqlite3_stmt *stmt = nullptr;
        if (sqlite3_prepare_v2(db, "SELECT id, config FROM deck_config WHERE id=1", -1, &stmt, nullptr) == SQLITE_OK)
        {
            while (sqlite3_step(stmt) == SQLITE_ROW)
            {
                long long id = sqlite3_column_int64(stmt, 0);
                const unsigned char *blob = static_cast<const unsigned char *>(sqlite3_column_blob(stmt, 1));
                int bytes = sqlite3_column_bytes(stmt, 1);
                if (!blob || bytes <= 0)
                    continue;
                std::string raw(reinterpret_cast<const char *>(blob), static_cast<size_t>(bytes));
                std::vector<ProtoField> fields;
                if (!parseProtoFields(raw, fields))
                    continue;
                std::string rebuilt;
                for (const auto &f : fields)
                {
                    if (f.number == fieldNumber)
                        continue;
                    rebuilt += f.raw;
                }
                if (!removeOnly)
                    rebuilt += encodedField;
                if (rebuilt != raw)
                    updates.emplace_back(id, rebuilt);
            }
            sqlite3_finalize(stmt);
        }
        sqlite3_exec(db, "BEGIN IMMEDIATE", nullptr, nullptr, nullptr);
        for (const auto &entry : updates)
        {
            if (sqlite3_prepare_v2(db, "UPDATE deck_config SET config=? WHERE id=?", -1, &stmt, nullptr) == SQLITE_OK)
            {
                sqlite3_bind_blob(stmt, 1, entry.second.data(), static_cast<int>(entry.second.size()), SQLITE_TRANSIENT);
                sqlite3_bind_int64(stmt, 2, entry.first);
                sqlite3_step(stmt);
                sqlite3_finalize(stmt);
            }
        }
        sqlite3_exec(db, "COMMIT", nullptr, nullptr, nullptr);
        sqlite3_close(db);
    }

    void restartBackendLocked()
    {
        invalidateDeckCounts();
        // 正在直接写集合库时先不重开后端，等 RawWriteGuard 结束统一重开。
        if (rawWriteDepth > 0)
            return;
        if (!initialized)
            return;
        shutdownBackend();
        try
        {
            ensureInitLocked();
        }
        catch (...)
        {
        }
    }

    void setStepsField(uint32_t fieldNumber, const std::string &raw)
    {
        std::vector<float> steps = parseSteps(raw);
        if (steps.empty())
            updateAllDeckConfigs(fieldNumber, "", true);
        else
            updateAllDeckConfigs(fieldNumber, encodePackedFloatField(fieldNumber, steps));
        restartBackendLocked();
    }

    void setRetentionField(float retention)
    {
        updateAllDeckConfigs(37, encodeFloatField(37, retention));
        restartBackendLocked();
    }

    // ── 同步 ─────────────────────────────────────────────────────────────
    bool loggedIn()
    {
        return !trim(configGet("sessionToken", "")).empty();
    }

    bool unsynced()
    {
        long long lastAnswer = std::strtoll(configGet("lastAnswerTime", "0").c_str(), nullptr, 10);
        long long lastSync = std::strtoll(configGet("lastSyncTime", "0").c_str(), nullptr, 10);
        return lastAnswer > lastSync;
    }

    Bson syncSettings()
    {
        Bson::object o;
        o["url"] = Bson(configGet("syncUrl", ""));
        o["email"] = Bson(configGet("syncEmail", ""));
        o["password"] = Bson(configGet("syncPassword", ""));
        return Bson(o);
    }

    int timerMaxSeconds()
    {
        std::string raw = trim(configGet("timerMaxSeconds", "60"));
        if (raw.empty())
            return 60;
        char *end = nullptr;
        long value = std::strtol(raw.c_str(), &end, 10);
        if (end == raw.c_str() || value < 0 || value > 3600)
            return 60;
        return static_cast<int>(value);
    }

    void setTimerMaxSeconds(int seconds)
    {
        if (seconds < 0)
            seconds = 0;
        if (seconds > 3600)
            seconds = 3600;
        configSet("timerMaxSeconds", std::to_string(seconds));
    }

    std::string storageGet(const std::string &key)
    {
        return configGet(key, "");
    }

    void storageSet(const std::string &key, const std::string &value)
    {
        configSet(key, value);
    }

    std::string persistLogin(const std::string &url, const std::string &email, const std::string &password,
                             const std::string &responseUrl, const std::string &hkey)
    {
        configSet("syncUrl", responseUrl.empty() ? url : responseUrl);
        configSet("syncEmail", email);
        configSet("syncPassword", password);
        configSet("sessionToken", hkey);
        return hkey;
    }

    json doSyncLogin(const std::string &url, const std::string &email, const std::string &password)
    {
        json data = callBackend("syncLogin", [&]() {
            return fnSyncLogin(url.c_str(), email.c_str(), password.c_str());
        });
        std::string hkey = jsonToString(data.value("hkey", json("")));
        std::string endpoint = jsonToString(data.value("endpoint", json("")));
        if (hkey.empty())
            throw std::runtime_error("登录失败：服务器未返回 hkey");
        persistLogin(url, email, password, endpoint, hkey);
        return data;
    }

    void doSync(const std::string &mode)
    {
        std::string hkey = trim(configGet("sessionToken", ""));
        if (hkey.empty())
            throw std::runtime_error("尚未登录同步账号");
        std::string endpoint = configGet("syncUrl", "");
        if (endpoint.empty())
            throw std::runtime_error("同步服务器地址为空");
        DebugLog::kv("anki-rust:sync", mode + " endpoint=" + endpoint);
        const auto syncStart = std::chrono::steady_clock::now();
        try
        {
            if (mode == "normal")
                callBackend("syncNormal", [&]() { return fnSyncNormal(hkey.c_str(), endpoint.c_str()); });
            else if (mode == "full" || mode == "force")
                callBackend("syncFull", [&]() { return fnSyncFull(hkey.c_str(), endpoint.c_str()); });
            else if (mode == "upload")
                callBackend("syncUpload", [&]() { return fnSyncUpload(hkey.c_str(), endpoint.c_str()); });
            else
                throw std::runtime_error("未知同步模式");
        }
        catch (...)
        {
            // 同步失败时内核可能已经关闭集合，重置后台状态，下一次调用重新打开。
            shutdownBackend();
            throw;
        }
        const long long syncMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - syncStart).count();
        DebugLog::kv("anki-rust:sync-done", mode + " ms=" + std::to_string(syncMs));
        configSet("lastSyncTime", std::to_string(static_cast<long long>(std::time(nullptr))));
        invalidateDeckCounts();
        {
            // 同步可能拉回新的 deck_config（FSRS 留存率/步长）；重开后端确保立即按新预设排期。
            RawWriteGuard guard(this);
            try
            {
                normalizeDeckConfigs();
            }
            catch (...)
            {
            }
        }
    }
};

JSAnki::JSAnki() : impl(&Impl::instance()) {}
JSAnki::~JSAnki() = default;

namespace
{
template <typename Info, typename Fn>
void runSync(const char *name, Info &info, Fn &&fn)
{
    const long long callAt = epochMs();
    const auto callStart = std::chrono::steady_clock::now();
    try
    {
        info.GetReturnValue().Set(fn());
    }
    catch (const std::exception &exception)
    {
        DebugLog::kv("anki-rust:js-error", exception.what());
        info.GetReturnValue().ThrowInternalError("%s", exception.what());
    }
    catch (...)
    {
        info.GetReturnValue().ThrowInternalError("Anki 未知错误");
    }
    DebugLog::kv("anki-call", std::string(name) + " ms=" + std::to_string(perfElapsedMs(callStart)) + " at=" + std::to_string(callAt));
}

long long argInt64(JQFunctionInfo &info, size_t index)
{
    JSContext *ctx = info.GetContext();
    return JQNumber(ctx, info[static_cast<uint32_t>(index)]).getInt64();
}

double argDouble(JQFunctionInfo &info, size_t index)
{
    JSContext *ctx = info.GetContext();
    return JQNumber(ctx, info[static_cast<uint32_t>(index)]).getDouble();
}

std::string argString(JQFunctionInfo &info, size_t index)
{
    JSContext *ctx = info.GetContext();
    return JQString(ctx, info[static_cast<uint32_t>(index)]).getString();
}

bool argBool(JQFunctionInfo &info, size_t index)
{
    JSContext *ctx = info.GetContext();
    return JQBool(ctx, info[static_cast<uint32_t>(index)]).getBool();
}
} // namespace

void JSAnki::initialize(JQFunctionInfo &info)
{
    runSync(__func__, info, [&]() {
        std::lock_guard<std::recursive_mutex> lock(impl->mutex);
        impl->ensureInitLocked();
        return true;
    });
}

void JSAnki::getDecks(JQFunctionInfo &info)
{
    runSync(__func__, info, [&]() {
        // 默认使用缓存：所有写操作（作答/撤销/同步/预设/折叠/筛选/自定义学习…）
        // 都会让缓存失效或标记 dirty，脏/过期时会自动重算，不再每次整算。
        // 第二个参数 allowStale 只给牌组首页用：先显示旧缓存秒开，随后再强制刷新。
        bool force = info.Length() >= 1 ? argBool(info, 0) : false;
        bool allowStale = info.Length() >= 2 ? argBool(info, 1) : false;
        std::lock_guard<std::recursive_mutex> lock(impl->mutex);
        return impl->decks(force, allowStale);
    });
}

void JSAnki::isDecksCacheStale(JQFunctionInfo &info)
{
    runSync(__func__, info, [&]() {
        std::lock_guard<std::recursive_mutex> lock(impl->mutex);
        return impl->isDecksStale();
    });
}

void JSAnki::getDueCards(JQFunctionInfo &info)
{
    runSync(__func__, info, [&]() {
        long long deckId = argInt64(info, 0);
        long long limit = info.Length() >= 2 ? argInt64(info, 1) : 0;
        std::lock_guard<std::recursive_mutex> lock(impl->mutex);
        return impl->dueCards(deckId, limit);
    });
}

void JSAnki::getDueCount(JQFunctionInfo &info)
{
    runSync(__func__, info, [&]() {
        long long deckId = argInt64(info, 0);
        std::lock_guard<std::recursive_mutex> lock(impl->mutex);
        return impl->dueCount(deckId);
    });
}

void JSAnki::getNextDueCard(JQFunctionInfo &info)
{
    runSync(__func__, info, [&]() {
        long long deckId = argInt64(info, 0);
        long long excludeId = info.Length() >= 2 ? argInt64(info, 1) : 0;
        std::lock_guard<std::recursive_mutex> lock(impl->mutex);
        return impl->nextDueCard(deckId, excludeId);
    });
}

void JSAnki::getCard(JQFunctionInfo &info)
{
    runSync(__func__, info, [&]() {
        long long cardId = argInt64(info, 0);
        std::lock_guard<std::recursive_mutex> lock(impl->mutex);
        return impl->card(cardId);
    });
}

void JSAnki::getNextLabels(JQFunctionInfo &info)
{
    runSync(__func__, info, [&]() {
        long long cardId = argInt64(info, 0);
        std::lock_guard<std::recursive_mutex> lock(impl->mutex);
        return impl->getNextLabels(cardId);
    });
}

void JSAnki::getStudiedToday(JQFunctionInfo &info)
{
    runSync(__func__, info, [&]() {
        std::lock_guard<std::recursive_mutex> lock(impl->mutex);
        return impl->studiedToday();
    });
}

void JSAnki::getTimerMaxSeconds(JQFunctionInfo &info)
{
    runSync(__func__, info, [&]() {
        std::lock_guard<std::recursive_mutex> lock(impl->mutex);
        return Bson(impl->timerMaxSeconds());
    });
}

void JSAnki::setTimerMaxSeconds(JQFunctionInfo &info)
{
    runSync(__func__, info, [&]() {
        int seconds = static_cast<int>(argInt64(info, 0));
        std::lock_guard<std::recursive_mutex> lock(impl->mutex);
        impl->setTimerMaxSeconds(seconds);
        return Bson(impl->timerMaxSeconds());
    });
}

void JSAnki::storageGet(JQFunctionInfo &info)
{
    runSync(__func__, info, [&]() {
        std::string key = argString(info, 0);
        std::lock_guard<std::recursive_mutex> lock(impl->mutex);
        return Bson(impl->storageGet(key));
    });
}

void JSAnki::storageSet(JQFunctionInfo &info)
{
    runSync(__func__, info, [&]() {
        std::string key = argString(info, 0);
        std::string value = argString(info, 1);
        std::lock_guard<std::recursive_mutex> lock(impl->mutex);
        impl->storageSet(key, value);
        return Bson(true);
    });
}

void JSAnki::answerCard(JQFunctionInfo &info)
{
    runSync(__func__, info, [&]() {
        long long cardId = argInt64(info, 0);
        unsigned char ease = static_cast<unsigned char>(argInt64(info, 1));
        long long elapsedMs = info.Length() >= 3 ? argInt64(info, 2) : -1;
        std::lock_guard<std::recursive_mutex> lock(impl->mutex);
        return impl->answer(cardId, ease, elapsedMs);
    });
}

void JSAnki::undoLastAnswer(JQFunctionInfo &info)
{
    runSync(__func__, info, [&]() {
        std::lock_guard<std::recursive_mutex> lock(impl->mutex);
        return impl->undoAnswer();
    });
}

void JSAnki::redoLastAnswer(JQFunctionInfo &info)
{
    runSync(__func__, info, [&]() {
        std::lock_guard<std::recursive_mutex> lock(impl->mutex);
        return Bson(impl->redoAnswer());
    });
}

void JSAnki::suspendCard(JQFunctionInfo &info)
{
    runSync(__func__, info, [&]() {
        long long cardId = argInt64(info, 0);
        std::lock_guard<std::recursive_mutex> lock(impl->mutex);
        return impl->suspend(cardId);
    });
}

void JSAnki::buryCard(JQFunctionInfo &info)
{
    runSync(__func__, info, [&]() {
        long long cardId = argInt64(info, 0);
        std::lock_guard<std::recursive_mutex> lock(impl->mutex);
        return impl->bury(cardId);
    });
}

void JSAnki::renderCardHtml(JQFunctionInfo &info)
{
    runSync(__func__, info, [&]() {
        std::string html = argString(info, 0);
        return Bson(htmlToText(html));
    });
}

void JSAnki::getCardHistory(JQFunctionInfo &info)
{
    runSync(__func__, info, [&]() {
        long long cardId = argInt64(info, 0);
        std::lock_guard<std::recursive_mutex> lock(impl->mutex);
        return impl->cardHistory(cardId);
    });
}

void JSAnki::getDeckPresets(JQFunctionInfo &info)
{
    runSync(__func__, info, [&]() {
        std::lock_guard<std::recursive_mutex> lock(impl->mutex);
        return impl->deckPresets();
    });
}

void JSAnki::setDeckCollapsed(JQFunctionInfo &info)
{
    runSync(__func__, info, [&]() {
        long long deckId = argInt64(info, 0);
        bool collapsed = argInt64(info, 1) != 0;
        std::lock_guard<std::recursive_mutex> lock(impl->mutex);
        return impl->setDeckCollapsed(deckId, collapsed);
    });
}

void JSAnki::unburyDeck(JQFunctionInfo &info)
{
    runSync(__func__, info, [&]() {
        long long deckId = argInt64(info, 0);
        std::lock_guard<std::recursive_mutex> lock(impl->mutex);
        return impl->unburyDeck(deckId);
    });
}

void JSAnki::rebuildFilteredDeck(JQFunctionInfo &info)
{
    runSync(__func__, info, [&]() {
        long long deckId = argInt64(info, 0);
        std::lock_guard<std::recursive_mutex> lock(impl->mutex);
        return impl->rebuildFilteredDeck(deckId);
    });
}

void JSAnki::emptyFilteredDeck(JQFunctionInfo &info)
{
    runSync(__func__, info, [&]() {
        long long deckId = argInt64(info, 0);
        std::lock_guard<std::recursive_mutex> lock(impl->mutex);
        return impl->emptyFilteredDeck(deckId);
    });
}

void JSAnki::customStudyLimit(JQFunctionInfo &info)
{
    runSync(__func__, info, [&]() {
        long long deckId = argInt64(info, 0);
        long long newDelta = argInt64(info, 1);
        long long reviewDelta = argInt64(info, 2);
        std::lock_guard<std::recursive_mutex> lock(impl->mutex);
        impl->customStudyLimit(deckId, newDelta, reviewDelta);
        return Bson(true);
    });
}

void JSAnki::customStudyCreate(JQFunctionInfo &info)
{
    runSync(__func__, info, [&]() {
        long long deckId = argInt64(info, 0);
        std::string searchExtra = argString(info, 1);
        int reschedule = static_cast<int>(argInt64(info, 2));
        int order = static_cast<int>(argInt64(info, 3));
        long long limit = argInt64(info, 4);
        std::lock_guard<std::recursive_mutex> lock(impl->mutex);
        return impl->customStudyCreate(deckId, searchExtra, reschedule, order, limit);
    });
}

void JSAnki::getDeckPreset(JQFunctionInfo &info)
{
    runSync(__func__, info, [&]() {
        long long deckId = argInt64(info, 0);
        std::lock_guard<std::recursive_mutex> lock(impl->mutex);
        return impl->deckPreset(deckId);
    });
}

void JSAnki::setDeckPreset(JQFunctionInfo &info)
{
    runSync(__func__, info, [&]() {
        long long deckId = argInt64(info, 0);
        std::string presetJson = argString(info, 1);
        std::lock_guard<std::recursive_mutex> lock(impl->mutex);
        impl->saveDeckPreset(deckId, presetJson);
        return Bson(true);
    });
}

void JSAnki::setDeckLimits(JQFunctionInfo &info)
{
    runSync(__func__, info, [&]() {
        long long deckId = argInt64(info, 0);
        long long newLimit = argInt64(info, 1);
        long long reviewLimit = argInt64(info, 2);
        long long newLimitToday = argInt64(info, 3);
        long long reviewLimitToday = argInt64(info, 4);
        std::lock_guard<std::recursive_mutex> lock(impl->mutex);
        impl->setDeckLimits(deckId, newLimit, reviewLimit, newLimitToday, reviewLimitToday);
        return Bson(true);
    });
}

void JSAnki::setDeckPresetId(JQFunctionInfo &info)
{
    runSync(__func__, info, [&]() {
        long long deckId = argInt64(info, 0);
        long long presetId = argInt64(info, 1);
        std::lock_guard<std::recursive_mutex> lock(impl->mutex);
        impl->setDeckPresetId(deckId, presetId);
        return Bson(true);
    });
}

void JSAnki::cloneDeckPreset(JQFunctionInfo &info)
{
    runSync(__func__, info, [&]() {
        long long deckId = argInt64(info, 0);
        std::string name = argString(info, 1);
        std::lock_guard<std::recursive_mutex> lock(impl->mutex);
        long long id = impl->cloneDeckPreset(deckId, name);
        return Bson(static_cast<double>(id));
    });
}

void JSAnki::getDesiredRetention(JQFunctionInfo &info)
{
    runSync(__func__, info, [&]() {
        std::lock_guard<std::recursive_mutex> lock(impl->mutex);
        float value = impl->defaultConfigFieldFloat(37);
        if (value <= 0)
            value = 0.9f;
        return Bson(static_cast<double>(value));
    });
}
void JSAnki::setDesiredRetention(JQFunctionInfo &info)
{
    runSync(__func__, info, [&]() {
        double value = argDouble(info, 0);
        if (value <= 0 || value > 1)
            throw std::runtime_error("记忆率必须在 0~1 之间");
        std::lock_guard<std::recursive_mutex> lock(impl->mutex);
        impl->setRetentionField(static_cast<float>(value));
        return Bson(value);
    });
}
void JSAnki::getNewSteps(JQFunctionInfo &info)
{
    runSync(__func__, info, [&]() {
        std::lock_guard<std::recursive_mutex> lock(impl->mutex);
        std::vector<float> steps = impl->defaultConfigFieldFloats(1);
        if (steps.empty())
            steps = {1.0f, 10.0f, 30.0f};
        return Bson(formatSteps(steps));
    });
}
void JSAnki::setNewSteps(JQFunctionInfo &info)
{
    runSync(__func__, info, [&]() {
        std::string value = argString(info, 0);
        std::lock_guard<std::recursive_mutex> lock(impl->mutex);
        impl->setStepsField(1, value);
        return Bson(value);
    });
}
void JSAnki::getRelearnSteps(JQFunctionInfo &info)
{
    runSync(__func__, info, [&]() {
        std::lock_guard<std::recursive_mutex> lock(impl->mutex);
        std::vector<float> steps = impl->defaultConfigFieldFloats(2);
        if (steps.empty())
            steps = {10.0f, 30.0f};
        return Bson(formatSteps(steps));
    });
}
void JSAnki::setRelearnSteps(JQFunctionInfo &info)
{
    runSync(__func__, info, [&]() {
        std::string value = argString(info, 0);
        std::lock_guard<std::recursive_mutex> lock(impl->mutex);
        impl->setStepsField(2, value);
        return Bson(value);
    });
}
void JSAnki::isLoggedIn(JQFunctionInfo &info){
    runSync(__func__, info, [&]() {
        std::lock_guard<std::recursive_mutex> lock(impl->mutex);
        bool value = impl->loggedIn();
        return Bson(value);
    });
}

void JSAnki::hasUnsyncedReviews(JQFunctionInfo &info)
{
    runSync(__func__, info, [&]() {
        std::lock_guard<std::recursive_mutex> lock(impl->mutex);
        return Bson(impl->unsynced());
    });
}

void JSAnki::getSyncSettings(JQFunctionInfo &info)
{
    runSync(__func__, info, [&]() {
        std::lock_guard<std::recursive_mutex> lock(impl->mutex);
        return impl->syncSettings();
    });
}

void JSAnki::trace(JQFunctionInfo &info)
{
    runSync(__func__, info, [&]() {
        std::string message = argString(info, 0);
        DebugLog::kv("anki-js", message);
        return Bson(true);
    });
}

namespace
{
template <typename Fn>
void runSyncOperation(JQAsyncInfo &info, Fn &&operation)
{
    std::thread([operation = std::forward<Fn>(operation)](JQAsyncInfo infoCopy) mutable {
        try
        {
            operation();
            infoCopy.post(Bson(true));
        }
        catch (const std::exception &exception)
        {
            infoCopy.postError(std::string(exception.what()));
        }
        catch (...)
        {
            infoCopy.postError(std::string("Anki 未知错误"));
        }
    }, info).detach();
}
} // namespace

void JSAnki::syncLogin(JQAsyncInfo &info)
{
    std::string url = info.Length() >= 1 ? info[0].string_value() : "";
    std::string email = info.Length() >= 2 ? info[1].string_value() : "";
    std::string password = info.Length() >= 3 ? info[2].string_value() : "";
    if (url.empty() || email.empty())
    {
        info.postError(std::string("请填写完整的服务器信息"));
        return;
    }
    std::thread([this, infoCopy = info, url, email, password]() mutable {
        try
        {
            std::lock_guard<std::recursive_mutex> lock(impl->mutex);
            impl->doSyncLogin(url, email, password);
            infoCopy.post(Bson(true));
        }
        catch (const std::exception &exception)
        {
            infoCopy.postError(std::string(exception.what()));
        }
        catch (...)
        {
            infoCopy.postError(std::string("登录失败"));
        }
    }).detach();
}

void JSAnki::syncNormal(JQAsyncInfo &info)
{
    std::thread([this, infoCopy = info]() mutable {
        try
        {
            std::lock_guard<std::recursive_mutex> lock(impl->mutex);
            impl->doSync("normal");
            infoCopy.post(Bson(true));
        }
        catch (const std::exception &exception)
        {
            infoCopy.postError(std::string(exception.what()));
        }
        catch (...)
        {
            infoCopy.postError(std::string("同步失败"));
        }
    }).detach();
}

void JSAnki::syncFull(JQAsyncInfo &info)
{
    std::thread([this, infoCopy = info]() mutable {
        try
        {
            std::lock_guard<std::recursive_mutex> lock(impl->mutex);
            impl->doSync("full");
            infoCopy.post(Bson(true));
        }
        catch (const std::exception &exception)
        {
            infoCopy.postError(std::string(exception.what()));
        }
        catch (...)
        {
            infoCopy.postError(std::string("同步失败"));
        }
    }).detach();
}

void JSAnki::syncForceDownload(JQAsyncInfo &info)
{
    std::thread([this, infoCopy = info]() mutable {
        try
        {
            std::lock_guard<std::recursive_mutex> lock(impl->mutex);
            impl->doSync("force");
            infoCopy.post(Bson(true));
        }
        catch (const std::exception &exception)
        {
            infoCopy.postError(std::string(exception.what()));
        }
        catch (...)
        {
            infoCopy.postError(std::string("强制下载失败"));
        }
    }).detach();
}

void JSAnki::syncUpload(JQAsyncInfo &info)
{
    std::thread([this, infoCopy = info]() mutable {
        try
        {
            std::lock_guard<std::recursive_mutex> lock(impl->mutex);
            impl->doSync("upload");
            infoCopy.post(Bson(true));
        }
        catch (const std::exception &exception)
        {
            infoCopy.postError(std::string(exception.what()));
        }
        catch (...)
        {
            infoCopy.postError(std::string("完整上传失败"));
        }
    }).detach();
}

extern JSValue createAnki(JQModuleEnv *env)
{
    JQFunctionTemplateRef tpl = JQFunctionTemplate::New(env, "Anki");
    tpl->InstanceTemplate()->setObjectCreator([]()
                                              { return new JSAnki(); });

    tpl->SetProtoMethod("initialize", &JSAnki::initialize);
    tpl->SetProtoMethod("isLoggedIn", &JSAnki::isLoggedIn);
    tpl->SetProtoMethod("hasUnsyncedReviews", &JSAnki::hasUnsyncedReviews);
    tpl->SetProtoMethod("getSyncSettings", &JSAnki::getSyncSettings);
    tpl->SetProtoMethod("getDecks", &JSAnki::getDecks);
    tpl->SetProtoMethod("isDecksCacheStale", &JSAnki::isDecksCacheStale);
    tpl->SetProtoMethod("getDueCards", &JSAnki::getDueCards);
    tpl->SetProtoMethod("getDueCount", &JSAnki::getDueCount);
    tpl->SetProtoMethod("getNextDueCard", &JSAnki::getNextDueCard);
    tpl->SetProtoMethod("getCard", &JSAnki::getCard);
    tpl->SetProtoMethod("getNextLabels", &JSAnki::getNextLabels);
    tpl->SetProtoMethod("getStudiedToday", &JSAnki::getStudiedToday);
    tpl->SetProtoMethod("getTimerMaxSeconds", &JSAnki::getTimerMaxSeconds);
    tpl->SetProtoMethod("setTimerMaxSeconds", &JSAnki::setTimerMaxSeconds);
    tpl->SetProtoMethod("storageGet", &JSAnki::storageGet);
    tpl->SetProtoMethod("storageSet", &JSAnki::storageSet);
    tpl->SetProtoMethod("answerCard", &JSAnki::answerCard);
    tpl->SetProtoMethod("undoLastAnswer", &JSAnki::undoLastAnswer);
    tpl->SetProtoMethod("redoLastAnswer", &JSAnki::redoLastAnswer);
    tpl->SetProtoMethod("suspendCard", &JSAnki::suspendCard);
    tpl->SetProtoMethod("buryCard", &JSAnki::buryCard);
    tpl->SetProtoMethod("renderCardHtml", &JSAnki::renderCardHtml);
    tpl->SetProtoMethod("getCardHistory", &JSAnki::getCardHistory);
    tpl->SetProtoMethod("getDeckPresets", &JSAnki::getDeckPresets);
    tpl->SetProtoMethod("setDeckCollapsed", &JSAnki::setDeckCollapsed);
    tpl->SetProtoMethod("unburyDeck", &JSAnki::unburyDeck);
    tpl->SetProtoMethod("rebuildFilteredDeck", &JSAnki::rebuildFilteredDeck);
    tpl->SetProtoMethod("emptyFilteredDeck", &JSAnki::emptyFilteredDeck);
    tpl->SetProtoMethod("customStudyLimit", &JSAnki::customStudyLimit);
    tpl->SetProtoMethod("customStudyCreate", &JSAnki::customStudyCreate);
    tpl->SetProtoMethod("getDeckPreset", &JSAnki::getDeckPreset);
    tpl->SetProtoMethod("setDeckPreset", &JSAnki::setDeckPreset);
    tpl->SetProtoMethod("setDeckLimits", &JSAnki::setDeckLimits);
    tpl->SetProtoMethod("setDeckPresetId", &JSAnki::setDeckPresetId);
    tpl->SetProtoMethod("cloneDeckPreset", &JSAnki::cloneDeckPreset);
    tpl->SetProtoMethod("getDesiredRetention", &JSAnki::getDesiredRetention);
    tpl->SetProtoMethod("setDesiredRetention", &JSAnki::setDesiredRetention);
    tpl->SetProtoMethod("getNewSteps", &JSAnki::getNewSteps);
    tpl->SetProtoMethod("setNewSteps", &JSAnki::setNewSteps);
    tpl->SetProtoMethod("getRelearnSteps", &JSAnki::getRelearnSteps);
    tpl->SetProtoMethod("setRelearnSteps", &JSAnki::setRelearnSteps);
    tpl->SetProtoMethod("trace", &JSAnki::trace);
    tpl->SetProtoMethodPromise("syncLogin", &JSAnki::syncLogin);
    tpl->SetProtoMethodPromise("syncNormal", &JSAnki::syncNormal);
    tpl->SetProtoMethodPromise("syncFull", &JSAnki::syncFull);
    tpl->SetProtoMethodPromise("syncForceDownload", &JSAnki::syncForceDownload);
    tpl->SetProtoMethodPromise("syncUpload", &JSAnki::syncUpload);

    JSAnki::InitTpl(tpl);
    return tpl->CallConstructor();
}
