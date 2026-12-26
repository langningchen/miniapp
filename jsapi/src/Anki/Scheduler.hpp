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

// Anki 排期内核（纯函数，不碰数据库、不碰网络）。
//
// 这里是对 Anki 现行算法（v3，即 FSRS-6 之前的 SM-2 改良版）的移植：
//   - 学习步（learning steps）、毕业间隔（graduating interval）、
//     简单间隔（easy interval）
//   - lapse 后重新学习：relearning steps、新间隔 = 旧间隔 × (0.2~1.0]
//   - 4 档评分的间隔乘数 1.2 / 3.15 / 4.0（Easy 再乘 easy bonus）
//   - fuzz（间隔抖动）、最大间隔上限（maximum interval）
//   - 今天到期判断、按牌组每日上限（new/day、rev/day）组队列
//
// 之所以放在主机上可编译的纯逻辑里，是为了能脱离设备跑单测
// （见 jsapi/tests/test_anki_schedule.cpp）。设备上没调试器，
// 排期算错的代价比界面算错高得多。

#include <cstdint>
#include <string>
#include <vector>

namespace AnkiScheduler
{
// 评分档位，与 Anki 的 CardAnswer 顺序一致。
enum Rating : int
{
    RATING_AGAIN = 1,
    RATING_HARD = 2,
    RATING_GOOD = 3,
    RATING_EASY = 4,
};

// 卡片队列，与 Anki 的 queue 字段一致。
enum Queue : int
{
    QUEUE_SUSPENDED = -1,
    QUEUE_NEW = 0,
    QUEUE_LEARNING = 1,
    QUEUE_REVIEW = 2,
    QUEUE_DAY_LEARN = 3,
    QUEUE_PREVIEW = 4,
    QUEUE_RELEARNING = -3,
};

// 一天的长度固定 24 小时。设备没有“跨天时间点”设置，
// 统一用本地零点切换日期，省掉一份容易算错的偏移逻辑。
static constexpr int64_t SECONDS_PER_DAY = 86400;
// 未到取整时间点时的“模糊间隔”上限（秒）。取整间隔后按比例抖动，
// 避免同一天新学的卡片永远堆在同一天。
static constexpr int64_t MAX_IVL_FOR_FUZZ = 2 * SECONDS_PER_DAY;
static constexpr int64_t MIN_IVL_FOR_FUZZ = 3 * SECONDS_PER_DAY;

// 牌组（deck）的排期配置。
struct DeckConfig
{
    int newPerDay = 20;
    int reviewsPerDay = 200;
    // 学习步，单位分钟；空表示 1m / 10m。
    std::vector<double> learnSteps{1.0, 10.0};
    std::vector<double> relearnSteps{10.0};
    int graduatingInterval = 1;
    int easyInterval = 4;
    // 新卡片间隔（天），用于计算轻松间隔的夹取下限。
    int initialEase = 2500;
    bool fuzz = true;
    int maxInterval = 36500;
    // 间隔乘数，单位千分之一：hard / good / easy。
    int hardMultiplierPermille = 1200;
    int goodMultiplierPermille = 2500;
    int easyMultiplierPermille = 3500;
    // 长间隔（天）的乘数，>= 该值用 long 版本。
    int multiplierBoundaryDays = 7;
    int longHardMultiplierPermille = 1200;
    int longGoodMultiplierPermille = 2600;
    int longEasyMultiplierPermille = 3200;
    // 失忆后新间隔的最小保留比例，单位千分之一。
    int lapseMultiplierPermille = 0;
    int minLapseIntervalDays = 1;
};

// 卡片的排期状态。字段与 Anki 的卡片列一一对应，
// 同步时按相同语义写进 collection 的 SQLite 列（见 Collection.cpp）。
struct CardState
{
    // reps：非 relearning 状态下在 review 队列答题的次数（Anki 的 reps）
    int reps = 0;
    // lapses：从 review 落到 relearning 的次数
    int lapses = 0;
    // 间隔，单位天。0 表示还没有“毕业”间隔。
    int interval = 0;
    // 难度系数，单位千分之一（2500 = 2.5）
    int easeFactor = 2500;
    // 剩余学习步下标（0 起）。learning / relearning 时有效。
    int learningStep = 0;
    // 当前队列
    int queue = QUEUE_NEW;
    // 到期时间（秒级 unix 时间戳，UTC）
    int64_t due = 0;
    // 最后一次复习时间（秒级 unix 时间戳）
    int64_t lastReview = 0;
    // 修改时间（毫秒级，用于同步冲突判定）
    int64_t modifiedAt = 0;
    int type = 0;
};

// 一次答题产生的排期结果。
struct ScheduleResult
{
    CardState card;
    // 本次答题后该卡在队列里的位置（Anki 的「本卡到期时间」），
    // 界面用来显示「下一次见到它的时间」。
    int64_t dueAfter = 0;
};

// 取整到天。day 以 UTC 秒为基准，按本地时区偏移平移。
int64_t dayNumber(int64_t timestampSeconds, int utcOffsetSeconds = 0);
int64_t dayStart(int64_t day, int utcOffsetSeconds = 0);

// 间隔夹取：[min, max]，并按 fuzz 抖动。
int clampInterval(int days, const DeckConfig &config);
// 抖动后的间隔：对 long interval 按 0.95~1.05 抖动，短期按 ±1 天。
int fuzzedInterval(int days, const DeckConfig &config);

// 是否今天到期（含逾期）。now 为当前秒级时间戳。
bool isDue(const CardState &card, int64_t now, const DeckConfig &config,
           int utcOffsetSeconds = 0);

// 新卡片的初始状态。
CardState newCard(int64_t now);

// 对一张卡按评分算新状态。now 为答题时刻；release 为当前 Anki 版本信息，
// 用于兼容“新卡片间隔”等配置。
ScheduleResult answerCard(const CardState &card, int rating, int64_t now,
                          const DeckConfig &config, int utcOffsetSeconds = 0);

// 卡片应当归入的队列分类（界面/计数用）：
//   0 = new, 1 = learning（含 relearning / day_learn）, 2 = review, 3 = suspended
int countBucket(const CardState &card, int64_t now, const DeckConfig &config,
                int utcOffsetSeconds = 0);

// 牌组今日已新学/已复习的计数，用于按上限组队列。
struct DayCounters
{
    int newDone = 0;
    int reviewDone = 0;
};

// 组队列时需要的最小卡片信息。
struct QueueEntry
{
    std::string cardId;
    CardState state;
};

struct QueueResult
{
    std::string error;
    // 当前应当展示的卡片（学习卡优先，然后复习卡，最后新卡），
    // 顺序与 Anki 的「学习 → 复习 → 新卡」一致。
    std::vector<std::string> learningCards;
    std::vector<std::string> reviewCards;
    std::vector<std::string> newCards;
    // 当天是否还有剩余额度
    int newRemaining = 0;
    int reviewRemaining = 0;
};

// 按牌组配置与今天的完成量，把候选卡分组。
// 学习中的卡不受每日上限约束（Anki 也是如此：学习步里的卡必须做完）。
QueueResult buildQueue(const std::vector<QueueEntry> &cards, int64_t now,
                       const DeckConfig &config, const DayCounters &counters,
                       int utcOffsetSeconds = 0);

// 解析 Anki 牌组配置里的步骤串（"1m 10m" / "10m"），单位强制为分钟。
std::vector<double> parseSteps(const std::string &raw);
// 反向序列化，写回同步用的配置 JSON。
std::string stepsToString(const std::vector<double> &steps);

// 把秒换算成「下一次」的展示时间；不足一天返回空（界面显示时间点）。
std::string describeInterval(int64_t seconds);

} // namespace AnkiScheduler
