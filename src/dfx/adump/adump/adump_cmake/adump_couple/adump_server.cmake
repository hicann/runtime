# -----------------------------------------------------------------------------------------------------------
# Copyright (c) 2025 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# -----------------------------------------------------------------------------------------------------------

include(${ADUMP_CMAKE_DIR}/adump_base/adump_server_base.cmake)

################### libadump_server.a begin ############################
# couple 变体（ascend310Brc 等 RC/SOC 形态）沿用 stub：该形态不启动主机侧
# HDC Data Dump Server（ADUMP_SOC_HOST=0 编译期裁剪 StartDataDumpServer 路径），
# dump 数据由 device 侧本地落盘（RecordDumpDataToDisk 直写）。与 ascend031 变体
# 同口径。宏=0 与 stub 源构成双保险：任一被误动，另一仍兜底"不启动 server"。
set(adumpServerHeaderList
    ${ADUMP_DIR}/external
    ${PROJECT_TOP_DIR}/include/external/acl
    ${PROJECT_TOP_DIR}/include/external
)

set(adumpServerSrcList
    ${adumpServerStubSrcList}
)

add_library(adump_server STATIC
    ${adumpServerSrcList}
)

target_include_directories(adump_server PRIVATE
    ${adumpServerHeaderList}
)

add_dependencies(adump_server adumpHostProto)

target_compile_options(adump_server PRIVATE
    -O2
    $<$<NOT:$<STREQUAL:${TARGET_SYSTEM_NAME},Windows>>:-Werror>
    -std=c++11
    -fstack-protector-strong
    -fno-common
    -fno-strict-aliasing
    -Wextra
    -Wfloat-equal
    $<$<AND:$<STREQUAL:${TARGET_SYSTEM_NAME},Windows>,$<STREQUAL:${CMAKE_CONFIGURATION_TYPES},Debug>>:/MTd>
    $<$<AND:$<STREQUAL:${TARGET_SYSTEM_NAME},Windows>,$<STREQUAL:${CMAKE_CONFIGURATION_TYPES},Release>>:/MT>
    $<$<CONFIG:Debug>:-D_FORTIFY_SOURCE=2 -Os -ftrapv>
    $<$<CONFIG:Release>:-D_FORTIFY_SOURCE=2 -Os>
)

target_compile_definitions(adump_server PRIVATE
    $<IF:$<STREQUAL:${PRODUCT_SIDE},host>,ADX_LIB_HOST,ADX_LIB>
    LOG_CPP
    $<$<NOT:$<STREQUAL:${TARGET_SYSTEM_NAME},Windows>>:OS_TYPE=0>
    $<$<STREQUAL:${TARGET_SYSTEM_NAME},Windows>:OS_TYPE=1>
    $<$<STREQUAL:${TARGET_SYSTEM_NAME},Windows>:SECUREC_USING_STD_SECURE_LIB=0>
    google=ascend_private
    ADUMP_SOC_HOST=0
)

target_link_libraries(adump_server
    PRIVATE
        $<BUILD_INTERFACE:intf_pub>
        $<BUILD_INTERFACE:mmpa_headers>
        $<BUILD_INTERFACE:slog_headers>
        $<BUILD_INTERFACE:adcore_headers>
        $<BUILD_INTERFACE:npu_runtime_headers>
        $<BUILD_INTERFACE:npu_runtime_inner_headers>
        $<BUILD_INTERFACE:adcore>
        -Wl,--no-as-needed
        runtime
        ascend_protobuf
    PUBLIC
        adump_headers
)

################### libadump_server.a end ############################

################ libadump_server_stub.a begin ########################
add_library(adump_server_stub STATIC
    ${adumpServerStubSrcList}
)

target_include_directories(adump_server_stub PRIVATE
    ${adumpServerStubHeaderList}
)

target_compile_options(adump_server_stub PRIVATE
    $<$<NOT:$<STREQUAL:${TARGET_SYSTEM_NAME},Windows>>:-Werror>
    -std=c++11
    -fstack-protector-strong
    -fno-common
    -fno-strict-aliasing
)

target_compile_definitions(adump_server_stub PRIVATE
    OS_TYPE=0
    ADUMP_SOC_HOST=0
)

target_link_libraries(adump_server_stub PRIVATE
    $<BUILD_INTERFACE:intf_pub>
)
################### libadump_server_stub.a end ######################
