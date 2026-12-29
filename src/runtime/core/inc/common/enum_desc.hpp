/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef CCE_RUNTIME_ENUM_DESC_HPP
#define CCE_RUNTIME_ENUM_DESC_HPP

#include "runtime/rt_inner_device.h"
#include <cstdint>
#include <string>
#include <initializer_list>
#include "runtime/config.h"
#include "runtime/mem_base.h"
#include "runtime/mem.h"
#include "runtime/rt_ras.h"
#include "runtime/rt_inner_mem.h"
#include "runtime/rt_external_mem.h"
#include "runtime/rt_external_device.h"
#include "runtime/rt_external_stream.h"
#include "runtime/rt_external_stars.h"
#include "runtime/rts/rts_kernel.h"
#include "runtime/rts/rts_device.h"
#include "runtime/rts/rts_stars.h"
#include "runtime/kernel.h"
#include "rt_log.h"
#include "driver/ascend_hal_define.h"

namespace cce {
namespace runtime {

static inline std::string RtFeatureTypeToString(const rtFeatureType_t type)
{
    switch (type) {
        case FEATURE_TYPE_MEMCPY:
            return "FEATURE_TYPE_MEMCPY(0)";
        case FEATURE_TYPE_MEMORY:
            return "FEATURE_TYPE_MEMORY(1)";
        case FEATURE_TYPE_UPDATE_SQE:
            return "FEATURE_TYPE_UPDATE_SQE(2)";
        case FEATURE_TYPE_PERSISTENT_STREAM_UNLIMITED_DEPTH:
            return "FEATURE_TYPE_PERSISTENT_STREAM_UNLIMITED_DEPTH(3)";
        case FEATURE_TYPE_AICPU_OVERFLOW_DUMP:
            return "FEATURE_TYPE_AICPU_OVERFLOW_DUMP(4)";
        case FEATURE_TYPE_RSV:
            return "FEATURE_TYPE_RSV(5)";
        default:
            return RtFmtMsg("UNKNOWN(%d)", static_cast<int32_t>(type));
    }
}

static inline std::string EventOperationFlagToString(const uint32_t flag, const bool isRecord)
{
    if (flag == 0U) {
        return isRecord ? "EVENT_RECORD_DEFAULT(0)" : "EVENT_WAIT_DEFAULT(0)";
    }
    if (flag == 1U) {
        return isRecord ? "EVENT_RECORD_EXTERNAL(1)" : "EVENT_WAIT_EXTERNAL(1)";
    }
    return RtFmtMsg("UNKNOWN(%u)", flag);
}

static inline std::string ReduceKindToString(const rtRecudeKind_t kind)
{
    std::string desc;
    switch (kind) {
        case RT_MEMCPY_SDMA_AUTOMATIC_ADD:
            desc = "MEMCPY_SDMA_AUTOMATIC_ADD(10)";
            break;
        case RT_MEMCPY_SDMA_AUTOMATIC_MAX:
            desc = "MEMCPY_SDMA_AUTOMATIC_MAX(11)";
            break;
        case RT_MEMCPY_SDMA_AUTOMATIC_MIN:
            desc = "MEMCPY_SDMA_AUTOMATIC_MIN(12)";
            break;
        case RT_MEMCPY_SDMA_AUTOMATIC_EQUAL:
            desc = "MEMCPY_SDMA_AUTOMATIC_EQUAL(13)";
            break;
        case RT_RECUDE_KIND_END:
            desc = "RECUDE_KIND_END(14)";
            break;
        default:
            desc = RtFmtMsg("UNKNOWN(%d)", static_cast<int32_t>(kind));
            break;
    }
    return desc;
}

static inline std::string ErrorTypeToString(const rtErrType type)
{
    switch (type) {
        case RT_NO_ERROR:
            return "NO_ERROR(0)";
        case RT_ERROR_MEMORY:
            return "ERROR_MEMORY(1)";
        case RT_ERROR_L2:
            return "ERROR_L2(2)";
        case RT_ERROR_AICORE:
            return "ERROR_AICORE(3)";
        case RT_ERROR_LINK:
            return "ERROR_LINK(4)";
        case RT_ERROR_L3_PORT:
            return "ERROR_L3_PORT(5)";
        case RT_ERROR_OTHERS:
            return "ERROR_OTHERS(65535)";
        default:
            return RtFmtMsg("UNKNOWN(%d)", static_cast<int32_t>(type));
    }
}

static inline std::string HostMemMapCapabilityToString(const rtHostMemMapCapability capability)
{
    switch (capability) {
        case RT_HOST_MEM_MAP_NOT_SUPPORTED:
            return "HOST_MEM_MAP_NOT_SUPPORTED(0)";
        case RT_HOST_MEM_MAP_SUPPORTED:
            return "HOST_MEM_MAP_SUPPORTED(1)";
        default:
            return RtFmtMsg("UNKNOWN(%d)", static_cast<int32_t>(capability));
    }
}

enum class AivTypeFlag : uint32_t;

std::string AivTypeFlagToString(AivTypeFlag type);

std::string DataTypeToString(const rtDataType_t type);

static inline std::string KernelFlagToString(const uint32_t flag)
{
    std::string desc;
    switch (flag) {
        case RT_KERNEL_DEFAULT:
            desc = "KERNEL_DEFAULT(0)";
            break;
        case RT_KERNEL_CONVERT:
            desc = "KERNEL_CONVERT(1)";
            break;
        case RT_KERNEL_DUMPFLAG:
            desc = "KERNEL_DUMPFLAG(2)";
            break;
        case RT_FUSION_KERNEL_DUMPFLAG:
            desc = "FUSION_KERNEL_DUMPFLAG(4)";
            break;
        case RT_KERNEL_CUSTOM_AICPU:
            desc = "KERNEL_CUSTOM_AICPU(8)";
            break;
        case RT_KERNEL_FFTSPLUS_DYNAMIC_SHAPE_DUMPFLAG:
            desc = "KERNEL_FFTSPLUS_DYNAMIC_SHAPE_DUMPFLAG(16)";
            break;
        case RT_KERNEL_FFTSPLUS_STATIC_SHAPE_DUMPFLAG:
            desc = "KERNEL_FFTSPLUS_STATIC_SHAPE_DUMPFLAG(32)";
            break;
        case RT_KERNEL_CMDLIST_NOT_FREE:
            desc = "KERNEL_CMDLIST_NOT_FREE(64)";
            break;
        case RT_KERNEL_BIUPERF_FLAG:
            desc = "KERNEL_BIUPERF_FLAG(128)";
            break;
        case RT_KERNEL_USE_SPECIAL_TIMEOUT:
            desc = "KERNEL_USE_SPECIAL_TIMEOUT(256)";
            break;
        default:
            desc = RtFmtMsg("UNKNOWN(%u)", static_cast<uint64_t>(flag));
            break;
    }
    return desc;
}

static inline std::string LastErrLevelToString(const rtLastErrLevel_t level)
{
    std::string desc;
    switch (level) {
        case RT_THREAD_LEVEL:
            desc = "THREAD_LEVEL(0)";
            break;
        case RT_CONTEXT_LEVEL:
            desc = "CONTEXT_LEVEL(1)";
            break;
        default:
            desc = RtFmtMsg("UNKNOWN(%d)", static_cast<int32_t>(level));
            break;
    }
    return desc;
}

const char_t* MemcpyKindToStr(const rtMemcpyKind_t kind);
const char* MemcpyNewKindToName(const rtMemcpyKind kind) noexcept;
std::string MemcpyNewKindToString(const rtMemcpyKind kind);

static inline std::string MemTypeToString(const rtMemType_t type)
{
    std::string desc;
    switch (type) {
        case RT_MEMORY_DEFAULT:
            desc = "MEMORY_DEFAULT(0)";
            break;
        case RT_MEMORY_ATTACH_GLOBAL:
            desc = "MEMORY_ATTACH_GLOBAL(1)";
            break;
        case RT_MEMORY_HBM:
            desc = "MEMORY_HBM(2)";
            break;
        case RT_MEMORY_RDMA_HBM:
            desc = "MEMORY_RDMA_HBM(3)";
            break;
        case RT_MEMORY_DDR:
            desc = "MEMORY_DDR(4)";
            break;
        case RT_MEMORY_SPM:
            desc = "MEMORY_SPM(8)";
            break;
        case RT_MEMORY_P2P_HBM:
            desc = "MEMORY_P2P_HBM(16)";
            break;
        case RT_MEMORY_P2P_DDR:
            desc = "MEMORY_P2P_DDR(17)";
            break;
        case RT_MEMORY_DDR_NC:
            desc = "MEMORY_DDR_NC(32)";
            break;
        case RT_MEMORY_TS:
            desc = "MEMORY_TS(64)";
            break;
        case RT_MEMORY_HOST:
            desc = "MEMORY_HOST(129)";
            break;
        case RT_MEMORY_SVM:
            desc = "MEMORY_SVM(144)";
            break;
        case RT_MEMORY_RESERVED:
            desc = "MEMORY_RESERVED(256)";
            break;
        case RT_MEMORY_L1:
            desc = "MEMORY_L1(65536)";
            break;
        case RT_MEMORY_L2:
            desc = "MEMORY_L2(131072)";
            break;
        default:
            desc = RtFmtMsg("UNKNOWN(%u)", static_cast<uint64_t>(type));
            break;
    }
    return desc;
}

static inline std::string GnlCtrlTypeToString(const rtGeneralCtrlType_t type)
{
    std::string desc;
    switch (type) {
        case RT_GNL_CTRL_TYPE_MEMCPY_ASYNC_CFG:
            desc = "GNL_CTRL_TYPE_MEMCPY_ASYNC_CFG(0)";
            break;
        case RT_GNL_CTRL_TYPE_REDUCE_ASYNC_CFG:
            desc = "GNL_CTRL_TYPE_REDUCE_ASYNC_CFG(1)";
            break;
        case RT_GNL_CTRL_TYPE_FFTS_PLUS_FLAG:
            desc = "GNL_CTRL_TYPE_FFTS_PLUS_FLAG(2)";
            break;
        case RT_GNL_CTRL_TYPE_FFTS_PLUS:
            desc = "GNL_CTRL_TYPE_FFTS_PLUS(3)";
            break;
        case RT_GNL_CTRL_TYPE_NPU_GET_FLOAT_STATUS:
            desc = "GNL_CTRL_TYPE_NPU_GET_FLOAT_STATUS(4)";
            break;
        case RT_GNL_CTRL_TYPE_NPU_CLEAR_FLOAT_STATUS:
            desc = "GNL_CTRL_TYPE_NPU_CLEAR_FLOAT_STATUS(5)";
            break;
        case RT_GNL_CTRL_TYPE_STARS_TSK:
            desc = "GNL_CTRL_TYPE_STARS_TSK(6)";
            break;
        case RT_GNL_CTRL_TYPE_CDQ_EN_QU:
            desc = "GNL_CTRL_TYPE_CDQ_EN_QU(7)";
            break;
        case RT_GNL_CTRL_TYPE_CDQ_EN_QU_PTR:
            desc = "GNL_CTRL_TYPE_CDQ_EN_QU_PTR(8)";
            break;
        case RT_GNL_CTRL_TYPE_CMO_TSK:
            desc = "GNL_CTRL_TYPE_CMO_TSK(9)";
            break;
        case RT_GNL_CTRL_TYPE_BARRIER_TSK:
            desc = "GNL_CTRL_TYPE_BARRIER_TSK(10)";
            break;
        case RT_GNL_CTRL_TYPE_STARS_TSK_FLAG:
            desc = "GNL_CTRL_TYPE_STARS_TSK_FLAG(11)";
            break;
        case RT_GNL_CTRL_TYPE_SET_STREAM_TAG:
            desc = "GNL_CTRL_TYPE_SET_STREAM_TAG(12)";
            break;
        case RT_GNL_CTRL_TYPE_MULTIPLE_TSK:
            desc = "GNL_CTRL_TYPE_MULTIPLE_TSK(13)";
            break;
        case RT_GNL_CTRL_TYPE_NPU_GET_FLOAT_DEBUG_STATUS:
            desc = "GNL_CTRL_TYPE_NPU_GET_FLOAT_DEBUG_STATUS(14)";
            break;
        case RT_GNL_CTRL_TYPE_NPU_CLEAR_FLOAT_DEBUG_STATUS:
            desc = "GNL_CTRL_TYPE_NPU_CLEAR_FLOAT_DEBUG_STATUS(15)";
            break;
        default:
            desc = RtFmtMsg("UNKNOWN(%d)", static_cast<int32_t>(type));
            break;
    }
    return desc;
}

static inline std::string StreamTypeToString(const uint32_t streamType)
{
    std::string desc;
    switch (streamType) {
        case RT_NORMAL_STREAM:
            desc = "NORMAL_STREAM(0)";
            break;
        case RT_HUGE_STREAM:
            desc = "HUGE_STREAM(1)";
            break;
        default:
            desc = RtFmtMsg("UNKNOWN(%u)", streamType);
            break;
    }
    return desc;
}

std::string MemInfoTypeToString(const rtMemInfoType_t memInfoType);

const char_t* DrvMemHandleTypeToString(const rtDrvMemHandleType type);
std::string DrvMemSideToName(const drv_mem_side side);
std::string DrvMemPageTypeToName(const drv_mem_pg_type pageType);
std::string DrvMemTypeToName(const drv_mem_type memType);
const char_t* MemSharedHandleTypeToString(const rtMemSharedHandleType type);
std::string ManagedMemLocationTypeToString(const rtMemManagedLocationType type);
const char_t* MallocAttrToString(const rtMallocAttr attr);
std::string HostMemMallocPolicyToString(const rtHostMemMallocPolicy policy);
const char_t* FloatOverflowModeToString(const rtFloatOverflowMode_t mode);
std::string MemLocationTypeToString(const rtMemLocationType type);
std::string CmoOpCodeToString(const rtCmoOpCode_t opCode);
std::string LimitTypeToString(const rtLimitType_t type);

static inline std::string SwitchDataTypeToString(const rtSwitchDataType_t dataType)
{
    std::string desc;
    switch (dataType) {
        case RT_SWITCH_INT32:
            desc = "SWITCH_INT32(0)";
            break;
        case RT_SWITCH_INT64:
            desc = "SWITCH_INT64(1)";
            break;
        default:
            desc = RtFmtMsg("UNKNOWN(%d)", static_cast<int32_t>(dataType));
            break;
    }
    return desc;
}

static inline std::string RandomNumDataTypeToString(const rtRandomNumDataType dataType)
{
    std::string desc;
    switch (dataType) {
        case RT_RANDOM_NUM_DATATYPE_INT32:
            desc = "RANDOM_NUM_DATATYPE_INT32(0)";
            break;
        case RT_RANDOM_NUM_DATATYPE_INT64:
            desc = "RANDOM_NUM_DATATYPE_INT64(1)";
            break;
        case RT_RANDOM_NUM_DATATYPE_UINT32:
            desc = "RANDOM_NUM_DATATYPE_UINT32(2)";
            break;
        case RT_RANDOM_NUM_DATATYPE_UINT64:
            desc = "RANDOM_NUM_DATATYPE_UINT64(3)";
            break;
        case RT_RANDOM_NUM_DATATYPE_BF16:
            desc = "RANDOM_NUM_DATATYPE_BF16(4)";
            break;
        case RT_RANDOM_NUM_DATATYPE_FP16:
            desc = "RANDOM_NUM_DATATYPE_FP16(5)";
            break;
        case RT_RANDOM_NUM_DATATYPE_FP32:
            desc = "RANDOM_NUM_DATATYPE_FP32(6)";
            break;
        case RT_RANDOM_NUM_DATATYPE_MAX:
            desc = "RANDOM_NUM_DATATYPE_MAX(7)";
            break;
        default:
            desc = RtFmtMsg("UNKNOWN(%d)", static_cast<int32_t>(dataType));
            break;
    }
    return desc;
}

static inline std::string RandomNumFuncTypeToString(const rtRandomNumFuncType funcType)
{
    std::string desc;
    switch (funcType) {
        case RT_RANDOM_NUM_FUNC_TYPE_DROPOUT_BITMASK:
            desc = "RANDOM_NUM_FUNC_TYPE_DROPOUT_BITMASK(0)";
            break;
        case RT_RANDOM_NUM_FUNC_TYPE_UNIFORM_DIS:
            desc = "RANDOM_NUM_FUNC_TYPE_UNIFORM_DIS(1)";
            break;
        case RT_RANDOM_NUM_FUNC_TYPE_NORMAL_DIS:
            desc = "RANDOM_NUM_FUNC_TYPE_NORMAL_DIS(2)";
            break;
        case RT_RANDOM_NUM_FUNC_TYPE_TRUNCATED_NORMAL_DIS:
            desc = "RANDOM_NUM_FUNC_TYPE_TRUNCATED_NORMAL_DIS(3)";
            break;
        case RT_RANDOM_NUM_FUNC_TYPE_MAX:
            desc = "RANDOM_NUM_FUNC_TYPE_MAX(4)";
            break;
        default:
            desc = RtFmtMsg("UNKNOWN(%d)", static_cast<int32_t>(funcType));
            break;
    }
    return desc;
}

std::string SysParamOptToString(const rtSysParamOpt option);
const char_t* DevResLimitTypeToString(const rtDevResLimitType_t type);
std::string ConditionToString(const rtCondition_t condition);
std::string KernelAttrTypeToString(const rtKernelAttrType type);
std::string KernelFuncTypeToString(const uint32_t funcType);
std::string KernelMixTypeToString(const uint8_t mixType);
std::string LaunchKernelAttrIdToString(const rtLaunchKernelAttrId id);

const char_t* DevAttrToString(const rtDevAttr attr);
std::string HacTypeToString(const rtHacType type);
std::string MemPoolAttrToString(const rtMemPoolAttr attr);
std::string DeviceStatusToString(const rtDeviceStatus status);

class ErrMsgNamedValue {
public:
    constexpr ErrMsgNamedValue(const uint64_t itemValue, const char* const itemName, const bool hex = false)
        : value_(itemValue), name_(itemName), useHex_(hex)
    {}

    uint64_t GetValue() const { return value_; }

    const char* GetName() const { return name_; }

    bool IsHex() const { return useHex_; }

private:
    const uint64_t value_;
    const char* const name_;
    const bool useHex_;
};

std::string NamedValueDescription(const ErrMsgNamedValue& item);
std::string EnumValueDescription(const int64_t value, const std::initializer_list<ErrMsgNamedValue> names);
std::string KernelTypeToString(const int64_t value);
std::string DeviceFlagToString(const uint64_t value);
std::string MemInfoQueryTypeToString(const uint32_t value);
std::string GeneralCtrlValueToString(const uint32_t value);
std::string FloatOverflowValueToString(const uint32_t value);
std::string ContextFlagToString(const uint64_t value);
std::string StreamDestroyFlagToString(const uint64_t value);
std::string ModelStreamFlagToString(const int64_t value);
std::string DqsSchedTypeToString(const int64_t value);
std::string CoreTypeToString(const int64_t value);
std::string ShapeFlagToString(const int64_t value);
std::string SchedModeToString(const int64_t value);
std::string ModuleTypeToString(const int64_t value);
std::string IpcMemAttrTypeToString(const int64_t value);
std::string MemRangeHandleTypeToString(const uint32_t value);
std::string IpcMemAttrToString(const uint64_t value);
std::string ModelAttrToString(const int64_t value);
std::string ModelSchedModeToString(const int64_t value);
std::string ModelExecutorToString(const int64_t value);
std::string AclEventWaitFlagToString(const uint32_t value);
std::string AclEventRecordFlagToString(const uint32_t value);
std::string RtEventRecordFlagToString(const uint32_t value);
std::string NotifyExportFlagToString(const int64_t value);
std::string MemoryPolicyToString(const uint64_t value);
std::string BinaryMetaTypeToString(const int64_t value);
std::string StackTypeToString(const int64_t value);
std::string EschedEventIdToString(const int32_t eventId);

} // namespace runtime
} // namespace cce

#endif // CCE_RUNTIME_ENUM_DESC_HPP
