#!/bin/bash

# Copyright (C) 2025 Langning Chen
# 
# This file is part of miniapp.
# 
# miniapp is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
# 
# miniapp is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
# 
# You should have received a copy of the GNU General Public License
# along with miniapp.  If not, see <https://www.gnu.org/licenses/>.

# Script configuration
set -e  # Exit immediately if a command exits with a non-zero status

# Global variables
VERBOSE=false
TARGET="${TARGET:-cv182x}"
BUILD_DIR=""
NATIVE_LIB_OUT=""
DIST_NAME=""
JSAPI_TARGET=""
PACK_STAGE_DIR=""

# Info log output
function log_info() {
    echo "[INFO] $*"
}

# Error log output  
function log_error() {
    echo "[ERROR] $*" >&2
}

# Verbose log output
function log_verbose() {
    if [ "$VERBOSE" = true ]; then
        echo "[VERBOSE] $*" >&2
    fi
}

# Create necessary directories
function create_directories() {
    log_info "Creating necessary directories..."
    
    if ! mkdir -p libs; then
        log_error "Failed to create libs directory"
        return 1
    fi
    
    if ! mkdir -p dist; then
        log_error "Failed to create dist directory"  
        return 1
    fi
    
    log_verbose "Directories created successfully"
}

# Parse command line arguments
function parse_args() {
    while [ $# -gt 0 ]; do
        case "$1" in
            --target)
                if [ -z "${2:-}" ]; then
                    log_error "--target requires a value (cv182x or y09)"
                    return 1
                fi
                TARGET="$2"
                shift 2
                ;;
            --target=*)
                TARGET="${1#*=}"
                shift
                ;;
            -h|--help)
                echo "usage: $0 [--target cv182x|y09]"
                exit 0
                ;;
            *)
                log_error "Unknown argument: $1"
                echo "usage: $0 [--target cv182x|y09]" >&2
                return 1
                ;;
        esac
    done
    export TARGET
}

# Find and setup toolchain
function setup_toolchain() {
    log_info "Setting up toolchain for target: $TARGET..."

    local toolchain=""
    case "$TARGET" in
        cv182x)
            # 设备1（Cvitek cv182x, glibc）：保持原有行为，取 jsapi/toolchains 下第一个工具链，
            # 构建目录/产物路径与之前一致。
            toolchain=$(find jsapi/toolchains -mindepth 1 -maxdepth 1 -type d | head -n 1)
            BUILD_DIR=jsapi/build
            NATIVE_LIB_OUT=libs/libjsapi_langningchen.so
            JSAPI_TARGET=cv182x
            DIST_NAME=""
            # 如果环境提供了面向设备 glibc 2.23 的包装工具链（Bootlin 2021 默认
            # sysroot 是 glibc 2.33，直接编出的库在设备上会缺 GLIBC_2.28+ 符号），
            # 优先使用它。
            if [ -x jsapi/toolchains/arm-glibc219/gcc ] && [ -x jsapi/toolchains/arm-glibc219/g++ ] && [ -x jsapi/toolchains/arm-glibc219/strip ]; then
                export CROSS_TOOLCHAIN_PREFIX="$(pwd)/jsapi/toolchains/arm-glibc219/"
                DIST_NAME="miniapp-arm-unknown-linux-gnueabihf.amr"
                export JSAPI_TARGET
                log_info "Using glibc-2.19 compatible wrapper toolchain: ${CROSS_TOOLCHAIN_PREFIX}"
                return 0
            fi
            ;;
        y09)
            # 设备2（Rockchip RV1106, uClibc-ng 1.0.43）：Bootlin uClibc 工具链（gcc 9.4,
            # uClibc-ng 1.0.38, libstdc++ 6.0.28 导出到 GLIBCXX_3.4.28）。
            toolchain="${Y09_TOOLCHAIN:-jsapi/toolchains/armv7-eabihf--uclibc--stable-2021.05-1}"
            BUILD_DIR=jsapi/build-y09
            # 注意：不要放在 libs/ 下。aiot-vue-cli 打包时会递归复制整个 libs/，
            # 放在 libs/<target>/ 会让其它目标（含纯 UI 构建）的 amr 也带上这个 .so。
            NATIVE_LIB_OUT=libs-y09/libjsapi_langningchen.so
            JSAPI_TARGET=y09
            DIST_NAME=miniapp-y09.amr
            ;;
        *)
            log_error "Unknown target: $TARGET (expected cv182x or y09)"
            return 1
            ;;
    esac

    if [ -z "$toolchain" ] || [ ! -d "$toolchain" ]; then
        log_error "No toolchain found for target $TARGET (looked for: $toolchain)"
        return 1
    fi

    log_info "Using toolchain: $toolchain"

    local toolchain_abs="$toolchain"
    case "$toolchain" in
        /*) ;;
        *) toolchain_abs="$(pwd)/$toolchain" ;;
    esac

    # 工具链命名不统一：优先 buildroot 命名，其次 <target>-gcc。
    local cross_gcc=$(find "$toolchain_abs/bin" -maxdepth 1 -name "*buildroot*gcc" ! -name "*-gcc-*" | head -n 1)
    if [ -z "$cross_gcc" ]; then
        cross_gcc=$(find "$toolchain_abs/bin" -maxdepth 1 -name "*-gcc" ! -name "*-gcc-*" | head -n 1)
    fi
    if [ -z "$cross_gcc" ]; then
        log_error "No suitable gcc compiler found in toolchain"
        return 1
    fi
    export CROSS_TOOLCHAIN_PREFIX=${cross_gcc%gcc}
    export JSAPI_TARGET

    log_info "Using cross compiler prefix: $CROSS_TOOLCHAIN_PREFIX"
    log_verbose "Toolchain setup completed successfully"
}

# Build native library
function build_native() {
    log_info "Building native library..."
    
    log_verbose "Running cmake configuration..."
    if ! cmake -S jsapi -B "$BUILD_DIR"; then
        log_error "CMake configuration failed"
        return 1
    fi
    
    log_verbose "Running make build..."
    if ! make -C "$BUILD_DIR" -j $(nproc); then
        log_error "Make build failed"
        return 1
    fi
    
    # 默认是 debug 构建（17MB），打包前瘦身，安装包体积小一个数量级。
    log_verbose "Copying shared library..."
    mkdir -p "$(dirname "$NATIVE_LIB_OUT")"
    local strip_bin="${CROSS_TOOLCHAIN_PREFIX}strip"
    if [ ! -x "$strip_bin" ]; then
        strip_bin=$(find $(pwd)/jsapi/toolchains -maxdepth 3 -name "*-strip" ! -name "*-strip-*" | head -n 1)
    fi
    if [ -n "$strip_bin" ] && [ -x "$strip_bin" ]; then
        "$strip_bin" --strip-unneeded -o "$NATIVE_LIB_OUT" "$BUILD_DIR/libjsapi_langningchen.so"
    else
        cp "$BUILD_DIR/libjsapi_langningchen.so" "$NATIVE_LIB_OUT"
    fi
    if [ ! -s "$NATIVE_LIB_OUT" ]; then
        log_error "Failed to copy libjsapi_langningchen.so to $NATIVE_LIB_OUT"
        return 1
    fi
    
    log_info "Native library build completed successfully: $NATIVE_LIB_OUT"
}

# y09 的产物在 libs-y09/（不在 libs/ 下），而 aiot-vue-cli 会递归复制整个
# libs/ 且平台只认根 libs/libjsapi_langningchen.so。打包时临时把 y09 .so
# 放到 libs/ 顶层并备份设备1产物，打包后由 unstage_packaging_libs 恢复，
# 避免覆盖设备1 的 libs/libjsapi_langningchen.so。
function stage_packaging_libs() {
    if [ "$TARGET" != "y09" ]; then
        return 0
    fi
    PACK_STAGE_DIR=$(mktemp -d)
    if [ -e libs/libjsapi_langningchen.so ]; then
        mv libs/libjsapi_langningchen.so "$PACK_STAGE_DIR/cv182x.so"
    fi
    cp "$NATIVE_LIB_OUT" libs/libjsapi_langningchen.so
}

function unstage_packaging_libs() {
    if [ -z "$PACK_STAGE_DIR" ]; then
        return 0
    fi
    rm -f libs/libjsapi_langningchen.so
    if [ -e "$PACK_STAGE_DIR/cv182x.so" ]; then
        mv "$PACK_STAGE_DIR/cv182x.so" libs/libjsapi_langningchen.so
    fi
    rmdir "$PACK_STAGE_DIR" 2>/dev/null || true
    PACK_STAGE_DIR=""
}

# Package UI
function package_ui() {
    log_info "Packaging UI..."

    stage_packaging_libs

    # aiot-cli 是工作区内的本地包，先构建它的 dist 再调用。
    if ! pnpm -C packages/aiot-vue-cli build; then
        unstage_packaging_libs
        log_error "aiot-vue-cli build failed"
        return 1
    fi

    if ! node packages/aiot-vue-cli/dist/main.js build; then
        unstage_packaging_libs
        log_error "UI packaging failed"
        return 1
    fi

    unstage_packaging_libs

    log_verbose "UI packaging completed successfully"
}

# Create final distribution
function create_distribution() {
    log_info "Creating final distribution..."
    
    local amr_file=$(find . -maxdepth 1 -name "*.amr" -printf "%T@ %p\n" 2>/dev/null | sort -rn | head -n 1 | cut -d" " -f2-)
    if [ -z "$amr_file" ]; then
        log_error "No AMR file found matching pattern '800*.amr' in directory"
        return 1
    fi
    
    local target_name="${DIST_NAME:-miniapp-$(basename $CROSS_TOOLCHAIN_PREFIX | sed 's/-$//').amr}"
    
    log_verbose "Copying $amr_file to dist/$target_name"
    if ! cp "$amr_file" "dist/$target_name"; then
        log_error "Failed to copy AMR file to distribution directory"
        return 1
    fi
    
    log_info "Distribution created successfully: dist/$target_name"
}

# Main function
function main() {
    if ! parse_args "$@"; then
        log_error "Argument parsing failed"
        exit 1
    fi

    log_info "Starting miniapp build process (target: $TARGET)..."
    trap unstage_packaging_libs EXIT
    
    # Execute build steps
    if ! create_directories; then
        log_error "Directory creation failed"
        exit 1
    fi
    
    if ! setup_toolchain; then
        log_error "Toolchain setup failed"
        exit 1
    fi
    
    if ! build_native; then
        log_error "Native library build failed"
        exit 1
    fi
    
    if ! package_ui; then
        log_error "UI packaging failed"
        exit 1
    fi
    
    if ! create_distribution; then
        log_error "Distribution creation failed"
        exit 1
    fi
    
    log_info "Build process completed successfully!"
}

# Run main function with all arguments
main "$@"
