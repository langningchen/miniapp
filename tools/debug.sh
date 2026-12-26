#!/bin/bash
# 设备调试助手：一键 部署 → 触发对话 → 取回原生日志。
#
# 之所以要有这个脚本：设备上没有 shell 可用，原生层的调试文件
# (/userdisk/langningchen-debug.log) 是唯一能看清 SSE 流的通道。
# 每次验证都要重复“部署、点几下、抓日志”，脚本化后能直接 diff。

set -e

cd "$(dirname "$0")/.."

ADB=${ADB:-adb.exe}
APP_ID=8001749644971196
LOG_PATH=/userdisk/langningchen-debug.log

case "${1:-}" in
    deploy)
        echo "[INFO] deploying $APP_ID"
        "$ADB" shell "miniapp_cli uninstall $APP_ID" >/dev/null 2>&1 || true
        "$ADB" push 8001749644971196.0_0_1.amr /userdisk/Favorite/dev.amr >/dev/null
        "$ADB" shell "miniapp_cli install /userdisk/Favorite/dev.amr" >/dev/null
        "$ADB" push libs/libjsapi_langningchen.so /userdisk/jsapi/libjsapi_langningchen.so >/dev/null
        "$ADB" shell "pkill -f /usr/bin/miniapp" >/dev/null 2>&1 || true
        sleep 2
        "$ADB" shell "miniapp_cli start $APP_ID" >/dev/null
        sleep 8
        echo "[INFO] deployed"
        # 平台会把 amr 里的 .so 复制成 libjsapi_langningchen_<hash>.so，
        # 这两个文件必须同源，否则又会出现“改了没生效”。
        "$ADB" shell "md5sum /userdisk/jsapi/libjsapi_langningchen.so"
        echo "[INFO] 若上方 hash 与 libs/ 不一致，说明设备还在跑旧库"
        ;;
    log)
        LINES=${2:-300}
        TMP=$(mktemp)
        "$ADB" pull "$LOG_PATH" "$TMP" >/dev/null 2>&1 || { echo "[ERROR] 设备上没有调试日志（还没触发过请求？）"; exit 1; }
        tail -n "$LINES" "$TMP"
        rm -f "$TMP"
        ;;
    raw)
        TMP=$(mktemp)
        "$ADB" pull "$LOG_PATH" "$TMP" >/dev/null 2>&1
        echo "[INFO] pulled to $TMP"
        ;;
    clear)
        "$ADB" shell "rm -f $LOG_PATH $LOG_PATH.1"
        echo "[INFO] cleared"
        ;;
    *)
        echo "usage: $0 {deploy|log [lines]|raw|clear}"
        exit 1
        ;;
esac
