# -----------------------------------------------------------------------------------------------------------
# Copyright (c) 2025 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# -----------------------------------------------------------------------------------------------------------
cmake_minimum_required(VERSION 3.14)
project(adump)

# set adump root path
get_filename_component(ADUMP_DIR "${CMAKE_CURRENT_SOURCE_DIR}" ABSOLUTE)
set(ADUMP_DEPENDENCE_INC "${ADUMP_DIR}/inc")
# set top path of runtime
get_filename_component(PROJECT_TOP_DIR "${ADUMP_DIR}/../../../" ABSOLUTE)

# 模块扩展总开关：MODULE_EXT 为 TRUE/ON/1（不区分大小写）时启用，其他值默认不进入。
set(ADUMP_ENABLE_MODULE_EXT OFF)
if(DEFINED MODULE_EXT)
    string(TOUPPER "${MODULE_EXT}" ADUMP_MODULE_EXT_UPPER)
    if(ADUMP_MODULE_EXT_UPPER STREQUAL "TRUE" OR
        ADUMP_MODULE_EXT_UPPER STREQUAL "ON" OR
        ADUMP_MODULE_EXT_UPPER STREQUAL "1")
        set(ADUMP_ENABLE_MODULE_EXT ON)
    endif()
    unset(ADUMP_MODULE_EXT_UPPER)
endif()

if(ADUMP_ENABLE_MODULE_EXT)
    if(NOT DEFINED ADUMP_MODULE_EXT_ROOT OR "${ADUMP_MODULE_EXT_ROOT}" STREQUAL "")
        get_filename_component(ADUMP_MODULE_EXT_ROOT
            "${PROJECT_TOP_DIR}/../modext/runtime_modext/src/dfx/adump" ABSOLUTE)
    endif()
    set(ADUMP_MODULE_EXT_CMAKE "${ADUMP_MODULE_EXT_ROOT}/cmake/adump_module_ext.cmake")
    if(NOT EXISTS "${ADUMP_MODULE_EXT_CMAKE}")
        message(FATAL_ERROR "Adump module ext cmake not found: ${ADUMP_MODULE_EXT_CMAKE}")
    endif()
    include("${ADUMP_MODULE_EXT_CMAKE}")
endif()

add_subdirectory(adcore)
add_subdirectory(adump)
install_package(
    PACKAGE adump
    TARGETS adcore adump_server adump_headers ascend_dump
    FILES   ${ADUMP_DIR}/external/adx_datadump_server.h
            ${PROJECT_TOP_DIR}/pkg_inc/dump/adump_api.h
            ${PROJECT_TOP_DIR}/pkg_inc/dump/adump_pub.h
            ${PROJECT_TOP_DIR}/pkg_inc/dump/adump_device_pub.h
    DESTINATION pkg_inc/dump
)
