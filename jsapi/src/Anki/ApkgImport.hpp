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

// .apkg 导入：把 Anki 导出的牌组包（zip + SQLite）读进本地库。
//
// 设备上没有 unzip，也不为了一件事链 zlib（libjsapi 已经有 curl/sqlite 两个
// 动态依赖，再加一个会拖累体积与启动）。这里自带一个最小 inflate：
// 只处理 zip 的 stored / deflate 两种方法，Anki 导出 100% 用这两种。
//
// 支持的包内结构：
//   collection.anki21 / collection.anki2 : schema 11 的 SQLite 库（直接读）
//   collection.anki21b / .anki2b         : 压缩库格式（服务端整库同步才有），
//                                          这里明确报错并提示用“导出旧版格式”
//   media / 其他                         : 忽略（设备不播放音频）

#include <cstdint>
#include <string>
#include <vector>

#include "AnkiCollection.hpp"

namespace AnkiImport
{
// 解压得到的一个文件
struct ZipEntry
{
    std::string name;
    std::vector<uint8_t> data;
};

// 从 zip 里解出指定后缀的文件；找不到返回 false。
bool extractCollection(const std::vector<uint8_t> &apkg, ZipEntry &entry, std::string &error);

// 纯 inflate（raw deflate，不带 zlib 头）。成功返回 true。
bool inflateRaw(const uint8_t *input, size_t inputSize, std::vector<uint8_t> &output);

// 导入：把包里的库合并进 collection。
//   - 牌组按名字合并（同名即同一牌组，取包里的名字与配置）
//   - 卡片 / 笔记按 id 冲突判断：冲突时换新 id，避免覆盖本地排期
//   - 读入后把 usn 置为 -1，下次同步会当作本地新增上传
struct ImportResult
{
    int decks = 0;
    int notes = 0;
    int cards = 0;
    std::string error;
};

ImportResult importApkg(const std::vector<uint8_t> &apkg, AnkiModel::AnkiCollection &collection);
ImportResult importApkgFile(const std::string &path, AnkiModel::AnkiCollection &collection);

} // namespace AnkiImport
