# -----------------------------------------------------------------------------------------------------------
# Copyright (c) 2025 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# -----------------------------------------------------------------------------------------------------------
if (NOT ENABLE_OPEN_SRC)
    add_subdirectory(adda)
    add_subdirectory(adprof)
endif()
add_subdirectory(msprof)
add_subdirectory(profapi)
add_subdirectory(msprofiler)
add_subdirectory(profhal)# The ftrace collector binary is built and packaged by the oam-tools repository now
# (tools/profiler/bin/ftrace_collector); only the host side job that drives it stays here.

set(hdcCpp
    profhal/adx/stub/adx_prof_api.cpp
    profhal/adx/wrapper/hdc_api.cpp
    profhal/adx/wrapper/memory_utils.cpp
)

# 1911EP(310B) has no channel 145 and still uses the adda system-mode link.
# Keep adda/protobuf sources in one group so they can be removed together
# after 1911EP is sunset. Do not add a product macro because no usable
# 1911EP macro exists.
set(profimplAddaSystemCpp
    profimpl/collect/job_wrapper/src/job_device_rpc.cpp
    message/codec.cpp
    transport/hdc/data_handle.cpp
    transport/hdc/device_transport.cpp
    transport/hdc/hdc_transport.cpp
    transport/hdc/platform/rpc/dev_mgr_api.cpp
)

set(profimplGeneratedProto
    ${CMAKE_BINARY_DIR}/proto/profiler_proto/proto/profiler.pb.cc
)
set_source_files_properties(${profimplGeneratedProto} PROPERTIES GENERATED TRUE)

####################### libprofimpl.so ###########################
set(profimplCpp
    analyze/src/analyzer.cpp
    analyze/src/analyzer_base.cpp
    analyze/src/analyzer_ge.cpp
    analyze/src/analyzer_hwts.cpp
    analyze/src/analyzer_ffts.cpp
    analyze/src/analyzer_ts.cpp
    analyze/src/analyzer_rt.cpp
    analyze/src/stats_analyzer_api.cpp
    analyze/src/stats_analyzer.cpp
    analyze/src/op_desc_parser.cpp
    common/cmd_log/cmd_log.cpp
    common/config/config_manager.cpp
    common/config/feature_manager.cpp
    common/memory/chunk_pool.cpp
    common/platform/platform.cpp
    common/socket/local_socket.cpp
    common/statistics/perf_count.cpp
    common/thread/thread.cpp
    common/thread/thread_pool.cpp
    common/utils/utils.cpp
    common/utils/llc_event_utils.cpp
    common/json/json.cpp
    ${PROF_BASIC_DIR}/osal/osal.c
    common/validation/param_validation.cpp
    driver/channel/ai_drv_prof_api.cpp
    driver/devmgmt/ai_drv_dev_api.cpp
    driver/devmgmt/ai_drv_dsmi_api.cpp
    driver/devmgmt/msprof_drv_api.cpp
    profimpl/collect/job_wrapper/src/collection_job.cpp
    profimpl/collect/job_wrapper/src/collection_register.cpp
    profimpl/collect/job_wrapper/src/job_device_soc.cpp
    profimpl/collect/job_wrapper/src/job_factory.cpp
    profimpl/collect/job_wrapper/src/prof_channel_manager.cpp
    profimpl/collect/job_wrapper/src/prof_comm_job.cpp
    profimpl/collect/job_wrapper/src/prof_soc_pmu_job.cpp
    profimpl/collect/job_wrapper/src/prof_l2cache_job.cpp
    profimpl/collect/job_wrapper/src/prof_ts_job.cpp
    profimpl/collect/job_wrapper/src/prof_stars_job.cpp
    profimpl/collect/job_wrapper/src/prof_ccu_job.cpp
    profimpl/collect/job_wrapper/src/prof_hwts_log_job.cpp
    profimpl/collect/job_wrapper/src/prof_instr_perf_job.cpp
    profimpl/collect/job_wrapper/src/prof_biu_perf_job.cpp
    profimpl/collect/job_wrapper/src/prof_collect_info.cpp
    profimpl/collect/job_wrapper/src/prof_aicore_job.cpp
    profimpl/collect/job_wrapper/src/prof_aicpu_job.cpp
    profimpl/collect/job_wrapper/src/prof_sys_info_job.cpp
    profimpl/collect/job_wrapper/src/prof_hardware_mem_job.cpp
    profimpl/collect/job_wrapper/src/prof_dvpp_job.cpp
    profimpl/collect/job_wrapper/src/prof_lpm_job.cpp
    profimpl/collect/job_wrapper/src/prof_inter_connection_job.cpp
    profimpl/collect/job_wrapper/src/prof_io_job.cpp
    profimpl/collect/job_wrapper/src/prof_timer.cpp
    profimpl/collect/job_wrapper/src/prof_perf_job.cpp
    profimpl/collect/job_wrapper/src/prof_host_job.cpp
    profimpl/collect/job_wrapper/src/prof_diagnostic_job.cpp
    profimpl/collect/job_wrapper/src/prof_adprof_job.cpp
    profimpl/collect/job_wrapper/src/prof_drv_event.cpp
    profimpl/collect/job_wrapper/src/adprof_collector_proxy.cpp
    profimpl/collect/sys_runner/src/runtime_system_mode_runner.cpp
    # ProfSocTask is the CHANNEL_ADPROF main path. ProfRpcTask includes
    # job_device_rpc.h and crosses into the adda group above.
    msprofbin/src/msprof_task.cpp
    msprof/common/src/receive_data.cpp
    msprof/common/src/msprof_reporter.cpp
    msprof/dynamic_profiling/src/dyn_prof_server.cpp
    msprof/dynamic_profiling/src/dyn_prof_thread.cpp
    msprof/dynamic_profiling/src/dyn_prof_mgr.cpp
    msprof/engine/src/prof_acl_mgr.cpp
    msprof/engine/src/uploader_dumper.cpp
    msprof/msproftx/src/msprof_tx_manager.cpp
    msprof/msproftx/src/msprof_tx_reporter.cpp
    msprof/msproftx/src/prof_stamp_pool.cpp
    msprof/msproftx/mstx/src/mstx_domain_mgr.cpp
    msprof/msproftx/mstx/src/mstx_inject.cpp
    msprof/msproftx/mstx/src/mstx_data_handler.cpp
    msprof/devprof/src/devprof_drv_aicpu.cpp
    msprof/devprof/src/devprof_common.cpp
    profimpl/adapter/src/command_handle.cpp
    profimpl/adapter/src/compute_config_adapter.cpp
    profimpl/adapter/src/compute_profiling_manager.cpp
    profimpl/adapter/src/msprofiler_impl.cpp
    profimpl/adapter/src/msprofiler_adaptor.cpp
    profimpl/adapter/src/msproftx_adaptor.cpp
    profimpl/adapter/src/msprofiler_acl_api.cpp
    profimpl/adapter/src/json_parser.cpp
    profimpl/report/prof_reporter_mgr.cpp
    profimpl/aicpu/prof_aicpu_api.cpp
    profimpl/aicpu/prof_hal_plugin.cpp
    profimpl/platform/platform_interface.cpp
    profimpl/platform/base_analyzer.cpp
    profimpl/platform/mini_v3_platform.cpp
    profimpl/platform/cloud_v2_platform.cpp
    profimpl/platform/cloud_platform.cpp
    profimpl/platform/dc_platform.cpp
    task_handle/src/device.cpp
    task_handle/src/info_json.cpp
    task_handle/src/prof_manager.cpp
    task_handle/src/prof_params_adapter.cpp
    task_handle/src/prof_task.cpp
    task_handle/src/task_relationship_mgr.cpp
    transport/file_ageing.cpp
    transport/file_slice.cpp
    transport/file_transport.cpp
    transport/injection_transport.cpp
    transport/pipe_transport.cpp
    transport/parser_transport.cpp
    transport/stats_transport.cpp
    transport/prof_channel.cpp
    transport/uploader.cpp
    transport/uploader_mgr.cpp
    transport/hash_data.cpp
    transport/hdc/helper_transport.cpp
    transport/ctrl_files_dumper.cpp
    ${CppPath}
)

if(NOT BUILD_PROFILING_OPEN_PROJECT)
    list(APPEND profimplCpp
        profimpl/platform/modena_platform.cpp
        profimpl/platform/nano_platform.cpp
        profimpl/platform/david_platform.cpp
        profimpl/platform/david_lite_platform.cpp
        profimpl/platform/david_v121_platform.cpp
        profimpl/platform/mini_platform.cpp
        profimpl/platform/tiny_v1_platform.cpp
    )
endif()

# 扩展平台（module ext）源文件隔离：仅MODULE_EXT使能时编入，默认（蓝区）构建不依赖modext目录
set(ENABLE_MODULE_EXT OFF)
if(DEFINED MODULE_EXT AND NOT (MODULE_EXT STREQUAL "") AND
    NOT (MODULE_EXT STREQUAL "False") AND NOT (MODULE_EXT STREQUAL "false") AND
    NOT (MODULE_EXT STREQUAL "OFF") AND NOT (MODULE_EXT STREQUAL "0"))
    set(ENABLE_MODULE_EXT ON)
    if(NOT DEFINED MSPROF_MODULE_EXT_ROOT)
        get_filename_component(MSPROF_MODULE_EXT_ROOT "${RUNTIME_DIR}/../modext/runtime_modext" ABSOLUTE)
    endif()
    set(MSPROF_MODULE_EXT_CMAKE
        "${MSPROF_MODULE_EXT_ROOT}/src/dfx/msprof/collector/dvvp/cmake/msprof_module_ext.cmake")
    if(NOT EXISTS "${MSPROF_MODULE_EXT_CMAKE}")
        message(FATAL_ERROR "Profiling module ext cmake not found: ${MSPROF_MODULE_EXT_CMAKE}")
    endif()
    include("${MSPROF_MODULE_EXT_CMAKE}")
    if(NOT BUILD_PROFILING_OPEN_PROJECT)
        list(APPEND profimplCpp ${MSPROF_MODULE_EXT_PLATFORM_CPP})
    endif()
endif()

set(profimplInc
    ${RUNTIME_DIR}/graphengine/inc/external
    ${RUNTIME_DIR}/graphengine/inc/framework/common
    ${RUNTIME_DIR}/inc
    ${RUNTIME_DIR}/pkg_inc/aicpu_sched
    ${RUNTIME_DIR}/src/queue_schedule/dgwclient/inc
    ${RUNTIME_DIR}/pkg_inc/driver
    ${RUNTIME_DIR}/include/external
    ${RUNTIME_DIR}/include/external/acl
    ${LIBC_SEC_HEADER}
    ${RUNTIME_DIR}/src/inc
    ${RUNTIME_DIR}/src/dfx/msprof/inc/toolchain
    msprof/dynamic_profiling/include
    msprof/engine/include
    msprof/common/include
    msprof/drvprof/include
    msprof/devprof/include
    msprof/platform/include
    msprof/msproftx/include
    msprof/msproftx/mstx/inc
    analyze/inc
    common
    common/errno
    common/json
    ${PROF_BASIC_DIR}/osal
    common/logger
    common/queue
    common/singleton
    common/utils
    common/config
    common/validation
    common/statistics
    common/platform
    profhal/adx/inc
    profhal/halinc
    profimpl/adapter/inc
    profimpl/report
    profimpl/aicpu
    profimpl/platform
    profimpl/inc
    msprofiler/
    message
    transport
    task_handle/include
    driver/inc
    profimpl/collect/job_wrapper/include
    profimpl/collect/sys_runner/include
    msprofbin/include
    ${CMAKE_CURRENT_SOURCE_DIR}
)

# host ftrace job: implementation is platform neutral (the Windows path returns
# PROFILING_NOTSUPPORT), so it is always compiled in.
list(APPEND profimplCpp profimpl/collect/job_wrapper/src/prof_host_ftrace_job.cpp)

# host PMU counting job: perf_event_open is Linux only, the file guards itself with _WIN32.
list(APPEND profimplCpp
    profimpl/collect/job_wrapper/src/prof_host_pmu_job.cpp
    profimpl/collect/job_wrapper/src/pmu_event_resolver.cpp
    profimpl/collect/job_wrapper/src/pmu_counter_collector.cpp
)

set(profimplFwcSrc
    ${profimplCpp}
    # 1911EP/310B adda compatibility sources; delete this group together
    # with the protobuf definitions and link dependency after sunset.
    ${profimplAddaSystemCpp}
    ${profimplGeneratedProto}
)

add_library(profimpl_fwk_share SHARED
    ${profimplFwcSrc}
    depend/wrapper/error_manager/msprof_error_manager.cpp
    ${hdcCpp}
)

target_include_directories(profimpl_fwk_share PRIVATE
    ${profimplInc}
    ${CMAKE_BINARY_DIR}/proto/profiler_proto
    ${RUNTIME_DIR}/graphengine/inc
    ${RUNTIME_DIR}/graphengine/inc/framework
    depend/include/wrapper
    profapi/inc
    $<$<BOOL:${ENABLE_MODULE_EXT}>:${MSPROF_MODULE_EXT_PLATFORM_INC}>
)

set_target_properties(profimpl_fwk_share
    PROPERTIES
    OUTPUT_NAME $<IF:$<STREQUAL:${TARGET_SYSTEM_NAME},Windows>,libprofimpl,profimpl>
    LIBRARY_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
)

target_compile_definitions(profimpl_fwk_share PRIVATE
    # Required by the generated profiler.pb.cc and adda codec sources.
    google=ascend_private
    $<$<STREQUAL:${CMAKE_BUILD_TYPE},Debug>:MSPROF_DEBUG>
    $<$<STREQUAL:${TARGET_SYSTEM_NAME},Windows>:NOMINMAX>
    $<$<STREQUAL:${TARGET_SYSTEM_NAME},Windows>:WIN32>
    $<$<BOOL:${ENABLE_MODULE_EXT}>:${MSPROF_MODULE_EXT_COMPILE_DEFINITIONS}>
)

if(BUILD_PROFILING_OPEN_PROJECT)
    target_compile_definitions(profimpl_fwk_share PRIVATE
        BUILD_PROFILING_OPEN_PROJECT
    )
endif()

target_compile_options(profimpl_fwk_share PRIVATE
    -fPIC
    -shared
    -fstack-protector-all
    -fno-strict-aliasing
    -fno-common
    -Wall
    -Wextra
    -Wfloat-equal
    $<$<CONFIG:Release>:-D_FORTIFY_SOURCE=2 -Os>
    $<$<CONFIG:Debug>:-D_FORTIFY_SOURCE=2 -Os>
    $<$<AND:$<STREQUAL:${TARGET_SYSTEM_NAME},Windows>,$<STREQUAL:${CMAKE_CONFIGURATION_TYPES},Debug>>:/MTd>
    $<$<AND:$<STREQUAL:${TARGET_SYSTEM_NAME},Windows>,$<STREQUAL:${CMAKE_CONFIGURATION_TYPES},Release>>:/MT>
)

target_link_options(profimpl_fwk_share PRIVATE
    -Wl,-z,relro,-z,now,-z,noexecstack
    -Wl,-Bsymbolic
    -Wl,--exclude-libs=ALL
)

# msprof 通用服务器场景：libprofimpl.so(host) 内所有驱动符号调用均已改为通过 MsprofDrvApi
# 运行期 dlopen("libascend_hal.so")/dlsym 加载，链接期不再需要 ascend_hal_stub，
# 避免 NEEDED 表带上 libascend_hal.so（无驱动包环境下会导致本 so 加载期失败）。

target_link_libraries(profimpl_fwk_share PRIVATE
    $<BUILD_INTERFACE:intf_pub>
    $<BUILD_INTERFACE:mmpa_headers>
    $<BUILD_INTERFACE:msprof_headers>
    $<BUILD_INTERFACE:adump_headers>
    $<BUILD_INTERFACE:slog_headers>
    $<BUILD_INTERFACE:npu_runtime_headers>
    c_sec
    unified_dlog
    mmpa
    error_manager
    # 1911EP/310B adda compatibility dependency; remove after sunset.
    ascend_protobuf_static
)

# 1911EP/310B adda compatibility dependency; remove after sunset.
add_dependencies(profimpl_fwk_share profiler_proto)

install(TARGETS profimpl_fwk_share OPTIONAL
    LIBRARY DESTINATION ${INSTALL_LIBRARY_DIR}
)

add_library(profimpl ALIAS profimpl_fwk_share)
####################### libprofimpl.so ###########################

####################### libprofimpl.so for device ###########################

set(devprofimplCpp
    msprof/common/src/receive_data.cpp
    msprof/devprof/src/devprof_drv_aicpu.cpp
    msprof/devprof/src/devprof_drv_adprof.cpp
    msprof/devprof/src/devprof_common.cpp
    msprof/devprof/src/adprof_collector.cpp
    msprof/devprof/src/devprof_msprof_api.cpp
    msprof/devprof/src/devprof_adprof_api.cpp
    ${PROF_BASIC_DIR}/osal/osal.c
    common/config/config_manager.cpp
    common/memory/chunk_pool.cpp
    common/statistics/perf_count.cpp
    common/thread/thread.cpp
    common/thread/thread_pool.cpp
    common/utils/utils.cpp
    common/cmd_log/cmd_log.cpp
    common/validation/param_validation.cpp
    common/platform/platform.cpp
    depend/stub/error_manager/msprof_error_manager_stub.cpp
    driver/devmgmt/ai_drv_dev_api.cpp
    driver/devmgmt/msprof_drv_api.cpp
    message/codec.cpp
    common/json/json.cpp
    transport/hdc/helper_transport.cpp
    transport/uploader.cpp
    transport/uploader_mgr.cpp
    transport/hash_data.cpp
    profimpl/platform/platform_interface.cpp
    profimpl/platform/base_analyzer.cpp
    profimpl/adapter/src/json_parser.cpp
    profimpl/collect/job_wrapper/src/prof_perf_job.cpp
    profimpl/collect/job_wrapper/src/adprof_collector_proxy.cpp
    profimpl/collect/job_wrapper/src/prof_hardware_mem_job.cpp
    profimpl/collect/job_wrapper/src/prof_sys_info_job.cpp
    profimpl/collect/job_wrapper/src/prof_timer.cpp
    profimpl/collect/job_wrapper/src/collection_job.cpp
    profimpl/collect/job_wrapper/src/prof_comm_job.cpp
    profimpl/collect/job_wrapper/src/prof_channel_manager.cpp
    profhal/adx/stub/adx_prof_api.cpp
    profhal/adx/wrapper/hdc_api.cpp
    driver/channel/ai_drv_prof_api.cpp
    transport/prof_channel.cpp
    profhal/adx/wrapper/memory_utils.cpp
    ${CppPath}
)

add_library(profimpl_share_device SHARED
    ${devprofimplCpp}
)

target_include_directories(profimpl_share_device PRIVATE
    ${RUNTIME_DIR}/src/inc/
    ${RUNTIME_DIR}/src/dfx/msprof/inc/toolchain
    ${RUNTIME_DIR}/src/dfx/msprof/inc
    ${LIBC_SEC_HEADER}
    ${RUNTIME_DIR}/pkg_inc/driver
    ${RUNTIME_DIR}/include/external
    msprof/
    msprof/drvprof
    msprof/drvprof/include
    msprof/devprof/include
    msprof/common/include
    msprof/platform/include
    msprof/engine/include
    ./
    common
    common/validation
    common/errno
    common/logger
    common/queue
    common/singleton
    common/utils
    common/cmd_log
    common/json
    ${PROF_BASIC_DIR}/osal
    common/config
    driver/inc
    depend/include/stub
    message
    transport
    profhal/adx/inc
    profhal/halinc
    profimpl/inc
    msprof/msproftx/mstx/inc
    profimpl/platform
    profimpl/adapter/inc
    profimpl/collect/job_wrapper/include
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_compile_definitions(profimpl_share_device PRIVATE
    MSPROF_LIB
    google=ascend_private
    EP_MODE
    $<$<BOOL:${ENABLE_MODULE_EXT}>:${MSPROF_MODULE_EXT_COMPILE_DEFINITIONS}>
)

if(BUILD_PROFILING_OPEN_PROJECT)
    target_compile_definitions(profimpl_share_device PRIVATE
        BUILD_PROFILING_OPEN_PROJECT
    )
endif()

set_target_properties(profimpl_share_device
    PROPERTIES
    OUTPUT_NAME profimpl
    LIBRARY_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/device
)

target_compile_options(profimpl_share_device PRIVATE
    -fPIC
    -shared
    -fstack-protector-all
    -fno-strict-aliasing
    -fno-common
    -Wall
    -Wextra
    -Wfloat-equal
    $<$<CONFIG:Release>:-D_FORTIFY_SOURCE=2 -Os>
    $<$<CONFIG:Debug>:-D_FORTIFY_SOURCE=2 -Os>
)

target_link_options(profimpl_share_device PRIVATE
    -Wl,-z,relro,-z,now,-z,noexecstack
    -Wl,-Bsymbolic
    -Wl,--exclude-libs=ALL
)

target_link_libraries(profimpl_share_device PRIVATE
    $<BUILD_INTERFACE:intf_pub>
    $<BUILD_INTERFACE:mmpa_headers>
    $<BUILD_INTERFACE:slog_headers>
    $<BUILD_INTERFACE:adump_headers>
    $<BUILD_INTERFACE:msprof_headers>
    $<BUILD_INTERFACE:error_manager_headers>
    c_sec
    unified_dlog
    mmpa
    ascend_hal_stub
    ascend_protobuf_static
)

install(TARGETS profimpl_share_device OPTIONAL
    LIBRARY DESTINATION ${INSTALL_LIBRARY_DIR}
)
