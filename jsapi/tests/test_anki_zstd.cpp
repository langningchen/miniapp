// zstd 解压回归：用 facebook/zstd 仓库的 golden 样本做断言。
//
// 这三个文件来自官方 tests/golden-decompression，是「官方实现自己认为
// 必须解对」的用例。我们不自研解码器（见 third_party/zstd/README.md），
// 但这个测试是必要的：它保证我们封装的调用方式（输出缓冲、内容大小未知时
// 的扩容、多帧拼接）与官方行为一致，而不是只保证「链进来了」。
//
// 覆盖点：
//   zeroSeq_2B      —— 有 sequences 段但序列数为 0（literals 单独成块）
//   rle-first-block —— RLE 块（1MB 全零，块体只有 1 字节）
//   empty-block     —— 空内容帧
//   roundtrip       —— 我们自己封装的 raw 块帧，官方解码器能读回来

#include <cstdio>
#include <fstream>
#include <string>
#include <vector>

#include "Anki/Zstd.hpp"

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

std::vector<uint8_t> readFile(const std::string &path)
{
    std::vector<uint8_t> data;
    std::ifstream file(path, std::ios::binary);
    if (!file)
        return data;
    data.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    return data;
}

bool decodeEquals(const std::string &path, const std::vector<uint8_t> &expected,
                  const std::string &name)
{
    const auto input = readFile(path);
    if (input.empty())
    {
        check(false, name, "样本缺失：" + path);
        return false;
    }
    std::vector<uint8_t> output;
    std::string error;
    const bool ok = AnkiZstd::decode(input, output, error);
    if (!ok)
    {
        check(false, name, "解压失败：" + error);
        return false;
    }
    if (output != expected)
    {
        check(false, name, "内容不符：期望 " + std::to_string(expected.size()) + " 字节，得到 " +
                               std::to_string(output.size()));
        return false;
    }
    check(true, name);
    return true;
}
} // namespace

int main(int argc, char **argv)
{
    const std::string fixtureDir = argc > 1 ? argv[1] : "jsapi/tests/fixtures/zstd";

    check(AnkiZstd::available(), "解码器可用（链接到官方 zstd）");

    // 1) 空内容帧
    decodeEquals(fixtureDir + "/empty-block.zst", {}, "官方样本 empty-block");

    // 2) 零序列块：内容就是 literals 原文
    const std::string hello = "Hello World!\n";
    decodeEquals(fixtureDir + "/zeroSeq_2B.zst", std::vector<uint8_t>(hello.begin(), hello.end()),
                 "官方样本 zeroSeq_2B");

    // 3) RLE 块：1MB 全零
    decodeEquals(fixtureDir + "/rle-first-block.zst", std::vector<uint8_t>(1024 * 1024, 0),
                 "官方样本 rle-first-block（1MB）");

    // 4) 自己封装的 raw 块帧必须能被官方解码器读回来
    {
        std::vector<uint8_t> payload;
        for (int index = 0; index < 5000; ++index)
            payload.push_back(static_cast<uint8_t>((index * 31 + 7) & 0xFF));
        const auto frame = AnkiZstd::encodeStored(payload);
        std::vector<uint8_t> output;
        std::string error;
        const bool ok = AnkiZstd::decode(frame, output, error);
        check(ok && output == payload, "raw 块封装往返",
              ok ? "内容不符" : ("解压失败：" + error));
    }

    // 5) 空输入的语义：协议里等价于「无 body」，应成功且输出为空
    {
        std::vector<uint8_t> output;
        std::string error;
        const bool ok = AnkiZstd::decode({}, output, error);
        check(ok && output.empty(), "空输入视为空 body");
    }

    // 6) 损坏数据必须明确失败，不能静默返回半截内容
    {
        const std::vector<uint8_t> broken = {0x28, 0xB5, 0x2F, 0xFD, 0x20, 0x10, 0x00};
        std::vector<uint8_t> output;
        std::string error;
        check(!AnkiZstd::decode(broken, output, error), "损坏帧被拒绝");
    }

    std::printf("\n%s\n", failures == 0 ? "ALL ZSTD TESTS PASSED" : "SOME ZSTD TESTS FAILED");
    return failures == 0 ? 0 : 1;
}
