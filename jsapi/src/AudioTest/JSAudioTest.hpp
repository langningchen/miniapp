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

#pragma once

#include <jqutil_v2/jqutil.h>
#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <sys/types.h>

using namespace JQUTIL_NS;

class JSAudioTest : public JQPublishObject
{
public:
    JSAudioTest();
    ~JSAudioTest();

    void startRecord(JQFunctionInfo &info);
    void stopRecord(JQFunctionInfo &info);
    void getState(JQFunctionInfo &info);
    void uploadRecording(JQAsyncInfo &info);

private:
    std::mutex mutex;
    pid_t recordPid = -1;
    std::thread uploadThread;
    std::atomic<bool> uploadCancelling{false};
    std::atomic<bool> uploadRunning{false};
    std::string recordError;

    Bson makeState(bool ok, const std::string &error);
};

extern JSValue createAudioTest(JQModuleEnv *env);
