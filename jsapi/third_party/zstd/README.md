# zstd（仅解压部分）

来自 [facebook/zstd](https://github.com/facebook/zstd) v1.5.7 的 `lib/common` 与
`lib/decompress` 子集，**未做任何修改**。

## 为什么内置源码而不是手写

AnkiWeb 的同步协议（sync 版本 11 起）请求体与响应体都是 zstd。设备上没有
libzstd，而正确性又不能靠“仿写看着对”来保证——FSE 的 threshold 联动或
Huffman 反向位流错一位就是整段乱码。这里直接编译官方实现：实测只在
`.so` 里增加 71KB（strip 后），换来的是官方代码的正确性。

## 编译选项

- `ZSTD_DISABLE_ASM`：不使用 AMD64 汇编，ARMv7 上也不需要
- `ZSTD_LEGACY_SUPPORT=0`：不编译旧格式兼容层
- 只保留解压路径，压缩由项目其它地方处理（上传请求体用 raw 块封装）

## 许可

BSD-3-Clause，见 `LICENSE`。与本项目的 GPL-3.0-or-later 兼容。
