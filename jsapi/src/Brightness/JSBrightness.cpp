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

#include "JSBrightness.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <fstream>
#include <string>
#include <sys/mount.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace
{
const std::string EXTREME_DIR = "/userdisk/extreme_dim";
const std::string HAL_PATH = "/usr/bin/hal-screen";
const std::string HAL_REAL = EXTREME_DIR + "/hal-screen.real";
const std::string HAL_WRAP = EXTREME_DIR + "/hal-screen";
const std::string TARGET_FILE = EXTREME_DIR + "/target";
const std::string SAVED_SYS_FILE = EXTREME_DIR + "/saved_sys";
const std::string SAVED_RAW_FILE = EXTREME_DIR + "/saved_raw";

const char *HAL_WRAPPER = R"SH(#!/bin/sh
ORIG=/userdisk/extreme_dim/hal-screen.real
T=/userdisk/extreme_dim/target
BL=/sys/class/backlight/backlight/brightness
if [ -f "$T" ]; then
  t=$(cat "$T" 2>/dev/null)
  case "$1" in
    down|restore|set)
      [ -n "$t" ] && echo "$t" > "$BL"
      exit 0 ;;
    off)
      exec "$ORIG" "$@" ;;
    reset)
      bp=$(cat /sys/class/backlight/backlight/bl_power 2>/dev/null)
      if [ "$bp" = "0" ]; then
        [ -n "$t" ] && echo "$t" > "$BL"
        exit 0
      fi
      "$ORIG" "$@" >/dev/null 2>&1
      [ -n "$t" ] && echo "$t" > "$BL"
      exit 0 ;;
    on|switch|keep)
      "$ORIG" "$@" >/dev/null 2>&1
      [ -n "$t" ] && echo "$t" > "$BL"
      exit 0 ;;
    *)
      exec "$ORIG" "$@" ;;
  esac
else
  exec "$ORIG" "$@"
fi
)SH";

struct Backlight
{
    std::string dir;
    int current = 0;
    int max = 0;
};

std::string trim(const std::string &s)
{
    size_t b = 0, e = s.size();
    while (b < e && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n'))
        ++b;
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n'))
        --e;
    return s.substr(b, e - b);
}

bool readFileText(const std::string &path, std::string &out)
{
    std::ifstream f(path);
    if (!f.is_open())
        return false;
    std::string line;
    std::getline(f, line);
    out = trim(line);
    return true;
}

bool readIntFile(const std::string &path, int &out)
{
    std::string text;
    if (!readFileText(path, text) || text.empty())
        return false;
    try
    {
        out = std::stoi(text);
    }
    catch (...)
    {
        return false;
    }
    return true;
}

bool writeIntFile(const std::string &path, int value, std::string &error)
{
    int fd = ::open(path.c_str(), O_WRONLY);
    if (fd < 0)
    {
        error = "打开 " + path + " 失败: " + std::strerror(errno);
        return false;
    }
    std::string text = std::to_string(value);
    ssize_t written = ::write(fd, text.data(), text.size());
    int saved = errno;
    ::close(fd);
    if (written != static_cast<ssize_t>(text.size()))
    {
        error = "写入 " + path + " 失败: " + std::strerror(saved ? saved : EIO);
        return false;
    }
    return true;
}

bool writeTextFile(const std::string &path, const std::string &text, mode_t mode, std::string &error)
{
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f.is_open())
    {
        error = "打开 " + path + " 失败: " + std::strerror(errno);
        return false;
    }
    f.write(text.data(), static_cast<std::streamsize>(text.size()));
    f.close();
    if (!f)
    {
        error = "写入 " + path + " 失败";
        return false;
    }
    ::chmod(path.c_str(), mode);
    return true;
}

bool pathExists(const std::string &path)
{
    struct stat st;
    return ::stat(path.c_str(), &st) == 0;
}

bool copyFile(const std::string &src, const std::string &dst, std::string &error)
{
    std::ifstream in(src, std::ios::binary);
    if (!in.is_open())
    {
        error = "读取 " + src + " 失败: " + std::strerror(errno);
        return false;
    }
    std::ofstream out(dst, std::ios::binary | std::ios::trunc);
    if (!out.is_open())
    {
        error = "写入 " + dst + " 失败: " + std::strerror(errno);
        return false;
    }
    out << in.rdbuf();
    out.close();
    if (!out)
    {
        error = "复制 " + src + " 失败";
        return false;
    }
    ::chmod(dst.c_str(), 0755);
    return true;
}

bool isHalMounted()
{
    std::ifstream f("/proc/mounts");
    std::string line;
    while (std::getline(f, line))
    {
        if (line.find(" /usr/bin/hal-screen ") != std::string::npos)
            return true;
    }
    return false;
}

int readSystemBrightness()
{
    std::string cmd = HAL_REAL + " get 2>/dev/null";
    FILE *p = ::popen(cmd.c_str(), "r");
    if (!p)
        return -1;
    int value = -1;
    char buf[128];
    while (::fgets(buf, sizeof(buf), p))
    {
        if (::sscanf(buf, "get_brightness: %d", &value) == 1)
            break;
    }
    ::pclose(p);
    return value;
}

bool runHalSet(int value)
{
    std::string cmd = HAL_REAL + " set " + std::to_string(value) + " >/dev/null 2>&1";
    // hal-screen 在某些环境下成功时返回值也非 0，因此以回读到的系统亮度为准。
    ::system(cmd.c_str());
    for (int i = 0; i < 5; ++i)
    {
        if (readSystemBrightness() == value)
            return true;
        ::usleep(20000);
    }
    return readSystemBrightness() == value;
}

bool ensureGuard(std::string &error)
{
    if (::mkdir(EXTREME_DIR.c_str(), 0755) != 0 && errno != EEXIST)
    {
        error = "无法创建 " + EXTREME_DIR + ": " + std::strerror(errno);
        return false;
    }
    bool mounted = isHalMounted();
    if (!pathExists(HAL_REAL))
    {
        if (mounted)
        {
            error = "亮度接管已挂载但原始 hal-screen 备份缺失";
            return false;
        }
        if (!copyFile(HAL_PATH, HAL_REAL, error))
            return false;
    }
    else
    {
        ::chmod(HAL_REAL.c_str(), 0755);
    }
    if (!writeTextFile(HAL_WRAP, HAL_WRAPPER, 0755, error))
        return false;
    if (!mounted)
    {
        if (::mount(HAL_WRAP.c_str(), HAL_PATH.c_str(), nullptr, MS_BIND, nullptr) != 0)
        {
            error = std::string("接管系统亮度命令失败: ") + std::strerror(errno);
            return false;
        }
    }
    return true;
}

bool isDir(const std::string &path)
{
    struct stat st;
    return ::stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool loadBacklight(Backlight &bl, std::string &error)
{
    std::vector<std::string> candidates;
    const std::string fixed = "/sys/class/backlight/backlight";
    if (isDir(fixed))
        candidates.push_back(fixed);
    DIR *d = ::opendir("/sys/class/backlight");
    if (d)
    {
        struct dirent *ent;
        while ((ent = ::readdir(d)) != nullptr)
        {
            std::string name = ent->d_name;
            if (name == "." || name == "..")
                continue;
            std::string dir = "/sys/class/backlight/" + name;
            if (dir != fixed && isDir(dir))
                candidates.push_back(dir);
        }
        ::closedir(d);
    }
    for (const auto &dir : candidates)
    {
        int current = 0, max = 0;
        if (!readIntFile(dir + "/brightness", current))
            continue;
        if (!readIntFile(dir + "/max_brightness", max) || max <= 0)
            continue;
        bl.dir = dir;
        bl.current = current;
        bl.max = max;
        return true;
    }
    error = "未找到可用的背光设备";
    return false;
}

Bson::object stateObject(const Backlight &bl, bool ok, const std::string &error)
{
    Bson::object obj = {
        {"ok", ok},
        {"current", bl.current},
        {"max", bl.max},
        {"path", bl.dir},
        {"error", error},
    };
    return obj;
}
} // namespace

JSBrightness::JSBrightness()
{
    watcher = std::thread(&JSBrightness::watcherLoop, this);
}

JSBrightness::~JSBrightness()
{
    stopping.store(true);
    waitCv.notify_all();
    if (watcher.joinable())
        watcher.join();
}

void JSBrightness::watcherLoop()
{
    while (!stopping.load())
    {
        {
            std::unique_lock<std::mutex> lock(waitMutex);
            waitCv.wait_for(lock, std::chrono::milliseconds(250), [this]()
                            { return stopping.load(); });
        }
        if (stopping.load())
            break;
        int target = heldValue.load();
        if (target <= 0)
            continue;
        // 系统休眠/空闲会把背光改回自己的值；极暗模式开启期间持续压回目标值。
        std::lock_guard<std::mutex> lock(writeMutex);
        target = heldValue.load();
        if (target <= 0)
            continue;
        Backlight bl;
        std::string error;
        if (!loadBacklight(bl, error))
            continue;
        int wanted = std::max(1, std::min(bl.max, target));
        if (bl.current != wanted)
            writeIntFile(bl.dir + "/brightness", wanted, error);
    }
}

void JSBrightness::getState(JQFunctionInfo &info)
{
    Backlight bl;
    std::string error;
    bool ok = loadBacklight(bl, error);
    info.GetReturnValue().Set(stateObject(bl, ok, error));
}

void JSBrightness::setBrightness(JQFunctionInfo &info)
{
    Backlight bl;
    std::string error;
    Bson::object result = {
        {"ok", false},
        {"value", 0},
        {"max", 0},
        {"path", ""},
        {"error", ""},
    };
    if (!loadBacklight(bl, error))
    {
        result["error"] = error;
        info.GetReturnValue().Set(result);
        return;
    }
    result["max"] = bl.max;
    result["path"] = bl.dir;
    int requested = bl.current;
    if (info.Length() >= 1)
    {
        try
        {
            JSContext *ctx = info.GetContext();
            requested = static_cast<int>(JQNumber(ctx, info[0]).getInt64());
        }
        catch (...)
        {
            result["error"] = "亮度参数无效";
            info.GetReturnValue().Set(result);
            return;
        }
    }
    // 0 会让屏幕完全熄灭；极暗模式只允许降到 1，保留最低可见度。
    int target = std::max(1, std::min(bl.max, requested));
    std::lock_guard<std::mutex> lock(writeMutex);
    if (!writeIntFile(bl.dir + "/brightness", target, error))
    {
        result["error"] = error;
        info.GetReturnValue().Set(result);
        return;
    }
    int actual = 0;
    if (readIntFile(bl.dir + "/brightness", actual))
    {
        result["value"] = actual;
        result["ok"] = true;
        if (actual != target)
            result["error"] = "驱动未接受目标亮度，实际为 " + std::to_string(actual);
    }
    else
    {
        result["error"] = "写入后无法读取背光值";
    }
    info.GetReturnValue().Set(result);
}

void JSBrightness::holdBrightness(JQFunctionInfo &info)
{
    Backlight bl;
    std::string error;
    Bson::object result = {
        {"ok", false},
        {"value", 0},
        {"max", 0},
        {"path", ""},
        {"error", ""},
    };
    if (!loadBacklight(bl, error))
    {
        result["error"] = error;
        info.GetReturnValue().Set(result);
        return;
    }
    result["max"] = bl.max;
    result["path"] = bl.dir;
    int requested = bl.current;
    if (info.Length() >= 1)
    {
        try
        {
            JSContext *ctx = info.GetContext();
            requested = static_cast<int>(JQNumber(ctx, info[0]).getInt64());
        }
        catch (...)
        {
            result["error"] = "亮度参数无效";
            info.GetReturnValue().Set(result);
            return;
        }
    }
    int target = std::max(1, std::min(bl.max, requested));
    {
        std::lock_guard<std::mutex> lock(writeMutex);
        if (!ensureGuard(error))
        {
            result["error"] = error;
            info.GetReturnValue().Set(result);
            return;
        }
        int currentSys = readSystemBrightness();
        if (currentSys < 0)
        {
            ::unlink(TARGET_FILE.c_str());
            result["error"] = "无法读取系统亮度";
            info.GetReturnValue().Set(result);
            return;
        }
        bool hasSavedRaw = pathExists(SAVED_RAW_FILE);
        bool hasSavedSys = pathExists(SAVED_SYS_FILE);
        int savedSys = currentSys;
        if (!hasSavedRaw)
        {
            if (!writeTextFile(SAVED_RAW_FILE, std::to_string(bl.current), 0644, error))
            {
                ::unlink(TARGET_FILE.c_str());
                result["error"] = error;
                info.GetReturnValue().Set(result);
                return;
            }
        }
        if (!hasSavedSys)
        {
            if (!writeTextFile(SAVED_SYS_FILE, std::to_string(currentSys), 0644, error))
            {
                ::unlink(TARGET_FILE.c_str());
                result["error"] = error;
                info.GetReturnValue().Set(result);
                return;
            }
        }
        else
        {
            int stored = 0;
            if (readIntFile(SAVED_SYS_FILE, stored))
                savedSys = stored;
        }
        if (!writeTextFile(TARGET_FILE, std::to_string(target), 0644, error))
        {
            result["error"] = error;
            info.GetReturnValue().Set(result);
            return;
        }
        if (currentSys != 1)
        {
            if (!runHalSet(1))
            {
                ::unlink(TARGET_FILE.c_str());
                result["error"] = "设置系统最低亮度失败";
                info.GetReturnValue().Set(result);
                return;
            }
        }
        if (!writeIntFile(bl.dir + "/brightness", target, error))
        {
            ::unlink(TARGET_FILE.c_str());
            if (savedSys > 0 && savedSys != 1)
                runHalSet(savedSys);
            result["error"] = error;
            info.GetReturnValue().Set(result);
            return;
        }
        int actual = 0;
        if (readIntFile(bl.dir + "/brightness", actual))
            result["value"] = actual;
        else
            result["value"] = target;
        if (actual != target)
        {
            ::unlink(TARGET_FILE.c_str());
            result["error"] = "驱动未接受目标亮度，实际为 " + std::to_string(actual);
            info.GetReturnValue().Set(result);
            return;
        }
        heldValue.store(target);
    }
    waitCv.notify_all();
    result["ok"] = true;
    info.GetReturnValue().Set(result);
}

void JSBrightness::releaseBrightness(JQFunctionInfo &info)
{
    heldValue.store(0);
    waitCv.notify_all();
    Bson::object result = {
        {"ok", true},
        {"error", ""},
    };
    std::string restoreError;
    std::lock_guard<std::mutex> lock(writeMutex);
    ::unlink(TARGET_FILE.c_str());
    int savedSys = -1;
    int savedRaw = -1;
    bool hasSavedSys = readIntFile(SAVED_SYS_FILE, savedSys);
    bool hasSavedRaw = readIntFile(SAVED_RAW_FILE, savedRaw);
    if (::umount2(HAL_PATH.c_str(), MNT_DETACH) != 0)
    {
        // 卸载失败时 wrapper 仍会因 target 文件不存在而直接转发给原程序。
    }
    if (hasSavedSys && pathExists(HAL_REAL))
    {
        if (savedSys >= 0 && !runHalSet(savedSys))
        {
            result["ok"] = false;
            restoreError = "恢复系统亮度失败";
        }
    }
    Backlight bl;
    std::string error;
    if (loadBacklight(bl, error))
    {
        int target = hasSavedRaw ? std::max(1, std::min(bl.max, savedRaw)) : bl.current;
        if (!writeIntFile(bl.dir + "/brightness", target, error))
        {
            result["ok"] = false;
            if (restoreError.empty())
                restoreError = error;
        }
    }
    else if (restoreError.empty())
    {
        result["ok"] = false;
        restoreError = error;
    }
    result["error"] = restoreError;
    ::unlink(SAVED_SYS_FILE.c_str());
    ::unlink(SAVED_RAW_FILE.c_str());
    info.GetReturnValue().Set(result);
}

JSValue createBrightness(JQModuleEnv *env)
{
    JQFunctionTemplateRef tpl = JQFunctionTemplate::New(env, "Brightness");
    tpl->InstanceTemplate()->setObjectCreator([]()
                                              { return new JSBrightness(); });
    tpl->SetProtoMethod("getState", &JSBrightness::getState);
    tpl->SetProtoMethod("setBrightness", &JSBrightness::setBrightness);
    tpl->SetProtoMethod("holdBrightness", &JSBrightness::holdBrightness);
    tpl->SetProtoMethod("releaseBrightness", &JSBrightness::releaseBrightness);
    JSBrightness::InitTpl(tpl);
    return tpl->CallConstructor();
}
