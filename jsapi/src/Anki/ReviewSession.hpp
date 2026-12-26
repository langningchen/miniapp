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

// 复习会话：把「本地库 + 排期 + 撤销」串成背诵界面需要的一个对象。
//
// 状态机与桌面端一致：
//   正面（问题） --显示答案--> 背面（问题+答案） --评分--> 下一张
// 队列空了就返回空结果，界面显示“本牌组今天已完成”。
//
// 排期全交给 Scheduler，撤销全交给 UndoStack，这一层只负责
// “当前展示哪张卡”“答完怎么回到队列”“挂起/埋藏之后怎么继续”。

#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "AnkiCollection.hpp"
#include "Scheduler.hpp"
#include "Template.hpp"
#include "Undo.hpp"

namespace AnkiSession
{
// 已经渲染好的卡片，界面直接拿去排版。
struct CardView
{
    std::string cardId;
    std::string noteId;
    std::string deckId;
    std::string deckName;
    // Markdown 源码，交给前端已有的渲染器
    std::string question;
    std::string answer;
    // 卡片信息面板
    std::string noteType;
    std::string tags;
    std::string queueLabel;
    std::string dueLabel;
    std::string intervalLabel;
    std::string easeLabel;
    std::string repsLabel;
    std::string lapsesLabel;
    std::string ordinalLabel;
    std::string cardIdLabel;
    // 四档按钮上的预估间隔
    std::string againLabel;
    std::string hardLabel;
    std::string goodLabel;
    std::string easyLabel;
    bool suspended = false;
    bool buried = false;
    bool answerVisible = false;
};

struct SessionCounts
{
    // 当前队列里还剩多少（已按每日上限裁剪）
    int learningLeft = 0;
    int reviewLeft = 0;
    int newLeft = 0;
    // 今天已完成的次数（新学 + 复习）
    int doneToday = 0;
    int totalCards = 0;
};

struct DeckOverview
{
    std::vector<AnkiDeck::DeckRow> rows;
    AnkiDeck::CardCount total;
};

class ReviewSession
{
public:
    ReviewSession(const std::string &databasePath, int utcOffsetSeconds = 0);
    ~ReviewSession() = default;

    AnkiModel::AnkiCollection &collection() { return *collectionPtr; }

    // ── 牌组 ────────────────────────────────────────────────────
    DeckOverview overview();
    void setDeckCollapsed(const std::string &name, bool collapsed);

    // 打开牌组（含子孙牌组，和桌面端点父牌组的行为一致）。
    void openDeck(const std::string &deckName);
    void closeDeck();
    std::string currentDeck() { return deckName; }

    // ── 当前卡片 ────────────────────────────────────────────────
    bool current(CardView &out);
    // 显示答案。返回 false 表示当前没有卡片。
    bool reveal(CardView &out);
    bool isRevealed();
    // 读取任意卡片的信息面板（不改变会话状态）
    bool cardInfo(const std::string &cardId, CardView &out);

    // ── 操作 ────────────────────────────────────────────────────
    // 评分：1 忘记 / 2 困难 / 3 记得 / 4 容易。返回答案面是否仍然可见
    // （学习步里的小卡答完会回到队列，界面继续展示下一张）。
    SessionCounts answer(int rating);
    SessionCounts suspendCurrent();
    SessionCounts buryCurrent();
    SessionCounts buryNoteCards();

    // ── 撤销 / 重做 ─────────────────────────────────────────────
    bool undo(std::string &label);
    bool redo(std::string &label);
    bool canUndo();
    bool canRedo();
    std::string undoLabel();
    std::string redoLabel();
    SessionCounts counts();

    // ── 同步用：本地改动摘要 ────────────────────────────────────
    int64_t pendingCount();

private:
    std::unique_ptr<AnkiModel::AnkiCollection> collectionPtr;
    std::string deckName;
    std::deque<std::string> queue;
    std::string currentCardId;
    bool revealed = false;
    int utcOffsetSeconds = 0;
    AnkiUndo::UndoStack undoStack;
    // 当前牌组的配置（每日上限、步长、间隔乘数）；openDeck 时读一次。
    AnkiScheduler::DeckConfig currentConfig;

    mutable std::recursive_mutex mutex;

    void rebuildQueue();
    void skipCurrent();
    int64_t nowSeconds();
    // 渲染 helper
    void fillView(const AnkiModel::CardRecord &card, bool withAnswer, CardView &view);
    // 四档预估：对同一张卡用四个评分各算一次。
    void fillRatingLabels(const AnkiModel::CardRecord &card, CardView &view);
    // 记录一个操作（答题 / 挂起 / 埋藏）用于撤销。
    void pushUndo(const std::string &label, const AnkiUndo::UndoEntry &entry);
    void persistUndo();
    void restoreUndo();
};

} // namespace AnkiSession
