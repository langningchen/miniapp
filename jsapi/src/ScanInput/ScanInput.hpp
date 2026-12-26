// Copyright (C) 2025 Langning Chen
//
// This file is part of miniapp.
//
// Licensed under GPL-3.0-or-later.

#pragma once

#include <atomic>
#include <memory>
#include <string>
#include <thread>

#include "ScanInputCallback.hpp"
#include "../Database/Database.hpp"

// 扫描输入。
//
// 早期实现靠轮询 history.db 里最新一条查词记录来猜“刚扫了什么”，
// 既慢（1 秒轮询）又只能拿到词典词条，长句和段落都丢失。
// 现在直接调用笔自带的 YOCRManager 读取本地 OCR 结果：
// 识别在设备上完成，文字即时可取，也不再需要弹出软键盘。
class ScanInput
{
public:
    ScanInput();
    ~ScanInput();

    void initialize(ScanInputCallback callback);
    void deinitialize();

    // 主动触发一次扫描；返回 false 表示当前环境不支持。
    bool startScan(bool continuous = false);
    void stopScan();

    // 立即读取最近一次 OCR 结果（不等待）。
    std::string currentText() const;
    std::string currentImagePath() const;

private:
    DATABASE database;
    std::atomic<bool> initialized{false};
    std::unique_ptr<std::thread> scanListenThread;
    std::string lastText;
};
