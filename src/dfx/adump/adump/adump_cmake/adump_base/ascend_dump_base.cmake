# -----------------------------------------------------------------------------------------------------------
# Copyright (c) 2025 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# -----------------------------------------------------------------------------------------------------------

# 预留变量：由外部构建入口注入；开源默认构建为空。
# 用 if(NOT DEFINED) 守卫，避免子目录 CACHE 声明清空父作用域已注入的普通变量。
if(NOT DEFINED ADUMP_MODULE_EXT_PLATFORM_CPP)
    set(ADUMP_MODULE_EXT_PLATFORM_CPP "" CACHE STRING "Reserved: extension platform source files")
endif()
if(NOT DEFINED ADUMP_MODULE_EXT_PLATFORM_INC)
    set(ADUMP_MODULE_EXT_PLATFORM_INC "" CACHE STRING "Reserved: extension platform include dirs")
endif()
if(NOT DEFINED ADUMP_MODULE_EXT_COMPILE_DEFINITIONS)
    set(ADUMP_MODULE_EXT_COMPILE_DEFINITIONS "" CACHE STRING "Reserved: extension platform compile definitions")
endif()

set(ascendDumpBaseSrcList
    ${ADUMP_ADUMP_DIR}/adx_dump_process.cpp
    ${ADUMP_ADUMP_DIR}/adx_dump_record.cpp
    ${ADUMP_ADUMP_DIR}/common/adump_dsmi.cpp
    ${ADUMP_ADUMP_DIR}/common/platform/cloud_v2_platform.cpp
    ${ADUMP_ADUMP_DIR}/common/platform/cloud_v4_platform.cpp
    ${ADUMP_ADUMP_DIR}/common/platform/cloud_v5_platform.cpp
    ${ADUMP_ADUMP_DIR}/common/platform/cloud_v6_platform.cpp
    ${ADUMP_ADUMP_DIR}/common/platform/dc_platform.cpp
    ${ADUMP_ADUMP_DIR}/common/adump_platform_api/adump_platform_api.cpp
    ${ADUMP_ADUMP_DIR}/common/file.cpp
    ${ADUMP_ADUMP_DIR}/common/json_parser.cpp
    ${ADUMP_ADUMP_DIR}/common/lib_path.cpp
    ${ADUMP_ADUMP_DIR}/common/path.cpp
    ${ADUMP_ADUMP_DIR}/common/str_utils.cpp
    ${ADUMP_ADUMP_DIR}/common/sys_utils.cpp
    ${ADUMP_ADUMP_DIR}/exception/adx_exception_callback.cpp
    ${ADUMP_ADUMP_DIR}/exception/dump_args.cpp
    ${ADUMP_ADUMP_DIR}/exception/dfx_args_parser.cpp
    ${ADUMP_ADUMP_DIR}/exception/dump_args_callback.cpp
    ${ADUMP_ADUMP_DIR}/exception/dump_core/dump_core.cpp
    ${ADUMP_ADUMP_DIR}/exception/dump_core/dump_core_register.cpp
    ${ADUMP_ADUMP_DIR}/exception/dump_ELF.cpp
    ${ADUMP_ADUMP_DIR}/exception/dump_file.cpp
    ${ADUMP_ADUMP_DIR}/exception/dump_operator.cpp
    ${ADUMP_ADUMP_DIR}/exception/dump_tensor_plugin.cpp
    ${ADUMP_ADUMP_DIR}/exception/exception_dumper.cpp
    ${ADUMP_ADUMP_DIR}/exception/exception_dumper_platform.cpp
    ${ADUMP_ADUMP_DIR}/exception/pcie_through_detector.cpp
    ${ADUMP_ADUMP_DIR}/exception/exception_info_common.cpp
    ${ADUMP_ADUMP_DIR}/exception/kernel_info_collector.cpp
    ${ADUMP_ADUMP_DIR}/exception/kernel_symbol_locator.cpp
    ${ADUMP_ADUMP_DIR}/exception/kernel_source_symbolizer.cpp
    ${ADUMP_ADUMP_DIR}/exception/kernel_pc_fixer.cpp
    ${ADUMP_ADUMP_DIR}/exception/thread_manager.cpp
    ${ADUMP_ADUMP_DIR}/impl/dump_datatype.cpp
    ${ADUMP_ADUMP_DIR}/impl/dump_memory.cpp
    ${ADUMP_ADUMP_DIR}/impl/dump_op_cache.cpp
    ${ADUMP_ADUMP_DIR}/impl/dump_param_pool.cpp
    ${ADUMP_ADUMP_DIR}/impl/dump_setting.cpp
    ${ADUMP_ADUMP_DIR}/impl/dump_tensor.cpp
    ${ADUMP_ADUMP_DIR}/impl/dump_config_converter.cpp
    ${ADUMP_ADUMP_DIR}/manage/adump_api.cpp
    ${ADUMP_ADUMP_DIR}/manage/adump_api_platform.cpp
    ${ADUMP_ADUMP_DIR}/manage/dump_manager/dump_manager.cpp
    ${ADUMP_ADUMP_DIR}/manage/dump_manager/dump_stream_info.cpp
    ${ADUMP_ADUMP_DIR}/manage/dump_manager/dump_manager_platform.cpp
    ${ADUMP_ADUMP_DIR}/operator/operator_dumper.cpp
    ${ADUMP_ADUMP_DIR}/operator/dump_ability_probe.cpp
    ${ADUMP_ADUMP_DIR}/operator/kernel_dfx_dumper.cpp
    ${ADUMP_ADUMP_DIR}/operator/dfx_info_parser.cpp
    ${ADUMP_ADUMP_DIR}/operator/dfx_printf_parser.cpp
    ${ADUMP_ADUMP_DIR}/printf/dump_printf/dump_printf.cpp
    ${ADUMP_ADUMP_DIR}/printf/dump_printf/dump_printf_platform.cpp
    ${ADUMP_ADUMP_DIR}/printf/fp16_t.cpp
    ${ADUMP_ADUMP_DIR}/printf/hifloat.cpp
)

# 模块扩展平台源文件需排在默认源文件列表之前，保证其静态注册对象先于AdumpInit构造，避免静态初始化顺序竞态。
set(ascendDumpExtPlatformSrcList "")
if(ADUMP_ENABLE_MODULE_EXT)
    set(ascendDumpExtPlatformSrcList ${ADUMP_MODULE_EXT_PLATFORM_CPP})
endif()

set(ascendDumpCoupleBaseSrcList
    ${ascendDumpExtPlatformSrcList}
    ${ascendDumpBaseSrcList}
    ${ADUMP_ADUMP_DIR}/operator/operator_preliminary/operator_preliminary_device.cpp
)

set(ascendDumpDeCoupleBaseSrcList
    ${ascendDumpExtPlatformSrcList}
    ${ascendDumpBaseSrcList}
    ${ADUMP_ADUMP_DIR}/operator/operator_preliminary/operator_preliminary.cpp
    ${ADUMP_ADUMP_DIR}/operator/operator_preliminary/operator_preliminary_platform.cpp
)

set(ascendDumpBaseHeaderList
    # base/err_msg.h (adump_error_manager.h) lives here; kept target-scoped rather than added to the
    # adump_headers INTERFACE, which 60+ unrelated targets consume.
    ${PROJECT_TOP_DIR}/include/dfx
    ${ADUMP_PROTO_INCLUDE_DIRS}
    ${ADUMP_DIR}/adcore/
    ${ADUMP_ADUMP_DIR}/
    ${ADUMP_ADUMP_DIR}/common/
    ${ADUMP_ADUMP_DIR}/common/adump_platform_api/
    ${ADUMP_ADUMP_DIR}/exception/
    ${ADUMP_ADUMP_DIR}/exception/dump_core/
    ${ADUMP_ADUMP_DIR}/impl/
    ${ADUMP_ADUMP_DIR}/manage/
    ${ADUMP_ADUMP_DIR}/manage/dump_manager/
    ${ADUMP_ADUMP_DIR}/operator/
    ${ADUMP_ADUMP_DIR}/operator/operator_preliminary/
    ${RUNTIME_DIR}/src/runtime/core/inc/dfx
    ${ADUMP_ADUMP_DIR}/printf/
    ${ADUMP_ADUMP_DIR}/printf/dump_printf/
    ${LIBC_SEC_HEADER}
    ${PROJECT_TOP_DIR}/pkg_inc
    ${ADUMP_DEPENDENCE_INC}/aicpu/
)


# pkg_inc/runtime/runtime 下废弃接口调用错误抑制
set(ascendDumpBaseCompileDefinitions
    RT_RUNTIME_DISABLE_DEPRECATED_WARNINGS
)

if(ADUMP_ENABLE_MODULE_EXT)
    list(APPEND ascendDumpBaseHeaderList ${ADUMP_MODULE_EXT_PLATFORM_INC})
    list(APPEND ascendDumpBaseCompileDefinitions ${ADUMP_MODULE_EXT_COMPILE_DEFINITIONS})
endif()

set(ascendDumpBaseCompileOptions
    -fno-common
    -fstack-protector-all
    -Wall
    -Werror
    -Wextra
    -Wfloat-equal
    -Wformat
    -Wno-array-bounds
    -fvisibility=hidden
    -fvisibility-inlines-hidden
    $<$<CONFIG:Debug>:-ftrapv>
    $<$<CONFIG:Debug>:-D_FORTIFY_SOURCE=2 -Os>
    $<$<CONFIG:Release>:-D_FORTIFY_SOURCE=2 -Os>
)

set(ascendDumpBaseLinkOptions
    -Wl,-z,relro,-z,now,-z,noexecstack
    -Wl,-Bsymbolic
    -Wl,--exclude-libs,ALL
)

set(ascendDumpBaseLinkLibraries
    $<BUILD_INTERFACE:intf_pub>
    $<BUILD_INTERFACE:mmpa_headers>
    $<BUILD_INTERFACE:slog_headers>
    $<BUILD_INTERFACE:npu_runtime_headers>
    $<BUILD_INTERFACE:npu_runtime_inner_headers>
    $<BUILD_INTERFACE:msprof_headers>
    $<BUILD_INTERFACE:adump_headers>
    $<BUILD_INTERFACE:adcore_headers>
    $<BUILD_INTERFACE:adcore>
    json
    -Wl,--no-as-needed
    ${ADUMP_PROTO_LINK_LIBRARIES}
    unified_dlog
    runtime
    # MsprofRegisterCallback 符号来源：非 Windows 由 profapi_share 提供；
    # Windows 上 profapi 只构建 profapi_stub（静态空实现，见 profapi/CMakeLists.txt），
    # 链接 profapi_share 会因 target 不存在导致链接失败。
    # profapi 库需位于 -Wl,--as-needed 之前，防止运行时调用的 Msprof* 符号被裁剪。
    $<$<STREQUAL:${TARGET_SYSTEM_NAME},Windows>:profapi_stub>
    $<$<NOT:$<STREQUAL:${TARGET_SYSTEM_NAME},Windows>>:profapi_share>
    -Wl,--as-needed
    -ldl
)

set(ascendDumpStaticCompileOptions
    -fno-common
    -fstack-protector-all
    -Wall
    -Werror
    -Wextra
    -Wfloat-equal
    -Wno-array-bounds
    -fvisibility=hidden
    -fvisibility-inlines-hidden
    $<$<CONFIG:Debug>:-ftrapv>
    $<$<CONFIG:Debug>:-D_FORTIFY_SOURCE=2 -O2>
    $<$<CONFIG:Release>:-D_FORTIFY_SOURCE=2 -O2>
)
