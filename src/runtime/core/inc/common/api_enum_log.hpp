/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef CCE_RUNTIME_API_ENUM_LOG_HPP
#define CCE_RUNTIME_API_ENUM_LOG_HPP

#include "enum_log.hpp"
#include "runtime/base.h"
#include "runtime/config.h"
#include "runtime/dev.h"
#include "runtime/event.h"
#include "runtime/rt_inner_device.h"
#include "runtime/kernel.h"
#include "runtime/mem.h"
#include "runtime/mem_base.h"
#include "runtime/rt_external_device.h"
#include "runtime/rt_external_dqs.h"
#include "runtime/rt_external_kernel.h"
#include "runtime/rt_external_mem.h"
#include "runtime/rt_external_model.h"
#include "runtime/rt_external_preload.h"

// rtBinBufferType_t from rt_external_kernel.h.
RT_ENUM_LOG_DECLARE(RtBinBufferTypeToString, rtBinBufferType_t)
// rtDevCallBackDir_t from runtime/base.h.
RT_ENUM_LOG_DECLARE(RtDevCallBackDirToString, rtDevCallBackDir_t)
// rtRunMode from runtime/dev.h.
RT_ENUM_LOG_DECLARE(RtRunModeToString, rtRunMode)
RT_ENUM_LOG_DECLARE(RtRunModeToString, uint32_t)
// rtDeviceSuspendMode from runtime/rt_inner_device.h.
RT_ENUM_LOG_DECLARE(RtDeviceSuspendModeToString, rtDeviceSuspendMode)
// rtEventStatus_t from runtime/event.h.
RT_ENUM_LOG_DECLARE(RtEventStatusToString, rtEventStatus_t)
// rtKernelType_t from runtime/kernel.h.
RT_ENUM_LOG_DECLARE(RtKernelTypeToString, rtKernelType_t)
// Executable rtKernelType_t values from runtime/kernel.h. KERNEL_TYPE_RESERVED maps to UNKNOWN.
RT_ENUM_LOG_DECLARE(ExecutableKernelTypeToString, rtKernelType_t)
RT_ENUM_LOG_DECLARE(ExecutableKernelTypeToString, uint32_t)
// rtAdviseMemType from runtime/mem.h.
RT_ENUM_LOG_DECLARE(RtAdviseMemTypeToString, rtAdviseMemType)

namespace cce {
namespace runtime {

// rtschemModeType_t (runtime/base.h, rt_external_base.h): normal or batch mode for fusion tasks.
RT_ENUM_LOG_DECLARE(RtSchemModeTypeToString, rtschemModeType_t)
RT_ENUM_LOG_DECLARE(RtSchemModeTypeToString, uint32_t)
// rtSwitchDataType_t (runtime/base.h, rt_external_base.h): operand type for stream switch tasks.
RT_ENUM_LOG_DECLARE(RtSwitchDataTypeToString, rtSwitchDataType_t)
// rtExceptionExpandType_t (runtime/base.h, rt_external_base.h): identifies the type of extended exception data.
RT_ENUM_LOG_DECLARE(RtExceptionExpandTypeToString, rtExceptionExpandType_t)
// rtProfCtrlType_t (runtime/base.h, rt_external_base.h): control type received by the profiling callback.
RT_ENUM_LOG_DECLARE(ProfCtrlTypeToString, uint32_t)
// rtTypeUtil_t from runtime/base.h.
RT_ENUM_LOG_DECLARE(RtTypeUtilToString, rtTypeUtil_t)
// rtLimitType_t from runtime/base.h. RT_LIMIT_TYPE_RESERVED marks an invalid limit.
RT_ENUM_LOG_DECLARE(RtLimitTypeToString, rtLimitType_t)

// rtDeviceCapabilityType from runtime/config.h describes device capabilities.
RT_ENUM_LOG_DECLARE(RtDeviceCapabilityTypeToString, rtDeviceCapabilityType)
// rtTaskTimeoutType_t from runtime/config.h distinguishes wait and execution timeouts.
RT_ENUM_LOG_DECLARE(RtTaskTimeoutTypeToString, rtTaskTimeoutType_t)
// rtHdcServiceType_t from runtime/dev.h.
RT_ENUM_LOG_DECLARE(RtHdcServiceTypeToString, rtHdcServiceType_t)
// rtGetDevMsgType_t from rt_external_device.h.
RT_ENUM_LOG_DECLARE(RtGetDevMsgTypeToString, rtGetDevMsgType_t)

// rtMemoryType_t from runtime/mem.h.
RT_ENUM_LOG_DECLARE(RtMemoryTypeToString, rtMemoryType_t)
// rtMemLocationType from runtime/mem_base.h identifies the memory location.
RT_ENUM_LOG_DECLARE(RtMemLocationTypeToString, rtMemLocationType)
// rtRecudeKind_t from runtime/mem_base.h selects the SDMA inline reduction operation.
RT_ENUM_LOG_DECLARE(RtRecudeKindToString, rtRecudeKind_t)
// rtDataType_t from runtime/mem_base.h identifies the reduction operand type.
RT_ENUM_LOG_DECLARE(RtDataTypeToString, rtDataType_t)
// rtBuffGetCmdType from rt_external_mem.h selects which buffer information to query.
RT_ENUM_LOG_DECLARE(RtBuffGetCmdTypeToString, rtBuffGetCmdType)
// rtMallocAdvise from rt_external_mem.h specifies a memory allocation hint.
RT_ENUM_LOG_DECLARE(RtMallocAdviseToString, rtMallocAdvise)
// rtMemQueueQueryCmd_t from rt_external_mem.h selects which queue information to query.
RT_ENUM_LOG_DECLARE(RtMemQueueQueryCmdToString, rtMemQueueQueryCmd_t)
// rtMemcpyKind_t from rt_external_mem.h identifies the memory copy kind.
RT_ENUM_LOG_DECLARE(RtMemcpyKindToString, rtMemcpyKind_t)
// The raw value can encode rtMemcpyKind_t (rt_external_mem.h) or rtRecudeKind_t (runtime/mem_base.h).
RT_ENUM_LOG_DECLARE(MemcpyOrReduceKindToString, uint32_t)

// rtDqsZeroCopyType from rt_external_dqs.h.
RT_ENUM_LOG_DECLARE(RtDqsZeroCopyTypeToString, rtDqsZeroCopyType)
// rtFusionType_t from rt_external_kernel.h.
RT_ENUM_LOG_DECLARE(RtFusionTypeToString, rtFusionType_t)
// rtModelQueueFlag_t from rt_external_model.h.
RT_ENUM_LOG_DECLARE(RtModelQueueFlagToString, rtModelQueueFlag_t)
// tsAicpuModelCmd from runtime/rt_model.h.
RT_ENUM_LOG_DECLARE(TsAicpuModelCmdToString, uint32_t)
// rtSnapshotOp from snapshot_socket.hpp, also shared with ACL.
RT_ENUM_LOG_DECLARE(SnapshotOpToString, uint32_t)
// rtTaskBuffType_t from rt_external_preload.h identifies the descriptor stored in the preload buffer.
RT_ENUM_LOG_DECLARE(RtTaskBuffTypeToString, rtTaskBuffType_t)
// rtTaskType_t from rt_external_preload.h identifies the kind of kernel task to preload.
RT_ENUM_LOG_DECLARE(RtTaskTypeToString, rtTaskType_t)

} // namespace runtime
} // namespace cce

#endif // CCE_RUNTIME_API_ENUM_LOG_HPP
