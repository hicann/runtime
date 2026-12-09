# -----------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# -----------------------------------------------------------------------------------------------------------

cmake_minimum_required(VERSION 3.18)

set(ASCENDC_CMAKE_DIR "$ENV{ASCENDC_CMAKE_DIR}" CACHE PATH "Ascend C CMake directory")
set(ASCEND_CANN_PACKAGE_PATH "$ENV{ASCEND_HOME_PATH}" CACHE PATH "CANN installation path")
set(CMAKE_ASC_ARCHITECTURES dav-3510)
list(PREPEND CMAKE_MODULE_PATH "${ASCENDC_CMAKE_DIR}/asc_modules")
find_package(ASC REQUIRED MODULE)
project(Simt_Sensor_Calibration_Sample LANGUAGES ASC CXX)

ascendc_fatbin_library(calibrate_readings_kernel kernel/calibrate_readings.cpp)
target_compile_options(calibrate_readings_kernel PRIVATE -O2 --enable-simt)

set(CANN_ARCH_PATH "${ASCEND_CANN_PACKAGE_PATH}/${CMAKE_SYSTEM_PROCESSOR}-linux")
find_path(ACL_INCLUDE_DIR NAMES acl/acl.h
    PATHS "${ASCEND_CANN_PACKAGE_PATH}/include" "${CANN_ARCH_PATH}/include"
    NO_DEFAULT_PATH REQUIRED
)
find_library(ACL_RT_LIBRARY NAMES acl_rt
    PATHS "${ASCEND_CANN_PACKAGE_PATH}/lib64" "${CANN_ARCH_PATH}/lib64"
          "${CANN_ARCH_PATH}/devlib/linux/${CMAKE_SYSTEM_PROCESSOR}" "${CANN_ARCH_PATH}/devlib"
    NO_DEFAULT_PATH REQUIRED
)

add_executable(main main.cpp)
target_include_directories(main PRIVATE "${ACL_INCLUDE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/../../..")
target_compile_options(main PRIVATE -O2 -std=c++17 -D_GLIBCXX_USE_CXX11_ABI=0 -Wall -Werror)
target_link_libraries(main PRIVATE "${ACL_RT_LIBRARY}")

install(TARGETS main RUNTIME DESTINATION bin)
install(TARGETS calibrate_readings_kernel LIBRARY DESTINATION fatbin/calibrate_readings_kernel)
