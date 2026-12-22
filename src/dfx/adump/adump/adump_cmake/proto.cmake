# -----------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# -----------------------------------------------------------------------------------------------------------

if(PRODUCT STREQUAL "ascend5162")
    set(ADUMP_ENABLE_PROTOBUF OFF)
else()
    set(ADUMP_ENABLE_PROTOBUF ON)
endif()

set(adump_server_proto_files
    "${ADUMP_DIR}/proto/dump_task.proto"
)

set(adumpSocProtoFiles
    "${ADUMP_DIR}/proto/op_mapping.proto"
    "${ADUMP_DIR}/proto/dump_task.proto"
)

# op_mapping_v2.proto: 兼容性设计，不能直接在op_mapping.proto新增字段，影响其他组件运行
set(adumpBaseProtoFiles
    "${ADUMP_DIR}/proto/op_mapping.proto"
    "${ADUMP_DIR}/proto/op_mapping_v2.proto"
)

set(ADUMP_PROTO_INCLUDE_DIRS "")
set(ADUMP_PROTO_OBJECTS "")
set(ADUMP_PROTO_STATIC_OBJECTS "")
set(ADUMP_SERVER_PROTO_OBJECTS "")
set(ADUMP_PROTO_LINK_LIBRARIES "")
set(ADUMP_PROTO_HEADER_LIBRARIES "")

generate_cann_protobuf(adump_server_proto adump_server_proto_srcs adump_server_proto_headers ${adump_server_proto_files} TARGET)
list(APPEND ADUMP_PROTO_INCLUDE_DIRS
    ${CMAKE_BINARY_DIR}/proto/adump_server_proto
)
list(APPEND ADUMP_PROTO_HEADER_LIBRARIES ascend_protobuf_shared_headers)

if(PRODUCT STREQUAL "ascend031")
    generate_cann_protobuf(adump_soc_protos adumpSocProtoSrcs adumpSocProtoHeaders ${adumpSocProtoFiles} TARGET)
    list(APPEND ADUMP_PROTO_INCLUDE_DIRS
        ${CMAKE_BINARY_DIR}/proto/adump_soc_protos
    )
elseif(NOT PRODUCT STREQUAL "ascend5162")
    generate_cann_protobuf(ascend_dump_protos adumpBaseProtoSrcs adumpBaseProtoHeaders ${adumpBaseProtoFiles} TARGET)
    list(APPEND ADUMP_PROTO_INCLUDE_DIRS
        ${CMAKE_BINARY_DIR}/proto/ascend_dump_protos
    )
endif()

if(NOT ADUMP_ENABLE_PROTOBUF)
    return()
endif()

if(NOT PRODUCT STREQUAL "ascend031")
    add_library(adump_server_proto_obj OBJECT EXCLUDE_FROM_ALL
        ${adump_server_proto_srcs}
    )

    target_include_directories(adump_server_proto_obj PRIVATE
        ${ADUMP_PROTO_INCLUDE_DIRS}
    )

    target_link_libraries(adump_server_proto_obj PRIVATE
        $<BUILD_INTERFACE:intf_pub>
        ascend_protobuf
    )

    set_target_properties(adump_server_proto_obj PROPERTIES
        POSITION_INDEPENDENT_CODE ON
    )

    target_compile_definitions(adump_server_proto_obj PRIVATE
        google=ascend_private
    )

    target_compile_options(adump_server_proto_obj PRIVATE
        -fvisibility=default
        -fvisibility-inlines-hidden
        -fPIC
        $<$<CONFIG:Debug>:-Os>
        $<$<CONFIG:Release>:-Os>
    )

    add_dependencies(adump_server_proto_obj adump_server_proto)
    list(APPEND ADUMP_SERVER_PROTO_OBJECTS $<TARGET_OBJECTS:adump_server_proto_obj>)
endif()

if(PRODUCT STREQUAL "ascend031")
    set(adump_proto_object_srcs
        ${adumpSocProtoSrcs}
    )
else()
    set(adump_proto_object_srcs
        ${adump_server_proto_srcs}
        ${adumpBaseProtoSrcs}
    )
endif()

add_library(adump_proto_obj OBJECT
    ${adump_proto_object_srcs}
)

target_include_directories(adump_proto_obj PRIVATE
    ${ADUMP_PROTO_INCLUDE_DIRS}
)

target_link_libraries(adump_proto_obj PRIVATE
    $<BUILD_INTERFACE:intf_pub>
    ascend_protobuf
)

set_target_properties(adump_proto_obj PROPERTIES
    POSITION_INDEPENDENT_CODE ON
)

target_compile_definitions(adump_proto_obj PRIVATE
    google=ascend_private
)

target_compile_options(adump_proto_obj PRIVATE
    -fvisibility=default
    -fvisibility-inlines-hidden
    -fPIC
    $<$<CONFIG:Debug>:-Os>
    $<$<CONFIG:Release>:-Os>
)

if(PRODUCT STREQUAL "ascend031")
    add_dependencies(adump_proto_obj adump_soc_protos)
else()
    add_dependencies(adump_proto_obj adump_server_proto ascend_dump_protos)
endif()

list(APPEND ADUMP_PROTO_OBJECTS $<TARGET_OBJECTS:adump_proto_obj>)

add_library(adump_proto_static_obj OBJECT
    ${adump_proto_object_srcs}
)

target_include_directories(adump_proto_static_obj PRIVATE
    ${ADUMP_PROTO_INCLUDE_DIRS}
)

target_link_libraries(adump_proto_static_obj PRIVATE
    $<BUILD_INTERFACE:intf_pub>
    ascend_protobuf
)

set_target_properties(adump_proto_static_obj PROPERTIES
    POSITION_INDEPENDENT_CODE ON
)

target_compile_definitions(adump_proto_static_obj PRIVATE
    google=ascend_private
)

target_compile_options(adump_proto_static_obj PRIVATE
    -fvisibility=hidden
    -fvisibility-inlines-hidden
    -fPIC
    $<$<CONFIG:Debug>:-O2>
    $<$<CONFIG:Release>:-O2>
)

if(PRODUCT STREQUAL "ascend031")
    add_dependencies(adump_proto_static_obj adump_soc_protos)
else()
    add_dependencies(adump_proto_static_obj adump_server_proto ascend_dump_protos)
endif()

list(APPEND ADUMP_PROTO_STATIC_OBJECTS $<TARGET_OBJECTS:adump_proto_static_obj>)
list(APPEND ADUMP_PROTO_LINK_LIBRARIES ascend_protobuf)
