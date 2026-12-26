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

#include "DebugLog.hpp"
#include <cstdio>
#include <cstring>
#include <ctime>
#include <mutex>
#include <sys/stat.h>

namespace
{
std::mutex logMutex;

std::string timestamp()
{
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    if (localtime_r(&now, &local) == nullptr)
        return "--:--:--";
    char buffer[16] = {0};
    std::snprintf(buffer, sizeof(buffer), "%02d:%02d:%02d",
                  local.tm_hour, local.tm_min, local.tm_sec);
    return buffer;
}

void rotateIfNeeded()
{
    struct stat info
    {
    };
    if (::stat(DebugLog::PATH, &info) != 0)
        return;
    if (info.st_size < DebugLog::MAX_BYTES)
        return;
    std::rename(DebugLog::PATH, (std::string(DebugLog::PATH) + ".1").c_str());
}
} // namespace

namespace DebugLog
{
void line(const std::string &text)
{
    std::lock_guard<std::mutex> lock(logMutex);
    rotateIfNeeded();
    FILE *file = std::fopen(PATH, "a");
    if (!file)
        return;
    std::fprintf(file, "%s %s\n", timestamp().c_str(), text.c_str());
    std::fclose(file);
}

void kv(const std::string &key, const std::string &value)
{
    line(key + "=" + value);
}

void kvi(const std::string &key, long long value)
{
    char buffer[32] = {0};
    std::snprintf(buffer, sizeof(buffer), "%lld", value);
    line(key + "=" + buffer);
}

void raw(const std::string &tag, const std::string &chunk)
{
    // 一条记录压成一行：换行转成 \n，控制字符直接丢弃。
    std::string escaped;
    escaped.reserve(chunk.size() + 16);
    for (char ch : chunk)
    {
        if (ch == '\n')
            escaped += "\\n";
        else if (ch == '\r')
            escaped += "\\r";
        else if (static_cast<unsigned char>(ch) < 0x20)
            continue;
        else
            escaped += ch;
    }
    line("<" + tag + "> " + escaped);
}
} // namespace DebugLog
