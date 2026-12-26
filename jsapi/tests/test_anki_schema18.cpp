// schema 18 collection 解析回归。
//
// 夹具 anki_schema18.db 是**从真实同步服务器下载回来的**库
// （经官方客户端上传 schema 11 后由服务端升级而来），
// 包含：Basic / Cloze 两种 note type、三层子牌组、
// 3 条笔记 4 张卡，牌组配置为官方默认值。
//
// 这个测试存在的理由：schema 18 与 schema 11 的差异（protobuf blob、
// 0x1F 层级分隔符、平铺的模板字段）在自造数据上完全看不出来，
// 下面这些断言就能挡住「看着对但其实错位」的回归。

#include <cstdio>
#include <cstdlib>
#include <string>

#include "Anki/AnkiCollection.hpp"
#include "Anki/ProtoReader.hpp"
#include "Anki/ReviewSession.hpp"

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
} // namespace

int main(int argc, char **argv)
{
    const std::string fixture = argc > 1 ? argv[1] : "jsapi/tests/fixtures/anki_schema18.db";
    const std::string work = "/tmp/anki_schema18_test.db";
    // 复制一份再打开：initialize() 会写 WAL 与回填 deckinfo
    {
        const std::string copy = "cp " + fixture + " " + work + " && rm -f " + work + "-wal " + work + "-shm";
        if (std::system(copy.c_str()) != 0)
        {
            std::printf("SKIP 无法准备夹具\n");
            return 0;
        }
    }

    AnkiModel::AnkiCollection collection(work);
    collection.initialize();

    // ── 1. 牌组配置：官方默认值 ─────────────────────────────────
    {
        const auto configs = collection.listDeckConfigs();
        check(!configs.empty(), "读到牌组配置");
        if (!configs.empty())
        {
            const auto &parsed = configs.front().parsed;
            check(parsed.newPerDay == 20, "每日新卡 20", "实际 " + std::to_string(parsed.newPerDay));
            check(parsed.reviewsPerDay == 200, "每日复习 200",
                  "实际 " + std::to_string(parsed.reviewsPerDay));
            check(parsed.learnSteps.size() == 2, "学习步两个（1m 10m）",
                  "实际 " + std::to_string(parsed.learnSteps.size()));
            check(parsed.graduatingInterval == 1, "毕业间隔 1 天");
            check(parsed.easyInterval == 4, "轻松间隔 4 天");
            check(parsed.maxInterval == 36500, "最大间隔 36500");
        }
    }

    // ── 2. 牌组层级：0x1F 分隔，显示为 :: ───────────────────────
    {
        const auto rows = collection.deckTree();
        check(rows.size() == 4, "四个牌组", "实际 " + std::to_string(rows.size()));
        bool foundSub = false;
        bool foundChild = false;
        bool displayOk = true;
        for (const auto &row : rows)
        {
            if (row.name == "Test Deck::Sub")
            {
                foundSub = true;
                if (row.depth != 1 || row.leaf != "Sub")
                    displayOk = false;
            }
            if (row.name == "Test Deck::Sub::Child")
            {
                foundChild = true;
                if (row.depth != 2)
                    displayOk = false;
            }
            if (row.name.find('\x1f') != std::string::npos)
                displayOk = false;
        }
        check(foundSub, "识别出 Test Deck::Sub");
        check(foundChild, "识别出 Test Deck::Sub::Child");
        check(displayOk, "层级分隔符显示为 :: 且深度正确");

        // 同名查找：界面传 "::"，库里存 0x1F，必须能对上
        AnkiModel::DeckRecord deck;
        check(collection.findDeckByName("Test Deck::Sub", deck), "按 :: 名字查到子牌组");

        // 子树汇总
        for (const auto &row : rows)
        {
            if (row.name != "Test Deck")
                continue;
            check(row.total.newCards == 4, "Test Deck 子树新卡 4",
                  "实际 " + std::to_string(row.total.newCards));
            // 真实数据：Test Deck 直属 3 张（Basic 1 张 + Cloze 2 张），
            // Sub::Child 另有 1 张，子树合计 4 张。
            check(row.direct.newCards == 3, "Test Deck 直属新卡 3",
                  "实际 " + std::to_string(row.direct.newCards));
        }
    }

    // ── 3. 笔记与模板：平铺的 qfmt/afmt ─────────────────────────
    {
        const auto cards = collection.listCardsInDeck("Test Deck", true);
        check(cards.size() == 4, "四张卡", "实际 " + std::to_string(cards.size()));
        int withTemplate = 0;
        int withFields = 0;
        for (const auto &card : cards)
        {
            AnkiModel::NoteContent content;
            if (!collection.loadNoteContent(card.noteId, content, card.ordinal))
                continue;
            if (!content.questionFormat.empty() && content.questionFormat.find("{{") != std::string::npos)
                ++withTemplate;
            if (content.fieldNames.size() == content.fieldValues.size() && !content.fieldNames.empty())
                ++withFields;
        }
        check(withTemplate == 4, "四张卡都取到模板", "实际 " + std::to_string(withTemplate));
        check(withFields == 4, "字段名与字段值数量一致", "实际 " + std::to_string(withFields));
    }

    // ── 4. 背诵流程：渲染、四档、撤销 ───────────────────────────
    {
        AnkiSession::ReviewSession session(work, 8 * 3600);
        session.openDeck("Test Deck");
        AnkiSession::CardView view;
        check(session.current(view), "有可背的卡");
        check(view.question.find("1+1") != std::string::npos, "正面渲染出题目",
              "实际 " + view.question);
        check(view.againLabel.find("分") != std::string::npos ||
                  view.againLabel.find("天") != std::string::npos,
              "失去档有预估", "实际 " + view.againLabel);

        session.reveal(view);
        check(view.answer.find("because") != std::string::npos, "答案面渲染出内容",
              "实际 " + view.answer);

        const int before = session.counts().newLeft;
        session.answer(AnkiScheduler::RATING_GOOD);
        check(session.counts().newLeft == before - 1, "答完队列少一张");

        std::string label;
        check(session.undo(label), "可以撤销", label);
        check(session.counts().newLeft == before, "撤销后卡回到队列");
    }

    // ── 5. proto 解析器：坏数据不能崩 ───────────────────────────
    {
        AnkiProto::DeckConfigBlob config;
        const uint8_t garbage[] = {0xFF, 0xFF, 0xFF, 0xFF};
        AnkiProto::parseDeckConfig(garbage, sizeof(garbage), config);
        check(true, "垃圾字节不崩溃");

        AnkiProto::TemplateBlob tmpl;
        check(!AnkiProto::parseTemplate(nullptr, 0, tmpl), "空输入返回 false");
    }

    std::printf("\n%s\n", failures == 0 ? "ALL SCHEMA18 TESTS PASSED" : "SOME SCHEMA18 TESTS FAILED");
    return failures == 0 ? 0 : 1;
}
