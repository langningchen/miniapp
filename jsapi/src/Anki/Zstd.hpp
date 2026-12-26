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

// zstd 解压封装。
//
// 实现来自第三方的官方参考实现（third_party/zstd，v1.5.7，BSD-3-Clause），
// 这里只做薄封装：
//   - 解压：一次调用 ZSTD_decompress，自动处理「不知道解压后大小」的情况
//     （服务端的 Content-Length 是压缩后大小，解压后大小要靠帧头里的
//     content size 或步步扩容）。
//   - 封装：上传的请求体很小，用 raw 块塞进一个合法 zstd 帧，
//     让服务端能按正常路径解，不必为了省几 KB 引入压缩器的复杂度。
//
// 为什么不自研解码器：FSE 的 threshold/remaining 联动、Huffman 的反向位流
// 对齐错一位就是整段乱码，且没有真实账号无法验证。官方实现只增加 71KB。

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace AnkiZstd
{
// 解压一个 zstd 数据流（支持多帧拼接）。失败时 error 给出原因。
bool decode(const std::vector<uint8_t> &input, std::vector<uint8_t> &output,
            std::string &error);

// 用 raw 块把数据封装成一个合法的 zstd 帧（不压缩）。
std::vector<uint8_t> encodeStored(const std::vector<uint8_t> &input);

// 查询点：解压实现是否可用（单测据此跳过而不是假装通过）。
bool available();

} // namespace AnkiZstd
