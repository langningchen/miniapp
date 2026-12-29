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
#include <string>
#include <thread>

using namespace JQUTIL_NS;

// 流式识别会话：worker 线程只持有会话自身的 shared_ptr，不访问 JSSpeech。
struct SpeechStreamSession
{
    std::mutex mutex;
    bool recording = false;
    bool recognizing = false;
    bool done = true;
    std::string partialText;
    std::string finalText;
    std::string error;
    std::atomic<bool> stopRequested{false};
    std::atomic<bool> cancelRequested{false};
    std::atomic<int> recordPid{-1};
};

struct SpeechStreamRuntime
{
    std::mutex mutex;
    std::condition_variable cv;
    std::atomic<bool> stopping{false};
    int inflight = 0;
};

class JSSpeech : public JQPublishObject
{
public:
    JSSpeech();
    ~JSSpeech();

    // Speech.recognize([wavPath]): Promise<{ok:true, text:string}>
    void recognize(JQAsyncInfo &info);
    // 流式识别：开始/停止/取消/查询状态（均同步返回）。
    void startStream(JQFunctionInfo &info);
    void stopStream(JQFunctionInfo &info);
    void cancelStream(JQFunctionInfo &info);
    void getStreamState(JQFunctionInfo &info);

private:
    std::atomic<bool> cancelling{false};
    std::atomic<bool> running{false};
    std::thread worker;
    std::mutex streamMutex;
    std::shared_ptr<SpeechStreamSession> currentSession;
    std::shared_ptr<SpeechStreamRuntime> streamRuntime;

    void startStreamInternal(JQFunctionInfo &info);
};

extern JSValue createSpeech(JQModuleEnv *env);
