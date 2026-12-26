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

#include "JSScanInput.hpp"
#include "../Scan/Scan.hpp"
#include "../Exceptions/AssertFailed.hpp"
#include <nlohmann/json.hpp>
#include <unistd.h>

JSSCAN_INPUT::JSSCAN_INPUT() : ScanInputObject(std::make_unique<ScanInput>()) {}
JSSCAN_INPUT::~JSSCAN_INPUT() {}

void JSSCAN_INPUT::initialize(JQAsyncInfo &info)
{
    try
    {
        ASSERT(info.Length() == 0);
        ScanInputCallback callback = [this](const std::string &data)
        {
            publish("scan_input", data);
        };
        ScanInputObject->initialize(callback);
        info.post({});
    }
    catch (const std::exception &e)
    {
        info.postError(e.what());
    }
}

void JSSCAN_INPUT::deinitialize(JQAsyncInfo &info)
{
    try
    {
        ASSERT(info.Length() == 0);
        ScanInputObject->deinitialize();
        info.post({});
    }
    catch (const std::exception &e)
    {
        info.postError(e.what());
    }
}

void JSSCAN_INPUT::start(JQAsyncInfo &info)
{
    try
    {
        // info[i] 本身就是 Bson，直接取布尔值
        bool continuous = info.Length() > 0 ? info[0].bool_value() : false;
        info.post(ScanInputObject->startScan(continuous));
    }
    catch (...)
    {
        info.postError("启动扫描失败");
    }
}

void JSSCAN_INPUT::stop(JQAsyncInfo &info)
{
    try
    {
        ScanInputObject->stopScan();
        info.post(true);
    }
    catch (...)
    {
        info.postError("停止扫描失败");
    }
}

void JSSCAN_INPUT::available(JQAsyncInfo &info)
{
    try
    {
        info.post(Scan::isAvailable());
    }
    catch (...)
    {
        info.post(false);
    }
}

void JSSCAN_INPUT::currentText(JQAsyncInfo &info)
{
    try
    {
        info.post(ScanInputObject->currentText());
    }
    catch (...)
    {
        info.post(std::string());
    }
}

void JSSCAN_INPUT::imagePath(JQAsyncInfo &info)
{
    try
    {
        info.post(ScanInputObject->currentImagePath());
    }
    catch (...)
    {
        info.post(std::string());
    }
}

JSValue createScanInput(JQModuleEnv *env)
{
    JQFunctionTemplateRef tpl = JQFunctionTemplate::New(env, "ScanInput");
    tpl->InstanceTemplate()->setObjectCreator([]()
                                              { return new JSSCAN_INPUT(); });

    tpl->SetProtoMethodPromise("initialize", &JSSCAN_INPUT::initialize);
    tpl->SetProtoMethodPromise("deinitialize", &JSSCAN_INPUT::deinitialize);
    // 主动触发扫描与即时读取，供替掉软键盘输入框使用
    tpl->SetProtoMethodPromise("start", &JSSCAN_INPUT::start);
    tpl->SetProtoMethodPromise("stop", &JSSCAN_INPUT::stop);
    tpl->SetProtoMethodPromise("available", &JSSCAN_INPUT::available);
    tpl->SetProtoMethodPromise("currentText", &JSSCAN_INPUT::currentText);
    tpl->SetProtoMethodPromise("imagePath", &JSSCAN_INPUT::imagePath);

    JSSCAN_INPUT::InitTpl(tpl);
    return tpl->CallConstructor();
}
