#!/bin/bash

# Copyright (C) 2025 Langning Chen
#
# Install the built package on the pen over adb.
#
# 设备1（cv182x）：amr 安装后还需单独把 .so 推到 /userdisk/jsapi/（平台固定从该目录加载）。
# 设备2（y09）：平台把 amr 里的 libs/libjsapi_langningchen.so 解到
#   /userdisk/secondary/miniapp/data/mini_app/pkg/<appid>/a/libs/libjsapi_langningchen_<hash>.so
#   并从那里 dlopen；不存在 /userdisk/jsapi。安装后会校验解出的库，必要时覆盖推送。

set -e

APP_ID=8001749644971196
ADB=${ADB:-adb}
TARGET=${TARGET:-cv182x}
AMR_FILE=""
START_APP=""

function usage() {
    echo "usage: $0 [--target cv182x|y09] [--no-start] [amr-file]"
}

while [ $# -gt 0 ]; do
    case "$1" in
        --target)
            if [ -z "${2:-}" ]; then
                echo "[ERROR] --target requires a value (cv182x or y09)" >&2
                exit 1
            fi
            TARGET="$2"
            shift 2
            ;;
        --target=*)
            TARGET="${1#*=}"
            shift
            ;;
        --no-start)
            START_APP=0
            shift
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        -*)
            echo "[ERROR] unknown option: $1" >&2
            usage >&2
            exit 1
            ;;
        *)
            if [ -n "$AMR_FILE" ]; then
                echo "[ERROR] multiple amr files given" >&2
                exit 1
            fi
            AMR_FILE="$1"
            shift
            ;;
    esac
done

case "$TARGET" in
    cv182x)
        DEFAULT_AMR=dist/miniapp-arm-unknown-linux-gnueabihf.amr
        NATIVE_LIB=libs/libjsapi_langningchen.so
        DEFAULT_SERIAL=7E82400008708261
        ;;
    y09)
        DEFAULT_AMR=dist/miniapp-y09.amr
        NATIVE_LIB=libs-y09/libjsapi_langningchen.so
        DEFAULT_SERIAL=7F82700009702919
        ;;
    *)
        echo "[ERROR] unknown target: $TARGET (expected cv182x or y09)" >&2
        exit 1
        ;;
esac

if [ -z "$AMR_FILE" ]; then
    if [ -f "$DEFAULT_AMR" ]; then
        AMR_FILE="$DEFAULT_AMR"
    else
        AMR_FILE=$(ls -t *.amr 2>/dev/null | head -n 1)
    fi
fi
if [ -z "$AMR_FILE" ] || [ ! -f "$AMR_FILE" ]; then
    echo "[ERROR] no .amr package found, run the build first" >&2
    exit 1
fi

# ADB_SERIAL="" 可显式禁用 -s（只连一台设备时）。
SERIAL=${ADB_SERIAL-$DEFAULT_SERIAL}
function adb_run() {
    if [ -n "$SERIAL" ]; then
        "$ADB" -s "$SERIAL" "$@"
    else
        "$ADB" "$@"
    fi
}

if ! adb_run get-state >/dev/null 2>&1; then
    echo "[ERROR] adb device not available (target=$TARGET serial=$SERIAL)" >&2
    exit 1
fi

REMOTE=/userdisk/Favorite/$(basename "$AMR_FILE")

echo "[INFO] target=$TARGET serial=$SERIAL"
echo "[INFO] installing $AMR_FILE"

if [ "$TARGET" = "cv182x" ]; then
    adb_run push "$AMR_FILE" "$REMOTE"
    adb_run shell "miniapp_cli install $REMOTE"

    # 原生扩展不在 amr 包的管理范围内：平台固定从 /userdisk/jsapi 加载。
    # 打包进 amr 的 .so 不会被自动释放到那个目录，必须单独推送，
    # 否则设备会一直使用旧的 .so（曾因此误判“改动不生效”）。
    if [ -f "$NATIVE_LIB" ]; then
        echo "[INFO] pushing native extension to /userdisk/jsapi"
        adb_run shell "mkdir -p /userdisk/jsapi"
        adb_run push "$NATIVE_LIB" /userdisk/jsapi/libjsapi_langningchen.so
    else
        echo "[WARN] $NATIVE_LIB not found; skipping native push" >&2
    fi

    echo "[INFO] installed; restart the app to load the new native library"
    exit 0
fi

# ---- y09 ----
if [ ! -f "$NATIVE_LIB" ]; then
    echo "[ERROR] $NATIVE_LIB not found; run tools/build.sh --target y09 first" >&2
    exit 1
fi

TMP_DIR=$(mktemp -d)
trap 'rm -rf "$TMP_DIR"' EXIT

# 先在主机侧检查 amr 里打包的原生库：必须是 uClibc 目标（NEEDED libc.so.0），
# 避免把设备1 的 glibc .so（libc.so.6 / ld-linux-armhf.so.3）装到设备2。
AMR_LIB_TMP="$TMP_DIR/amr-lib.so"
if ! unzip -p "$AMR_FILE" libs/libjsapi_langningchen.so > "$AMR_LIB_TMP" 2>/dev/null || [ ! -s "$AMR_LIB_TMP" ]; then
    echo "[ERROR] $AMR_FILE does not contain libs/libjsapi_langningchen.so" >&2
    exit 1
fi
AMR_LIB_NEEDED=$(readelf -d "$AMR_LIB_TMP" 2>/dev/null | grep NEEDED || true)
if echo "$AMR_LIB_NEEDED" | grep -qE 'libc\.so\.6|ld-linux-armhf'; then
    echo "[ERROR] $AMR_FILE contains a glibc native lib (device1); refusing to install on y09:" >&2
    echo "$AMR_LIB_NEEDED" >&2
    exit 1
fi
if ! echo "$AMR_LIB_NEEDED" | grep -q 'libc\.so\.0'; then
    echo "[ERROR] $AMR_FILE native lib is not a uClibc (libc.so.0) library:" >&2
    echo "$AMR_LIB_NEEDED" >&2
    exit 1
fi
echo "[INFO] amr native lib check ok: uClibc, md5=$(md5sum "$AMR_LIB_TMP" | awk '{print $1}')"

adb_run push "$AMR_FILE" "$REMOTE"

echo "[INFO] uninstalling $APP_ID"
adb_run shell "miniapp_cli uninstall $APP_ID" >/dev/null 2>&1 || true

echo "[INFO] installing $AMR_FILE on device"
adb_run shell "miniapp_cli install $REMOTE"

PKG_LIBS=/userdisk/secondary/miniapp/data/mini_app/pkg/$APP_ID/a/libs
echo "[INFO] checking platform-extracted native lib under $PKG_LIBS"

REMOTE_LIB=""
for _ in 1 2 3 4 5 6 7 8 9 10; do
    REMOTE_LIB=$(adb_run shell "ls $PKG_LIBS 2>/dev/null | grep '^libjsapi_langningchen.*\\.so$' | head -n 1" | tr -d '\r')
    [ -n "$REMOTE_LIB" ] && break
    sleep 1
done

if [ -n "$REMOTE_LIB" ]; then
    # 平台解库时会重写 SONAME（变成 libjsapi_langningchen_<hash>.so）并补 RUNPATH，
    # 所以解出的文件与本地 .so 的 md5 必然不同（实测 7.6MB -> 11.6MB）。
    # 不能做 md5 对比/覆盖；拉回来检查 NEEDED 是否仍是 uClibc 即可。
    EXTRACTED_TMP="$TMP_DIR/extracted-lib.so"
    if adb_run pull "$PKG_LIBS/$REMOTE_LIB" "$EXTRACTED_TMP" >/dev/null 2>&1; then
        EXTRACTED_NEEDED=$(readelf -d "$EXTRACTED_TMP" 2>/dev/null | grep NEEDED || true)
        if echo "$EXTRACTED_NEEDED" | grep -qE 'libc\.so\.6|ld-linux-armhf'; then
            echo "[ERROR] platform-extracted $REMOTE_LIB is a glibc lib; refusing" >&2
            exit 1
        fi
        if ! echo "$EXTRACTED_NEEDED" | grep -q 'libc\.so\.0'; then
            echo "[ERROR] platform-extracted $REMOTE_LIB is not a uClibc library:" >&2
            echo "$EXTRACTED_NEEDED" >&2
            exit 1
        fi
        rm -f "$EXTRACTED_TMP"
    else
        echo "[WARN] failed to pull extracted lib for inspection; continuing" >&2
    fi
    echo "[INFO] platform extracted native lib: $PKG_LIBS/$REMOTE_LIB (uClibc)"
else
    # 兜底：平台没有解出库时，把本地 y09 .so 推到 app libs 目录（保持
    # libjsapi_langningchen*.so 命名），启动后仍需用 maps/日志确认是否被加载。
    echo "[WARN] platform did not extract native lib; pushing fallback: $PKG_LIBS/libjsapi_langningchen.so" >&2
    adb_run shell "mkdir -p $PKG_LIBS"
    adb_run push "$NATIVE_LIB" "$PKG_LIBS/libjsapi_langningchen.so"
fi

if [ "$START_APP" != "0" ]; then
    echo "[INFO] starting $APP_ID"
    adb_run shell "hal-screen on >/dev/null 2>&1 || true; miniapp_cli start $APP_ID"
    sleep 5
    LOADED=$(adb_run shell 'grep -h "libjsapi_langningchen" /proc/*/maps 2>/dev/null | grep -v deleted | awk "{print \$6}" | sort -u' | tr -d '\r')
    if [ -n "$LOADED" ]; then
        echo "[INFO] native lib mapped in miniapp process:"
        echo "$LOADED" | sed 's/^/  /'
    else
        echo "[WARN] native lib not found in miniapp maps yet; check /userdata/applog/DictPen_*.log" >&2
    fi
    echo "[INFO] installed and started"
else
    echo "[INFO] installed; start the app to load the new native library"
fi
