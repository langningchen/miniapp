// Copyright (C) 2025 Langning Chen
//
// This file is part of miniapp.
//
// Licensed under GPL-3.0-or-later.

#pragma once

#include <string>
#include <vector>

// 扫描输入：复用笔自带的本地 OCR，替代软键盘输入。
//
// 为什么不用摄像头：设备上的 8 个 /dev/video* 全是 ISP 内部管线
// （vip-isp / cvi-dwa / cvi-sc* / cvi-disp），没有 V4L2 capture 接口；
// 而 OCR 本身在笔的常驻进程里就已跑完，图像不出应用层。
// 因此直接调用 YOCRManager 取结果，比从头取图简单得多。
class Scan
{
public:
    struct Result
    {
        std::string text;      // 识别出的文字
        std::string imagePath; // OCR 保存的图片路径（可能为空）
        bool available = false;
    };

    // YOCRManager 是否可用。首次调用会加载并解析符号。
    static bool isAvailable();

    // 主动触发一次扫描。返回 false 表示当前环境不支持。
    static bool start(bool continuous = false);

    // 读取已确认的识别结果（getOcrCompletedResult）。
    static Result getResult();

    // 读取实时中间结果（getOcrLastResult）：扫描过程中不断变化，
    // 用于界面即时反馈，但不适合直接写入输入框。
    static Result getLiveResult();

    // 停止连续扫描。
    static void stop();
};
