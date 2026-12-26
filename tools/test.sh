#!/bin/bash

# Copyright (C) 2025 Langning Chen
#
# Host-side tests. Everything runs without the pen attached:
#   native  - streaming line buffer, tool-call parsing, time injection
#   python  - conversation persistence, network robustness, UI contract
#   node    - tool-call formatting, chat state machine
#   link    - no undefined symbols in our own namespaces

set -e
cd "$(dirname "$0")/.."

CC=${CC:-g++}
OUT=${OUT:-/tmp/miniapp-native-tests}
FAILED=0

mkdir -p "$OUT"

run() {
    echo "=============================================="
    echo "$1"
    echo "=============================================="
    shift
    "$@" || FAILED=1
    echo
}

# ── 构建函数（必须在 run 调用之前定义）─────────────────────────────
build_and_run_sse() {
    "$CC" -std=c++17 -Wall -I jsapi/src \
        jsapi/tests/test_sse.cpp \
        jsapi/src/SseLineBuffer.cpp \
        jsapi/src/strUtils.cpp \
        -o "$OUT/test_sse"
    "$OUT/test_sse"
}

build_and_run_tool_activity() {
    "$CC" -std=c++17 -Wall -I jsapi/src -I jsapi/src/nlohmann \
        jsapi/tests/test_tool_activity.cpp \
        jsapi/src/AI/ToolActivity.cpp \
        -o "$OUT/test_tool_activity"
    "$OUT/test_tool_activity" jsapi/tests/fixtures/deepseek_web_search.json
}

build_and_run_messages() {
    "$CC" -std=c++17 -Wall -I jsapi/src -I jsapi/src/nlohmann \
        jsapi/tests/test_messages.cpp \
        jsapi/src/AI/MessagesProtocol.cpp \
        -o "$OUT/test_messages"
    "$OUT/test_messages"
}

build_and_run_params() {
    "$CC" -std=c++17 -Wall -I jsapi/src -I jsapi/src/nlohmann \
        jsapi/tests/test_parameter_range.cpp \
        -o "$OUT/test_parameter_range"
    "$OUT/test_parameter_range"
}

build_and_run_pinyin_split() {
    "$CC" -std=c++17 -Wall -I jsapi/src \
        jsapi/tests/test_pinyin_split.cpp jsapi/src/IME/PinyinSplit.cpp \
        -o "$OUT/test_pinyin_split"
    "$OUT/test_pinyin_split"
}

build_and_run_builtin_tools() {
    "$CC" -std=c++17 -Wall -I jsapi/src -I jsapi/src/nlohmann \
        jsapi/tests/test_builtin_tools.cpp jsapi/src/AI/BuiltinTools.cpp \
        -o "$OUT/test_builtin_tools"
    "$OUT/test_builtin_tools"
}

build_and_run_usage() {
    "$CC" -std=c++17 -Wall -I jsapi/src -I jsapi/src/nlohmann \
        jsapi/tests/test_usage.cpp jsapi/src/AI/Usage.cpp \
        -o "$OUT/test_usage"
    "$OUT/test_usage"
}

build_and_run_context() {
    "$CC" -std=c++17 -Wall jsapi/tests/test_context.cpp -o "$OUT/test_context"
    "$OUT/test_context"
}

build_and_run_search_intent() {
    "$CC" -std=c++17 -Wall -I jsapi/src \
        jsapi/tests/test_search_intent.cpp \
        jsapi/src/AI/SearchIntent.cpp \
        -o "$OUT/test_search_intent"
    "$OUT/test_search_intent"
}

# Anki：zstd 解压回归（用官方 golden 样本断言）+ 排期/牌组树/撤销纯逻辑
build_and_run_anki_zstd() {
    local zdir
    zdir=$(pwd)/jsapi/third_party/zstd
    local objdir="$OUT/zstd-obj"
    mkdir -p "$objdir"
    local objs=()
    for src in common/entropy_common.c common/error_private.c common/fse_decompress.c \
               common/xxhash.c common/zstd_common.c decompress/huf_decompress.c \
               decompress/zstd_ddict.c decompress/zstd_decompress.c \
               decompress/zstd_decompress_block.c; do
        local obj="$objdir/$(basename "$src" .c).o"
        gcc -std=c99 -O1 -c -I "$zdir" -I "$zdir/common" \
            -DZSTD_DISABLE_ASM -DZSTD_LEGACY_SUPPORT=0 -DZSTD_NO_TRACE -DXXH_NAMESPACE=ZSTD_ \
            "$zdir/$src" -o "$obj"
        objs+=("$obj")
    done
    "$CC" -std=c++17 -O1 -I jsapi/src -I "$zdir" -I "$zdir/common" \
        jsapi/tests/test_anki_zstd.cpp jsapi/src/Anki/Zstd.cpp "${objs[@]}" \
        -o "$OUT/test_anki_zstd"
    "$OUT/test_anki_zstd" jsapi/tests/fixtures/zstd
}

build_and_run_anki_scheduler() {
    "$CC" -std=c++17 -Wall -I jsapi/src \
        jsapi/tests/test_anki_scheduler.cpp \
        jsapi/src/Anki/Scheduler.cpp jsapi/src/Anki/DeckTree.cpp jsapi/src/Anki/Template.cpp \
        jsapi/src/Anki/Undo.cpp \
        -o "$OUT/test_anki_scheduler"
    "$OUT/test_anki_scheduler"
}

# schema 18 collection（真实同步服务器下载回来的库）解析回归：
# protobuf 列、0x1F 层级分隔符、平铺模板字段、背诵流程与撤销。
build_and_run_anki_schema18() {
    "$CC" -std=c++17 -Wall -Wno-psabi -I jsapi/src -I jsapi/include \
        jsapi/tests/test_anki_schema18.cpp \
        jsapi/src/Anki/AnkiCollection.cpp jsapi/src/Anki/ProtoReader.cpp \
        jsapi/src/Anki/DeckTree.cpp jsapi/src/Anki/Scheduler.cpp \
        jsapi/src/Anki/Template.cpp jsapi/src/Anki/Undo.cpp \
        jsapi/src/Anki/ReviewSession.cpp \
        jsapi/src/Database/Database.cpp jsapi/src/Database/Table.cpp \
        jsapi/src/Database/Select.cpp jsapi/src/Database/Insert.cpp \
        jsapi/src/Database/Delete.cpp jsapi/src/Database/Update.cpp \
        jsapi/src/Database/Size.cpp jsapi/src/strUtils.cpp \
        -lsqlite3 -o "$OUT/test_anki_schema18"
    "$OUT/test_anki_schema18" jsapi/tests/fixtures/anki_schema18.db
}

# 同步协议格式回归（离线）：字段名、元组位置、zstd 帧
build_and_run_anki_sync_protocol() {
    local zdir
    zdir=$(pwd)/jsapi/third_party/zstd
    local objdir="$OUT/zstd-obj"
    mkdir -p "$objdir"
    local objs=()
    for src in common/entropy_common.c common/error_private.c common/fse_decompress.c \
               common/xxhash.c common/zstd_common.c decompress/huf_decompress.c \
               decompress/zstd_ddict.c decompress/zstd_decompress.c \
               decompress/zstd_decompress_block.c; do
        local obj="$objdir/$(basename "$src" .c).o"
        [ -f "$obj" ] || gcc -std=c99 -O1 -c -I "$zdir" -I "$zdir/common" \
            -DZSTD_DISABLE_ASM -DZSTD_LEGACY_SUPPORT=0 -DZSTD_NO_TRACE -DXXH_NAMESPACE=ZSTD_ \
            "$zdir/$src" -o "$obj"
        objs+=("$obj")
    done
    "$CC" -std=c++17 -O1 -I jsapi/src -I jsapi/src/nlohmann -I "$zdir" -I "$zdir/common" \
        jsapi/tests/test_anki_sync_protocol.cpp jsapi/src/Anki/Zstd.cpp "${objs[@]}" \
        -o "$OUT/test_anki_sync_protocol"
    "$OUT/test_anki_sync_protocol"
}

build_and_run_markdown() {
    local dir="$OUT/markdown"
    rm -rf "$dir"
    mkdir -p "$dir"
    ./node_modules/.bin/tsc \
        src/utils/markdown/types.ts \
        src/utils/markdown/parser.ts \
        src/utils/markdown/render.ts \
        src/utils/markdown/highlight.ts \
        --outDir "$dir" --module commonjs --target es2020 \
        --moduleResolution node --skipLibCheck
    node tools/tests/markdown_test.mjs "$dir"
}

build_and_run_ui_adapt() {
    local dir="$OUT/ui-adapt"
    rm -rf "$dir"
    mkdir -p "$dir"
    ./node_modules/.bin/tsc \
        src/utils/viewport.ts \
        --outDir "$dir" --module commonjs --target es2020 \
        --moduleResolution node --skipLibCheck
    node tools/tests/ui_adapt_test.mjs "$dir"
}

# ── 用例 ──────────────────────────────────────────────────────────
run "[1/22] SseLineBuffer 流式缓冲"      build_and_run_sse
run "[2/22] 会话持久化边界情况"           python3 tools/tests/conversation_test.py
run "[3/22] 网络响应健壮性"               python3 tools/tests/network_test.py
run "[4/22] 链接完整性（无悬空符号）"     bash tools/tests/native_symbol_test.sh
run "[4b] 双设备原生库 ABI 目标"           bash tools/tests/abi_target_test.sh
run "[4c] Y09 链接完整性（无悬空符号）"     bash tools/tests/native_symbol_test.sh jsapi/build-y09/libjsapi_langningchen.so
run "[5/22] 工具调用解析（原生）"         build_and_run_tool_activity
run "[6/22] 工具调用渲染文案"             node tools/tests/tool_calls_test.mjs
run "[7/22] Messages 协议解析"            build_and_run_messages
run "[8/22] 参数范围与留空默认"          build_and_run_params
run "[9/22] 时间注入文本"                 build_and_run_context
run "[10/22] 对话页 UI 契约"               python3 tools/tests/ui_contract_test.py
run "[11/22] 对话状态机"                   node tools/tests/stream_test.mjs
run "[12/22] 导航定位与窗口化"             node tools/tests/nav_and_window_test.mjs
run "[13/22] 用量与费用格式化"             node tools/tests/usage_test.mjs
run "[14/22] 用量解析与计费（原生）"      build_and_run_usage
run "[15/22] 内置工具 ask_user"             build_and_run_builtin_tools
run "[16/22] 拼音拆分与误触纠错"           build_and_run_pinyin_split
run "[17/22] 字数统计（count_text）"        node --experimental-strip-types --no-warnings tools/tests/text_stats_test.mjs
run "[17b] 半透明笔迹分段"                node --experimental-strip-types --no-warnings tools/tests/stroke_passes_test.mjs
run "[18/22] 搜索意图判断"                  build_and_run_search_intent
run "[19/22] Markdown 解析与渲染"            build_and_run_markdown
run "[19b] 屏幕适配（视口/取色/画板坐标）"  build_and_run_ui_adapt
run "[20/23] Anki zstd 解压（官方样本）"     build_and_run_anki_zstd
run "[21/23] Anki 排期/层级/模板/撤销"       build_and_run_anki_scheduler
run "[22/23] Anki schema18 真实库解析"       build_and_run_anki_schema18
run "[23/23] Anki 同步协议格式"              build_and_run_anki_sync_protocol

if [ "$FAILED" -ne 0 ]; then
    echo "SOME TESTS FAILED"
    exit 1
fi
echo "ALL TESTS PASSED"
