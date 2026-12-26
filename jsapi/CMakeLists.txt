cmake_minimum_required(VERSION 3.10)
project(jsapi_langningchen C CXX)
set(LIB_NAME jsapi_langningchen)
set(MID_LIB_NAME iot_sdk_lib)

if(NOT DEFINED ENV{CROSS_TOOLCHAIN_PREFIX})
    message(FATAL_ERROR "CROSS_TOOLCHAIN_PREFIX environment variable is not set.")
endif()
set(CMAKE_C_COMPILER "$ENV{CROSS_TOOLCHAIN_PREFIX}gcc")
set(CMAKE_CXX_COMPILER "$ENV{CROSS_TOOLCHAIN_PREFIX}g++")

set(IOT_UI_SDK_PATH "${CMAKE_SOURCE_DIR}/iot-miniapp-sdk")

# 目标设备选择：cv182x（设备1，Cvitek glibc）与 y09（设备2，Rockchip RV1106 uClibc）。
# 由 tools/build.sh 通过 JSAPI_TARGET 环境变量传入；默认保持设备1原行为。
set(JSAPI_TARGET "$ENV{JSAPI_TARGET}")
if(JSAPI_TARGET STREQUAL "")
    set(JSAPI_TARGET "cv182x")
endif()
message("JSAPI_TARGET: ${JSAPI_TARGET}")
if(JSAPI_TARGET STREQUAL "y09")
    # 设备2 的 curl/sqlite 与设备1 不同（SONAME 相同但 ABI 属于 uClibc），
    # 头文件与链接库放在 per-target 目录，避免误用设备1的 glibc 版本。
    set(JSAPI_INCLUDE_DIR "${CMAKE_SOURCE_DIR}/include/y09")
    set(JSAPI_LIB_DIR "${CMAKE_SOURCE_DIR}/lib/y09")
    set(JSAPI_USE_COMPAT OFF)
    # 不把构建机的绝对路径写进 RPATH（设备上不存在这些目录）。
    set(CMAKE_SKIP_RPATH TRUE)
elseif(JSAPI_TARGET STREQUAL "cv182x")
    set(JSAPI_INCLUDE_DIR "${CMAKE_SOURCE_DIR}/include")
    set(JSAPI_LIB_DIR "${CMAKE_SOURCE_DIR}/lib")
    set(JSAPI_USE_COMPAT ON)
else()
    message(FATAL_ERROR "Unknown JSAPI_TARGET: ${JSAPI_TARGET} (expected cv182x or y09)")
endif()

set(CMAKE_FIND_ROOT_PATH "${JSAPI_LIB_DIR}")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)

include_directories(
    ${CMAKE_SOURCE_DIR}/src/
    ${JSAPI_INCLUDE_DIR}
    ${CMAKE_SOURCE_DIR}/include
    ${CMAKE_SOURCE_DIR}/lib/nlohmann/include
)
find_library(CURL_LIBRARY curl PATHS ${JSAPI_LIB_DIR} REQUIRED)
find_library(SQLITE_LIBRARY sqlite3 PATHS ${JSAPI_LIB_DIR} REQUIRED)
link_directories(${IOT_UI_SDK_PATH}/lib)
message("CURL_LIBRARY: ${CURL_LIBRARY}")
message("SQLITE_LIBRARY: ${SQLITE_LIBRARY}")

set(CMAKE_CXX_STANDARD 17)

# 默认按 Release 构建：设备上实际运行的是 strip 后的库，-O0 的 C++ 循环/JSON 解析
# 在词典笔上非常慢（Anki 牌组统计、Bson/JSON 转换等）。需要调试时显式传
# -DCMAKE_BUILD_TYPE=Debug 即可回到 -g -O0。
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

add_compile_options(-Wall -Werror=return-type -Wno-psabi)
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    add_compile_options(-g -O0)
    add_compile_options(-Wformat -Wformat-security -fstack-protector --param ssp-buffer-size=4)
else()
    add_compile_options(-O2)
endif()

file(GLOB_RECURSE LIB_SOURCES iot-miniapp-sdk/src/*.cpp)
add_library(${MID_LIB_NAME} STATIC ${LIB_SOURCES})
target_compile_options(${MID_LIB_NAME} PRIVATE -w)
target_include_directories(${MID_LIB_NAME} PUBLIC ${IOT_UI_SDK_PATH}/include)
set_target_properties(${MID_LIB_NAME} PROPERTIES POSITION_INDEPENDENT_CODE ON)

set(RAWDICT_TXT ${CMAKE_SOURCE_DIR}/rawdict_utf16_65105_freq.txt)
set(RAWDICT_TXT_UTF8 ${CMAKE_BINARY_DIR}/rawdict_utf8.txt)
set(RAWDICT_HPP ${CMAKE_SOURCE_DIR}/src/IME/rawdict_data.hpp)
add_custom_command(
    OUTPUT ${RAWDICT_HPP}
    COMMAND iconv -f UTF-16 -t UTF-8 ${RAWDICT_TXT} -o ${RAWDICT_TXT_UTF8}
    COMMAND ${CMAKE_COMMAND} -E echo "// Auto-generated from rawdict_utf16_65105_freq.txt" > ${RAWDICT_HPP}
    COMMAND ${CMAKE_COMMAND} -E echo "#pragma once" >> ${RAWDICT_HPP}
    COMMAND ${CMAKE_COMMAND} -E echo "#include <string>" >> ${RAWDICT_HPP}
    COMMAND ${CMAKE_COMMAND} -E echo "static const std::string RAWDICT_DATA = R\"DICT(" >> ${RAWDICT_HPP}
    COMMAND ${CMAKE_COMMAND} -E cat ${RAWDICT_TXT_UTF8} >> ${RAWDICT_HPP}
    COMMAND ${CMAKE_COMMAND} -E echo ")DICT\";" >> ${RAWDICT_HPP}
    VERBATIM
)
add_custom_target(generate_rawdict_data_hpp DEPENDS ${RAWDICT_HPP})

file(GLOB_RECURSE SOURCES src/*.cpp src/AI/*.cpp src/Anki/*.cpp src/IME/*.cpp src/Database/*.cpp)

# zstd 只编译解压路径（第三方官方实现，见 third_party/zstd/README.md）。
# 实测 strip 后约 71KB；AnkiWeb 的 sync 协议从 v11 起收发都是 zstd，
# 用官方代码而不是自研解码器，正确性由上游保证。
set(ZSTD_DIR ${CMAKE_SOURCE_DIR}/third_party/zstd)
add_library(${LIB_NAME}_zstd STATIC
    ${ZSTD_DIR}/common/entropy_common.c
    ${ZSTD_DIR}/common/error_private.c
    ${ZSTD_DIR}/common/fse_decompress.c
    ${ZSTD_DIR}/common/xxhash.c
    ${ZSTD_DIR}/common/zstd_common.c
    ${ZSTD_DIR}/decompress/huf_decompress.c
    ${ZSTD_DIR}/decompress/zstd_ddict.c
    ${ZSTD_DIR}/decompress/zstd_decompress.c
    ${ZSTD_DIR}/decompress/zstd_decompress_block.c)
target_include_directories(${LIB_NAME}_zstd PUBLIC
    ${ZSTD_DIR}
    ${ZSTD_DIR}/common
    ${ZSTD_DIR}/decompress)
# 不开汇编、不带旧格式兼容、不开 trace：
#   - ARMv7 上没有 x86 汇编路径可用
#   - legacy 层会让体积翻倍，AnkiWeb 只会发当前格式
target_compile_definitions(${LIB_NAME}_zstd PRIVATE
    ZSTD_DISABLE_ASM
    ZSTD_LEGACY_SUPPORT=0
    ZSTD_NO_TRACE)
target_compile_options(${LIB_NAME}_zstd PRIVATE -w)
set_target_properties(${LIB_NAME}_zstd PROPERTIES POSITION_INDEPENDENT_CODE ON)

# cv182x（设备1）的 libstdc++ 只到 GLIBCXX_3.4.22，需补齐工具链按 C++17 生成的
# basic_string::data() 引用（详见 compat/libstdcxx_compat.S）。
# y09（设备2）的 libstdc++ 6.0.28 已导出到 GLIBCXX_3.4.28（含 3.4.26），不需要兼容层。
if(JSAPI_USE_COMPAT)
    file(GLOB COMPAT_SOURCES compat/*.S)
else()
    set(COMPAT_SOURCES "")
endif()
add_library(${LIB_NAME} SHARED ${SOURCES} ${COMPAT_SOURCES})
if(JSAPI_USE_COMPAT)
    set_source_files_properties(${COMPAT_SOURCES} PROPERTIES LANGUAGE C)
endif()
add_dependencies(${LIB_NAME} generate_rawdict_data_hpp)
# 仅 cv182x：目标设备自带 libstdc++ 只导出到 GLIBCXX_3.4.22；把链接器提供的版本名统一
# 映射到该版本，避免运行期 undefined symbol（例如 basic_string::data 的 3.4.26 符号）。
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -D_GLIBCXX_USE_CXX11_ABI=1")
if(JSAPI_USE_COMPAT)
    add_link_options(-Wl,--undefined-version)
endif()

target_link_libraries(${LIB_NAME} PRIVATE
    ${MID_LIB_NAME}
    ${LIB_NAME}_zstd
    ${CURL_LIBRARY}
    ${SQLITE_LIBRARY}
    -Wl,-unresolved-symbols=ignore-all)
