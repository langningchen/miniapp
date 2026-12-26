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

#include "AnkiCollection.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <nlohmann/json.hpp>
#include "ProtoReader.hpp"

namespace AnkiModel
{
namespace
{
// 官方 collection 的 schema 版本。2.1.x 一直是 11，
// 服务端靠它决定要不要走整表校验。
constexpr int DEFAULT_VERSION = 11;
// 固定的 schema 修改时间：本应用不支持编辑 note type，
// 所以这个值在生命周期内不变，同步时不会触发 schema 比较的重活。
constexpr int64_t DEFAULT_SCM = 1560000000000LL;
// Anki 字段分隔符
constexpr char FIELD_SEPARATOR = '\x1f';

int64_t nowMillis()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::string escape(const std::string &value)
{
    std::string out;
    out.reserve(value.size() + 8);
    for (char ch : value)
    {
        // 字段内容里带单引号非常常见（英文卡片、代码示例）。
        // 不转义会让整条 insert 失败，而失败位置在 SQL 里很难看出来。
        if (ch == '\'')
            out += "''";
        else
            out += ch;
    }
    return out;
}

std::string quote(const std::string &value) { return "'" + escape(value) + "'"; }

int64_t textToInt(const std::string &value)
{
    if (value.empty())
        return 0;
    return std::strtoll(value.c_str(), nullptr, 10);
}

std::string cellOf(const std::unordered_map<std::string, std::string> &row, const char *key)
{
    auto it = row.find(key);
    return it == row.end() ? std::string() : it->second;
}

// 官方 JSON 里取整型，容错：字段缺失、类型不对都退回默认值。
int jsonInt(const nlohmann::json &object, const char *key, int fallback)
{
    if (!object.is_object() || !object.contains(key))
        return fallback;
    const auto &value = object[key];
    if (value.is_number_integer())
        return value.get<int>();
    if (value.is_number())
        return static_cast<int>(value.get<double>());
    if (value.is_string())
        return std::atoi(value.get<std::string>().c_str());
    return fallback;
}

std::string jsonString(const nlohmann::json &object, const char *key, const std::string &fallback)
{
    if (!object.is_object() || !object.contains(key))
        return fallback;
    const auto &value = object[key];
    if (value.is_string())
        return value.get<std::string>();
    if (value.is_number_integer())
        return std::to_string(value.get<long long>());
    return fallback;
}

std::vector<std::string> splitFields(const std::string &text)
{
    std::vector<std::string> values;
    size_t position = 0;
    while (true)
    {
        const size_t next = text.find(FIELD_SEPARATOR, position);
        if (next == std::string::npos)
        {
            values.push_back(text.substr(position));
            break;
        }
        values.push_back(text.substr(position, next - position));
        position = next + 1;
    }
    return values;
}

} // namespace

// 各同步表的官方列顺序。applyTableRows / dumpTable 都依赖它。
const std::vector<std::string> &columnsOf(const std::string &table)
{
    static const std::vector<std::string> cards = {
        "id", "nid", "did", "ord", "mod", "usn", "type", "queue", "due", "ivl",
        "factor", "reps", "lapses", "left", "odue", "odid", "flags", "data"};
    static const std::vector<std::string> notes = {
        "id", "guid", "mid", "mod", "usn", "tags", "flds", "sfld", "csum", "flags", "data"};
    static const std::vector<std::string> revlog = {
        "id", "cid", "usn", "ease", "ivl", "lastIvl", "factor", "time", "type"};
    static const std::vector<std::string> graves = {"usn", "oid", "type"};
    static const std::vector<std::string> empty;
    if (table == "cards")
        return cards;
    if (table == "notes")
        return notes;
    if (table == "revlog")
        return revlog;
    if (table == "graves")
        return graves;
    return empty;
}

AnkiCollection::AnkiCollection(const std::string &databasePath) : database(databasePath)
{
    // 构造函数不能抛异常：它是从 QuickJS 的 C 回调（SetProtoMethodPromise 的
    // C++ 包装）里调用的，异常无法安全穿过 C 栈，设备上表现为直接进程重启。
    // 因此这里把建表失败降级成「库不可用」，由各接口返回空结果。
    if (!database.ok())
    {
        openFailed = true;
        return;
    }
    try
    {
        createSyncTables();
        createLocalTables();
        migrateLocalSchema();
        ensureColRow();
    }
    catch (...)
    {
        openFailed = true;
    }
}

void AnkiCollection::initialize()
{
    // 性能与一致性：WAL 让读写不互锁（同步在后台写、界面在读），
    // NORMAL 足够——断电最多丢最后一个事务，不丢库。
    database.exec("PRAGMA journal_mode=WAL");
    database.exec("PRAGMA synchronous=NORMAL");
    createSyncTables();
    createLocalTables();
    migrateLocalSchema();
    ensureColRow();
    // 从服务器下载下来的库（schema 18）牌组在 decks 表里，
    // 这里补一份到 deckinfo，让界面能按名字算层级。
    syncDeckInfoFromSchema18();
}

void AnkiCollection::createSyncTables()
{
    // 列名、列序、类型与官方 collection.anki2 一致。
    database.exec("CREATE TABLE IF NOT EXISTS col ("
                  "id INTEGER PRIMARY KEY,"
                  "crt INTEGER NOT NULL,"
                  "mod INTEGER NOT NULL,"
                  "scm INTEGER NOT NULL,"
                  "ver INTEGER NOT NULL,"
                  "dty INTEGER NOT NULL,"
                  "usn INTEGER NOT NULL,"
                  "ls INTEGER NOT NULL,"
                  "conf TEXT NOT NULL,"
                  "models TEXT NOT NULL,"
                  "decks TEXT NOT NULL,"
                  "dconf TEXT NOT NULL,"
                  "tags TEXT NOT NULL)");

    database.exec("CREATE TABLE IF NOT EXISTS notes ("
                  "id INTEGER PRIMARY KEY,"
                  "guid TEXT NOT NULL,"
                  "mid INTEGER NOT NULL,"
                  "mod INTEGER NOT NULL,"
                  "usn INTEGER NOT NULL,"
                  "tags TEXT NOT NULL,"
                  "flds TEXT NOT NULL,"
                  "sfld INTEGER NOT NULL,"
                  "csum INTEGER NOT NULL,"
                  "flags INTEGER NOT NULL,"
                  "data TEXT NOT NULL)");

    database.exec("CREATE TABLE IF NOT EXISTS cards ("
                  "id INTEGER PRIMARY KEY,"
                  "nid INTEGER NOT NULL,"
                  "did INTEGER NOT NULL,"
                  "ord INTEGER NOT NULL,"
                  "mod INTEGER NOT NULL,"
                  "usn INTEGER NOT NULL,"
                  "type INTEGER NOT NULL,"
                  "queue INTEGER NOT NULL,"
                  "due INTEGER NOT NULL,"
                  "ivl INTEGER NOT NULL,"
                  "factor INTEGER NOT NULL,"
                  "reps INTEGER NOT NULL,"
                  "lapses INTEGER NOT NULL,"
                  "left INTEGER NOT NULL,"
                  "odue INTEGER NOT NULL,"
                  "odid INTEGER NOT NULL,"
                  "flags INTEGER NOT NULL,"
                  "data TEXT NOT NULL)");

    database.exec("CREATE TABLE IF NOT EXISTS revlog ("
                  "id INTEGER PRIMARY KEY,"
                  "cid INTEGER NOT NULL,"
                  "usn INTEGER NOT NULL,"
                  "ease INTEGER NOT NULL,"
                  "ivl INTEGER NOT NULL,"
                  "lastIvl INTEGER NOT NULL,"
                  "factor INTEGER NOT NULL,"
                  "time INTEGER NOT NULL,"
                  "type INTEGER NOT NULL)");

    database.exec("CREATE TABLE IF NOT EXISTS graves ("
                  "usn INTEGER NOT NULL,"
                  "oid INTEGER NOT NULL,"
                  "type INTEGER NOT NULL)");

    database.exec("CREATE INDEX IF NOT EXISTS ix_cards_nid ON cards (nid)");
    database.exec("CREATE INDEX IF NOT EXISTS ix_cards_usn ON cards (usn)");
    database.exec("CREATE INDEX IF NOT EXISTS ix_notes_usn ON notes (usn)");
    database.exec("CREATE INDEX IF NOT EXISTS ix_revlog_cid ON revlog (cid)");
}

void AnkiCollection::createLocalTables()
{
    // 牌组名单独落一份：官方把牌组塞在 col.decks 的 JSON 里，
    // 每次算层级都解析 JSON 太浪费，而且层级判断天然是按名字前缀。
    database.exec("CREATE TABLE IF NOT EXISTS deckinfo ("
                  "id TEXT PRIMARY KEY,"
                  "name TEXT NOT NULL,"
                  "mtime INTEGER NOT NULL DEFAULT 0,"
                  "confId TEXT NOT NULL DEFAULT '1',"
                  "collapsed INTEGER NOT NULL DEFAULT 0)");

    // 挂起 / 埋藏：不进同步数据行，只在本机影响队列。
    database.exec("CREATE TABLE IF NOT EXISTS cardflags ("
                  "cardId TEXT PRIMARY KEY,"
                  "suspended INTEGER NOT NULL DEFAULT 0,"
                  "buried INTEGER NOT NULL DEFAULT 0)");

    // 键值设置（同步账号、服务器 last sync、本地偏好……）
    database.exec("CREATE TABLE IF NOT EXISTS localmeta ("
                  "key TEXT PRIMARY KEY,"
                  "value TEXT NOT NULL)");

    database.exec("CREATE TABLE IF NOT EXISTS deckconf ("
                  "id TEXT PRIMARY KEY,"
                  "name TEXT NOT NULL,"
                  "raw TEXT NOT NULL)");
}

void AnkiCollection::migrateLocalSchema()
{
    // 每条迁移规则都要有自己独有的标记词（AGENTS.md 第七节）。
    // 用「表里有没有这一列」判断也一样，但标记词更便宜，也不会因
    // 一次误建表而永远跳过。
    if (pref("migrated.collapsed").empty())
    {
        bool hasCollapsed = false;
        for (const auto &row : database.query("PRAGMA table_info(deckinfo)"))
            if (cellOf(row, "name") == "collapsed")
                hasCollapsed = true;
        if (!hasCollapsed)
            database.exec("ALTER TABLE deckinfo ADD COLUMN collapsed INTEGER NOT NULL DEFAULT 0");
        setPref("migrated.collapsed", "1");
    }
}

void AnkiCollection::ensureColRow()
{
    const auto rows = database.query("SELECT COUNT(*) AS n FROM col");
    if (!rows.empty() && textToInt(cellOf(rows[0], "n")) > 0)
        return;
    nlohmann::json conf = nlohmann::json::object();
    conf["curDeck"] = 1;
    conf["nextPos"] = 0;
    database.exec("INSERT INTO col (id, crt, mod, scm, ver, dty, usn, ls, conf, models, decks, dconf, tags) VALUES "
                  "(1, " +
                  std::to_string(std::time(nullptr)) + ", " + std::to_string(nowMillis()) + ", " +
                  std::to_string(DEFAULT_SCM) + ", " + std::to_string(DEFAULT_VERSION) + ", 0, 0, 0, " +
                  quote(conf.dump()) + ", '{}', '{}', '{}', '{}')");
}

std::string AnkiCollection::pref(const std::string &key, const std::string &fallback)
{
    const auto rows = database.query("SELECT value FROM localmeta WHERE key=" + quote(key));
    if (rows.empty())
        return fallback;
    return cellOf(rows[0], "value");
}

void AnkiCollection::setPref(const std::string &key, const std::string &value)
{
    // 必须用参数绑定：撤销快照是二进制编码（含 NUL 与控制字符），
    // 拼进 SQL 文本会被截断或产生 unrecognized token。
    // 早期用 quote() 拼接，一次答题就把整条撤销链写坏。
    sqlite3_stmt *statement = nullptr;
    if (sqlite3_prepare_v2(database.handle(),
                           "INSERT OR REPLACE INTO localmeta (key, value) VALUES (?, ?)",
                           -1, &statement, nullptr) != SQLITE_OK)
        return;
    sqlite3_bind_text(statement, 1, key.c_str(), static_cast<int>(key.size()), SQLITE_TRANSIENT);
    sqlite3_bind_text(statement, 2, value.c_str(), static_cast<int>(value.size()), SQLITE_TRANSIENT);
    sqlite3_step(statement);
    sqlite3_finalize(statement);
}

// ── 牌组 ────────────────────────────────────────────────────────

// schema 18 的牌组存在 decks 表（名字是明文列，其余是 protobuf blob）。
// deckinfo 是本项目的规范化副本；两者要同步，否则从服务器下载的库
// 会显示成「没有牌组」——卡片其实在，只是找不到归属。
void AnkiCollection::syncDeckInfoFromSchema18()
{
    // 表不存在就直接返回（旧格式的库没有这张表）
    {
        const auto exists = database.query(
            "SELECT name FROM sqlite_master WHERE type='table' AND name='decks'");
        if (exists.empty())
            return;
    }

    const auto rows = database.query(
        "SELECT id, name, mtime_secs, usn, common, kind FROM decks");
    for (const auto &row : rows)
    {
        const std::string id = cellOf(row, "id");
        const std::string name = cellOf(row, "name");
        if (id.empty() || name.empty())
            continue;

        DeckRecord deck;
        deck.id = id;
        deck.name = name;
        deck.mtime = textToInt(cellOf(row, "mtime_secs"));

        // common 里带「已学习数量」与折叠状态
        const std::string common = cellOf(row, "common");
        AnkiProto::DeckBlob parsed;
        if (AnkiProto::parseDeckCommon(reinterpret_cast<const uint8_t *>(common.data()),
                                       common.size(), parsed))
            deck.collapsed = parsed.studyCollapsed;

        // kind 是 oneof：field 6 = normal（含 config_id 等），field 2 = filtered。
        // 牌组配置 id 在 normal 子消息的 field 1。
        const std::string kind = cellOf(row, "kind");
        AnkiProto::DeckBlob kindParsed;
        if (AnkiProto::parseDeck(reinterpret_cast<const uint8_t *>(kind.data()), kind.size(),
                                 kindParsed))
        {
            if (kindParsed.configId > 0)
                deck.configId = std::to_string(kindParsed.configId);
        }
        saveDeck(deck);
    }
}

std::vector<DeckRecord> AnkiCollection::listDecks()
{
    std::vector<DeckRecord> decks;
    const auto rows = database.query(
        "SELECT id, name, mtime, confId, collapsed FROM deckinfo ORDER BY name");
    for (const auto &row : rows)
    {
        DeckRecord deck;
        deck.id = cellOf(row, "id");
        deck.name = cellOf(row, "name");
        deck.mtime = textToInt(cellOf(row, "mtime"));
        deck.configId = cellOf(row, "confId");
        deck.collapsed = textToInt(cellOf(row, "collapsed")) != 0;
        if (deck.name.empty())
            continue;
        decks.push_back(deck);
    }
    return decks;
}

std::string AnkiCollection::toSchema18Name(const std::string &name)
{
    std::string out;
    out.reserve(name.size());
    for (size_t index = 0; index < name.size(); ++index)
    {
        if (name[index] == ':' && index + 1 < name.size() && name[index + 1] == ':')
        {
            out += '\x1f';
            ++index;
            continue;
        }
        out += name[index];
    }
    return out;
}

bool AnkiCollection::findDeckByName(const std::string &name, DeckRecord &out)
{
    auto rows = database.query(
        "SELECT id, name, mtime, confId, collapsed FROM deckinfo WHERE name=" + quote(name));
    if (rows.empty())
    {
        const std::string alt = toSchema18Name(name);
        if (alt != name)
            rows = database.query("SELECT id, name, mtime, confId, collapsed FROM deckinfo WHERE name=" +
                                  quote(alt));
    }
    if (rows.empty())
        return false;
    out.id = cellOf(rows[0], "id");
    out.name = cellOf(rows[0], "name");
    out.mtime = textToInt(cellOf(rows[0], "mtime"));
    out.configId = cellOf(rows[0], "confId");
    out.collapsed = textToInt(cellOf(rows[0], "collapsed")) != 0;
    return true;
}

bool AnkiCollection::findDeckById(const std::string &deckId, DeckRecord &out)
{
    const auto rows = database.query(
        "SELECT id, name, mtime, confId, collapsed FROM deckinfo WHERE id=" + quote(deckId));
    if (rows.empty())
        return false;
    out.id = cellOf(rows[0], "id");
    out.name = cellOf(rows[0], "name");
    out.mtime = textToInt(cellOf(rows[0], "mtime"));
    out.configId = cellOf(rows[0], "confId");
    out.collapsed = textToInt(cellOf(rows[0], "collapsed")) != 0;
    return true;
}

void AnkiCollection::saveDeck(const DeckRecord &deck)
{
    std::lock_guard<std::recursive_mutex> lock(mutex);
    database.exec("INSERT OR REPLACE INTO deckinfo (id, name, mtime, confId, collapsed) VALUES (" +
                  quote(deck.id) + ", " + quote(deck.name) + ", " + std::to_string(deck.mtime) + ", " +
                  quote(deck.configId.empty() ? "1" : deck.configId) + ", " +
                  std::to_string(deck.collapsed ? 1 : 0) + ")");
}

std::string AnkiCollection::nextId()
{
    // 计数器放进程内：同一毫秒内连续调用也能得到不同 id。
    static int64_t counter = 0;
    ++counter;
    return std::to_string(nowMillis() * 1000 + (counter % 1000));
}

std::string AnkiCollection::defaultDeckId()
{
    for (const auto &deck : listDecks())
        if (deck.name == "Default")
            return deck.id;
    if (!listDecks().empty())
        return listDecks().front().id;
    return std::string("1");
}

std::vector<AnkiDeck::DeckRow> AnkiCollection::deckTree()
{
    std::map<std::string, std::string> decks;      // id -> name
    std::map<std::string, bool> collapsed;         // name -> collapsed
    std::map<std::string, int64_t> mtimes;
    for (const auto &deck : listDecks())
    {
        decks[deck.id] = deck.name;
        collapsed[deck.name] = deck.collapsed;
        mtimes[deck.name] = deck.mtime;
    }
    // 计数按牌组名统计（Anki 的计数也是按名字归类）。
    std::map<std::string, AnkiDeck::CardCount> counts;
    for (const auto &item : deckCounts())
        counts[item.first] = item.second;
    std::vector<AnkiDeck::DeckRow> rows = AnkiDeck::buildTree(decks, counts, collapsed);
    // schema 18 的牌组名用单个 0x1F 分隔层级（"A\x1fB"），
    // 界面与用户习惯都写成 "A::B"。这里只改显示用的 name，
    // 存储层仍保留原始字节（换库名时要按原样写回去）。
    for (auto &row : rows)
    {
        std::string display;
        display.reserve(row.name.size() + 4);
        for (char ch : row.name)
        {
            if (ch == '\x1f')
                display += "::";
            else
                display += ch;
        }
        row.name.swap(display);
    }
    return rows;
}

void AnkiCollection::setDeckCollapsed(const std::string &name, bool collapsed)
{
    std::lock_guard<std::recursive_mutex> lock(mutex);
    database.exec("UPDATE deckinfo SET collapsed=" + std::to_string(collapsed ? 1 : 0) +
                  " WHERE name=" + quote(name));
}

// ── 导入 ────────────────────────────────────────────────────────

void AnkiCollection::insertImportedNote(const std::string &id, const std::string &guid,
                                        const std::string &modelId, const std::string &tags,
                                        const std::string &fields, const std::string &sortField,
                                        const std::string &checksum, const std::string &flags,
                                        const std::string &data)
{
    std::lock_guard<std::recursive_mutex> lock(mutex);
    database.exec("INSERT OR REPLACE INTO notes (id, guid, mid, mod, usn, tags, flds, sfld, csum, "
                  "flags, data) VALUES (" +
                  quote(id) + ", " + quote(guid) + ", " + quote(modelId) + ", " +
                  std::to_string(nowMillis()) + ", -1, " + quote(tags) + ", " + quote(fields) +
                  ", 0, 0, " + (flags.empty() ? std::string("0") : flags) + ", " + quote(data) + ")");
    (void)sortField;
    (void)checksum;
}

void AnkiCollection::insertImportedCard(const std::string &id, const std::string &noteId,
                                        const std::string &deckId, int ordinal, int type, int queue,
                                        int64_t due, int interval, int easeFactor, int reps,
                                        int lapses, int learningStep, const std::string &data)
{
    std::lock_guard<std::recursive_mutex> lock(mutex);
    database.exec("INSERT OR REPLACE INTO cards (id, nid, did, ord, mod, usn, type, queue, due, ivl, "
                  "factor, reps, lapses, left, odue, odid, flags, data) VALUES (" +
                  quote(id) + ", " + quote(noteId) + ", " + quote(deckId) + ", " +
                  std::to_string(ordinal) + ", " + std::to_string(nowMillis()) + ", -1, " +
                  std::to_string(type) + ", " + std::to_string(queue) + ", " + std::to_string(due) +
                  ", " + std::to_string(interval) + ", " + std::to_string(easeFactor) + ", " +
                  std::to_string(reps) + ", " + std::to_string(lapses) + ", " +
                  std::to_string(learningStep) + ", 0, 0, 0, " + quote(data) + ")");
}

void AnkiCollection::mergeModels(const std::string &modelsJson)
{
    std::lock_guard<std::recursive_mutex> lock(mutex);
    const auto rows = database.query("SELECT models FROM col WHERE id=1");
    nlohmann::json existing = nlohmann::json::object();
    if (!rows.empty())
    {
        try
        {
            existing = nlohmann::json::parse(cellOf(rows[0], "models"));
        }
        catch (...)
        {
            existing = nlohmann::json::object();
        }
    }
    if (!existing.is_object())
        existing = nlohmann::json::object();
    try
    {
        const auto incoming = nlohmann::json::parse(modelsJson);
        if (!incoming.is_object())
            return;
        for (auto it = incoming.begin(); it != incoming.end(); ++it)
        {
            // 已存在的 note type 不覆盖：本地的 id 与卡片引用还指着它。
            if (existing.contains(it.key()))
                continue;
            existing[it.key()] = it.value();
        }
    }
    catch (...)
    {
        return;
    }
    database.exec("UPDATE col SET models=" + quote(existing.dump()) + " WHERE id=1");
}

void AnkiCollection::mergeDecksJson(const std::string &decksJson)
{
    std::lock_guard<std::recursive_mutex> lock(mutex);
    const auto rows = database.query("SELECT decks FROM col WHERE id=1");
    nlohmann::json existing = nlohmann::json::object();
    if (!rows.empty())
    {
        try
        {
            existing = nlohmann::json::parse(cellOf(rows[0], "decks"));
        }
        catch (...)
        {
            existing = nlohmann::json::object();
        }
    }
    if (!existing.is_object())
        existing = nlohmann::json::object();
    try
    {
        const auto incoming = nlohmann::json::parse(decksJson);
        if (!incoming.is_object())
            return;
        for (auto it = incoming.begin(); it != incoming.end(); ++it)
            existing[it.key()] = it.value();
    }
    catch (...)
    {
        return;
    }
    database.exec("UPDATE col SET decks=" + quote(existing.dump()) + " WHERE id=1");
}

std::map<std::string, AnkiDeck::CardCount> AnkiCollection::deckCounts(bool includeSuspended)
{
    std::map<std::string, AnkiDeck::CardCount> counts;
    // 一次查完所有卡片再在内存里分桶：背诵端的卡片量在万级以内，
    // 全量扫描比三表 JOIN 更快，也不容易在 SQL 里写错条件。
    const auto rows = database.query(
        "SELECT d.name AS deckName, c.queue AS queue, "
        "coalesce(f.suspended, 0) AS suspended, coalesce(f.buried, 0) AS buried "
        "FROM cards c JOIN deckinfo d ON d.id = c.did "
        "LEFT JOIN cardflags f ON f.cardId = c.id");
    for (const auto &row : rows)
    {
        const std::string name = cellOf(row, "deckName");
        if (name.empty())
            continue;
        const int queue = static_cast<int>(textToInt(cellOf(row, "queue")));
        const bool suspended = textToInt(cellOf(row, "suspended")) != 0;
        const bool buried = textToInt(cellOf(row, "buried")) != 0;
        auto &count = counts[name];
        if (queue != AnkiScheduler::QUEUE_SUSPENDED && !suspended && !buried)
        {
            if (queue == AnkiScheduler::QUEUE_NEW)
                ++count.newCards;
            else if (queue == AnkiScheduler::QUEUE_REVIEW)
                ++count.reviewCards;
            else
                ++count.learningCards;
        }
        else if (includeSuspended)
        {
            ++count.newCards;
        }
    }
    return counts;
}

std::vector<CardRecord> AnkiCollection::cardsOfDeck(const std::string &deckName)
{
    std::vector<CardRecord> result;
    for (const auto &card : listCardsInDeck(deckName, true))
        result.push_back(card);
    return result;
}

void AnkiCollection::saveDeckConfig(const DeckConfigRecord &config)
{
    std::lock_guard<std::recursive_mutex> lock(mutex);
    database.exec("INSERT OR REPLACE INTO deckconf (id, name, raw) VALUES (" + quote(config.id) + ", " +
                  quote(config.name) + ", " + quote(config.rawJson) + ")");
}

std::vector<DeckConfigRecord> AnkiCollection::listDeckConfigs()
{
    std::vector<DeckConfigRecord> configs;
    for (const auto &row : database.query("SELECT id, name, raw FROM deckconf"))
    {
        DeckConfigRecord config;
        config.id = cellOf(row, "id");
        config.name = cellOf(row, "name");
        config.rawJson = cellOf(row, "raw");
        config.parsed = AnkiScheduler::DeckConfig{};
        try
        {
            const auto object = nlohmann::json::parse(config.rawJson);
            config.parsed.newPerDay = jsonInt(object, "new_per_day", config.parsed.newPerDay);
            config.parsed.reviewsPerDay = jsonInt(object, "reviews_per_day", config.parsed.reviewsPerDay);
            config.parsed.graduatingInterval = jsonInt(object, "graduating_ivl", config.parsed.graduatingInterval);
            config.parsed.easyInterval = jsonInt(object, "easy_ivl", config.parsed.easyInterval);
            config.parsed.maxInterval = jsonInt(object, "max_ivl", config.parsed.maxInterval);
            config.parsed.initialEase = jsonInt(object, "initial_ease", config.parsed.initialEase);
            config.parsed.fuzz = jsonInt(object, "fuzz", 1) != 0;
            config.parsed.hardMultiplierPermille = jsonInt(object, "hard_factor", 120) * 10;
            config.parsed.goodMultiplierPermille = jsonInt(object, "good_factor", 250) * 10;
            config.parsed.easyMultiplierPermille = jsonInt(object, "easy_bonus", 130) > 0
                                                       ? jsonInt(object, "easy_factor", 350) * 10
                                                       : 3500;
            const std::string steps = jsonString(object, "delays", "1 10");
            config.parsed.learnSteps = AnkiScheduler::parseSteps(steps + "m");
            const std::string relearn = jsonString(object, "relearn_delays", "10");
            config.parsed.relearnSteps = AnkiScheduler::parseSteps(relearn + "m");
        }
        catch (...)
        {
            // 配置坏了就用默认：能背下去比配置正确更重要。
        }
        configs.push_back(config);
    }
    if (configs.empty())
    {
        // 官方 collection 一定有 id=1 的默认配置。
        DeckConfigRecord fallback;
        fallback.id = "1";
        fallback.name = "Default";
        fallback.rawJson = R"({"new_per_day":20,"reviews_per_day":200,"graduating_ivl":1,"easy_ivl":4,"max_ivl":36500,"delays":"1 10","relearn_delays":"10","hard_factor":120,"good_factor":250,"easy_factor":350,"fuzz":1})";
        configs.push_back(fallback);
    }
    return configs;
}

AnkiScheduler::DeckConfig AnkiCollection::configForDeck(const std::string &deckId)
{
    std::string configId = "1";
    const auto rows = database.query("SELECT confId FROM deckinfo WHERE id=" + quote(deckId));
    if (!rows.empty() && !cellOf(rows[0], "confId").empty())
        configId = cellOf(rows[0], "confId");
    for (const auto &config : listDeckConfigs())
        if (config.id == configId)
            return config.parsed;
    return AnkiScheduler::DeckConfig{};
}

// ── 卡片 ────────────────────────────────────────────────────────

std::vector<CardRecord> AnkiCollection::listCards() { return listCardsInDeck(std::string(), false); }

std::vector<CardRecord> AnkiCollection::listCardsInDeck(const std::string &deckName,
                                                        bool includeDescendants)
{
    std::string sql =
        "SELECT c.id, c.nid, c.did, c.ord, c.mod, c.usn, c.type, c.queue, c.due, c.ivl, c.factor, "
        "c.reps, c.lapses, c.left, c.odue, c.odid, c.flags, c.data, "
        "coalesce(f.suspended, 0) AS suspended, coalesce(f.buried, 0) AS buried, d.name AS deckName "
        "FROM cards c LEFT JOIN cardflags f ON f.cardId = c.id "
        "LEFT JOIN deckinfo d ON d.id = c.did ";
    if (!deckName.empty())
    {
        // 子牌组匹配要同时考虑两种层级编码：
        //   schema 18 库里存的是 "父\x1f子"，旧格式存的是 "父::子"。
        // LIKE 是字节匹配，只写 "::%" 会漏掉 schema 18 的所有子牌组——
        // 表现就是「点了父牌组却少了一堆卡」，非常容易误判成同步丢数据。
        const std::string schema18Name = toSchema18Name(deckName);
        sql += "WHERE (d.name = " + quote(deckName);
        if (schema18Name != deckName)
            sql += " OR d.name = " + quote(schema18Name);
        if (includeDescendants)
        {
            sql += " OR d.name LIKE " + quote(deckName + "::%");
            sql += " OR d.name LIKE " + quote(deckName + "\x1f%");
        }
        sql += ") ";
    }
    sql += "ORDER BY CASE c.queue WHEN 1 THEN 0 WHEN 3 THEN 1 WHEN -3 THEN 2 WHEN 2 THEN 3 ELSE 4 END, c.due ASC";

    std::vector<CardRecord> cards;
    for (const auto &row : database.query(sql))
    {
        CardRecord card;
        card.id = cellOf(row, "id");
        card.noteId = cellOf(row, "nid");
        card.deckId = cellOf(row, "did");
        card.ordinal = static_cast<int>(textToInt(cellOf(row, "ord")));
        card.modifiedAt = textToInt(cellOf(row, "mod"));
        card.usn = static_cast<int>(textToInt(cellOf(row, "usn")));
        card.state.type = static_cast<int>(textToInt(cellOf(row, "type")));
        card.state.queue = static_cast<int>(textToInt(cellOf(row, "queue")));
        card.state.due = textToInt(cellOf(row, "due"));
        card.state.interval = static_cast<int>(textToInt(cellOf(row, "ivl")));
        card.state.easeFactor = static_cast<int>(textToInt(cellOf(row, "factor")));
        card.state.reps = static_cast<int>(textToInt(cellOf(row, "reps")));
        card.state.lapses = static_cast<int>(textToInt(cellOf(row, "lapses")));
        card.state.learningStep = static_cast<int>(textToInt(cellOf(row, "left")));
        card.originalDue = textToInt(cellOf(row, "odue"));
        card.originalDeck = textToInt(cellOf(row, "odid"));
        card.flags = static_cast<int>(textToInt(cellOf(row, "flags")));
        card.data = cellOf(row, "data");
        // 挂起在官方里就编码在 queue = -1，这里两种来源取并集。
        card.suspended = card.state.queue == AnkiScheduler::QUEUE_SUSPENDED ||
                         textToInt(cellOf(row, "suspended")) != 0;
        card.buried = textToInt(cellOf(row, "buried")) != 0;
        cards.push_back(card);
    }
    return cards;
}

bool AnkiCollection::loadCard(const std::string &cardId, CardRecord &out)
{
    const auto rows = database.query(
        "SELECT c.id, c.nid, c.did, c.ord, c.mod, c.usn, c.type, c.queue, c.due, c.ivl, c.factor, "
        "c.reps, c.lapses, c.left, c.odue, c.odid, c.flags, c.data, "
        "coalesce(f.suspended, 0) AS suspended, coalesce(f.buried, 0) AS buried "
        "FROM cards c LEFT JOIN cardflags f ON f.cardId = c.id WHERE c.id=" +
        quote(cardId));
    if (rows.empty())
        return false;
    const auto &row = rows[0];
    out = CardRecord{};
    out.id = cellOf(row, "id");
    out.noteId = cellOf(row, "nid");
    out.deckId = cellOf(row, "did");
    out.ordinal = static_cast<int>(textToInt(cellOf(row, "ord")));
    out.modifiedAt = textToInt(cellOf(row, "mod"));
    out.usn = static_cast<int>(textToInt(cellOf(row, "usn")));
    out.state.type = static_cast<int>(textToInt(cellOf(row, "type")));
    out.state.queue = static_cast<int>(textToInt(cellOf(row, "queue")));
    out.state.due = textToInt(cellOf(row, "due"));
    out.state.interval = static_cast<int>(textToInt(cellOf(row, "ivl")));
    out.state.easeFactor = static_cast<int>(textToInt(cellOf(row, "factor")));
    out.state.reps = static_cast<int>(textToInt(cellOf(row, "reps")));
    out.state.lapses = static_cast<int>(textToInt(cellOf(row, "lapses")));
    out.state.learningStep = static_cast<int>(textToInt(cellOf(row, "left")));
    out.originalDue = textToInt(cellOf(row, "odue"));
    out.originalDeck = textToInt(cellOf(row, "odid"));
    out.flags = static_cast<int>(textToInt(cellOf(row, "flags")));
    out.data = cellOf(row, "data");
    out.suspended = out.state.queue == AnkiScheduler::QUEUE_SUSPENDED ||
                    textToInt(cellOf(row, "suspended")) != 0;
    out.buried = textToInt(cellOf(row, "buried")) != 0;
    return true;
}

bool AnkiCollection::loadNoteContent(const std::string &noteId, NoteContent &out,
                                     int ordinal)
{
    const auto rows = database.query(
        "SELECT id, mid, tags, flds FROM notes WHERE id=" + quote(noteId));
    if (rows.empty())
        return false;
    out = NoteContent{};
    out.noteId = cellOf(rows[0], "id");
    out.modelId = cellOf(rows[0], "mid");
    out.tags = cellOf(rows[0], "tags");
    out.fieldValues = splitFields(cellOf(rows[0], "flds"));

    // 模板与字段名：两种 collection 格式都要支持。
    //
    //   schema 18（Anki 2.1.50+，官方服务器现在用的就是这个）：
    //     notetypes / fields / templates 三张表，qfmt/afmt 存在 protobuf blob 里
    //   schema 11（更老的库、部分导出包）：
    //     col.models 是一段 JSON，flds / tmpls 都在里面
    //
    // 先按 schema 18 找，找不到再退回 JSON。这里不能只看 col.ver 就决定用哪套：
    // 用户可能导入旧格式的包，两种表结构会在同一个库里并存。
    bool loadedFromTables = false;
    {
        const auto templates = database.query(
            "SELECT ord, config FROM templates WHERE ntid=" + quote(out.modelId) +
            " ORDER BY ord ASC");
        if (!templates.empty())
        {
            // 背诵端按卡片 ord 选模板：同一笔记的多张卡通常对应多个模板
            // （正向 / 反向），选错就会把答案面当成问题面。
            size_t chosen = 0;
            if (ordinal >= 0)
            {
                const std::string wantedOrd = std::to_string(ordinal);
                for (size_t index = 0; index < templates.size(); ++index)
                    if (cellOf(templates[index], "ord") == wantedOrd)
                        chosen = index;
            }
            const auto &blob = cellOf(templates[chosen], "config");
            AnkiProto::TemplateBlob parsed;
            if (AnkiProto::parseTemplate(reinterpret_cast<const uint8_t *>(blob.data()),
                                         blob.size(), parsed))
            {
                out.questionFormat = parsed.questionFormat;
                out.answerFormat = parsed.answerFormat;
                loadedFromTables = true;
            }
        }
        const auto fields = database.query(
            "SELECT ord, name FROM fields WHERE ntid=" + quote(out.modelId) +
            " ORDER BY ord ASC");
        for (const auto &field : fields)
            out.fieldNames.push_back(cellOf(field, "name"));
    }

    if (!loadedFromTables)
    {
        // 退回 schema 11 的 col.models JSON
        const auto col = database.query("SELECT models FROM col WHERE id=1");
        if (!col.empty())
        {
            try
            {
                const auto models = nlohmann::json::parse(cellOf(col[0], "models"));
                if (models.is_object() && models.contains(out.modelId))
                {
                    const auto &model = models[out.modelId];
                    if (out.fieldNames.empty() && model.contains("flds") && model["flds"].is_array())
                        for (const auto &field : model["flds"])
                            out.fieldNames.push_back(jsonString(field, "name", ""));
                    if (model.contains("tmpls") && model["tmpls"].is_array() && !model["tmpls"].empty())
                    {
                        const auto &tmpl = model["tmpls"][0];
                        out.questionFormat = jsonString(tmpl, "qfmt", "{{Front}}");
                        out.answerFormat = jsonString(tmpl, "afmt", "{{FrontSide}}<hr id=answer>{{Back}}");
                    }
                }
            }
            catch (...)
            {
                // 模型 JSON 坏了就退回默认模板，至少能背。
            }
        }
    }
    if (out.questionFormat.empty())
        out.questionFormat = "{{Front}}";
    if (out.answerFormat.empty())
        out.answerFormat = "{{FrontSide}}<hr id=answer>{{Back}}";
    if (out.fieldNames.size() != out.fieldValues.size())
    {
        // 字段名缺失（模型里没有该 mid）时，用位置命名兜底。
        out.fieldNames.clear();
        for (size_t index = 0; index < out.fieldValues.size(); ++index)
            out.fieldNames.push_back(index == 0 ? "Front" : (index == 1 ? "Back" : "Field" + std::to_string(index + 1)));
    }
    return true;
}

void AnkiCollection::saveCard(const CardRecord &card)
{
    std::lock_guard<std::recursive_mutex> lock(mutex);
    // 用 UPDATE 而不是 INSERT OR REPLACE：REPLACE 会先删行再插入，
    // 触发外键/索引重写，在 device 上明显变慢。
    database.exec(
        "UPDATE cards SET nid=" + quote(card.noteId) + ", did=" + quote(card.deckId) +
        ", ord=" + std::to_string(card.ordinal) + ", mod=" + std::to_string(card.modifiedAt) +
        ", usn=" + std::to_string(card.usn) + ", type=" + std::to_string(card.state.type) +
        ", queue=" + std::to_string(card.state.queue) + ", due=" + std::to_string(card.state.due) +
        ", ivl=" + std::to_string(card.state.interval) + ", factor=" + std::to_string(card.state.easeFactor) +
        ", reps=" + std::to_string(card.state.reps) + ", lapses=" + std::to_string(card.state.lapses) +
        ", left=" + std::to_string(card.state.learningStep) + ", odue=" + std::to_string(card.originalDue) +
        ", odid=" + std::to_string(card.originalDeck) + ", flags=" + std::to_string(card.flags) +
        ", data=" + quote(card.data) + " WHERE id=" + quote(card.id));
}

void AnkiCollection::saveNote(const NoteRecord &note)
{
    std::lock_guard<std::recursive_mutex> lock(mutex);
    database.exec(
        "UPDATE notes SET guid=" + quote(note.guid) + ", mid=" + quote(note.modelId) +
        ", mod=" + std::to_string(note.modifiedAt) + ", usn=" + std::to_string(note.usn) +
        ", tags=" + quote(note.tags) + ", flds=" + quote(note.fields) + " WHERE id=" + quote(note.id));
}

void AnkiCollection::setCardFlag(const std::string &cardId, bool suspended, bool buried)
{
    std::lock_guard<std::recursive_mutex> lock(mutex);
    database.exec("INSERT OR REPLACE INTO cardflags (cardId, suspended, buried) VALUES (" + quote(cardId) +
                  ", " + std::to_string(suspended ? 1 : 0) + ", " + std::to_string(buried ? 1 : 0) + ")");
}

// ── 删除记录 ────────────────────────────────────────────────────

std::vector<GraveRecord> AnkiCollection::listGraves()
{
    std::vector<GraveRecord> graves;
    for (const auto &row : database.query("SELECT oid, type FROM graves"))
    {
        GraveRecord grave;
        grave.id = cellOf(row, "oid");
        grave.type = static_cast<int>(textToInt(cellOf(row, "type")));
        graves.push_back(grave);
    }
    return graves;
}

void AnkiCollection::clearGraves()
{
    std::lock_guard<std::recursive_mutex> lock(mutex);
    database.exec("DELETE FROM graves");
}

void AnkiCollection::addGrave(int type, const std::string &id)
{
    std::lock_guard<std::recursive_mutex> lock(mutex);
    database.exec("INSERT INTO graves (usn, oid, type) VALUES (-1, " + quote(id) + ", " +
                  std::to_string(type) + ")");
}

// ── 全局状态 ────────────────────────────────────────────────────

int64_t AnkiCollection::getUsn()
{
    const auto rows = database.query("SELECT usn FROM col WHERE id=1");
    if (rows.empty())
        return 0;
    const int64_t value = textToInt(cellOf(rows[0], "usn"));
    // usn 是 i32（Usn）。历史版本曾把毫秒时间戳误写进来，
    // 这种脏值会让后续 start 请求因超出范围被服务器拒掉，
    // 因此读的时候直接视作 0（等价于「从头同步」），并顺手纠正库里的值。
    if (value < 0 || value > 0x7FFFFFFF)
    {
        database.exec("UPDATE col SET usn=0 WHERE id=1");
        return 0;
    }
    return value;
}

void AnkiCollection::setUsn(int64_t usn)
{
    std::lock_guard<std::recursive_mutex> lock(mutex);
    database.exec("UPDATE col SET usn=" + std::to_string(usn) + " WHERE id=1");
}

bool AnkiCollection::hasPendingChanges()
{
    const auto count = [this](const char *table)
    {
        const auto rows = database.query("SELECT COUNT(*) AS n FROM " + std::string(table) +
                                         " WHERE usn = -1");
        return rows.empty() ? 0 : static_cast<int>(textToInt(cellOf(rows[0], "n")));
    };
    return count("cards") + count("notes") + count("revlog") > 0 ||
           !listGraves().empty();
}

AnkiCollection::DirtyCount AnkiCollection::dirtyCount()
{
    DirtyCount dirty;
    const auto count = [this](const char *table)
    {
        const auto rows = database.query("SELECT COUNT(*) AS n FROM " + std::string(table) +
                                         " WHERE usn = -1");
        return rows.empty() ? 0 : static_cast<int>(textToInt(cellOf(rows[0], "n")));
    };
    dirty.cards = count("cards");
    dirty.notes = count("notes");
    dirty.revlogs = count("revlog");
    return dirty;
}

void AnkiCollection::markAllSynced(int64_t usn)
{
    std::lock_guard<std::recursive_mutex> lock(mutex);
    database.exec("UPDATE cards SET usn=" + std::to_string(usn) + " WHERE usn = -1");
    database.exec("UPDATE notes SET usn=" + std::to_string(usn) + " WHERE usn = -1");
    database.exec("UPDATE revlog SET usn=" + std::to_string(usn) + " WHERE usn = -1");
    database.exec("UPDATE col SET usn=" + std::to_string(usn) + " WHERE id=1");
    clearGraves();
}

int64_t AnkiCollection::schemaModified()
{
    const auto rows = database.query("SELECT scm FROM col WHERE id=1");
    return rows.empty() ? DEFAULT_SCM : textToInt(cellOf(rows[0], "scm"));
}

void AnkiCollection::setSchemaModified(int64_t scm)
{
    std::lock_guard<std::recursive_mutex> lock(mutex);
    database.exec("UPDATE col SET scm=" + std::to_string(scm) + " WHERE id=1");
}

std::string AnkiCollection::collectionConf()
{
    const auto rows = database.query("SELECT conf FROM col WHERE id=1");
    return rows.empty() ? std::string("{}") : cellOf(rows[0], "conf");
}

void AnkiCollection::setCollectionConf(const std::string &conf)
{
    std::lock_guard<std::recursive_mutex> lock(mutex);
    database.exec("UPDATE col SET conf=" + quote(conf) + " WHERE id=1");
}

int AnkiCollection::cardCount() { return count("cards"); }
int AnkiCollection::noteCount() { return count("notes"); }
int AnkiCollection::revlogCount() { return count("revlog"); }

std::vector<std::vector<std::string>> AnkiCollection::queryRows(const std::string &sql)
{
    std::vector<std::vector<std::string>> result;
    sqlite3_stmt *statement = nullptr;
    if (sqlite3_prepare_v2(database.handle(), sql.c_str(), -1, &statement, nullptr) != SQLITE_OK)
        return result;
    const int columnCount = sqlite3_column_count(statement);
    while (sqlite3_step(statement) == SQLITE_ROW)
    {
        std::vector<std::string> values;
        values.reserve(static_cast<size_t>(columnCount));
        for (int index = 0; index < columnCount; ++index)
        {
            const unsigned char *text = sqlite3_column_text(statement, index);
            values.push_back(text ? std::string(reinterpret_cast<const char *>(text)) : std::string());
        }
        result.push_back(std::move(values));
    }
    sqlite3_finalize(statement);
    return result;
}

void AnkiCollection::exec(const std::string &sql)
{
    std::lock_guard<std::recursive_mutex> lock(mutex);
    database.exec(sql);
}

int AnkiCollection::count(const char *table)
{
    const auto rows = database.query("SELECT COUNT(*) AS n FROM " + std::string(table));
    return rows.empty() ? 0 : static_cast<int>(textToInt(cellOf(rows[0], "n")));
}

// ── 表导出 / 导入 ───────────────────────────────────────────────

std::vector<std::vector<std::string>> AnkiCollection::dumpTable(const std::string &tableName)
{
    const auto &columns = columnsOf(tableName);
    if (columns.empty())
        return {};
    std::string sql = "SELECT ";
    for (size_t index = 0; index < columns.size(); ++index)
    {
        if (index)
            sql += ", ";
        sql += columns[index];
    }
    sql += " FROM " + tableName;
    std::vector<std::vector<std::string>> rows;
    for (const auto &row : database.query(sql))
    {
        std::vector<std::string> values;
        for (const auto &column : columns)
            values.push_back(cellOf(row, column.c_str()));
        rows.push_back(std::move(values));
    }
    return rows;
}

void AnkiCollection::applyTableRows(const std::string &tableName,
                                    const std::vector<std::string> &columns,
                                    const std::vector<std::vector<std::string>> &rows, bool replace)
{
    std::lock_guard<std::recursive_mutex> lock(mutex);
    const auto &official = columnsOf(tableName);
    if (official.empty())
        return;

    // 全表替换用参数绑定：卡片字段里可能有引号、换行甚至控制字符，
    // 拼进 SQL 文本会在某一张卡上炸掉（表现为「near ,: syntax error」）。
    const auto isTextColumn = [](const std::string &name)
    {
        return name == "flds" || name == "tags" || name == "data" || name == "guid";
    };

    std::string sql = "INSERT OR REPLACE INTO " + tableName + " (";
    for (size_t index = 0; index < official.size(); ++index)
        sql += (index ? ", " : "") + official[index];
    sql += ") VALUES (";
    for (size_t index = 0; index < official.size(); ++index)
        sql += (index ? ", ?" : "?");
    sql += ")";

    database.exec("BEGIN");
    try
    {
        if (replace)
            database.exec("DELETE FROM " + tableName);

        sqlite3_stmt *statement = nullptr;
        if (sqlite3_prepare_v2(database.handle(), sql.c_str(), -1, &statement, nullptr) != SQLITE_OK)
        {
            database.exec("ROLLBACK");
            return;
        }

        for (const auto &row : rows)
        {
            if (row.size() != columns.size())
                continue;
            sqlite3_reset(statement);
            sqlite3_clear_bindings(statement);
            bool ok = true;
            for (size_t index = 0; index < official.size(); ++index)
            {
                // 服务器按协商好的列序发数据，本地按官方列名对齐
                auto it = std::find(columns.begin(), columns.end(), official[index]);
                const std::string value =
                    it == columns.end() ? std::string()
                                        : row[static_cast<size_t>(it - columns.begin())];
                const int bindIndex = static_cast<int>(index) + 1;
                if (isTextColumn(official[index]))
                {
                    sqlite3_bind_text(statement, bindIndex, value.c_str(),
                                      static_cast<int>(value.size()), SQLITE_TRANSIENT);
                }
                else
                {
                    // 数值列：空串按 0（服务器极少发空，但别让整行丢掉）
                    const long long number = value.empty() ? 0 : std::strtoll(value.c_str(), nullptr, 10);
                    if (sqlite3_bind_int64(statement, bindIndex, number) != SQLITE_OK)
                        ok = false;
                }
            }
            if (ok && sqlite3_step(statement) != SQLITE_DONE)
            {
                // 单行失败不中断整批：宁可少一张卡，也别让整个同步回滚
                continue;
            }
        }
        sqlite3_finalize(statement);
        database.exec("COMMIT");
    }
    catch (...)
    {
        database.exec("ROLLBACK");
        throw;
    }
}

std::string AnkiCollection::exportJson()
{
    nlohmann::json root = nlohmann::json::object();
    const auto col = database.query("SELECT * FROM col WHERE id=1");
    if (!col.empty())
    {
        nlohmann::json colJson = nlohmann::json::object();
        for (const auto &item : col[0])
            colJson[item.first] = item.second;
        root["col"] = colJson;
    }
    for (const char *table : {"notes", "cards", "revlog", "deckinfo", "cardflags", "deckconf", "localmeta"})
    {
        const auto rows = database.query("SELECT * FROM " + std::string(table));
        nlohmann::json array = nlohmann::json::array();
        for (const auto &row : rows)
        {
            nlohmann::json object = nlohmann::json::object();
            for (const auto &item : row)
                object[item.first] = item.second;
            array.push_back(object);
        }
        root[table] = array;
    }
    return root.dump();
}

bool AnkiCollection::importJson(const std::string &json, std::string &error)
{
    nlohmann::json root;
    try
    {
        root = nlohmann::json::parse(json);
    }
    catch (const std::exception &exception)
    {
        error = exception.what();
        return false;
    }
    if (!root.is_object())
    {
        error = "备份格式错误";
        return false;
    }
    std::lock_guard<std::recursive_mutex> lock(mutex);
    try
    {
        database.exec("BEGIN");
        for (const char *table : {"notes", "cards", "revlog", "deckinfo", "cardflags", "deckconf", "localmeta"})
        {
            if (!root.contains(table) || !root[table].is_array())
                continue;
            database.exec("DELETE FROM " + std::string(table));
            for (const auto &item : root[table])
            {
                if (!item.is_object() || item.empty())
                    continue;
                std::string sql = "INSERT OR REPLACE INTO " + std::string(table) + " (";
                std::string values;
                for (auto it = item.begin(); it != item.end(); ++it)
                {
                    if (it != item.begin())
                    {
                        sql += ", ";
                        values += ", ";
                    }
                    sql += it.key();
                    if (it.value().is_number_integer())
                        values += std::to_string(it.value().get<long long>());
                    else
                        values += quote(it.value().is_string() ? it.value().get<std::string>()
                                                               : it.value().dump());
                }
                sql += ") VALUES (" + values + ")";
                database.exec(sql);
            }
        }
        database.exec("COMMIT");
    }
    catch (const std::exception &exception)
    {
        database.exec("ROLLBACK");
        error = exception.what();
        return false;
    }
    return true;
}

} // namespace AnkiModel
