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
#include <condition_variable>
#include <mutex>
#include <thread>

using namespace JQUTIL_NS;

class JSBrightness : public JQPublishObject
{
public:
    JSBrightness();
    ~JSBrightness();

    void getState(JQFunctionInfo &info);
    void setBrightness(JQFunctionInfo &info);
    void holdBrightness(JQFunctionInfo &info);
    void releaseBrightness(JQFunctionInfo &info);

private:
    std::thread watcher;
    std::atomic<int> heldValue{0};
    std::atomic<bool> stopping{false};
    std::mutex writeMutex;
    std::mutex waitMutex;
    std::condition_variable waitCv;

    void watcherLoop();
};

extern JSValue createBrightness(JQModuleEnv *env);
