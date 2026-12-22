# -----------------------------------------------------------------------------------------------------------
# Copyright (c) 2025 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# -----------------------------------------------------------------------------------------------------------

set(CMAKE_CXX_STANDARD 14)
# compile for ut
set(SLOG_STUB_FILES
        ${CMAKE_CURRENT_LIST_DIR}/../depends/slog/slog_stub.cc)

set(ASCEND_HAL_STUB_FILES
        ${CMAKE_CURRENT_LIST_DIR}/../depends/ascend_hal_stub.cc)

set (PLATFORM_SRC_FILES
        ${TOP_DIR}/src/platform/acl_platform.cpp
        ${TOP_DIR}/src/platform/platform_info.cpp
        ${TOP_DIR}/src/platform/platform_infos_def.cpp
        ${TOP_DIR}/src/platform/platform_infos_buffer.cpp
        ${TOP_DIR}/src/platform/platform_infos_impl.cpp
        ${TOP_DIR}/src/platform/platform_infos_utils.cpp
        ${TOP_DIR}/src/platform/platform_plugin_manager.cpp
        ${TOP_DIR}/src/platform/platform_manager_v2.cpp
        )

set(PLATFORM_UT_FILES
        ${CMAKE_CURRENT_LIST_DIR}/testcase/platform_manager_instance_utest.cpp
        ${CMAKE_CURRENT_LIST_DIR}/testcase/platform_manager_ge_instance_utest.cpp
        ${CMAKE_CURRENT_LIST_DIR}/testcase/platform_manager_v2_instance_utest.cpp
        ${CMAKE_CURRENT_LIST_DIR}/testcase/platform_manager_acl_utest.cpp
        ${CMAKE_CURRENT_LIST_DIR}/testcase/platform_infos_def_utest.cpp
        ${CMAKE_CURRENT_LIST_DIR}/testcase/platform_infos_utils_utest.cpp
        ${CMAKE_CURRENT_LIST_DIR}/testcase/platform_common_fallback_utest.cpp
        ${CMAKE_CURRENT_LIST_DIR}/testcase/platform_plugin_manager_utest.cpp
        ${CMAKE_CURRENT_LIST_DIR}/testcase/platform_info_exception_utest.cpp)

add_executable(platform_utest
        ${SLOG_STUB_FILES}
        ${ASCEND_HAL_STUB_FILES}
        ${PLATFORM_UT_FILES}
        ${PLATFORM_SRC_FILES}
#        ${PROTO_SRCS}
        )

add_executable(platform_stub_ut
        ${SLOG_STUB_FILES}
        ${TOP_DIR}/src/platform/stub/platform_info_stub.cpp
        ${TOP_DIR}/src/platform/stub/platform_infos_def_stub.cpp
        ${TOP_DIR}/src/platform/stub/platform_manager_v2_stub.cpp
        ${CMAKE_CURRENT_LIST_DIR}/testcase/platform_manager_instance_stub_utest.cpp
        ${CMAKE_CURRENT_LIST_DIR}/testcase/platform_manager_ge_instance_stub_utest.cpp
        ${CMAKE_CURRENT_LIST_DIR}/testcase/platform_manager_v2_instance_stub_utest.cpp
#        ${PROTO_SRCS}
        )

target_include_directories(platform_utest PRIVATE
        ${TOP_DIR}/src/platform
        ${TOP_DIR}/src/platform/inc
        ${TOP_DIR}/src/platform/inc/platform
        ${TOP_DIR}/src/runtime/inc
        ${TOP_DIR}/pkg_inc
        ${TOP_DIR}/pkg_inc/platform
        ${TOP_DIR}/include/external
        ${TOP_DIR}/abl/slog/inc
        ${TOP_DIR}/metadef/inc/external
        ${TOP_DIR}/metadef/inc/external/platform
        ${TOP_DIR}/include/dfx/base
        ${CMAKE_CURRENT_LIST_DIR}/../depends/
        ${CMAKE_CURRENT_LIST_DIR}/../depends/proto
        ${TOP_DIR}/src/platform/proto/platform_infos_proto/
        ${CMAKE_BINARY_DIR}/proto/platform_infos_proto/
        ${CMAKE_BINARY_DIR}/libc_sec/source/include
        )

target_include_directories(platform_stub_ut PRIVATE
        ${TOP_DIR}/src/platform
        ${TOP_DIR}/src/platform/inc
        ${TOP_DIR}/src/platform/inc/platform
        ${TOP_DIR}/src/
        ${TOP_DIR}/pkg_inc
        ${TOP_DIR}/pkg_inc/platform
        ${TOP_DIR}/abl/slog/inc
        ${TOP_DIR}/metadef/inc/external
        ${TOP_DIR}/metadef/inc/external/platform
        ${TOP_DIR}/include/dfx/base
        ${CMAKE_CURRENT_LIST_DIR}/../depends/
        ${CMAKE_CURRENT_LIST_DIR}/../depends/proto
        ${TOP_DIR}/src/platform/proto/platform_infos_proto/
        ${CMAKE_BINARY_DIR}/proto/platform_infos_proto/
        )

target_compile_definitions(platform_utest PRIVATE
    _OPEN_SOURCE_LLT_
    google=ascend_private
)

target_compile_definitions(platform_stub_ut PRIVATE
    _OPEN_SOURCE_LLT_
    google=ascend_private
)

target_compile_options(platform_utest PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:-std=c++14>
        -Werror)

target_compile_options(platform_stub_ut PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:-std=c++14>
        -Werror)

target_link_libraries(platform_utest PRIVATE
        -Wl,--no-as-needed
        mmpa
        GTestShared::gtest
        GTestShared::gtest_main
        GTestShared::gmock
        GTestShared::gmock_main
        c_sec
        -lrt
        -ldl
        -lgcov
        ascend_protobuf
        mockcpp
        $<BUILD_INTERFACE:c_sec_headers>
        $<BUILD_INTERFACE:intf_ut_pub>
        $<BUILD_INTERFACE:slog_headers>
)

target_link_libraries(platform_stub_ut PRIVATE
        -Wl,--no-as-needed
        GTestShared::gtest
        GTestShared::gtest_main
        GTestShared::gmock
        GTestShared::gmock_main
        c_sec
        -lrt
        -ldl
        -lgcov
        ascend_protobuf
        mockcpp
        $<BUILD_INTERFACE:c_sec_headers>
        $<BUILD_INTERFACE:intf_ut_pub>
        $<BUILD_INTERFACE:slog_headers>
)

add_custom_target(
        platform_config_files
        COMMAND
        echo "-- Copy platform ini files start" && mkdir -p "${CMAKE_CURRENT_BINARY_DIR}/../data/platform_config" &&
        cp -rf ${TOP_DIR}/src/platform/platform_config/cann-dev/*.ini ${CMAKE_CURRENT_BINARY_DIR}/../data/platform_config/ &&
        cp -rf ${TOP_DIR}/src/platform/platform_config/cann/*.ini ${CMAKE_CURRENT_BINARY_DIR}/../data/platform_config/ &&
        cp -rf ${TOP_DIR}/src/platform/platform_config/kirin-dev/*.ini ${CMAKE_CURRENT_BINARY_DIR}/../data/platform_config/ &&
        cp -rf ${TOP_DIR}/src/platform/platform_config/kirin/*.ini ${CMAKE_CURRENT_BINARY_DIR}/../data/platform_config/ &&
        echo "-- Copy platform ini files end"
)

add_dependencies(platform_utest platform_config_files)

add_dependencies(platform_stub_ut platform_config_files)

set(RUNTIME_TARGET
    platform_utest
    platform_stub_ut
)
add_custom_target(platform_ut DEPENDS ${RUNTIME_TARGET})
