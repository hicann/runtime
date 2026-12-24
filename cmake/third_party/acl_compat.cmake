# -----------------------------------------------------------------------------------------------------------
# Copyright (c) 2025 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# -----------------------------------------------------------------------------------------------------------

add_custom_target(copy_acl_headers_and_libs)
set(ACL_DST_LIB_DIR "${CMAKE_BINARY_DIR}/lib_acl")
set(ACL_DST_COMPAT_DIR "${CMAKE_BINARY_DIR}/compat")
set(ACL_DST_INCLUDE_DIR "${CMAKE_BINARY_DIR}/include_acl")
if (ENABLE_OPEN_SRC AND NOT EXISTS "${ACL_DST_INCLUDE_DIR}")
    include(ExternalProject)
    set(ACL_DOWNLOAD_DIR "${CMAKE_BINARY_DIR}/download")
    set(ACL_SOURCE_DIR "${CMAKE_BINARY_DIR}/acl_compat")

    file(GLOB LOCAL_TAR_FILE "${CANN_3RD_LIB_PATH}/acl-compat_*_linux-${CMAKE_HOST_SYSTEM_PROCESSOR}.tar.gz")
    if (LOCAL_TAR_FILE)
        list(GET LOCAL_TAR_FILE -1 REQ_URL)
    else()
        set(REQ_URL "https://ascend-cann.obs.cn-north-4.myhuaweicloud.com/CANN/20261216_newest/acl-compat_9.3.0_linux-${TARGET_ARCH}.tar.gz")
    endif()
    include(ExternalProject)
    ExternalProject_Add(acl_compat_tar
            URL ${REQ_URL}
            TLS_VERIFY OFF
            DOWNLOAD_DIR ${ACL_DOWNLOAD_DIR}
            SOURCE_DIR ${ACL_SOURCE_DIR}
            CONFIGURE_COMMAND ""
            BUILD_COMMAND ""
            INSTALL_COMMAND ""
            UPDATE_COMMAND ""
            EXCLUDE_FROM_ALL TRUE
    )
    add_custom_target(_copy_acl_headers_and_libs
        COMMAND ${CMAKE_COMMAND} -E make_directory "${ACL_DST_LIB_DIR}"
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${ACL_SOURCE_DIR}/lib64" "${ACL_DST_LIB_DIR}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${ACL_DST_INCLUDE_DIR}"
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${ACL_SOURCE_DIR}/include" "${ACL_DST_INCLUDE_DIR}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${ACL_DST_COMPAT_DIR}"
        COMMAND ${CMAKE_COMMAND}
            "-DSOURCE_DIR=${ACL_SOURCE_DIR}/compat"
            "-DDESTINATION_DIR=${ACL_DST_COMPAT_DIR}"
            -P "${CMAKE_CURRENT_LIST_DIR}/../copy_optional_directory.cmake"
        DEPENDS acl_compat_tar 
        COMMENT "Copying ACL lib/include to lib_acl and include_acl"
        VERBATIM
    )
    add_dependencies(copy_acl_headers_and_libs _copy_acl_headers_and_libs)
endif()

if (ENABLE_OPEN_SRC)
    add_library(ascendcl SHARED IMPORTED GLOBAL)
    set_target_properties(ascendcl PROPERTIES
        IMPORTED_LOCATION "${ACL_DST_LIB_DIR}/libascendcl.so"
    )
    add_dependencies(ascendcl copy_acl_headers_and_libs)
endif()
