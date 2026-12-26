#!/bin/bash
# 链接完整性检查：确保本项目自己声明的函数都有定义。
#
# -Wl,-unresolved-symbols=ignore-all 会把漏实现的函数静默放行，
# 运行时调用即跳转到空地址（表现为随机闪退、退出应用时重启），
# 因此必须显式校验。
#
# 注意：必须检查未 strip 的构建产物（jsapi/build/*.so）。
# strip 之后 .symtab 被删掉，只剩 .dynsym，而项目内部的未定义符号
# 是 LOCAL 绑定的，不会出现在 .dynsym 里——检查 strip 版本等于什么都没查。

set -e
cd "$(dirname "$0")/../.."

SO=${1:-jsapi/build/libjsapi_langningchen.so}
NM=${NM:-nm}

if [ ! -f "$SO" ]; then
    echo "SKIP: $SO 不存在（先构建原生库）"
    exit 0
fi

# 从源码里收集本项目定义的类名，用来判断哪些未定义符号属于“自己的”。
CLASSES=$(grep -rhoE "^(class|struct) [A-Za-z_][A-Za-z0-9_]*" jsapi/src \
    | awk '{print $2}' | sort -u)

PATTERN=$(echo "$CLASSES" | tr '\n' '|' | sed 's/|$//')
if [ -z "$PATTERN" ]; then
    echo "SKIP: 没能从源码里提取类名"
    exit 0
fi

# 只看我们自己类的未定义符号；系统库（std/curl/sqlite/jqutil...）是正常的。
UNDEF=$("$NM" -C "$SO" 2>/dev/null \
    | awk '$1=="U"{ $1=""; sub(/^ /,""); print }' \
    | grep -E "^($PATTERN)(::|$)" || true)

if [ -n "$UNDEF" ]; then
    echo "FAIL 存在未定义的项目符号（运行时必崩）:"
    echo "$UNDEF" | sort -u
    exit 1
fi

echo "PASS 无未定义的项目符号"
