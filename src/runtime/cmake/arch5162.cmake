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
include(${RUNTIME_DIR}/pkg_inc/runtime/runtime/runtime_headers.cmake)
include(${RUNTIME_CMAKE_DIR}/runtime_api_stubs.cmake)
include(${RUNTIME_CMAKE_DIR}/acl_api_stubs.cmake)
include(${RUNTIME_CMAKE_DIR}/arch5162_size_options.cmake)

# Keep the arch5162 source boundary explicit. These sources provide real APIs;
# generated strong stubs override the unsupported APIs in each source.
set(RUNTIME_API_WEAK_REAL_SRC_FILES
    ${RUNTIME_API_DIR}/api_c.cc
    ${RUNTIME_API_DIR}/api_c_mem_queue.cc
    ${RUNTIME_API_DIR}/api_c_context.cc
    ${RUNTIME_API_DIR}/api_c_device.cc
    ${RUNTIME_API_DIR}/api_c_event.cc
    ${RUNTIME_API_DIR}/api_c_kernel.cc
    ${RUNTIME_API_DIR}/api_c_memory.cc
    ${RUNTIME_API_DIR}/api_c_model.cc
    ${RUNTIME_API_DIR}/api_c_soc.cc
    ${RUNTIME_API_DIR}/api_c_stream.cc

    # Counts below are unsupported API definitions in each source, matched against
    # arch5162_unsupported_runtime_api.def. The provider report groups APIs by
    # catalog module instead, which need not match their current source file.
    # Keep the catalog, unsupported API list, and source providers in sync.
    ${RUNTIME_API_DIR}/api_c_dqs.cc                        # 1 stub
    ${RUNTIME_API_DIR}/api_c_esched.cc                     # 9 stubs
    ${RUNTIME_API_DIR}/api_c_mbuf.cc                       # 17 stubs
    ${RUNTIME_API_DIR}/api_c_rt_config.cc                  # 13 stubs
    ${RUNTIME_API_DIR}/api_c_device_topology.cc            # 26 stubs
    ${RUNTIME_API_DIR}/api_c_snapshot.cc                   # 10 stubs
    ${RUNTIME_API_DIR}/api_c_soma.cc                       # 7 stubs
    ${RUNTIME_API_DIR}/api_c_standard_soc.cc               # 89 stubs
    ${RUNTIME_API_DIR}/api_c_task.cc                       # 8 stubs
    ${RUNTIME_API_DIR}/api_c_uvm.cc                        # 7 stubs
    ${RUNTIME_API_DIR}/api_c_xpu.cc                        # 4 stubs
    ${RUNTIME_API_DIR}/api_david.cc                        # 20 stubs
    ${RUNTIME_API_DIR}/api_preload_task.cc                 # 5 stubs
)
configure_runtime_api_weak_real_sources(arch5162 ${RUNTIME_API_WEAK_REAL_SRC_FILES})

generate_runtime_api_stubs(
    arch5162
    ${RUNTIME_CMAKE_DIR}/arch5162_unsupported_runtime_api.def
    RUNTIME_GENERATED_API_STUB_SOURCE
)

generate_acl_api_stubs(
    arch5162
    ${RUNTIME_CMAKE_DIR}/arch5162_unsupported_acl_api.def
    ACL_GENERATED_IMPL_STUB_SOURCE
)

generate_acl_rt_dispatch_stubs(
    arch5162
    ${RUNTIME_CMAKE_DIR}/arch5162_unsupported_acl_rt_dispatch.def
    ACL_GENERATED_RT_DISPATCH_STUB_SOURCE
)

set(ACL_IMPL_WEAK_REAL_SRC_FILES
    ${RUNTIME_DIR}/src/acl/aclrt_impl/acl.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/acl_rt_impl_base.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/allocator.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/callback.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/callback_api.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/context.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/data_buffer.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/device.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/dfx.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/event.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/group.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/kernel.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/label.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/memory.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/model_ri.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/notify.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/snapshot.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/stream.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/toolchain/dump.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/types/fp16.cpp
)

set(libruntime_v100_task_src_files
    ${RUNTIME_CORE_DIR}/src/task/task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/dump/dump_task_arch5162.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/barrier/barrier_task_stub.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/cmo/cmo_task_stub.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/random_num_task_stub.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/task_manager.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/cond_op/cond_op_label_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/cond_op/cond_op_manager.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/davinci/davinci_task_arch5162.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/davinci/davinci_kernel_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/davinci/davinci_multiple_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/dump/dump_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/event/notify_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/event/event_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/event/event_task_arch5162.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/maintenance/float_status_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/maintenance/maintenance_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/maintenance/maintenance_task_arch5162.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/memory/memory_task_arch5162.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/model/model_execute_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/model/model_aclgraph_exception_task_stub.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/model/model_graph_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/model/model_maintaince_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/model/model_task_arch5162.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/profiling/profiling_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/profiling/profiling_task_arch5162.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/stream/stream_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/stream/stream_task_arch5162.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/timeout_set/timeout_set_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_res_manage/task_res.cc
    ${RUNTIME_CORE_DIR}/src/task/task_submit/v100/task_submit.cc
    ${RUNTIME_CORE_DIR}/src/task/v100/memory_corruption_checker.cc
    ${RUNTIME_CORE_DIR}/src/task/v100/stub_task.cc
    ${RUNTIME_CORE_DIR}/src/task/v100/task_checker.cc
    ${RUNTIME_CORE_DIR}/src/task/arch5162/task_adapter.cc
    ${RUNTIME_CORE_DIR}/src/task/arch5162/task_execute_time.cc
)

set(libruntime_api_src_files
    ${RUNTIME_DIR}/src/runtime/api/api.cc
    ${RUNTIME_API_DIR}/acl/acl_api.cc
    ${RUNTIME_API_WEAK_REAL_SRC_FILES}
    ${RUNTIME_GENERATED_API_STUB_SOURCE}
    ${RUNTIME_DIR}/src/runtime/api/api_c_arch5162.cc
    ${RUNTIME_DIR}/src/runtime/api/api_global_err.cc
    ${RUNTIME_DIR}/src/runtime/api/api_handle_guard.cc
    ${RUNTIME_DIR}/src/runtime/api/inner.cc
)

set(libruntime_api_impl_src_files
    ${RUNTIME_API_DIR}/impl/api_decorator.cc
    ${RUNTIME_API_DIR}/impl/stub/api_decorator_stub.cc
    ${RUNTIME_API_DIR}/impl/api_error.cc
    ${RUNTIME_API_DIR}/acl/acl_api_error.cc
    ${RUNTIME_API_DIR}/acl/acl_api_error_stub.cc
    ${RUNTIME_API_DIR}/impl/api_impl.cc
    ${RUNTIME_API_DIR}/impl/api_impl_creator.cc
    ${RUNTIME_API_DIR}/impl/api_impl_event.cc
    ${RUNTIME_API_DIR}/impl/stub/api_impl_stub.cc
    ${RUNTIME_API_DIR}/impl/api_impl_arch5162.cc
    ${RUNTIME_API_DIR}/impl/stub/api_impl_memory_stub.cc
    ${RUNTIME_API_DIR}/impl/v100/api_impl_creator_c.cc
)

set(common_src_files
    ${RUNTIME_CORE_DIR}/src/common/args_buffer_guard.cc
    ${RUNTIME_CORE_DIR}/src/common/context_data_manage.cc
    ${RUNTIME_CORE_DIR}/src/common/dev_info_manage.cc
    ${RUNTIME_CORE_DIR}/src/common/errcode_manage.cc
    ${RUNTIME_API_DIR}/impl/stub/api_impl_snapshot_stub.cc
    ${RUNTIME_CORE_DIR}/src/common/error_code.cc
    ${RUNTIME_CORE_DIR}/src/common/error_message_manage.cc
    ${RUNTIME_CORE_DIR}/src/common/global_state_manager.cc
    ${RUNTIME_CORE_DIR}/src/common/heterogenous.cc
    ${RUNTIME_CORE_DIR}/src/common/inner_thread_local.cpp
    ${RUNTIME_CORE_DIR}/src/common/performance_record.cc
    ${RUNTIME_CORE_DIR}/src/common/prof_ctrl_callback_manager.cc
    ${RUNTIME_CORE_DIR}/src/common/profiling_agent.cc
    ${RUNTIME_CORE_DIR}/src/common/register_memory.cc
    ${RUNTIME_CORE_DIR}/src/common/rt_log.cc
    ${RUNTIME_CORE_DIR}/src/common/runtime_handle_guard.cc
    ${RUNTIME_CORE_DIR}/src/common/soc_info.cc
    ${RUNTIME_CORE_DIR}/src/common/task_fail_callback_data_manager.cc
    ${RUNTIME_CORE_DIR}/src/common/thread_local_container.cc
    ${RUNTIME_CORE_DIR}/src/common/utils.cc
)

set(libruntime_context_src_files
    ${RUNTIME_CORE_DIR}/src/context/context.cc
    ${RUNTIME_CORE_DIR}/src/context/context_manage.cc
)

set(libruntime_stream_common_src_files
    ${RUNTIME_CORE_DIR}/src/stream/coprocessor_stream.cc
    ${RUNTIME_CORE_DIR}/src/stream/ctrl_stream.cc
    ${RUNTIME_CORE_DIR}/src/stream/dvpp_grp.cc
    ${RUNTIME_CORE_DIR}/src/stream/engine_stream_observer.cc
    ${RUNTIME_CORE_DIR}/src/stream/stream.cc
    ${RUNTIME_CORE_DIR}/src/stream/arch5162/stream_sync_blocking.cc
    ${RUNTIME_FEATURE_DIR}/launch_manager/stub/stream_launch_manager_stub.cc
    ${RUNTIME_CORE_DIR}/src/stream/stream_factory.cc
    ${RUNTIME_CORE_DIR}/src/stream/stream_sqcq_manage.cc
)

# v100
set(libruntime_stream_src_files
    ${libruntime_stream_common_src_files}
    ${RUNTIME_CORE_DIR}/src/stream/stream_task_stars.cc
    ${RUNTIME_CORE_DIR}/src/stream/v100/stream_creator_c.cc
)

set(libruntime_profile_src_files
    ${RUNTIME_CORE_DIR}/src/profiler/api_profile_decorator.cc
    ${RUNTIME_CORE_DIR}/src/profiler/npu_driver_record.cc
    ${RUNTIME_CORE_DIR}/src/profiler/onlineprof.cc
    ${RUNTIME_CORE_DIR}/src/profiler/prof_map_ge_model_device.cc
    ${RUNTIME_CORE_DIR}/src/profiler/profiler.cc
    ${RUNTIME_CORE_DIR}/src/profiler/profiler_task_stars.cc
    ${RUNTIME_CORE_DIR}/src/profiler/profiler_task_common.cc
)

set(libruntime_arg_loader_files
    ${RUNTIME_CORE_DIR}/src/kernel/arg_loader/arg_manage_nocopy.cc
    ${RUNTIME_CORE_DIR}/src/kernel/arg_loader/uma_arg_loader_nocopy.cc
    ${RUNTIME_CORE_DIR}/src/kernel/arg_loader/arg_loader_utils.cc
    ${RUNTIME_CORE_DIR}/src/kernel/arg_loader/load_policy.cc
)

set(runtime_src_pool_list
    ${RUNTIME_CORE_DIR}/src/pool/bitmap.cc
    ${RUNTIME_CORE_DIR}/src/pool/buffer_allocator.cc
    ${RUNTIME_CORE_DIR}/src/pool/h2d_copy_mgr.cc
    ${RUNTIME_CORE_DIR}/src/pool/memory_list.cc
    ${RUNTIME_CORE_DIR}/src/pool/memory_pool.cc
    ${RUNTIME_CORE_DIR}/src/pool/spm_pool.cc
    ${RUNTIME_CORE_DIR}/src/pool/task_allocator.cc
    ${RUNTIME_CORE_DIR}/src/pool/memory_pool_stub.cc
)

set(libruntime_callback_files
    ${RUNTIME_CORE_DIR}/src/device/device_state_callback_manager.cc
    ${RUNTIME_CORE_DIR}/src/task/task_fail_callback_manager.cc
    ${RUNTIME_CORE_DIR}/src/stream/stream_state_callback_manager.cc
    ${RUNTIME_CORE_DIR}/src/event/event_state_callback_manager.cc
)

set(runtime_src_aclgraph_list
    ${RUNTIME_CORE_DIR}/src/task/task_info/cond_op/cond_op_task_arch5162.cc
    ${RUNTIME_FEATURE_DIR}/aclgraph/cond_handle.cc
    ${RUNTIME_FEATURE_DIR}/aclgraph/event_capture_arch5162.cc
    ${RUNTIME_FEATURE_DIR}/aclgraph/stub/capture_adapt_stub.cc
    ${RUNTIME_FEATURE_DIR}/aclgraph/stub/capture_model_stub.cc
    ${RUNTIME_FEATURE_DIR}/aclgraph/stub/capture_model_utils_stub.cc
    ${RUNTIME_FEATURE_DIR}/model/stub/model_aclgraph_stub.cc
    ${RUNTIME_FEATURE_DIR}/jetty/jetty_stub.cc
)

set(libruntime_src_files_include_for_arch5162
    ${RUNTIME_API_DIR}/impl/stub/api_error_stub.cc
    ${RUNTIME_CORE_DIR}/src/context/context_dfx_stub.cc
    ${RUNTIME_CORE_DIR}/src/dfx/printf_stub.cc
    ${RUNTIME_CORE_DIR}/src/event/ipc_event_stub.cc
    ${RUNTIME_CORE_DIR}/src/event/event_software_stub.cc
    ${RUNTIME_CORE_DIR}/src/pool/event_pool_stub.cc
    ${RUNTIME_CORE_DIR}/src/pool/event_expanding_stub.cc
    ${RUNTIME_DIR}/src/runtime/driver/npu_driver_stub.cc
    ${RUNTIME_DIR}/src/runtime/driver/npu_driver_esched_stub.cc
    ${RUNTIME_CORE_DIR}/src/engine/engine_factory_stub.cc
    ${RUNTIME_CORE_DIR}/src/task/stub/rdma_task_stub.cc
    ${RUNTIME_FEATURE_DIR}/ffts/ffts_task_stub.cc
    ${RUNTIME_FEATURE_DIR}/snapshot/stub/snapshot_callback_manager_stub.cc
    ${RUNTIME_FEATURE_DIR}/snapshot/stub/snapshot_process_helper_stub.cc
    ${RUNTIME_CORE_DIR}/src/task/stub/task_stub.cc
    ${RUNTIME_CORE_DIR}/src/profiler/api_profile_decorator_stub.cc
)

set(runtime_src_device_list
    ${RUNTIME_CORE_DIR}/src/device/device_debug_common.cc
    ${RUNTIME_CORE_DIR}/src/device/device_debug_stars.cc
    ${RUNTIME_CORE_DIR}/src/device/stub/device_sq_cq_pool_stub.cc
    ${RUNTIME_CORE_DIR}/src/device/ini_parse_utils.cc
    ${RUNTIME_CORE_DIR}/src/device/raw_device.cc
    ${RUNTIME_CORE_DIR}/src/device/raw_device_res.cc
    ${RUNTIME_CORE_DIR}/src/device/stub/resource_id_allocator_stub.cc
    ${RUNTIME_CORE_DIR}/src/device/raw_device_adpt_comm.cc
    ${RUNTIME_CORE_DIR}/src/device/device_sched_gate_stub.cc
    ${RUNTIME_CORE_DIR}/src/device/stub/sq_addr_memory_pool_stub.cc
    ${RUNTIME_CORE_DIR}/src/device/ctrl_sq_stub.cc
    ${RUNTIME_CORE_DIR}/src/device/device_error_stub.cc
    ${RUNTIME_CORE_DIR}/src/device/device_msg_stub.cc
    ${RUNTIME_CORE_DIR}/src/device/group_device_stub.cc
)

set(runtime_src_kernel_list
    ${RUNTIME_CORE_DIR}/src/kernel/args/para_convertor.cc
    ${RUNTIME_CORE_DIR}/src/kernel/binary_loader.cc
    ${RUNTIME_CORE_DIR}/src/kernel/elf.cc
    ${RUNTIME_CORE_DIR}/src/kernel/funcsymbol_table_stub.cc
    ${RUNTIME_CORE_DIR}/src/kernel/json_parse.cc
    ${RUNTIME_CORE_DIR}/src/kernel/kernel.cc
    ${RUNTIME_CORE_DIR}/src/kernel/kernel_utils.cc
    ${RUNTIME_CORE_DIR}/src/kernel/module.cc
    ${RUNTIME_CORE_DIR}/src/kernel/program.cc
    ${RUNTIME_CORE_DIR}/src/dfx/aicpu_dfx_stub.cc
    ${RUNTIME_CORE_DIR}/src/kernel/program_common.cc
    ${RUNTIME_CORE_DIR}/src/kernel/symbol_table.cc
    ${RUNTIME_CORE_DIR}/src/kernel/v100/kernel.cc
    ${RUNTIME_CORE_DIR}/src/kernel/v100/program_plat.cc
)

set(libruntime_other_files
    ${RUNTIME_CORE_DIR}/src/task/task_info/common/common_task.cc
    ${RUNTIME_CORE_DIR}/src/uvm/uvm_callback.cc
    ${libruntime_profile_src_files}
)

set(libruntime_src_files
    ${RUNTIME_CORE_DIR}/src/common/enum_desc.cc
    ${RUNTIME_CORE_DIR}/src/common/api_enum_desc.cc
    ${RUNTIME_CORE_DIR}/src/common/optional_enum_desc.cc
    ${runtime_src_pool_list}
    ${libruntime_callback_files}
    ${runtime_src_aclgraph_list}
    ${libruntime_v100_task_src_files}
    ${libruntime_context_src_files}
    ${libruntime_stream_src_files}
    ${libruntime_arg_loader_files}
    ${libruntime_src_files_include_for_arch5162}
    ${libruntime_api_impl_src_files}
    ${runtime_src_device_list}
    ${runtime_src_kernel_list}
    ${RUNTIME_CORE_DIR}/src/dfx/atrace_log.cc
    ${RUNTIME_CORE_DIR}/src/dfx/fast_recover.cc
    ${RUNTIME_CORE_DIR}/src/dfx/kernel_dfx_info.cc
    ${RUNTIME_CORE_DIR}/src/engine/engine.cc
    ${RUNTIME_CORE_DIR}/src/engine/logger.cc
    ${RUNTIME_CORE_DIR}/src/engine/stars/stars_engine.cc
    ${RUNTIME_CORE_DIR}/src/event/event.cc
    ${RUNTIME_CORE_DIR}/src/aicpu_timeout/aicpu_timeout_manager.cc
    ${RUNTIME_CORE_DIR}/src/aicpu_timeout/aicpu_timeout_control.cc
    ${RUNTIME_CORE_DIR}/src/device/stub/aicpu_custom_op_priv_switch_stub.cc
    ${RUNTIME_CORE_DIR}/src/launch/aicpu_stars.cc
    ${RUNTIME_CORE_DIR}/src/launch/aix_stars.cc
    ${RUNTIME_CORE_DIR}/src/launch/cmo_barrier_common.cc
    ${RUNTIME_CORE_DIR}/src/launch/cmo_barrier_stars.cc
    ${RUNTIME_CORE_DIR}/src/launch/cond_stars.cc
    ${RUNTIME_CORE_DIR}/src/launch/dvpp_stars.cc
    ${RUNTIME_CORE_DIR}/src/launch/label.cc
    ${RUNTIME_CORE_DIR}/src/launch/label_common.cc
    ${RUNTIME_CORE_DIR}/src/launch/label_stars.cc
    ${RUNTIME_CORE_DIR}/src/launch/memory_arch5162.cc
    ${RUNTIME_CORE_DIR}/src/launch/memory_common.cc
    ${RUNTIME_CORE_DIR}/src/launch/task_launch_common.cc
    ${RUNTIME_CORE_DIR}/src/launch/xpu_aicpu_c_stub.cc
    ${RUNTIME_CORE_DIR}/src/memory/mem_type.cc
    ${RUNTIME_CORE_DIR}/src/notify/notify.cc
    ${RUNTIME_CORE_DIR}/src/plugin_manage/runtime_keeper.cc
    ${RUNTIME_CORE_DIR}/src/plugin_manage/v100/plugin_old_arch.cc
    ${RUNTIME_CORE_DIR}/src/runtime.cc
    ${RUNTIME_CORE_DIR}/src/runtime_dfx_stub.cc
    ${RUNTIME_CORE_DIR}/src/runtime_v100/runtime_adapt.cc
    ${RUNTIME_CORE_DIR}/src/utils/aicpu_scheduler_agent.cc
    ${RUNTIME_CORE_DIR}/src/utils/capability.cc
    ${RUNTIME_CORE_DIR}/src/utils/osal.cc
    ${RUNTIME_CORE_DIR}/src/utils/subscribe.cc
    ${RUNTIME_CORE_DIR}/src/cqe/cq_adapter.cc
    ${RUNTIME_CORE_DIR}/src/cqe/tiny/stars_cq_adapter.cc
    ${RUNTIME_DIR}/src/runtime/driver/driver.cc
    ${RUNTIME_DIR}/src/runtime/driver/v100/npu_driver.cc
    ${RUNTIME_FEATURE_DIR}/model/model.cc
    ${RUNTIME_FEATURE_DIR}/model/model_stars.cc
    ${RUNTIME_FEATURE_DIR}/model/model_rebuild.cc
    ${RUNTIME_FEATURE_DIR}/runtime_thread_aicpu/runtime_thread_aicpu.cc
    ${RUNTIME_FEATURE_DIR}/soma/stream_mem_pool_stub.cc
)

set(RUNTIME_INC_DIR_ARCH5162
    ${RUNTIME_DIR}/src/runtime/core/inc
    ${RUNTIME_CORE_DIR}/inc_c
    ${RUNTIME_DIR}/src/runtime/core/inc/args
    ${RUNTIME_DIR}/src/runtime/core/inc/arg_loader
    ${RUNTIME_DIR}/src/runtime/inc/common
    ${RUNTIME_DIR}/src/runtime/core/inc/common
    ${RUNTIME_DIR}/src/runtime/core/inc/cond_handle
    ${RUNTIME_DIR}/src/runtime/core/inc/context
    ${RUNTIME_DIR}/src/runtime/core/inc/device
    ${RUNTIME_DIR}/src/runtime/core/inc/dfx
    ${RUNTIME_DIR}/src/runtime/core/inc/drv
    ${RUNTIME_DIR}/src/runtime/core/inc/engine
    ${RUNTIME_DIR}/src/runtime/core/inc/event
    ${RUNTIME_DIR}/src/runtime/core/inc/kernel
    ${RUNTIME_DIR}/src/runtime/core/inc/launch
    ${RUNTIME_DIR}/src/runtime/core/inc/model
    ${RUNTIME_DIR}/src/runtime/feature/jetty
    ${RUNTIME_DIR}/src/runtime/core/inc/notify
    ${RUNTIME_DIR}/src/runtime/core/inc/profiler
    ${RUNTIME_DIR}/src/runtime/core/inc/soc
    ${RUNTIME_DIR}/src/runtime/core/inc/spec
    ${RUNTIME_DIR}/src/runtime/core/inc/sqe
    ${RUNTIME_DIR}/src/runtime/inc/device
    ${RUNTIME_DIR}/src/runtime/core/inc/sqe/arch5162
    ${RUNTIME_DIR}/src/runtime/core/inc/stars
    ${RUNTIME_DIR}/src/runtime/core/inc/stream
    ${RUNTIME_DIR}/src/runtime/core/inc/task
    ${RUNTIME_DIR}/src/runtime/core/inc/utils
    ${RUNTIME_DIR}/src/runtime/api/inc
    ${RUNTIME_API_DIR}/impl
    ${RUNTIME_API_DIR}/impl/inc
    ${RUNTIME_CORE_DIR}/src/engine
    ${RUNTIME_CORE_DIR}/src/engine/stars
    ${RUNTIME_CORE_DIR}/src/stream
    ${RUNTIME_CORE_DIR}/src/task/inc
    ${RUNTIME_FEATURE_DIR}/ffts
    ${RUNTIME_CORE_DIR}/src/profiler
    ${RUNTIME_CORE_DIR}/src/pool
    ${RUNTIME_CORE_DIR}/src/ttlv
    ${RUNTIME_CORE_DIR}/src/device
    ${RUNTIME_CORE_DIR}/src/aicpu_timeout
    ${RUNTIME_DIR}/src/runtime/driver
    ${RUNTIME_CORE_DIR}/src/common
    ${RUNTIME_CORE_DIR}/src/plugin_manage
    ${RUNTIME_CORE_DIR}/src/kernel
    ${RUNTIME_CORE_DIR}/src/kernel/arg_loader
    ${RUNTIME_CORE_DIR}/src/kernel/args
    ${RUNTIME_CORE_DIR}/src/memory
    ${RUNTIME_FEATURE_DIR}/soma
    ${RUNTIME_FEATURE_DIR}/cntnotify
    ${RUNTIME_FEATURE_DIR}/snapshot
    ${RUNTIME_FEATURE_DIR}/launch_manager
    ${RUNTIME_FEATURE_DIR}/xpu
    ${RUNTIME_FEATURE_DIR}/runtime_thread_aicpu
    ${RUNTIME_CORE_DIR}/src/uvm
    ${RUNTIME_CORE_DIR}/src/event
    ${RUNTIME_DIR}/src/runtime/core/inc/cond_isa/v100
    ${RUNTIME_DIR}/src/runtime/core/inc/cqe
    ${RUNTIME_DIR}/src/runtime/core/inc/dqs
    ${RUNTIME_DIR}/src/runtime/core/inc/sqe/v200
    ${RUNTIME_DIR}/src/runtime/core/inc/sqe/v200_base
    ${RUNTIME_DIR}/src/inc
    ${RUNTIME_DIR}/pkg_inc/tsd/
    ${RUNTIME_DIR}/pkg_inc/aicpu_sched/
    ${RUNTIME_DIR}/pkg_inc/aicpu_sched/common
    ${RUNTIME_DIR}/src/dfx/error_manager
    ${RUNTIME_DIR}/pkg_inc/driver
    ${RUNTIME_DIR}/pkg_inc
    ${RUNTIME_DIR}/include/external
    ${RUNTIME_DIR}/include/external/acl
    ${RUNTIME_DIR}/include
    ${RUNTIME_DIR}/src/platform
)

set(libruntime_aclrt_impl_src_files
    ${ACL_GENERATED_IMPL_STUB_SOURCE}
    ${ACL_IMPL_WEAK_REAL_SRC_FILES}
    ${RUNTIME_DIR}/src/acl/aclrt_impl/acl_rt_memory_dispatch.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/acl_rt_event_dispatch.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/acl_rt_device_dispatch.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/acl_rt_stream_dispatch.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/acl_rt_kernel_dispatch.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/acl_rt_memory_dispatch_arch5162.cpp
    ${ACL_GENERATED_RT_DISPATCH_STUB_SOURCE}
    ${RUNTIME_DIR}/src/acl/aclrt_impl/acl_rt_soc_dispatch.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/log.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/init_callback_manager.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/types/fp16_impl.cpp
    ${RUNTIME_DIR}/src/acl/common/log_inner.cpp
    ${RUNTIME_DIR}/src/acl/common/prof_reporter.cpp
    ${RUNTIME_DIR}/src/acl/common/resource_statistics.cpp
    ${RUNTIME_DIR}/src/acl/common/json_parser.cpp
    ${RUNTIME_DIR}/src/acl/utils/string_utils.cpp
    ${RUNTIME_DIR}/src/acl/utils/cann_info_utils.cpp
    ${RUNTIME_DIR}/src/acl/utils/hash_utils.cpp
    ${RUNTIME_DIR}/src/acl/utils/file_utils.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/toolchain/profiling.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/toolchain/profiling_manager.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/toolchain/dump_shim.cpp
)

set_source_files_properties(${libruntime_aclrt_impl_src_files}
    PROPERTIES
        COMPILE_OPTIONS "-Os;-ftrapv"
        COMPILE_DEFINITIONS "OS_TYPE=0;FUNC_VISIBILITY"
)
configure_acl_impl_weak_real_sources(arch5162 ${ACL_IMPL_WEAK_REAL_SRC_FILES})

macro(add_runtime_library target_name)
    add_library(${target_name} SHARED
        ${common_src_files}
        ${libruntime_api_src_files}
        ${libruntime_src_files}
        ${libruntime_aclrt_impl_src_files}
        ${libruntime_other_files}
        ${RUNTIME_DIR}/src/runtime/driver/npu_driver.cc
        ${RUNTIME_DIR}/src/runtime/driver/npu_driver_mem.cc
        ${RUNTIME_DIR}/src/runtime/driver/npu_driver_queue.cc
        ${RUNTIME_DIR}/src/runtime/driver/npu_driver_res.cc
        ${RUNTIME_DIR}/src/runtime/driver/npu_driver_tiny.cpp
        ${RUNTIME_DIR}/src/runtime/driver/npu_driver_addr_seg_stub.cc
        ${RUNTIME_DIR}/src/runtime/driver/npu_driver_dcache_lock_common.cpp
        ${RUNTIME_DIR}/src/runtime/driver/npu_driver_dcache_lock_opb.cpp
        $<TARGET_OBJECTS:runtime_platform_arch5162>
    )

    target_sources(${target_name} PRIVATE
        ${RUNTIME_CORE_DIR}/src/common/api_enum_log.cc
        ${RUNTIME_CORE_DIR}/src/common/internal_enum_log.cc
        ${RUNTIME_CORE_DIR}/src/common/callback_enum_log.cc
        ${RUNTIME_CORE_DIR}/src/common/runtime_enum_log.cc
        ${RUNTIME_API_DIR}/acl/acl_api_enum_log.cc
    )
    target_compile_definitions(${target_name} PRIVATE
        RUNTIME_ENABLE_ENUM_LOG_NAMES=$<BOOL:${RUNTIME_ENABLE_ENUM_LOG_NAMES}>
    )

    target_compile_definitions(${target_name} PRIVATE
        -DSTATIC_RT_LIB=1  # set 1 when not split so
        -DRUNTIME_API=0  # set 1 when split so and in libruntime.so
    )

    target_compile_options(${target_name} PRIVATE
        -Os
        -ffunction-sections
        -fdata-sections
        -fvisibility=hidden
        -fno-common
        -fno-strict-aliasing
        -Werror
        -Wextra
        -Wfloat-equal
    )

    enable_runtime_api_weak_override(${target_name})
    enable_acl_impl_weak_override(${target_name})

    target_link_options(${target_name} PRIVATE
        -Wl,--no-undefined
        -Wl,-Bsymbolic
    )

    target_include_directories(${target_name} PRIVATE
        ${RUNTIME_INC_DIR_ARCH5162}
        ${RUNTIME_DIR}/src/acl/aclrt_impl
        ${RUNTIME_DIR}/src/acl/common
        ${RUNTIME_DIR}/src/acl/utils
        ${RUNTIME_DIR}/src/acl
        ${RUNTIME_DIR}/include/external
        ${RUNTIME_DIR}/pkg_inc/dump
        ${RUNTIME_DIR}/include/dfx
    )

    target_link_libraries(${target_name}
        PRIVATE
            $<BUILD_INTERFACE:intf_pub>
            $<BUILD_INTERFACE:runtime_warning_options>
            $<BUILD_INTERFACE:platform_headers>
            $<BUILD_INTERFACE:mmpa_headers>
            $<BUILD_INTERFACE:msprof_headers>
            $<BUILD_INTERFACE:slog_headers>
            $<BUILD_INTERFACE:awatchdog_headers>
            $<BUILD_INTERFACE:npu_runtime_inner_headers>
            $<BUILD_INTERFACE:atrace_headers>
            dl
            rt
            -Wl,--no-as-needed
            mmpa
            c_sec
            profapi_share
            error_manager
            ascend_hal_stub
            awatchdog_share
            unified_dlog
            json
            platform
            -Wl,--as-needed
        PUBLIC
            npu_runtime_headers
    )
    if(ENABLE_ASAN)
        target_compile_definitions(${target_name} PRIVATE
                __RT_ENABLE_ASAN__)
    endif()
endmacro()

add_runtime_library(runtime)
configure_arch5162_size_options(runtime)

install(TARGETS runtime DESTINATION ${INSTALL_LIBRARY_DIR} OPTIONAL)
