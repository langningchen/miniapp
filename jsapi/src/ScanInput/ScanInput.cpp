// Copyright (C) 2025 Langning Chen
//
// This file is part of miniapp.
//
// Licensed under GPL-3.0-or-later.

#include "ScanInput.hpp"
#include <unistd.h>

// 读取笔的历史查词记录，取最新一条作为扫描结果。
//
// 曾尝试直接调用 YOCRManager 取本地 OCR 结果，但它在扫描过程中会持续
// 更新中间态，无法可靠判断“这段文字已经确定”，反而会把未确认的内容
// 写进输入框。历史库里的记录是设备完成识别后才落下的，天然就是终态。
ScanInput::ScanInput() : database("/userdisk/database/history.db") {}

ScanInput::~ScanInput()
{
    // 析构必须停掉监听线程。
    //
    // 这条析构以前只有声明没有定义，链接时被 -Wl,-unresolved-symbols=ignore-all
    // 放行成未定义符号；模块销毁（退出应用、切换页面）时就会跳到空地址，
    // 表现为整个 miniapp 进程闪退重启。现在在这里收尾：
    // 先把 initialized 置假让循环退出，再 join，避免线程访问已释放的 database。
    deinitialize();
}

void ScanInput::initialize(ScanInputCallback callback)
{
    if (initialized)
        return;

    this->scanListenThread = std::make_unique<std::thread>(
        [this, callback]()
        {
            std::string lastString = "";
            while (this->initialized)
            {
                auto historyData = database.select("table_history")
                                       .select("word")
                                       .order("timestamp", false)
                                       .limit(1)
                                       .execute();
                if (historyData.size())
                {
                    std::string currentString = historyData[0]["word"];
                    if (currentString != lastString)
                    {
                        if (lastString != "")
                        {
                            system("miniapp_cli start 8001749644971193 softKeyboard");
                            callback(currentString);
                        }
                        lastString = currentString;
                    }
                }
                sleep(1);
            }
        });

    initialized = true;
}

void ScanInput::deinitialize()
{
    if (!initialized)
        return;

    initialized = false;
    if (this->scanListenThread && this->scanListenThread->joinable())
        this->scanListenThread->join();
    this->scanListenThread.reset();
}

bool ScanInput::startScan(bool continuous)
{
    // 历史库模式下没有“主动触发”的概念，返回 false 让界面不做无效等待
    (void)continuous;
    return false;
}

void ScanInput::stopScan() {}

std::string ScanInput::currentText() const
{
    return {};
}

std::string ScanInput::currentImagePath() const
{
    return {};
}
