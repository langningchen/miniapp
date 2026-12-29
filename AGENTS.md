# AGENTS.md — 经验与约定

> 只记录可复用的结论、根因、规则和约定；不记录单次过程、日期、md5、实测数据、临时设备状态或流水账。
> 细节与实测放在 `docs/`：
> - [docs/multitouch.md](docs/multitouch.md)：多点触控驱动、画板双指手势与回退。
> - [docs/ui-640x172.md](docs/ui-640x172.md)：640x172 适配、触摸坐标、ColorPicker、画板笔迹、ankiDeck。
> - [docs/y09-build.md](docs/y09-build.md)：Y09 工具链、构建安装、双设备状态、Anki 实测与同步。
> - [docs/extreme-dim.md](docs/extreme-dim.md)：极暗模式实现与风险。

## 1. 部署与生效确认

- **原生库路径以进程 maps 为准**：旧平台从 `/userdisk/jsapi/libjsapi_langningchen.so` 加载；新平台（设备1 4.7.9、设备2）把 amr 的 `libs/` 解到 `/userdisk/secondary/miniapp/data/mini_app/pkg/<appid>/<a|b>/libs/libjsapi_langningchen_<hash>.so` 再 dlopen。设备2 没有 `/userdisk/jsapi`。确认方式：`grep -h langningchen /proc/*/maps`。
- 安装统一走 `tools/install.sh --target <cv182x|y09>`；不要绕过脚本。
- 平台安装会重写原生库（SONAME/RUNPATH/.dynstr/.hash），设备上的 `.so` 大小/md5 必然与本地不同。**不要用 md5 判断是否生效**；看 NEEDED、maps、日志 `dynamic_load_jsapi`、新功能的独有字符串或实际行为。
- 改了没生效时按顺序查：实际加载的库 → 进程/日志 → 新代码独有标记 → 数据库/配置是否被缓存或旧进程覆盖。
- **应用名**只来自根 `package.json` 的 `appName`；构建生成 `.falcon_/manifest.json` 和 amr 内 `manifest.json`，安装后平台写入 `packages.json`。改 `appName` 不改变 `appid`，数据保留。不要手写 `.falcon_/manifest.json`。
- **旧平台（cv182x）的 install.sh 不重启正在运行的 miniapp**，桌面/应用列表会缓存旧名字；改完 appName/安装后必须 `kill -9 miniapp` 或重启桌面，让新进程重新读取 `packages.json`。安装/重启/验证默认对**所有在用设备**一起做，不要只改一台。

## 2. 原生库：符号、线程、构建

- 构建开了 `-Wl,-unresolved-symbols=ignore-all`：声明了却没实现的函数会变成未定义符号，运行时闪退。新增/删除类必须同时写实现；析构函数必须有定义并停掉自己创建的线程。
- 符号检查必须针对未 strip 产物：`bash tools/tests/native_symbol_test.sh`；strip 后的 `.so` 会删掉 `.symtab`，查不出内部未定义符号。
- 析构要等正在进行的请求结束（取消位 + inflight 计数 + 超时）；跨线程标志用 `std::atomic`。
- 锁内只改内存，IO/落库/回调放到锁外。
- 两条分支共用的状态必须在共用入口初始化（例如流式收尾的 `responseStarted`）；不要靠加锁解决控制流问题。
- 改了原生代码要重编对应目标（`./tools/build.sh` 默认 cv182x，`./tools/build.sh --target y09` 为 Y09）；改 Rust libanki 另见第 7 节。

## 3. DeepSeek Messages / AI 模块

- **工具调用**：`content_block_start` 的 `input` 恒为空，参数在后续 `input_json_delta` 分片；按块 `index` 归集到 `content_block_stop` 再解析。
- `content_block_stop` 不是工具结果；`stop_reason: tool_use` 表示等客户端执行工具，不是本轮结束。
- **用量**：`message_delta.usage` 是最终全量；`input_tokens` 已含缓存命中，计费要拆开；展示时 `cache_read` 夹到不超过 `input_tokens`。
- **思考模式**：assistant 节点必须原样回放带 signature 的 thinking 块；非思考模式下剔除 thinking 块。
- 自定义工具只能在思考模式下和 `deepseek_web_search` 一起声明；否则 400。
- 客户端工具（`count_text` 等）续答必须复用发起调用的同一个 assistant 节点：原生层把后续 `raw_content_blocks` 作为新的 assistant 消息追加到该节点 `raw_blocks` 的 messages 转录（前面是 tool_use/tool_result 往返），`content/reasoning/toolCalls` 接着累计，`reasoningAt` 按累计思考字数计算；前端续答时用已有节点内容初始化流式状态，否则思考会裂成两个气泡或中途清空。细节见 [docs/ai-client-tool-inline.md](docs/ai-client-tool-inline.md)。
- 流式请求不要设 `CURLOPT_TIMEOUT`（会截断长回答），用 `CONNECTTIMEOUT`/`LOW_SPEED_*`。
- **AI 配置**在 `/userdisk/database/langningchen-ai.db` 的 `api_settings` 表（api_key、base_url、model、system_prompt 等）；会话在 `conversations`/`conversation_nodes`。API key/密码不得进入源码、构建产物、日志或文档。
- 跨设备复制凭据：pull 设备2 AI DB → 把设备1 的 `api_settings` 整行写入 → push → 重启 miniapp → 在 `aiSettings` 验证。保留还是删除会话由需求决定；清历史就删两张会话表、保留 `api_settings`。
- AI 模块是惰性初始化的；没有会话时首次使用会自动新建一个空的“默认对话”。删完会话后不要再打开 AI 页确认再留着，否则会看到一个全新的默认会话。
- 外部改 DB/config 后必须重启 miniapp 才生效（config 在进程启动时缓存）。

## 4. 设备调试与数据库

- 唯一可靠日志是 `/userdisk/langningchen-debug.log`（DebugLog，2MB 滚动）；平台日志在 `/userdata/applog/DictPen_*.log`，`console.warn` 才会进 applog。
- 设备没有 getevent/input/strace/调试器；触摸注入对 `axs_ts` 无效。能用的是 `miniapp_cli start <appid> <page>`、`miniapp_cli capture`（设备2）、设备1 fb0 导出、`kill -9 miniapp`（父进程 `runDictPen` 会拉起）。
- 设备1 截图：fb0 172x1120 BGRA，旋转 90°，虚拟 fb 含左右两块 560x170，取当前页面所在半块；用 `bgra:` 读取。设备2：先 `hal-screen on`，`miniapp_cli capture` 得到 640x172 PNG。
- **不要在设备上写 SQL**（sqlite3 版本/排序规则不匹配；Anki 库还依赖 `unicase` 排序规则）。pull 到主机用 Python 处理，再 push 回去。
- 外部改 DB 时：可在 miniapp 运行时 push（新进程重启后读新文件），然后 `kill -9`；要确认 DB 值就 pull 检查。改 `wpa_supplicant.conf` 等系统文件先备份。
- 迁移必须幂等且每条规则有独有标记；`saveConversation()` 是全删再全插，必须跳过空节点。
- Anki 配置在 `langningchen-anki.db`（syncUrl/syncEmail/sessionToken/画板/跑马灯配置等）；集合在 `anki_collection.db`。安装 amr 不会清 `/userdisk/database`。

## 5. 前端（Weex / Vue）

- QuickJS 没有 `require()`，资源/组件用静态 import；Weex 不渲染 gradient/image/background-image；Less 不支持 gap；不支持 `margin-left: auto`（用 flex-end）。
- 页面/组件之间的注册写在页面 `.vue` 的 `<script>` 里；写在 `.ts` 里可能被当成原生标签并被 tree-shake。
- 模板里调用的方法会在 `$forceUpdate` 时重算，重逻辑要缓存（如 `flowCache`）。
- `richtext` 在这台设备不渲染；行内富文本用 `flex-wrap` 的多个 `<text>`，按字/词切开防止整块跳行；链接不可点击，正文附 URL；勾选框用 `[x]`/`[ ]`；气泡要有确定宽度，`width: 100%` 才会撑开。
- `scroller.scrollTo` 不是 API，用 `scrollToElement(ref, ...)`。
- 流式占位替换最后一条 assistant 时，先 `refreshMessages()` 再继续生成；数字格式化用 `Number.isFinite()`，不要用 `||` 兜底；校验函数不要抛异常（会静默丢输入），留空要合法。
- **绝对定位**相对最近的 positioned 祖先。页面侧栏必须放在页面根容器下（如 `.container` 的直接子级），不要放进带顶栏之后的 `.content` 里，否则会出现顶部留白。侧边按钮统一用同一个 class；不要给单个状态按钮另设背景色（例如“解”曾多出 `#555`，已统一为 `#333`）。
- Toast 用 `width: 100%` 适配宽屏；每排按键总宽不能超出视口。

## 6. 触摸、画板与取色器

- **事件坐标**：`pageX/pageY` 是相对监听触摸的组件的局部坐标（libfalcon 里 `offsetLocation(-child.left, -child.top)`，没有加 `getScreenX`）。hit-test 用局部坐标，不要拿页面绝对坐标比较；触摸监听只绑到真正需要的小组件，不要铺满全屏再按局部坐标判断。
- 画板 `.board-touch` 的局部坐标就是 0..528/0..170 画布坐标，不要再减 `boardLeft/boardTop`；画布贴左上不居中。
- ColorPicker `.color-square` 是 138x138（彩色区 128x128 内缩 5px，给 10x10 cursor 留边）；cursor 坐标 `pickerX*128`/`pickerY*128`；`resolveColorSquarePoint` 兼容局部与绝对坐标。宽屏时容器整体平移，但事件坐标仍是局部 0..138。
- **半透明笔迹**不能边画边往同一张画布逐段叠圆帽（会出一串深点），但整条路径只描一次又会在同一处反复涂时不叠色。做法：底图 + 透明覆盖层；半透明笔迹切成若干绘制段（`src/utils/strokePasses.ts` 纯逻辑，有单测）：段内按单条路径一次描边，重访检测必须在**线段中间**切线，段间用 butt 端面共线拼接、只在整条笔迹首尾补半圆圆帽（用 round 帽会在每段接缝叠出深点）；重访判断的累计距离按采样点位置算（按线段终点算会让长线段在 t=0 把起点自己误判成重访，每段都切出深点）；当前段状态增量维护，每帧重绘各段到覆盖层，抬手按相同分段合并到底图；`redraw()` 跳过当前 `drawingStroke`；覆盖层创建失败回退逐段绘制；新落笔若覆盖层有残留先 `redraw()` 合回。
- **画板性能**：不透明笔/橡皮直接增量画到底图，不走覆盖层；半透明笔只把**当前段**画在覆盖层上，切分时旧段立刻落到底图，`touchmove` 重绘用 ~24ms 节流合并，采样步长按笔宽取 1.6~4 屏幕像素，`drawPass` 内联坐标变换避免逐点建对象并按屏幕距离抽稀密集点；平移/缩放用 ~32ms 节流且抬手时补一次完整重绘，已完成笔迹的分段结果缓存在不可枚举属性上避免每次 redraw 重算；`strokes`/`activeTouches`/`activePassState` 等高频对象不能从 `vue` import `markRaw`（构建期 vue 模块被 shim 掉，未知导入会丢失并导致运行时报错），用本地打 `__v_skip` 的辅助函数避开响应式代理。
- **子组件 mounted 早于父组件赋值**时，只在子组件 mounted 初始化会停在默认值（ColorPicker 一直显示白色）。给 prop 加 watcher；自身 emit 的回写用 `lastEmitted` 去抖，避免覆盖用户选择。
- 画板页面、调色盘、牌组页都可能有“右侧按钮列”；统一复用页面根级 `.side-col` + `.side-btn` 样式。

## 7. Anki

- 后端是 `/userdisk/libanki.so`，按设备编：设备1 glibc，设备2 uClibc。`libanki_rs/tools/build.sh y09` 出 `libanki-y09.so`（uClibc），`build.sh armv7` 出 glibc 版；**安装 amr 不会更新 libanki**，要单独 push `/userdisk/libanki.so` 并重启。
- 设备2 的 libanki 依赖 `libgcc_s.so.1/libc.so.0/ld-uClibc.so.1`，没有 libm/libpthread 等独立库。
- **官方同步**默认 `https://sync.ankiweb.net/`，meta 会 308 到分片（如 `sync26.ankiweb.net`）。normal sync 内部处理重定向；`FullUploadOrDownload` 不处理，直接向旧地址 POST 会拿 303、响应缺 `anki-original-size`，报 `missing original size`。修复：`libanki_rs/src/rpc.rs::full_sync` 先用只读 meta 请求（`HttpSyncClient` 的 `SyncProtocol::meta`，只跟随 308 Location）取新地址；**不能用 `sync_collection` 探 meta**——它会执行一次普通同步并把本地未同步作答上传，导致随后的强制下载把本地改动又下回来。
- 同步登录 `Anki.syncLogin(url, email, password)` 的 JS 桥要求非空 url；`ankiSettings` 在服务器为空时填默认官方地址 `https://sync.ankiweb.net/`。同步设置保存在 `langningchen-anki.db` 的 config（syncUrl/syncEmail/sessionToken 等），重装后保留。
- 性能：Rust 后端很快，慢点通常在 C++（-O2 已恢复）和前端重复全量统计。`getDecks` 默认走缓存，主页用 `getDecks(force, allowStale)` 先返回旧结果再刷新；任何写操作（作答/撤销/同步/预设等）必须让缓存失效；revlog 今日/累计计数增量更新，异常回退全量；配置读写内存缓存 + 写透。保留 `anki-call/anki-rpc/anki-rust:decks-phase` 埋点，方便定位。实测数据见 docs。
- Anki 仅同步集合、不同步媒体；先检查笔记是否真的含图片/音频，再判断是否需要媒体同步。
- 牌组页“解”按钮只在 `buriedCount > 0` 时出现；设备2 的埋葬卡在“及时雨词汇”子牌组，默认 A1 牌组没有。

## 8. 双设备与构建

| | 设备1（旧） | 设备2（Y09） |
|---|---|---|
| serial | `7E82400008708261` | `7F82700009702919` |
| 平台 | Cvitek cv182x | Rockchip RV1106 |
| libc | glibc | uClibc-ng |
| 视口 | 560x170 | 640x172 |
| 原生库 | glibc，加载 pkg 解出的库 | uClibc，只有 pkg 解出的库 |
| libanki | glibc `/userdisk/libanki.so` | uClibc `/userdisk/libanki.so` |

- 所有 adb 命令必须 `-s <serial>`；设备2 没有 `pidof`，用 `ps | awk ...` 找 miniapp。设备2 rootfs 是 erofs ro，但 root 可 bind mount。
- **设备操作默认对两台一起做**：安装、改名、改配置、重启、验证都覆盖设备1/2（除非需求明确限定一台）；验证也要两台都看。
- 构建：`./tools/build.sh`（cv182x）；`./tools/build.sh --target y09`（uClibc，工具链都在项目目录内：`jsapi/toolchains/arm-glibc219`（cv182x，glibc 2.19 sysroot 包装）/ `jsapi/toolchains/armv7-eabihf--uclibc--stable-2021.05-1`，sysroot 在 `jsapi/include/y09`、`jsapi/lib/y09`）。Y09 产物放 `libs-y09/`，不要放 `libs/`（`copyDir('libs')` 会把它带进 cv 包）。
- CMake 默认 `Release`（`-O2`）；只有显式 `-DCMAKE_BUILD_TYPE=Debug` 才回到 `-O0`。
- 设备2 的 WiFi 默认可能没连；可从设备1 `wpa_supplicant.conf` 复制 network 块（先备份），`wpa_cli reconfigure/select_network/set_network priority/save_config`。平台 `sys_config.conf` 里的 `wifiSsid` 可能是旧值，不影响实际连接。
- 640x172 适配：运行时视口用 `getViewportWidth/Height`（`$falcon.env` → WXEnvironment → window → 兜底 560x170）；560 路径保持原常量、像素级不退化，只有 `width > 560` 走宽屏分支。详见 docs。
- 极暗模式：只压硬件背光，不能用页面 opacity/遮罩；实现细节和风险见 [docs/extreme-dim.md](docs/extreme-dim.md)。
- IME：最长音节 6（`zhuang`/`chuang`/`shuang`）；多拆分要枚举（`xian`=xian/xi|an），排序按消耗字母数、词频；用户词频必须能越过内置同桶最高频；拆分/纠错逻辑抽成纯函数便于单测；候选覆盖在按键上，只能数字/空格/回车选，560x170 最多 4 排（5 排只有 34px 高）。

## 9. 测试与提交前检查

- 全量测试：`./tools/test.sh`；原生符号：`bash tools/tests/native_symbol_test.sh`。
- 改了行为就更新断言，不回退功能；新增能力优先补不依赖设备的纯逻辑单测（如视口/取色布局、IME 拆分）。
- 改原生代码：重建对应目标 + 符号检查；改 Rust libanki：重编对应 libanki 并单独推送。
- 改 UI：重建两个 amr（设备1/2 都要装），按需要用 `miniapp_cli start` 打开相关页面截图验证；涉及设备数据时先备份/确认 DB 状态。
- 提交前清理临时测试代码、临时 config flag、临时截图和测试数据；不要把 API key/密码/会话写进源码、构建产物、日志或文档。

## 10. 工作方式

- 先看证据再改代码；把请求体/响应头直接重放（curl）以区分客户端/服务端问题；不要在没验证时声称修好。
- 临时改默认值/开关做验证后要还原；临时测试代码必须删除，最终包和源码里都不应残留标记。
- 文档分工：AGENTS 只留抽象经验与约定；过程、命令、实测、设备当前状态放 `docs/`。新增经验先问“能否抽象成一条可复用规则”，不要把一次操作日志贴进来。
- 用户反馈设备问题时，要覆盖所有设备并结合运行中的进程/缓存判断，不要只看文件内容就宣称已生效。
