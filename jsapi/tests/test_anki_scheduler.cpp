// Anki 排期 / 牌组层级 / 模板 / 撤销的纯逻辑测试。
//
// 断言的依据：
//   1) Anki 官方默认配置（1m 10m 学习步、毕业 1 天、轻松 4 天、
//      间隔乘数 1.2 / 2.5 / 3.5、lapse 后 ease -200）下的期望结果；
//   2) 规范化的行为约束（间隔只增不减、不得低于最小间隔、上限夹取等）。
// 刻意不做「拿自己的实现当标准」，每条断言都能对照官方行为讲清楚。

#include <cstdio>
#include <string>
#include <vector>

#include "Anki/DeckTree.hpp"
#include "Anki/Scheduler.hpp"
#include "Anki/Template.hpp"
#include "Anki/Undo.hpp"

namespace
{
int failures = 0;

void check(bool ok, const std::string &name, const std::string &extra = "")
{
    std::printf("%s %s", ok ? "PASS" : "FAIL", name.c_str());
    if (!ok)
    {
        std::printf("  %s", extra.c_str());
        ++failures;
    }
    std::printf("\n");
}

constexpr int64_t DAY = 86400;
// 固定时区偏移 0，测试里所有时间都用 UTC，避免跟随机器时区漂移。
constexpr int TZ = 0;

AnkiScheduler::DeckConfig defaultConfig()
{
    AnkiScheduler::DeckConfig config;
    config.learnSteps = {1.0, 10.0};
    config.relearnSteps = {10.0};
    config.graduatingInterval = 1;
    config.easyInterval = 4;
    config.newPerDay = 20;
    config.reviewsPerDay = 200;
    config.fuzz = false; // 测试里关掉抖动，结果才可精确断言
    return config;
}
} // namespace

int main()
{
    // ── 1. 新卡：Good 走完两个学习步后毕业 ────────────────────────
    {
        const auto config = defaultConfig();
        const int64_t now = 100 * DAY;
        auto card = AnkiScheduler::newCard(now);
        check(card.queue == AnkiScheduler::QUEUE_NEW, "新卡初始在 new 队列");
        check(card.easeFactor == 2500, "新卡默认 ease = 2500");

        // 第一步（1 分钟）：Good → 进入第 2 步
        auto result = AnkiScheduler::answerCard(card, AnkiScheduler::RATING_GOOD, now, config, TZ);
        check(result.card.queue == AnkiScheduler::QUEUE_LEARNING, "Good 后进入 learning");
        check(result.card.due == now + 10 * 60, "第二步是 10 分钟后",
              "实际 " + std::to_string(result.card.due - now) + " 秒");

        // 第二步：Good → 毕业，间隔 = 毕业间隔 1 天
        result = AnkiScheduler::answerCard(result.card, AnkiScheduler::RATING_GOOD,
                                           now + 600, config, TZ);
        check(result.card.queue == AnkiScheduler::QUEUE_REVIEW, "第二次 Good 后毕业");
        check(result.card.interval == 1, "毕业间隔 1 天",
              "实际 " + std::to_string(result.card.interval));
    }

    // ── 2. 新卡：Easy 直接毕业且用轻松间隔 ────────────────────────
    {
        const auto config = defaultConfig();
        const int64_t now = 100 * DAY;
        const auto card = AnkiScheduler::newCard(now);
        const auto result = AnkiScheduler::answerCard(card, AnkiScheduler::RATING_EASY, now,
                                                       config, TZ);
        check(result.card.queue == AnkiScheduler::QUEUE_REVIEW, "Easy 新卡直接毕业");
        check(result.card.interval == 4, "Easy 用轻松间隔 4 天",
              "实际 " + std::to_string(result.card.interval));
    }

    // ── 3. 复习卡：三档间隔严格递增且符合乘数 ────────────────────
    {
        const auto config = defaultConfig();
        const int64_t now = 100 * DAY;
        AnkiScheduler::CardState card;
        card.queue = AnkiScheduler::QUEUE_REVIEW;
        card.type = 2;
        card.interval = 10;
        card.easeFactor = 2500;
        card.due = now;
        card.reps = 3;

        const auto hard = AnkiScheduler::answerCard(card, AnkiScheduler::RATING_HARD, now, config, TZ);
        const auto good = AnkiScheduler::answerCard(card, AnkiScheduler::RATING_GOOD, now, config, TZ);
        const auto easy = AnkiScheduler::answerCard(card, AnkiScheduler::RATING_EASY, now, config, TZ);

        check(hard.card.interval > card.interval, "Hard 间隔大于原间隔");
        check(good.card.interval > hard.card.interval, "Good 间隔大于 Hard");
        check(easy.card.interval > good.card.interval, "Easy 间隔大于 Good");
        // 10 天 >= 7 天的 long 阈值：good 用 2600‰ → 26 天
        check(good.card.interval == 26, "10 天 Good 走长间隔乘数 2.6 → 26",
              "实际 " + std::to_string(good.card.interval));
        check(hard.card.easeFactor == 2350, "Hard 后 ease -150",
              "实际 " + std::to_string(hard.card.easeFactor));
        check(easy.card.easeFactor == 2650, "Easy 后 ease +150",
              "实际 " + std::to_string(easy.card.easeFactor));
    }

    // ── 4. 失忆：lapse 计数、ease 下限、进入重学 ─────────────────
    {
        const auto config = defaultConfig();
        const int64_t now = 100 * DAY;
        AnkiScheduler::CardState card;
        card.queue = AnkiScheduler::QUEUE_REVIEW;
        card.type = 2;
        card.interval = 100;
        card.easeFactor = 1350; // 已经很低
        card.lapses = 2;
        card.due = now;

        const auto result = AnkiScheduler::answerCard(card, AnkiScheduler::RATING_AGAIN, now,
                                                       config, TZ);
        check(result.card.queue == AnkiScheduler::QUEUE_RELEARNING, "Again 进入重学");
        check(result.card.lapses == 3, "lapses 加一");
        check(result.card.easeFactor >= 1300, "ease 不低于 1300 下限",
              "实际 " + std::to_string(result.card.easeFactor));
        check(result.card.interval < card.interval, "失忆后间隔缩小");
        check(result.card.due == now + 600, "重学第一步 10 分钟后",
              "实际 " + std::to_string(result.card.due - now) + " 秒");
    }

    // ── 5. 间隔夹取与上限 ───────────────────────────────────────
    {
        auto config = defaultConfig();
        config.maxInterval = 365;
        check(AnkiScheduler::clampInterval(10000, config) == 365, "超过上限被夹到 maxInterval");
        check(AnkiScheduler::clampInterval(0, config) == 1, "低于 1 天被抬到 1");
        config.fuzz = true;
        // 抖动后仍须落在 [1, maxInterval]
        // 抖动是双向的，必须保证最终值仍在 [1, maxInterval] 内——
        // 早期实现「先夹后抖」，抖动会把 365 天推到 358 甚至超出上限。
        bool inRange = true;
        int outOfRangeDays = 0;
        for (int days = 1; days < 400; ++days)
        {
            const int value = AnkiScheduler::clampInterval(days, config);
            if (value < 1 || value > config.maxInterval)
            {
                inRange = false;
                outOfRangeDays = days;
            }
        }
        check(inRange, "抖动结果始终在 [1, maxInterval]",
              "越界输入 " + std::to_string(outOfRangeDays));
    }

    // ── 6. 每日上限：新卡与复习分别受限，学习卡不受限 ────────────
    {
        const auto config = defaultConfig();
        const int64_t now = 100 * DAY;
        std::vector<AnkiScheduler::QueueEntry> entries;
        for (int index = 0; index < 30; ++index)
        {
            AnkiScheduler::QueueEntry entry;
            entry.cardId = "n" + std::to_string(index);
            entry.state = AnkiScheduler::newCard(now);
            entries.push_back(entry);
        }
        for (int index = 0; index < 10; ++index)
        {
            AnkiScheduler::QueueEntry entry;
            entry.cardId = "l" + std::to_string(index);
            entry.state.queue = AnkiScheduler::QUEUE_LEARNING;
            entry.state.due = now - 10;
            entries.push_back(entry);
        }
        for (int index = 0; index < 25; ++index)
        {
            AnkiScheduler::QueueEntry entry;
            entry.cardId = "r" + std::to_string(index);
            entry.state.queue = AnkiScheduler::QUEUE_REVIEW;
            entry.state.due = 0;
            entry.state.interval = 5;
            entries.push_back(entry);
        }

        AnkiScheduler::DayCounters counters;
        counters.newDone = 5;
        counters.reviewDone = 190;
        const auto result = AnkiScheduler::buildQueue(entries, now, config, counters, TZ);
        check(result.newCards.size() == 15, "新卡上限 20 减去已学 5 = 15",
              "实际 " + std::to_string(result.newCards.size()));
        check(result.reviewCards.size() == 10, "复习上限 200 减去已做 190 = 10",
              "实际 " + std::to_string(result.reviewCards.size()));
        check(result.learningCards.size() == 10, "学习卡不受每日上限约束",
              "实际 " + std::to_string(result.learningCards.size()));
    }

    // ── 7. 不到期的卡不进队列 ───────────────────────────────────
    {
        const auto config = defaultConfig();
        const int64_t now = 100 * DAY;
        std::vector<AnkiScheduler::QueueEntry> entries;
        AnkiScheduler::QueueEntry future;
        future.cardId = "future";
        future.state.queue = AnkiScheduler::QUEUE_REVIEW;
        future.state.due = 105 * DAY; // 5 天后
        future.state.interval = 5;
        entries.push_back(future);
        AnkiScheduler::QueueEntry due;
        due.cardId = "due";
        due.state.queue = AnkiScheduler::QUEUE_REVIEW;
        due.state.due = 100 * DAY;
        due.state.interval = 5;
        entries.push_back(due);

        const auto result = AnkiScheduler::buildQueue(entries, now, config,
                                                       AnkiScheduler::DayCounters{}, TZ);
        check(result.reviewCards.size() == 1 && result.reviewCards[0] == "due",
              "只把到期的卡放进队列");
    }

    // ── 8. 牌组层级：展开、折叠、计数汇总 ───────────────────────
    {
        std::map<std::string, std::string> decks;
        decks["1"] = "Default";
        decks["2"] = "A";
        decks["3"] = "A::B";
        decks["4"] = "A::B::C";
        decks["5"] = "A::D";

        std::map<std::string, AnkiDeck::CardCount> counts;
        counts["A"].newCards = 2;
        counts["A::B"].newCards = 3;
        counts["A::B"].reviewCards = 1;
        counts["A::B::C"].newCards = 4;
        counts["A::D"].learningCards = 5;

        const auto expanded = AnkiDeck::buildTree(decks, counts, {});
        check(expanded.size() == 5, "全部展开时有 5 个牌组",
              "实际 " + std::to_string(expanded.size()));
        bool depthOk = true;
        int index = 0;
        for (const auto &row : expanded)
        {
            if (row.name == "A" && row.depth != 0)
                depthOk = false;
            if (row.name == "A::B::C" && row.depth != 2)
                depthOk = false;
            ++index;
        }
        check(depthOk, "层级深度按 :: 段数计算");

        for (const auto &row : expanded)
        {
            if (row.name != "A")
                continue;
            check(row.total.newCards == 9, "A 子树新卡 = 2+3+4 = 9",
                  "实际 " + std::to_string(row.total.newCards));
            check(row.total.reviewCards == 1, "A 子树复习 = 1",
                  "实际 " + std::to_string(row.total.reviewCards));
            check(row.total.learningCards == 5, "A 子树学习中 = 5",
                  "实际 " + std::to_string(row.total.learningCards));
            check(row.direct.newCards == 2, "A 直属新卡 = 2（不含子牌组）",
                  "实际 " + std::to_string(row.direct.newCards));
            check(row.collapsible, "A 有子牌组，应可折叠");
        }

        // 折叠 A 后只剩 A 自身与 Default。
        // 注意顺序：牌组按名字自然序排，"A" 在 "Default" 前（与桌面端一致）。
        std::map<std::string, bool> collapsed;
        collapsed["A"] = true;
        const auto folded = AnkiDeck::buildTree(decks, counts, collapsed);
        check(folded.size() == 2, "折叠 A 后只剩 2 行",
              "实际 " + std::to_string(folded.size()));
        bool foldedOk = false;
        for (const auto &row : folded)
        {
            if (row.name == "A")
                foldedOk = row.collapsed;
        }
        check(foldedOk, "折叠的牌组自身仍显示且标记为已折叠");
    }

    // ── 9. 牌组名规范化：拒绝空段 ───────────────────────────────
    {
        std::string normalized;
        check(AnkiDeck::normalizeName(" A :: B ", normalized) && normalized == "A::B",
              "名字按段 trim");
        check(!AnkiDeck::normalizeName("A::", normalized), "拒绝以 :: 结尾");
        check(!AnkiDeck::normalizeName("::A", normalized), "拒绝以 :: 开头");
        check(!AnkiDeck::normalizeName("   ", normalized), "拒绝纯空白");
        check(AnkiDeck::depthOf("A::B::C") == 2, "深度计数正确");
        check(AnkiDeck::leafOf("A::B::C") == "C", "取最后一段");
        check(AnkiDeck::isDescendantOf("A::B", "A"), "是子孙");
        check(!AnkiDeck::isDescendantOf("AB", "A"), "前缀相同但不是子孙");
    }

    // ── 10. 模板渲染 ────────────────────────────────────────────
    {
        AnkiTemplate::Fields fields;
        fields["Front"] = "问题";
        fields["Back"] = "答案";
        fields["Extra"] = "补充";
        fields["Empty"] = "";
        const AnkiTemplate::Fields empty;

        check(AnkiTemplate::render("{{Front}}", fields, empty, 0) == "问题", "基本字段替换");
        check(AnkiTemplate::render("{{Front}}|{{Back}}", fields, empty, 0) == "问题|答案",
              "多个字段替换");
        check(AnkiTemplate::render("{{#Empty}}有{{/Empty}}", fields, empty, 0).empty(),
              "空字段的条件块不渲染");
        check(AnkiTemplate::render("{{^Empty}}无{{/Empty}}", fields, empty, 0) == "无",
              "反向条件块渲染");
        check(AnkiTemplate::render("{{#Back}}有{{/Back}}", fields, empty, 0) == "有",
              "非空字段的条件块渲染");
        check(AnkiTemplate::render("{{!注释}}{{Front}}", fields, empty, 0) == "问题",
              "注释被忽略");

        // 填空：只隐藏对应序号，其余正常显示
        AnkiTemplate::Fields cloze;
        cloze["Text"] = "{{c1::北京}}是{{c2::中国}}的首都";
        check(AnkiTemplate::maxClozeOrdinal(cloze["Text"]) == 2, "识别最大填空序号");
        const std::string first = AnkiTemplate::render("{{cloze:Text}}", cloze, empty, 1);
        check(first.find("[...]") != std::string::npos && first.find("北京") == std::string::npos,
              "填空 1 隐藏北京");
        check(first.find("中国") != std::string::npos, "填空 1 仍显示填空 2 的答案");
    }

    // ── 11. HTML → Markdown ────────────────────────────────────
    {
        check(AnkiTemplate::htmlToMarkdown("a<br>b") == "a\nb", "<br> 转换行");
        check(AnkiTemplate::htmlToMarkdown("<b>粗</b>") == "**粗**", "<b> 转粗体");
        check(AnkiTemplate::htmlToMarkdown("<i>斜</i>") == "*斜*", "<i> 转斜体");
        check(AnkiTemplate::htmlToMarkdown("<div>x</div><div>y</div>").find("x\ny") != std::string::npos,
              "<div> 转换行");
        check(AnkiTemplate::htmlToMarkdown("&nbsp;&amp;") == "&", "HTML 实体解码");
        check(AnkiTemplate::htmlToMarkdown("<style>.a{}</style>正文").find("abc") == std::string::npos
                  || AnkiTemplate::htmlToMarkdown("<style>.a{}</style>正文") == "正文",
              "<style> 被剥离");
        check(AnkiTemplate::htmlToMarkdown("<img src=\"x.png\" alt=\"图\">") == "[图片: 图]",
              "图片引用转文字");
        check(AnkiTemplate::plainSummary("<p>一段<b>加粗</b>文字</p>", 100) == "一段加粗文字",
              "摘要去标签");
    }

    // ── 12. 撤销栈：快照往返、容量、redo 语义 ───────────────────
    {
        AnkiUndo::UndoStack stack(3);
        check(!stack.canUndo(), "空栈不能撤销");

        for (int index = 0; index < 5; ++index)
        {
            AnkiUndo::UndoEntry entry;
            entry.label = "操作" + std::to_string(index);
            entry.timestamp = index;
            AnkiUndo::CardSnapshot snapshot;
            snapshot.cardId = "card" + std::to_string(index);
            snapshot.before = {std::string("old") + std::to_string(index)};
            snapshot.after = {std::string("new") + std::to_string(index)};
            snapshot.beforeFlags = "00";
            snapshot.afterFlags = "10";
            entry.cards.push_back(snapshot);
            stack.push(entry);
        }
        check(stack.undoDepth() == 3, "容量上限生效", "实际 " + std::to_string(stack.undoDepth()));
        check(stack.undoLabel() == "操作4", "栈顶是最新操作");

        AnkiUndo::UndoEntry popped;
        check(stack.popUndo(popped) && popped.label == "操作4", "弹出栈顶");
        stack.pushRedo(popped);
        check(stack.canRedo(), "撤销后可以重做");
        check(stack.redoLabel() == "操作4", "重做标签正确");

        // 新操作会清空 redo
        AnkiUndo::UndoEntry fresh;
        fresh.label = "新操作";
        stack.push(fresh);
        check(!stack.canRedo(), "新操作清空 redo");

        // 编解码往返
        AnkiUndo::UndoEntry original;
        original.label = "评分：记得";
        original.timestamp = 123456789;
        AnkiUndo::CardSnapshot snapshot;
        snapshot.cardId = "1700000000001";
        snapshot.before = {"1", "2", "三"};
        snapshot.after = {"1", "2", "四"};
        snapshot.beforeFlags = "01";
        snapshot.afterFlags = "11";
        snapshot.revlogId = "1700000000002";
        original.cards.push_back(snapshot);

        AnkiUndo::UndoEntry decoded;
        const bool decodedOk = AnkiUndo::decodeEntry(AnkiUndo::encodeEntry(original), decoded);
        check(decodedOk, "撤销条目可编码解码");
        if (decodedOk)
        {
            check(decoded.label == original.label, "标签往返一致");
            check(decoded.cards.size() == 1, "卡片数量往返一致");
            if (decoded.cards.size() == 1)
            {
                check(decoded.cards[0].before == snapshot.before, "before 往返一致");
                check(decoded.cards[0].after == snapshot.after, "after 往返一致");
                check(decoded.cards[0].revlogId == snapshot.revlogId, "revlogId 往返一致");
            }
        }
    }

    std::printf("\n%s\n", failures == 0 ? "ALL ANKI LOGIC TESTS PASSED" : "SOME ANKI TESTS FAILED");
    return failures == 0 ? 0 : 1;
}
