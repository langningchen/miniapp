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

#include "ApkgImport.hpp"

#include <cstdio>
#include <cstring>
#include <unistd.h>
#include <nlohmann/json.hpp>

namespace AnkiImport
{
namespace
{
uint16_t read16(const uint8_t *data) { return static_cast<uint16_t>(data[0] | (data[1] << 8)); }
uint32_t read32(const uint8_t *data)
{
    return static_cast<uint32_t>(data[0]) | (static_cast<uint32_t>(data[1]) << 8) |
           (static_cast<uint32_t>(data[2]) << 16) | (static_cast<uint32_t>(data[3]) << 24);
}

// ── Huffman 表 ──────────────────────────────────────────────────
// 与 zlib 的 inflate 实现同一套做法：先按码长计数，再按码长排序，
// 解码时逐位累加即可（不用建树，省内存也省一次遍历）。
struct HuffmanTable
{
    // 每个码长的第一个码
    uint16_t count[16]{};
    uint16_t symbol[288]{};
};

struct Inflater
{
    const uint8_t *input = nullptr;
    size_t inputSize = 0;
    size_t inputPos = 0;
    uint32_t bitBuffer = 0;
    int bitCount = 0;
    std::vector<uint8_t> &output;

    explicit Inflater(std::vector<uint8_t> &out) : output(out) {}

    bool getBits(int need, uint32_t &value)
    {
        while (bitCount < need)
        {
            if (inputPos >= inputSize)
                return false;
            bitBuffer |= static_cast<uint32_t>(input[inputPos++]) << bitCount;
            bitCount += 8;
        }
        value = bitBuffer & ((1u << need) - 1u);
        bitBuffer >>= need;
        bitCount -= need;
        return true;
    }

    static bool buildTable(HuffmanTable &table, const uint8_t *lengths, int symbolCount)
    {
        std::memset(table.count, 0, sizeof(table.count));
        for (int index = 0; index < symbolCount; ++index)
            table.count[lengths[index]]++;
        if (table.count[0] == symbolCount)
            return true; // 空表，合法（用于 distance 树缺失的情况）
        int left = 1;
        for (int length = 1; length < 16; ++length)
        {
            left <<= 1;
            left -= table.count[length];
            if (left < 0)
                return false; // 码字过长
        }
        // 按码长排序出符号表
        uint16_t offsets[16]{};
        for (int length = 1; length < 15; ++length)
            offsets[length + 1] = static_cast<uint16_t>(offsets[length] + table.count[length]);
        for (int index = 0; index < symbolCount; ++index)
            if (lengths[index] != 0)
                table.symbol[offsets[lengths[index]]++] = static_cast<uint16_t>(index);
        return true;
    }

    bool decodeSymbol(const HuffmanTable &table, int &symbol)
    {
        int code = 0;
        int first = 0;
        int index = 0;
        for (int length = 1; length < 16; ++length)
        {
            uint32_t bit = 0;
            if (!getBits(1, bit))
                return false;
            code |= static_cast<int>(bit);
            const int count = table.count[length];
            if (code - first < count)
            {
                symbol = table.symbol[index + (code - first)];
                return true;
            }
            index += count;
            first = (first + count) << 1;
            code <<= 1;
        }
        return false;
    }
};

bool inflateBlock(Inflater &inflater, const HuffmanTable &lengthTable,
                  const HuffmanTable &distanceTable)
{
    static const uint16_t lengthBase[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27,
                                            31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195,
                                            227, 258};
    static const uint8_t lengthExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                            2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const uint16_t distanceBase[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97,
                                              129, 193, 257, 385, 513, 769, 1025, 1537, 2049,
                                              3073, 4097, 6145, 8193, 12289, 16385, 24577};
    static const uint8_t distanceExtra[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6,
                                              6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

    while (true)
    {
        int symbol = 0;
        if (!inflater.decodeSymbol(lengthTable, symbol))
            return false;
        if (symbol < 256)
        {
            inflater.output.push_back(static_cast<uint8_t>(symbol));
            continue;
        }
        if (symbol == 256)
            return true;
        symbol -= 257;
        if (symbol >= 29)
            return false;
        uint32_t extra = 0;
        if (lengthExtra[symbol] && !inflater.getBits(lengthExtra[symbol], extra))
            return false;
        const size_t length = lengthBase[symbol] + extra;

        int distanceSymbol = 0;
        if (!inflater.decodeSymbol(distanceTable, distanceSymbol))
            return false;
        if (distanceSymbol >= 30)
            return false;
        extra = 0;
        if (distanceExtra[distanceSymbol] && !inflater.getBits(distanceExtra[distanceSymbol], extra))
            return false;
        const size_t distance = distanceBase[distanceSymbol] + extra;
        if (distance == 0 || distance > inflater.output.size())
            return false;
        const size_t start = inflater.output.size() - distance;
        for (size_t index = 0; index < length; ++index)
            inflater.output.push_back(inflater.output[start + index]);
    }
}
} // namespace

bool inflateRaw(const uint8_t *input, size_t inputSize, std::vector<uint8_t> &output)
{
    output.clear();
    Inflater inflater(output);
    inflater.input = input;
    inflater.inputSize = inputSize;

    bool finalBlock = false;
    while (!finalBlock)
    {
        uint32_t final = 0;
        uint32_t type = 0;
        if (!inflater.getBits(1, final) || !inflater.getBits(2, type))
            return false;
        finalBlock = final != 0;

        if (type == 0)
        {
            // 存储块：先对齐到字节边界
            inflater.bitBuffer = 0;
            inflater.bitCount = 0;
            if (inflater.inputPos + 4 > inflater.inputSize)
                return false;
            const uint16_t length = read16(inflater.input + inflater.inputPos);
            inflater.inputPos += 4; // length + one's complement
            if (inflater.inputPos + length > inflater.inputSize)
                return false;
            output.insert(output.end(), inflater.input + inflater.inputPos,
                          inflater.input + inflater.inputPos + length);
            inflater.inputPos += length;
            continue;
        }

        HuffmanTable lengthTable;
        HuffmanTable distanceTable;
        if (type == 1)
        {
            // 固定 Huffman
            uint8_t lengths[288];
            for (int index = 0; index < 144; ++index)
                lengths[index] = 8;
            for (int index = 144; index < 256; ++index)
                lengths[index] = 9;
            for (int index = 256; index < 280; ++index)
                lengths[index] = 7;
            for (int index = 280; index < 288; ++index)
                lengths[index] = 8;
            if (!Inflater::buildTable(lengthTable, lengths, 288))
                return false;
            uint8_t distanceLengths[30];
            for (int index = 0; index < 30; ++index)
                distanceLengths[index] = 5;
            if (!Inflater::buildTable(distanceTable, distanceLengths, 30))
                return false;
        }
        else if (type == 2)
        {
            // 动态 Huffman：先读码表长度
            uint32_t hlit = 0;
            uint32_t hdist = 0;
            uint32_t hclen = 0;
            if (!inflater.getBits(5, hlit) || !inflater.getBits(5, hdist) || !inflater.getBits(4, hclen))
                return false;
            const int literalCount = static_cast<int>(hlit) + 257;
            const int distanceCount = static_cast<int>(hdist) + 1;
            const int codeCount = static_cast<int>(hclen) + 4;
            if (literalCount > 286 || distanceCount > 30)
                return false;

            static const uint8_t order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13,
                                              2, 14, 1, 15};
            uint8_t codeLengths[19] = {0};
            for (int index = 0; index < codeCount; ++index)
            {
                uint32_t value = 0;
                if (!inflater.getBits(3, value))
                    return false;
                codeLengths[order[index]] = static_cast<uint8_t>(value);
            }
            HuffmanTable codeTable;
            if (!Inflater::buildTable(codeTable, codeLengths, 19))
                return false;

            uint8_t lengths[288 + 30] = {0};
            int index = 0;
            while (index < literalCount + distanceCount)
            {
                int symbol = 0;
                if (!inflater.decodeSymbol(codeTable, symbol))
                    return false;
                if (symbol < 16)
                {
                    lengths[index++] = static_cast<uint8_t>(symbol);
                    continue;
                }
                uint8_t repeatValue = 0;
                int repeat = 0;
                if (symbol == 16)
                {
                    if (index == 0)
                        return false;
                    repeatValue = lengths[index - 1];
                    uint32_t extra = 0;
                    if (!inflater.getBits(2, extra))
                        return false;
                    repeat = 3 + static_cast<int>(extra);
                }
                else if (symbol == 17)
                {
                    uint32_t extra = 0;
                    if (!inflater.getBits(3, extra))
                        return false;
                    repeat = 3 + static_cast<int>(extra);
                }
                else
                {
                    uint32_t extra = 0;
                    if (!inflater.getBits(7, extra))
                        return false;
                    repeat = 11 + static_cast<int>(extra);
                }
                if (index + repeat > literalCount + distanceCount)
                    return false;
                while (repeat-- > 0)
                    lengths[index++] = repeatValue;
            }
            if (!Inflater::buildTable(lengthTable, lengths, literalCount))
                return false;
            if (!Inflater::buildTable(distanceTable, lengths + literalCount, distanceCount))
                return false;
        }
        else
        {
            return false; // 保留类型
        }

        if (!inflateBlock(inflater, lengthTable, distanceTable))
            return false;
    }
    return true;
}

namespace
{
// 找 zip 的中央目录，按文件名取出一个条目。
struct ZipEntryInfo
{
    std::string name;
    uint16_t method = 0;
    uint32_t compressedSize = 0;
    uint32_t uncompressedSize = 0;
    uint32_t localHeaderOffset = 0;
};

bool readCentralDirectory(const std::vector<uint8_t> &zip, std::vector<ZipEntryInfo> &entries,
                          std::string &error)
{
    if (zip.size() < 22)
    {
        error = "文件太小，不是 zip";
        return false;
    }
    // EOCD 在末尾，向后找签名（注释最多 65535 字节）
    size_t eocd = std::string::npos;
    const size_t minPos = zip.size() > 65557 ? zip.size() - 65557 : 0;
    for (size_t position = zip.size() - 22 + 1; position-- > minPos;)
    {
        if (zip[position] == 0x50 && zip[position + 1] == 0x4b && zip[position + 2] == 0x05 &&
            zip[position + 3] == 0x06)
        {
            eocd = position;
            break;
        }
    }
    if (eocd == std::string::npos)
    {
        error = "找不到 zip 目录";
        return false;
    }
    const uint16_t count = read16(zip.data() + eocd + 10);
    uint32_t offset = read32(zip.data() + eocd + 16);
    if (offset >= zip.size())
    {
        error = "zip 目录偏移越界";
        return false;
    }
    for (uint16_t index = 0; index < count; ++index)
    {
        if (offset + 46 > zip.size())
            break;
        const uint8_t *entry = zip.data() + offset;
        if (read32(entry) != 0x02014b50)
            break;
        ZipEntryInfo info;
        info.method = read16(entry + 10);
        info.compressedSize = read32(entry + 20);
        info.uncompressedSize = read32(entry + 24);
        const uint16_t nameLength = read16(entry + 28);
        const uint16_t extraLength = read16(entry + 30);
        const uint16_t commentLength = read16(entry + 32);
        info.localHeaderOffset = read32(entry + 42);
        if (offset + 46 + nameLength > zip.size())
            break;
        info.name.assign(reinterpret_cast<const char *>(entry + 46), nameLength);
        entries.push_back(info);
        offset += 46u + nameLength + extraLength + commentLength;
    }
    return !entries.empty();
}

bool extractEntry(const std::vector<uint8_t> &zip, const ZipEntryInfo &info, ZipEntry &out,
                  std::string &error)
{
    if (info.localHeaderOffset + 30 > zip.size())
    {
        error = "条目偏移越界";
        return false;
    }
    const uint8_t *local = zip.data() + info.localHeaderOffset;
    if (read32(local) != 0x04034b50)
    {
        error = "条目头损坏";
        return false;
    }
    const uint16_t nameLength = read16(local + 26);
    const uint16_t extraLength = read16(local + 28);
    const size_t dataStart = info.localHeaderOffset + 30u + nameLength + extraLength;
    if (dataStart + info.compressedSize > zip.size())
    {
        error = "条目数据越界";
        return false;
    }
    out.name = info.name;
    if (info.method == 0)
    {
        out.data.assign(zip.begin() + static_cast<long>(dataStart),
                        zip.begin() + static_cast<long>(dataStart + info.compressedSize));
        return true;
    }
    if (info.method == 8)
    {
        if (!inflateRaw(zip.data() + dataStart, info.compressedSize, out.data))
        {
            error = "解压失败";
            return false;
        }
        return true;
    }
    error = "不支持的压缩方式 " + std::to_string(info.method);
    return false;
}
} // namespace

bool extractCollection(const std::vector<uint8_t> &apkg, ZipEntry &entry, std::string &error)
{
    std::vector<ZipEntryInfo> entries;
    if (!readCentralDirectory(apkg, entries, error))
        return false;
    // 优先未压缩格式（collection.anki21 / anki2），压缩格式见头文件说明。
    const char *preferred[] = {"collection.anki21", "collection.anki2"};
    for (const char *name : preferred)
    {
        for (const auto &info : entries)
        {
            if (info.name != name)
                continue;
            return extractEntry(apkg, info, entry, error);
        }
    }
    for (const auto &info : entries)
    {
        if (info.name == "collection.anki21b" || info.name == "collection.anki2b")
        {
            error = "这是压缩格式的牌组包，请用“导出为旧版 .apkg”再导入";
            return false;
        }
    }
    error = "包里没有 collection 文件";
    return false;
}

namespace
{
// 把一个压缩库（SQLite 文件）的字节落成临时文件，再作为独立库读取。
// 设备上没有 mkstemp 的变体，但 /tmp 与 /userdisk 都可写；
// 主机测试时 /userdisk 不存在，退到 /tmp。
std::string tempDatabasePath()
{
    static const char *candidates[] = {"/userdisk/database/anki-import-temp.db",
                                       "/tmp/anki-import-temp.db"};
    for (const char *candidate : candidates)
    {
        // 目录存在才算可用
        std::string path(candidate);
        const size_t slash = path.rfind('/');
        if (slash == std::string::npos)
            continue;
        const std::string directory = path.substr(0, slash);
        if (access(directory.c_str(), W_OK) == 0)
            return path;
    }
    return std::string();
}

std::string writeTempDatabase(const std::vector<uint8_t> &bytes)
{
    const std::string path = tempDatabasePath();
    if (path.empty())
        return std::string();
    std::FILE *file = std::fopen(path.c_str(), "wb");
    if (!file)
        return std::string();
    std::fwrite(bytes.data(), 1, bytes.size(), file);
    std::fclose(file);
    return path;
}
} // namespace

ImportResult importApkg(const std::vector<uint8_t> &apkg, AnkiModel::AnkiCollection &collection)
{
    ImportResult result;
    ZipEntry entry;
    if (!extractCollection(apkg, entry, result.error))
        return result;

    const std::string path = writeTempDatabase(entry.data);
    if (path.empty())
    {
        result.error = "临时文件写入失败";
        return result;
    }

    // 用独立连接打开导入包，按名字合并进本地库。
    // 注意不能直接用 DATABASE 的批量 API：导入包的 schema 可能缺列，
    // 这里逐列按名字取，缺的补默认值。
    sqlite3 *source = nullptr;
    if (sqlite3_open_v2(path.c_str(), &source, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK)
    {
        result.error = "导入包无法打开";
        if (source)
            sqlite3_close(source);
        std::remove(path.c_str());
        return result;
    }

    const auto queryOne = [&source](const std::string &sql, std::vector<std::string> &row) -> bool
    {
        sqlite3_stmt *statement = nullptr;
        if (sqlite3_prepare_v2(source, sql.c_str(), -1, &statement, nullptr) != SQLITE_OK)
            return false;
        row.clear();
        bool ok = false;
        if (sqlite3_step(statement) == SQLITE_ROW)
        {
            const int count = sqlite3_column_count(statement);
            for (int index = 0; index < count; ++index)
            {
                const unsigned char *text = sqlite3_column_text(statement, index);
                row.push_back(text ? std::string(reinterpret_cast<const char *>(text)) : std::string());
            }
            ok = true;
        }
        sqlite3_finalize(statement);
        return ok;
    };

    std::vector<std::string> col;
    if (!queryOne("SELECT models, decks, dconf FROM col", col) || col.size() < 3)
    {
        result.error = "导入包里没有有效的 col";
        sqlite3_close(source);
        std::remove(path.c_str());
        return result;
    }

    // ── 牌组：按名字合并 ───────────────────────────────────────
    nlohmann::json decks;
    nlohmann::json models;
    nlohmann::json dconf;
    try
    {
        models = nlohmann::json::parse(col[0]);
        decks = nlohmann::json::parse(col[1]);
        dconf = nlohmann::json::parse(col[2]);
    }
    catch (...)
    {
        result.error = "导入包的 col 已损坏";
        sqlite3_close(source);
        std::remove(path.c_str());
        return result;
    }

    // 牌组 id 重映射：避免与本地已有 id 冲突
    std::map<std::string, std::string> deckIdMap;
    if (decks.is_object())
    {
        for (auto it = decks.begin(); it != decks.end(); ++it)
        {
            if (!it.value().is_object())
                continue;
            const std::string name = it.value().value("name", std::string());
            if (name.empty())
                continue;
            AnkiModel::DeckRecord existing;
            if (collection.findDeckByName(name, existing))
            {
                deckIdMap[it.key()] = existing.id;
                continue;
            }
            AnkiModel::DeckRecord record;
            record.id = collection.nextId();
            record.name = name;
            record.mtime = it.value().value("mod", 0LL);
            record.configId = std::to_string(it.value().value("conf", 1));
            collection.saveDeck(record);
            deckIdMap[it.key()] = record.id;
            ++result.decks;
        }
    }

    // ── 牌组配置 ───────────────────────────────────────────────
    if (dconf.is_object())
    {
        for (auto it = dconf.begin(); it != dconf.end(); ++it)
        {
            AnkiModel::DeckConfigRecord config;
            config.id = it.key();
            config.name = it.value().value("name", "Default");
            config.rawJson = it.value().dump();
            collection.saveDeckConfig(config);
        }
    }

    // ── 模型（note type）与标签：直接并入 col ──────────────────
    if (!models.is_object())
        models = nlohmann::json::object();
    const auto models_ = models;
    (void)models_;

    // ── 笔记 ───────────────────────────────────────────────────
    std::map<std::string, std::string> noteIdMap;
    {
        sqlite3_stmt *statement = nullptr;
        if (sqlite3_prepare_v2(source, "SELECT id, guid, mid, mod, tags, flds, sfld, csum, flags, data "
                                       "FROM notes",
                               -1, &statement, nullptr) == SQLITE_OK)
        {
            while (sqlite3_step(statement) == SQLITE_ROW)
            {
                const auto text = [&statement](int index)
                {
                    const unsigned char *value = sqlite3_column_text(statement, index);
                    return value ? std::string(reinterpret_cast<const char *>(value)) : std::string();
                };
                const std::string oldId = text(0);
                const std::string newId = collection.nextId();
                noteIdMap[oldId] = newId;
                collection.insertImportedNote(
                    newId, text(1), text(2), text(4), text(5), text(6), text(7), text(8), text(9));
                ++result.notes;
            }
            sqlite3_finalize(statement);
        }
    }

    // ── 卡片 ───────────────────────────────────────────────────
    {
        sqlite3_stmt *statement = nullptr;
        if (sqlite3_prepare_v2(source, "SELECT id, nid, did, ord, mod, type, queue, due, ivl, factor, "
                                       "reps, lapses, left, odue, odid, flags, data "
                                       "FROM cards",
                               -1, &statement, nullptr) == SQLITE_OK)
        {
            while (sqlite3_step(statement) == SQLITE_ROW)
            {
                const auto text = [&statement](int index)
                {
                    const unsigned char *value = sqlite3_column_text(statement, index);
                    return value ? std::string(reinterpret_cast<const char *>(value)) : std::string();
                };
                const std::string oldNoteId = text(1);
                auto noteIt = noteIdMap.find(oldNoteId);
                if (noteIt == noteIdMap.end())
                    continue;
                std::string deckId = text(2);
                auto deckIt = deckIdMap.find(deckId);
                if (deckIt != deckIdMap.end())
                    deckId = deckIt->second;
                collection.insertImportedCard(
                    collection.nextId(), noteIt->second, deckId, std::atoi(text(3).c_str()),
                    std::atoi(text(5).c_str()), std::atoi(text(6).c_str()), std::atoll(text(7).c_str()),
                    std::atoi(text(8).c_str()), std::atoi(text(9).c_str()), std::atoi(text(10).c_str()),
                    std::atoi(text(11).c_str()), std::atoi(text(12).c_str()), text(16));
                ++result.cards;
            }
            sqlite3_finalize(statement);
        }
    }

    sqlite3_close(source);
    std::remove(path.c_str());

    // 模型与配置整体并入本地的 col（同步时整段上传）。
    // 导入包的 models 是完整的 note type 定义，本地若为空则直接采用。
    if (!models.empty())
        collection.mergeModels(models.dump());
    if (!decks.empty())
        collection.mergeDecksJson(decks.dump());

    return result;
}

ImportResult importApkgFile(const std::string &path, AnkiModel::AnkiCollection &collection)
{
    ImportResult result;
    std::FILE *file = std::fopen(path.c_str(), "rb");
    if (!file)
    {
        result.error = "打不开文件";
        return result;
    }
    std::vector<uint8_t> bytes;
    std::fseek(file, 0, SEEK_END);
    const long size = std::ftell(file);
    std::fseek(file, 0, SEEK_SET);
    if (size > 0)
    {
        bytes.resize(static_cast<size_t>(size));
        if (std::fread(bytes.data(), 1, bytes.size(), file) != bytes.size())
        {
            std::fclose(file);
            result.error = "读取失败";
            return result;
        }
    }
    std::fclose(file);
    return importApkg(bytes, collection);
}

} // namespace AnkiImport
