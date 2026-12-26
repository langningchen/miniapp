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

#include "Scheduler.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <cstdio>

namespace AnkiScheduler
{
namespace
{
// Anki 的 hard 乘数在长间隔区是 1.2，短间隔区也是 1.2；
// 但 hard 的“最小 +1 天”规则对所有档位都适用。
constexpr int64_t SECONDS_PER_MINUTE = 60;

// 抖动用的稳定噪声：同一输入永远得到同一结果。
// 界面会为四个档位各算一次“下次间隔”，如果抖动带随机性，
// 同一个档位两次计算的间隔不同，按钮上的数字就会跳变。
uint32_t stableNoise(int64_t seed)
{
    uint64_t x = static_cast<uint64_t>(seed) + 0x9E3779B97F4A7C15ULL;
    x ^= x >> 30;
    x *= 0xBF58476D1CE4E5B9ULL;
    x ^= x >> 27;
    x *= 0x94D049BB133111EBULL;
    x ^= x >> 31;
    return static_cast<uint32_t>(x);
}

} // namespace

int64_t dayNumber(int64_t timestampSeconds, int utcOffsetSeconds)
{
    const int64_t shifted = timestampSeconds + utcOffsetSeconds;
    // 负数时间戳向下取整，避免 1970 年之前落到错误的日期。
    if (shifted < 0 && shifted % SECONDS_PER_DAY != 0)
        return shifted / SECONDS_PER_DAY - 1;
    return shifted / SECONDS_PER_DAY;
}

int64_t dayStart(int64_t day, int utcOffsetSeconds)
{
    return day * SECONDS_PER_DAY - utcOffsetSeconds;
}

int fuzzedInterval(int days, const DeckConfig &config)
{
    if (!config.fuzz || days < 3)
        return days;
    if (days < 7)
        return days + 1;
    // Anki：在 ±(5%, 抖动上限) 之间取值，这里用固定比例 + 稳定噪声，
    // 保证同一输入永远得到同一结果。
    const double delta = static_cast<double>(days) * 0.05;
    const uint32_t noise = stableNoise(static_cast<int64_t>(days) * 7919);
    const double span = delta - 2.0;
    if (span <= 0)
        return days;
    const double offset = (static_cast<double>(noise % 1000) / 1000.0) * 2.0 * span - span;
    const int64_t result = static_cast<int64_t>(std::llround(static_cast<double>(days) + offset));
    return static_cast<int>(std::max<int64_t>(2, result));
}

int clampInterval(int days, const DeckConfig &config)
{
    if (days < 1)
        days = 1;
    if (days > config.maxInterval)
        days = config.maxInterval;
    // 抖动必须在夹取之后再夹一次：抖动是双向的，先夹后抖会让结果
    // 越过 maxInterval（Anki 的实现同样在最后再夹一遍上限）。
    int fuzzed = fuzzedInterval(days, config);
    if (fuzzed > config.maxInterval)
        fuzzed = config.maxInterval;
    if (fuzzed < 1)
        fuzzed = 1;
    return fuzzed;
}

bool isDue(const CardState &card, int64_t now, const DeckConfig &config,
           int utcOffsetSeconds)
{
    (void)config;
    if (card.queue == QUEUE_SUSPENDED)
        return false;
    if (card.queue == QUEUE_NEW)
        return true;
    if (card.queue == QUEUE_REVIEW)
        return dayNumber(card.due, utcOffsetSeconds) <= dayNumber(now, utcOffsetSeconds);
    // 学习 / 重学 / 日内学习：到期时间就是绝对时间点。
    return card.due <= now;
}

int countBucket(const CardState &card, int64_t now, const DeckConfig &config,
                int utcOffsetSeconds)
{
    (void)now;
    (void)config;
    (void)utcOffsetSeconds;
    if (card.queue == QUEUE_SUSPENDED)
        return 3;
    if (card.queue == QUEUE_NEW)
        return 0;
    if (card.queue == QUEUE_REVIEW)
        return 2;
    return 1;
}

CardState newCard(int64_t now)
{
    CardState card;
    card.queue = QUEUE_NEW;
    card.type = 0;
    card.due = dayNumber(now);
    card.interval = 0;
    card.easeFactor = 2500;
    card.learningStep = 0;
    card.reps = 0;
    card.lapses = 0;
    card.lastReview = 0;
    card.modifiedAt = now * 1000;
    return card;
}

namespace
{
// 学习/重学状态的答题：返回新的剩余秒数与是否毕业。
struct StepOutcome
{
    bool graduated = false;
    int64_t delaySeconds = 0;
    int step = 0;
};

StepOutcome stepCard(const std::vector<double> &steps, int currentStep, int rating)
{
    StepOutcome out;
    const int stepCount = static_cast<int>(steps.size());
    // Anki：重学步按当前下标判断是否最后一步；学习步同理。
    const int lastStep = stepCount - 1;

    if (rating == RATING_AGAIN)
    {
        // 回到第一步。只有一步时不重新计时（Anki：只有一步就不再重复）
        out.graduated = false;
        out.step = 0;
        out.delaySeconds = stepCount > 0 ? static_cast<int64_t>(steps[0] * SECONDS_PER_MINUTE) : 600;
        if (stepCount == 1)
            out.delaySeconds = static_cast<int64_t>(steps[0] * SECONDS_PER_MINUTE);
        return out;
    }

    if (rating == RATING_HARD)
    {
        if (currentStep == 0)
        {
            // 仍在第一步，延迟为步长的 1.5 倍（Anki 的 hard 处理）
            out.step = 0;
            out.delaySeconds = static_cast<int64_t>(steps[0] * SECONDS_PER_MINUTE * 1.5);
            return out;
        }
        // 其余情况原地停留，延迟取当前步与下一步的中点
        out.step = currentStep;
        const double current = steps[currentStep];
        const double next = currentStep < lastStep ? steps[currentStep + 1] : current * 1.5;
        out.delaySeconds = static_cast<int64_t>((current + next) / 2.0 * SECONDS_PER_MINUTE);
        return out;
    }

    if (rating == RATING_GOOD)
    {
        if (currentStep < lastStep)
        {
            out.step = currentStep + 1;
            out.delaySeconds = static_cast<int64_t>(steps[out.step] * SECONDS_PER_MINUTE);
            return out;
        }
        out.graduated = true;
        return out;
    }

    out.graduated = true;
    return out;
}
} // namespace

ScheduleResult answerCard(const CardState &card, int rating, int64_t now,
                          const DeckConfig &config, int utcOffsetSeconds)
{
    ScheduleResult result;
    CardState next = card;
    if (rating < RATING_AGAIN)
        rating = RATING_AGAIN;
    if (rating > RATING_EASY)
        rating = RATING_EASY;

    next.modifiedAt = now * 1000;
    next.lastReview = now;
    const int64_t today = dayNumber(now, utcOffsetSeconds);

    const bool inLearning = card.queue == QUEUE_NEW || card.queue == QUEUE_LEARNING ||
                            card.queue == QUEUE_DAY_LEARN;
    const bool inRelearning = card.queue == QUEUE_RELEARNING;

    // ── 学习 / 新卡 ────────────────────────────────────────────────
    if (inLearning)
    {
        next.type = 0;
        // 新卡第一次作答：按配置的初始难度系数记一次。
        if (card.queue == QUEUE_NEW && card.easeFactor <= 0)
            next.easeFactor = config.initialEase;

        const StepOutcome outcome = stepCard(config.learnSteps, card.learningStep, rating);
        if (!outcome.graduated)
        {
            next.queue = outcome.delaySeconds >= SECONDS_PER_DAY ? QUEUE_DAY_LEARN : QUEUE_LEARNING;
            next.learningStep = outcome.step;
            next.due = now + outcome.delaySeconds;
            if (rating == RATING_EASY && config.learnSteps.empty())
                next.queue = QUEUE_LEARNING;
            result.card = next;
            result.dueAfter = next.due;
            return result;
        }

        // 毕业
        int intervalDays = config.graduatingInterval;
        if (rating == RATING_EASY)
            intervalDays = std::max(config.easyInterval, config.graduatingInterval + 1);
        next.queue = QUEUE_REVIEW;
        next.type = 2;
        next.interval = clampInterval(intervalDays, config);
        next.due = dayStart(today + next.interval, utcOffsetSeconds);
        next.learningStep = 0;
        next.reps = 0;
        result.card = next;
        result.dueAfter = next.due;
        return result;
    }

    // ── 复习 / 重学 ────────────────────────────────────────────────
    if (inRelearning)
    {
        next.type = 3;
        const StepOutcome outcome = stepCard(config.relearnSteps, card.learningStep, rating);
        if (!outcome.graduated)
        {
            next.queue = QUEUE_RELEARNING;
            next.learningStep = outcome.step;
            next.due = now + outcome.delaySeconds;
            result.card = next;
            result.dueAfter = next.due;
            return result;
        }
        // 重学毕业：用休息后重新计算出的间隔
        int intervalDays = card.interval;
        if (intervalDays < config.minLapseIntervalDays)
            intervalDays = config.minLapseIntervalDays;
        next.queue = QUEUE_REVIEW;
        next.learningStep = 0;
        if (rating == RATING_GOOD || rating == RATING_HARD)
        {
            next.interval = clampInterval(static_cast<int>(std::max(1.0, intervalDays * 1.0)), config);
        }
        else if (rating == RATING_EASY)
        {
            next.interval = clampInterval(std::max(intervalDays + 1, config.easyInterval), config);
        }
        next.due = dayStart(today + next.interval, utcOffsetSeconds);
        result.card = next;
        result.dueAfter = next.due;
        return result;
    }

    // 复习卡
    next.type = 2;
    const int oldInterval = std::max(1, card.interval);
    const bool isEarly = dayNumber(card.due, utcOffsetSeconds) > today;

    if (rating == RATING_AGAIN)
    {
        // 失忆：进入重学队列，间隔按比例缩减。
        next.lapses = card.lapses + 1;
        next.easeFactor = std::max(1300, card.easeFactor - 200);
        double newInterval = oldInterval * (config.lapseMultiplierPermille > 0
                                                ? config.lapseMultiplierPermille / 1000.0
                                                : 0.5);
        if (newInterval < config.minLapseIntervalDays)
            newInterval = config.minLapseIntervalDays;
        next.interval = static_cast<int>(newInterval);
        next.queue = QUEUE_RELEARNING;
        next.learningStep = 0;
        const double firstStep = config.relearnSteps.empty() ? 10.0 : config.relearnSteps.front();
        next.due = now + static_cast<int64_t>(firstStep * SECONDS_PER_MINUTE);
        result.card = next;
        result.dueAfter = next.due;
        return result;
    }

    // 难度系数的更新只发生在「非提前复习」的情况。
    if (!isEarly)
    {
        if (rating == RATING_HARD)
            next.easeFactor = std::max(1300, card.easeFactor - 150);
        else if (rating == RATING_EASY)
            next.easeFactor = card.easeFactor + 150;
    }

    int goodPermille = config.goodMultiplierPermille;
    int hardPermille = config.hardMultiplierPermille;
    int easyPermille = config.easyMultiplierPermille;
    if (oldInterval >= config.multiplierBoundaryDays)
    {
        hardPermille = config.longHardMultiplierPermille;
        goodPermille = config.longGoodMultiplierPermille;
        easyPermille = config.longEasyMultiplierPermille;
    }

    double newInterval = static_cast<double>(oldInterval);
    switch (rating)
    {
    case RATING_HARD:
        // hard 至少 +1 天
        newInterval = std::max<double>(oldInterval + 1.0, oldInterval * hardPermille / 1000.0);
        break;
    case RATING_GOOD:
        newInterval = oldInterval * goodPermille / 1000.0;
        break;
    case RATING_EASY:
    {
        newInterval = oldInterval * easyPermille / 1000.0;
        // 轻松间隔多乘一个系数（默认 1.3）
        newInterval *= 1.3;
        // 还要乘难度系数（Anki：newIvl *= easeFactor）
        newInterval *= static_cast<double>(next.easeFactor) / 1000.0;
        break;
    }
    default:
        break;
    }

    // 不能原地踏步：good/hard 至少 +1
    if (rating != RATING_EASY && newInterval <= oldInterval)
        newInterval = oldInterval + 1.0;

    next.queue = QUEUE_REVIEW;
    next.interval = clampInterval(static_cast<int>(std::llround(newInterval)), config);
    next.reps = card.reps + 1;
    next.learningStep = 0;
    next.due = dayStart(today + next.interval, utcOffsetSeconds);
    result.card = next;
    result.dueAfter = next.due;
    return result;
}

QueueResult buildQueue(const std::vector<QueueEntry> &cards, int64_t now,
                       const DeckConfig &config, const DayCounters &counters,
                       int utcOffsetSeconds)
{
    QueueResult result;
    result.newRemaining = std::max(0, config.newPerDay - counters.newDone);
    result.reviewRemaining = std::max(0, config.reviewsPerDay - counters.reviewDone);

    // 先按队列分组。保持调用方给出的顺序（按 due 排好序），
    // 这样“最该背的卡在前”与 Anki 一致。
    for (const auto &entry : cards)
    {
        if (entry.state.queue == QUEUE_SUSPENDED)
            continue;
        if (!isDue(entry.state, now, config, utcOffsetSeconds))
            continue;
        switch (entry.state.queue)
        {
        case QUEUE_NEW:
            if (result.newRemaining > 0)
            {
                result.newCards.push_back(entry.cardId);
                result.newRemaining--;
            }
            break;
        case QUEUE_REVIEW:
            if (result.reviewRemaining > 0 || entry.state.interval == 0)
            {
                result.reviewCards.push_back(entry.cardId);
                if (result.reviewRemaining > 0)
                    result.reviewRemaining--;
            }
            break;
        default:
            result.learningCards.push_back(entry.cardId);
            break;
        }
    }
    return result;
}

std::vector<double> parseSteps(const std::string &raw)
{
    std::vector<double> steps;
    std::istringstream stream(raw);
    std::string token;
    while (stream >> token)
    {
        if (token.empty())
            continue;
        // Anki 允许 1m / 10m / 1440m / 1d；本实现统一转成分。
        char unit = token.back();
        double value = 0;
        if (unit == 'm' || unit == 'M')
            value = std::atof(token.substr(0, token.size() - 1).c_str());
        else if (unit == 'd' || unit == 'D')
            value = std::atof(token.substr(0, token.size() - 1).c_str()) * 1440.0;
        else
            value = std::atof(token.c_str());
        if (value <= 0)
            continue;
        steps.push_back(value);
        if (steps.size() >= 8)
            break;
    }
    return steps;
}

std::string stepsToString(const std::vector<double> &steps)
{
    std::string out;
    for (size_t index = 0; index < steps.size(); ++index)
    {
        if (index)
            out += ' ';
        double value = steps[index];
        long long rounded = static_cast<long long>(std::llround(value));
        if (std::fabs(value - static_cast<double>(rounded)) < 1e-6)
            out += std::to_string(rounded) + "m";
        else
        {
            char buffer[32];
            std::snprintf(buffer, sizeof(buffer), "%.1fm", value);
            out += buffer;
        }
    }
    return out;
}

std::string describeInterval(int64_t seconds)
{
    if (seconds <= 0)
        return std::string();
    if (seconds < SECONDS_PER_DAY)
        return std::to_string(seconds / SECONDS_PER_MINUTE) + " 分钟";
    const int64_t days = seconds / SECONDS_PER_DAY;
    if (days < 31)
        return std::to_string(days) + " 天";
    if (days < 365)
        return std::to_string(days / 30) + " 个月";
    return std::to_string(days / 365) + " 年";
}

} // namespace AnkiScheduler
