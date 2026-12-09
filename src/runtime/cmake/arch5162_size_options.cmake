# -----------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# -----------------------------------------------------------------------------------------------------------
include_guard(GLOBAL)

option(ARCH5162_ENABLE_LTO "Enable Release IPO for arch5162 Runtime when supported" ON)

function(configure_arch5162_size_options runtime_target)
    if(NOT "${PRODUCT}" STREQUAL "ascend5162"
       OR NOT "${CMAKE_SYSTEM_NAME}" STREQUAL "Linux")
        return()
    endif()
    if(NOT CMAKE_CONFIGURATION_TYPES AND NOT "${CMAKE_BUILD_TYPE}" STREQUAL "Release")
        return()
    endif()

    set_property(TARGET ${runtime_target}
        PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE FALSE)
    if(NOT ARCH5162_ENABLE_LTO)
        return()
    endif()

    include(CheckIPOSupported)
    check_ipo_supported(RESULT ipo_supported LANGUAGES CXX)
    set_property(TARGET ${runtime_target}
        PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE ${ipo_supported})
    if(ipo_supported)
        target_link_options(${runtime_target} PRIVATE $<$<CONFIG:Release>:-Os>)
    endif()
endfunction()
