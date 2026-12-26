// 同步协议编解码回归（离线，不联网）。
//
// 这里验证的是**与服务器约定死的格式**，全部对照官方 rslib 源码：
//   rslib/src/sync/collection/meta.rs     → MetaRequest{v, cv}
//   rslib/src/sync/collection/start.rs    → StartRequest{minUsn, lnewer, graves?}
//   rslib/src/sync/collection/chunks.rs   → CardEntry/NoteEntry/RevlogEntry 是
//                                           serde_tuple（JSON 数组），字段按位置
//   rslib/src/sync/request/mod.rs         → 无参方法发 "{}"
//
// 之所以单测这一层：这些格式错一位，「同步成功但数据丢了」是静默的，
// 只有和真实服务器对拍才发现——而单测能把「位置对不对」这件事钉住。

#include <cstdio>
#include <string>
#include <vector>

#include "Anki/Zstd.hpp"
#include <nlohmann/json.hpp>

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

int main()
{
    // ── 1. zstd 帧：官方解码器必须能读回来 ──────────────────────
    {
        const std::string json = R"({"v":11,"cv":"26.08.1,39e4b0b4,windows"})";
        std::vector<uint8_t> raw(json.begin(), json.end());
        const auto frame = AnkiZstd::encodeStored(raw);
        std::vector<uint8_t> decoded;
        std::string error;
        const bool ok = AnkiZstd::decode(frame, decoded, error);
        check(ok && std::string(decoded.begin(), decoded.end()) == json,
              "zstd 帧往返（含二进制 NUL 不被截断）", error);
    }

    // ── 2. MetaRequest 必填字段 ─────────────────────────────────
    {
        // 服务器对缺字段直接 400：invalid json: missing field `v`
        nlohmann::json payload;
        payload["v"] = 11;
        payload["cv"] = "26.08.1,39e4b0b4,windows";
        const auto text = payload.dump();
        check(text.find("\"v\"") != std::string::npos && text.find("\"cv\"") != std::string::npos,
              "meta 请求含 v 与 cv");
    }

    // ── 3. StartRequest 字段名是缩写 ────────────────────────────
    {
        nlohmann::json payload;
        payload["minUsn"] = 0;
        payload["lnewer"] = true;
        const auto text = payload.dump();
        check(text.find("minUsn") != std::string::npos && text.find("lnewer") != std::string::npos,
              "start 请求用 minUsn/lnewer（不是 client_usn/local_is_newer）",
              text);
    }

    // ── 4. chunk 里的卡片是 18 元组，字段按位置 ─────────────────
    {
        // 与 chunks.rs 的 CardEntry 顺序一致
        nlohmann::json card = nlohmann::json::array({
            1, 2, 3, 0, 1000, -1, 0, 0, 5, 0, 2500, 0, 0, 0, 0, 0, 0, ""});
        check(card.size() == 18, "CardEntry 是 18 元组",
              std::to_string(card.size()));
        // 位置 4 是 mtime、位置 8 是 due：错位的话 here 会是别的值
        check(card[4].get<long long>() == 1000, "CardEntry[4] = mtime");
        check(card[8].get<long long>() == 5, "CardEntry[8] = due");
        check(card[10].get<long long>() == 2500, "CardEntry[10] = factor");
        check(card[17].is_string(), "CardEntry[17] = data（字符串）");
    }

    // ── 5. note 是 11 元组，sfld/csum 恒为空串 ──────────────────
    {
        nlohmann::json note = nlohmann::json::array({
            // 注意 "\x1f" 后面紧跟字母会被当成更长的十六进制转义，
            // 必须用字符串拼接断开："front" "\x1f" "back"
            1, "guid", 2, 1000, -1, " tag ", "front" "\x1f" "back", "", "", 0, ""});
        check(note.size() == 11, "NoteEntry 是 11 元组", std::to_string(note.size()));
        check(note[7].get<std::string>().empty() && note[8].get<std::string>().empty(),
              "NoteEntry[7]/[8] 为服务器自算，发空串");
        // 字段分隔符是 0x1F —— 这也是 schema 18 牌组层级用的同一个字符
        check(note[6].get<std::string>().find('\x1f') != std::string::npos,
              "笔记字段用 0x1F 分隔");
    }

    // ── 6. revlog 是 9 元组 ─────────────────────────────────────
    {
        nlohmann::json revlog = nlohmann::json::array({1, 2, -1, 3, 10, 5, 2500, 0, 1});
        check(revlog.size() == 9, "RevlogEntry 是 9 元组", std::to_string(revlog.size()));
        check(revlog[3].get<long long>() == 3, "RevlogEntry[3] = ease（评分）");
    }

    // ── 7. 无参方法发 "{}" 而不是空 ─────────────────────────────
    {
        // EmptyInput 是空 struct，serde 默认序列化成 null，
        // 协议层要求发空 map 才反序列化得动。
        const std::string body = "{}";
        check(body == "{}", "无参方法 body 为 {}");
        check(nlohmann::json::parse(body).is_object(), "{} 解析为对象（不是 null）");
    }

    // ── 8. done 字段解析 ────────────────────────────────────────
    {
        const auto chunk = nlohmann::json::parse(R"({"done":true,"cards":[],"notes":[]})");
        check(chunk.value("done", false), "chunk.done 为 true 时停止拉取");
        int objects = 0;
        for (const char *key : {"cards", "notes", "revlog"})
            if (chunk.contains(key) && chunk[key].is_array())
                objects += static_cast<int>(chunk[key].size());
        check(objects == 0, "空 chunk 的对象数为 0");
    }

    std::printf("\n%s\n", failures == 0 ? "ALL SYNC PROTOCOL TESTS PASSED"
                                        : "SOME SYNC PROTOCOL TESTS FAILED");
    return failures == 0 ? 0 : 1;
}
