// Copyright (C) 2025 Langning Chen
//
// This file is part of miniapp.
//
// Licensed under GPL-3.0-or-later.

#include "Scan.hpp"

#include <dlfcn.h>
#include <mutex>

namespace
{
// 原生侧返回 std::string 的函数在 ARM EABI 上走 sret：
// 调用方传入指向返回对象存储的指针，函数把它当第一个隐藏参数。
// 这里用一个与 libstdc++ 兼容的最小布局做中转。
struct StdStringLayout
{
    void *data;
    size_t size;
    union
    {
        char local[16];
        size_t capacity;
    } buffer;
};

using InstanceFn = void *(*)();
using StrRetFn = StdStringLayout *(*)(StdStringLayout *, const void *);
using StartFn = void (*)(void *, bool);
using StopFn = void (*)(void *);

struct Symbols
{
    InstanceFn instance = nullptr;
    StrRetFn getResult = nullptr;
    StrRetFn getLastResult = nullptr;
    StrRetFn getImagePath = nullptr;
    StartFn start = nullptr;
    StopFn stop = nullptr;
    bool resolved = false;
    bool ok = false;
};

Symbols &symbols()
{
    static Symbols sym;
    static std::once_flag once;
    std::call_once(once, []()
                   {
        // falcon 等 UI 库在本进程内已由主程序加载，这里只需补上业务库。
        const char *candidates[] = {
            "/oem/YoudaoDictPen/output/libs/libyddal_business_core.so",
            "libyddal_business_core.so",
        };
        void *handle = nullptr;
        for (const char *path : candidates)
        {
            handle = dlopen(path, RTLD_NOW | RTLD_GLOBAL);
            if (handle)
                break;
        }
        if (!handle)
        {
            sym.resolved = true;
            sym.ok = false;
            return;
        }

        sym.instance = reinterpret_cast<InstanceFn>(
            dlsym(handle, "_ZN7YDALAPI11YOCRManager8InstanceEv"));
        sym.getResult = reinterpret_cast<StrRetFn>(
            dlsym(handle, "_ZN7YDALAPI11YOCRManager21getOcrCompletedResultB5cxx11Ev"));
        sym.getLastResult = reinterpret_cast<StrRetFn>(
            dlsym(handle, "_ZN7YDALAPI11YOCRManager16getOcrLastResultB5cxx11Ev"));
        sym.getImagePath = reinterpret_cast<StrRetFn>(
            dlsym(handle, "_ZNK7YDALAPI11YOCRManager15getOcrImagePathB5cxx11Ev"));
        sym.start = reinterpret_cast<StartFn>(
            dlsym(handle, "_ZN7YDALAPI11YOCRManager8ocrStartEb"));
        sym.stop = reinterpret_cast<StopFn>(
            dlsym(handle, "_ZN7YDALAPI11YOCRManager13onStopContinueScanEv"));

        sym.resolved = true;
        sym.ok = sym.instance != nullptr; });
    return sym;
}

// 把 sret 缓冲里的 std::string 安全取出。
// 只读取 data/size，不移动所有权，也不调用析构，避免布局差异导致崩溃。
std::string takeString(const StdStringLayout &raw)
{
    if (!raw.data || raw.size == 0)
        return {};
    // 防御异常长度：正常 OCR 结果不会超过 64KB
    if (raw.size > 64 * 1024)
        return {};
    return std::string(static_cast<const char *>(raw.data), raw.size);
}

void *instance()
{
    auto &sym = symbols();
    if (!sym.ok || !sym.instance)
        return nullptr;
    return sym.instance();
}
} // namespace

bool Scan::isAvailable()
{
    auto &sym = symbols();
    if (!sym.resolved || !sym.ok)
        return false;
    return instance() != nullptr;
}

bool Scan::start(bool continuous)
{
    void *obj = instance();
    if (!obj || !symbols().start)
        return false;
    // continuous=true 让设备保持扫描状态，识别过程中持续更新结果，
    // 界面据此做流式追加；false 只触发单次。
    symbols().start(obj, continuous);
    return true;
}

Scan::Result Scan::getResult()
{
    Result result;
    void *obj = instance();
    if (!obj)
        return result;

    if (symbols().getResult)
    {
        StdStringLayout raw{};
        symbols().getResult(&raw, obj);
        result.text = takeString(raw);
    }
    if (symbols().getImagePath)
    {
        StdStringLayout raw{};
        symbols().getImagePath(&raw, obj);
        result.imagePath = takeString(raw);
    }
    result.available = true;
    return result;
}

Scan::Result Scan::getLiveResult()
{
    Result result;
    void *obj = instance();
    if (!obj || !symbols().getLastResult)
        return result;

    StdStringLayout raw{};
    symbols().getLastResult(&raw, obj);
    result.text = takeString(raw);
    result.available = true;
    return result;
}

void Scan::stop()
{
    void *obj = instance();
    if (obj && symbols().stop)
        symbols().stop(obj);
}
