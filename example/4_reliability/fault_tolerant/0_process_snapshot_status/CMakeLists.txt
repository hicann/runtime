# -----------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# -----------------------------------------------------------------------------------------------------------

cmake_minimum_required(VERSION 3.16.0)
project(Runtime_Process_Snapshot_Status_Sample LANGUAGES CXX)

# Match resolve_cann_env.sh: only the outer architecture directory uses the canonical name.
set(CANN_ARCH_DIR "")
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64)$")
    set(CANN_ARCH_DIR "${ASCEND_CANN_PACKAGE_PATH}/x86_64-linux")
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$")
    set(CANN_ARCH_DIR "${ASCEND_CANN_PACKAGE_PATH}/aarch64-linux")
endif()

set(ACL_RT_LIBRARY "")
if(EXISTS "${ASCEND_CANN_PACKAGE_PATH}/include/acl/acl.h" AND
   EXISTS "${ASCEND_CANN_PACKAGE_PATH}/lib64/libacl_rt.so")
    set(ACL_INCLUDE_DIR "${ASCEND_CANN_PACKAGE_PATH}/include")
    set(ACL_RT_LIBRARY "${ASCEND_CANN_PACKAGE_PATH}/lib64/libacl_rt.so")
elseif(CANN_ARCH_DIR AND EXISTS "${CANN_ARCH_DIR}/include/acl/acl.h")
    set(ACL_INCLUDE_DIR "${CANN_ARCH_DIR}/include")
    foreach(lib_dir IN ITEMS lib64 devlib "devlib/linux/${CMAKE_SYSTEM_PROCESSOR}")
        if(EXISTS "${CANN_ARCH_DIR}/${lib_dir}/libacl_rt.so")
            set(ACL_RT_LIBRARY "${CANN_ARCH_DIR}/${lib_dir}/libacl_rt.so")
            break()
        endif()
    endforeach()
endif()
if(NOT ACL_RT_LIBRARY)
    message(FATAL_ERROR "ASCEND_CANN_PACKAGE_PATH must point to a CANN installation with ACL headers and libacl_rt.so")
endif()

find_package(Threads REQUIRED)
add_executable(main main.cpp)
target_include_directories(main PRIVATE "${ACL_INCLUDE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/../../..")
target_compile_options(main PRIVATE -O2 -std=c++17 -D_GLIBCXX_USE_CXX11_ABI=0 -Wall -Werror)
target_link_libraries(main PRIVATE "${ACL_RT_LIBRARY}" Threads::Threads)
