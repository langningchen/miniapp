# Y09（设备2，Rockchip RV1106 / uClibc）原生库构建与安装

第二台词典笔 Y09 与设备1（Cvitek cv182x / glibc）不是同一套 C 运行库，设备1 编出的
`libjsapi_langningchen.so`（NEEDED `libc.so.6` / `ld-linux-armhf.so.3` / `libm.so.6`）在设备2 上
`dlopen` 会失败，平台日志表现为 `ERROR:File not found:dlopen in dynamic_load_jsapi`，
随后 `could not load module filename 'langningchen'`。本文记录 Y09 的交叉编译、双设备构建脚本与真机验证。

## 1. 设备与工具链

| 项目 | 设备1（cv182x） | 设备2（y09） |
| --- | --- | --- |
| serial | 7E82400008708261 | 7F82700009702919 |
| 平台 | Cvitek cv182x | Rockchip RV1106（Y09_RV1106_V0） |
| libc | glibc（libc.so.6） | uClibc-ng 1.0.43（/lib/libc.so.0，ld-uClibc.so.1） |
| libstdc++ | GLIBCXX <= 3.4.22 | 6.0.28，GLIBCXX <= 3.4.28 |
| libcurl | 设备1 自带 | /usr/lib/libcurl.so.4.7.0（7.79.1，SONAME libcurl.so.4） |
| libsqlite3 | 设备1 自带 | /usr/lib/libsqlite3.so.0.8.6（3.39.2，SONAME libsqlite3.so.0） |
| libm | 独立 libm.so.6 | 无 libm.so.0（uClibc 把数学函数并入 libc） |
| 原生库加载位置 | /userdisk/jsapi/libjsapi_langningchen.so | amr 解出：/userdisk/secondary/miniapp/data/mini_app/pkg/8001749644971196/a/libs/libjsapi_langningchen_<hash>.so |

Y09 工具链：Bootlin `armv7-eabihf--uclibc--stable-2021.05-1`（gcc 9.4.0，uClibc-ng 1.0.38，
libstdc++ 6.0.28 同样导出到 GLIBCXX_3.4.28），默认放在
`/home/langningchen/toolchains/armv7-eabihf--uclibc--stable-2021.05-1`，可用 `Y09_TOOLCHAIN` 覆盖。
下载地址见该目录 `br_fragment`：`http://toolchains.bootlin.com/downloads/releases/toolchains/armv7-eabihf/tarballs/armv7-eabihf--uclibc--stable-2021.05-1.tar.bz2`。

设备2 的 curl/sqlite 头文件与库在 `/tmp/versionInfo-2`（由设备上的 `versionInfo.tar.gz` 解出），
已复制到 `jsapi/include/y09/`、`jsapi/lib/y09/`（这两个目录被 .gitignore 忽略，和原来的 `jsapi/include`、`jsapi/lib` 一样）。

## 2. 构建系统改造

- `jsapi/CMakeLists.txt`：新增 `JSAPI_TARGET` 环境变量（默认 `cv182x`）。
  - `cv182x`：保持原行为（`include/`、`lib/`、`compat/libstdcxx_compat.S`、`--undefined-version`、构建 RPATH 都在）。
  - `y09`：头文件/链接库改用 `include/y09`、`lib/y09`；不编 compat 层（设备2 libstdc++ 已导出 3.4.26/3.4.28）；
    `CMAKE_SKIP_RPATH=TRUE`，去掉构建机的绝对路径 RPATH。
- `tools/build.sh`：支持 `--target cv182x|y09` 或环境变量 `TARGET`。
  - 默认/`cv182x`：`jsapi/build` → `libs/libjsapi_langningchen.so`，dist 仍为 `dist/miniapp-arm-unknown-linux-gnueabihf.amr`。
  - `y09`：`jsapi/build-y09` → `libs-y09/libjsapi_langningchen.so`，dist 为 `dist/miniapp-y09.amr`。
    **y09 产物必须放在 `libs/` 之外**：`aiot-vue-cli` 的 `copyDir('libs')` 会递归复制整个 `libs/`，
    之前放在 `libs/y09/` 时，cv182x/纯 UI 构建出的 amr 会多带一个 3MB 的 y09 .so（根 amr 从 ~2.35MB 涨到 ~4.4MB）。
  - 打包 UI 前会临时把 y09 .so 放到 `libs/libjsapi_langningchen.so`，打包后恢复设备1 的产物，
    因此 amr 的 `libs/` 根下只有 y09 的 .so，且设备1 的 `libs/libjsapi_langningchen.so` 不被覆盖。
  - 同时构建 UI（`pnpm -C packages/aiot-vue-cli build` + `node ... build`）并打包 amr。
- `tools/install.sh`：支持 `--target cv182x|y09`（默认 `cv182x`）、`--no-start`、`[amr-file]`；按目标默认 serial（可用 `ADB_SERIAL` 覆盖，设为空可禁用 `-s`）。
  - `cv182x`：行为不变，仍把 `libs/libjsapi_langningchen.so` 推到 `/userdisk/jsapi/`。
  - `y09`：先解 amr 里的 `libs/libjsapi_langningchen.so` 检查 NEEDED（若是 glibc 库直接拒绝，防呆），
    然后 `miniapp_cli uninstall 8001749644971196` → 推 amr 到 `/userdisk/Favorite/` → `miniapp_cli install` →
    检查平台解出的库（拉回用 readelf 确认是 uClibc；平台没解出时才兜底推送本地 y09 库）→ `miniapp_cli start` → 从 `/proc/*/maps` 打印已映射的新库。
- `.gitignore`：新增 `jsapi/build-*`。

## 3. 可复现命令

```bash
cd /home/langningchen/projects/miniapp
export ADB='/mnt/e/Program Files/bin/adb.exe'

# Y09：native + UI 一起构建，产物 libs-y09/libjsapi_langningchen.so 和 dist/miniapp-y09.amr
./tools/build.sh --target y09
# 也可以 TARGET=y09 ./tools/build.sh

# Y09 真机安装（uninstall → install → 校验平台解出的库 → start → 检查 maps）
./tools/install.sh --target y09 dist/miniapp-y09.amr

# 只构建/安装设备1（默认行为不变）
./tools/build.sh --target cv182x
./tools/install.sh --target cv182x
```

设备2 上手动核对：

```bash
$ADB -s 7F82700009702919 shell 'ps | grep /usr/bin/miniapp'
$ADB -s 7F82700009702919 shell 'cat /proc/*/maps | grep libjsapi_langningchen | grep -v deleted'
$ADB -s 7F82700009702919 shell 'grep -n "dynamic_load_jsapi.*8001749644971196" /userdata/applog/DictPen_*.log | tail -1'
$ADB -s 7F82700009702919 shell 'hal-screen on; miniapp_cli capture /userdisk/y09-home.png'
```

## 4. 验证结果（2026-12-25，设备2 PID 923）

### 4.1 原生库

- 产物：`libs-y09/libjsapi_langningchen.so`，7,637,444 bytes，md5 `3d6212df025c7c02fda9c4211ec34f2a`（stripped）。
- NEEDED：`libcurl.so.4`、`libsqlite3.so.0`、`libstdc++.so.6`、`libgcc_s.so.1`、`libc.so.0`、`ld-uClibc.so.1`；无 RPATH/RUNPATH。
- 符号核对（`readelf -Ws` + `nm -D`）：452 个未定义符号中 351 个由设备2 自带库解析；其余是平台主程序导出的
  `JS_*`（67 个）与 `JQuick`/`jquick_*`/`js_free`/`registerCModuleLoader`（30 个，设备1 同样依赖）以及
  4 个弱符号（`_ITM_*`、`__register_frame_info`/`__deregister_frame_info`）。无 `__xstat`/`__assert_fail`；
  `stat`/`__assert`/`__errno_location`/`__stack_chk_fail`/`__pthread_key_create` 由设备2 libc 解析，`__tls_get_addr` 由 ld-uClibc 解析。
- `bash tools/tests/native_symbol_test.sh jsapi/build-y09/libjsapi_langningchen.so` → `PASS 无未定义的项目符号`。
- 设备2 的 `libstdc++` 只到 GLIBCXX_3.4.28，本库引用最高 `GLIBCXX_3.4.26`，匹配。

### 4.2 amr 与安装

- 本地产物（18:30 重建，已包含 lead 增加的 manifest quickjs/props）：`dist/miniapp-y09.amr`，2,357,971 bytes，
  md5 `9ea0175cbb995f97d3b563e8c5ad1443`；amr 根 `libs/` 下只有 `libs/libjsapi_langningchen.so`（与 `libs-y09/` 的 .so 同 md5），
  没有 `libs/y09/` 或 `libs-y09/` 子目录（`unzip -l` 已确认）；`manifest.json` 含 `quickjs` 与 `props.addDesktop.y09_platform=true`。
  根 `8001749644971196.0_0_1.amr` 与 dist 同 md5；构建后 `libs/libjsapi_langningchen.so` 已恢复为设备1 版本（md5 `f878e4ec...`）。
- 说明：真机安装验证使用的是 18:23 构建的上一版 amr（2,354,014 bytes，md5 `c8b85df2e4c34b0d138ea932d3597eed`，
  frontend 为 manifest 改动前，但 native .so 同样是 md5 `3d6212...`）；18:30 版只多了 manifest 字段，native 库未变，
  尚未在设备2 重装（留给 lead 做最终 cv182x/y09 双构建/安装）。
- 安装：`./tools/install.sh --target y09 dist/miniapp-y09.amr` 输出见下：
  - `amr native lib check ok: uClibc, md5=3d6212...`
  - `uninstall {"appid":"8001749644971196","ret":0}` → `install {"ret":0}`
  - 平台自动解出 `/userdisk/secondary/miniapp/data/mini_app/pkg/8001749644971196/a/libs/libjsapi_langningchen_417819778.so`
  - 拉回检查 NEEDED 为 uClibc → `start {"ret":0}` → maps 显示该路径。
- 日志：`/userdata/applog/DictPen_20261225_182045.log` 第 1334 行：
  `12-25 18:25:49.144889 ERROR 923:2801442816 init->89 global dynamic_load_jsapi .../libjsapi_langningchen_417819778.so`；
  其后 66 行内没有再出现 `dlopen`/`undefined symbol`/`File not found`/`could not load module filename`。
- 进程 maps（过滤 deleted 后）包含：`/lib/ld-uClibc.so.1`、`/lib/libc.so.0`、`/lib/libgcc_s.so.1`、`/lib/libstdc++.so.6`、
  `/usr/lib/libcurl.so.4.7.0`、`/usr/lib/libsqlite3.so.0.8.6` 和新的 `libjsapi_langningchen_<hash>.so`。

### 4.3 原生接口

- `Brightness.getState()`：打开 `extremeDim` 页只读显示「背光 45 / 255」，与 `/sys/class/backlight/backlight/brightness`=45 一致；
  仅打开页面不会创建 `/userdisk/extreme_dim`、也不会 bind mount `/usr/bin/hal-screen`（`/proc/mounts` 无 hal-screen，系统状态未改）。
- `Anki.storageGet` / SQLite：`/userdisk/database/langningchen-anki.db` 已创建（表 `config`、`review_state`），
  `langningchen-ime.db` 已创建（表 `ime_dict`）；Anki 页可打开并查询牌组列表（当前为空）。
  注意：真正的 Anki 集合 `/userdisk/database/anki_collection.db` 依赖 `/userdisk/libanki.so`（由 anki-y09 提供），
  本任务未创建该库，未测试 Rust 后端；Anki 页面空列表与 libanki 缺失有关。
- IME：`softKeyboard` 页正常加载（`IME.initialize()` 打开 ime.db）。
- 截图：`docs/images/y09-home.png`、`docs/images/y09-anki.png`、`docs/images/y09-ime.png`、`docs/images/y09-extremedim.png`（640x172，旧版 560x170 布局在 Y09 上的基线）。

## 5. 踩坑记录

1. **不能直接复用设备1 .so**：设备1 是 glibc 9.5 工具链，NEEDED 有 `libc.so.6`/`ld-linux-armhf.so.3`/`libm.so.6`；
   设备2 是 uClibc，dlopen 报 `File not found:dlopen`（uClibc 对缺依赖的报错文案）。必须用 uClibc 工具链重编。
2. **Y09 不需要 compat 兼容层**：`compat/libstdcxx_compat.S` 是给设备1 的 `basic_string::data()`（GLIBCXX_3.4.26）补符号；
   设备2 libstdc++ 6.0.28 原生导出到 3.4.28，y09 构建已关闭 compat 与 `--undefined-version`。
3. **清理 RPATH**：CMake 会给 shared library 写构建机绝对路径 RPATH；y09 设置 `CMAKE_SKIP_RPATH=TRUE`，构建后 readelf 无 RPATH/RUNPATH。
4. **平台 install 会改 .so**：设备2 的 `miniapp_cli install` 解出 libs 时会重写 SONAME（`libjsapi_langningchen_<随机10位hash>.so`）
   并加 RUNPATH 指向 pkg libs 目录，导致解出的文件大小/md5 与 amr 内的不同（实测 7,637,444 → 11,600,976 bytes，
   md5 3d6212... → 6bff3049...）。**不能拿 md5 判断库是否正确，也不要盲目覆盖**；校验解出库的 NEEDED 仍是 uClibc 即可。
   每次 install 的 hash 后缀都会变（已见 713272799 / 1029772389 / 923515689 / 417819778），旧库会以 `(deleted)` 留在 maps 里，
   平台日志 `has no jsapi_check_unload symbol; ignore dlclose. may cause memleak??` 解释了这一点。
5. **兜底推送**：只有平台完全没解出 `libjsapi_langningchen*.so` 时，install.sh 才把本地 y09 库推到 `pkg/.../a/libs/libjsapi_langningchen.so`。
   实测平台每次都会自动解库，正常路径不需要覆盖。
6. **install.sh 防呆**：安装 y09 前会解出 amr 里的 `libs/libjsapi_langningchen.so` 做 readelf，检查到 glibc NEEDED 直接拒绝，
   避免把设备1 的 amr 误装到设备2。
7. **amr 打包路径**：`aiot-vue-cli` 的 `steps/build.ts` 会递归复制整个 `libs/`；平台只处理根 `libs/` 下的 .so。
   所以 y09 产物不放在 `libs/` 下（现为 `libs-y09/libjsapi_langningchen.so`）；打包时 build.sh 临时把它放到 `libs/` 根，
   打包后恢复设备1 的 .so，并用 trap 保证失败时也恢复。**不要把任何 per-target 产物放进 `libs/`**：
   曾把 y09 .so 放在 `libs/y09/`，导致 cv182x/纯 UI 构建的 amr 根 `libs/` 下同时出现两个 .so、体积从 ~2.35MB 涨到 ~4.4MB。
8. **设备2 没有 pidof**：`kill -9 $(pidof miniapp)` 会失败；用 `ps | awk '$NF=="/usr/bin/miniapp" {print $1}'` 或 `/proc/*/maps`。
9. **uClibc 的 libc 导出的是 `stat` 不是 `__xstat`**，`__assert` 不是 `__assert_fail`；本库链接后未出现这些差异问题。
10. **工具箱 640x172 布局**：native 库加载成功后首页/AI/Anki/键盘等页面仍按设备1 的 560x170 布局显示（右侧有裁切），
    这是前端适配（ui-y09）的工作，不是原生库问题。

## 6. 当前设备2 状态与回退

- 截至 18:30 只读检查：设备2 的 pkg libs 仍是 `libjsapi_langningchen_417819778.so`（18:25 由 18:23 版 amr 安装），
  `/userdisk/Favorite/miniapp-y09.amr` 仍是 18:23 版（2,354,014 bytes）；设备2 未安装 18:30 新 amr。
- 18:30 之后 lead/其他 agent 重启过 miniapp（当前 PID 2917，不是验证时的 923）；验证证据的 PID 以日志/截图为当时状态。
- 未创建 `/userdisk/jsapi`，未创建 `/userdisk/extreme_dim`，未做 hal-screen 绑定挂载；背光 raw=45。
- 未改动 `/userdisk/libanki.so` 或系统自带 app；`/userdisk/Favorite/miniapp-y09.amr` 为本次安装包副本（2,354,014 bytes）。
- 回退原生库到设备1 之前状态：设备1 的库在 `libs/libjsapi_langningchen.so`（md5 `f878e4ecd1b0db73caabf93f90558d6c`）；
  设备2 重装旧包或删除 app 即可，不影响系统分区。

## 7. 最终状态（2026-12-25 19:15 更新，以本节为准）

### 7.1 最终产物（Release -O2）

- `jsapi/CMakeLists.txt` 默认 `Release`（`-O2`）；`build.sh` 不传 build type 时不再是 `-g -O0`。
  `libs/libjsapi_langningchen.so` = 4,097,600 bytes，md5 `4dfce5ccbadbe6744cdeeccf4505b41c`；
  `libs-y09/libjsapi_langningchen.so` = 4,118,948 bytes，md5 `5bfea2da60cefc1c8fa140abccf98cf2`。
  NEEDED 分别保持设备1 glibc（libc.so.6/ld-linux-armhf.so.3/libm.so.6）与设备2 uClibc（libc.so.0/ld-uClibc.so.1），无 RPATH/RUNPATH（y09）。
- `dist/miniapp-arm-unknown-linux-gnueabihf.amr` = 1,950,781 bytes，md5 `88a6c84ad5763b4759fda4ae081a7ae2`；
  `dist/miniapp-y09.amr` = 1,959,858 bytes，md5 `4a13343c1ed984ba8c722b80365f04d2`。
  两个 amr 的根 `libs/` 都只有 `libs/libjsapi_langningchen.so`；`manifest.json` 含 `quickjs` 与 `props.addDesktop`。
- 最终 UI 含 640x172 适配、ColorPicker 修复、画板/跑马灯/键盘/Toast 等改动；详见 `docs/ui-640x172.md`。
- `./tools/test.sh` 全量通过（含新增 `[4b]` 双设备 ABI、`[4c]` y09 符号、`[19b]` 屏幕适配）。

### 7.2 设备2 最终安装（19:15）

- 命令：`ADB='.../adb.exe' ./tools/install.sh --target y09 dist/miniapp-y09.amr`（uninstall → install → 平台解库 → start）。
- 平台解出 `/userdisk/secondary/miniapp/data/mini_app/pkg/8001749644971196/a/libs/libjsapi_langningchen_1213676533.so`（uClibc），
  `/proc/*/maps` 确认加载；日志 `19:15:49 dynamic_load_jsapi ...1213676533.so`，无 dlopen/undefined 错误。
- `/userdisk/libanki.so` 保留（uClibc，17,276,076 bytes，md5 `94594f6ff17d64966c99f968f54b050f`）；
  Anki 页可打开、无「找不到 Anki 后端」错误；设备2 未登录 Anki 同步，页面显示表头（新设备集合为空）。
- `/userdata/miniapp/data/mini_app/pkg/packages.json` 中本 app 的 `props.addDesktop.y09_platform=true`、`quickjs` 已存在。
  Y09 桌面默认显示卡片/快捷入口页，**安装的 app 图标是否自动加到桌面卡片仍未确认**（我们没找到进入桌面应用列表的注入方式）；
  用 `miniapp_cli start 8001749644971196` 或桌面应用列表可验证启动。
- `/userdisk/database/` 下 `anki_collection.db`、`langningchen-ai.db`、`langningchen-ime.db` 等保留；`langningchen-anki.db` 当前有新代码写入的 `drawBoardStyle/marqueeSettings` 配置。

### 7.3 设备1 最终安装与回归（19:15/19:16）

- 安装前已完整备份 `/tmp/backup-dev1`（/userdisk/database、libanki.so、sharedpreferences、pkg 目录、/userdisk/jsapi）。
- `ADB='.../adb.exe' ./tools/install.sh --target cv182x dist/miniapp-arm-unknown-linux-gnueabihf.amr`。
- 平台解出 `/userdisk/secondary/miniapp/data/mini_app/pkg/8001749644971196/a/libs/libjsapi_langningchen_170878910.so` 并加载；
  `/proc/*/maps` 可见新库；日志 `19:16:14 init->95 local dynamic_load_jsapi ...170878910.so`，无 dlopen/undefined 错误。
  （`/userdisk/jsapi/libjsapi_langningchen.so` 也同步为 4,097,600 bytes，但实际加载的是 pkg 目录那份。）
- 19 页逐页截图（`/tmp/new1_*.L/R.png`）与旧基线（`/tmp/base1_*`）对比：
  `index`、`ai`、`softKeyboard`、`aiSettings`、`aiNav`、`anki`、`ankiReview`、`ankiDeck`、`ankiPreset`、`ankiCustomStudy`、`ankiSettings`、`cardInfo`、`drawBoard`、`drawBoardStyle`、`drawBoardList`、`marquee`、`marqueeColor`、`extremeDim` 像素级一致；
  `aiHistory`/`aiNav` 仅相对时间文本（8小时前→9小时前/1分钟前→刚刚）变化。
  ColorPicker cursor 修复后 `drawBoardStyle`/`marqueeColor` 与旧基线 0 像素差异。
- 用户数据：画板/样式/跑马灯配置保留（`drawBoardList` 截图与旧基线一致）；Anki 大库（77 牌组）正常显示；
  `/userdisk/libanki.so` 仍为 glibc 版（md5 `56e2fc602e96cd3c7b7f783c2b11a2eb`，与 `libanki_rs/libanki-armv7.so` 一致）。
- 设备1 的 `langningchen-anki.db` 保留 `sessionToken/sync*`，未登录状态未变。

### 7.4 Anki 性能（最终设备1实测）

- 原生库从默认 Debug(-O0) 改 Release(-O2)；`getDecks` 默认走缓存（`force=false`，主页额外 `allowStale` 秒开 + 签名校验刷新）；
  签名 v2 覆盖 cards/revlog/decks/deck_config/config/today，写操作通过 `invalidateDeckCounts`/`RawWriteGuard` 失效；
  revlog 今日计数增量缓存 `anki_revlog_cache.json`；`langningchen-anki.db` 配置读内存缓存+写透。
- 设备1 大库（77 牌组/16,751 卡/97,353 revlog）：`getDecks` 全量 480-610ms(O0) → ~279ms（含 Rust deck tree ~79ms）；
  缓存命中 4-7ms（主页 5ms、过期签名校验 ~30-70ms）；`ankiDeck`/`ankiPreset`/`ankiCustomStudy`/`ankiReview` 进入时 getDecks 270-286ms → 4-6ms。
  77×33 字段与优化前逐项一致（0 差异）。最终设备1日志：`19:16:41 getDecks ms=36`（首次签名校验）、`19:16:46 getDecks ms=5`（缓存命中）。
  答题后回主页仍会有一次 ~250-280ms 全量重算（卡片统计/deck tree 未增量），但已比原来 ~600ms 快。

### 7.5 已知遗留

- Y09 桌面卡片页是否显示本 app 图标：`packages.json` 的 `props` 已正确，但还未确认桌面刷新机制；用 `miniapp_cli start`/应用列表可启动。
- 颜色选择器的真实手指点选与「手势返回后应用」逻辑已修复（见 AGENTS 第十九章、docs/ui-640x172.md），但设备无法注入触摸，需用户在最终版本上点一次确认。
- Toast/Loading 实际触发态、AI/Anki 有数据时的 Y09 640 实机截图未造数据（逻辑与单测覆盖）。
- 设备2 的 Anki 已登录官方账号并完成同步（50 个牌组，见 7.6）；设备1 的 glibc libanki 未重编（自建同步服务器无重定向；若需要可运行 `libanki_rs/tools/build.sh armv7`）。
- `/userdisk/langningchen-debug.log`（设备1/2）与 `/userdisk/Favorite/miniapp-y09.amr` 等为调试/安装副本，不影响系统分区；
  设备1 的旧 `/userdisk/jsapi` 与 pkg 旧库以 `(deleted)` 留在已运行进程 maps 中属平台已知行为。

### 7.6 2026-12-25 追加修复与设备2 最终状态（19:52）

- 最终产物（UI-only 改动，jsapi 原生库未重编）：
  - `libs/libjsapi_langningchen.so` = 4,097,600 bytes，md5 `4dfce5ccbadbe6744cdeeccf4505b41c`；
    `libs-y09/libjsapi_langningchen.so` = 4,118,948 bytes，md5 `5bfea2da60cefc1c8fa140abccf98cf2`（与 7.1 相同）。
  - `dist/miniapp-arm-unknown-linux-gnueabihf.amr` = 1,951,502 bytes，md5 `51107344a69744316b374d16f1e5aa23`；
  - `dist/miniapp-y09.amr` = 1,960,579 bytes，md5 `372b3502f4594b8eea515b6c5da0de0c`。
  - 新增内容：ColorPicker `watch.value` 初始色、画板当前笔迹覆盖层、ankiSettings 默认官方同步地址；
    临时同步/覆盖层自测代码已删除（源码与两个 amr 中均无 `TEMP lead`/`lead-sync`/`__leadSyncTest`/`__leadOverlayTest`）。
  - `./tools/test.sh` 602 项全 PASS（含 [4b]/[4c]/[19b]）；两次 build 均 0 失败。
- 设备2 Anki（官方默认服务器 `https://sync.ankiweb.net/`）：
  - `libanki_rs/src/rpc.rs::full_sync` 修复：FullUploadOrDownload 不会自己跟随官方 meta 的 308 分片重定向
    （`sync.ankiweb.net` → `sync26.ankiweb.net`），直接 POST 旧地址会拿到 303，响应缺 `anki-original-size`，
    客户端报 `HttpError { code: 400, context: "missing original size" }`。现在 full_sync 先调
    `BackendSyncService::sync_collection` 探 meta 拿 `new_endpoint`，再用分片地址做完整上传/下载。
  - 重编 `libanki_rs/libanki-y09.so`（17,280,172 bytes，md5 `4649b7e56a2c76e65047c4c36fede25a`），
    已推设备2 `/userdisk/libanki.so`（同 md5；旧版备份在 `/tmp/backup-dev2-libanki.so`）。
  - 设备2 登录 `2337431739@qq.com` 成功；首次普通同步 `FullSyncRequired:3`（本地空、只能下载）；
    `syncFull` 10,004ms 成功，`getDecks`=50，`anki_collection.db` = 9,551,872 bytes（与响应头 `anki-original-size: 9551872` 一致）；
    之后普通增量同步 1,714ms / 1,582ms 均成功。Anki 首页显示 A1: 大纲词汇、School、Chinese、英语、及时雨词汇等牌组。
  - `langningchen-anki.db` 保留 `syncUrl=https://sync.ankiweb.net/`、`syncEmail=2337431739@qq.com`、`sessionToken`；
    最终包重装后仍保留（安装不会清 `/userdisk/database`）。截图：`docs/images/y09-anki.png`、`docs/images/y09-ankiSettings.png`。
- 设备2 DeepSeek 凭据：
  - 从设备1 `langningchen-ai.db` 的 `api_settings` 整行复制到设备2（api_key、base_url=https://api.deepseek.com/、model=deepseek-flash、
    system_prompt、web_search、inject_time、thinking_effort、protocol、ask_user），保留设备2 原有 1 条会话。
  - 最终包 `aiSettings` 页显示：协议 Messages、密钥已掩码、地址 https://api.deepseek.com/、余额 ¥10.12；
    截图 `docs/images/y09-aiSettings.png`。密码/API key 未写入源码、构建产物或文档。
- 设备2 WiFi：原 wlan0 未连接（新设备只保存了 SSID/OnePlus 8T）；从设备1 `/userdata/cfg/wpa_supplicant.conf`
  复制 `Redmi-RB06` 的 network 块追加到设备2（备份 `/userdata/cfg/wpa_supplicant.conf.leadbak`），
  `wpa_cli reconfigure` + `select_network 2` + `priority 10` + `save_config` 后连上 192.168.1.124；
  `/userdata/cfg/sys_config.conf` 里旧的 `wifiSsid=OnePlus 8T` 字段未同步（平台显示用），实际 wpa 状态为 Redmi-RB06/COMPLETED。
- 设备1 最终回归（最终包）：
  - `drawBoardStyle` 当前色 rgba(12,0,151,0.62) → 12/0/151/158、蓝色光标；见 `docs/images/dev1-drawBoardStyle-current.png`；
  - `marqueeColor` 当前前景 rgba(255,193,7,0) → 255/193/7/0、黄色光标；见 `docs/images/dev1-marqueeColor-current.png`；
  - 画板当前笔迹覆盖层用设备2 覆盖层自测验证（底图可见、蓝色均匀半透明、active/committed 两帧像素一致），
    真实手指连续绘制待用户最终确认（无法注入触摸）。

### 7.7 2026-12-25 20:09 应用更名、ankiDeck 侧栏、设备2 会话清理与体检

- 最终产物（UI-only 改动，jsapi 原生库未重编）：
  - `dist/miniapp-arm-unknown-linux-gnueabihf.amr`，md5 `5c3f72f5df1dd466f04667def9eb237f`；
  - `dist/miniapp-y09.amr`，md5 `571285830e34f67fe034c5b2cf2e96ed`；
  - `./tools/test.sh` 602 项全 PASS；双设备已安装（设备1 cv182x、设备2 y09）。
- 应用名称：根 `package.json` 的 `appName` 从 `工具箱2 Dev` 改为 `工具箱`，构建后两个 amr 的 `manifest.json`、`.falcon_/manifest.json` 均为“工具箱”；
  安装后设备1/设备2 的 `/userdata/miniapp/data/mini_app/pkg/packages.json` 中本 app 条目 `name=工具箱`（appid 不变，数据保留）。
- ankiDeck（“开始学习”页）右侧按钮：`.side-col` 移出 `.content` 到 `.container.deck-page` 直接子级，`top:4px;right:4px;z-index:10`，从页面顶部排列；
  删除 `side-btn-unbury` 的 `#555555` 特例，“解”与“预/自”同为 `#333333`。截图更新 `docs/images/y09-ankiDeck.png`、新增 `docs/images/dev1-ankiDeck.png`。
  “解”只在 `deck.buriedCount>0` 的牌组显示（设备2 有 382 张埋葬卡，在及时雨词汇子牌组；默认 A1 牌组 buried=0）。
- 设备2 AI 会话清理：`langningchen-ai.db` 中 `conversations`/`conversation_nodes` 已清空（0 行），`api_settings` 保留（key/base_url/model/system_prompt 等）；
  重启 miniapp 后确认仍为 0 行。注意：AI 模块是惰性初始化，首次打开 AI 页会自动新建一个空的“默认对话”（只有系统提示词），不是旧会话。
- 设备2 体检：系统负载 ~0.58、MemAvailable ~31MB、`/userdisk` 余 21G；WiFi Redmi-RB06（192.168.1.124）正常；
  最新 applog 的 ERROR 均为平台模块，无 miniapp 崩溃；Anki `integrity_check=ok`（50 牌组、22,336 笔记/卡片、2,978 revlog、382 埋葬、无图片/音频笔记）；
  AI 设置页余额 ¥10.12；18 个页面巡检均正常。唯一平台侧小问题：`sys_config.conf` 的 `wifiSsid` 仍是旧值 `OnePlus 8T`（实际连 Redmi-RB06，不影响联网，未改系统配置）。
- 设备2 最终 AI DB 为 0 会话并停留在 Anki 首页；设备1 停留在 ankiDeck 页；临时截图/自测文件已清理。


