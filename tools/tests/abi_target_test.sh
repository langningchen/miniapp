#!/bin/bash
# 检查两个设备的原生库产物是否指向了正确的 C 运行库。
#
# 设备1（cv182x）：glibc -> NEEDED 里应有 libc.so.6，不能混入 uClibc 的 libc.so.0。
# 设备2（y09）  ：uClibc -> NEEDED 里应有 libc.so.0，不能有 glibc 的 libc.so.6 /
#                ld-linux-armhf.so.3 / libm.so.6。装错库会导致 dynamic_load_jsapi
#                报 `ERROR:File not found:dlopen`（uClibc 对缺依赖的报错）。
#
# 用法：tools/tests/abi_target_test.sh [cv182x.so] [y09.so]
set -u
cd "$(dirname "$0")/../.."
CV_SO=${1:-libs/libjsapi_langningchen.so}
Y09_SO=${2:-libs-y09/libjsapi_langningchen.so}
READELF=${READELF:-readelf}
FAILED=0

check_needed() {
    local so="$1" kind="$2"
    if [ ! -f "$so" ]; then
        echo "SKIP: $so 不存在"
        return 0
    fi
    local needed
    needed=$($READELF -d "$so" 2>/dev/null | grep NEEDED || true)
    if [ -z "$needed" ]; then
        echo "FAIL: 读不出 $so 的 NEEDED"
        FAILED=1
        return 0
    fi
    if [ "$kind" = cv182x ]; then
        if echo "$needed" | grep -q 'libc\.so\.6'; then
            if echo "$needed" | grep -q 'libc\.so\.0'; then
                echo "FAIL: $so 同时依赖 glibc 和 uClibc"
                FAILED=1
            else
                echo "PASS: $so 是 cv182x(glibc) 产物"
            fi
        else
            echo "FAIL: $so 缺少 libc.so.6（不是设备1的 glibc 产物？）"
            echo "$needed"
            FAILED=1
        fi
    else
        local bad=0
        for reject in 'libc\.so\.6' 'ld-linux-armhf\.so\.3' 'libm\.so\.6'; do
            if echo "$needed" | grep -q "$reject"; then
                echo "FAIL: $so 依赖了 glibc 的 $reject"
                bad=1
            fi
        done
        if ! echo "$needed" | grep -q 'libc\.so\.0'; then
            echo "FAIL: $so 缺少 libc.so.0（不是设备2的 uClibc 产物？）"
            bad=1
        fi
        if [ "$bad" = 0 ]; then
            echo "PASS: $so 是 y09(uClibc) 产物"
        else
            echo "$needed"
            FAILED=1
        fi
    fi
}

check_needed "$CV_SO" cv182x
check_needed "$Y09_SO" y09
exit $FAILED