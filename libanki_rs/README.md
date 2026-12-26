# libanki_rs — miniapp 的可重建 Anki 原生内核

本目录把 miniapp 里通过 `dlopen("/userdisk/libanki.so")` 动态加载的旧 Anki 原生库，
替换为一个**源码可维护、可重新编译**的 Rust 工程：

- 直接依赖官方 Anki 的 Rust 后端（`anki` / `anki_proto` crate）；
- 用 C ABI 导出 `jsapi/src/Anki/JSAnki.cpp` 正在使用的全部 `anki_*` 符号；
- 保持旧桥接的 JSON 约定：返回字符串、调用者用 `anki_free_string` 释放；
- 额外预留了牌组折叠、unbury、filtered deck 重构/清空等接口（见下文）。

当前已成功产出 armv7 的 `libanki-armv7.so`，并在宿主机上用设备数据库副本跑通完整
smoke test。**没有**推送到设备，也没有改动 `jsapi/src/Anki/JSAnki.cpp` 或其它目录。

---

## 1. 依赖方案与理由

```toml
anki_core = { package = "anki", git = "https://github.com/ankitects/anki.git",
              rev = "d0d3522d3a27abab0b35cc192a90a85033fdc474", features = ["rustls"] }
anki_proto = { git = "https://github.com/ankitects/anki.git",
               rev = "d0d3522d3a27abab0b35cc192a90a85033fdc474" }
```

选择**固定 commit 的 git 依赖 + 提交 `Cargo.lock`**：

- 源码量小，不需要把整份 Anki 仓库（含 ftl、子模块、测试数据）拷进 miniapp；
- `rev` 明确钉死后端版本，`Cargo.lock` 钉死所有间接依赖，重新编译可复现；
- 后续升级 Anki 只需改 `rev`、更新 `Cargo.lock`，再按第 8 节核对 RPC 编号；
- 没有采用 vendoring/本地 patch，是因为目前全部需求都能通过官方公开的
  `Backend*Service` trait 和 `Backend::run_service_method` 完成，无需改 Anki 源码。

> 依赖名改成 `anki_core` 是为了让本 crate 的 `cdylib` 仍输出历史文件名
> `libanki.so`（`[lib] name = "anki"`）。

旧库反汇编显示，历史实现是把 `rslib/src/bridge/*.rs` 直接塞进 Anki 源码树里编译的
（因此可以访问 `Collection` 的内部方法）。现在改为独立 crate 后，所有调用都走官方
后端公开的 RPC/服务入口，行为保持兼容。

---

## 2. 目录结构

| 路径 | 作用 |
|---|---|
| `Cargo.toml` / `Cargo.lock` | 固定 Anki commit 与依赖版本 |
| `src/lib.rs` | 全局后端状态、生命周期、全部 `#[no_mangle] extern "C"` 导出、JSON 封装 |
| `src/rpc.rs` | 官方后端 RPC 封装、服务/方法编号、错误文本映射 |
| `src/cards.rs` | 卡片渲染与 JSON 字段、FSRS retrievability、牌组树展平 |
| `tools/build.sh` | 宿主机 / armv7 (glibc) / y09 (uClibc) 构建脚本 |
| `tools/fetch_protoc.sh` | 下载构建期需要的 host `protoc`（Anki proto 构建依赖） |
| `tools/smoke_test.py` | 用 ctypes 对 `libanki.so` 做 ABI 冒烟测试（宿主机） |
| `tools/y09_dlopen_test.c` | 设备 2 上的 uClibc dlopen / dlsym / 建库测试小程序（见 7.3） |
| `.cargo/config.toml` | armv7 (glibc / uClibc) 默认链接器（`tools/build.sh` 也会显式传 env） |
| `libanki-armv7.so` | 已构建的 armv7 glibc 产物（设备 1，见第 7 节） |
| `libanki-y09.so` | 已构建的 armv7 uClibc 产物（设备 2 / Y09，见 7.3） |

---

## 3. 构建前提

- Rust 1.98+，已安装 `armv7-unknown-linux-gnueabihf` target。
- 交叉工具链：`../jsapi/toolchains/arm-unknown-linux-gnueabihf/bin/arm-unknown-linux-gnueabihf-gcc`
  （crosstool-NG gcc 9.5.0，hard-float）。可用 `ARM_TOOLCHAIN_DIR` 覆盖。
- **Y09（uClibc）额外前提**：`nightly` 工具链 + `rust-src` 组件（tier-3 target
  `armv7-unknown-linux-uclibceabihf` 没有预编译 std，需要 `-Z build-std`），以及
  Bootlin 工具链 `/home/langningchen/toolchains/armv7-eabihf--uclibc--stable-2021.05-1`
  （gcc 9.4.0 / uClibc-ng 1.0.38，前缀 `arm-buildroot-linux-uclibcgnueabihf-`）。
  可用 `UCLIBC_TOOLCHAIN_DIR` 覆盖。设备 2 实际运行 uClibc-ng 1.0.43（内核 5.10.160），
  1.0.38 编译的库可正常加载运行。
- 构建宿主机需要 `protoc`（Anki 的 `anki_proto` build script 调用）。
  没有系统 protoc 时 `tools/build.sh` 会自动调用 `tools/fetch_protoc.sh` 下载
  protoc 25.3 到 `.tools/protoc`；也可手动指定 `PROTOC=/path/to/protoc`。
- 需要网络做首次 `cargo fetch`（会拉取固定 commit 的 Anki 仓库及 crates.io 依赖）；
  之后可离线构建。

---

## 4. 构建与测试命令（实际执行）

```bash
cd /home/langningchen/projects/miniapp/libanki_rs

# 宿主机语法/类型检查（实际耗时约 18s；零告警）
PROTOC=/tmp/protoc/bin/protoc cargo check

# 宿主机构建
./tools/build.sh host          # -> target/release/libanki.so

# armv7 交叉构建（实际耗时约 2m14s；产出 libanki-armv7.so）
./tools/build.sh armv7
# 等价手工命令（在 libanki_rs 目录）：
# CC_armv7_unknown_linux_gnueabihf=../jsapi/toolchains/.../bin/arm-unknown-linux-gnueabihf-gcc \
# AR_armv7_unknown_linux_gnueabihf=../jsapi/toolchains/.../bin/arm-unknown-linux-gnueabihf-ar \
# CARGO_TARGET_ARMV7_UNKNOWN_LINUX_GNUEABIHF_LINKER=../jsapi/toolchains/.../bin/arm-unknown-linux-gnueabihf-gcc \
# PROTOC=/tmp/protoc/bin/protoc cargo build --release --target armv7-unknown-linux-gnueabihf

# Y09 / 设备 2：uClibc 交叉构建（首次含 std+依赖约 7m30s，增量约 1min；产出 libanki-y09.so）
./tools/build.sh y09
# 等价底层命令（在 libanki_rs 目录）：
#   U=/home/langningchen/toolchains/armv7-eabihf--uclibc--stable-2021.05-1
#   CC_armv7_unknown_linux_uclibceabihf=$U/bin/arm-buildroot-linux-uclibcgnueabihf-gcc \
#   AR_armv7_unknown_linux_uclibceabihf=$U/bin/arm-buildroot-linux-uclibcgnueabihf-ar \
#   CARGO_TARGET_ARMV7_UNKNOWN_LINUX_UCLIBCEABIHF_LINKER=$U/bin/arm-buildroot-linux-uclibcgnueabihf-gcc \
#   CARGO_PROFILE_RELEASE_PANIC=abort \
#   DESCRIPTORS_BIN=$PWD/target/anki_descriptors-y09.bin \
#   PROTOC=$PWD/.tools/protoc/bin/protoc \
#   cargo +nightly build --release --target armv7-unknown-linux-uclibceabihf \
#     -Z build-std=std,panic_abort

# 宿主机 ABI 冒烟测试（使用设备数据库副本，不会碰设备）
python3 tools/smoke_test.py --lib target/release/libanki.so --db /tmp/anki_cur.db
# 也可以用空目录验证“新建 collection”：
python3 tools/smoke_test.py --lib target/release/libanki.so
```

`tools/build.sh` 的 `host` 模式是 **release** 构建；首次编译依赖较久，增量构建很快。
`smoke_test.py` 默认读取 `target/release/libanki.so`，如只做过 `cargo build`（debug）
可加 `--lib target/debug/libanki.so`。

---

## 5. 已导出的 C ABI 与 JSON 约定

所有函数都返回 Rust 分配的 UTF-8 JSON 字符串（调用方用 `anki_free_string` 释放），
统一信封：

- 成功：`{"ok":true}` 或 `{"ok":true,"data":...}`
- 失败：`{"ok":false,"error":"..."}`

这正对应 `JSAnki.cpp` 里 `callBackend()` 的解析（`response.value("ok")`，取 `data`，
失败取 `error` 后走 `friendlyError()`）。

### 5.1 原有 17 个符号（JSAnki 现在就会 dlsym 这些）

| # | C 符号 | 参数 | 成功时的 `data` | 官方后端映射 |
|---|---|---|---|---|
| 1 | `anki_init` | `(const char *collection_path, const char *lang)` | 无（`{"ok":true}`） | 编码 `BackendInit{preferred_langs, locale_folder_path:"", server:false}` -> `anki::backend::init_backend`；再调 `BackendCollectionService::open_collection` |
| 2 | `anki_get_decks` | `()` | 扁平牌组数组，字段 `id,name,depth,collapsed,filtered,newCount,learnCount,reviewCount,newCountUncapped,reviewCountUncapped` | `DecksService::DeckTree`（`now` 非 0 以带计数）后遍历 `children`，跳过虚拟根 |
| 3 | `anki_get_due_cards` | `(long long deck_id)` | 卡片数组（字段见 5.2；附带队列计数） | `DecksService::SetCurrentDeck` + `SchedulerService::GetQueuedCards{fetch_limit:u32::MAX}`；每张卡调 `CardRenderingService::RenderExistingCard` |
| 4 | `anki_get_due_counts` | `(long long deck_id)` | `{"new":N,"learn":N,"review":N}` | `SetCurrentDeck` + `GetQueuedCards{fetch_limit:0}`（只要计数） |
| 5 | `anki_get_next_card` | `(long long deck_id)` | 卡片对象；队列空时 `null` | `SetCurrentDeck` + `GetQueuedCards{fetch_limit:1}` + 渲染 |
| 6 | `anki_get_card` | `(long long card_id)` | 卡片对象（不含队列计数） | `CardsService::GetCard` + `RenderExistingCard` |
| 7 | `anki_answer_card` | `(long long card_id, unsigned char ease)` | `{"card_id":N,"next_ivl_days":N,"next_text":"...","retrievability":f(可选)}` | `GetSchedulingStates` + `DescribeNextStates` + `AnswerCard` |
| 8 | `anki_suspend_card` | `(long long card_id)` | 无 | `SchedulerService::BuryOrSuspendCardsRequest{mode:SUSPEND}` |
| 9 | `anki_bury_card` | `(long long card_id)` | 无 | `BuryOrSuspendCardsRequest{mode:BURY_USER}`（用户埋藏） |
| 10 | `anki_undo_answer` | `()` | 无；空撤销栈返回 `{"ok":false,"error":"UndoEmpty"}` | `CollectionService::Undo`（`method 8`） |
| 11 | `anki_sync_login` | `(const char *url, const char *email, const char *password)` | `{"hkey":"...","endpoint":"..."}` | `BackendSyncService::SyncLogin{username:email, password, endpoint:url}` |
| 12 | `anki_sync_normal` | `(const char *hkey, const char *endpoint)` | 无 | `BackendSyncService::SyncCollection{sync_media:false}` |
| 13 | `anki_sync_full` | `(const char *hkey, const char *endpoint)` | 无 | `BackendSyncService::FullUploadOrDownload{upload:false}`（全量下载） |
| 14 | `anki_sync_upload` | `(const char *hkey, const char *endpoint)` | 无 | `BackendSyncService::FullUploadOrDownload{upload:true}`（全量上传） |
| 15 | `anki_debug_state` | `()` | `{"days_elapsed":N,"current_deck_name":"..."(可选)}` | `SchedulerService::SchedTimingToday` + `GetCurrentDeck` |
| 16 | `anki_free_string` | `(char *)` | `void` | `CString::from_raw`；null 安全 |
| 17 | `anki_destroy` | `()` | `int`（返回 0） | `BackendCollectionService::CloseCollection` 后释放 `Backend` |

### 5.2 卡片 JSON 字段（对齐 `JSAnki.cpp` 的 `cardFromJson`）

```json
{
  "id": 1688820938446,
  "ctype": 1,
  "deck_name": "父牌组::子牌组",
  "deck_id": 1781518867938,
  "question": "<渲染后的正面 HTML>",
  "answer": "<渲染后的背面 HTML>",
  "css": "<卡片/笔记类型 CSS>",
  "reps": 3,
  "lapses": 0,
  "ivl": 1,
  "due": 188,
  "queue": 1,
  "new_count": 0,
  "learning_count": 127,
  "review_count": 0
}
```

- `ctype`：0 新卡 / 1 学习 / 2 复习 / 3 重学；前端映射为 `cardType`。
- `ivl`：卡片 interval（天）；`due`、`queue` 来自官方 `Card` proto。
- `question` / `answer`：按官方 `RenderCardResponse` 的节点顺序拼接
  `Text` 与 `Replacement.current_text`（与 Anki browser/CSV 的
  `rendered_nodes_to_str` 一致）。
- `css`：`RenderCardResponse.css`。
- `new_count` / `learning_count` / `review_count`：仅在带队列的接口
  （`get_due_cards` / `get_next_card`）里出现，是当前牌组的队列计数；前端
  `refreshCounts()` 在 `getDueCount` 失败时用它兜底。
- `deck_name` 优先用队列条目的 `SchedulingContext.deck_name`（已经是 `::` 分隔的
  人类可读名）；否则调 `DecksService::GetDeck` 并缓存。

### 5.3 额外预留的符号（现有 JSAnki 尚未加载）

按新需求增加，签名均为 `char *(long long ...)`（折叠写入额外带一个 `int`），
返回同样的 JSON 信封；现有 JSAnki 的 `loadSymbol` 列表不变，因此不会影响旧调用。

| 符号 | 参数 | `data` | 官方后端映射 |
|---|---|---|---|
| `anki_unbury_card` | `(long long card_id)` | 无 | `SchedulerService::RestoreBuriedAndSuspendedCards(CardIds{cids:[card_id]})`（method 12） |
| `anki_unbury_deck` | `(long long deck_id)` | 无 | `SchedulerService::UnburyDeck(UnburyDeckRequest{deck_id, mode:ALL})`（method 13） |
| `anki_rebuild_filtered_deck` | `(long long deck_id)` | `{"count":N}` | `SchedulerService::RebuildFilteredDeck(DeckId)`（method 16） |
| `anki_empty_filtered_deck` | `(long long deck_id)` | 无 | `SchedulerService::EmptyFilteredDeck(DeckId)`（method 15） |
| `anki_set_deck_collapsed` | `(long long deck_id, int collapsed)` | 无 | `DecksService::SetDeckCollapsed{scope:REVIEWER}`（method 11） |
| `anki_get_deck_collapsed` | `(long long deck_id)` | `{"deck_id":N,"collapsed":true/false}` | `DecksService::DeckTree` 后按 `deck_id` 查找节点 |

说明：

- 官方没有“只 unbury 某一张卡”的独立 RPC；`RestoreBuriedAndSuspendedCards` 会同时
  恢复 buried 与 suspended 的卡，因此 `anki_unbury_card` 对已暂停的卡也有
  unsuspend 效果（已在 smoke test 中验证）。
- `anki_unbury_deck` 只做 unbury（mode ALL = sched + user buried），不会动 suspended；
  如需同时解除暂停，需要后续加基于 `RestoreBuriedAndSuspendedCards` 的批量接口。
- `anki_get_decks` 已经为每个节点返回 `collapsed`，如果前端只需要展示折叠状态，
  可以不用新增 `anki_get_deck_collapsed`。
- `anki_empty_filtered_deck` / `anki_rebuild_filtered_deck` 传入普通牌组会得到
  官方 `FilteredDeckError`（`{"ok":false,"error":"FilteredDeckError: ..."}`），不会崩溃。

要真正从 JS 使用这些新函数，还需要在 `jsapi/src/Anki/JSAnki.cpp` 中补充
`loadSymbol` 和 JS 方法（本次任务按要求未改该文件）。

---

## 6. 关键实现说明

### 6.1 后端生命周期与并发

- 进程内全局 `Mutex<BridgeState>` 持有 `Option<Backend>`、当前牌组 id、牌组名缓存；
  所有导出函数串行执行，和 JSAnki 自己的递归互斥锁一致。
- `anki_init` 用 `preferred_langs = [lang, "en"]`（lang 为空时用 `zh-CN`）调用
  `init_backend`。locale 用 `I18n` 嵌入的翻译；`next_text` 等会随语言本地化。
- `anki_init` 重复调用会先关闭旧后端；失败返回
  `{"ok":false,"error":"open collection failed: ..."}`。
- media 路径不是 miniapp 需求，但为了后端内部状态完整，按移动端惯例派生为
  `<collection 同目录>/collection.media` 与 `collection.media.db2`。
  **当前 sync 固定 `sync_media:false`**，不会触碰这些路径。
- 所有 `extern "C"` 入口都用 `catch_unwind` 包住，panic 转成
  `{"ok":false,"error":"panic in libanki bridge: ..."}`，绝不跨 C ABI unwind；
  `Mutex` 投毒后会自动恢复。

### 6.2 `anki_answer_card` 的语义

- `ease` 只接受 1..4，分别对应官方 `CardAnswer.Rating` 的
  AGAIN / HARD / GOOD / EASY；其它值返回 `InvalidInput` 风格错误。
- 旧桥接要求先调 `get_next_card`，因为它用 `CARD_CACHE` 里缓存的调度状态拼
  `CardAnswer`；新实现直接调 `SchedulerService::GetSchedulingStates(card_id)`，
  因此不依赖队列预热，也不会出现旧实现“card state not cached”的错误。
- 在提交答案**之前**先算好：
  - `next_text`：`DescribeNextStates` 返回的四个按钮文案中的对应项
    （例如中文 `\u206830\u2069 分`）；
  - `next_ivl_days`：所选新状态的间隔（学习步骤按秒 / 86400；复习卡取
    `scheduled_days`）；
  - `retrievability`：用卡片当前的 FSRS `memory_state`、`last_review_time`、
    `decay`，通过 `fsrs::current_retrievability` 计算；没有 FSRS 状态时省略该字段。
  这样提交答案成功之后不会再有可失败的步骤导致“客户端报错但已扣卡”。
- `reps` / `lapses` / `ivl` 等由后端落库，下一次 `get_card` 即可读到。

### 6.3 错误文本兼容

JSAnki 的 `friendlyError()` 依赖这些子串：

| 触发 | 返回的 `error` |
|---|---|
| 撤销栈为空 | `UndoEmpty`（精确） |
| FSRS 参数非法 | `FsrsParamsInvalid`（精确） |
| 打开 collection 失败 | `open collection failed: ...` |
| hkey 为空时同步 | `not logged in` |
| 网络错误 | `NetworkError: <本地化消息>` |
| 数据库错误 | `DbError: <本地化消息>` |
| 协议/编解码错误 | `ProtoError: ...` |
| 其它输入错误 | `InvalidInput: <本地化消息>` |
| 其它后端错误 | `<Kind>: <消息>` |
| 同步 trait 直接返回的 `AnkiError` | `format!("{:?}", err)`（保留 `NetworkError`/`SyncError` 等变体名；UndoEmpty/FsrsParamsInvalid 单独映射） |

**FsrsParamsInvalid 的识别**：`run_service_method` 只返回编码后的 `BackendError`，其中
`AnkiError::FsrsParamsInvalid` 被官方归为 `INVALID_INPUT`（丢失变体信息）。新实现在
`INVALID_INPUT` 时，把 `BackendError.message` 与同一个 `Backend` 的
`i18n().deck_config_invalid_parameters()` 做等值比较，命中即返回精确的
`FsrsParamsInvalid`。这样不依赖英文/中文具体文案，也保留了 JSAnki 的自动修复逻辑
（backend 报这个错时 JSAnki 会归一化 `deck_config` 再重试）。测试中 `/tmp/anki_base.db`
（未经 JSAnki 归一化）确实复现并正确返回了该错误；`/tmp/anki_cur.db`（设备当前库）
则正常通过。

### 6.4 当前牌组

`get_due_* / get_next_card` 需要“当前牌组”才能让官方队列生效。实现里
`ensure_current_deck()` 会在 `current_deck != 目标` 时调用一次
`DecksService::SetCurrentDeck`，并记录结果；`get_due_counts` 连续查询很多牌组时
仍会切换当前牌组（和旧桥接一致，会写入 config），`sync_*` 后会清空缓存以便重新取。
注意：`SetCurrentDeck` 在官方实现里走 `transact`，会进入 undo 栈；因此像旧库一样，
“只浏览牌组列表后立刻撤销”可能撤销的是切牌组操作，而不是答题。正常“答题→撤销”
不受影响（smoke test 已验证）。

### 6.5 队列与性能

- `anki_get_due_cards` 按旧桥接行为取**整条队列**（`u32::MAX`）并为每张卡渲染
  HTML；队列很大时会慢且占内存。JSAnki 前端当前只用 `getDueCards(deckId, 1)`，
  但 C ABI 没有 limit 参数（JSAnki 是拿到整表后再截断）。后续若要优化，需要在
  C++/JS 侧增加带 limit 的新接口或改后端返回策略。
- 每张卡都调一次 `RenderExistingCard`（和旧实现一致）；没有做批量渲染合并。
- 牌组名、最近牌组选择在进程内有缓存；`sync_*` / `init` / `destroy` 时清空。

---

## 7. 构建产物与检查结果（实际测量）

### 7.1 armv7 产物

```
libanki_rs/libanki-armv7.so
size: 36,878,816 bytes (un-stripped, release)
md5:  3943a3f9b96e56a84f60b61fa803371b
file: ELF 32-bit LSB shared object, ARM, EABI5 version 1 (SYSV),
      dynamically linked, not stripped
```

- 动态依赖（`readelf -d`）：`libgcc_s.so.1`、`librt.so.1`、`libpthread.so.0`、
  `libm.so.6`、`libdl.so.2`、`libc.so.6`、`ld-linux-armhf.so.3`。
- 最高 GLIBC 符号版本：`GLIBC_2.18`（与旧 `/tmp/libanki.so` 相同）。
- ELF 属性：ARMv7 hard-float，VFPv4 + NEON。已用只读命令确认设备
  `/proc/cpuinfo` 含 `neon vfpv3 vfpv4 idiva`，与现有 `libjsapi` 使用的
  neon-vfpv4 工具链一致。
- 动态导出符号（`nm -D --defined-only`）共 23 个 `anki_*`，其中 17 个原有符号全部
  存在，6 个为新增：

```
anki_answer_card      anki_bury_card        anki_debug_state
anki_destroy          anki_empty_filtered_deck  anki_free_string
anki_get_card         anki_get_deck_collapsed    anki_get_decks
anki_get_due_cards    anki_get_due_counts         anki_get_next_card
anki_init             anki_rebuild_filtered_deck anki_set_deck_collapsed
anki_suspend_card     anki_sync_full               anki_sync_login
anki_sync_normal      anki_sync_upload            anki_unbury_card
anki_unbury_deck      anki_undo_answer
```

- 已用脚本核对 17 个原符号无一缺失；`nm -D --undefined-only` 的 166 个未定义项全部是
  glibc/libgcc 标准运行库符号（无内部符号泄漏）。
- 可选瘦身：`arm-unknown-linux-gnueabihf-strip --strip-unneeded` 后为
  31,238,996 bytes，23 个导出符号保持不变（未覆盖 `libanki-armv7.so`，保留未 strip
  版本便于符号检查）。

> 体积比旧库（12,453,540 bytes）大，主要来自 `anki_i18n` 把官方
> `ftl/core-repo` 里的**全部语言**翻译都编译进 `.rodata`（新库约 16.8MB rodata，
> 旧库只有 1.1MB）。功能不受影响；如果设备空间紧张，后续可考虑裁剪翻译语言
> （需要 patch/vendor Anki 的 i18n gather，属于未尽事项）。

### 7.2 宿主机验证

```text
$ PROTOC=/tmp/protoc/bin/protoc cargo check
Finished `dev` profile ... in 18.27s   # 0 warnings

$ python3 tools/smoke_test.py --lib target/debug/libanki.so --db /tmp/anki_cur.db
PASS: init ok; debug_state days_elapsed=188; get_decks returned 45 decks;
due_counts/next_card deck=1781518867938 card=1688820938446; next_card shape ok;
get_card shape ok; get_due_cards returned 127 cards;
get_due_counts={'learn': 127, 'new': 0, 'review': 0};
answer_card ok next_ivl_days=1 next_text='\u206830\u2069 分';
answer updated reps; queue advanced after answer; undo_answer restored reps;
bury_card + unbury_card ok; unbury_deck ok; suspend_card + unbury_card ok;
deck collapse read/write ok; empty_filtered_deck rejects normal deck;
invalid ease rejected; destroy ok; uninitialized + bad init errors ok

$ python3 tools/smoke_test.py --lib target/debug/libanki.so   # 空库
PASS (fresh collection): init ok; debug_state days_elapsed=0;
get_decks returned 1 decks; undo_answer empty -> UndoEmpty
```

宿主机的 release 构建（`./tools/build.sh host`，2m14s，0 warning）同样通过上述
“空库”和“`/tmp/anki_cur.db` 全流程”两项 smoke test（`--lib target/release/libanki.so`）。

测试用数据库是 `/tmp/anki_cur.db` 的副本（复制到临时目录），不会修改原库或设备。
**armv7 产物没有在设备上运行**（按要求不推送、不重启）；设备端运行验证需要后续部署时做。

### 7.3 Y09（uClibc-ng）产物与构建踩坑

```
libanki_rs/libanki-y09.so
size: 17,276,076 bytes (release, stripped)
md5:  94594f6ff17d64966c99f968f54b050f
file: ELF 32-bit LSB shared object, ARM, EABI5 version 1 (SYSV),
      dynamically linked, stripped
```

- 构建：`./tools/build.sh y09`（Rust nightly 1.100.0，`-Z build-std=std,panic_abort`，
  `CARGO_PROFILE_RELEASE_PANIC=abort`；Bootlin gcc 9.4.0 / uClibc-ng 1.0.38）。
- `readelf -d` NEEDED：`libgcc_s.so.1`、`libc.so.0`、`ld-uClibc.so.1`，与设备 2 的
  `/lib` 完全对应；没有 glibc 版本符号（`.gnu.version` 里只有 libgcc 的
  `GCC_3.5` / `GCC_4.3.0`，且设备 `/lib/libgcc_s.so.1` 提供同版本符号）。
  uClibc 把 libm / libpthread / librt / libdl 合并进 `libc.so.0`，所以产物不需要这些库；
  `libatomic.so.1` 也未被 NEEDED（编译器内建已覆盖 64 位原子操作；设备上有该库但不依赖）。
- ELF 属性：ARMv7 hard-float（`Tag_ABI_VFP_args: VFP registers`），VFPv3 + NEON，
  与设备 2 `/proc/cpuinfo`（`vfpv3 vfpv4 neon`）兼容。
- 导出符号：28 个 `anki_*`（17 个原符号 + 11 个新增），`nm -D --defined-only` 共 28 个。
- 未定义符号核对（对比从设备 pull 到 `/tmp/libs2` 的 `/lib/libc.so.0`、
  `/lib/libgcc_s.so.1`、`/lib/libatomic.so.1`、`/lib/ld-uClibc.so.1`）：共 155 个（8 个 weak）。
  144 个由 `libc.so.0` 提供，4 个 `_Unwind_*` / `__aeabi_unwind_cpp_pr*` 由 `libgcc_s.so.1`
  提供，1 个 `__tls_get_addr` 由 `ld-uClibc.so.1`（动态链接器自身）提供；**强符号无缺失**。
  缺失的 weak 符号（`__cxa_thread_atexit_impl`、`gettid`、`__register_frame_info`、
  `__deregister_frame_info`、`_ITM_*`）在 uClibc 上合法缺失，Rust std 对 `gettid` 等有
  syscall fallback。
- 设备端验证（`tools/y09_dlopen_test.c`，同一 Bootlin 工具链编译，RTLD_NOW，
  在 `/tmp/anki_y09_test/collection.anki2` 建临时 collection，不碰 app 数据库）：

```text
$ /userdisk/y09_dlopen_test /userdisk/libanki.so /tmp/anki_y09_test/collection.anki2
dlopen OK: /userdisk/libanki.so
all 28 required + optional symbols found
anki_init -> {"ok":true}
anki_get_decks -> {"data":[{"collapsed":true,"depth":0,"filtered":false,"id":1,"learnCount":0,
  "name":"系统默认","newCount":0,"newCountUncapped":0,"reviewCount":0,"reviewCountUncapped":0}],"ok":true}
anki_debug_state -> {"data":{"current_deck_name":"系统默认","days_elapsed":0},"ok":true}
ALL OK
TEST_EXIT=0
```

安装：`adb -s 7F82700009702919 push libanki-y09.so /userdisk/libanki.so` + `chmod 644`；
设备上 md5 与本地一致（`94594f6ff17d64966c99f968f54b050f`）。设备 2 的 `libanki-armv7.so`
（glibc）没有覆盖，仍留给设备 1。miniapp 里 Anki 页的端到端验证由 UI 验证负责。

#### Y09 构建踩坑

1. **`-Z build-std-features=panic_immediate_abort` 在新 nightly 上直接编译失败**：
   nightly 1.100 的 `core` 里 `compile_error!("panic_immediate_abort is now a real panic
   strategy! Enable it with panic = \"immediate-abort\" ...")`。不要传这个 feature；
   改用 `CARGO_PROFILE_RELEASE_PANIC=abort` 搭配 `-Z build-std=std,panic_abort` 即可。
2. **`anki` build script 找不到 `anki_descriptors.bin`**：`anki_proto_gen::descriptors_path()`
   用 `OUT_DIR/../../anki_descriptors.bin`。cargo 1.98 的布局是
   `target/<triple>/release/build/anki-<hash>/out`，两个 build script 都指向
   `build/anki_descriptors.bin`；但 nightly 1.100 的 cargo 改成
   `build/<pkg>/<hash>/out`，于是 `anki_proto` 写到 `build/anki_proto/anki_descriptors.bin`、
   `anki` 却读 `build/anki/anki_descriptors.bin`，报 `Error: No such file or directory (os error 2)`。
   解决：导出 `DESCRIPTORS_BIN=<项目>/target/anki_descriptors-y09.bin`（两个 build script 共用），
   干净构建时先 `cargo +nightly build ... -p anki_proto` 生成一次（`tools/build.sh y09` 已封装）。
3. **tier-3 target 没有预编译 std**：必须 `cargo +nightly ... -Z build-std=std,panic_abort`，
   且需要 nightly 的 `rust-src` 组件（`rustup component add rust-src --toolchain nightly`）。
4. **C 依赖的交叉编译**：`ring`、`zstd-sys`、`libsqlite3-sys` 由 `cc` crate 编译 C 代码，
   需要同时设置 `CC_armv7_unknown_linux_uclibceabihf`（以及 `..._cc` 变体）、
   `AR_armv7_unknown_linux_uclibceabihf`、`CARGO_TARGET_ARMV7_UNKNOWN_LINUX_UCLIBCEABIHF_LINKER`。
5. **不要覆盖 `libanki_rs/libanki-armv7.so`**：那是设备 1（glibc）的产物；Y09 产物单独命名为
   `libanki-y09.so`，但安装到设备 2 时文件名是 `/userdisk/libanki.so`。
6. **uClibc 没有 libm/libpthread/librt/libdl**：链接器默认用 Bootlin 工具链的 sysroot，
   不需要手工加 `-lm -lpthread`；如果改用手工 gcc 调用，不要往 rustflags 里塞这些 `-l`，
   否则会因找不到 .so 而链接失败。

---

## 8. 维护 / 升级 Anki 版本的步骤

1. 修改 `Cargo.toml` 中 `anki_core` 与 `anki_proto` 的 `rev`（两处保持一致），
   然后 `cargo check` 更新 `Cargo.lock`。
2. 核对 `src/rpc.rs` 顶部的服务/方法编号。它们来自生成代码：

   ```bash
   # 生成文件路径：target/<triple>/release/build/anki-<hash>/out/backend.rs
   grep -n 'pub fn run_service_method' -A40 backend.rs
   grep -n 'fn run_backend_scheduler_service_method' -A400 backend.rs
   ```

   当前固定 commit 的编号：

   | 服务（`Backend::run_service_method` 的 service） | 方法 |
   |---|---|
   | 3 = BackendCollectionService | 0 OpenCollection, 1 CloseCollection（通过 trait 调用）；8 Undo（委托到 CollectionService） |
   | 5 = BackendCardsService | 0 GetCard |
   | 9 = BackendDecksService | 4 DeckTree, 8 GetDeck, 11 SetDeckCollapsed, 22 SetCurrentDeck, 23 GetCurrentDeck |
   | 13 = BackendSchedulerService | 3 GetQueuedCards, 4 AnswerCard, 5 SchedTimingToday, 12 RestoreBuriedAndSuspendedCards, 13 UnburyDeck, 14 BuryOrSuspendCards, 15 EmptyFilteredDeck, 16 RebuildFilteredDeck, 23 GetSchedulingStates, 24 DescribeNextStates |
   | 27 = BackendCardRenderingService | 6 RenderExistingCard |
   | 1 = BackendSyncService | 3 SyncLogin, 5 SyncCollection, 6 FullUploadOrDownload（通过 trait 调用） |

   如果官方 proto 增删了方法，编号会变化；以生成文件里的 `match method` 分支和
   `Backend::...` 调用为准。也可以看生成文件里的 `run_backend_*_service_method`
   中每个分支调用的函数名。
3. 如果官方 `Card` / `Deck` / `SchedulingState` proto 字段变更，按编译错误同步
   `src/cards.rs` 的字段映射。
4. 重新跑 `tools/build.sh armv7` 与 `tools/smoke_test.py`。
5. 若以后要加新 C 导出：在 `src/lib.rs` 写 `#[no_mangle] pub extern "C" fn ...`
   返回 `ffi_guard(|| ...)`，并在 `JSAnki.cpp` 的 `loadSymbol` 列表里补符号。
   注意 armv7 ABI：`long long` -> `i64`，`unsigned char` -> `u8`，`int` -> `c_int`。

---

## 9. 未解决 / 后续建议

1. **设备端未验证**：本次只做了宿主机（x86_64）运行验证和 armv7 交叉编译；没有把
   `libanki-armv7.so` 推送到设备替换 `/userdisk/libanki.so`，也没有重启设备。部署时
   请沿用项目部署流程，并注意 JSAnki 会优先加载 `/userdisk/libanki.so`。
2. **JSAnki 未改**：新加 6 个导出只有 C ABI，JSAnki 目前不会调用；要接前端需要改
   `JSAnki.cpp` / `JSAnki.hpp` / JS 类型（不在本次允许修改的范围内）。
3. **体积**：36.9MB（strip 后 31.2MB）明显大于旧库 12.4MB，主要是全语言 FTL 翻译；
   若设备存储受限，建议后续限制 i18n 只打包 `zh-CN` + `en`（需 vendoring/patch
   `rslib/i18n/gather.rs` 或采用精简 ftl 子模块）。
4. **性能**：`get_due_cards` 无 limit 参数，整队列渲染。当前旧 JSAnki 只用 1 张，
   但 C 接口需要保留旧行为；后续若前端愿意改，可新增 `anki_get_due_cards_limit`
   或改 `get_next_card` 系列，把渲染量降下来。
5. **媒体同步**：`sync_normal` 固定 `sync_media:false`，避免触碰设备上不确定的媒体
   目录；如果将来需要媒体同步，需要确认设备实际 media 目录/数据库路径再打开。
6. **FsrsParamsInvalid 识别**依赖与后端相同的 I18n 文案；若 Anki 未来把该错误
   从 `INVALID_INPUT` 文本改成独立 protobuf kind，应改成按 kind 判断。
7. **旧库的 `CARD_CACHE` 机制**没有照搬：新实现每次 `answer_card` 查询
   `GetSchedulingStates`，多一次 RPC，但消除了“必须先 get_next_card”的约束。
   如果设备上答案提交延迟敏感，可后续加一个小缓存或把状态直接从
   `get_next_card` 返回。
8. **构建宿主依赖 `protoc`**：首次构建需要下载（或系统安装）；CI/离线环境可把
   `protoc` 放到 `.tools/protoc/bin/protoc` 或设置 `PROTOC`。
