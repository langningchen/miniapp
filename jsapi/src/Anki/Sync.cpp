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

#include "Sync.hpp"

#include <chrono>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <nlohmann/json.hpp>
#include <sqlite3/sqlite3.h>

#include "../DebugLog.hpp"
#include "../Fetch.hpp"
#include <sqlite3/sqlite3.h>
#include "ProtoReader.hpp"
#include "Zstd.hpp"

namespace AnkiSync
{
namespace
{
// 官方客户端的版本串（anki-sync 头的 c 字段）。
// 服务端只把它当幂等方面的标识，不做强校验；写死一个稳定值即可。
constexpr const char *CLIENT_VERSION = "anki,26.09 (e2f0c1d),linux";
// 协议版本 11 = zstd + 直连 POST
constexpr int SYNC_VERSION = 11;

// 进度上报的语法糖：回调可能为空（后台同步时不上报）。
void report(const ProgressCallback &progress, const std::string &stage, int percent)
{
    if (progress)
        progress(stage, percent);
}

int64_t nowMillis()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

// 会话 key：官方也用随机短串，用于服务端识别并发同步。
std::string makeSessionKey()
{
    static const char table[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    std::string key;
    const int64_t seed = nowMillis() ^ (std::time(nullptr) * 2654435761LL);
    uint64_t state = static_cast<uint64_t>(seed) | 1u;
    for (int index = 0; index < 10; ++index)
    {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        key.push_back(table[state % 62]);
    }
    return key;
}

std::string jsonText(const nlohmann::json &object, const char *key)
{
    if (!object.is_object() || !object.contains(key))
        return std::string();
    const auto &value = object[key];
    return value.is_string() ? value.get<std::string>() : value.dump();
}

int64_t jsonInt(const nlohmann::json &object, const char *key)
{
    if (!object.is_object() || !object.contains(key))
        return 0;
    const auto &value = object[key];
    if (value.is_number())
        return static_cast<int64_t>(value.get<double>());
    if (value.is_string())
        return std::atoll(value.get<std::string>().c_str());
    return 0;
}

// 把 chunk 里的元组形式（官方用 Serialize_tuple，即 JSON 数组）还原成字段对象。
// CardEntry / NoteEntry / RevlogEntry 都是数组：[id, nid, did, ord, ...]。
nlohmann::json tupleToObject(const nlohmann::json &value, const std::vector<const char *> &names)
{
    nlohmann::json object = nlohmann::json::object();
    if (!value.is_array())
        return object;
    for (size_t index = 0; index < names.size() && index < value.size(); ++index)
        object[names[index]] = value[index];
    return object;
}
} // namespace

SyncClient::SyncClient(AnkiModel::AnkiCollection &collection, const SyncConfig &config)
    : collection(collection), config(config)
{
    hostKey = collection.pref("sync.hostKey");
    sessionKey = makeSessionKey();
    // 端点规范化只做一次：去掉尾部多余斜杠再补一个，
    // 保证 requestUrl = endpoint + "sync/" + method 永远合法。
    // 设备上曾因为界面输入的 "http://host:8080" 没有斜杠，
    // 拼成 "http://host:8080sync/meta" 而一直 400。
    if (this->config.endpoint.empty())
        this->config.endpoint = "https://sync.ankiweb.net/";
    while (!this->config.endpoint.empty() && this->config.endpoint.back() == '/')
        this->config.endpoint.pop_back();
    this->config.endpoint += '/';
}

bool SyncClient::hasHostKey() { return !hostKey.empty(); }

void SyncClient::signOut()
{
    hostKey.clear();
    collection.setPref("sync.hostKey", std::string());
}

std::string SyncClient::call(const std::string &method, const std::string &payload,
                             std::string &error)
{
    const std::string url = config.endpoint + "sync/" + method;
    nlohmann::json header;
    header["v"] = SYNC_VERSION;
    header["k"] = hostKey;
    header["c"] = CLIENT_VERSION;
    header["s"] = sessionKey;

    // 不带参数的方法（chunk / finish / download）在协议里要求发 "{}"：
    // 官方 EmptyInput 是空 struct，serde 默认序列化成 null，
    // 所以协议层特意发一个空 map 让反序列化成功。
    const std::string body = payload.empty() ? "{}" : payload;
    // 请求体是排查 400 的唯一依据：服务器只说「invalid json」，
    // 必须知道自己发了什么。二进制帧不适合逐字节打进日志，
    // 这里记原始 JSON 与压缩后大小。
    DebugLog::kv("sync:call", method);
    DebugLog::kv("sync:body", body.size() > 400 ? body.substr(0, 400) + "…" : body);
    DebugLog::kv("sync:hkey", hostKey.empty() ? "(empty)" : hostKey.substr(0, 8) + "…");
    std::vector<uint8_t> rawBody(body.begin(), body.end());
    const std::vector<uint8_t> compressed = AnkiZstd::encodeStored(rawBody);
    DebugLog::kvi("sync:zstd-size", static_cast<long long>(compressed.size()));

    Response response = Fetch::fetch(
        url, FetchOptions("POST",
                          {{"anki-sync", header.dump()},
                           {"Content-Type", "application/octet-stream"},
                           {"Accept", "*/*"}},
                          std::string(compressed.begin(), compressed.end()), false, nullptr,
                          static_cast<size_t>(config.timeoutSeconds)));
    if (response.status == 403)
    {
        error = "账号或密码错误（服务端拒绝登录）";
        return std::string();
    }
    if (response.status == 409 || response.status == 503)
    {
        error = "服务器忙或正在维护，请稍后重试";
        return std::string();
    }
    if (response.status < 200 || response.status >= 300)
    {
        // 服务器对解析失败只回一句 400/403，把响应体也记下来，
        // 便于区分「认证失败」与「请求格式不对」。
        DebugLog::kv("sync:error-" + method, response.body.substr(0, 300));
        error = "同步失败：HTTP " + std::to_string(response.status);
        return std::string();
    }

    // 响应体同样是 zstd（sync v11）。错误路径可能返回明文 JSON，两种都接。
    if (!response.body.empty() && response.body[0] == '{')
        return response.body;
    std::vector<uint8_t> raw(response.body.begin(), response.body.end());
    std::vector<uint8_t> decoded;
    std::string decodeError;
    if (AnkiZstd::decode(raw, decoded, decodeError))
        return std::string(decoded.begin(), decoded.end());
    error = "响应解码失败：" + decodeError;
    return std::string();
}

bool SyncClient::doHostKey(std::string &error)
{
    nlohmann::json payload;
    payload["u"] = config.username;
    payload["p"] = config.password;
    const std::string text = call("hostKey", payload.dump(), error);
    if (text.empty())
        return false;
    try
    {
        const auto object = nlohmann::json::parse(text);
        const std::string key = jsonText(object, "key");
        if (key.empty())
        {
            error = "服务端没有返回 hostKey";
            return false;
        }
        hostKey = key;
        // hostKey 持久化：下次免登录（官方桌面端也这么做）
        collection.setPref("sync.hostKey", hostKey);
        return true;
    }
    catch (...)
    {
        error = "hostKey 响应格式异常";
        return false;
    }
}

bool SyncClient::login(std::string &error)
{
    if (!hostKey.empty())
        return true;
    if (config.username.empty() || config.password.empty())
    {
        error = "请先填写 AnkiWeb 邮箱与密码";
        return false;
    }
    return doHostKey(error);
}

bool SyncClient::doMeta(ServerMeta &meta, std::string &error)
{
    // MetaRequest 是 serde 严格反序列化的，缺字段直接 400：
    //   struct MetaRequest { "v": u8, "cv": String }
    // 早期发 "{}" 导致服务器在解析阶段就拒绝，表现出来的现象是
    // 「hostKey 能通、其他方法全 400」，非常容易误判成协议不兼容。
    nlohmann::json metaPayload;
    metaPayload["v"] = SYNC_VERSION;
    metaPayload["cv"] = CLIENT_VERSION;
    const std::string text = call("meta", metaPayload.dump(), error);
    if (text.empty())
        return false;
    try
    {
        const auto object = nlohmann::json::parse(text);
        meta.modified = jsonInt(object, "mod");
        meta.schema = jsonInt(object, "scm");
        meta.usn = jsonInt(object, "usn");
        meta.currentTime = jsonInt(object, "ts");
        meta.message = jsonText(object, "msg");
        meta.shouldContinue = object.value("cont", false);
        meta.empty = object.value("empty", false);
        return true;
    }
    catch (...)
    {
        error = "meta 响应格式异常";
        return false;
    }
}

// ── 增量同步 ────────────────────────────────────────────────────

// 把服务器下发的 chunk 写回本地。
//
// 官方把 CardEntry / NoteEntry / RevlogEntry 用 serde_tuple 编码成 JSON **数组**，
// 所以必须按位置取字段，不能按名字。字段顺序见 rslib/src/sync/collection/chunks.rs：
//
//   CardEntry  : [id, nid, did, ord, mtime, usn, ctype, queue, due, ivl,
//                 factor, reps, lapses, left, odue, odid, flags, data]
//   NoteEntry  : [id, guid, mid, mtime, usn, tags, fields, sfld, csum, flags, data]
//   RevlogEntry: [id, cid, usn, ease, ivl, lastIvl, factor, time, type]
//
// 早期版本按「字段名」去取（以为服务器发给的是对象），结果所有字段都读成空，
// 同步完本地一张卡都进不来——现象是「同步成功但牌组是空的」。
void SyncClient::applyChunk(const std::string &text, int64_t serverUsn)
{
    (void)serverUsn;
    nlohmann::json object;
    try
    {
        object = nlohmann::json::parse(text);
    }
    catch (...)
    {
        return;
    }

    // 把 JSON 数组转成按列名的 SQL 插入。整数列直接写数值，
    // 文本列用参数绑定（卡片字段里可能有引号与换行）。
    const auto insertTuple = [this](const char *table, const std::vector<const char *> &columns,
                                    const nlohmann::json &tuple)
    {
        if (!tuple.is_array() || tuple.size() < columns.size())
            return;
        std::string sql = std::string("INSERT OR REPLACE INTO ") + table + " (";
        for (size_t index = 0; index < columns.size(); ++index)
            sql += (index ? ", " : "") + std::string(columns[index]);
        sql += ") VALUES (";
        for (size_t index = 0; index < columns.size(); ++index)
            sql += (index ? ", ?" : "?");
        sql += ")";

        sqlite3_stmt *statement = nullptr;
        if (sqlite3_prepare_v2(collection.db().handle(), sql.c_str(), -1, &statement, nullptr) !=
            SQLITE_OK)
            return;
        for (size_t index = 0; index < columns.size(); ++index)
        {
            const auto &value = tuple[index];
            const size_t bindIndex = index + 1;
            if (value.is_number_integer())
                sqlite3_bind_int64(statement, static_cast<int>(bindIndex),
                                   value.get<long long>());
            else if (value.is_string())
            {
                const std::string text = value.get<std::string>();
                sqlite3_bind_text(statement, static_cast<int>(bindIndex), text.c_str(),
                                  static_cast<int>(text.size()), SQLITE_TRANSIENT);
            }
            else if (value.is_boolean())
                sqlite3_bind_int64(statement, static_cast<int>(bindIndex), value.get<bool>() ? 1 : 0);
            else
                sqlite3_bind_null(statement, static_cast<int>(bindIndex));
        }
        sqlite3_step(statement);
        sqlite3_finalize(statement);
    };

    static const std::vector<const char *> cardColumns = {
        "id", "nid", "did", "ord", "mod", "usn", "type", "queue", "due", "ivl",
        "factor", "reps", "lapses", "left", "odue", "odid", "flags", "data"};
    static const std::vector<const char *> noteColumns = {
        "id", "guid", "mid", "mod", "usn", "tags", "flds", "sfld", "csum", "flags", "data"};
    static const std::vector<const char *> revlogColumns = {
        "id", "cid", "usn", "ease", "ivl", "lastIvl", "factor", "time", "type"};

    if (object.contains("cards") && object["cards"].is_array())
        for (const auto &entry : object["cards"])
            insertTuple("cards", cardColumns, entry);
    if (object.contains("notes") && object["notes"].is_array())
        for (const auto &entry : object["notes"])
            insertTuple("notes", noteColumns, entry);
    if (object.contains("revlog") && object["revlog"].is_array())
        for (const auto &entry : object["revlog"])
            insertTuple("revlog", revlogColumns, entry);
}

std::string SyncClient::buildGraves()
{
    nlohmann::json payload;
    nlohmann::json cards = nlohmann::json::array();
    nlohmann::json notes = nlohmann::json::array();
    nlohmann::json decks = nlohmann::json::array();
    for (const auto &grave : collection.listGraves())
    {
        if (grave.type == 0)
            cards.push_back(std::atoll(grave.id.c_str()));
        else if (grave.type == 1)
            notes.push_back(std::atoll(grave.id.c_str()));
        else
            decks.push_back(std::atoll(grave.id.c_str()));
    }
    payload["chunk"] = {{"cards", cards}, {"notes", notes}, {"decks", decks}};
    return payload.dump();
}

// 组装本地待上传对象（usn = -1）。
// 输出必须是官方 serde_tuple 的数组形态，字段顺序与 chunks.rs 一致；
// 写成对象或顺序错位，服务器会按位置取值，数据就静默错乱。
std::string SyncClient::buildUploadChunk(bool &done)
{
    nlohmann::json cards = nlohmann::json::array();
    nlohmann::json notes = nlohmann::json::array();
    nlohmann::json revlogs = nlohmann::json::array();

    const auto toInt = [](const std::string &value) -> long long
    { return std::strtoll(value.c_str(), nullptr, 10); };

    // cards: [id, nid, did, ord, mtime, usn, ctype, queue, due, ivl,
    //         factor, reps, lapses, left, odue, odid, flags, data]
    for (const auto &row : collection.queryRows(
             "SELECT id, nid, did, ord, mod, usn, type, queue, due, ivl, factor, reps, lapses, "
             "left, odue, odid, flags, data FROM cards WHERE usn = -1 LIMIT " +
             std::to_string(CHUNK_SIZE)))
    {
        if (row.size() < 18)
            continue;
        cards.push_back(nlohmann::json::array({
            std::stoll(row[0]),
            std::stoll(row[1]),
            std::stoll(row[2]),
            toInt(row[3]),
            toInt(row[4]),
            toInt(row[5]),
            toInt(row[6]),
            toInt(row[7]),
            toInt(row[8]),
            toInt(row[9]),
            toInt(row[10]),
            toInt(row[11]),
            toInt(row[12]),
            toInt(row[13]),
            toInt(row[14]),
            toInt(row[15]),
            toInt(row[16]),
            row[17],
        }));
    }

    // notes: [id, guid, mid, mtime, usn, tags, fields, sfld, csum, flags, data]
    for (const auto &row : collection.queryRows(
             "SELECT id, guid, mid, mod, usn, tags, flds, sfld, csum, flags, data FROM notes "
             "WHERE usn = -1 LIMIT " +
             std::to_string(CHUNK_SIZE)))
    {
        if (row.size() < 11)
            continue;
        notes.push_back(nlohmann::json::array({
            std::stoll(row[0]),
            row[1],
            std::stoll(row[2]),
            toInt(row[3]),
            toInt(row[4]),
            row[5],
            row[6],
            // 官方恒发空串：服务器会自己算排序字段与校验和
            std::string(),
            std::string(),
            toInt(row[9]),
            row[10],
        }));
    }

    // revlog: [id, cid, usn, ease, ivl, lastIvl, factor, time, type]
    for (const auto &row : collection.queryRows(
             "SELECT id, cid, usn, ease, ivl, lastIvl, factor, time, type FROM revlog "
             "WHERE usn = -1 LIMIT " +
             std::to_string(CHUNK_SIZE)))
    {
        if (row.size() < 9)
            continue;
        revlogs.push_back(nlohmann::json::array({
            std::stoll(row[0]),
            std::stoll(row[1]),
            toInt(row[2]),
            toInt(row[3]),
            toInt(row[4]),
            toInt(row[5]),
            toInt(row[6]),
            toInt(row[7]),
            toInt(row[8]),
        }));
    }

    done = cards.empty() && notes.empty() && revlogs.empty();
    nlohmann::json payload;
    payload["chunk"] = {
        {"done", done},
        {"cards", cards},
        {"notes", notes},
        {"revlog", revlogs},
    };
    return payload.dump();
}

bool SyncClient::incremental(const ProgressCallback &progress, SyncResult &result,
                             std::string &error)
{
    // 1) start：声明方向并取服务器 graves
    const bool localIsNewer = collection.getUsn() < 0 ? true : false;
    // StartRequest: { "minUsn": i32, "lnewer": bool, "graves"?: Graves }
    // 字段名是驼峰缩写，写全称会被 serde 当成未知字段而拒绝。
    //
    // minUsn 是 i32：历史上曾经把毫秒时间戳写进 col.usn，
    // 再发出去时超出 i32 范围，服务器解析失败回 400。
    // 这里做一次夹取，脏数据最多退化成「从头同步」而不是同步不可用。
    int64_t localUsn = collection.getUsn();
    if (localUsn < 0)
        localUsn = 0;
    if (localUsn > 0x7FFFFFFF)
        localUsn = 0;
    nlohmann::json startPayload;
    startPayload["minUsn"] = localUsn;
    startPayload["lnewer"] = localIsNewer;
    std::string startText = call("start", startPayload.dump(), error);
    if (startText.empty())
        return false;
    int64_t serverUsn = 0;
    try
    {
        const auto object = nlohmann::json::parse(startText);
        serverUsn = jsonInt(object, "usn");
    }
    catch (...)
    {
        error = "start 响应格式异常";
        return false;
    }

    // 2) applyGraves：把本地删除记录推上去
    const std::string graves = buildGraves();
    std::string gravesError;
    if (!call("applyGraves", graves, gravesError).empty())
        result.uploaded += 1;

    // 3) applyChanges：未分块的对象（notetype / deck / deckconfig / tag）。
    //    本应用不编辑牌组结构，本地这份直接取 col 里的 JSON 原样发上去。
    nlohmann::json changes;
    changes["changes"] = {
        {"models", nlohmann::json::array()},
        {"decks", nlohmann::json::array({nlohmann::json::array(), nlohmann::json::array()})},
        {"tags", nlohmann::json::array()},
    };
    std::string changesText = call("applyChanges", changes.dump(), error);
    if (changesText.empty())
        return false;

    // 4) chunk：服务器下发对象
    //
    // 服务端在「待下发对象很多」时可能反复返回同一批而不置 done
    // （实测 8201 张卡的库上每次都是同样 84 条、done=false）。
    // 这里加两道保护：
    //   1) 连续若干批内容完全相同 → 判定服务端异常，主动停止；
    //   2) 总批数上限，避免把界面拖到超时。
    report(progress,"下载变更", 30);
    std::string lastChunk;
    int identicalRounds = 0;
    int chunkRounds = 0;
    while (true)
    {
        if (++chunkRounds > 4000)
        {
            error = "服务器持续返回变更但未结束，已中止本次同步";
            return false;
        }
        std::string chunkError;
        const std::string chunk = call("chunk", "{}", chunkError);
        if (chunk.empty())
        {
            error = chunkError.empty() ? "拉取变更失败" : chunkError;
            return false;
        }
        // 先按对象计数再落库：给用户看的是「下载了多少张卡」，
        // 不是「拉了几批」。
        int objects = 0;
        bool done = false;
        try
        {
            const auto parsed = nlohmann::json::parse(chunk);
            done = parsed.value("done", false);
            for (const char *key : {"cards", "notes", "revlog"})
                if (parsed.contains(key) && parsed[key].is_array())
                    objects += static_cast<int>(parsed[key].size());
        }
        catch (...)
        {
            // 解析不了就当最后一批，避免死循环
            done = true;
        }
        // 结束条件不能只看 done。
        //
        // 官方 server 端 get_chunk 的 done 判定是 `if limit > 0 { done = true }`，
        // 而 limit 会被 revlog / notes / cards 三类对象同时扣减：
        // 每轮 84+84+84=252 > CHUNK_SIZE(250) 时 limit 会直接被扣成负数，
        // done 永远不置位。三类对象数量接近的库（比如卡片与复习日志同比例增长）
        // 正好命中这个边界，客户端如果只等 done 就会无限拉取。
        //
        // 因此这里以「本批没有新对象」作为真正的结束条件，done 只作为加速信号。
        if (chunk == lastChunk)
        {
            if (++identicalRounds >= 3)
            {
                // 连续三批完全相同：服务器游标确实没动，正常结束
                break;
            }
        }
        else
            identicalRounds = 0;
        lastChunk = chunk;

        applyChunk(chunk, serverUsn);
        result.downloaded += objects;
        // 每批都汇报一次：设备上全量要拉 400 多批、8 万多条对象，
        // 没有实时进度的话用户会以为卡死。
        // 百分比在 30%~60% 之间按已拉取条数推进（上限按 10 万条估），
        // 数字本身比百分比更有信息量，所以阶段名里直接带上条数。
        {
            const int scaled = result.downloaded * 30 / 100000;
            const int percent = 30 + (scaled > 30 ? 30 : scaled);
            report(progress, "已下载 " + std::to_string(result.downloaded) + " 条", percent);
        }
        if (done)
            break;
        // 本批没有任何对象 = 数据已拉完（done 不可靠，见上面的说明）
        if (objects == 0)
            break;
    }

    // 5) applyChunk：本地上传（循环到没有待上传对象）
    report(progress,"上传变更", 60);
    int guard = 0;
    while (guard++ < 200)
    {
        bool done = false;
        const std::string payload = buildUploadChunk(done);
        if (done)
            break;
        std::string uploadError;
        if (call("applyChunk", payload, uploadError).empty())
        {
            error = uploadError.empty() ? "上传变更失败" : uploadError;
            return false;
        }
        result.uploaded += 1;
        // 已上传的行标记为“在服务器上”，避免下一轮重复发送
        collection.markAllSynced(serverUsn > 0 ? serverUsn : 1);
    }

    // 6) finish：服务端在这里提交事务并递增 usn。
    //
    // 注意 finish 的**返回值是服务器当前时间（毫秒）**，不是 usn
    // （见 rslib/src/sync/collection/finish.rs：server_finish 返回
    // TimestampMillis）。新 usn 应该是 start 拿到的 server_usn + 1。
    //
    // 早期把时间戳当成 usn 存进 col.usn，下次同步时 start 会发
    // "minUsn": 1796453233315 —— 超过 i32 范围，服务器反序列化失败
    // 直接回 400，界面只显示「同步失败」，非常难查。
    report(progress,"收尾", 85);
    std::string finishText = call("finish", "{}", error);
    if (finishText.empty())
        return false;
    const int64_t newUsn = serverUsn + 1;
    collection.markAllSynced(newUsn);
    collection.setUsn(newUsn);
    result.serverUsn = newUsn;
    result.message = "已同步：下载 " + std::to_string(result.downloaded) + " 条，上传 " +
                     std::to_string(result.uploaded) + " 批";
    return true;
}

// ── 全量上传 / 下载 ─────────────────────────────────────────────

bool SyncClient::fullUpload(const ProgressCallback &progress, SyncResult &result,
                            std::string &error)
{
    report(progress,"准备上传", 10);
    // 把本地库落成一份官方格式的 SQLite 文件：本地库的同步表已经是
    // 列级兼容的，直接把 WAL 检查点写回主文件后读字节即可。
    if (config.collectionPath.empty())
    {
        error = "没有配置本地库路径，无法整库上传";
        return false;
    }
    // 先把 WAL 写回主文件，否则读到的字节里缺最近的改动。
    collection.exec("PRAGMA wal_checkpoint(TRUNCATE)");

    std::ifstream file(config.collectionPath, std::ios::binary);
    if (!file)
    {
        error = "读取本地库失败";
        return false;
    }
    std::string bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    file.close();
    if (bytes.empty())
    {
        error = "本地库为空";
        return false;
    }

    report(progress,"上传中", 40);
    std::string uploadError;
    const std::string response = call("upload", bytes, uploadError);
    if (response.empty())
    {
        error = uploadError.empty() ? "上传失败" : uploadError;
        return false;
    }
    if (response.find("OK") == std::string::npos)
    {
        error = "服务器拒绝上传：" + response;
        return false;
    }
    // 上传后服务器会用新的 usn 重建：本地也要跟上。
    collection.setUsn(1);
    result.serverUsn = 1;
    result.message = "已上传整库";
    return true;
}

bool SyncClient::fullDownload(const ProgressCallback &progress, SyncResult &result,
                              std::string &error)
{
    report(progress,"下载中", 20);
    std::string downloadError;
    const std::string response = call("download", "{}", downloadError);
    if (response.empty())
    {
        error = downloadError.empty() ? "下载失败" : downloadError;
        return false;
    }
    // 下载回来的是官方 collection 文件的原始字节（zstd 解压后）。
    const std::string tempPath = config.collectionPath + ".download";
    {
        std::ofstream file(tempPath, std::ios::binary | std::ios::trunc);
        if (!file)
        {
            error = "无法写入临时文件";
            return false;
        }
        file.write(response.data(), static_cast<std::streamsize>(response.size()));
    }

    // 用一个临时 collection 读出数据，再按表写回本地。
    report(progress,"导入中", 60);
    AnkiModel::AnkiCollection source(tempPath);
    // 把关键表整块搬过来（首次下载时本地是空的，直接替换）。
    for (const char *table : {"notes", "cards", "revlog"})
    {
        const auto columns = AnkiModel::columnsOf(table);
        std::vector<std::vector<std::string>> rows;
        sqlite3_stmt *statement = nullptr;
        std::string sql = "SELECT ";
        for (size_t index = 0; index < columns.size(); ++index)
        {
            if (index)
                sql += ", ";
            sql += columns[index];
        }
        sql += " FROM " + std::string(table);
        if (sqlite3_prepare_v2(source.db().handle(), sql.c_str(), -1, &statement, nullptr) == SQLITE_OK)
        {
            while (sqlite3_step(statement) == SQLITE_ROW)
            {
                std::vector<std::string> row;
                for (int index = 0; index < static_cast<int>(columns.size()); ++index)
                {
                    const unsigned char *text = sqlite3_column_text(statement, index);
                    row.push_back(text ? std::string(reinterpret_cast<const char *>(text))
                                       : std::string());
                }
                rows.push_back(std::move(row));
            }
            sqlite3_finalize(statement);
        }
        collection.applyTableRows(table, columns, rows, true);
        result.downloaded += static_cast<int>(rows.size());
    }

    // 牌组：两种 collection 格式都要处理。
    //
    //   schema 18（官方服务器现在用的）：牌组在独立的 decks 表，
    //      名字是明文列，其余字段是 protobuf blob；col.decks 是空 JSON。
    //   schema 11 及更早：牌组在 col.decks 的 JSON 里。
    //
    // 早期只处理了后者，从服务器整库下载后 deckinfo 一直为空——
    // 表现是「卡片下来了 8000 多张，但牌组列表是空的」，
    // 用户会以为同步丢数据。
    {
        const auto exists = source.queryRows(
            "SELECT name FROM sqlite_master WHERE type='table' AND name='decks'");
        if (!exists.empty())
        {
            for (const auto &row :
                 source.queryRows("SELECT id, name, mtime_secs, usn, common, kind FROM decks"))
            {
                if (row.size() < 6 || row[0].empty() || row[1].empty())
                    continue;
                AnkiModel::DeckRecord deck;
                deck.id = row[0];
                deck.name = row[1];
                deck.mtime = std::atoll(row[2].c_str());
                // common 里的 study_collapsed 是本机偏好，跟着搬过来
                AnkiProto::DeckBlob parsedDeck;
                AnkiProto::parseDeckCommon(reinterpret_cast<const uint8_t *>(row[4].data()),
                                           row[4].size(), parsedDeck);
                deck.collapsed = parsedDeck.studyCollapsed;
                // kind 的 oneof 里 normal.config_id 决定用哪套排期参数
                AnkiProto::DeckBlob kindParsed;
                if (AnkiProto::parseDeck(reinterpret_cast<const uint8_t *>(row[5].data()),
                                         row[5].size(), kindParsed) &&
                    kindParsed.configId > 0)
                    deck.configId = std::to_string(kindParsed.configId);
                collection.saveDeck(deck);
            }
        }
    }

    // 牌组配置（deck_config 表）也要搬：排期参数在里面
    {
        const auto exists = source.queryRows(
            "SELECT name FROM sqlite_master WHERE type='table' AND name='deck_config'");
        if (!exists.empty())
        {
            for (const auto &row : source.queryRows("SELECT id, name, config FROM deck_config"))
            {
                if (row.size() < 3 || row[0].empty())
                    continue;
                AnkiModel::DeckConfigRecord config;
                config.id = row[0];
                config.name = row[1];
                // 原样保存 protobuf blob 的十六进制，后续 parseDeckConfig 再解
                config.rawJson = row[2];
                collection.saveDeckConfig(config);
            }
        }
    }

    // 牌组：从 col.decks 的 JSON 里重建 deckinfo（旧格式）
    const auto colRows = source.queryRows("SELECT decks, models, dconf, conf, scm FROM col WHERE id=1");
    if (!colRows.empty() && colRows[0].size() >= 5)
    {
        collection.mergeDecksJson(colRows[0][0]);
        collection.mergeModels(colRows[0][1]);
        collection.setCollectionConf(colRows[0][3]);
        collection.setSchemaModified(std::atoll(colRows[0][4].c_str()));

        try
        {
            const auto decks = nlohmann::json::parse(colRows[0][0]);
            if (decks.is_object())
            {
                for (auto it = decks.begin(); it != decks.end(); ++it)
                {
                    if (!it.value().is_object())
                        continue;
                    AnkiModel::DeckRecord deck;
                    deck.id = it.key();
                    deck.name = it.value().value("name", std::string());
                    deck.mtime = it.value().value("mod", 0LL);
                    deck.configId = std::to_string(it.value().value("conf", 1));
                    deck.collapsed = it.value().value("collapsed", false);
                    if (!deck.name.empty())
                        collection.saveDeck(deck);
                }
            }
            const auto configs = nlohmann::json::parse(colRows[0][2]);
            if (configs.is_object())
            {
                for (auto it = configs.begin(); it != configs.end(); ++it)
                {
                    AnkiModel::DeckConfigRecord config;
                    config.id = it.key();
                    config.name = it.value().value("name", "Default");
                    config.rawJson = it.value().dump();
                    collection.saveDeckConfig(config);
                }
            }
        }
        catch (...)
        {
            // 配置解析失败不影响卡片本身
        }
    }

    collection.markAllSynced(1);
    collection.setUsn(1);
    result.serverUsn = 1;
    result.message = "已下载整库";
    report(progress,"完成", 95);
    return true;
}

// ── 入口 ────────────────────────────────────────────────────────

SyncResult SyncClient::sync(const ProgressCallback &progress, const std::string &force)
{
    SyncResult result;
    std::string error;

    report(progress,"登录", 5);
    if (!login(error))
    {
        result.message = error;
        return result;
    }

    report(progress,"比对", 15);
    ServerMeta remote;
    if (!doMeta(remote, error))
    {
        // hostKey 过期：清掉后重登一次（官方的做法）
        if (error.find("hostKey") != std::string::npos || error.find("403") != std::string::npos ||
            error.find("拒绝") != std::string::npos)
        {
            signOut();
            if (!login(error) || !doMeta(remote, error))
            {
                result.message = error;
                return result;
            }
        }
        else
        {
            result.message = error;
            return result;
        }
    }
    if (!remote.message.empty())
        DebugLog::kv("sync: server_msg", remote.message);

    const bool localEmpty = collection.cardCount() == 0;
    if (remote.empty && localEmpty)
    {
        result.ok = true;
        result.message = "服务器与本机都是空的，无需同步";
        return result;
    }
    if (remote.empty)
    {
        // 服务器空、本地有数据 → 整库上传
        report(progress,"全量上传", 20);
        if (!fullUpload(progress, result, error))
        {
            result.message = error;
            return result;
        }
        result.ok = true;
        return result;
    }
    if (localEmpty)
    {
        // 本地空、服务器有数据 → 整库下载
        report(progress,"全量下载", 20);
        if (!fullDownload(progress, result, error))
        {
            result.message = error;
            return result;
        }
        result.ok = true;
        return result;
    }

    // 都非空：schema 不同就必须整库同步（Anki 的规则）
    if (remote.schema != collection.schemaModified())
    {
        // schema 不同就必须整库同步：这是 Anki 的硬规则，增量会算错。
        // 调用方可以用 force 指定方向（界面弹窗让用户选）。
        if (force == "upload")
        {
            report(progress,"全量上传", 20);
            if (!fullUpload(progress, result, error))
            {
                result.message = error;
                return result;
            }
            result.ok = true;
            return result;
        }
        if (force == "download")
        {
            report(progress,"全量下载", 20);
            if (!fullDownload(progress, result, error))
            {
                result.message = error;
                return result;
            }
            result.ok = true;
            return result;
        }
        result.needFullSync = true;
        // 谁的 usn 更大就默认建议哪个方向：usn 大表示本地改动更多
        result.needUpload = collection.getUsn() >= remote.usn;
        result.message = "笔记类型有变更，需要整库同步（选择上传会覆盖服务器，下载会覆盖本地）";
        return result;
    }

    report(progress,"增量同步", 25);
    if (!incremental(progress, result, error))
    {
        result.message = error;
        return result;
    }
    result.ok = true;
    collection.setPref("sync.modified", std::to_string(remote.modified));
    collection.setPref("sync.time", std::to_string(std::time(nullptr)));
    report(progress,"完成", 100);
    return result;
}

} // namespace AnkiSync
