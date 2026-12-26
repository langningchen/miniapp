# 极暗模式（背光 raw 控制 + 系统调光接管）

本文是 `AGENTS.md` 第十七章的实现细节留档；AGENTS 只保留结论。

## 原理

- 硬件背光 `/sys/class/backlight/backlight/brightness` 的 raw 值范围 0..max（max=255）；raw=1 约 0.4% PWM，是允许的最低非熄屏档；写 0 会熄屏。
- 系统亮度由 `hal-screen` 管理：`/userdata/cfg/sys_config.conf` 的 `brightness`（0..100）映射到 raw；空闲 30s `hal-screen down`（raw→5）、60s `hal-screen off`，输入/唤醒 `reset`/`restore` 恢复系统亮度。
- 因此不能只在页面上反复写 raw=1：系统会写回 5/68，导致闪烁；也不能用页面黑色遮罩替代（用户要求压硬件背光，不是压内容）。

## 实现（原生模块 Brightness）

- `jsapi/src/Brightness/JSBrightness.*`：
  - `getState()` 读 raw/max；`setBrightness(value)` 一次性写 raw。
  - `holdBrightness(value)`：
    1. 备份 `/usr/bin/hal-screen` 到 `/userdisk/extreme_dim/hal-screen.real`；
    2. 写 wrapper `/userdisk/extreme_dim/hal-screen` 并 `mount --bind` 到 `/usr/bin/hal-screen`；
    3. 首次开启记录 `saved_sys`（系统亮度）和 `saved_raw`（当前 raw），写目标值 `target`；
    4. 系统亮度设到最低 1%（raw=5），再写 raw 目标值；
    5. 250ms watcher 直接写 sysfs 兜底。
  - `releaseBrightness()`：删除 target、卸载绑定，按 `saved_sys` 恢复系统亮度并写回 `saved_raw`，清理 saved 文件；页面随后还会 `setBrightness`。
- wrapper 行为：`down/restore/set` 只写回 target；`reset` 在屏幕已亮时写 target，灭屏时先调原程序开屏再写 target；`on/switch/keep` 调原程序后写 target；`off` 透传。
- 不能依赖 `hal-screen` 的退出码（成功也可能非 0），必须回读系统亮度确认。
- `/userdisk/extreme_dim/hal-screen.real` 是原程序备份，不要删除；不要删了备份再挂 wrapper。
- 根文件系统是 erofs ro，但 root 有 `CAP_SYS_ADMIN`，可以 bind mount；重启后挂载消失，首页 `mounted` 的 `holdBrightness` 会重新安装。
- 页面 `src/pages/extremeDim/extremeDim.vue`：开启默认 `current/4`（至少降 1），滑块 1..max 继续调；恢复时 `releaseBrightness()` 并写回 `savedRaw`；离开页面保持极暗。

## 风险与恢复

- 模式激活时进程被杀：wrapper 和目标文件会保留，背光保持极暗，开屏/熄屏仍正常；重新打开应用或重启可恢复。
- 模式期间系统亮度被设为 1%，恢复时按 `saved_sys` 写回。
- 截图：`docs/images/extreme-dim-home.png`、`docs/images/extreme-dim.png`、`docs/images/extreme-dim-on.png`。
