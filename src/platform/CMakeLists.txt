# -----------------------------------------------------------------------------------------------------------
# Copyright (c) 2025 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# -----------------------------------------------------------------------------------------------------------

project(platform)

add_library(platform_headers INTERFACE)

set(STATICPLATFORMFILE
    ${CMAKE_CURRENT_LIST_DIR}/acl_platform.cpp
    ${CMAKE_CURRENT_LIST_DIR}/platform_info.cpp
    ${CMAKE_CURRENT_LIST_DIR}/platform_infos_def.cpp
    ${CMAKE_CURRENT_LIST_DIR}/platform_infos_impl.cpp
    ${CMAKE_CURRENT_LIST_DIR}/platform_infos_utils.cpp
    ${CMAKE_CURRENT_LIST_DIR}/platform_plugin_manager.cpp
    ${CMAKE_CURRENT_LIST_DIR}/platform_manager_v2.cpp
)

set(RUNTIME_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../..)

file(GLOB_RECURSE PROTO_LIST RELATIVE ${CMAKE_CURRENT_LIST_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/proto/platform_infos.proto)

generate_cann_protobuf(platform_infos_proto PROTO_SRCS PROTO_HDRS ${PROTO_LIST} TARGET)

set(PLATFORM_REALFILE
        "acl_platform.cpp"
        "platform_info.cpp"
        "platform_infos_def.cpp"
        "platform_infos_impl.cpp"
        "platform_infos_utils.cpp"
        "platform_plugin_manager.cpp"
        "platform_manager_v2.cpp")

# PlatFormInfos::SaveToBuffer/LoadFromBuffer are the only protobuf dependent interfaces of platform and are
# compiled in a separate translation unit (platform_infos_buffer.cpp):
#   ascend031  : keeps the original stub-only build, platform_infos_def_stub.cpp still provides SaveToBuffer.
#   ascend5162 : builds the stub, so that the protobuf library is not needed at all.
#   others     : builds the real protobuf implementation.
if((DEFINED PRODUCT) AND (PRODUCT STREQUAL "ascend031"))
        set(PLATFORMFILE
        "stub/platform_info_stub.cpp"
        "stub/platform_infos_def_stub.cpp"
        "stub/platform_manager_v2_stub.cpp")
elseif((DEFINED PRODUCT) AND (PRODUCT STREQUAL "ascend5162"))
        set(PLATFORMFILE
        ${PLATFORM_REALFILE}
        "stub/platform_infos_buffer_stub.cpp")
else()
        set(PLATFORMFILE
        ${PLATFORM_REALFILE}
        "platform_infos_buffer.cpp")
endif()

# protobuf is only required when the real buffer implementation is built
if((DEFINED PRODUCT) AND (PRODUCT STREQUAL "ascend5162"))
        set(PLATFORM_PB_SRCS "")
        set(PLATFORM_PB_LIB "")
        set(PLATFORM_STATIC_PB_LIB "")
else()
        set(PLATFORM_PB_SRCS ${PROTO_SRCS})
        set(PLATFORM_PB_LIB ascend_protobuf)
        set(PLATFORM_STATIC_PB_LIB ascend_protobuf_static)
endif()

# platform_static: same buffer source and protobuf decision as the shared library,
# except ascend031 which keeps its original all-real static build.
if((DEFINED PRODUCT) AND (PRODUCT STREQUAL "ascend5162"))
        set(STATICPLATFORMFILE
        ${STATICPLATFORMFILE}
        ${CMAKE_CURRENT_LIST_DIR}/stub/platform_infos_buffer_stub.cpp)
else()
        set(STATICPLATFORMFILE
        ${STATICPLATFORMFILE}
        ${CMAKE_CURRENT_LIST_DIR}/platform_infos_buffer.cpp)
endif()



target_include_directories(platform_headers INTERFACE
    $<BUILD_INTERFACE:${RUNTIME_DIR}/pkg_inc>
    $<BUILD_INTERFACE:${RUNTIME_DIR}/pkg_inc/platform>
    $<BUILD_INTERFACE:${RUNTIME_DIR}/include/dfx/base>
    $<BUILD_INTERFACE:${RUNTIME_DIR}/pkg_inc/base>
    $<INSTALL_INTERFACE:include>
    $<INSTALL_INTERFACE:include/platform>
    $<INSTALL_INTERFACE:include/platform/platform>
)

add_dependencies(platform_headers platform_infos_proto)


file(GLOB FE_SRC_CPP_1 RELATIVE ${CMAKE_CURRENT_LIST_DIR}
    ${PLATFORMFILE}
    )

add_library(platform SHARED
        ${FE_SRC_CPP_1}
        ${PLATFORM_PB_SRCS})


add_dependencies(platform platform_infos_proto)
target_include_directories(platform PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}
        ${CMAKE_CURRENT_LIST_DIR}/proto/google
        ${RUNTIME_DIR}/pkg_inc
        ${RUNTIME_DIR}/include/external
        ${RUNTIME_DIR}/src/dfx/error_manager
        ${RUNTIME_DIR}/include/dfx/base
        ${RUNTIME_DIR}/pkg_inc/base
        ${RUNTIME_DIR}/src/dfx/log/inc/toolchain
        $<INSTALL_INTERFACE:include>
        $<INSTALL_INTERFACE:include/platform>
        $<INSTALL_INTERFACE:include/platform/platform>
        ${CMAKE_BINARY_DIR}/proto/platform_infos_proto)

target_compile_options(platform PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:-std=c++17>
        -Werror
        -fno-common
        -fno-strict-aliasing
        $<$<STREQUAL:${PRODUCT_SIDE},host>:-fexceptions>)

target_compile_definitions(platform PRIVATE
    google=ascend_private
)

ADD_LIBRARY(platform_static STATIC
        ${STATICPLATFORMFILE}
        ${PLATFORM_PB_SRCS})
add_dependencies(platform_static platform_infos_proto)
target_include_directories(platform_static PRIVATE
        # ${CMAKE_CURRENT_LIST_DIR}/../dfx/include/log/toolchain
        ${CMAKE_CURRENT_LIST_DIR}
        ${CMAKE_CURRENT_LIST_DIR}/inc
        ${RUNTIME_DIR}/src/dfx/error_manager
        ${RUNTIME_DIR}/include/dfx/base
        ${RUNTIME_DIR}/pkg_inc/base
        ${RUNTIME_DIR}/src/dfx/log/inc/toolchain
        ${RUNTIME_DIR}/include/external
        $<INSTALL_INTERFACE:include>
        $<INSTALL_INTERFACE:include/platform>
        $<INSTALL_INTERFACE:include/platform/platform>
        ${CMAKE_BINARY_DIR}/proto/platform_infos_proto/)

target_compile_options(platform_static PRIVATE
        $<$<STREQUAL:${PRODUCT_SIDE},device>:-fPIC>
        $<$<STREQUAL:${PRODUCT_SIDE},device>:-fstack-protector-strong>
        $<$<STREQUAL:${PRODUCT_SIDE},device>:-fstack-protector-all>
        $<$<STREQUAL:${PRODUCT_SIDE},device>:-std=c++17>
        $<$<STREQUAL:${PRODUCT_SIDE},device>:-fvisibility-inlines-hidden>
        $<$<STREQUAL:${PRODUCT_SIDE},device>:-fvisibility=hidden>
)

target_compile_definitions(platform_static PRIVATE
        google=ascend_private
        $<$<STREQUAL:${PRODUCT_SIDE},device>:ASCENDC_DEVICE_REG_STATIC>
        -DCOMPILE_PLATFORM_STATIC="True"
)

target_link_libraries(platform_static
        PRIVATE
                $<BUILD_INTERFACE:intf_pub>
                -Wl,--no-as-needed
                c_sec
                -Wl,--as-needed
                -ldl
                ${PLATFORM_STATIC_PB_LIB}
                static_mmpa
        PUBLIC
                platform_headers
        )

target_link_libraries(platform
        PRIVATE
                intf_pub
                unified_dlog
                -Wl,--no-as-needed
                c_sec
                -Wl,--as-needed
                -ldl
                ${PLATFORM_PB_LIB}
                mmpa
        PUBLIC
                platform_headers
        )

if(PRODUCT_SIDE STREQUAL "host" OR NOT ENABLE_OPEN_SRC)
    install_package(
        PACKAGE platform
        TARGETS platform platform_headers platform_static
        FILES   ${RUNTIME_DIR}/pkg_inc/platform/platform_info.h
                ${RUNTIME_DIR}/pkg_inc/platform/platform_info_def.h
                ${RUNTIME_DIR}/pkg_inc/platform/platform_infos_def.h
                ${RUNTIME_DIR}/pkg_inc/platform/soc_spec.h
        DESTINATION ${INSTALL_INCLUDE_DIR}/platform/platform
    )

    install(TARGETS platform OPTIONAL
        LIBRARY DESTINATION ${INSTALL_LIBRARY_DIR}/${CMAKE_SYSTEM_PROCESSOR}/stub
    )
else()
    install(TARGETS platform_static
        DESTINATION ${DEVICE_LIBRARY_PATH} COMPONENT npu-runtime
    )
endif()

# 支持算子编译时，直接加载${CMAKE_CURRENT_BINARY_DIR}目录下的libplatform.so和platform_config
set(PLATFORM_CONFIG_DST_DIR "${CMAKE_CURRENT_BINARY_DIR}/../data/platform_config")
add_custom_target(platform_config ALL
    COMMAND ${CMAKE_COMMAND} -E remove_directory ${PLATFORM_CONFIG_DST_DIR}
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/platform_config/cann ${PLATFORM_CONFIG_DST_DIR}
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/platform_config/cann-dev ${PLATFORM_CONFIG_DST_DIR}
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/platform_config/kirin ${PLATFORM_CONFIG_DST_DIR}
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/platform_config/kirin-dev ${PLATFORM_CONFIG_DST_DIR}
)
add_dependencies(platform platform_config)

if(PRODUCT_SIDE STREQUAL "host")
    install(DIRECTORY ${PLATFORM_CONFIG_DST_DIR}
        DESTINATION ${CMAKE_SYSTEM_PROCESSOR}-linux/data
        ${INSTALL_OPTIONAL}
        COMPONENT npu-runtime
    )
endif()
