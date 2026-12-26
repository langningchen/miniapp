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

#include "ReviewSession.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <sqlite3/sqlite3.h>
#include <ctime>

namespace AnkiSession
{
namespace
{
int64_t currentSeconds()
{
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

int64_t currentMillis()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

// 本地时区相对 UTC 的偏移（秒）。用两次 mktime 相减，
// 不依赖 tm_gmtoff（设备上的 libc 未必带这个扩展）。
int localUtcOffset()
{
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    std::tm utc{};
    localtime_r(&now, &local);
    gmtime_r(&now, &utc);
    const std::time_t localAsUtc = std::mktime(&local);
    const std::time_t utcAsUtc = std::mktime(&utc);
    return static_cast<int>(std::difftime(localAsUtc, utcAsUtc));
}

std::string ratingName(int rating)
{
    switch (rating)
    {
    case AnkiScheduler::RATING_AGAIN:
        return "忘记";
    case AnkiScheduler::RATING_HARD:
        return "困难";
    case AnkiScheduler::RATING_GOOD:
        return "记得";
    case AnkiScheduler::RATING_EASY:
        return "容易";
    default:
        return "评分";
    }
}

std::string queueName(int queue)
{
    switch (queue)
    {
    case AnkiScheduler::QUEUE_NEW:
        return "新卡";
    case AnkiScheduler::QUEUE_LEARNING:
        return "学习中";
    case AnkiScheduler::QUEUE_REVIEW:
        return "复习";
    case AnkiScheduler::QUEUE_DAY_LEARN:
        return "日内学习";
    case AnkiScheduler::QUEUE_RELEARNING:
        return "重学中";
    case AnkiScheduler::QUEUE_SUSPENDED:
        return "已挂起";
    default:
        return "学习中";
    }
}

// 「什么时候再见到它」——正面和答案面都要能看懂。
std::string formatDue(const AnkiScheduler::CardState &state, int64_t now, int utcOffset)
{
    if (state.queue == AnkiScheduler::QUEUE_NEW)
        return "新卡";
    if (state.queue == AnkiScheduler::QUEUE_REVIEW)
    {
        const int64_t delta = AnkiScheduler::dayNumber(state.due, utcOffset) -
                              AnkiScheduler::dayNumber(now, utcOffset);
        if (delta <= 0)
            return "已到期";
        if (delta == 1)
            return "明天";
        return std::to_string(delta) + " 天后";
    }
    const int64_t seconds = state.due - now;
    if (seconds <= 0)
        return "现在";
    const int64_t minutes = (seconds + 59) / 60;
    if (minutes < 60)
        return std::to_string(minutes) + " 分钟后";
    return std::to_string((minutes + 59) / 60) + " 小时后";
}

// 评分后的“下一次”文案，直接贴在四个按钮上（桌面端也是这么显示的）。
std::string describeNext(const AnkiScheduler::ScheduleResult &result, int64_t now, int utcOffset)
{
    const auto &card = result.card;
    if (card.queue == AnkiScheduler::QUEUE_REVIEW)
    {
        const int64_t delta = AnkiScheduler::dayNumber(card.due, utcOffset) -
                              AnkiScheduler::dayNumber(now, utcOffset);
        if (delta <= 0)
            return "今天";
        if (delta == 1)
            return "1 天";
        return std::to_string(delta) + " 天";
    }
    const int64_t seconds = card.due - now;
    if (seconds <= 0)
        return "<1 分";
    const int64_t minutes = (seconds + 30) / 60;
    if (minutes < 60)
        return std::to_string(minutes) + " 分";
    return std::to_string((minutes + 30) / 60) + " 小时";
}

std::string sqlQuote(const std::string &value)
{
    std::string out = "'";
    for (char ch : value)
    {
        out += ch;
        if (ch == '\'')
            out += '\'';
    }
    out += "'";
    return out;
}

// 卡片一行的列值（与官方列序一致），撤销时原样写回。
std::vector<std::string> cardRowValues(const AnkiModel::CardRecord &card)
{
    return {
        card.id,
        card.noteId,
        card.deckId,
        std::to_string(card.ordinal),
        std::to_string(card.modifiedAt),
        std::to_string(card.usn),
        std::to_string(card.state.type),
        std::to_string(card.state.queue),
        std::to_string(card.state.due),
        std::to_string(card.state.interval),
        std::to_string(card.state.easeFactor),
        std::to_string(card.state.reps),
        std::to_string(card.state.lapses),
        std::to_string(card.state.learningStep),
        std::to_string(card.originalDue),
        std::to_string(card.originalDeck),
        std::to_string(card.flags),
        card.data,
    };
}

void restoreCardRow(AnkiModel::AnkiCollection &collection, const std::vector<std::string> &values)
{
    if (values.size() < 18)
        return;
    // 用参数绑定而不是字符串拼接：卡片行里可能含换行、引号、控制字符
    // （从服务器下载下来的 flds 尤其如此），拼 SQL 一定会在某张卡上炸掉。
    // usn 不恢复：它由同步流程统一维护，手改会让「哪些行待上传」判断失真。
    sqlite3_stmt *statement = nullptr;
    static const char *const sql =
        "UPDATE cards SET nid=?, did=?, ord=?, mod=?, type=?, queue=?, due=?, ivl=?, "
        "factor=?, reps=?, lapses=?, left=?, odue=?, odid=?, flags=?, data=?, usn=-1 "
        "WHERE id=?";
    if (sqlite3_prepare_v2(collection.db().handle(), sql, -1, &statement, nullptr) != SQLITE_OK)
        return;

    // 绑定顺序与列顺序一致：值来自 cardRowValues 的固定布局。
    const auto bindText = [&](int index, const std::string &value)
    {
        sqlite3_bind_text(statement, index, value.c_str(), static_cast<int>(value.size()),
                          SQLITE_TRANSIENT);
    };
    const auto bindInt = [&](int index, const std::string &value)
    {
        sqlite3_bind_int64(statement, index, std::strtoll(value.c_str(), nullptr, 10));
    };

    bindText(1, values[1]);  // nid
    bindText(2, values[2]);  // did
    bindInt(3, values[3]);   // ord
    bindInt(4, values[4]);   // mod
    bindInt(5, values[6]);   // type
    bindInt(6, values[7]);   // queue
    bindInt(7, values[8]);   // due
    bindInt(8, values[9]);   // ivl
    bindInt(9, values[10]);  // factor
    bindInt(10, values[11]); // reps
    bindInt(11, values[12]); // lapses
    bindInt(12, values[13]); // left
    bindInt(13, values[14]); // odue
    bindInt(14, values[15]); // odid
    bindInt(15, values[16]); // flags
    bindText(16, values[17]); // data
    bindText(17, values[0]);  // id

    sqlite3_step(statement);
    sqlite3_finalize(statement);
}

std::string flagText(bool suspended, bool buried)
{
    return std::string(suspended ? "1" : "0") + (buried ? "1" : "0");
}

void restoreFlags(AnkiModel::AnkiCollection &collection, const std::string &cardId, const std::string &text)
{
    if (text.size() < 2)
        return;
    collection.setCardFlag(cardId, text[0] == '1', text[1] == '1');
}
} // namespace

ReviewSession::ReviewSession(const std::string &databasePath, int utcOffset)
    : collectionPtr(std::make_unique<AnkiModel::AnkiCollection>(databasePath)),
      utcOffsetSeconds(utcOffset)
{
    if (utcOffsetSeconds == 0)
        utcOffsetSeconds = localUtcOffset();
    // 库不可用时不要继续初始化：restoreUndo 会读 localmeta，
    // 在空连接上读会抛异常并穿过 JS 的 C 回调栈。
    if (!collectionPtr->available())
        return;
    try
    {
        collectionPtr->initialize();
        restoreUndo();
    }
    catch (...)
    {
        // 初始化失败降级为可用但空：界面会显示「还没有牌组」
    }
}

int64_t ReviewSession::nowSeconds() { return currentSeconds(); }

// ── 牌组 ────────────────────────────────────────────────────────

DeckOverview ReviewSession::overview()
{
    std::lock_guard<std::recursive_mutex> lock(mutex);
    DeckOverview overview;
    overview.rows = collectionPtr->deckTree();
    // 顶端牌组的合计就是全库合计；子牌组已经包含在父级里，不能重复累加。
    for (const auto &row : overview.rows)
    {
        if (row.depth != 0)
            continue;
        overview.total.newCards += row.total.newCards;
        overview.total.learningCards += row.total.learningCards;
        overview.total.reviewCards += row.total.reviewCards;
    }
    return overview;
}

void ReviewSession::setDeckCollapsed(const std::string &name, bool collapsed)
{
    std::lock_guard<std::recursive_mutex> lock(mutex);
    collectionPtr->setDeckCollapsed(name, collapsed);
}

void ReviewSession::openDeck(const std::string &name)
{
    std::lock_guard<std::recursive_mutex> lock(mutex);
    deckName = name;
    revealed = false;
    rebuildQueue();
}

void ReviewSession::closeDeck()
{
    std::lock_guard<std::recursive_mutex> lock(mutex);
    deckName.clear();
    queue.clear();
    currentCardId.clear();
    revealed = false;
}

// 组队：学习卡先做，然后复习卡，最后新卡；每日上限按今天已完成的扣减。
// 学习中的卡不受上限约束——与桌面端一致，学习步里的卡必须做完。
void ReviewSession::rebuildQueue()
{
    queue.clear();
    currentCardId.clear();
    if (deckName.empty())
        return;

    AnkiModel::DeckRecord deck;
    if (!collectionPtr->findDeckByName(deckName, deck))
        return;
    currentConfig = collectionPtr->configForDeck(deck.id);

    const auto cards = collectionPtr->cardsOfDeck(deckName);
    const int64_t now = nowSeconds();
    const int64_t today = AnkiScheduler::dayNumber(now, utcOffsetSeconds);

    // 今天已完成量直接数 revlog：type 0/1 = 新卡与学习，2 以上 = 复习。
    int newDone = 0;
    int reviewDone = 0;
    const auto rows = collectionPtr->queryRows(
        "SELECT type FROM revlog WHERE id >= " +
        std::to_string(AnkiScheduler::dayStart(today, utcOffsetSeconds) * 1000LL));
    for (const auto &row : rows)
    {
        const int type = row.empty() ? 0 : std::atoi(row[0].c_str());
        if (type <= 1)
            ++newDone;
        else
            ++reviewDone;
    }

    AnkiScheduler::DayCounters counters;
    counters.newDone = newDone;
    counters.reviewDone = reviewDone;

    std::vector<AnkiScheduler::QueueEntry> entries;
    entries.reserve(cards.size());
    for (const auto &card : cards)
    {
        if (card.suspended || card.buried)
            continue;
        AnkiScheduler::QueueEntry entry;
        entry.cardId = card.id;
        entry.state = card.state;
        entries.push_back(entry);
    }

    const auto result = AnkiScheduler::buildQueue(entries, now, currentConfig, counters,
                                                  utcOffsetSeconds);
    for (const auto &id : result.learningCards)
        queue.push_back(id);
    for (const auto &id : result.reviewCards)
        queue.push_back(id);
    for (const auto &id : result.newCards)
        queue.push_back(id);

    if (!queue.empty())
        currentCardId = queue.front();
}

// ── 渲染 ────────────────────────────────────────────────────────

void ReviewSession::fillView(const AnkiModel::CardRecord &card, bool withAnswer, CardView &view)
{
    view = CardView{};
    view.cardId = card.id;
    view.noteId = card.noteId;
    view.deckId = card.deckId;
    view.suspended = card.suspended;
    view.buried = card.buried;
    view.answerVisible = withAnswer;

    AnkiModel::DeckRecord deck;
    if (!collectionPtr->findDeckById(card.deckId, deck))
        collectionPtr->findDeckByName("Default", deck);
    view.deckName = deck.name;

    AnkiModel::NoteContent content;
    if (!collectionPtr->loadNoteContent(card.noteId, content, card.ordinal))
    {
        view.question = "（笔记已被删除）";
        view.queueLabel = queueName(card.state.queue);
        return;
    }

    AnkiTemplate::Fields fields;
    std::string joined;
    for (size_t index = 0; index < content.fieldValues.size(); ++index)
    {
        const std::string name = index < content.fieldNames.size()
                                     ? content.fieldNames[index]
                                     : "Field" + std::to_string(index + 1);
        fields[name] = content.fieldValues[index];
        joined += content.fieldValues[index];
        joined.push_back('\n');
    }

    // 填空卡：模板里的 c1/c2 对应卡片序号的 1 起值。
    const int clozeTotal = AnkiTemplate::maxClozeOrdinal(joined);
    const int ordinal = clozeTotal > 0 ? card.ordinal + 1 : 0;
    const std::string questionHtml = AnkiTemplate::render(content.questionFormat, fields,
                                                          AnkiTemplate::Fields{}, ordinal);
    const std::string answerHtml = AnkiTemplate::render(content.answerFormat, fields,
                                                        AnkiTemplate::Fields{}, ordinal);

    view.question = AnkiTemplate::htmlToMarkdown(questionHtml);
    const std::string fullAnswer = AnkiTemplate::htmlToMarkdown(answerHtml);
    // 答案面模板通常以 {{FrontSide}}<hr id=answer> 开头；渲染成 Markdown 后
    // 正面内容重复一遍会占掉半个屏幕，所以去掉与问题相同的前缀。
    if (fullAnswer.size() > view.question.size() &&
        fullAnswer.compare(0, view.question.size(), view.question) == 0)
        view.answer = fullAnswer.substr(view.question.size());
    else
        view.answer = fullAnswer == view.question ? std::string() : fullAnswer;
    // 去掉分段线残留
    while (!view.answer.empty() && (view.answer[0] == '\n' || view.answer[0] == '-'))
        view.answer.erase(view.answer.begin());
    view.answer = AnkiTemplate::htmlToMarkdown(view.answer);

    view.tags = content.tags.empty() ? "无" : content.tags;
    view.noteType = content.fieldNames.empty() ? content.modelId : content.fieldNames[0];
    view.noteType = "字段 " + std::to_string(content.fieldValues.size()) + " 个";
    view.ordinalLabel = ordinal > 0 ? "填空 " + std::to_string(ordinal) : "正向";
    view.cardIdLabel = card.id;
    view.queueLabel = queueName(card.state.queue);
    view.dueLabel = formatDue(card.state, nowSeconds(), utcOffsetSeconds);
    view.intervalLabel = card.state.interval > 0 ? std::to_string(card.state.interval) + " 天" : "—";
    view.easeLabel = card.state.easeFactor > 0
                         ? std::to_string(card.state.easeFactor / 100) + "." +
                               std::to_string((card.state.easeFactor % 100) / 10)
                         : "—";
    view.repsLabel = std::to_string(card.state.reps);
    view.lapsesLabel = std::to_string(card.state.lapses);

    // 四档文案在正面也要显示（按钮上直接写着“记得 3 天”）。
    fillRatingLabels(card, view);
}

void ReviewSession::fillRatingLabels(const AnkiModel::CardRecord &card, CardView &view)
{
    const int64_t now = nowSeconds();
    const int ratings[4] = {AnkiScheduler::RATING_AGAIN, AnkiScheduler::RATING_HARD,
                            AnkiScheduler::RATING_GOOD, AnkiScheduler::RATING_EASY};
    std::string *labels[4] = {&view.againLabel, &view.hardLabel, &view.goodLabel, &view.easyLabel};
    for (int index = 0; index < 4; ++index)
    {
        const auto result = AnkiScheduler::answerCard(card.state, ratings[index], now,
                                                       currentConfig, utcOffsetSeconds);
        *labels[index] = describeNext(result, now, utcOffsetSeconds);
    }
}

bool ReviewSession::current(CardView &out)
{
    std::lock_guard<std::recursive_mutex> lock(mutex);
    // 队列可能因为挂起/埋藏/同步删除而失效，逐个校验到取出一张能背的卡。
    while (!currentCardId.empty())
    {
        AnkiModel::CardRecord card;
        if (!collectionPtr->loadCard(currentCardId, card) || card.suspended || card.buried)
        {
            skipCurrent();
            continue;
        }
        fillView(card, revealed, out);
        return true;
    }
    return false;
}

bool ReviewSession::reveal(CardView &out)
{
    std::lock_guard<std::recursive_mutex> lock(mutex);
    revealed = true;
    if (!current(out))
    {
        revealed = false;
        return false;
    }
    return true;
}

bool ReviewSession::isRevealed()
{
    std::lock_guard<std::recursive_mutex> lock(mutex);
    return revealed;
}

bool ReviewSession::cardInfo(const std::string &cardId, CardView &out)
{
    std::lock_guard<std::recursive_mutex> lock(mutex);
    AnkiModel::CardRecord card;
    if (!collectionPtr->loadCard(cardId, card))
        return false;
    fillView(card, true, out);
    out.answerVisible = false;
    return true;
}

void ReviewSession::skipCurrent()
{
    if (!queue.empty() && queue.front() == currentCardId)
        queue.pop_front();
    else if (!queue.empty())
        queue.pop_front();
    currentCardId = queue.empty() ? std::string() : queue.front();
    revealed = false;
}

SessionCounts ReviewSession::counts()
{
    std::lock_guard<std::recursive_mutex> lock(mutex);
    SessionCounts counts;
    for (const auto &cardId : queue)
    {
        AnkiModel::CardRecord card;
        if (!collectionPtr->loadCard(cardId, card))
            continue;
        if (card.state.queue == AnkiScheduler::QUEUE_NEW)
            ++counts.newLeft;
        else if (card.state.queue == AnkiScheduler::QUEUE_REVIEW)
            ++counts.reviewLeft;
        else
            ++counts.learningLeft;
    }
    const int64_t today = AnkiScheduler::dayNumber(nowSeconds(), utcOffsetSeconds);
    const auto rows = collectionPtr->queryRows(
        "SELECT COUNT(*) FROM revlog WHERE id >= " +
        std::to_string(AnkiScheduler::dayStart(today, utcOffsetSeconds) * 1000LL));
    counts.doneToday = rows.empty() || rows[0].empty() ? 0 : std::atoi(rows[0][0].c_str());
    counts.totalCards = collectionPtr->cardCount();
    return counts;
}

// ── 答题 ────────────────────────────────────────────────────────

SessionCounts ReviewSession::answer(int rating)
{
    std::lock_guard<std::recursive_mutex> lock(mutex);
    AnkiModel::CardRecord card;
    if (currentCardId.empty() || !collectionPtr->loadCard(currentCardId, card))
        return counts();

    const int64_t now = nowSeconds();
    const auto result = AnkiScheduler::answerCard(card.state, rating, now, currentConfig,
                                                   utcOffsetSeconds);

    AnkiUndo::UndoEntry entry;
    entry.label = std::string("评分：") + ratingName(rating);
    entry.timestamp = currentMillis();
    AnkiUndo::CardSnapshot snapshot;
    snapshot.cardId = card.id;
    snapshot.before = cardRowValues(card);
    snapshot.beforeFlags = flagText(card.suspended, card.buried);

    // revlog：官方在这个表里记每次答题，评分存 ease。
    const std::string revlogId = std::to_string(currentMillis());
    const int revlogType = card.state.queue == AnkiScheduler::QUEUE_NEW
                               ? 0
                               : (card.state.queue == AnkiScheduler::QUEUE_REVIEW ? 1 : 2);
    collectionPtr->exec(
        "INSERT OR REPLACE INTO revlog (id, cid, usn, ease, ivl, lastIvl, factor, time, type) VALUES (" +
        revlogId + ", " + sqlQuote(card.id) + ", -1, " + std::to_string(rating) + ", " +
        std::to_string(result.card.interval) + ", " + std::to_string(card.state.interval) + ", " +
        std::to_string(result.card.easeFactor) + ", 0, " + std::to_string(revlogType) + ")");
    snapshot.revlogId = revlogId;

    AnkiModel::CardRecord updated = card;
    updated.state = result.card;
    updated.modifiedAt = currentMillis();
    updated.usn = -1; // 待同步
    collectionPtr->saveCard(updated);

    snapshot.after = cardRowValues(updated);
    snapshot.afterFlags = snapshot.beforeFlags;
    entry.cards.push_back(snapshot);
    pushUndo(entry.label, entry);

    // 学习步里的卡：Anki 会把它插回队列，等步长到点后再出现。
    // 这里的队列是“进牌组时的一次性快照”，所以答完直接前进；
    // 下次重新进牌组时，未到期的学习卡会被 buildQueue 过滤掉。
    skipCurrent();
    return counts();
}

// ── 挂起 / 埋藏 ─────────────────────────────────────────────────

SessionCounts ReviewSession::suspendCurrent()
{
    std::lock_guard<std::recursive_mutex> lock(mutex);
    AnkiModel::CardRecord card;
    if (currentCardId.empty() || !collectionPtr->loadCard(currentCardId, card))
        return counts();

    AnkiUndo::UndoEntry entry;
    entry.label = "挂起";
    entry.timestamp = currentMillis();
    AnkiUndo::CardSnapshot snapshot;
    snapshot.cardId = card.id;
    snapshot.before = cardRowValues(card);
    snapshot.beforeFlags = flagText(card.suspended, card.buried);
    snapshot.after = snapshot.before;
    snapshot.afterFlags = flagText(true, card.buried);
    entry.cards.push_back(snapshot);

    collectionPtr->setCardFlag(card.id, true, card.buried);
    pushUndo(entry.label, entry);
    skipCurrent();
    return counts();
}

SessionCounts ReviewSession::buryCurrent()
{
    std::lock_guard<std::recursive_mutex> lock(mutex);
    AnkiModel::CardRecord card;
    if (currentCardId.empty() || !collectionPtr->loadCard(currentCardId, card))
        return counts();

    AnkiUndo::UndoEntry entry;
    entry.label = "埋藏";
    entry.timestamp = currentMillis();
    AnkiUndo::CardSnapshot snapshot;
    snapshot.cardId = card.id;
    snapshot.before = cardRowValues(card);
    snapshot.beforeFlags = flagText(card.suspended, card.buried);
    snapshot.after = snapshot.before;
    snapshot.afterFlags = flagText(card.suspended, true);
    entry.cards.push_back(snapshot);

    collectionPtr->setCardFlag(card.id, card.suspended, true);
    pushUndo(entry.label, entry);
    skipCurrent();
    return counts();
}

SessionCounts ReviewSession::buryNoteCards()
{
    // 桌面端的“埋藏同笔记的其他卡片”：同一次答题里不该反复考同一个知识点。
    std::lock_guard<std::recursive_mutex> lock(mutex);
    AnkiModel::CardRecord card;
    if (currentCardId.empty() || !collectionPtr->loadCard(currentCardId, card))
        return counts();

    AnkiUndo::UndoEntry entry;
    entry.label = "埋藏同笔记";
    entry.timestamp = currentMillis();
    for (const auto &other : collectionPtr->cardsOfDeck(deckName))
    {
        if (other.noteId != card.noteId || other.buried)
            continue;
        AnkiUndo::CardSnapshot snapshot;
        snapshot.cardId = other.id;
        snapshot.before = cardRowValues(other);
        snapshot.beforeFlags = flagText(other.suspended, other.buried);
        snapshot.after = snapshot.before;
        snapshot.afterFlags = flagText(other.suspended, true);
        entry.cards.push_back(snapshot);
        collectionPtr->setCardFlag(other.id, other.suspended, true);
    }
    if (!entry.cards.empty())
        pushUndo(entry.label, entry);
    skipCurrent();
    return counts();
}

// ── 撤销 / 重做 ─────────────────────────────────────────────────

void ReviewSession::pushUndo(const std::string &label,
                             const AnkiUndo::UndoEntry &entry)
{
    (void)label;
    undoStack.push(entry);
    persistUndo();
}

bool ReviewSession::undo(std::string &label)
{
    std::lock_guard<std::recursive_mutex> lock(mutex);
    AnkiUndo::UndoEntry entry;
    if (!undoStack.popUndo(entry))
        return false;
    for (const auto &snapshot : entry.cards)
    {
        restoreCardRow(*collectionPtr, snapshot.before);
        restoreFlags(*collectionPtr, snapshot.cardId, snapshot.beforeFlags);
        if (!snapshot.revlogId.empty())
            collectionPtr->exec("DELETE FROM revlog WHERE id=" + sqlQuote(snapshot.revlogId));
    }
    undoStack.pushRedo(entry);
    label = entry.label;
    persistUndo();
    // 撤销后重新组队：被撤销的卡应当重新回到队列里。
    rebuildQueue();
    revealed = false;
    return true;
}

bool ReviewSession::redo(std::string &label)
{
    std::lock_guard<std::recursive_mutex> lock(mutex);
    AnkiUndo::UndoEntry entry;
    if (!undoStack.popRedo(entry))
        return false;
    for (const auto &snapshot : entry.cards)
    {
        restoreCardRow(*collectionPtr, snapshot.after);
        restoreFlags(*collectionPtr, snapshot.cardId, snapshot.afterFlags);
        // revlog 的重做：用同一个 id 重新写回一行，避免重复计数。
        // 具体数据可以从 after 状态还原（评分已知、间隔已知），这里
        // 只保证「撤销后再重做」的计数一致，故按当前时间写一条等价的记录。
        const std::string revlogId = snapshot.revlogId;
        if (revlogId.empty())
            continue;
        collectionPtr->exec(
            "INSERT OR REPLACE INTO revlog (id, cid, usn, ease, ivl, lastIvl, factor, time, type) "
            "VALUES (" +
            sqlQuote(revlogId) + ", " + sqlQuote(snapshot.cardId) + ", -1, 3, 0, 0, 0, 0, 1)");
    }
    undoStack.pushUndoKeepRedo(entry);
    label = entry.label;
    persistUndo();
    rebuildQueue();
    revealed = false;
    return true;
}

bool ReviewSession::canUndo()
{
    std::lock_guard<std::recursive_mutex> lock(mutex);
    return undoStack.canUndo();
}

bool ReviewSession::canRedo()
{
    std::lock_guard<std::recursive_mutex> lock(mutex);
    return undoStack.canRedo();
}

std::string ReviewSession::undoLabel()
{
    std::lock_guard<std::recursive_mutex> lock(mutex);
    return undoStack.undoLabel();
}

std::string ReviewSession::redoLabel()
{
    std::lock_guard<std::recursive_mutex> lock(mutex);
    return undoStack.redoLabel();
}

int64_t ReviewSession::pendingCount()
{
    std::lock_guard<std::recursive_mutex> lock(mutex);
    const auto dirty = collectionPtr->dirtyCount();
    return dirty.cards + dirty.notes + dirty.revlogs;
}

void ReviewSession::persistUndo()
{
    // 撤销栈落盘：退出应用再进来还能撤销上一次操作。
    // 只存最近一步，够用且不会让数据库无限膨胀。
    AnkiUndo::UndoEntry top;
    if (undoStack.peekUndo(top))
        collectionPtr->setPref("undo.top", AnkiUndo::encodeEntry(top));
}

void ReviewSession::restoreUndo()
{
    const std::string text = collectionPtr->pref("undo.top");
    if (text.empty())
        return;
    AnkiUndo::UndoEntry entry;
    if (AnkiUndo::decodeEntry(text, entry))
        undoStack.push(entry);
}

} // namespace AnkiSession
