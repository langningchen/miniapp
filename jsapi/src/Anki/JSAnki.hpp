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

// Anki 背诵模块的 JS 绑定。
//
// 这里不再自己实现排期/集合引擎，而是复用旧版已经验证过的 Rust Anki 后端
// （/userdisk/libanki.so，Anki 官方 Rust 内核的 C ABI 封装）。旧版实现位于
// 旧的 miniapp 安装包内；本文件按旧版 JSAnki 的接口重新接上它。
//
// 同步方法（JQFunctionInfo）用于快速本地读写；同步网络操作走 Promise。

#include <jqutil_v2/jqutil.h>

using namespace JQUTIL_NS;

class JSAnki : public JQPublishObject
{
public:
    JSAnki();
    ~JSAnki();

    void initialize(JQFunctionInfo &info);

    // 牌组 / 卡片
    void getDecks(JQFunctionInfo &info);
    void isDecksCacheStale(JQFunctionInfo &info);
    void getDueCards(JQFunctionInfo &info);
    void getDueCount(JQFunctionInfo &info);
    void getNextDueCard(JQFunctionInfo &info);
    void getCard(JQFunctionInfo &info);
    void getNextLabels(JQFunctionInfo &info);
    void answerCard(JQFunctionInfo &info);
    void undoLastAnswer(JQFunctionInfo &info);
    void redoLastAnswer(JQFunctionInfo &info);
    void suspendCard(JQFunctionInfo &info);
    void buryCard(JQFunctionInfo &info);
    void renderCardHtml(JQFunctionInfo &info);

    // 设置
    void getCardHistory(JQFunctionInfo &info);
    void getDeckPresets(JQFunctionInfo &info);
    void setDeckCollapsed(JQFunctionInfo &info);
    void unburyDeck(JQFunctionInfo &info);
    void rebuildFilteredDeck(JQFunctionInfo &info);
    void emptyFilteredDeck(JQFunctionInfo &info);
    void customStudyLimit(JQFunctionInfo &info);
    void customStudyCreate(JQFunctionInfo &info);
    void getDeckPreset(JQFunctionInfo &info);
    void setDeckPreset(JQFunctionInfo &info);
    void setDeckLimits(JQFunctionInfo &info);
    void setDeckPresetId(JQFunctionInfo &info);
    void cloneDeckPreset(JQFunctionInfo &info);
    void getDesiredRetention(JQFunctionInfo &info);
    void setDesiredRetention(JQFunctionInfo &info);
    void getNewSteps(JQFunctionInfo &info);
    void setNewSteps(JQFunctionInfo &info);
    void getRelearnSteps(JQFunctionInfo &info);
    void setRelearnSteps(JQFunctionInfo &info);
    void getStudiedToday(JQFunctionInfo &info);
    void getTimerMaxSeconds(JQFunctionInfo &info);
    void setTimerMaxSeconds(JQFunctionInfo &info);
    void storageGet(JQFunctionInfo &info);
    void storageSet(JQFunctionInfo &info);

    // 同步
    void isLoggedIn(JQFunctionInfo &info);
    void hasUnsyncedReviews(JQFunctionInfo &info);
    void getSyncSettings(JQFunctionInfo &info);
    void syncLogin(JQAsyncInfo &info);
    void syncNormal(JQAsyncInfo &info);
    void syncFull(JQAsyncInfo &info);
    void syncForceDownload(JQAsyncInfo &info);
    void syncUpload(JQAsyncInfo &info);

    // 调试
    void trace(JQFunctionInfo &info);

private:
    struct Impl;
    Impl *impl;
};

extern JSValue createAnki(JQModuleEnv *env);
