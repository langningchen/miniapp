# 双指触控支持：驱动重建与画板手势总结

本文记录 2026-12-19 为有道词典笔重建 axs_ts 双指触控驱动、以及 miniapp 画板接入双指手势的完整过程、代码改动和踩坑经验。

设备基线：

- 固件 4.7.9，内核 4.19.164-tag--g4584812ba2ce-dirty，ARMv7
- 原始驱动：/lib/modules/axs_ts.ko，md5 807025da2e5ca4ea6be9be1e7c322b7f
- 恢复备份：/home/langningchen/dictpen-recovery 与设备 /userdisk/recovery
- rootfs 全程未修改；双指驱动通过 /userdisk/skip_re/skip_login.sh 开机替换

## 1. 结果概览

| 层次 | 结果 |
| --- | --- |
| 内核驱动 | AXS_MAX_TOUCH_NUMBER=2 重新编译 axs_ts.ko；evtest 可见 ABS_MT_SLOT 0/1 和两个 tracking ID |
| 输入范围 | 与原版一致：ABS_MT_POSITION_X 0..170、ABS_MT_POSITION_Y 0..560 |
| 持久化 | 开机 hook 取消原版 ESD work、卸载原版模块、加载双指模块，并重启输入消费者 |
| miniapp 画板 | 笔/擦工具支持双指缩放与平移（「移」工具已移除）；双指按下会取消当前笔画 |
| 调色盘 | 256 个方格改为连续方形取色盘：横向色相、纵向明度，支持触摸拖动 |
| 可回退性 | 删除 /userdisk/skip_re/skip_login.sh 并重启即可恢复原版单点驱动 |

## 2. 驱动层：axs_ts 重建为双 slot

### 2.1 源码与构建环境

- 驱动源码：/home/langningchen/axs-build/src
  - 来源：harryjph/ugreen-frontpanel 的 axs-touch，适配 Linux 4.19
  - 关键文件：axs_core.c、axs_core.h、axs_i2c.c、axs_spi.c、axs_upgrade.c、axs_download.c、axs_gesture.c、axs_esd.c
- 内核源码：/home/langningchen/kernel/linux-4.19.164
- 工具链：/home/langningchen/toolchains/armv7-eabihf--glibc--stable-2024.02-1/bin/arm-buildroot-linux-gnueabihf-
- host 工具：/home/langningchen/hosttools/root/usr/bin（bison/flex/m4）
- 卸载辅助模块：/home/langningchen/axs-build/cancel/axs_cancel2.ko
- 最终模块归档：/home/langningchen/dictpen-recovery/axs_ts.multitouch.ko（md5 ceae51fe76591420bc22e92b6228926b）
- 最终辅助模块归档：/home/langningchen/dictpen-recovery/axs_cancel2.ko（md5 a8a111d13350b3cb6dea5034a1112711）

构建命令：

```sh
export PATH=/home/langningchen/hosttools/root/usr/bin:$PATH
export BISON_PKGDATADIR=/home/langningchen/hosttools/root/usr/share/bison
export M4=/home/langningchen/hosttools/root/usr/bin/m4
export ARCH=arm
export CROSS_COMPILE=/home/langningchen/toolchains/armv7-eabihf--glibc--stable-2024.02-1/bin/arm-buildroot-linux-gnueabihf-
make -C /home/langningchen/kernel/linux-4.19.164 M=/home/langningchen/axs-build/src modules KBUILD_MODPOST_WARN=1
```

### 2.2 关键根因

#### ① AXS_MAX_TOUCH_NUMBER 是编译期上限

原版 axs_core.h：

```c
#define AXS_MAX_TOUCH_NUMBER 1
```

它同时决定：

- events[AXS_MAX_TOUCH_NUMBER] 数组大小
- input_mt_init_slots() 的 slot 数
- 解析循环上限和 pointid 检查

固件实际会上报 point_num=1 或 point_num=2。原版上限为 1 时，pointid(1) 会被拒绝，point_num=2 被截断；这正是早期 evtest 能收到部分事件、但滑动/双指无反应的直接原因。

修复：

```c
#define AXS_MAX_TOUCH_NUMBER 2
```

point_buf 仍为 15 字节，正好覆盖 2 点：2 * AXS_ONE_TCH_LEN + 3 = 2 * 6 + 3 = 15。

教训：不要只改 input_mt_init_slots 或运行时变量；events[] 等数组是宏在编译期展开的，只改运行时上限会导致 2 点事件写穿 events[1]，触发内核 oops。

#### ② 内核 ABI / 结构体布局必须和原模块一致

原版模块的 struct module 为 384 字节；若内核配置不一致会变成 448 字节，加载后显示 [permanent]，无法 rmmod。同时 struct device 中 of_node 偏移也必须回到 0x17c，否则 probe 会访问错位。

最终匹配的内核配置要点：

- CONFIG_SLAB=y，CONFIG_SLUB 关闭
- CONFIG_ARM_UNWIND 关闭
- CONFIG_FTRACE / CONFIG_TRACING 关闭（否则缺少 kmem_cache_alloc_trace 符号）
- CONFIG_IOMMU_API、CONFIG_ARM_DMA_USE_IOMMU 关闭（of_node 偏移恢复 0x17c）
- CONFIG_PERF_EVENTS、CONFIG_HW_PERF_EVENTS、CONFIG_MODULES_TREE_LOOKUP 关闭（struct module 回到 384 字节）

检查方法：

```sh
readelf -sW axs_ts.ko | grep __this_module   # 应为 384
strings axs_ts.ko | grep vermagic=            # 应与设备内核一致
lsmod | grep axs_ts                           # 不应出现 [permanent]
```

#### ③ GPIO、IRQ 与 probe 一致性

- 从设备树按原模块方式解析 GPIO：touch,irq-gpio 与 touch,reset-gpio，使用 of_get_named_gpio_flags()
- IRQ 触发方式必须是下降沿 + oneshot：
  ```c
  request_threaded_irq(g_axs_data->irq, NULL, axs_ts_interrupt,
      IRQF_TRIGGER_FALLING | IRQF_ONESHOT, AXS_DRIVER_NAME, g_axs_data);
  ```
  /proc/interrupts 应显示 Edge；之前多加了 IRQF_TRIGGER_LOW 会导致电平触发异常。

#### ④ 原版 rmmod 崩溃：ESD delayed work 未取消

原版 axs_ts_remove 没有取消 ESD delayed work（struct axs_ts_data 的 esd_check_work 偏移 0x38，g_axs_data 在 .bss）。直接 rmmod 后约 0.5 秒，定时器访问已卸载模块地址，触发 PC is at (null)。

辅助模块 axs_cancel2.ko 通过 .bss 地址取全局指针并执行 cancel_delayed_work_sync：

```sh
base=$(cat /sys/module/axs_ts/sections/.bss)
insmod /userdisk/axs_cancel2.ko base=$base
rmmod axs_ts
```

先取消 ESD，再卸载原版模块；卸载后重新加载的模块的 remove 也应避免留下定时器。

#### ⑤ 输入坐标范围与原版保持一致

原版 axs_input_init：

| 事件 | 范围 |
| --- | --- |
| ABS_MT_POSITION_X (53) | 0..170 |
| ABS_MT_POSITION_Y (54) | 0..560 |
| ABS_MT_TOUCH_MAJOR (48) | 0..255 |
| ABS_MT_PRESSURE (58) | 0..255 |

源码仓库里的 SCREEN_MAX_X/Y 原为 258/960，和本机原版不一致；当前已改为 170/560，并移除原版没有注册的 ABS_X/ABS_Y。

原版还存在 g_axs_tp_dir 旋转分支：

```c
if (g_axs_tp_dir == 1) {
    x = events.y;
    y = 560 - events.x;
}
```

本机开机后 axs_tp_dir 的值是 0，因此走原始坐标；如未来换屏幕/旋转配置，需要补上该分支或通过 sysfs 设置。

### 2.3 双点协议示例

实际抓到的一帧双点数据：

```text
00 02 81 a2 00 50 5c 5d 80 dc 10 62 5d 5e b7
```

解析：

- buf[1] = 0x02：2 个触点
- 点 0：event=2，X = ((0x81 & 0x0f) << 8) + 0xa2 = 418，ID = 0，Y = 0x50 = 80
- 点 1：event=2，X = ((0x80 & 0x0f) << 8) + 0xdc = 220，ID = 1，Y = 0x62 = 98
- buf[14] = 0xb7：CRC 校验

### 2.4 最小功能裁剪

为了让新模块稳定 probe，当前最终模块关闭了：

- 自动固件升级（AXS_AUTO_UPGRADE_EN=0）
- ESD 检查（AXS_ESD_CHECK_EN=0）
- debug sysfs / procfs
- 手势/笔事件附加检查
- 调试打印（最终模块 AXS_DEBUG_LOG_EN=0，避免每次中断刷 dmesg）

> 带完整 debug/sysfs/ESD 的版本会在 probe 过程中崩溃；触控功能本身不依赖这些附加项。

## 3. 加载、持久化与回退

### 3.1 为什么热加载后界面没反应

这是这次最容易误判的问题：

- 界面实际消费触摸事件的是 /usr/bin/miniapp
- input-event-daemon 只负责空闲/唤醒，不是触摸事件的消费者
- 重新加载驱动后，miniapp 仍持有旧 event2 的已删除文件句柄：
  ```text
  /proc/<miniapp-pid>/fd/8 -> /dev/input/event2 (deleted)
  ```
- 所以即使 evtest 能抓到事件、input-event-daemon 也重启了，界面仍然收不到触摸

正确顺序：

```sh
rmmod axs_ts
insmod /userdisk/axs_mt.ko
sleep 1
/etc/init.d/S99input-event-daemon restart
kill -9 $(pidof miniapp)         # 关键：让 miniapp 重新打开 event2
# 父进程 /usr/bin/runDictPen 会自动拉起
```

验证：

```sh
pid=$(pidof miniapp)
ls -l /proc/$pid/fd/ | grep event2
# 应指向新的 /dev/input/event2，而不是 (deleted)
```

### 3.2 开机持久化 hook

设备文件：/userdisk/skip_re/skip_login.sh（chmod 755）

作用：

1. 写 /tmp/.usb_config、/tmp/.adbOn、/tmp/.adb_auth_verified，重启 S98usbdevice，保持 ADB/MTP 可用
2. 等待原版 axs_ts 和用户态启动
3. 读取 .bss 地址，加载 axs_cancel2.ko 取消原版 ESD work
4. rmmod axs_ts，加载 /userdisk/axs_mt.ko
5. 重启 input-event-daemon，kill -9 miniapp 让其重开 event2

当前脚本（主机归档：/home/langningchen/dictpen-recovery/skip_login.sh）：

```sh
#!/bin/sh
LOG=/userdisk/skip_re/axs_swap.log
exec >> "$LOG" 2>&1
echo "=== boot $(date)"
printf 'usb_mtp_en\nusb_adb_en\n' > /tmp/.usb_config
: > /tmp/.adbOn
: > /tmp/.adb_auth_verified
/etc/init.d/S98usbdevice restart >/dev/null 2>&1 &
sleep 2
base=$(cat /sys/module/axs_ts/sections/.bss 2>/dev/null)
echo "base=$base"
if [ -n "$base" ] && [ -f /userdisk/axs_cancel2.ko ]; then
    insmod /userdisk/axs_cancel2.ko base=$base
    echo "helper_insmod=$?"
    sleep 0.2
fi
if [ -f /userdisk/axs_mt.ko ]; then
    rmmod axs_ts
    echo "rmmod=$?"
    sleep 0.3
    insmod /userdisk/axs_mt.ko
    rc=$?
    echo "mt_insmod=$rc"
    if [ $rc -ne 0 ]; then
        insmod /lib/modules/axs_ts.ko
        echo "fallback_insmod=$?"
    fi
fi
sleep 2
/etc/init.d/S99input-event-daemon restart >/dev/null 2>&1 &
sleep 0.3
pid=$(pidof miniapp)
if [ -n "$pid" ]; then
    kill -9 $pid
    echo "killed miniapp $pid"
fi
echo "=== done $(date)"
```

设备上的最终文件：

| 文件 | md5 / 说明 |
| --- | --- |
| /userdisk/axs_mt.ko | ceae51fe76591420bc22e92b6228926b |
| /userdisk/axs_cancel2.ko | a8a111d13350b3cb6dea5034a1112711 |
| /userdisk/skip_re/skip_login.sh | 开机 hook，0755 |
| /userdisk/skip_re/axs_swap.log | 每次开机替换日志 |

重启验证日志应类似：

```text
base=0xbf015340
helper_insmod=0
rmmod=0
mt_insmod=0
killed miniapp 144
=== done
```

并有 /userdisk/axs_trace.log 的 probe:done。

### 3.3 回退与恢复

正常回退：

```sh
adb shell 'rm /userdisk/skip_re/skip_login.sh'
adb reboot
```

重启后 rootfs 里的原版 /lib/modules/axs_ts.ko 会被 S01panel 加载，恢复单点；rootfs 与 A/B 槽未被修改。如需彻底清理：再删除 /userdisk/axs_mt.ko、/userdisk/axs_cancel2.ko。

备份位置：

- 主机：/home/langningchen/dictpen-recovery
- 设备：/userdisk/recovery
- 含 system_a.img（md5 8cd4184023d2e3539fb4f7be50db2be5）、misc/ENV/boot/trust 和官方完整 OTA 4.7.9
- 原始模块：axs_ts.original.ko（md5 807025da2e5ca4ea6be9be1e7c322b7f）

## 4. miniapp 画板：双指手势

改动文件：

- src/pages/drawBoard/drawBoard.ts
- src/pages/drawBoard/drawBoard.vue
- src/pages/drawBoard/drawBoard.less

### 4.1 行为约定

在笔、擦工具下（「移」工具已移除）：

- 两指捏合/张开：以两指中点为锚点缩放画布，范围 0.25..8
- 两指整体移动：平移画布
- 双指按下时：取消正在进行的单指笔画（从 strokes 中移除，不进入 undo 栈）
- 双指过程中及双指抬起后仍有一指残留时：不再触发绘制/单指导航，直到全部手指抬起
- 「移」工具已移除；笔/擦的单指绘制保留，双指平移/缩放保留

### 4.2 状态与控制流

新增/使用的状态：

```ts
activeTouches: { [key: string]: Point } // 当前所有触点
gestureActive: boolean                  // 双指手势锁
pinchDist: number                       // 上一次两指距离
pinchLastMidX: number
pinchLastMidY: number
```

事件处理流程：

```text
touchstart
  updateActiveTouches(start)
  active >= 2 -> beginTwoFingerGesture(pts)
  gestureActive -> 忽略
  tool == move -> 记录单指平移起点
  （move 工具已从 UI 移除，该分支不再可达）
  否则 -> 开始一笔 drawingStroke

touchmove
  updateActiveTouches(move)
  active >= 2 -> updateTwoFingerGesture(pts)
  gestureActive -> 忽略
  tool == move -> 单指平移
  否则 -> 追加笔画点并 drawSegment

touchend / touchcancel
  updateActiveTouches(end)
  active == 0 -> resetGestureState + finishDrawingStroke
  active >= 2 -> 重新记录双指基准
  gestureActive -> 只清 panning，不恢复单指
  tool == move -> 继续单指平移
  否则 -> finishDrawingStroke
```

核心方法：

- touchDistance(pts)：欧氏距离，最小 1
- abortDrawingStroke()：取消当前笔画并从 strokes 删除，清空 pendingUndo
- beginTwoFingerGesture(pts)：置 gestureActive、取消笔画、记录初始距离和中点
- updateTwoFingerGesture(pts)：缩放 + 平移
- finishDrawingStroke()：把笔画推入 undoStack，清 redoStack
- resetGestureState()：全部手指抬起时清空手势状态

### 4.3 缩放/平移公式

以 mid 为两指中点：

```ts
const dist = touchDistance(pts);
const midX = (pts[0].x + pts[1].x) / 2;
const midY = (pts[0].y + pts[1].y) / 2;
const newScale = clamp(viewScale * (dist / pinchDist), 0.25, 8);
const actual = newScale / viewScale;
const dx = midX - pinchLastMidX;
const dy = midY - pinchLastMidY;
let vx = viewX + dx;
let vy = viewY + dy;
vx = midX - (midX - vx) * actual;
vy = midY - (midY - vy) * actual;
viewX = vx; viewY = vy; viewScale = newScale;
pinchDist = dist; pinchLastMidX = midX; pinchLastMidY = midY;
```

这样同时支持：

- 两指中点移动 -> 画布跟随平移
- 两指距离变化 -> 以当前中点为锚点缩放

### 4.4 Weex 触摸事件要点

drawBoard.ts 沿用 Weex 事件对象中的：

- e.touches：当前所有触点（用于重建 activeTouches）
- e.changedTouches：本次变化触点（没有 touches 时兜底）
- 触点 id：优先 identifier，其次 id，否则用数组下标
- 坐标：pageX/pageY、clientX/clientY 等，通过 pointOfTouch() 统一读取

实测平台的 JS 触摸层可以收到两个触点；驱动 evtest 中出现两个 slot 后，画板即可实现双指。

## 5. 画板：独立页面、预览列表与调色盘

原实现把调色盘、画板列表都做成 drawBoard 里的覆盖层，画板内也堆了很多按钮。现在的结构是三个页面：

- `drawBoard`：只负责画布、笔/擦工具、双指缩放/平移，以及「色」「板」入口
- `drawBoardStyle`：独立的颜色/粗细页面，系统返回一层回到画板
- `drawBoardList`：独立的画板列表页，每块画板显示缩略预览

![颜色页](./images/color-panel.png)

![画板列表](./images/board-list.png)

### 5.1 为什么改成独立页面

- 覆盖层不是页面，系统返回会直接把 drawBoard 整页退回 index，视觉上像「面板 + 画板」两层一起返回；用户明确要求**不要自己处理返回手势**，返回交给系统默认处理。
- 改成独立页面后，系统返回只弹出当前页面：颜色页 → 画板、画板列表页 → 画板，一层一层返回，不需要 `backpressed` / `navigateBack`。
- drawBoard 不注册任何返回手势；页面间的状态通过 `$falcon.trigger` 事件实时同步，样式持久化到 `drawBoardStyle`，画板数据在 `drawBoards`。

### 5.2 颜色页布局（drawBoardStyle）

- **没有标题栏**：原来的小色块 + `粗细 xxpx · #rrggbb` 标题行已删除
- **没有右侧当前颜色块**：右侧只保留纵向排列的 R/G/B/A 输入框
- 左侧：自绘的当前颜色/粗细预览圆点（保留；直径 `min(64, max(8, strokeWidth*2))`）+ 官方 FlSeekbar 粗细滑块（轨道高 20、滑块 30；轨道与滑块垂直居中）
- 中间：连续方形色盘，128 条垂直色相条 + 128 条水平明度遮罩条；位置 `left=216, top=21, size=128`
- 右侧：由标准组件 `ColorPicker` 渲染 R/G/B/A 四行纵向排列，支持 A 通道；点击文本框调用 `openSoftKeyboard(..., { numeric: true })`
- 颜色调整统一由标准组件 `ColorPicker`（`src/components/ColorPicker.vue`）负责；drawBoardStyle 只负责左侧圆点/粗细和持久化，颜色值统一为 `rgba(r, g, b, a)` 字符串
- 方形触摸用 `colorTouchActive` 锁：只有从方形内开始的触摸才更新颜色，方形外滑动不改色
- 每次颜色/粗细变化：`writeStyle` 持久化 + `$falcon.trigger('drawBoardStyle', { color, width })`，画板实时接收

![颜色页布局](./images/color-panel.png)

### 5.3 画板列表页（drawBoardList）

- 顶部有「新建画板」按钮；每行显示画板缩略预览、名称、当前标记和删除按钮
- 预览用 `<canvas>`：`ref` 为 `preview<id>`，宽 132 高 43；在 `mounted`/列表变化后延时 `drawPreviews()`，通过 `$refs['preview' + id]` 找到 canvas，再 `createCanvasContext(ref, 132, 43)`
- 预览绘制抽到 `drawBoardPreview()`（`src/utils/drawBoardStore.ts`）：按比例缩放到 132×43，背景 `#111111`，橡皮擦笔迹用背景色绘制
- 打开画板：写 `drawBoards` 的 `currentId` → `$falcon.trigger('drawBoardList', { currentId })` → `$page.finish()`
- 新建画板：生成空画板并命名为 `画板 N`，写入存储、选中、触发事件、返回
- 删除画板：从存储移除；若删的是当前画板，自动选择剩余第一块或设为无当前画板；列表里可连续删除
- 返回：系统默认返回，列表页退一层回画板，drawBoard 不处理返回

### 5.4 画板页精简（drawBoard）

- 工具只剩 **笔 / 擦** 两种；「移」工具已删除，单指平移分支不再可达，双指捏合缩放/平移保留
- 画板内只保留三个按钮：`笔/擦`、`色`、`板`；不再有放大、缩小、撤销、重做、清空、保存、新建、删除、关闭等按钮
- 不再有 panel / style 覆盖层；`色` 调 `$falcon.navTo('drawBoardStyle', ...)`，`板` 调 `$falcon.navTo('drawBoardList', ...)`
- 每完成一笔（`finishDrawingStroke`）自动 `saveCurrent(true)`；进入画板列表前也会再保存一次，保证列表预览是最新的
- drawBoard 监听 `drawBoardStyle` / `drawBoardList` 事件；从子页面返回时 `onPageShow` 重新 attach canvas 并重绘
- 半透明笔迹（alpha < 255）使用分段绘制（`src/utils/strokePasses.ts`）：连续段内单路径一次描边；新轨迹重新靠近本段较早位置（来回涂、绕圈、交叉）时在新线段的中间切线另起一段，段间 butt 端面共线相接、只在整条笔迹首尾补半圆圆帽，段间独立描边从而叠色且接缝不叠深点。注意重访排除距离要按采样点的累计路径长度判断，不能按线段终点（否则长线段 t=0 会把起点自己当成重访，每段都切出深点）。历史笔迹和重绘用 `splitStrokePasses()` 复算，当前笔迹用增量 `StrokePassState` 避免每帧重算。
- 画板卡顿优化：不透明笔/橡皮直接增量画底图；半透明笔只把当前段画在覆盖层（旧段在切分时落到底图），`touchmove` 重绘合并到 ~24ms 一次；采样步长 `max(1.6, min(4, 笔宽*0.35))` 屏幕像素；高频数组/状态用 `markRaw`，避免 Vue 深度响应式代理；`drawPass` 内联 `viewScale/viewX/viewY` 变换。
- 平移/缩放优化：`updateTwoFingerGesture` 不再每个事件同步 `redraw()`，改为 ~32ms 节流 + 抬手补一次完整重绘；已完成笔迹的 `splitStrokePasses` 结果缓存到笔迹对象的不可枚举属性（点数变化才失效）；`drawPass` 按屏幕距离抽稀（手势中 2.2px、静止 0.8px）。注意运行期没有 vue 模块（构建插件只 shim `defineComponent` 等少数 helper），`markRaw` 必须本地实现（给对象打 `__v_skip`），不能从 `vue` import，否则会整条导入被替换掉、运行时报 `markRaw is not defined`、画板整页空白。

### 5.5 标准颜色组件与跑马灯颜色

颜色调整已抽成可复用组件 `src/components/ColorPicker.vue`：

- 组件 props 为 `value`，接受 `#rrggbb`、`#rrggbbaa`、`rgb()`、`rgba()`；每次变化 `$emit('change', 'rgba(r, g, b, a)')`
- 组件内部是连续方形（128 色相条 + 128 明度条）+ 右侧 R/G/B/A 四行纵向输入；A 取 0~255，输出 alpha 0~1
- 方形触摸仍用 `colorTouchActive` 锁；组件根节点铺满页面，但 `.color-touch` 只覆盖方形区域（left=216/top=21/width=128/height=128），不再铺满全屏，避免遮挡 RGB/A 输入、A 滑块和父页面控件
- 复用时父页面的按钮/滑块仍建议放在 `<ColorPicker>` 之后；`.color-touch` 已只覆盖方形，不要用 z-index
- 组件注册写在页面 `.vue` 的 `<script>` 中（`components: { ColorPicker }`）
- 方形下边的可选 A 滑块（prop `alphaSlider` 默认 `true`；left=216/top=149/width=128/height=18，Seekbar length=110/handle=18、轨道 height=12）和画板粗细滑块都使用官方 `falcon-ui` 的 **FlSeekbar**（范围滑块）；黄色圆点是官方 Seekbar 手柄，不是自绘；轨道高度不能大于手柄高度，否则官方 `handle { bottom: 0 }` 会让黄色圆圈在轨道上偏下（粗细滑块轨道 height=20/手柄 30，A 滑块轨道 12/手柄 18）`falcon-ui` 的 FlSlider 是轮播，不是滑块。项目构建插件把所有裸包 import 当 external 且会报 `Please install the following dependencies`，因此把官方 seekbar 源码 vendored 到 `src/components/Seekbar.vue`（主题默认值内联、事件静态化、touch 兜底、handle 自身也绑 touch）；不要直接 `import ... from 'falcon-ui'`
- 预览色块（跑马灯前景/描边色块）使用 `#rrggbb` 不透明背景：Weex 视图的 `backgroundColor` 不接受 `rgba()`，动态 style 里同时写 `backgroundColor` + `opacity` 还会让空 div 直接消失；A 通道仍用于 canvas 的 `rgba()` 颜色
- 实测 Weex canvas 支持 `rgba()` 的 `fillStyle` / `strokeStyle`：在跑马灯里用半透明白填充 + 半透明红描边验证后已还原测试值

跑马灯颜色：

- 新增 `marqueeColor` 页面，复用 `ColorPicker`；左侧「前景」「描边」两个色块切换当前编辑对象，颜色互不影响
- **描边默认开启**：不再作为「描边」特效；每帧先按 `strokeWidth` 画 `strokeText`（描边色），再画填充文字（前景色）
- 前景色/描边色保存到 `marqueeSettings` 的 `foreColor` / `strokeColor`；描边粗细存在 `strokeWidth`（默认 4，0~64）
- 跑马灯侧边新增「描」按钮，用数字软键盘设置描边粗细；效果只剩「滚动 / 闪烁 / 彩虹 / 跳动」
- 旧数据迁移：没有 `strokeWidth` 时，旧 `effectIndex=3`（原描边）迁为 0（滚动），旧 `effectIndex=4`（原跳动）迁为 3（跳动）
- 旧数据只有 `colorIndex` 时，加载会迁移成 `foreColor = palette[colorIndex]`，描边默认白色
- 跑马灯 `色` 按钮改为打开 `marqueeColor` 页面（系统返回一层），不再循环调色板
- 去掉底部 `showInfo` 通知：切换笔/擦、跑马灯的颜色/速度/间隔/特效都不再弹底部提示（校验错误仍走 `showWarning`）

![跑马灯颜色页](./images/marquee-color.png)

### 5.6 截图验证


- fb0 是 **BGRA**（`fbset`：`rgba 8/16,8/8,8/0,8/24`）；用 `rgba:` 读会交换 R/B，看起来像缺 B 通道。正确：`convert -size 172x1120 -depth 8 bgra:screen.raw ...`
- 虚拟 framebuffer 172×1120 里有两块 560×170 画面，可能一块是当前页面、一块是旧帧；验证时**两块都看一下**，取当前页面对应的那块（不要只看固定的一半）
- 本次验证命令：
  ```sh
  convert -size 172x1120 -depth 8 bgra:/tmp/screen.raw -rotate 90 /tmp/full.png
  convert /tmp/full.png -crop 560x170+0+0 +repage /tmp/left.png
  convert /tmp/full.png -crop 560x170+560+0 +repage /tmp/right.png
  ```

## 6. 验证清单


### 驱动

```sh
lsmod | grep axs
# 应看到 axs_ts（新模块）和 axs_cancel2
grep axs /proc/interrupts
# 触发方式应为 Edge
grep -A10 'Name="axs_ts"' /proc/bus/input/devices
# 应为 event2
evtest /dev/input/event2
# 双指时可见 ABS_MT_SLOT 0/1、两个 tracking ID
cat /userdisk/skip_re/axs_swap.log
# helper_insmod=0 / rmmod=0 / mt_insmod=0
tail -20 /userdisk/axs_trace.log
# probe:done
pid=$(pidof miniapp); ls -l /proc/$pid/fd/ | grep event2
# 不是 (deleted)
```

驱动层实测数据：

- point_num=2 出现 170 次，point_num=1 出现 64 次
- invalid point_num(2) = 0，pointid(1) 报错 = 0
- evtest 看到 ABS_MT_SLOT 0/1，tracking ID 如 23/24

### miniapp 画板

1. 单指在「笔」下画线；画完一笔后切到别的页面再回来，笔迹应还在（自动保存）
2. 两指捏合/平移：画布缩放、平移；「笔」「擦」两种工具下都可用
3. 「笔」模式下第二指按下：当前笔画取消，不产生多余笔迹
4. 双指抬起后只剩一指：不误画，全部抬起后可重新开始
5. 画板内只有「笔/擦」「色」「板」三个按钮，没有放大/缩小/撤销/重做/清空/保存等按钮，也没有「移」工具
6. 点「色」：进入独立的颜色页（不是覆盖层）；按系统返回只退一层回到画板
7. 颜色页没有标题栏、没有右侧当前颜色块；左侧有自绘的当前颜色/粗细预览圆点和官方粗细滑块，中间是连续方形色盘，右侧 R/G/B/A 纵向排列，方形下边是 A 滑块；官方黄色圆形手柄应与轨道垂直居中
8. 在方形里拖动：色相/明度连续变化，圆点和 R/G/B/A 数值同步；在方形外滑动颜色不应改变（colorTouchActive 锁）
9. 点 R/G/B/A 数值框：打开项目自带数字软键盘（openSoftKeyboard numeric），输入 0~255 后颜色和方形光标同步变化；A 影响绘制透明度
10. 点「板」：进入独立的画板列表页，每块画板行都有缩略预览；按系统返回只退一层回画板
11. 在列表页点画板可打开、点「新建画板」创建空画板、点「删」删除；删除当前画板会自动切到剩余第一块或清空
12. 画板列表的预览应显示各画板实际笔迹；返回画板继续画，新笔迹自动保存后列表预览随之更新
13. 切换笔/擦不再弹出底部通知
14. 跑马灯点「色」进入跑马灯颜色页：左侧可在「前景」「描边」间切换，分别设置两种颜色；RGB/A 都可调；方形下边 A 滑块可拖动；系统返回只退一层
15. 跑马灯描边应默认一直显示（不再需要选「描边」特效）；前景色用于填充、描边色用于描边；A 通道影响透明度
15b. 跑马灯侧边「描」按钮可设置描边粗细（0~64），改完后描边宽度立即变化；效果列表只有滚动/闪烁/彩虹/跳动
16. 跑马灯调速度/间隔/效果不再弹底部通知

构建与部署：

```sh
./tools/build.sh
./tools/test.sh
bash tools/tests/native_symbol_test.sh
./tools/debug.sh deploy
# 部署后必须让 miniapp 重新加载：
adb shell 'kill -9 $(pidof miniapp)'
# 等待 3-5 秒后，miniapp_cli start 打开 drawBoard
```

## 7. 踩坑速查表

| 症状 | 真正原因 | 修复 |
| --- | --- | --- |
| 滑动无反应，evtest 只有部分事件 | AXS_MAX_TOUCH_NUMBER=1，pointid(1) 被拒 | 改为 2 重新编译 |
| rmmod 后约 0.5s 内核崩溃 | 原版 ESD delayed work 未取消 | 先用 axs_cancel2 取消再 rmmod |
| 模块 [permanent] 无法卸载 | struct module 大小不匹配 | 关闭 PERF_EVENTS/MODULES_TREE_LOOKUP 等，使 __this_module=384 |
| probe 崩溃/访问错位 | struct device.of_node 偏移不一致 | 关闭 IOMMU_API/ARM_DMA_USE_IOMMU，并匹配 SLAB/UNWIND 等配置 |
| 缺 kmem_cache_alloc_trace | 内核 TRACING/FTRACE 配置与原模块不同 | 关闭 FTRACE/TRACING |
| IRQ 异常 | 多了电平触发 | 只用 IRQF_TRIGGER_FALLING 和 IRQF_ONESHOT |
| 重载驱动后界面无反应 | miniapp 持有旧 event2（deleted） | kill -9 $(pidof miniapp)，由 runDictPen 拉起 |
| 重启后恢复单点 | rootfs 未改，只临时 insmod | 用 /userdisk 开机 hook 持久化 |
| 画板双指只识别到单指 | onBoardTouch* 只用 pts[0] | 用 activeTouches 双指分支 + 手势锁 |
| 双指缩放后单指误画 | 双指抬起后剩余手指触发新笔画 | gestureActive 锁到全部手指抬起 |
| 调色盘是一格一格的 | 用 256 个 .swatch 渲染离散色块 | 用连续色相条 + 明度条方形，触摸映射 HSL |
| 方形调色盘不显示，只有标题/预览 | 该 Weex 不渲染 CSS linear-gradient、image、background-image | 用 128 条颜色 div + 128 条遮罩 div 拼出连续方形 |
| 预览块/RGB 输入框/粗细条看不见 | 给样式面板子元素加了 z-index，在该 Weex 上会被隐藏 | 去掉子元素 z-index，用 DOM 顺序把触摸层放在视觉元素后、交互控件前 |
| 点一下调色盘面板就返回 | 误把打开面板那一下的 touchend/空白点击当成关闭 | 去掉关闭按钮和“点空白返回”，只保留方形内触摸，由系统返回手势离开 |
| 覆盖层返回了两层 | 调色盘/画板列表是 drawBoard 页内覆盖层，系统返回会直接弹掉整个 drawBoard | 改成 drawBoardStyle / drawBoardList 独立页面；系统返回每次只弹一层，drawBoard 不处理返回 |
| 在方形外滑动也会改颜色 | onColorTouch（touchmove）没有校验手势是否从方形内开始 | 加 colorTouchActive 锁；start 仅方形内置 true，end/cancel 清 false |
| RGB 文本框点不动/不弹键盘 | 用原生 `<input>`，这个 miniapp 不接管它的输入法 | 改成 text + @click + openSoftKeyboard(numeric) |
| 截图颜色缺 B 通道/红蓝互换 | fb0 实际是 BGRA，按 rgba 读会交换 R/B | 用 `bgra:` 读取；可见窗口是 170×560，rotate 90 后取右半 560×170 |
| 抓到的不是当前画面 | 虚拟 fb 含两块 560×170 缓冲，只有可见窗口那块是当前 | 按 fbset 的 visible 170×560 取旋转后右半，不要用左半 |
| 画板列表预览空白 | 动态 ref 没拿到 canvas，或未在渲染后 attach | `ref='preview'+id`，`mounted` 后延时 `drawPreviews()`，用 `createCanvasContext(ref,132,43)` 再 `drawBoardPreview` |
| 画板内按钮太多、平移工具多余 | 旧 panel 覆盖层集中了一堆按钮 | 只留「笔/擦」「色」「板」；颜色/列表独立成页；双指缩放/平移保留 |
| 颜色调整在各页面重复实现、只支持 RGB | 没有标准组件，也没有 A 通道 | 抽出 `ColorPicker` 组件，支持 R/G/B/A，输出 `rgba()`；drawBoardStyle 和 marqueeColor 共用 |
| 颜色组件复用时父级按钮点不到 | 组件内 `.color-touch` 全屏且 DOM 在后面 | 父页面的按钮/滑块放在 `<ColorPicker>` 之后；不要用 z-index |
| 切换工具/调亮度/换颜色底部弹通知很烦 | 到处 `showInfo` | 去掉这些 `showInfo`；只保留错误校验的 `showWarning` / `showError` |
| 跑马灯只有单个颜色，描边写死白色 | 旧实现用 palette 循环，描边硬编码 `#ffffff` | 新增 marqueeColor 页面，前景/描边分开存储 |
| 描边要选「描边」特效才出现，且粗细固定 4 | 描边被当成一种效果 | 描边默认开启，`strokeWidth` 可调（0~64），侧边「描」按钮设置；效果里移除「描边」 |
| A 通道滑块拖不动/被遮挡 | 全屏 `.color-touch` 盖住右侧，且手写滑块手柄不一定能触发父级 touch | `.color-touch` 只覆盖方形；A 滑块与粗细滑块改用官方 `FlSeekbar`（vendored 为 `Seekbar.vue`） |
| 官方黄色圆形手柄位置偏下 | 轨道高度大于手柄（36 > 30），官方 `.handle { bottom: 0 }` 使其底对齐 | 轨道 height 设为 20（A 滑块 12），容器高度=max(轨道,手柄)=手柄高度，手柄与轨道垂直居中；不要手写/删除官方手柄 |
| 预览色块消失/不显示 | Weex 视图 `backgroundColor` 不接受 `rgba()`；动态 style 同时写 `backgroundColor` + `opacity` 会让空 div 消失 | 预览用 `#rrggbb` 不透明背景，A 只用于 canvas `rgba()` |
| 直接 import `falcon-ui` 构建报 `Please install the following dependencies` | 构建插件把所有裸包 import 视为 external | 把官方 seekbar 源码 vendored 到 `src/components/Seekbar.vue`，用相对路径 import |

## 8. 文件索引

miniapp 仓库：

- src/pages/drawBoard/drawBoard.ts：画板绘制、双指手势、自动保存、子页面事件同步
- src/pages/drawBoard/drawBoard.vue：画板模板（只含笔/擦、色、板入口）
- src/pages/drawBoard/drawBoard.less：画板与侧边按钮样式
- src/pages/drawBoardStyle/：独立的颜色/粗细页面
- src/pages/drawBoardList/：独立的画板列表页与 canvas 缩略预览
- src/utils/drawBoardStore.ts：画板存储、样式读写、缩略预览绘制
- src/components/ColorPicker.*：标准颜色组件（方形 + R/G/B/A + A 通道）
- src/components/Seekbar.vue：vendored 自 falcon-ui 2.0.2 的 FlSeekbar（官方范围滑块），A 滑块与粗细滑块共用
- src/pages/marqueeColor/：跑马灯前景/描边颜色页（复用 ColorPicker）
- AGENTS.md：第十六节速查与本文链接
- docs/multitouch.md：本文
- docs/images/color-panel.png：调色盘最终布局截图（设备 fb0 抓取）
- docs/images/board-list.png：画板列表与缩略预览截图（设备 fb0 抓取）
- docs/images/marquee-color.png：跑马灯颜色页截图（设备 fb0 抓取）

驱动与设备侧（仓库外，同机保存）：

- /home/langningchen/axs-build/src：重建的驱动源码与构建产物
- /home/langningchen/axs-build/cancel：axs_cancel2.ko 源码与构建产物
- /home/langningchen/dictpen-recovery/axs_ts.original.ko：原版模块备份
- /home/langningchen/dictpen-recovery/axs_ts.multitouch.ko：最终双指模块
- /home/langningchen/dictpen-recovery/axs_cancel2.ko：最终辅助模块
- /home/langningchen/dictpen-recovery/skip_login.sh：开机 hook 备份
- /home/langningchen/dictpen-recovery/README.md：设备恢复与备份说明

## 9. 后续注意

- 本机 rootfs 未修改；如果做系统 OTA/rootfs 永久替换，需要重新验证模块与系统版本匹配，并保留原始备份。
- 当前新模块关闭了 ESD/自动升级/debug sysfs；如要恢复这些功能，需要逐项重新验证，避免 probe 崩溃。
- 原始驱动里有 g_axs_tp_dir 旋转分支；本机开机值为 0，所以当前不旋转。换屏或旋转配置时记得实现。
- 画板双指行为目前是缩放/平移；如果以后要两指同时各画一条线，需要把 gestureActive 分支改成按触点 ID 维护多条 drawingStroke，两者是不同交互，不能同时占用两指。
