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

set(libruntime_cmodel_v100_task_src_files
    ${RUNTIME_CORE_DIR}/src/task/task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_submit/v100/task_submit.cc
    ${RUNTIME_CORE_DIR}/src/task/task_res_manage/task_res.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/task_manager.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/model/model_execute_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/model/model_aclgraph_exception_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/model/model_execute_task_func_call.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/model/model_execute_task_v100.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/davinci/davinci_kernel_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/davinci/davinci_kernel_task_v100.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/davinci/davinci_multiple_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/davinci/davinci_multiple_task_v100.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/event/event_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/event/remote_event_wait_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/event/event_task_v100.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/memory/memory_memcpy_async_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/memory/memory_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/memory/memory_task_v100.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/memory/memory_task_v100_external_event.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/reduce/reduce_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/reduce/reduce_task_v100.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/cond_op/cond_op_stream_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/cond_op/cond_op_stream_task_v100.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/cond_op/cond_op_manager.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/cond_op/cond_op_stream_task_base.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/cond_op/cond_op_label_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/cond_op/label_goto_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/cond_op/cond_op_label_task_v100.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/cond_op/aclgraph_cond_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/cond_op/aclgraph_cond_task_v100.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/profiling/profiling_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/profiling/online_profiling_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/profiling/adc_profiling_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/profiling/profiler_trace_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/profiling/profiling_task_v100.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/profiling/adc_profiling_task_v100.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/dump/dump_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/dump/fusion_dump_addr_set_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/dump/debug_register_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/dump/dump_task_v100.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/stream/stream_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/stream/stream_task_v100.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/stream/stream_task_active.cc
    ${RUNTIME_CORE_DIR}/src/task/task_execute_time.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/common/common_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/common/common_task_v100.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/random_num_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/barrier/barrier_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/barrier/barrier_task_v100.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/cmo/cmo_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/cmo/cmo_task_v100.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/model/model_maintaince_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/model/model_maintaince_task_v100.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/event/notify_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/event/notify_reset_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/event/notify_task_v100.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/timeout_set/timeout_set_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/timeout_set/timeout_set_task_v100.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/ringbuffer_maintain/ringbuffer_maintain_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/ringbuffer_maintain/ringbuffer_maintain_task_v100.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/model/model_update_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/model/model_update_task_v100.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/model/model_graph_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/model/model_exit_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/model/model_graph_task_v100.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/model/model_to_aicpu_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/model/model_to_aicpu_task_v100.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/maintenance/maintenance_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/maintenance/maintenance_task_v100.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/model/kernel_fusion_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/model/kernel_fusion_task_v100.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/maintenance/float_status_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/maintenance/float_status_task_v100.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/maintenance/sq_exec_times_addr_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/maintenance/sq_exec_times_addr_task_v100.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/dma/rdma_task_v100.cc
    ${RUNTIME_FEATURE_DIR}/ffts/rdma_task_v100.cc
    ${RUNTIME_FEATURE_DIR}/ffts/ffts_task_v100.cc

    ${RUNTIME_CORE_DIR}/src/task/v100/task_checker.cc
    ${RUNTIME_CORE_DIR}/src/task/v100/memory_corruption_checker.cc
    ${RUNTIME_CORE_DIR}/src/task/v100/task_adapter.cc
    ${RUNTIME_CORE_DIR}/src/launch/memory_common.cc
    ${RUNTIME_CORE_DIR}/src/launch/memcpy_stars.cc
    ${RUNTIME_CORE_DIR}/src/launch/memcpy_desc_stars.cc
    ${RUNTIME_CORE_DIR}/src/launch/memory_stars.cc
    ${RUNTIME_CORE_DIR}/src/launch/aix_stars.cc
    ${RUNTIME_CORE_DIR}/src/launch/dvpp_stars.cc
)

set(david_series_common_task_src_file_cmodel
    ${RUNTIME_CORE_DIR}/src/task/task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_submit/v100/task_submit.cc
    ${RUNTIME_CORE_DIR}/src/task/task_res_manage/task_res.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/task_manager.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/model/model_execute_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/model/model_aclgraph_exception_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/model/model_execute_task_func_call.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/model/model_execute_task_v200_base.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/model/kernel_fusion_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/model/kernel_fusion_task_v200_base.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/davinci/davinci_kernel_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/davinci/davinci_kernel_task_v200_base.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/davinci/davinci_multiple_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/davinci/davinci_multiple_task_v200_base.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/event/event_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/event/remote_event_wait_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/event/david_event_task_v200_base.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/memory/memory_memcpy_async_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/memory/memory_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/memory/memory_task_v200_base.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/reduce/reduce_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/reduce/reduce_task_v200_base.cc

    ${RUNTIME_CORE_DIR}/src/task/task_info/cond_op/cond_op_stream_task_base.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/cond_op/cond_op_stream_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/cond_op/cond_op_stream_task_v200_base.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/cond_op/cond_op_manager.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/cond_op/cond_op_label_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/cond_op/label_goto_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/cond_op/cond_op_label_task_v200_base.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/cond_op/aclgraph_cond_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/cond_op/aclgraph_cond_task_v200_base.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/cond_op/stars_cond_isa_construct_v200.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/cond_op/stars_cond_isa_construct_v200_base.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/profiling/profiling_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/profiling/online_profiling_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/profiling/adc_profiling_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/profiling/profiler_trace_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/profiling/profiling_task_v200_base.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/dump/dump_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/dump/fusion_dump_addr_set_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/dump/debug_register_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/dump/dump_task_v200_base.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/stream/stream_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/stream/stream_task_v200_base.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/stream/stream_task_active.cc
    ${RUNTIME_CORE_DIR}/src/task/task_execute_time.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/common/common_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/common/common_task_v200_base.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/random_num_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/barrier/barrier_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/barrier/barrier_task_v200_base.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/cmo/cmo_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/cmo/cmo_task_v200_base.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/dma/rdma_task_v200_base.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/dma/ubdma_task_v200_base.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/model/model_maintaince_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/model/model_maintaince_task_v200_base.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/event/notify_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/event/notify_reset_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/event/notify_task_v200_base.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/timeout_set/timeout_set_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/timeout_set/timeout_set_task_v200_base.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/ringbuffer_maintain/ringbuffer_maintain_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/ringbuffer_maintain/ringbuffer_maintain_task_v200_base.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/model/model_update_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/model/model_update_task_v200_base.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/model/model_graph_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/model/model_exit_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/model/model_graph_task_v200_base.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/model/model_to_aicpu_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/model/model_to_aicpu_task_v200_base.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/maintenance/maintenance_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/maintenance/maintenance_task_v200_base.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/maintenance/float_status_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/maintenance/float_status_task_v200_base.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/maintenance/sq_exec_times_addr_task.cc
    ${RUNTIME_CORE_DIR}/src/task/task_recycle/v200/task_recycle_dvpp.cc
    ${RUNTIME_CORE_DIR}/src/task/task_submit/v200/task_david.cc
    ${RUNTIME_CORE_DIR}/src/task/task_recycle/v200/task_recycle_send_sync.cc
    ${RUNTIME_CORE_DIR}/src/task/task_res_manage/v200/task_res_da.cc
    ${RUNTIME_CORE_DIR}/src/task/task_recycle/v200/task_recycle.cc
    ${RUNTIME_CORE_DIR}/src/task/task_recycle/v200/task_recycle_common_base.cc
    ${RUNTIME_CORE_DIR}/src/task/task_recycle/v200/task_recycle_cqrpt_base.cc
    ${RUNTIME_FEATURE_DIR}/ccu/ccu_task.cc
    ${RUNTIME_FEATURE_DIR}/ccu/ccu_task_v200_base.cc
    ${RUNTIME_FEATURE_DIR}/ffts/ffts_task_v200_base.cc
    ${RUNTIME_CORE_DIR}/src/task/v200_base/davinci_task_launch_config.cc
    ${RUNTIME_CORE_DIR}/src/task/v200_base/task_adapter.cc
    ${RUNTIME_FEATURE_DIR}/fusion/fusion_task.cc
    ${RUNTIME_FEATURE_DIR}/ccu/ccu_sqe.cc

)

set(libruntime_cmodel_v200_task_src_files
    ${david_series_common_task_src_file_cmodel}

    # david & solomon 专用差异化文件
    ${RUNTIME_CORE_DIR}/src/task/v200/task_checker.cc
    ${RUNTIME_FEATURE_DIR}/fusion/fusion_task_v200.cc
    ${RUNTIME_FEATURE_DIR}/fusion/fusion_task_arch920x.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/event/notify_task_v200.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/cond_op/stars_cond_isa_construct_arch920x.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/cond_op/cond_isa_task_arch920x.cc
    ${RUNTIME_CORE_DIR}/src/task/v200/memory_corruption_checker.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/cmo/cmo_task_v200.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/cmo/cmo_task_arch920x.cc
    ${RUNTIME_CORE_DIR}/src/device/v200_base/device_error_proc_arch920x.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/memory/memory_task_v200.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/davinci/davinci_kernel_task_v200.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/maintenance/sq_exec_times_addr_task_v200.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/davinci/davinci_kernel_task_arch920x.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/dma/ubdma_task_arch920x.cc
)

set(libruntime_cmodel_api_src_files_cmodel
    ${RUNTIME_DIR}/src/runtime/api/api_c.cc
    ${RUNTIME_DIR}/src/runtime/api/api_c_context.cc
    ${RUNTIME_DIR}/src/runtime/api/api_c_device.cc
    ${RUNTIME_DIR}/src/runtime/api/api_c_kernel.cc
    ${RUNTIME_DIR}/src/runtime/api/api_c_memory.cc
    ${RUNTIME_DIR}/src/runtime/api/api_c_host_memory.cc
    ${RUNTIME_DIR}/src/runtime/api/api_c_vmm.cc
    ${RUNTIME_DIR}/src/runtime/api/api_c_stream.cc
    ${RUNTIME_DIR}/src/runtime/api/api_c_task.cc
    ${RUNTIME_DIR}/src/runtime/api/api_c_model.cc
    ${RUNTIME_DIR}/src/runtime/api/api_c_event.cc
    ${RUNTIME_DIR}/src/runtime/api/api_c_mbuf.cc
    ${RUNTIME_DIR}/src/runtime/api/api_c_esched.cc
    ${RUNTIME_DIR}/src/runtime/api/api_c_rt_config.cc
    ${RUNTIME_DIR}/src/runtime/api/api_c_device_topology.cc
    ${RUNTIME_DIR}/src/runtime/api/inner.cc
    ${RUNTIME_DIR}/src/runtime/api/api_handle_guard.cc
    ${RUNTIME_DIR}/src/runtime/api/api_global_err.cc
    ${RUNTIME_DIR}/src/runtime/api/api_c_soc.cc
)

set(common_src_files_cmodel
    ${RUNTIME_CORE_DIR}/src/common/error_code.cc
    ${RUNTIME_CORE_DIR}/src/common/thread_local_container.cc
    ${RUNTIME_CORE_DIR}/src/common/args_buffer_guard.cc
    ${RUNTIME_CORE_DIR}/src/common/utils.cc
    ${RUNTIME_CORE_DIR}/src/common/heterogenous.cc
    ${RUNTIME_CORE_DIR}/src/common/soc_info.cc
    ${RUNTIME_CORE_DIR}/src/common/context_data_manage.cc
    ${RUNTIME_CORE_DIR}/src/common/profiling_agent.cc
    ${RUNTIME_CORE_DIR}/src/common/errcode_manage.cc
    ${RUNTIME_FEATURE_DIR}/snapshot/snapshot_socket.cc
    ${RUNTIME_CORE_DIR}/src/common/error_message_manage.cc
    ${RUNTIME_CORE_DIR}/src/common/task_fail_callback_data_manager.cc
    ${RUNTIME_FEATURE_DIR}/xpu/xpu_task_fail_callback_data_manager.cc
    ${RUNTIME_CORE_DIR}/src/common/performance_record.cc
    ${RUNTIME_CORE_DIR}/src/common/prof_ctrl_callback_manager.cc
    ${RUNTIME_CORE_DIR}/src/common/rt_log.cc
    ${RUNTIME_CORE_DIR}/src/common/dev_info_manage.cc
    ${RUNTIME_CORE_DIR}/src/common/global_state_manager.cc
    ${RUNTIME_CORE_DIR}/src/common/runtime_handle_guard.cc
    ${RUNTIME_CORE_DIR}/src/common/register_memory.cc
    ${RUNTIME_CORE_DIR}/src/launch/label_common.cc
    ${RUNTIME_CORE_DIR}/src/launch/cmo_barrier_common.cc
    ${RUNTIME_CORE_DIR}/src/launch/task_launch_common.cc
)

set(libruntime_cmodel_context_src_files
    ${RUNTIME_CORE_DIR}/src/context/context.cc
    ${RUNTIME_CORE_DIR}/src/context/context_dfx.cc
    ${RUNTIME_CORE_DIR}/src/context/context_manage.cc
)

set(libruntime_cmodel_stream_common_src_files
    ${RUNTIME_CORE_DIR}/src/stream/stream_sqcq_manage.cc
    ${RUNTIME_CORE_DIR}/src/stream/engine_stream_observer.cc
    ${RUNTIME_CORE_DIR}/src/stream/stream.cc
    ${RUNTIME_CORE_DIR}/src/stream/stream_sync_blocking.cc
    ${RUNTIME_FEATURE_DIR}/launch_blocking/stream_launch_blocking.cc
    ${RUNTIME_FEATURE_DIR}/aclgraph/stream_capture.cc
    ${RUNTIME_CORE_DIR}/src/stream/ctrl_stream.cc
    ${RUNTIME_CORE_DIR}/src/stream/coprocessor_stream.cc
    ${RUNTIME_CORE_DIR}/src/stream/stream_factory.cc
)

# v100
set(libruntime_cmodel_stream_src_files
    ${libruntime_cmodel_stream_common_src_files}

    ${RUNTIME_CORE_DIR}/src/stream/stream_task_stars.cc
    ${RUNTIME_CORE_DIR}/src/stream/v100/stream_creator_c.cc
)

# david
set(libruntime_cmodel_v200_stream_src_files
    ${libruntime_cmodel_stream_common_src_files}

    ${RUNTIME_CORE_DIR}/src/stream/stream_c.cc
    ${RUNTIME_FEATURE_DIR}/ccu/ccu_stream.cc
    ${RUNTIME_CORE_DIR}/src/stream/stream_david.cc
    ${RUNTIME_CORE_DIR}/src/stream/cnt_notify_res.cc
    ${RUNTIME_CORE_DIR}/src/stream/v200/stream_creator_c.cc
)

set(libruntime_cmodel_profile_src_files
    ${RUNTIME_CORE_DIR}/src/profiler/profiler.cc
    ${RUNTIME_CORE_DIR}/src/profiler/api_profile_decorator.cc
    ${RUNTIME_CORE_DIR}/src/profiler/api_profile_log_decorator.cc
    ${RUNTIME_CORE_DIR}/src/profiler/prof_map_ge_model_device.cc
    ${RUNTIME_CORE_DIR}/src/profiler/profile_log_record.cc
    ${RUNTIME_CORE_DIR}/src/profiler/npu_driver_record.cc
    ${RUNTIME_CORE_DIR}/src/profiler/profiler_task_common.cc
)

set(libruntime_cmodel_aclrt_impl_src_files
    ${RUNTIME_DIR}/src/acl/aclrt_impl/acl.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/log.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/device.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/dfx.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/event.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/stream.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/memory.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/context.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/callback.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/group.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/kernel.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/notify.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/label.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/acl_rt_impl_base.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/model_ri.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/data_buffer.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/allocator.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/callback_api.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/init_callback_manager.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/snapshot.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/types/fp16.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/types/fp16_impl.cpp
    ${RUNTIME_DIR}/src/acl/common/log_inner.cpp
    ${RUNTIME_DIR}/src/acl/common/prof_reporter.cpp
    ${RUNTIME_DIR}/src/acl/common/resource_statistics.cpp
    ${RUNTIME_DIR}/src/acl/common/json_parser.cpp
    ${RUNTIME_DIR}/src/acl/utils/string_utils.cpp
    ${RUNTIME_DIR}/src/acl/utils/cann_info_utils.cpp
    ${RUNTIME_DIR}/src/acl/utils/hash_utils.cpp
    ${RUNTIME_DIR}/src/acl/utils/file_utils.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/toolchain/dump.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/toolchain/profiling.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/toolchain/profiling_manager.cpp
    ${RUNTIME_DIR}/src/acl/aclrt_impl/toolchain/dump_shim.cpp
)

set_source_files_properties(${libruntime_cmodel_aclrt_impl_src_files}
    PROPERTIES
        COMPILE_OPTIONS "-fvisibility=hidden;-ftrapv"
        COMPILE_DEFINITIONS "OS_TYPE=0;FUNC_VISIBILITY"
)

set(libruntime_cmodel_arg_loader_files
    ${RUNTIME_CORE_DIR}/src/kernel/arg_loader/uma_arg_loader.cc
    ${RUNTIME_CORE_DIR}/src/kernel/arg_loader/arg_loader_utils.cc
    ${RUNTIME_CORE_DIR}/src/kernel/arg_loader/load_policy.cc
    ${RUNTIME_CORE_DIR}/src/kernel/arg_loader/stars_arg_manager.cc
    ${RUNTIME_CORE_DIR}/src/kernel/arg_loader/arg_manage_pcie.cc
)

set(libruntime_cmodel_callback_files
    ${RUNTIME_CORE_DIR}/src/device/device_state_callback_manager.cc
    ${RUNTIME_CORE_DIR}/src/task/task_fail_callback_manager.cc
    ${RUNTIME_CORE_DIR}/src/stream/stream_state_callback_manager.cc
    ${RUNTIME_CORE_DIR}/src/event/event_state_callback_manager.cc
)

#------------------------- exclude these files in tiny(ascend031) ---------------------
set(libruntime_cmodel_src_files_optional
    ${RUNTIME_API_DIR}/impl/api_error_standard_soc.cc
    ${RUNTIME_API_DIR}/impl/api_impl_standard_soc.cc
    ${RUNTIME_API_DIR}/impl/api_adc_profiler.cc
    ${RUNTIME_FEATURE_DIR}/snapshot/api_impl_snapshot.cc
    ${RUNTIME_API_DIR}/impl/api_impl_rt_config.cc
    ${RUNTIME_API_DIR}/impl/api_impl_device_topology.cc
    ${RUNTIME_API_DIR}/impl/api_impl_ipc_memory.cc
    ${RUNTIME_API_DIR}/impl/api_impl_soma.cc
    ${RUNTIME_API_DIR}/impl/api_error_uvm.cc
    ${RUNTIME_API_DIR}/impl/api_impl_uvm.cc
    ${RUNTIME_CORE_DIR}/src/context/context_standard_soc.cc
    ${RUNTIME_CORE_DIR}/src/launch/rdma_common.cc
    ${RUNTIME_CORE_DIR}/src/stream/ext_task_launch.cc
    ${RUNTIME_CORE_DIR}/src/dfx/fp16_t.cpp
    ${RUNTIME_CORE_DIR}/src/dfx/hifloat.cpp
    ${RUNTIME_CORE_DIR}/src/dfx/printf.cc
    ${RUNTIME_CORE_DIR}/src/dfx/aicpu_dfx.cc
    ${RUNTIME_CORE_DIR}/src/dfx/kernel_dfx_info.cc
    ${RUNTIME_CORE_DIR}/src/dfx/parse_kernel_dfx_info.cc
    ${RUNTIME_DIR}/src/runtime/driver/npu_driver_standard_soc.cc
    ${RUNTIME_DIR}/src/runtime/driver/npu_driver_soma.cc
    ${RUNTIME_CORE_DIR}/src/engine/hwts/direct_hwts_engine.cc
    ${RUNTIME_CORE_DIR}/src/engine/hwts/hwts_engine.cc
    ${RUNTIME_CORE_DIR}/src/engine/hwts/async_hwts_engine.cc
    ${RUNTIME_CORE_DIR}/src/engine/hwts/shm_cq.cc
    ${RUNTIME_CORE_DIR}/src/engine/engine_factory.cc
    ${RUNTIME_CORE_DIR}/src/kernel/binary_loader.cc
    ${RUNTIME_CORE_DIR}/src/kernel/json_parse.cc
    ${RUNTIME_CORE_DIR}/src/profiler/api_profile_decorator_standard_soc.cc
    ${RUNTIME_CORE_DIR}/src/profiler/api_profile_log_decorator_standard_soc.cc
    ${RUNTIME_CORE_DIR}/src/task/task_to_sqe.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/dma/rdma_task.cc
    ${RUNTIME_FEATURE_DIR}/ffts/rdma_task.cc
    ${RUNTIME_FEATURE_DIR}/ffts/ffts_task.cc
    ${RUNTIME_CORE_DIR}/src/event/ipc_event.cc
    ${RUNTIME_CORE_DIR}/src/pool/event_expanding.cc
    ${RUNTIME_CORE_DIR}/src/pool/event_pool.cc
    ${RUNTIME_FEATURE_DIR}/jetty/jetty_pool.cc
    ${RUNTIME_FEATURE_DIR}/jetty/jetty_manager.cc
    ${RUNTIME_FEATURE_DIR}/jetty/stream_jetty_context.cc
    ${RUNTIME_FEATURE_DIR}/jetty/stream_jetty_handler.cc
)

set(libruntime_cmodel_api_src_files
    ${RUNTIME_DIR}/src/runtime/api/api_c_standard_soc.cc
    ${RUNTIME_DIR}/src/runtime/api/api_c_ipc_memory.cc
    ${RUNTIME_DIR}/src/runtime/api/api_c_soma.cc
    ${RUNTIME_DIR}/src/runtime/api/api_c_xpu.cc
    ${RUNTIME_DIR}/src/runtime/api/api_preload_task.cc
    ${RUNTIME_DIR}/src/runtime/api/api_c_dqs.cc
    ${RUNTIME_DIR}/src/runtime/api/api_c_snapshot.cc
    ${RUNTIME_DIR}/src/runtime/api/api_david.cc
    ${RUNTIME_DIR}/src/runtime/api/api_c_uvm.cc
)

set(xpu_tprt_api_file
    ${RUNTIME_API_DIR}/impl/api_impl_xpu_creator.cc
    ${RUNTIME_FEATURE_DIR}/xpu/api_impl_xpu_stub.cc
    ${RUNTIME_CORE_DIR}/src/launch/xpu_aicpu_c_stub.cc
)

set(libruntime_cmodel_src_files
    ${RUNTIME_CORE_DIR}/src/common/api_enum_log.cc
    ${RUNTIME_CORE_DIR}/src/common/internal_enum_log.cc
    ${RUNTIME_CORE_DIR}/src/common/callback_enum_log.cc
    ${RUNTIME_CORE_DIR}/src/common/runtime_enum_log.cc
    ${RUNTIME_CORE_DIR}/src/common/enum_desc.cc
    ${RUNTIME_CORE_DIR}/src/common/api_enum_desc.cc
    ${RUNTIME_CORE_DIR}/src/common/optional_enum_desc.cc
    ${RUNTIME_CORE_DIR}/src/common/inner_thread_local.cpp
    ${RUNTIME_DIR}/src/runtime/api/api.cc
    ${RUNTIME_DIR}/src/runtime/api/api_global_err.cc
    ${RUNTIME_API_DIR}/impl/api_decorator.cc
    ${RUNTIME_FEATURE_DIR}/aclgraph/api_decorator_aclgraph.cc
    ${RUNTIME_API_DIR}/impl/api_error.cc
    ${RUNTIME_FEATURE_DIR}/aclgraph/api_error_aclgraph.cc
    ${RUNTIME_API_DIR}/impl/api_impl.cc
    ${RUNTIME_API_DIR}/impl/api_impl_cpu.cc
    ${RUNTIME_API_DIR}/impl/api_impl_kernel_args.cc
    ${RUNTIME_API_DIR}/impl/api_impl_kernel_func.cc
    ${RUNTIME_API_DIR}/impl/api_impl_memory.cc
    ${RUNTIME_API_DIR}/impl/api_impl_host_memory.cc
    ${RUNTIME_API_DIR}/impl/api_impl_vmm.cc
    ${RUNTIME_FEATURE_DIR}/aclgraph/v100/api_impl_aclgraph.cc
    ${RUNTIME_FEATURE_DIR}/aclgraph/v100/api_impl_capture_event.cc
    ${RUNTIME_API_DIR}/impl/api_impl_mbuf.cc
    ${RUNTIME_API_DIR}/impl/api_impl_event.cc
    ${RUNTIME_API_DIR}/impl/api_impl_esched.cc
    ${RUNTIME_CORE_DIR}/src/uvm/uvm_callback.cc

    # for V100
    ${RUNTIME_API_DIR}/impl/api_impl_creator.cc
    ${RUNTIME_API_DIR}/impl/v100/api_impl_creator_c.cc
    ${RUNTIME_CORE_DIR}/src/device/ctrl_msg.cc
    ${RUNTIME_CORE_DIR}/src/device/ctrl_sq.cc
    ${RUNTIME_DIR}/src/runtime/driver/v100/
    ${RUNTIME_CORE_DIR}/src/device/device.cc
    ${RUNTIME_CORE_DIR}/src/device/device_debug_common.cc
    ${RUNTIME_CORE_DIR}/src/device/device_debug_stars.cc
    ${RUNTIME_CORE_DIR}/src/device/raw_device.cc
    ${RUNTIME_CORE_DIR}/src/device/raw_device_res_camodel.cc
    ${RUNTIME_CORE_DIR}/src/device/resource_id_allocator.cc
    ${RUNTIME_FEATURE_DIR}/snapshot/device_snapshot.cc
    ${RUNTIME_FEATURE_DIR}/snapshot/snapshot_process_helper.cc
    ${RUNTIME_FEATURE_DIR}/snapshot/snapshot_callback_manager.cc
    ${RUNTIME_FEATURE_DIR}/snapshot/v100/device_snapshot_adapter.cc
    ${RUNTIME_CORE_DIR}/src/device/raw_device_adpt_comm.cc
    ${RUNTIME_CORE_DIR}/src/device/device_sched_gate_stub.cc
    ${RUNTIME_CORE_DIR}/src/device/dev_simt_stack_checker.cc
    ${RUNTIME_DIR}/src/runtime/driver/driver.cc
    ${RUNTIME_DIR}/src/runtime/driver/v100/npu_driver.cc
    ${RUNTIME_CORE_DIR}/src/pool/bitmap.cc
    ${RUNTIME_CORE_DIR}/src/pool/buffer_allocator.cc
    ${RUNTIME_CORE_DIR}/src/pool/task_allocator.cc
    ${RUNTIME_CORE_DIR}/src/pool/spm_pool.cc
    ${RUNTIME_CORE_DIR}/src/pool/h2d_copy_mgr.cc
    ${RUNTIME_CORE_DIR}/src/pool/memory_list.cc
    ${RUNTIME_CORE_DIR}/src/pool/memory_pool.cc
    ${RUNTIME_CORE_DIR}/src/pool/memory_pool_manager.cc
    ${RUNTIME_FEATURE_DIR}/model/model.cc
    ${RUNTIME_FEATURE_DIR}/model/model_stars.cc
    ${RUNTIME_FEATURE_DIR}/aclgraph/model_aclgraph.cc
    ${RUNTIME_FEATURE_DIR}/model/model_rebuild.cc
    ${RUNTIME_FEATURE_DIR}/aclgraph/capture_model.cc
    ${RUNTIME_FEATURE_DIR}/aclgraph/capture_model_args_backup.cc
    ${RUNTIME_FEATURE_DIR}/aclgraph/logic_sq.cc
    ${RUNTIME_FEATURE_DIR}/aclgraph/logic_sq_utils.cc
    ${RUNTIME_FEATURE_DIR}/aclgraph/logic_sq_manage.cc
    ${RUNTIME_FEATURE_DIR}/aclgraph/cond_handle.cc
    ${RUNTIME_FEATURE_DIR}/aclgraph/capture_model_utils.cc
    ${RUNTIME_FEATURE_DIR}/aclgraph/capture_session.cc
    ${RUNTIME_FEATURE_DIR}/model/v100/capture_adapt.cc
    ${RUNTIME_FEATURE_DIR}/aclgraph/v100/capture_adapt_v100.cc
    ${RUNTIME_FEATURE_DIR}/aclgraph/v100/capture_model_adapt_v100.cc
    ${RUNTIME_CORE_DIR}/src/kernel/args/args_handle_allocator.cc
    ${RUNTIME_CORE_DIR}/src/kernel/args/para_convertor.cc
    ${RUNTIME_CORE_DIR}/src/kernel/v100/kernel.cc
    ${RUNTIME_CORE_DIR}/src/kernel/v100/program_plat.cc
    ${RUNTIME_CORE_DIR}/src/kernel/elf.cc
    ${RUNTIME_CORE_DIR}/src/kernel/kernel.cc
    ${RUNTIME_CORE_DIR}/src/kernel/module.cc
    ${RUNTIME_CORE_DIR}/src/kernel/funcsymbol_table.cc
    ${RUNTIME_CORE_DIR}/src/kernel/program.cc
    ${RUNTIME_CORE_DIR}/src/kernel/program_common.cc
    ${RUNTIME_CORE_DIR}/src/kernel/symbol_table.cc
    ${RUNTIME_CORE_DIR}/src/kernel/kernel_utils.cc
    ${RUNTIME_FEATURE_DIR}/soma/soma.cc
    ${RUNTIME_FEATURE_DIR}/soma/stream_mem_pool.cc
    ${RUNTIME_CORE_DIR}/src/launch/label.cc
    ${RUNTIME_CORE_DIR}/src/launch/aicpu_stars.cc
    ${RUNTIME_CORE_DIR}/src/profiler/profiler_task_stars.cc
    ${RUNTIME_CORE_DIR}/src/event/event.cc
    ${RUNTIME_CORE_DIR}/src/event/event_software.cc
    ${RUNTIME_FEATURE_DIR}/aclgraph/event_capture.cc
    ${RUNTIME_CORE_DIR}/src/notify/notify.cc
    ${RUNTIME_CORE_DIR}/src/engine/logger.cc
    ${RUNTIME_CORE_DIR}/src/runtime.cc
    ${RUNTIME_CORE_DIR}/src/runtime_v100/runtime_adapt.cc
    ${RUNTIME_CORE_DIR}/src/plugin_manage/runtime_keeper.cc
    ${RUNTIME_CORE_DIR}/src/utils/capability.cc
    ${RUNTIME_CORE_DIR}/src/utils/osal.cc
    ${RUNTIME_CORE_DIR}/src/engine/hwts/scheduler.cc
    ${RUNTIME_CORE_DIR}/src/dfx/atrace_log.cc
    ${RUNTIME_CORE_DIR}/src/dfx/fast_recover.cc
    ${RUNTIME_CORE_DIR}/src/utils/subscribe.cc
    ${RUNTIME_CORE_DIR}/src/profiler/onlineprof.cc
    ${RUNTIME_CORE_DIR}/src/ttlv/ttlv_decoder_utils.cc
    ${RUNTIME_CORE_DIR}/src/ttlv/ttlv.cc
    ${RUNTIME_CORE_DIR}/src/ttlv/ttlv_word_decoder.cc
    ${RUNTIME_CORE_DIR}/src/ttlv/ttlv_sentence_decoder.cc
    ${RUNTIME_CORE_DIR}/src/ttlv/ttlv_paragraph_decoder.cc
    ${RUNTIME_CORE_DIR}/src/device/device_error_core_proc.cc
    ${RUNTIME_CORE_DIR}/src/device/device_error_proc.cc
    ${RUNTIME_CORE_DIR}/src/device/v100/device_error_proc.cc
    ${RUNTIME_CORE_DIR}/src/device/device_error_update.cc
    ${RUNTIME_CORE_DIR}/src/device/v100/device_error_update.cc
    ${RUNTIME_CORE_DIR}/src/cqe/cq_adapter.cc
    ${RUNTIME_CORE_DIR}/src/cqe/v100/stars_cq_adapter.cc
    ${RUNTIME_CORE_DIR}/src/device/device_sq_cq_pool.cc
    ${RUNTIME_CORE_DIR}/src/device/sq_addr_memory_pool.cc
    ${RUNTIME_CORE_DIR}/src/utils/aicpu_scheduler_agent.cc
    ${RUNTIME_CORE_DIR}/src/device/device_msg_handler.cc
    ${RUNTIME_CORE_DIR}/src/device/aicpu_err_msg.cc
    ${RUNTIME_CORE_DIR}/src/aicpu_timeout/aicpu_timeout_manager.cc
    ${RUNTIME_CORE_DIR}/src/aicpu_timeout/aicpu_timeout_control.cc
    ${RUNTIME_CORE_DIR}/src/device/aicpu_custom_op_priv_switch.cc
    ${RUNTIME_CORE_DIR}/src/device/ini_parse_utils.cc
    ${RUNTIME_CORE_DIR}/src/stream/dvpp_grp.cc
    ${RUNTIME_CORE_DIR}/src/engine/engine.cc
    ${RUNTIME_CORE_DIR}/src/engine/hwts/package_rebuilder.cc
    ${RUNTIME_CORE_DIR}/src/engine/stars/stars_engine.cc
    ${RUNTIME_CORE_DIR}/src/task/ctrl_res_pool.cpp
    ${RUNTIME_CORE_DIR}/src/task/host_task.cc
    ${RUNTIME_CORE_DIR}/src/task/stars_cond_isa_helper.cc
    ${RUNTIME_CORE_DIR}/src/task/task_info/cond_op/stars_cond_isa_construct_common.cc
    ${RUNTIME_CORE_DIR}/src/task/stars_external_event_cond_isa_helper.cc
    ${RUNTIME_CORE_DIR}/src/task/v100/stub_task.cc
    ${RUNTIME_CORE_DIR}/src/task/v200/task_david_stub.cc
    ${RUNTIME_CORE_DIR}/src/launch/cond_stars.cc
    ${RUNTIME_CORE_DIR}/src/launch/label_stars.cc
    ${RUNTIME_CORE_DIR}/src/launch/cmo_barrier_stars.cc
    ${RUNTIME_CORE_DIR}/src/memory/mem_type.cc
    ${RUNTIME_CORE_DIR}/src/memory/common_memset_d32.cpp
    ${RUNTIME_CORE_DIR}/src/memory/simd_memsetd32.cpp
    ${libruntime_cmodel_v100_task_src_files}
    ${libruntime_cmodel_api_src_files}
    ${libruntime_cmodel_context_src_files}
    ${libruntime_cmodel_stream_src_files}
    ${libruntime_cmodel_profile_src_files}
    ${libruntime_cmodel_arg_loader_files}
    ${libruntime_cmodel_callback_files}
    ${libruntime_cmodel_aclrt_impl_src_files}
    ${common_src_files_cmodel}
    ${libruntime_cmodel_src_files_optional}
    ${RUNTIME_FEATURE_DIR}/jetty/stream_ub_db_stub.cc
    ${libruntime_cmodel_api_src_files_cmodel}
    ${xpu_tprt_api_file}
)

set(libruntime_cmodel_v200_src_files
    ${RUNTIME_CORE_DIR}/src/common/api_enum_log.cc
    ${RUNTIME_CORE_DIR}/src/common/internal_enum_log.cc
    ${RUNTIME_CORE_DIR}/src/common/callback_enum_log.cc
    ${RUNTIME_CORE_DIR}/src/common/runtime_enum_log.cc
    ${RUNTIME_CORE_DIR}/src/common/enum_desc.cc
    ${RUNTIME_CORE_DIR}/src/common/api_enum_desc.cc
    ${RUNTIME_CORE_DIR}/src/common/optional_enum_desc.cc
    ${RUNTIME_CORE_DIR}/src/common/inner_thread_local.cpp
    ${RUNTIME_DIR}/src/runtime/api/api.cc
    ${RUNTIME_API_DIR}/impl/api_decorator.cc
    ${RUNTIME_FEATURE_DIR}/aclgraph/api_decorator_aclgraph.cc
    ${RUNTIME_API_DIR}/impl/api_error.cc
    ${RUNTIME_FEATURE_DIR}/aclgraph/api_error_aclgraph.cc
    ${RUNTIME_API_DIR}/impl/api_impl.cc
    ${RUNTIME_API_DIR}/impl/api_impl_cpu.cc
    ${RUNTIME_API_DIR}/impl/api_impl_kernel_args.cc
    ${RUNTIME_API_DIR}/impl/api_impl_kernel_func.cc
    ${RUNTIME_API_DIR}/impl/api_impl_memory.cc
    ${RUNTIME_API_DIR}/impl/api_impl_host_memory.cc
    ${RUNTIME_API_DIR}/impl/api_impl_vmm.cc
    ${RUNTIME_FEATURE_DIR}/aclgraph/v100/api_impl_aclgraph.cc
    ${RUNTIME_FEATURE_DIR}/aclgraph/v100/api_impl_capture_event.cc
    ${RUNTIME_API_DIR}/impl/api_impl_mbuf.cc
    ${RUNTIME_API_DIR}/impl/api_impl_event.cc
    ${RUNTIME_API_DIR}/impl/api_impl_esched.cc
    ${RUNTIME_API_DIR}/impl/api_impl_david.cc
    ${RUNTIME_FEATURE_DIR}/aclgraph/v200/api_impl_david_capture_event.cc
    ${RUNTIME_CORE_DIR}/src/uvm/uvm_callback.cc

    # for V200
    ${RUNTIME_API_DIR}/impl/api_impl_creator.cc
    ${RUNTIME_API_DIR}/impl/v200/api_impl_creator_c.cc

    ${RUNTIME_CORE_DIR}/src/context/context.cc
    ${RUNTIME_CORE_DIR}/src/context/context_dfx.cc
    ${RUNTIME_CORE_DIR}/src/device/device.cc
    ${RUNTIME_CORE_DIR}/src/device/device_debug_common.cc
    ${RUNTIME_CORE_DIR}/src/device/device_debug_starsv2.cc
    ${RUNTIME_CORE_DIR}/src/device/raw_device.cc
    ${RUNTIME_CORE_DIR}/src/device/raw_device_res_camodel.cc
    ${RUNTIME_CORE_DIR}/src/device/resource_id_allocator.cc
    ${RUNTIME_FEATURE_DIR}/snapshot/device_snapshot.cc
    ${RUNTIME_FEATURE_DIR}/snapshot/snapshot_process_helper.cc
    ${RUNTIME_FEATURE_DIR}/snapshot/snapshot_callback_manager.cc
    ${RUNTIME_FEATURE_DIR}/snapshot/v200_base/device_snapshot_adapter.cc
    ${RUNTIME_CORE_DIR}/src/device/raw_device_adpt_david.cc
    ${RUNTIME_CORE_DIR}/src/device/device_sched_gate.cc
    ${RUNTIME_CORE_DIR}/src/device/dev_simt_stack_checker.cc
    ${RUNTIME_CORE_DIR}/src/device/ctrl_msg.cc
    ${RUNTIME_CORE_DIR}/src/device/ctrl_sq.cc
    ${RUNTIME_CORE_DIR}/src/pool/bitmap.cc
    ${RUNTIME_CORE_DIR}/src/pool/buffer_allocator.cc
    ${RUNTIME_CORE_DIR}/src/pool/task_allocator.cc
    ${RUNTIME_CORE_DIR}/src/pool/spm_pool.cc
    ${RUNTIME_CORE_DIR}/src/pool/h2d_copy_mgr.cc
    ${RUNTIME_CORE_DIR}/src/pool/memory_list.cc
    ${RUNTIME_CORE_DIR}/src/pool/memory_pool.cc
    ${RUNTIME_CORE_DIR}/src/pool/memory_pool_manager.cc
    ${RUNTIME_DIR}/src/runtime/driver/driver.cc
    ${RUNTIME_DIR}/src/runtime/driver/v200/npu_driver.cc
    ${RUNTIME_FEATURE_DIR}/model/model.cc
    ${RUNTIME_FEATURE_DIR}/aclgraph/model_aclgraph.cc
    ${RUNTIME_FEATURE_DIR}/model/model_rebuild.cc
    ${RUNTIME_FEATURE_DIR}/aclgraph/capture_model.cc
    ${RUNTIME_FEATURE_DIR}/aclgraph/capture_model_args_backup.cc
    ${RUNTIME_FEATURE_DIR}/aclgraph/logic_sq.cc
    ${RUNTIME_FEATURE_DIR}/aclgraph/logic_sq_utils.cc
    ${RUNTIME_FEATURE_DIR}/aclgraph/logic_sq_manage.cc
    ${RUNTIME_FEATURE_DIR}/aclgraph/cond_handle.cc
    ${RUNTIME_FEATURE_DIR}/aclgraph/capture_model_utils.cc
    ${RUNTIME_FEATURE_DIR}/aclgraph/capture_session.cc
    ${RUNTIME_FEATURE_DIR}/model/v200_base/capture_adapt.cc
    ${RUNTIME_FEATURE_DIR}/model/v200/model_c.cc
    ${RUNTIME_FEATURE_DIR}/aclgraph/v200/capture_adapt_v200.cc
    ${RUNTIME_FEATURE_DIR}/aclgraph/v200/capture_model_adapt_v200.cc
    ${RUNTIME_CORE_DIR}/src/kernel/arg_loader/arg_loader_ub.cc
    ${RUNTIME_CORE_DIR}/src/kernel/arg_loader/arg_loader_utils.cc
    ${RUNTIME_CORE_DIR}/src/kernel/arg_loader/load_policy.cc
    ${RUNTIME_CORE_DIR}/src/kernel/arg_loader/stars_arg_manager.cc
    ${RUNTIME_CORE_DIR}/src/kernel/arg_loader/arg_manage_pcie.cc
    ${RUNTIME_CORE_DIR}/src/kernel/arg_loader/arg_manage_ub.cc
    ${RUNTIME_CORE_DIR}/src/kernel/args/args_handle_allocator.cc
    ${RUNTIME_CORE_DIR}/src/kernel/args/para_convertor.cc
    ${RUNTIME_CORE_DIR}/src/kernel/v200_base/kernel.cc
    ${RUNTIME_CORE_DIR}/src/kernel/elf.cc
    ${RUNTIME_CORE_DIR}/src/kernel/kernel.cc
    ${RUNTIME_CORE_DIR}/src/kernel/funcsymbol_table.cc
    ${RUNTIME_CORE_DIR}/src/kernel/v100/program_plat.cc
    ${RUNTIME_CORE_DIR}/src/kernel/module.cc
    ${RUNTIME_CORE_DIR}/src/kernel/program.cc
    ${RUNTIME_CORE_DIR}/src/kernel/program_common.cc
    ${RUNTIME_CORE_DIR}/src/kernel/symbol_table.cc
    ${RUNTIME_CORE_DIR}/src/kernel/kernel_utils.cc
    ${RUNTIME_FEATURE_DIR}/soma/soma.cc
    ${RUNTIME_FEATURE_DIR}/soma/stream_mem_pool.cc
    ${RUNTIME_CORE_DIR}/src/launch/label.cc
    ${RUNTIME_CORE_DIR}/src/event/event.cc
    ${RUNTIME_CORE_DIR}/src/event/event_software.cc
    ${RUNTIME_FEATURE_DIR}/aclgraph/event_capture.cc
    ${RUNTIME_CORE_DIR}/src/event/ipc_event_starsV2.cc
    ${RUNTIME_CORE_DIR}/src/event/event_david.cc
    ${RUNTIME_CORE_DIR}/src/notify/notify.cc
    ${RUNTIME_CORE_DIR}/src/engine/logger.cc
    ${RUNTIME_CORE_DIR}/src/runtime.cc
    ${RUNTIME_CORE_DIR}/src/runtime_v100/runtime_adapt.cc
    ${RUNTIME_CORE_DIR}/src/utils/capability.cc
    ${RUNTIME_CORE_DIR}/src/utils/osal.cc
    ${RUNTIME_CORE_DIR}/src/engine/hwts/scheduler.cc
    ${RUNTIME_CORE_DIR}/src/dfx/atrace_log.cc
    ${RUNTIME_CORE_DIR}/src/dfx/fast_recover.cc
    ${RUNTIME_CORE_DIR}/src/utils/subscribe.cc
    ${RUNTIME_CORE_DIR}/src/profiler/onlineprof.cc
    ${RUNTIME_CORE_DIR}/src/ttlv/ttlv_decoder_utils.cc
    ${RUNTIME_CORE_DIR}/src/ttlv/ttlv.cc
    ${RUNTIME_CORE_DIR}/src/ttlv/ttlv_word_decoder.cc
    ${RUNTIME_CORE_DIR}/src/ttlv/ttlv_sentence_decoder.cc
    ${RUNTIME_CORE_DIR}/src/ttlv/ttlv_paragraph_decoder.cc
    ${RUNTIME_CORE_DIR}/src/device/device_error_core_proc.cc
    ${RUNTIME_CORE_DIR}/src/device/device_error_proc.cc
    ${RUNTIME_CORE_DIR}/src/device/v200_base/device_error_proc.cc
    ${RUNTIME_CORE_DIR}/src/device/device_error_update.cc
    ${RUNTIME_CORE_DIR}/src/device/v200_base/device_error_update.cc
    ${RUNTIME_CORE_DIR}/src/cqe/cq_adapter.cc
    ${RUNTIME_CORE_DIR}/src/cqe/v200/stars_cq_adapter.cc
    ${RUNTIME_CORE_DIR}/src/device/device_sq_cq_pool.cc
    ${RUNTIME_CORE_DIR}/src/device/sq_addr_memory_pool.cc
    ${RUNTIME_CORE_DIR}/src/task/stars_cond_isa_helper.cc
    ${RUNTIME_CORE_DIR}/src/task/stars_external_event_cond_isa_helper.cc
    ${RUNTIME_CORE_DIR}/src/utils/aicpu_scheduler_agent.cc
    ${RUNTIME_CORE_DIR}/src/device/device_msg_handler.cc
    ${RUNTIME_CORE_DIR}/src/device/aicpu_err_msg.cc
    ${RUNTIME_CORE_DIR}/src/aicpu_timeout/aicpu_timeout_manager.cc
    ${RUNTIME_CORE_DIR}/src/aicpu_timeout/aicpu_timeout_control.cc
    ${RUNTIME_CORE_DIR}/src/device/aicpu_custom_op_priv_switch.cc
    ${RUNTIME_CORE_DIR}/src/device/ini_parse_utils.cc
    ${RUNTIME_CORE_DIR}/src/task/host_task.cc
    ${RUNTIME_CORE_DIR}/src/stream/dvpp_grp.cc
    ${RUNTIME_CORE_DIR}/src/task/ctrl_res_pool.cpp
    ${RUNTIME_CORE_DIR}/src/engine/engine.cc
    ${RUNTIME_CORE_DIR}/src/engine/hwts/package_rebuilder.cc
    ${RUNTIME_CORE_DIR}/src/engine/stars/stars_engine.cc
    ${RUNTIME_CORE_DIR}/src/engine/hwts/direct_hwts_engine.cc
    ${RUNTIME_FEATURE_DIR}/cntnotify/count_notify.cc
    ${RUNTIME_CORE_DIR}/src/launch/aix_starsv2.cc
    ${RUNTIME_CORE_DIR}/src/launch/aicpu_starsv2.cc
    ${RUNTIME_FEATURE_DIR}/fusion/fusion_c.cc
    ${RUNTIME_CORE_DIR}/src/launch/dvpp_starsv2.cc
    ${RUNTIME_CORE_DIR}/src/launch/cond_starsv2.cc
    ${RUNTIME_CORE_DIR}/src/launch/label_starsv2.cc
    ${RUNTIME_CORE_DIR}/src/launch/cmo_barrier_starsv2.cc
    ${RUNTIME_CORE_DIR}/src/device/v200_base/device_error_proc_c.cc
    ${RUNTIME_FEATURE_DIR}/ccu/ccu_device_error_proc.cc
    ${RUNTIME_CORE_DIR}/src/event/event_c.cc
    ${RUNTIME_CORE_DIR}/src/launch/memory_common.cc
    ${RUNTIME_CORE_DIR}/src/launch/memcpy_starsv2.cc
    ${RUNTIME_CORE_DIR}/src/launch/memory_starsv2.cc
    ${RUNTIME_FEATURE_DIR}/model/model_c.cc
    ${RUNTIME_CORE_DIR}/src/notify/notify_c.cc
    ${RUNTIME_CORE_DIR}/src/profiler/profiler_c.cc
    ${RUNTIME_CORE_DIR}/src/memory/mem_type.cc
    ${RUNTIME_CORE_DIR}/src/memory/common_memset_d32.cpp
    ${RUNTIME_CORE_DIR}/src/memory/simd_memsetd32.cpp
    ${libruntime_cmodel_v200_task_src_files}
    ${libruntime_cmodel_api_src_files}
    ${libruntime_cmodel_context_src_files}
    ${libruntime_cmodel_v200_stream_src_files}
    ${libruntime_cmodel_profile_src_files}
    ${libruntime_cmodel_arg_loader_files}
    ${libruntime_cmodel_callback_files}
    ${libruntime_cmodel_aclrt_impl_src_files}
    ${RUNTIME_CORE_DIR}/src/plugin_manage/v200/plugin_old_arch.cc
    ${RUNTIME_CORE_DIR}/src/plugin_manage/runtime_keeper.cc
    ${common_src_files_cmodel}
    ${RUNTIME_API_DIR}/impl/v201/api_impl_v200_adapt.cc
    ${xpu_tprt_api_file}
    ${libruntime_cmodel_src_files_optional}
    ${libruntime_cmodel_api_src_files_cmodel}
)

set(RUNTIME_CMODEL_INC_DIR_COMMON
    ${RUNTIME_DIR}/src/runtime/core/inc
    ${RUNTIME_CORE_DIR}/inc_c
    ${RUNTIME_FEATURE_DIR}/fusion
    ${RUNTIME_FEATURE_DIR}/ccu
    ${RUNTIME_DIR}/src/runtime/core/inc/args
    ${RUNTIME_DIR}/src/runtime/core/inc/arg_loader
    ${RUNTIME_DIR}/src/runtime/inc/common
    ${RUNTIME_DIR}/src/runtime/core/inc/common
    ${RUNTIME_DIR}/src/runtime/core/inc/cond_handle
    ${RUNTIME_DIR}/src/runtime/core/inc/context
    ${RUNTIME_DIR}/src/runtime/core/inc/device
    ${RUNTIME_DIR}/src/runtime/core/inc/dfx
    ${RUNTIME_DIR}/src/runtime/core/inc/dqs
    ${RUNTIME_DIR}/src/runtime/core/inc/drv
    ${RUNTIME_DIR}/src/runtime/core/inc/engine
    ${RUNTIME_DIR}/src/runtime/core/inc/engine/hwts
    ${RUNTIME_DIR}/src/runtime/core/inc/event
    ${RUNTIME_DIR}/src/runtime/core/inc/kernel
    ${RUNTIME_DIR}/src/runtime/core/inc/launch
    ${RUNTIME_DIR}/src/runtime/core/inc/model
    ${RUNTIME_DIR}/src/runtime/feature/jetty
    ${RUNTIME_DIR}/src/runtime/core/inc/notify
    ${RUNTIME_DIR}/src/runtime/core/inc/profiler
    ${RUNTIME_DIR}/src/runtime/core/inc/soc
    ${RUNTIME_DIR}/src/runtime/core/inc/spec
    ${RUNTIME_DIR}/src/runtime/core/inc/sqe/v200_base
    ${RUNTIME_DIR}/src/runtime/core/inc/sqe
    ${RUNTIME_DIR}/src/runtime/inc/device
    ${RUNTIME_DIR}/src/runtime/inc/sqe
    ${RUNTIME_DIR}/src/runtime/core/inc/sqe/v100
    ${RUNTIME_DIR}/src/runtime/core/inc/stars
    ${RUNTIME_DIR}/src/runtime/core/inc/stream
    ${RUNTIME_DIR}/src/runtime/core/inc/task
    ${RUNTIME_DIR}/src/runtime/core/inc/utils
    ${RUNTIME_DIR}/src/runtime/api/inc
    ${RUNTIME_API_DIR}/impl
    ${RUNTIME_API_DIR}/impl/inc
    ${RUNTIME_CORE_DIR}/src/engine
    ${RUNTIME_CORE_DIR}/src/engine/hwts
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
    ${RUNTIME_FEATURE_DIR}/ffts
    ${RUNTIME_FEATURE_DIR}/soma
    ${RUNTIME_FEATURE_DIR}/cntnotify
    ${RUNTIME_FEATURE_DIR}/snapshot
    ${RUNTIME_FEATURE_DIR}/launch_blocking
    ${RUNTIME_FEATURE_DIR}/ccu
    ${RUNTIME_FEATURE_DIR}/xpu
    ${RUNTIME_CORE_DIR}/src/uvm
    ${RUNTIME_CORE_DIR}/src/event
    ${RUNTIME_DIR}/src/runtime/core/inc/cqe
    ${RUNTIME_DIR}/src/inc
    ${RUNTIME_DIR}/pkg_inc/tsd/
    ${RUNTIME_DIR}/pkg_inc/aicpu_sched/
    ${RUNTIME_DIR}/pkg_inc/aicpu_sched/common
    ${RUNTIME_DIR}/pkg_inc/aicpu_sched/aicpu_schedule
    ${RUNTIME_DIR}/src/queue_schedule/dgwclient/inc/
    ${RUNTIME_DIR}/src/dfx/error_manager
    ${LIBC_SEC_HEADER}
    ${RUNTIME_DIR}/src/runtime/dfx/include/trace/awatchdog/
    ${RUNTIME_DIR}/pkg_inc/driver
    ${RUNTIME_DIR}/include/trace/utrace
    ${RUNTIME_DIR}/pkg_inc
    ${RUNTIME_DIR}/include/external/acl
    ${RUNTIME_DIR}/include/trace/awatchdog
    ${RUNTIME_DIR}/include
    ${RUNTIME_DIR}/src/dfx/adump/inc/metadef
    ${RUNTIME_DIR}/src/platform
    ${RUNTIME_DIR}/src/runtime/core/inc/sqe/arch920x
)

set(RUNTIME_CMODEL_INC_DIR
    ${RUNTIME_CMODEL_INC_DIR_COMMON}
    ${RUNTIME_DIR}/src/runtime/core/inc/sqe/v200
    ${RUNTIME_DIR}/src/runtime/core/inc/cond_isa/v100
)

set(libruntime_model_dev_info_src_files
    ${RUNTIME_DIR}/src/runtime/config/910_B_93/dev_info_proc_func.cc
)

if(NOT ${TARGET_SYSTEM_NAME} STREQUAL "Windows")

# ---------------------------------- runtime_cmodel runtime_camodel ----------------------------------
SET(PRODUCT_TYPE_LIST ascend310 ascend610 bs9sx1a ascend310p ascend910 hi3796cv300es hi3796cv300cs ascend910B1 ascend310B ascend610Lite ascend950pr_9599 ascend350 mc62cm12a mc32dm11a ascend960DT_968B7 ascend960PR_969A1)

add_library(runtime_model OBJECT EXCLUDE_FROM_ALL
    ${libruntime_cmodel_src_files}
    ${libruntime_model_dev_info_src_files}
    ${RUNTIME_DIR}/src/runtime/driver/npu_driver.cc
    ${RUNTIME_DIR}/src/runtime/driver/npu_driver_mem.cc
    ${RUNTIME_DIR}/src/runtime/driver/npu_driver_queue.cc
    ${RUNTIME_DIR}/src/runtime/driver/npu_driver_esched.cc
    ${RUNTIME_DIR}/src/runtime/driver/npu_driver_mbuf.cc
    ${RUNTIME_DIR}/src/runtime/driver/npu_driver_res.cc
    ${RUNTIME_DIR}/src/runtime/driver/npu_driver_tiny.cpp
    ${RUNTIME_DIR}/src/runtime/driver/npu_driver_addr_seg_stub.cc
    ${RUNTIME_DIR}/src/runtime/driver/npu_driver_dcache_lock_common.cpp
    ${RUNTIME_DIR}/src/runtime/driver/npu_driver_dcache_lock_opb.cpp
    ${RUNTIME_DIR}/src/dfx/msprof/collector/dvvp/profapi/stub/profapi_stub.cpp
)

target_compile_definitions(runtime_model PRIVATE
    RUNTIME_ENABLE_ENUM_LOG_NAMES=$<BOOL:${RUNTIME_ENABLE_ENUM_LOG_NAMES}>
)

target_include_directories(runtime_model PRIVATE
    ${RUNTIME_CMODEL_INC_DIR}
    ${RUNTIME_DIR}/src/cmodel_driver
    ${RUNTIME_DIR}/src/dfx/msprof/inc/toolchain
    ${RUNTIME_DIR}/src/acl/aclrt_impl
    ${RUNTIME_DIR}/src/acl/common
    ${RUNTIME_DIR}/src/acl/utils
    ${RUNTIME_DIR}/src/acl
    ${RUNTIME_DIR}/include/external
    ${RUNTIME_DIR}/pkg_inc
    ${RUNTIME_DIR}/pkg_inc/runtime
    ${RUNTIME_DIR}/pkg_inc/runtime/runtime
    ${RUNTIME_DIR}/pkg_inc/dump
    ${RUNTIME_DIR}/src/dfx/error_manager
    ${RUNTIME_DIR}/src/dfx/adump/inc/metadef/external
    ${RUNTIME_DIR}/include/dfx
)

target_compile_definitions(runtime_model PRIVATE
    CFG_DEV_PLATFORM_PC
    -DSTATIC_RT_LIB=1
    -DRUNTIME_API=0
    -DACL_RT_API_HOOK_ENABLE=1
)

target_compile_options(runtime_model PRIVATE
        -fno-common
        -fno-strict-aliasing
        -Werror=missing-field-initializers
        -Wextra
        -Wfloat-equal
    )

target_link_libraries(runtime_model PRIVATE
    $<BUILD_INTERFACE:intf_pub>
    $<BUILD_INTERFACE:mmpa_headers>
    $<BUILD_INTERFACE:msprof_headers>
    $<BUILD_INTERFACE:slog_headers>
    $<BUILD_INTERFACE:tsch_headers>
    $<BUILD_INTERFACE:npu_runtime_headers>
    $<BUILD_INTERFACE:npu_runtime_inner_headers>
    $<BUILD_INTERFACE:atrace_headers>
    $<BUILD_INTERFACE:platform_headers>
    $<BUILD_INTERFACE:awatchdog_headers>
    json
)

set(libruntime_cmodel_v200_dev_info_src_files
    ${RUNTIME_DIR}/src/runtime/config/950/dev_info_proc_func.cc
)

add_library(runtime_model_v200 OBJECT EXCLUDE_FROM_ALL
    ${libruntime_cmodel_v200_src_files}
    ${libruntime_cmodel_v200_dev_info_src_files}
    ${RUNTIME_DIR}/src/runtime/driver/npu_driver.cc
    ${RUNTIME_DIR}/src/runtime/driver/npu_driver_mem.cc
    ${RUNTIME_DIR}/src/runtime/driver/npu_driver_queue.cc
    ${RUNTIME_DIR}/src/runtime/driver/npu_driver_esched.cc
    ${RUNTIME_DIR}/src/runtime/driver/npu_driver_mbuf.cc
    ${RUNTIME_DIR}/src/runtime/driver/npu_driver_res.cc
    ${RUNTIME_DIR}/src/runtime/driver/npu_driver_tiny.cpp
    ${RUNTIME_DIR}/src/runtime/driver/npu_driver_addr_seg_stub.cc
    ${RUNTIME_DIR}/src/runtime/driver/npu_driver_dcache_lock_common.cpp
    ${RUNTIME_DIR}/src/runtime/driver/npu_driver_dcache_lock_david.cpp
    ${RUNTIME_DIR}/src/dfx/msprof/collector/dvvp/profapi/stub/profapi_stub.cpp
)

target_compile_definitions(runtime_model_v200 PRIVATE
    RUNTIME_ENABLE_ENUM_LOG_NAMES=$<BOOL:${RUNTIME_ENABLE_ENUM_LOG_NAMES}>
)

target_include_directories(runtime_model_v200 PRIVATE
    ${RUNTIME_CMODEL_INC_DIR}
    ${RUNTIME_DIR}/src/cmodel_driver
    ${RUNTIME_DIR}/src/dfx/msprof/inc/toolchain
    ${RUNTIME_DIR}/src/inc/runtime
    ${RUNTIME_DIR}/src/acl/aclrt_impl
    ${RUNTIME_DIR}/src/acl/common
    ${RUNTIME_DIR}/src/acl/utils
    ${RUNTIME_DIR}/src/acl
    ${RUNTIME_DIR}/include/external
    ${RUNTIME_DIR}/pkg_inc
    ${RUNTIME_DIR}/pkg_inc/runtime
    ${RUNTIME_DIR}/pkg_inc/runtime/runtime
    ${RUNTIME_DIR}/pkg_inc/dump
    ${RUNTIME_DIR}/src/dfx/error_manager
    ${RUNTIME_DIR}/src/dfx/adump/inc/metadef/external
    ${RUNTIME_DIR}/include/dfx
)

target_compile_definitions(runtime_model_v200 PRIVATE
    CFG_DEV_PLATFORM_PC
    -DSTATIC_RT_LIB=1
    -DRUNTIME_API=0
    -DACL_RT_API_HOOK_ENABLE=1
)

target_compile_options(runtime_model_v200 PRIVATE
        -fno-common
        -fno-strict-aliasing
        -Werror=missing-field-initializers
        -Wextra
        -Wfloat-equal
    )

target_link_libraries(runtime_model_v200 PRIVATE
    $<BUILD_INTERFACE:intf_pub>
    $<BUILD_INTERFACE:mmpa_headers>
    $<BUILD_INTERFACE:msprof_headers>
    $<BUILD_INTERFACE:slog_headers>
    $<BUILD_INTERFACE:tsch_headers>
    $<BUILD_INTERFACE:npu_runtime_headers>
    $<BUILD_INTERFACE:npu_runtime_inner_headers>
    $<BUILD_INTERFACE:awatchdog_headers>
    $<BUILD_INTERFACE:platform_headers>
    $<BUILD_INTERFACE:atrace_headers>
    json
)

foreach(product_type ${PRODUCT_TYPE_LIST})
    # ---------------------------------- runtime_cmodel ----------------------------------
    if("${product_type}" STREQUAL "ascend950pr_9599" OR "${product_type}" STREQUAL "ascend350" OR "${product_type}" STREQUAL "ascend960DT_968B7" OR "${product_type}" STREQUAL "ascend960PR_969A1")
    add_library(runtime_cmodel_${product_type}
        SHARED EXCLUDE_FROM_ALL
        $<TARGET_OBJECTS:runtime_model_v200>
        $<TARGET_OBJECTS:runtime_platform_others>
        $<TARGET_OBJECTS:runtime_platform_910B>
        )
    else()
    add_library(runtime_cmodel_${product_type}
        SHARED EXCLUDE_FROM_ALL
        $<TARGET_OBJECTS:runtime_model>
        $<TARGET_OBJECTS:runtime_platform_others>
        $<TARGET_OBJECTS:runtime_platform_910B>
        )
    endif()

    target_compile_options(runtime_cmodel_${product_type} PRIVATE
        -fno-common
        -fno-strict-aliasing
        -Werror=missing-field-initializers
        -Wextra
        -Wfloat-equal
    )

    target_link_libraries(runtime_cmodel_${product_type} PRIVATE
        mmpa
        platform
        $<BUILD_INTERFACE:intf_pub>
        dl
        rt
        c_sec
        npu_drv_pvmodel_${product_type}
        -Wl,--no-as-needed
        unified_dlog
        -Wl,--as-needed
        error_manager
        json
        awatchdog_share
        -Wl,-Bsymbolic
    )

    set_target_properties(runtime_cmodel_${product_type} PROPERTIES
        OUTPUT_NAME runtime_cmodel
        LIBRARY_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/${product_type}
    )

    install(TARGETS runtime_cmodel_${product_type}
            LIBRARY DESTINATION lib/${product_type} OPTIONAL
            )

    # -------------------------------- runtime_camodel --------------------------------
    if("${product_type}" STREQUAL "ascend950pr_9599" OR "${product_type}" STREQUAL "ascend350" OR "${product_type}" STREQUAL "mc62cm12a" OR "${product_type}" STREQUAL "mc32dm11a" OR "${product_type}" STREQUAL "ascend960DT_968B7" OR "${product_type}" STREQUAL "ascend960PR_969A1")
    add_library(runtime_camodel_${product_type}
        SHARED EXCLUDE_FROM_ALL
        $<TARGET_OBJECTS:runtime_model_v200>
        $<TARGET_OBJECTS:runtime_platform_others>
        $<TARGET_OBJECTS:runtime_platform_910B>
        )
    else()
    add_library(runtime_camodel_${product_type}
        SHARED EXCLUDE_FROM_ALL
        $<TARGET_OBJECTS:runtime_model>
        $<TARGET_OBJECTS:runtime_platform_others>
        $<TARGET_OBJECTS:runtime_platform_910B>
        )
    endif()
    target_compile_options(runtime_camodel_${product_type} PRIVATE
        -fno-common
        -fno-strict-aliasing
        -Werror=missing-field-initializers
        -Wextra
        -Wfloat-equal
    )

    target_link_libraries(runtime_camodel_${product_type} PRIVATE
        mmpa
        platform
        $<BUILD_INTERFACE:intf_pub>
        dl
        rt
        c_sec
        npu_drv_camodel_${product_type}
        -Wl,--no-as-needed
        unified_dlog
        -Wl,--as-needed
        error_manager
        json
        awatchdog_share
        -Wl,-Bsymbolic
    )

    set_target_properties(runtime_camodel_${product_type} PROPERTIES
        OUTPUT_NAME runtime_camodel
        LIBRARY_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/${product_type}
    )

    install(TARGETS runtime_camodel_${product_type}
            LIBRARY DESTINATION lib/${product_type} OPTIONAL
            )

endforeach()
endif()
