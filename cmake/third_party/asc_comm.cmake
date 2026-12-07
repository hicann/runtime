# -----------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# -----------------------------------------------------------------------------------------------------------

set(ASC_COMM_BRANCH "master")

set(ASC_COMM_SOURCE_DIR "" CACHE PATH "asc-comm source directory")
if(NOT ASC_COMM_SOURCE_DIR)
    set(_asc_comm_candidates
        "${RUNTIME_DIR}/../asc-comm"
        "${RUNTIME_DIR}/../asc/asc-comm"
        "${CANN_3RD_LIB_PATH}/asc-comm"
    )
    foreach(_candidate IN LISTS _asc_comm_candidates)
        if(EXISTS "${_candidate}/CMakeLists.txt")
            get_filename_component(ASC_COMM_SOURCE_DIR "${_candidate}" REALPATH)
            break()
        endif()
    endforeach()
endif()

if(NOT ASC_COMM_SOURCE_DIR)
    include(FetchContent)
    if(EXISTS "${CMAKE_BINARY_DIR}/_deps/asc_comm-subbuild")
        file(REMOVE_RECURSE "${CMAKE_BINARY_DIR}/_deps/asc_comm-subbuild")
    endif()
    FetchContent_Declare(
        asc_comm
        GIT_REPOSITORY https://gitcode.com/cann/asc-comm.git
        GIT_TAG "origin/${ASC_COMM_BRANCH}"
        GIT_PROGRESS TRUE
        SOURCE_DIR "${CANN_3RD_LIB_PATH}/asc-comm"
    )
    FetchContent_GetProperties(asc_comm)
    if(NOT asc_comm_POPULATED)
        FetchContent_Populate(asc_comm)
    endif()
    set(ASC_COMM_SOURCE_DIR "${asc_comm_SOURCE_DIR}")
endif()

if(NOT EXISTS "${ASC_COMM_SOURCE_DIR}/CMakeLists.txt")
    message(FATAL_ERROR "asc-comm source not found; set ASC_COMM_SOURCE_DIR")
endif()

get_filename_component(ASC_COMM_SOURCE_DIR "${ASC_COMM_SOURCE_DIR}" REALPATH)
message(STATUS "[asc-comm] found source dir: ${ASC_COMM_SOURCE_DIR}")

if(NOT EXISTS "${ASC_COMM_SOURCE_DIR}/src/aicpu/CMakeLists.txt")
    message(FATAL_ERROR "Device packaging requires ${ASC_COMM_SOURCE_DIR}/src/aicpu/CMakeLists.txt")
endif()

add_subdirectory("${ASC_COMM_SOURCE_DIR}/src/aicpu" "${CMAKE_BINARY_DIR}/asc-comm-build")
if(NOT TARGET asccomm_aicpu)
    message(FATAL_ERROR "asc-comm target asccomm_aicpu not found")
endif()
