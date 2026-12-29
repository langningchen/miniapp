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
#include <memory>
#include <mutex>

using namespace JQUTIL_NS;

// 每次请求共享的取消位与在途计数；析构时等所有在途请求结束。
struct GatekeeperRequestState
{
    std::atomic<bool> stopping{false};
    std::atomic<int> inflight{0};
    std::mutex mutex;
    std::condition_variable cv;
};

class JSGatekeeper : public JQPublishObject
{
public:
    JSGatekeeper();
    ~JSGatekeeper();

    void login(JQAsyncInfo &info);
    void action(JQAsyncInfo &info);

private:
    std::shared_ptr<GatekeeperRequestState> state;
};

extern JSValue createGatekeeper(JQModuleEnv *env);
