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

#include "Zstd.hpp"

#include <algorithm>
#include <cstring>

// 官方解码器（third_party/zstd，v1.5.7）
#include <zstd.h>

namespace AnkiZstd
{
namespace
{
// 解压后大小的上限。AnkiWeb 承诺 sync payload 不超过 100MB 压缩前，
// 这里再留 3 倍余量，防止恶意帧头让我们试图申请巨额内存。
constexpr size_t MAX_DECODED_BYTES = 300u * 1024u * 1024u;
// 单次扩容的初始猜测，避免小响应也被迫两次分配。
constexpr size_t INITIAL_GUESS = 64u * 1024u;
} // namespace

bool available() { return true; }

bool decode(const std::vector<uint8_t> &input, std::vector<uint8_t> &output, std::string &error)
{
    output.clear();
    error.clear();
    if (input.empty())
    {
        // 空输入在协议里等价于「无 body」：不算错误，直接返回空。
        return true;
    }

    // 1) 帧头里可能带 content size，有的话一次分配就够。
    const unsigned long long declaredSize = ZSTD_getFrameContentSize(input.data(), input.size());
    if (declaredSize != ZSTD_CONTENTSIZE_ERROR && declaredSize != ZSTD_CONTENTSIZE_UNKNOWN)
    {
        if (declaredSize > MAX_DECODED_BYTES)
        {
            error = "解压后体积过大：" + std::to_string(declaredSize) + " 字节";
            return false;
        }
        output.resize(static_cast<size_t>(declaredSize));
        const size_t written = ZSTD_decompress(output.data(), output.size(), input.data(), input.size());
        if (ZSTD_isError(written))
        {
            error = std::string("zstd 解压失败：") + ZSTD_getErrorName(written);
            output.clear();
            return false;
        }
        output.resize(written);
        return true;
    }

    // 2) 没有 content size（服务端的流式编码常见）：按块增长重试。
    //    ZSTD_decompress 一次只能处理完整帧并需要足够大的输出缓冲，
    //    所以这里用「分配 → 失败则翻倍」的朴素策略，通常一次到两次就够。
    size_t capacity = std::max(INITIAL_GUESS, input.size() * 4);
    while (capacity <= MAX_DECODED_BYTES)
    {
        output.resize(capacity);
        const size_t written = ZSTD_decompress(output.data(), output.size(), input.data(), input.size());
        if (!ZSTD_isError(written))
        {
            output.resize(written);
            return true;
        }
        const ZSTD_ErrorCode code = ZSTD_getErrorCode(written);
        if (code != ZSTD_error_dstSize_tooSmall)
        {
            error = std::string("zstd 解压失败：") + ZSTD_getErrorName(written);
            output.clear();
            return false;
        }
        capacity *= 2;
    }
    error = "解压后体积超过上限";
    output.clear();
    return false;
}

std::vector<uint8_t> encodeStored(const std::vector<uint8_t> &input)
{
    // 帧头：magic + 描述字节（singleSegment=1、FCS 标志按大小选）+ 内容大小
    std::vector<uint8_t> frame;
    frame.push_back(0x28);
    frame.push_back(0xB5);
    frame.push_back(0x2F);
    frame.push_back(0xFD);
    // 描述字节：bit7-6 = FCS 标志，bit5 = singleSegment，bit2 = 校验，bit1-0 = 字典 id
    frame.push_back(0x20);

    // FCS 字段长度由标志决定：0 → 1 字节，1 → 2 字节，2 → 4，3 → 8。
    // 单段帧必须写 FCS，否则解码器无法知道窗口大小而报 corruption。
    const uint64_t size = input.size();
    if (size <= 0xFF)
        frame.push_back(static_cast<uint8_t>(size));
    else if (size <= 0xFFFF)
    {
        // fcsID=1 时官方解码器读 16 位后 **再加 256**（见 zstd_decompress.c
        // 的 frameContentSize = MEM_readLE16(ip+pos)+256），所以这里要减掉。
        // 少了这 256，解码器会按错误的窗口大小处理而报 corruption。
        frame[4] = static_cast<uint8_t>(0x20 | (0x01 << 6));
        const uint64_t stored = size - 256;
        frame.push_back(static_cast<uint8_t>(stored & 0xFF));
        frame.push_back(static_cast<uint8_t>((stored >> 8) & 0xFF));
    }
    else if (size <= 0xFFFFFFFFull)
    {
        frame[4] = static_cast<uint8_t>(0x20 | (0x02 << 6));
        for (int byte = 0; byte < 4; ++byte)
            frame.push_back(static_cast<uint8_t>((size >> (8 * byte)) & 0xFF));
    }
    else
    {
        frame[4] = static_cast<uint8_t>(0x20 | (0x03 << 6));
        for (int byte = 0; byte < 8; ++byte)
            frame.push_back(static_cast<uint8_t>((size >> (8 * byte)) & 0xFF));
    }

    // 每个 raw 块最大 128KB（块大小字段 21 位）
    size_t offset = 0;
    do
    {
        const size_t chunk = std::min<size_t>(input.size() - offset, 128 * 1024);
        const bool last = offset + chunk >= input.size();
        const uint32_t header = static_cast<uint32_t>(chunk) << 3 | (last ? 1u : 0u);
        frame.push_back(static_cast<uint8_t>(header & 0xFF));
        frame.push_back(static_cast<uint8_t>((header >> 8) & 0xFF));
        frame.push_back(static_cast<uint8_t>((header >> 16) & 0xFF));
        frame.insert(frame.end(), input.begin() + static_cast<long>(offset),
                     input.begin() + static_cast<long>(offset + chunk));
        offset += chunk;
    } while (offset < input.size());
    return frame;
}

} // namespace AnkiZstd
