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

// AnkiWeb 同步客户端（增量同步）。
//
// 协议：sync2 端点，Anki 2.1.57+ 的「版本 11」协议：
//   POST {endpoint}sync/{method}
//   请求头 anki-sync: {"v":11,"k":hostKey,"c":clientVer,"s":sessionKey}
//   请求体 zstd 压缩的 JSON；响应也是 zstd 压缩的 JSON
//   空参数的方法发 "{}"
//
// 方法（按官方 rslib/src/sync/collection/protocol.rs 的 SyncMethod）：
//   hostKey       账号密码换 hkey
//   meta          拉服务器 side（mod / scm / usn）
//   start         声明本次方向，返回服务器端的 graves
//   applyGraves   上传本地 graves
//   applyChanges  交换 notetype / deck / deckconfig / tag（不分块）
//   chunk         服务器下发对象分块
//   applyChunk    本地上传对象分块
//   sanityCheck2  双方计数校验
//   finish        返回新的服务器 usn
//
// 「增量」体现在两处：
//   1) meta 的 mod 相同 → 直接 NoChanges，一个字节都不传；
//   2) chunk / applyChunk 只传 usn 不一致的对象（本地 -1 = 待上传，
//      服务器 > 本地 usn = 待下载），而不是整表。
//
// 首次同步（本地空 / 服务器空）走 fullUpload / fullDownload：
// 全量上传要求集合文件是官方 collection 格式，本实现的本地库已经是
// 列级兼容的 SQLite 文件，直接读字节上传即可。

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "AnkiCollection.hpp"

namespace AnkiSync
{
// 同步方向，与官方 SyncCollectionResponse.ChangesRequired 一致。
enum SyncDirection : int
{
    DIRECTION_NO_CHANGES = 0,
    DIRECTION_NORMAL = 1,
    DIRECTION_FULL_SYNC = 2,
    DIRECTION_FULL_DOWNLOAD = 3,
    DIRECTION_FULL_UPLOAD = 4,
};

// 进度回调：阶段名 + 百分比。设备上同步要十几秒，没有进度会被当成卡死。
using ProgressCallback = std::function<void(const std::string &stage, int percent)>;

struct SyncConfig
{
    // 本地 collection 文件路径（整库上传/下载要用）。
    // 不写死在代码里：设备上是 /userdisk/database/...，主机测试是临时文件。
    std::string collectionPath;
    // 官方服务器；自建 anki-sync-server 时改成对应前缀。
    std::string endpoint = "https://sync.ankiweb.net/";
    std::string username;
    std::string password;
    int timeoutSeconds = 60;
};

struct SyncResult
{
    bool ok = false;
    std::string message;
    int downloaded = 0;
    int uploaded = 0;
    int64_t serverUsn = 0;
    bool needFullSync = false;
    bool needUpload = false;
};

// 单次 chunk 的对象数上限（与官方的 CHUNK_SIZE 一致）
static constexpr int CHUNK_SIZE = 250;

class SyncClient
{
public:
    SyncClient(AnkiModel::AnkiCollection &collection, const SyncConfig &config);

    bool hasHostKey();
    void signOut();
    bool login(std::string &error);

    // force 为空时按 meta 自动决定；"upload" / "download" 强制整库方向
    // （schema 不一致时用，界面会先提示用户选择）。
    SyncResult sync(const ProgressCallback &progress, const std::string &force = std::string());

private:
    AnkiModel::AnkiCollection &collection;
    SyncConfig config;
    std::string hostKey;
    std::string sessionKey;

    struct ServerMeta
    {
        int64_t modified = 0;
        int64_t schema = 0;
        int64_t usn = 0;
        int64_t currentTime = 0;
        std::string message;
        bool shouldContinue = false;
        bool empty = false;
    };

    // 发一次请求；返回解码后的响应 JSON 文本。失败时 error 非空。
    std::string call(const std::string &method, const std::string &payload, std::string &error);

    bool doHostKey(std::string &error);
    bool doMeta(ServerMeta &meta, std::string &error);

    bool incremental(const ProgressCallback &progress, SyncResult &result, std::string &error);
    bool fullUpload(const ProgressCallback &progress, SyncResult &result, std::string &error);
    bool fullDownload(const ProgressCallback &progress, SyncResult &result, std::string &error);

    // 把服务器下发的 chunk 写回本地（replace = 首次下载时先清表）
    void applyChunk(const std::string &json, int64_t serverUsn);
    // 组装本地待上传对象（usn = -1）的 chunk
    std::string buildUploadChunk(bool &done);
    // 本地待上传的 graves
    std::string buildGraves();
};

} // namespace AnkiSync
