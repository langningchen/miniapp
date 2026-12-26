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

// 本地 Anki 库：在线 collection 的镜像 + 背诵端需要的本地状态。
//
// 表结构分两类：
//   1. 同步表（col / notes / cards / revlog / graves）：列名、列序、类型与
//      官方 collection.anki2 完全一致。增量同步按列名上传整行，
//      多一列或少一列都会被服务端当成 schema 冲突整表重传。
//   2. 本地表（deckinfo / localprefs / localmeta / deckconf）：
//      牌组名字、折叠状态、挂起与埋藏标记、牌组配置。
//      挂起与埋藏在官方里是用 cards 的值编码的，本地单独记一份，
//      不污染用于同步的行——背诵端只读不写排期以外的数据。
//
// 卡片排期的计算不在这一层（见 Scheduler.hpp），这里只做持久化。

#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "../Database/Database.hpp"
#include "DeckTree.hpp"
#include "Scheduler.hpp"

namespace AnkiModel
{
struct CardRecord
{
    std::string id;
    std::string noteId;
    std::string deckId;
    int ordinal = 0;
    int64_t modifiedAt = 0;
    int usn = 0;
    // 排期状态
    AnkiScheduler::CardState state;
    // odue / odid：临时移到别的牌组时用，本应用不变，但必须保留原值
    int64_t originalDue = 0;
    int64_t originalDeck = 0;
    int flags = 0;
    std::string data;
    // 本地状态：挂起 / 埋藏。官方把挂起编码成 queue = -1，
    // 埋藏编码成 due = -1；这里额外存一份，读取时取并集。
    bool suspended = false;
    bool buried = false;
};

struct NoteRecord
{
    std::string id;
    std::string guid;
    std::string modelId;
    int64_t modifiedAt = 0;
    int usn = 0;
    std::string tags;
    // 字段用 \x1f 分隔（与 Anki 一致）
    std::string fields;
};

struct DeckRecord
{
    std::string id;
    std::string name;
    int64_t mtime = 0;
    std::string configId = "1";
    bool collapsed = false;
};

struct DeckConfigRecord
{
    std::string id;
    std::string name;
    // 原样保存的配置 JSON，同步时整体回写
    std::string rawJson;
    AnkiScheduler::DeckConfig parsed;
};

struct NoteContent
{
    std::string noteId;
    std::string modelId;
    std::vector<std::string> fieldNames;
    std::vector<std::string> fieldValues;
    std::string tags;
    std::string questionFormat;
    std::string answerFormat;
    // 填空序号，0 表示非填空卡
    int ordinal = 0;
};

struct GraveRecord
{
    // 0 = card, 1 = note, 2 = deck
    int type = 0;
    std::string id;
};

class AnkiCollection
{
public:
    explicit AnkiCollection(const std::string &databasePath);
    ~AnkiCollection() = default;
    AnkiCollection(const AnkiCollection &) = delete;
    AnkiCollection &operator=(const AnkiCollection &) = delete;

    // 建表与迁移。幂等，可重复调用。
    void initialize();
    // 数据库是否可用；false 表示打开/建表失败（构造函数不会抛异常）。
    bool available() const { return !openFailed && database.ok(); }

    // ── 牌组 ────────────────────────────────────────────────────
    std::vector<DeckRecord> listDecks();
    bool findDeckByName(const std::string &name, DeckRecord &out);
    bool findDeckById(const std::string &deckId, DeckRecord &out);
    void saveDeck(const DeckRecord &deck);
    // 单调递增的本地 id（毫秒时间戳 + 序号）。同步与导入都靠它避开冲突。
    std::string nextId();
    std::string defaultDeckId();
    // 展开状态下的牌组树
    std::vector<AnkiDeck::DeckRow> deckTree();
    void setDeckCollapsed(const std::string &name, bool collapsed);
    // 把 schema 18 的 decks 表同步进 deckinfo（从服务器下载后必须调用一次）
    void syncDeckInfoFromSchema18();

    // ── 牌组配置 ────────────────────────────────────────────────
    std::vector<DeckConfigRecord> listDeckConfigs();
    AnkiScheduler::DeckConfig configForDeck(const std::string &deckId);

    // ── 卡片 / 笔记 ─────────────────────────────────────────────
    std::vector<CardRecord> listCards();
    std::vector<CardRecord> listCardsInDeck(const std::string &deckName,
                                            bool includeDescendants = true);
    bool loadCard(const std::string &cardId, CardRecord &out);
    // ordinal 用于从多张模板里挑对那一张（正向 / 反向 / 多模板卡），
    // 传 -1 表示用第一张（信息面板等场景）。
    bool loadNoteContent(const std::string &noteId, NoteContent &out, int ordinal = -1);
    void saveCard(const CardRecord &card);
    void saveNote(const NoteRecord &note);
    // 本地状态：不进同步；同步后服务器可能新增卡片，残留的旧标记不影响读取。
    void setCardFlag(const std::string &cardId, bool suspended, bool buried);

    // ── 删除记录（同步协议里的 graves）──────────────────────────
    std::vector<GraveRecord> listGraves();
    void clearGraves();
    void addGrave(int type, const std::string &id);

    // ── 全局状态 ────────────────────────────────────────────────
    // usn：同步版本号。每次同步后设为服务器的 usn。
    int64_t getUsn();
    void setUsn(int64_t usn);
    // -1 表示“本地改过、未同步”。答题后写 -1，同步成功后统一刷新。
    bool hasPendingChanges();
    void markAllSynced(int64_t usn);
    int64_t schemaModified();
    void setSchemaModified(int64_t scm);
    std::string collectionConf();
    void setCollectionConf(const std::string &conf);

    // 统计：脏行数（需要上传的对象数），增量同步用它判断有没有必要联网。
    struct DirtyCount
    {
        int cards = 0;
        int notes = 0;
        int revlogs = 0;
    };
    DirtyCount dirtyCount();

    // ── 整库导出 / 导入（首次同步、备份用）──────────────────────
    std::string exportJson();
    bool importJson(const std::string &json, std::string &error);
    // 同步时按表名取原始行（列值以文本给出），列顺序与官方一致。
    std::vector<std::vector<std::string>> dumpTable(const std::string &tableName);
    // 把服务器下发的行写回本地。columns 用来对齐列序。
    void applyTableRows(const std::string &tableName,
                        const std::vector<std::string> &columns,
                        const std::vector<std::vector<std::string>> &rows, bool replace);

    // 本地表的公开访问（牌组配置的持久化）
    void saveDeckConfig(const DeckConfigRecord &config);

    int cardCount();
    int noteCount();
    int revlogCount();

    // ── 任意 SQL（撤销恢复、服务器下发都用它，列序完全由调用方决定）──
    // 返回每行按「查询列序」排列的文本值。
    std::vector<std::vector<std::string>> queryRows(const std::string &sql);
    void exec(const std::string &sql);

    // 每个牌组（按名字）的直接计数：new / learning / review。
    // 已挂起、已埋藏的卡不计入（与桌面端左侧列表一致）。
    std::map<std::string, AnkiDeck::CardCount> deckCounts(bool includeSuspended = false);
    // 某个牌组的直属卡片，按队列与 due 排好序。
    std::vector<CardRecord> cardsOfDeck(const std::string &deckName);

    // ── 导入（apkg）──────────────────────────────────────────────
    // 导入的笔记/卡片一律换新 id 并置 usn = -1，下次同步作为本地新增上传。
    void insertImportedNote(const std::string &id, const std::string &guid, const std::string &modelId,
                            const std::string &tags, const std::string &fields,
                            const std::string &sortField, const std::string &checksum,
                            const std::string &flags, const std::string &data);
    void insertImportedCard(const std::string &id, const std::string &noteId, const std::string &deckId,
                            int ordinal, int type, int queue, int64_t due, int interval,
                            int easeFactor, int reps, int lapses, int learningStep,
                            const std::string &data);
    // 把导入包里的 models / decks JSON 并入本地 col（已有同名键不覆盖）。
    void mergeModels(const std::string &modelsJson);
    void mergeDecksJson(const std::string &decksJson);

    // 底层连接（同步整库下载、表级搬运用）。
    DATABASE &db() { return database; }

    // 牌组名的两种层级编码互转：
    //   schema 18 用 0x1F 分隔（"A\x1fB"），旧格式与界面用 "::"。
    static std::string toSchema18Name(const std::string &name);

    // 键值设置：同步账号、上次同步时间、撤销栈快照都用它。
    std::string pref(const std::string &key, const std::string &fallback = std::string());
    void setPref(const std::string &key, const std::string &value);

private:
    int count(const char *table);

    DATABASE database;
    bool openFailed = false;
    mutable std::recursive_mutex mutex;

    void createSyncTables();
    void createLocalTables();
    void migrateLocalSchema();
    void ensureColRow();
};

// 官方同步表的列顺序（applyTableRows / dumpTable 都要用）
const std::vector<std::string> &columnsOf(const std::string &tableName);

} // namespace AnkiModel
