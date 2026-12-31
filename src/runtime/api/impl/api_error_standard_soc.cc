/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "api_error.hpp"
#include <cstring>
#include "securec.h"
#include "device_properties.h"
#include <string>
#include <unordered_set>
#include "notify_enum_desc.hpp"
#include "cond_enum_desc.hpp"
#include "device_enum_desc.hpp"
#include "capture_model_enum_desc.hpp"
#include "enum_desc.hpp"
#include "osal.hpp"
#include "program.hpp"
#include "stream.hpp"
#include "event.hpp"
#include "elf.hpp"
#include "runtime/kernel.h"
#include "runtime/rts/rts_stream.h"
#include "error_message_manage.hpp"
#include "memcpy_c.hpp"
#include "capture_model_utils.hpp"
#include "npu_driver.hpp"
#include "utils.h"

namespace cce {
namespace runtime {
rtError_t ApiErrorDecorator::MemWriteTimestamp(
    void* const memPtr, const uint32_t memSize, void* const counterPtr, Stream* const stm, const uint32_t flag)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(memPtr, RT_ERROR_INVALID_VALUE, "Writing a device timestamp and count");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        counterPtr, RT_ERROR_INVALID_VALUE, "Writing a device timestamp and count");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        (memSize < 16U), RT_ERROR_INVALID_VALUE, "Writing a device timestamp and count", memSize, ">= 16");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        (flag != 0U), RT_ERROR_INVALID_VALUE, "Writing a device timestamp and count", flag, "0");
    Stream* const curStm = Runtime::Instance()->GetCurStream(stm);
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(curStm, RT_ERROR_INVALID_VALUE, "Writing a device timestamp and count");
    const Device* const device = curStm->Device_();
    const auto& config = device->GetDevProperties().syscntConfig;
    COND_RETURN_AND_MSG_OUTER(
        config.ticksPerUs == 0U, RT_ERROR_FEATURE_NOT_SUPPORT, ErrorCode::EE1006,
        "Writing a device timestamp and count", "Timestamp register mapping",
        RtFmtMsg(
            "SYSCNT frequency is not configured, device_id=%u, ticks_per_us=%u (expected > 0)", device->Id_(),
            config.ticksPerUs));
    return impl_->MemWriteTimestamp(memPtr, memSize, counterPtr, curStm, flag);
}

rtError_t ApiErrorDecorator::DevMalloc(
    void** const devPtr, const uint64_t size, const rtMemType_t type, const uint16_t moduleId)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(devPtr, RT_ERROR_INVALID_VALUE, "Allocating device memory");

    const uint16_t moduleIdCov = (moduleId > DEFAULT_MODULEID) ? static_cast<uint16_t>(APP) : moduleId;
    const rtError_t error = impl_->DevMalloc(devPtr, size, type, moduleIdCov);
    RT_LOG(
        RT_LOG_INFO,
        "device malloc, size=%" PRIu64 "(bytes), type=%d, moduleId=%hu, start ptr=0x%llx, "
        "end ptr=0x%llx",
        size, type, moduleId, RtPtrToValue(*devPtr), (RtPtrToValue(*devPtr) + size));
    return error;
}

rtError_t ApiErrorDecorator::DevMallocCached(
    void** const devPtr, const uint64_t size, const rtMemType_t type, const uint16_t moduleId)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        devPtr, RT_ERROR_INVALID_VALUE, "Allocating device memory with the cache attribute");
    ZERO_RETURN_AND_MSG_OUTER_WITH_FUNC_DESC(size, "Allocating device memory with the cache attribute");
    const uint16_t moduleIdCov = (moduleId > DEFAULT_MODULEID) ? static_cast<uint16_t>(APP) : moduleId;
    const rtError_t error = impl_->DevMallocCached(devPtr, size, type, moduleIdCov);
    ERROR_RETURN(error, "Device malloc cached failed, size=%" PRIu64 "(bytes), type=%u.", size, type);
    RT_LOG(RT_LOG_INFO, "dev cached memory alloc success, size=%" PRIu64 " bytes, type=%u.", size, type);
    return error;
}

rtError_t ApiErrorDecorator::PtrGetAttributes(const void* const ptr, rtPtrAttributes_t* const attributes)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(attributes, RT_ERROR_INVALID_VALUE, "Obtaining memory attributes");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(ptr, RT_ERROR_INVALID_VALUE, "Obtaining memory attributes");

    const rtError_t error = impl_->PtrGetAttributes(ptr, attributes);
    ERROR_RETURN(error, "Get pointer attributes failed");
    RT_LOG(
        RT_LOG_DEBUG, "get memory attribute locationType=%s.",
        MemLocationTypeToString(attributes->location.type).c_str());
    return RT_ERROR_NONE;
}

rtError_t ApiErrorDecorator::FlushCache(const uint64_t base, const size_t len)
{
    const rtError_t error = impl_->FlushCache(base, len);
    ERROR_RETURN(error, "Flush cache failed, base=%" PRIu64 "(bytes), len=%zu(bytes)", base, len);
    return error;
}

rtError_t ApiErrorDecorator::InvalidCache(const uint64_t base, const size_t len)
{
    const rtError_t error = impl_->InvalidCache(base, len);
    ERROR_RETURN(error, "Invalidate cache failed, base=%" PRIu64 "(bytes), len=%zu(bytes).", base, len);
    return error;
}

rtError_t ApiErrorDecorator::DirectNotifyRecord(Notify* const notify)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        notify, RT_ERROR_INVALID_VALUE, "Recording a notify directly from the host");
    return impl_->DirectNotifyRecord(notify);
}

rtError_t ApiErrorDecorator::MemRegisterUbSegment(void* const addr, const size_t size)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(addr, RT_ERROR_INVALID_VALUE, "Registering a UB memory segment");
    ZERO_RETURN_AND_MSG_OUTER_WITH_FUNC_DESC(size, "Registering a UB memory segment");
    const rtError_t error = impl_->MemRegisterUbSegment(addr, size);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, error);
    ERROR_RETURN(error, "Register UB memory segment failed, addr=%p, size=%zu.", addr, size);
    return error;
}

rtError_t ApiErrorDecorator::DeviceSetSuspendConfig(const int32_t deviceId, const rtDeviceSuspendConfig* const config)
{
    Runtime* rt = Runtime::Instance();
    COND_RETURN_AND_MSG_OUTER(
        !IS_SUPPORT_CHIP_FEATURE(rt->GetChipType(), RtOptionalFeatureType::RT_FEATURE_TASK_FUSION) ||
            !IS_SUPPORT_CHIP_FEATURE(rt->GetChipType(), RtOptionalFeatureType::RT_FEATURE_DEVICE_CTRL_SQ),
        RT_ERROR_FEATURE_NOT_SUPPORT, ErrorCode::EE1005, "configuring device execution suspension and resumption");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        config, RT_ERROR_INVALID_VALUE, "Configuring device execution suspension and resumption");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        (config->mode != RT_DEVICE_SUSPEND_MODE_DISABLE) && (config->mode != RT_DEVICE_SUSPEND_MODE_DEVICE),
        RT_ERROR_INVALID_VALUE, "Configuring device execution suspension and resumption",
        RtFmtMsg("UNKNOWN(%d)", static_cast<int32_t>(config->mode)), "config->mode",
        "RT_DEVICE_SUSPEND_MODE_DISABLE(0) or RT_DEVICE_SUSPEND_MODE_DEVICE(1)");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        config->mode == RT_DEVICE_SUSPEND_MODE_DEVICE && config->taskInterval > MAX_DEVICE_SUSPEND_TASK_INTERVAL,
        RT_ERROR_INVALID_VALUE, "Configuring device execution suspension and resumption", config->taskInterval,
        RtFmtMsg("[0, %u]", MAX_DEVICE_SUSPEND_TASK_INTERVAL));
    constexpr size_t reservedCount = sizeof(config->reserved) / sizeof(config->reserved[0]);
    for (size_t i = 0U; i < reservedCount; ++i) {
        COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
            config->reserved[i] != 0U, RT_ERROR_INVALID_VALUE, "Configuring device execution suspension and resumption",
            config->reserved[i], RtFmtMsg("config->reserved[%zu]", i), "0");
    }
    uint32_t realDevId = 0U;
    rtError_t error = rt->ChgUserDevIdToDeviceId(static_cast<uint32_t>(deviceId), &realDevId);
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Failed to convert the user device ID %u to driver device ID.", deviceId);
    error = rt->CheckDeviceIdIsValid(static_cast<int32_t>(realDevId));
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "drv devId is invalid, devId=%u, drv devId=%u, retCode=%#x", deviceId, realDevId,
        static_cast<uint32_t>(error));
    return impl_->DeviceSetSuspendConfig(static_cast<int32_t>(realDevId), config);
}

rtError_t ApiErrorDecorator::DeviceGetSuspendConfig(const int32_t deviceId, rtDeviceSuspendConfig* const config)
{
    Runtime* rt = Runtime::Instance();
    COND_RETURN_AND_MSG_OUTER(
        !IS_SUPPORT_CHIP_FEATURE(rt->GetChipType(), RtOptionalFeatureType::RT_FEATURE_TASK_FUSION) ||
            !IS_SUPPORT_CHIP_FEATURE(rt->GetChipType(), RtOptionalFeatureType::RT_FEATURE_DEVICE_CTRL_SQ),
        RT_ERROR_FEATURE_NOT_SUPPORT, ErrorCode::EE1005, "querying the device suspend/resume configuration");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        config, RT_ERROR_INVALID_VALUE, "Querying the device suspend/resume configuration");
    uint32_t realDevId = 0U;
    rtError_t error = rt->ChgUserDevIdToDeviceId(static_cast<uint32_t>(deviceId), &realDevId);
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Failed to convert the user device ID %u to driver device ID.", deviceId);
    error = rt->CheckDeviceIdIsValid(static_cast<int32_t>(realDevId));
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "drv devId is invalid, devId=%u, drv devId=%u, retCode=%#x", deviceId, realDevId,
        static_cast<uint32_t>(error));
    return impl_->DeviceGetSuspendConfig(static_cast<int32_t>(realDevId), config);
}

rtError_t ApiErrorDecorator::DeviceSuspendExecution(const int32_t deviceId, const uint32_t flag)
{
    Runtime* rt = Runtime::Instance();
    COND_RETURN_AND_MSG_OUTER(
        !IS_SUPPORT_CHIP_FEATURE(rt->GetChipType(), RtOptionalFeatureType::RT_FEATURE_TASK_FUSION) ||
            !IS_SUPPORT_CHIP_FEATURE(rt->GetChipType(), RtOptionalFeatureType::RT_FEATURE_DEVICE_CTRL_SQ),
        RT_ERROR_FEATURE_NOT_SUPPORT, ErrorCode::EE1005, "suspending device execution");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        flag != 0U, RT_ERROR_INVALID_VALUE, "Suspending device execution", flag, "0");
    uint32_t realDevId = 0U;
    rtError_t error = rt->ChgUserDevIdToDeviceId(static_cast<uint32_t>(deviceId), &realDevId);
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Failed to convert the user device ID %u to driver device ID.", deviceId);
    error = rt->CheckDeviceIdIsValid(static_cast<int32_t>(realDevId));
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "drv devId is invalid, devId=%u, drv devId=%u, retCode=%#x", deviceId, realDevId,
        static_cast<uint32_t>(error));
    return impl_->DeviceSuspendExecution(static_cast<int32_t>(realDevId), flag);
}

rtError_t ApiErrorDecorator::DeviceResumeExecution(const int32_t deviceId, const uint32_t flag)
{
    Runtime* rt = Runtime::Instance();
    COND_RETURN_AND_MSG_OUTER(
        !IS_SUPPORT_CHIP_FEATURE(rt->GetChipType(), RtOptionalFeatureType::RT_FEATURE_TASK_FUSION) ||
            !IS_SUPPORT_CHIP_FEATURE(rt->GetChipType(), RtOptionalFeatureType::RT_FEATURE_DEVICE_CTRL_SQ),
        RT_ERROR_FEATURE_NOT_SUPPORT, ErrorCode::EE1005, "resuming device execution");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        flag != 0U, RT_ERROR_INVALID_VALUE, "Resuming device execution", flag, "0");
    uint32_t realDevId = 0U;
    rtError_t error = rt->ChgUserDevIdToDeviceId(static_cast<uint32_t>(deviceId), &realDevId);
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Failed to convert the user device ID %u to driver device ID.", deviceId);
    error = rt->CheckDeviceIdIsValid(static_cast<int32_t>(realDevId));
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "drv devId is invalid, devId=%u, drv devId=%u, retCode=%#x", deviceId, realDevId,
        static_cast<uint32_t>(error));
    return impl_->DeviceResumeExecution(static_cast<int32_t>(realDevId), flag);
}

constexpr uint32_t TASK_ABORT_TIMEOUT_MAX = (36 * 60 * 1000U); // 36min
constexpr uint32_t LAUNCH_BLOCKING_UNSUPPORTED_STREAM_FLAGS =
    RT_STREAM_PERSISTENT | RT_STREAM_AICPU | RT_STREAM_FORBIDDEN_DEFAULT | RT_STREAM_CP_PROCESS_USE;
static std::string g_fusionSubTypeStr[RT_FUSION_END] = {"HCOM", "AICPU", "AIC", "CCU"};
static std::unordered_set<std::string> g_fusionAllowedList{"HCOMAIC", "AICPUAIC", "CCUAIC", "CCU"};

// isDim3Form selects the field-name form printed in messages: gridDim.x (launch) vs gridDimX (Set)
rtError_t CheckSimtDims(const rtDim3& gridDim, const rtDim3& blockDim, const bool isDim3Form)
{
    COND_RETURN_AND_MSG_OUTER(
        (gridDim.x == 0U) || (gridDim.x > RT_SIMT_MAX_GRID_DIM_X_DEFAULT), RT_ERROR_INVALID_VALUE, ErrorCode::EE1017,
        "Checking SIMT parameters", (isDim3Form ? "gridDim.x" : "gridDimX"),
        RtFmtMsg("Value must be in [1, %u], actual value=%u", RT_SIMT_MAX_GRID_DIM_X_DEFAULT, gridDim.x));

    COND_RETURN_AND_MSG_OUTER(
        (gridDim.y == 0U) || (gridDim.y > RT_SIMT_MAX_GRID_DIM_DEFAULT), RT_ERROR_INVALID_VALUE, ErrorCode::EE1017,
        "Checking SIMT parameters", (isDim3Form ? "gridDim.y" : "gridDimY"),
        RtFmtMsg("Value must be in [1, %u], actual value=%u", RT_SIMT_MAX_GRID_DIM_DEFAULT, gridDim.y));

    COND_RETURN_AND_MSG_OUTER(
        (gridDim.z == 0U) || (gridDim.z > RT_SIMT_MAX_GRID_DIM_DEFAULT), RT_ERROR_INVALID_VALUE, ErrorCode::EE1017,
        "Checking SIMT parameters", (isDim3Form ? "gridDim.z" : "gridDimZ"),
        RtFmtMsg("Value must be in [1, %u], actual value=%u", RT_SIMT_MAX_GRID_DIM_DEFAULT, gridDim.z));

    COND_RETURN_AND_MSG_OUTER(
        (blockDim.x == 0U) || (blockDim.x > RT_SIMT_MAX_BLOCK_DIM_DEFAULT), RT_ERROR_INVALID_VALUE, ErrorCode::EE1017,
        "Checking SIMT parameters", (isDim3Form ? "blockDim.x" : "blockDimX"),
        RtFmtMsg("Value must be in [1, %u], actual value=%u", RT_SIMT_MAX_BLOCK_DIM_DEFAULT, blockDim.x));

    COND_RETURN_AND_MSG_OUTER(
        (blockDim.y == 0U) || (blockDim.y > RT_SIMT_MAX_BLOCK_DIM_DEFAULT), RT_ERROR_INVALID_VALUE, ErrorCode::EE1017,
        "Checking SIMT parameters", (isDim3Form ? "blockDim.y" : "blockDimY"),
        RtFmtMsg("Value must be in [1, %u], actual value=%u", RT_SIMT_MAX_BLOCK_DIM_DEFAULT, blockDim.y));

    COND_RETURN_AND_MSG_OUTER(
        (blockDim.z == 0U) || (blockDim.z > RT_SIMT_MAX_BLOCK_DIM_DEFAULT), RT_ERROR_INVALID_VALUE, ErrorCode::EE1017,
        "Checking SIMT parameters", (isDim3Form ? "blockDim.z" : "blockDimZ"),
        RtFmtMsg("Value must be in [1, %u], actual value=%u", RT_SIMT_MAX_BLOCK_DIM_DEFAULT, blockDim.z));

    const uint64_t threadsPerBlock =
        static_cast<uint64_t>(blockDim.x) * static_cast<uint64_t>(blockDim.y) * static_cast<uint64_t>(blockDim.z);
    COND_RETURN_AND_MSG_OUTER(
        threadsPerBlock > RT_SIMT_MAX_THREADS_PER_BLOCK_DEFAULT, RT_ERROR_INVALID_VALUE, ErrorCode::EE1017,
        "Checking SIMT parameters",
        (isDim3Form ? "blockDim.x * blockDim.y * blockDim.z" : "blockDimX * blockDimY * blockDimZ"),
        RtFmtMsg(
            "Product must not exceed %u, actual product=%" PRIu64 ", blockDim=[%u,%u,%u]",
            RT_SIMT_MAX_THREADS_PER_BLOCK_DEFAULT, threadsPerBlock, blockDim.x, blockDim.y, blockDim.z));

    return RT_ERROR_NONE;
}

rtError_t ValidateStreamLaunchBlockingSet(const Stream* const stream, const uint32_t launchBlockingMode)
{
    const rtChipType_t chipType = Runtime::Instance()->GetChipType();
    if (!IS_SUPPORT_CHIP_FEATURE(chipType, RtOptionalFeatureType::RT_FEATURE_LAUNCH_BLOCKING)) {
        RT_LOG(RT_LOG_WARNING, "chip type(%d) does not support.", static_cast<int32_t>(chipType));
        return RT_ERROR_FEATURE_NOT_SUPPORT;
    }
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        launchBlockingMode > RT_STREAM_LAUNCH_BLOCKING_MODE_BLOCKING, RT_ERROR_INVALID_VALUE,
        "Setting the stream launch blocking mode", RtFmtMsg("UNKNOWN(%u)", launchBlockingMode), "launchBlockingMode",
        "[0, 3)");
    if (stream != nullptr) {
        COND_RETURN_AND_MSG_OUTER(
            stream->GetBindFlag() || ((stream->Flags() & LAUNCH_BLOCKING_UNSUPPORTED_STREAM_FLAGS) != 0U),
            RT_ERROR_FEATURE_NOT_SUPPORT, ErrorCode::EE1016, "Setting the stream launch blocking mode",
            RtFmtMsg(
                "Stream (stream_id=%d) does not support launch blocking control because it is a bound stream or has "
                "one of the following flags set: RT_STREAM_PERSISTENT(%#x), RT_STREAM_AICPU(%#x), "
                "RT_STREAM_FORBIDDEN_DEFAULT(%#x), or RT_STREAM_CP_PROCESS_USE(%#x)",
                stream->Id_(), static_cast<uint32_t>(RT_STREAM_PERSISTENT), static_cast<uint32_t>(RT_STREAM_AICPU),
                static_cast<uint32_t>(RT_STREAM_FORBIDDEN_DEFAULT), static_cast<uint32_t>(RT_STREAM_CP_PROCESS_USE)));
        COND_RETURN_AND_MSG_OUTER(
            stream->IsCapturing(), RT_ERROR_STREAM_CAPTURED, ErrorCode::EE1016,
            "Setting the stream launch blocking mode",
            RtFmtMsg("Stream (stream_id=%d) during the capture stage is not supported", stream->Id_()));
    }
    return RT_ERROR_NONE;
}

rtError_t ValidateStreamLaunchBlockingGet(const Stream* const stream)
{
    const rtChipType_t chipType = Runtime::Instance()->GetChipType();
    if (!IS_SUPPORT_CHIP_FEATURE(chipType, RtOptionalFeatureType::RT_FEATURE_LAUNCH_BLOCKING)) {
        RT_LOG(RT_LOG_WARNING, "chip type(%d) does not support.", static_cast<int32_t>(chipType));
        return RT_ERROR_FEATURE_NOT_SUPPORT;
    }
    if (stream != nullptr) {
        COND_RETURN_AND_MSG_OUTER(
            stream->GetBindFlag() || ((stream->Flags() & LAUNCH_BLOCKING_UNSUPPORTED_STREAM_FLAGS) != 0U),
            RT_ERROR_FEATURE_NOT_SUPPORT, ErrorCode::EE1016, "Obtaining the stream launch blocking mode",
            RtFmtMsg(
                "Stream (stream_id=%d) does not support launch blocking control because it is a bound stream or has "
                "one of the following flags set: RT_STREAM_PERSISTENT(%#x), RT_STREAM_AICPU(%#x), "
                "RT_STREAM_FORBIDDEN_DEFAULT(%#x), or RT_STREAM_CP_PROCESS_USE(%#x)",
                stream->Id_(), static_cast<uint32_t>(RT_STREAM_PERSISTENT), static_cast<uint32_t>(RT_STREAM_AICPU),
                static_cast<uint32_t>(RT_STREAM_FORBIDDEN_DEFAULT), static_cast<uint32_t>(RT_STREAM_CP_PROCESS_USE)));
        COND_RETURN_AND_MSG_OUTER(
            stream->IsCapturing(), RT_ERROR_STREAM_CAPTURED, ErrorCode::EE1016,
            "Obtaining the stream launch blocking mode",
            RtFmtMsg("Stream (stream_id=%d) during the capture stage is not supported", stream->Id_()));
    }
    return RT_ERROR_NONE;
}

rtError_t ApiErrorDecorator::NonBlockingLaunchBegin(Stream* const stream, const uint64_t flag)
{
    const rtChipType_t chipType = Runtime::Instance()->GetChipType();
    if (!IS_SUPPORT_CHIP_FEATURE(chipType, RtOptionalFeatureType::RT_FEATURE_LAUNCH_BLOCKING)) {
        RT_LOG(RT_LOG_WARNING, "chip type(%d) does not support.", static_cast<int32_t>(chipType));
        return RT_ERROR_FEATURE_NOT_SUPPORT;
    }
    Stream* const targetStm = Runtime::Instance()->GetCurStream(stream);
    NULL_PTR_RETURN(targetStm, RT_ERROR_INVALID_VALUE);
    COND_RETURN_AND_MSG_OUTER(
        targetStm->GetBindFlag() || ((targetStm->Flags() & LAUNCH_BLOCKING_UNSUPPORTED_STREAM_FLAGS) != 0U),
        RT_ERROR_FEATURE_NOT_SUPPORT, ErrorCode::EE1016, "Starting a non-blocking launch section",
        RtFmtMsg(
            "Stream (stream_id=%d) does not support launch blocking control because it is a bound stream or has one "
            "of the following flags set: RT_STREAM_PERSISTENT(%#x), RT_STREAM_AICPU(%#x), "
            "RT_STREAM_FORBIDDEN_DEFAULT(%#x), or RT_STREAM_CP_PROCESS_USE(%#x)",
            targetStm->Id_(), static_cast<uint32_t>(RT_STREAM_PERSISTENT), static_cast<uint32_t>(RT_STREAM_AICPU),
            static_cast<uint32_t>(RT_STREAM_FORBIDDEN_DEFAULT), static_cast<uint32_t>(RT_STREAM_CP_PROCESS_USE)));
    COND_RETURN_AND_MSG_OUTER(
        targetStm->IsCapturing(), RT_ERROR_STREAM_CAPTURED, ErrorCode::EE1016, "Starting a non-blocking launch section",
        RtFmtMsg("Stream (stream_id=%d) during the capture stage is not supported", targetStm->Id_()));
    return impl_->NonBlockingLaunchBegin(targetStm, flag);
}

rtError_t ApiErrorDecorator::NonBlockingLaunchEnd(Stream* const stream, const uint64_t flag)
{
    const rtChipType_t chipType = Runtime::Instance()->GetChipType();
    if (!IS_SUPPORT_CHIP_FEATURE(chipType, RtOptionalFeatureType::RT_FEATURE_LAUNCH_BLOCKING)) {
        RT_LOG(RT_LOG_WARNING, "chip type(%d) does not support.", static_cast<int32_t>(chipType));
        return RT_ERROR_FEATURE_NOT_SUPPORT;
    }
    Stream* const targetStm = Runtime::Instance()->GetCurStream(stream);
    NULL_PTR_RETURN(targetStm, RT_ERROR_INVALID_VALUE);
    COND_RETURN_AND_MSG_OUTER(
        targetStm->GetBindFlag() || ((targetStm->Flags() & LAUNCH_BLOCKING_UNSUPPORTED_STREAM_FLAGS) != 0U),
        RT_ERROR_FEATURE_NOT_SUPPORT, ErrorCode::EE1016, "Ending a non-blocking launch section",
        RtFmtMsg(
            "Stream (stream_id=%d) does not support launch blocking control because it is a bound stream or has one "
            "of the following flags set: RT_STREAM_PERSISTENT(%#x), RT_STREAM_AICPU(%#x), "
            "RT_STREAM_FORBIDDEN_DEFAULT(%#x), or RT_STREAM_CP_PROCESS_USE(%#x)",
            targetStm->Id_(), static_cast<uint32_t>(RT_STREAM_PERSISTENT), static_cast<uint32_t>(RT_STREAM_AICPU),
            static_cast<uint32_t>(RT_STREAM_FORBIDDEN_DEFAULT), static_cast<uint32_t>(RT_STREAM_CP_PROCESS_USE)));
    COND_RETURN_AND_MSG_OUTER(
        targetStm->IsCapturing(), RT_ERROR_STREAM_CAPTURED, ErrorCode::EE1016, "Ending a non-blocking launch section",
        RtFmtMsg("Stream (stream_id=%d) during the capture stage is not supported", targetStm->Id_()));
    return impl_->NonBlockingLaunchEnd(targetStm, flag);
}

rtError_t ApiErrorDecorator::WriteValuePtr(void* const writeValueInfo, Stream* const stm, void* const pointedAddr)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        writeValueInfo, RT_ERROR_INVALID_VALUE, "Writing data to the specified memory");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        pointedAddr, RT_ERROR_INVALID_VALUE, "Writing data to the specified memory");
    return impl_->WriteValuePtr(writeValueInfo, stm, pointedAddr);
}

rtError_t ApiErrorDecorator::CntNotifyCreate(const int32_t deviceId, CountNotify** const cntNotify, const uint32_t flag)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(cntNotify, RT_ERROR_INVALID_VALUE, "CntNotify creation");
    int32_t realDeviceId;
    const rtError_t error = Runtime::Instance()->ChgUserDevIdToDeviceId(
        static_cast<uint32_t>(deviceId), RtPtrToPtr<uint32_t*>(&realDeviceId));
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Failed to convert the user device ID %d to driver device ID.", deviceId);
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        !((flag == RT_NOTIFY_FLAG_DEFAULT) || (flag == RT_NOTIFY_FLAG_DOWNLOAD_TO_DEV)), RT_ERROR_INVALID_VALUE,
        "CntNotify creation", NotifyFlagToString(flag), "flag",
        "RT_NOTIFY_FLAG_DEFAULT(0) or RT_NOTIFY_FLAG_DOWNLOAD_TO_DEV(1)");
    return impl_->CntNotifyCreate(realDeviceId, cntNotify, flag);
}

rtError_t ApiErrorDecorator::CntNotifyDestroy(CountNotify* const inCntNotify)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(inCntNotify, RT_ERROR_INVALID_VALUE, "CntNotify destruction");
    return impl_->CntNotifyDestroy(inCntNotify);
}

rtError_t ApiErrorDecorator::CntNotifyRecord(
    CountNotify* const inCntNotify, Stream* const stm, const rtCntNtyRecordInfo_t* const info)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(inCntNotify, RT_ERROR_INVALID_VALUE, "CntNotify recording");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(info, RT_ERROR_INVALID_VALUE, "CntNotify recording");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        ((static_cast<uint32_t>(info->mode) >= static_cast<uint32_t>(RECORD_MODE_MAX)) ||
         (info->mode == RECORD_INVALID_MODE)),
        RT_ERROR_INVALID_VALUE, "CntNotify recording", RecordModeToString(info->mode), "info->mode",
        "RECORD_STORE_MODE(0), RECORD_ADD_MODE(1), RECORD_WRITE_BIT_MODE(2) or RECORD_CLEAR_BIT_MODE(4)");
    const rtError_t error = impl_->CntNotifyRecord(inCntNotify, stm, info);
    ERROR_RETURN(error, "count notify record failed.");
    return error;
}

rtError_t ApiErrorDecorator::CntNotifyWaitWithTimeout(
    CountNotify* const inCntNotify, Stream* const stm, const rtCntNtyWaitInfo_t* const info)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(inCntNotify, RT_ERROR_INVALID_VALUE, "Waiting for CntNotify");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(info, RT_ERROR_INVALID_VALUE, "Waiting for CntNotify");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        (static_cast<uint32_t>(info->mode) >= static_cast<uint32_t>(WAIT_MODE_MAX)), RT_ERROR_INVALID_VALUE,
        "Waiting for CntNotify", WaitModeToString(info->mode), "info->mode",
        "[0, " + std::to_string(WAIT_MODE_MAX) + ")");
    const rtError_t error = impl_->CntNotifyWaitWithTimeout(inCntNotify, stm, info);
    ERROR_RETURN(error, "count notify wait failed.");
    return error;
}

rtError_t ApiErrorDecorator::CntNotifyReset(CountNotify* const inCntNotify, Stream* const stm)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(inCntNotify, RT_ERROR_INVALID_VALUE, "CntNotify reset");
    const rtError_t error = impl_->CntNotifyReset(inCntNotify, stm);
    ERROR_RETURN(error, "count notify reset failed.");
    return error;
}

rtError_t ApiErrorDecorator::GetCntNotifyAddress(
    CountNotify* const inCntNotify, uint64_t* const cntNotifyAddress, rtNotifyType_t const regType)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        inCntNotify, RT_ERROR_INVALID_VALUE, "Obtaining the on-device address of a CntNotify object");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        cntNotifyAddress, RT_ERROR_INVALID_VALUE, "Obtaining the on-device address of a CntNotify object");
    return impl_->GetCntNotifyAddress(inCntNotify, cntNotifyAddress, regType);
}

rtError_t ApiErrorDecorator::GetCntNotifyId(CountNotify* const inCntNotify, uint32_t* const notifyId)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        inCntNotify, RT_ERROR_INVALID_VALUE, "Obtaining the ID of a CntNotify object");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        notifyId, RT_ERROR_INVALID_VALUE, "Obtaining the ID of a CntNotify object");
    return impl_->GetCntNotifyId(inCntNotify, notifyId);
}

rtError_t ApiErrorDecorator::WriteValue(rtWriteValueInfo_t* const info, Stream* const stm)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(info, RT_ERROR_INVALID_VALUE, "Writing data to the specified memory");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        ((static_cast<uint32_t>(info->size) >= WRITE_VALUE_SIZE_TYPE_BUFF) ||
         (info->size == WRITE_VALUE_SIZE_TYPE_INVALID)),
        RT_ERROR_INVALID_VALUE, "Writing data to the specified memory", WriteValueSizeTypeToString(info->size),
        "info->size", "[1, " + std::to_string(WRITE_VALUE_SIZE_TYPE_BUFF) + ")");
    const uint64_t temp = 0ULL;
    const uint64_t info_size = static_cast<uint64_t>(info->size) - 1;
    COND_RETURN_AND_MSG_OUTER(
        static_cast<bool>((~(~temp << info_size)) & info->addr), RT_ERROR_INVALID_VALUE, ErrorCode::EE1011,
        "Writing data to the specified memory", std::to_string(info->addr), "info->addr",
        "Address is not aligned by size " + std::to_string(info->size));
    return impl_->WriteValue(info, stm);
}

rtError_t ApiErrorDecorator::CCULaunch(rtCcuTaskInfo_t* taskInfo, Stream* const stm)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(taskInfo, RT_ERROR_INVALID_VALUE, "CCU task delivery");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(taskInfo->args, RT_ERROR_INVALID_VALUE, "CCU task delivery");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        (taskInfo->instCnt == RT_CCU_INST_CNT_INVALID), RT_ERROR_INVALID_VALUE, "CCU task delivery", taskInfo->instCnt,
        "not equal to 0");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        (taskInfo->instStartId >= RT_CCU_INST_START_MAX), RT_ERROR_INVALID_VALUE, "CCU task delivery",
        taskInfo->instStartId, "[0, " + std::to_string(RT_CCU_INST_START_MAX) + ")");
    // 1 or 13 to sqe ccu size
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        (taskInfo->argSize != RT_CCU_SQE_ARGS_LEN) && (taskInfo->argSize != RT_CCU_SQE_ARGS_LEN_32B),
        RT_ERROR_INVALID_VALUE, "CCU task delivery", taskInfo->argSize,
        std::to_string(RT_CCU_SQE_ARGS_LEN) + " or " + std::to_string(RT_CCU_SQE_ARGS_LEN_32B));
    return impl_->CCULaunch(taskInfo, stm);
}

rtError_t ApiErrorDecorator::UbDevQueryInfo(rtUbDevQueryCmd cmd, void* devInfo)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(devInfo, RT_ERROR_INVALID_VALUE, "Obtaining UB device information");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        static_cast<uint32_t>(cmd) >= QUERY_TYPE_BUFF, RT_ERROR_INVALID_VALUE, "Obtaining UB device information",
        UbDevQueryCmdToString(cmd), "cmd", RtFmtMsg("[0, %u)", static_cast<uint32_t>(QUERY_TYPE_BUFF)));
    return impl_->UbDevQueryInfo(cmd, devInfo);
}

rtError_t ApiErrorDecorator::GetDevResAddress(const rtDevResInfo* const resInfo, rtDevResAddrInfo* const addrInfo)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        resInfo, RT_ERROR_INVALID_VALUE,
        "Obtaining the virtual address based on the device resource information mapping");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        addrInfo, RT_ERROR_INVALID_VALUE,
        "Obtaining the virtual address based on the device resource information mapping");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        addrInfo->len, RT_ERROR_INVALID_VALUE,
        "Obtaining the virtual address based on the device resource information mapping");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        addrInfo->resAddress, RT_ERROR_INVALID_VALUE,
        "Obtaining the virtual address based on the device resource information mapping");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        (resInfo->resType >= RT_RES_TYPE_MAX) || (resInfo->resType < 0), RT_ERROR_INVALID_VALUE,
        "Obtaining the virtual address based on the device resource information mapping",
        DevResTypeToString(resInfo->resType), "resInfo->resType",
        RtFmtMsg("[0, %u)", static_cast<uint32_t>(RT_RES_TYPE_MAX)));
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        (resInfo->procType >= RT_PROCESS_CPTYPE_MAX) || (resInfo->procType < 0), RT_ERROR_INVALID_VALUE,
        "Obtaining the virtual address based on the device resource information mapping",
        DevResProcTypeToString(resInfo->procType), "resInfo->procType",
        RtFmtMsg("[0, %u)", static_cast<uint32_t>(RT_PROCESS_CPTYPE_MAX)));
    return impl_->GetDevResAddress(resInfo, addrInfo);
}

rtError_t ApiErrorDecorator::ReleaseDevResAddress(rtDevResInfo* const resInfo)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        resInfo, RT_ERROR_INVALID_VALUE, "Unmapping the virtual address of the device");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        static_cast<uint32_t>(resInfo->resType) >= RT_RES_TYPE_MAX, RT_ERROR_INVALID_VALUE,
        "Unmapping the virtual address of the device", DevResTypeToString(resInfo->resType), "resInfo->resType",
        RtFmtMsg("[0, %u)", static_cast<uint32_t>(RT_RES_TYPE_MAX)));
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        static_cast<uint32_t>(resInfo->procType) >= RT_PROCESS_CPTYPE_MAX, RT_ERROR_INVALID_VALUE,
        "Unmapping the virtual address of the device", DevResProcTypeToString(resInfo->procType), "resInfo->procType",
        RtFmtMsg("[0, %u)", static_cast<uint32_t>(RT_PROCESS_CPTYPE_MAX)));
    return impl_->ReleaseDevResAddress(resInfo);
}

rtError_t ApiErrorDecorator::UbDbSend(rtUbDbInfo_t* const dbInfo, Stream* const stm)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(dbInfo, RT_ERROR_INVALID_VALUE, "Delivering a UB doorbell task");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        (dbInfo->dbNum != UB_DOORBELL_NUM_MIN) && (dbInfo->dbNum != UB_DOORBELL_NUM_MAX), RT_ERROR_INVALID_VALUE,
        "Delivering a UB doorbell task", dbInfo->dbNum, "1 or 2");
    if (dbInfo->dbNum == UB_DOORBELL_NUM_MAX) {
        COND_RETURN_AND_MSG_OUTER(
            (dbInfo->info[0].dieId == dbInfo->info[1].dieId) && (dbInfo->info[0].jettyId == dbInfo->info[1].jettyId) &&
                (dbInfo->info[0].functionId == dbInfo->info[1].functionId),
            RT_ERROR_INVALID_VALUE, ErrorCode::EE1017, "Delivering a UB doorbell task", "dbInfo->info[1]",
            RtFmtMsg(
                "An entry with the same functionId %u, dieId %u, and jettyId %u already exists in the SQE",
                dbInfo->info[1].functionId, dbInfo->info[1].dieId, dbInfo->info[1].jettyId));
    }
    return impl_->UbDbSend(dbInfo, stm);
}

rtError_t ApiErrorDecorator::UbDirectSend(rtUbWqeInfo_t* const wqeInfo, Stream* const stm)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(wqeInfo, RT_ERROR_INVALID_VALUE, "Delivering a UB Direct task");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(wqeInfo->wqe, RT_ERROR_INVALID_VALUE, "Delivering a UB Direct task");
    const int32_t wqeLen = wqeInfo->wqeSize == 0 ? UB_DIRECT_WQE_MIN_LEN : UB_DIRECT_WQE_MAX_LEN;
    COND_RETURN_AND_MSG_OUTER(
        static_cast<int32_t>(wqeInfo->wqePtrLen) != wqeLen, RT_ERROR_INVALID_VALUE, ErrorCode::EE1017,
        "Delivering a UB Direct task", "wqeInfo->wqePtrLen or wqeInfo->wqeSize",
        RtFmtMsg(
            "When wqeSize is %u, wqePtrLen must be %d bytes, but the supplied length is %u bytes", wqeInfo->wqeSize,
            wqeLen, wqeInfo->wqePtrLen));
    return impl_->UbDirectSend(wqeInfo, stm);
}

static rtError_t CheckArgsForFusionKernel(const rtFusionArgsEx_t* const argsInfo)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        argsInfo, RT_ERROR_INVALID_VALUE, "Checking the validity of fusion kernel startup parameters");
    ZERO_RETURN_AND_MSG_OUTER_WITH_FUNC_DESC(
        argsInfo->argsSize, "Checking the validity of fusion kernel startup parameters");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        argsInfo->args, RT_ERROR_INVALID_VALUE, "Checking the validity of fusion kernel startup parameters");
    const uint8_t aicpuTaskNum = argsInfo->aicpuNum;
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        aicpuTaskNum > FUSION_SUB_TASK_MAX_CPU_NUM, RT_ERROR_INVALID_VALUE,
        "Checking the validity of fusion kernel startup parameters", aicpuTaskNum,
        "[0, " + std::to_string(FUSION_SUB_TASK_MAX_CPU_NUM) + "]");
    if (argsInfo->isNoNeedH2DCopy == 0U) {
        if (argsInfo->aicpuNum > 0) {
            NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
                argsInfo->aicpuArgs, RT_ERROR_INVALID_VALUE,
                "Checking the validity of fusion kernel startup parameters");
            for (uint8_t i = 0U; i < argsInfo->aicpuNum; i++) {
                COND_RETURN_AND_MSG_OUTER(
                    argsInfo->aicpuArgs[i].soNameAddrOffset >= argsInfo->argsSize, RT_ERROR_INVALID_VALUE,
                    ErrorCode::EE1017, "Checking the validity of fusion kernel startup parameters",
                    RtFmtMsg("argsInfo->aicpuArgs[%hu].soNameAddrOffset or argsInfo->argsSize", i),
                    RtFmtMsg(
                        "Parameter argsInfo->aicpuArgs[%hu].soNameAddrOffset %u should be less than parameter "
                        "argsInfo->argsSize %u",
                        i, argsInfo->aicpuArgs[i].soNameAddrOffset, argsInfo->argsSize));
                COND_RETURN_AND_MSG_OUTER(
                    argsInfo->aicpuArgs[i].kernelNameAddrOffset >= argsInfo->argsSize, RT_ERROR_INVALID_VALUE,
                    ErrorCode::EE1017, "Checking the validity of fusion kernel startup parameters",
                    RtFmtMsg("argsInfo->aicpuArgs[%hu].kernelNameAddrOffset or argsInfo->argsSize", i),
                    RtFmtMsg(
                        "Parameter argsInfo->aicpuArgs[%hu].kernelNameAddrOffset %u should be less than parameter "
                        "argsInfo->argsSize %u",
                        i, argsInfo->aicpuArgs[i].kernelNameAddrOffset, argsInfo->argsSize));
            }
        }
        if (argsInfo->hostInputInfoNum != 0U) {
            NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
                argsInfo->hostInputInfoPtr, RT_ERROR_INVALID_VALUE,
                "Checking the validity of fusion kernel startup parameters");
            for (uint16_t i = 0U; i < argsInfo->hostInputInfoNum; i++) {
                COND_RETURN_AND_MSG_OUTER(
                    static_cast<uint64_t>(argsInfo->hostInputInfoPtr[i].addrOffset) + sizeof(uint64_t) >
                        argsInfo->argsSize,
                    RT_ERROR_INVALID_VALUE, ErrorCode::EE1017,
                    "Checking the validity of fusion kernel startup parameters",
                    RtFmtMsg("argsInfo->hostInputInfoPtr[%hu].addrOffset or argsInfo->argsSize", i),
                    RtFmtMsg(
                        "Parameter argsInfo->hostInputInfoPtr[%hu].addrOffset %u must leave %zu bytes within "
                        "argsInfo->argsSize %u",
                        i, argsInfo->hostInputInfoPtr[i].addrOffset, sizeof(uint64_t), argsInfo->argsSize));
                COND_RETURN_AND_MSG_OUTER(
                    argsInfo->hostInputInfoPtr[i].dataOffset >= argsInfo->argsSize, RT_ERROR_INVALID_VALUE,
                    ErrorCode::EE1017, "Checking the validity of fusion kernel startup parameters",
                    RtFmtMsg("argsInfo->hostInputInfoPtr[%hu].dataOffset or argsInfo->argsSize", i),
                    RtFmtMsg(
                        "Parameter argsInfo->hostInputInfoPtr[%hu].dataOffset %u should be less than parameter "
                        "argsInfo->argsSize %u",
                        i, argsInfo->hostInputInfoPtr[i].dataOffset, argsInfo->argsSize));
            }
        }
    }
    RT_LOG(
        RT_LOG_INFO, "aicpuTaskNum=%hhu, args=%#" PRIx64 ", argsSize=%u, isNoNeedH2DCopy=%hhu, hostInputInfoNum=%hu.",
        aicpuTaskNum, argsInfo->args, argsInfo->argsSize, argsInfo->isNoNeedH2DCopy, argsInfo->hostInputInfoNum);
    return RT_ERROR_NONE;
}

rtError_t ApiErrorDecorator::FusionLaunch(void* const fusionInfo, Stream* const stm, rtFusionArgsEx_t* argsInfo)
{
    Runtime* const rtInstance = Runtime::Instance();
    if (!IS_SUPPORT_CHIP_FEATURE(rtInstance->GetChipType(), RtOptionalFeatureType::RT_FEATURE_TASK_FUSION)) {
        RT_LOG(
            RT_LOG_WARNING, "Chip type(%d) does not support this feature.",
            static_cast<int32_t>(rtInstance->GetChipType()));
        RT_LOG_OUTER_MSG_WITH_FUNC_DESC(ErrorCode::EE1005, "fused task launch");
        return RT_ERROR_FEATURE_NOT_SUPPORT;
    }
    // 1. check args  sub & 0x7 != 0
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(fusionInfo, RT_ERROR_INVALID_VALUE, "Fused operator task delivery");

    rtFunsionTaskInfo_t* fusionTask = static_cast<rtFunsionTaskInfo_t*>(fusionInfo);
    const uint32_t subTaskNum = fusionTask->subTaskNum;
    COND_RETURN_AND_MSG_OUTER(
        (subTaskNum == 0U || subTaskNum > FUSION_SUB_TASK_MAX_NUM), RT_ERROR_INVALID_VALUE, ErrorCode::EE1012,
        "Fused operator task delivery", subTaskNum, "fusion subtask number",
        RtFmtMsg("The valid value range is [1, %u]", FUSION_SUB_TASK_MAX_NUM));

    std::string fusionList = "";
    for (uint32_t idx = 0U; idx < subTaskNum; idx++) {
        const rtFusionType_t subKernelType = fusionTask->subTask[idx].type;
        COND_RETURN_AND_MSG_OUTER(
            static_cast<uint32_t>(subKernelType) >= static_cast<uint32_t>(RT_FUSION_END), RT_ERROR_INVALID_VALUE,
            ErrorCode::EE1012, "Fused operator task delivery",
            RtFmtMsg(
                "%s(%d)", (subKernelType == RT_FUSION_END) ? "FUSION_END" : "UNKNOWN",
                static_cast<int32_t>(subKernelType)),
            "fusion subtask type",
            RtFmtMsg(
                "The value range of attribute type of parameter subtask whose index is %u should be [0, %u)", idx,
                static_cast<uint32_t>(RT_FUSION_END)));
        fusionList += g_fusionSubTypeStr[subKernelType];
    }

    // check fusion task list is valid or not
    if (!IS_SUPPORT_CHIP_FEATURE(
            rtInstance->GetChipType(), RtOptionalFeatureType::RT_FEATURE_TASK_FUSION_DOT_ONLY_AICPUAIC)) {
        COND_RETURN_AND_MSG_OUTER(
            g_fusionAllowedList.find(fusionList) == g_fusionAllowedList.end(), RT_ERROR_INVALID_VALUE,
            ErrorCode::EE1006, "Fused operator task delivery", "FusionList value " + fusionList,
            "Fusion tasks support only the combinations of HCOMM and AI Core, AI CPU and AI Core, CCU and AIC, or a "
            "single CCU task");
    } else {
        //  1952 only supports A3(aicpu + aic) task
        COND_RETURN_AND_MSG_OUTER(
            fusionList != "AICPUAIC", RT_ERROR_INVALID_VALUE, ErrorCode::EE1006, "Fused operator task delivery",
            "FusionList value " + fusionList, "Fusion tasks support only the combination of AI CPU and AI Core");
    }

    RT_LOG(RT_LOG_INFO, "fusion launch: subTaskNum=%u, fusion list=%s.", subTaskNum, fusionList.c_str());
    COND_PROC(fusionList == "CCU", return impl_->FusionLaunch(fusionInfo, stm, nullptr));

    const rtError_t error = CheckArgsForFusionKernel(argsInfo);
    ERROR_RETURN(error, "check argsInfo failed, retCode=%#x.", static_cast<uint32_t>(error));

    return impl_->FusionLaunch(fusionInfo, stm, argsInfo);
}

rtError_t ApiErrorDecorator::StreamTaskAbort(Stream* const stm) { return impl_->StreamTaskAbort(stm); }

rtError_t ApiErrorDecorator::DeviceTaskAbort(const int32_t devId, const uint32_t timeout)
{
    Runtime* const rt = Runtime::Instance();
    const driverType_t rawDrvType = rt->GetDriverType();
    Driver* const rawDrv = rt->driverFactory_.GetDriver(rawDrvType);
    NULL_PTR_RETURN_MSG(rawDrv, RT_ERROR_DRV_NULL);
    int32_t deviceCnt;
    int32_t realDeviceId;
    COND_RETURN_WITH_NOLOG(
        !IS_SUPPORT_CHIP_FEATURE(rt->GetChipType(), RtOptionalFeatureType::RT_FEATURE_DFX_FAST_RECOVER),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        (timeout > TASK_ABORT_TIMEOUT_MAX), RT_ERROR_INVALID_VALUE, "Stopping all tasks running on the current device",
        timeout, RtFmtMsg("[0, %u]", TASK_ABORT_TIMEOUT_MAX));

    rtError_t error = rt->ChgUserDevIdToDeviceId(static_cast<uint32_t>(devId), RtPtrToPtr<uint32_t*>(&realDeviceId));
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Failed to convert the user device ID %d to driver device ID.", devId);

    error = rawDrv->GetDeviceCount(&deviceCnt);
    ERROR_RETURN_MSG_CALL(ERR_MODULE_DRV, error, "Get device cnt failed, retCode=%#x", static_cast<uint32_t>(error));
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        ((realDeviceId < 0) || (realDeviceId >= deviceCnt)), RT_ERROR_DEVICE_ID,
        "Stopping all tasks running on the current device", realDeviceId, RtFmtMsg("[0, %d)", deviceCnt));

    return impl_->DeviceTaskAbort(realDeviceId, timeout);
}

rtError_t ApiErrorDecorator::StreamRecover(Stream* const stm)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(stm, RT_ERROR_INVALID_VALUE, "Resuming tasks in a stream");
    COND_RETURN_WITH_NOLOG(
        !stm->Device_()->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DFX_FAST_RECOVER_DOT_STREAM),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    return impl_->StreamRecover(stm);
}

rtError_t ApiErrorDecorator::StreamTaskClean(Stream* const stm)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(stm, RT_ERROR_INVALID_VALUE, "Clearing tasks in a stream");
    const bool isSupport =
        stm->Device_()->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DFX_FAST_RECOVER_DOT_STREAM) ||
        stm->Device_()->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DFX_PROCESS_SNAPSHOT);
    COND_RETURN_WITH_NOLOG(!isSupport, RT_ERROR_FEATURE_NOT_SUPPORT);
    COND_RETURN_AND_MSG_OUTER(
        ((stm->Flags() & RT_STREAM_PERSISTENT) == 0U), RT_ERROR_STREAM_INVALID, ErrorCode::EE1011,
        "Clearing tasks in a stream", RtFmtMsg("%#x", stm->Flags()), "stream flag",
        RtFmtMsg(
            "Stream (stream_id=%d) flags must include RT_STREAM_PERSISTENT(0x%X)", stm->Id_(),
            static_cast<uint32_t>(RT_STREAM_PERSISTENT)));
    COND_RETURN_AND_MSG_OUTER(
        (!stm->GetBindFlag()), RT_ERROR_STREAM_INVALID, ErrorCode::EE1017, "Clearing tasks in a stream", "stream",
        RtFmtMsg("Stream (stream_id=%d) must be bound to a model", stm->Id_()));
    COND_RETURN_AND_MSG_OUTER(
        ((stm->Flags() & RT_STREAM_AICPU) != 0U), RT_ERROR_STREAM_INVALID, ErrorCode::EE1011,
        "Clearing tasks in a stream", RtFmtMsg("RT_STREAM_AICPU(0x%X)", static_cast<uint32_t>(RT_STREAM_AICPU)),
        "stream flag", RtFmtMsg("AICPU stream (stream_id=%d) does not support stream task clearance", stm->Id_()));
    NULL_PTR_RETURN_MSG(stm->Model_(), RT_ERROR_STREAM_MODEL);
    COND_RETURN_AND_MSG_OUTER(
        (!stm->Model_()->IsModelLoadComplete()), RT_ERROR_STREAM_INVALID, ErrorCode::EE1017,
        "Clearing tasks in a stream", "stream",
        RtFmtMsg(
            "Model (model_id=%u) where stream (stream_id=%d) is located has not been loaded. Clear stream tasks after "
            "the model is loaded",
            stm->Model_()->Id_(), stm->Id_()));
    COND_RETURN_WARN(
        IsStreamBindWithSubModel(stm), RT_ERROR_FEATURE_NOT_SUPPORT,
        "stream belongs to sub ACL Graph, does not support cleaning tasks");
    return impl_->StreamTaskClean(stm);
}

rtError_t ApiErrorDecorator::DeviceResourceClean(const int32_t devId)
{
    int32_t realDeviceId;
    rtError_t error =
        Runtime::Instance()->ChgUserDevIdToDeviceId(static_cast<uint32_t>(devId), RtPtrToPtr<uint32_t*>(&realDeviceId));
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, RT_ERROR_DEVICE_ID, "Failed to convert the user device ID %d to driver device ID.",
        devId);
    error = CheckDeviceIdIsValid(realDeviceId);
    COND_RETURN_ERROR_MSG_INNER(
        error != RT_ERROR_NONE, error, "The driver device ID %d is invalid. The user device ID is %d, retCode=%#x",
        realDeviceId, devId, static_cast<uint32_t>(error));

    return impl_->DeviceResourceClean(realDeviceId);
}

rtError_t ApiErrorDecorator::GetBinaryDeviceBaseAddr(const Program* const prog, void** deviceBase)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        prog, RT_ERROR_INVALID_VALUE, "Obtaining the binary device start address of the operator");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        deviceBase, RT_ERROR_INVALID_VALUE, "Obtaining the binary device start address of the operator");
    return impl_->GetBinaryDeviceBaseAddr(prog, deviceBase);
}

rtError_t ApiErrorDecorator::FftsPlusTaskLaunch(
    const rtFftsPlusTaskInfo_t* const fftsPlusTaskInfo, Stream* const stm, const uint32_t flag)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        fftsPlusTaskInfo, RT_ERROR_INVALID_VALUE, "Function Flow Task Scheduler (FFTS) Plus task delivery");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        fftsPlusTaskInfo->fftsPlusSqe, RT_ERROR_INVALID_VALUE,
        "Function Flow Task Scheduler (FFTS) Plus task delivery");
    ZERO_RETURN_AND_MSG_OUTER_WITH_FUNC_DESC(
        fftsPlusTaskInfo->fftsPlusSqe->readyContextNum, "Function Flow Task Scheduler (FFTS) Plus task delivery");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        fftsPlusTaskInfo->descBuf, RT_ERROR_INVALID_VALUE, "Function Flow Task Scheduler (FFTS) Plus task delivery");
    const rtFftsPlusSqe_t* const sqe = fftsPlusTaskInfo->fftsPlusSqe;

    COND_RETURN_AND_MSG_OUTER(
        CONTEXT_LEN * static_cast<uint32_t>(sqe->totalContextNum) != fftsPlusTaskInfo->descBufLen,
        RT_ERROR_INVALID_VALUE, ErrorCode::EE1017, "Function Flow Task Scheduler (FFTS) Plus task delivery",
        "fftsPlusTaskInfo->descBufLen or fftsPlusTaskInfo->fftsPlusSqe->totalContextNum",
        RtFmtMsg(
            "Parameter fftsPlusTaskInfo->descBufLen %zu should equal the product of parameter"
            " fftsPlusTaskInfo->fftsPlusSqe->totalContextNum %u and %u",
            fftsPlusTaskInfo->descBufLen, static_cast<uint32_t>(sqe->totalContextNum), CONTEXT_LEN));

    const rtError_t error = impl_->FftsPlusTaskLaunch(fftsPlusTaskInfo, stm, flag);
    ERROR_RETURN(error, "FFTS plus launch failed");
    return error;
}

rtError_t ApiErrorDecorator::LaunchDqsTask(Stream* const stm, const rtDqsTaskCfg_t* const taskCfg)
{
    return impl_->LaunchDqsTask(stm, taskCfg);
}

rtError_t ApiErrorDecorator::MemGetHandleForAddressRange(
    void* ptr, size_t size, rtMemRangeHandleType handleType, uint64_t flags, void* handle)
{
    const uint32_t typeValue = static_cast<uint32_t>(handleType);
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        typeValue >= static_cast<uint32_t>(RT_MEM_RANGE_HANDLE_TYPE_MAX), RT_ERROR_INVALID_VALUE,
        "DMA-BUF file descriptor export", MemRangeHandleTypeToString(typeValue), "handleType",
        MemRangeHandleTypeToString(static_cast<uint32_t>(RT_MEM_RANGE_HANDLE_TYPE_DMA_BUF_FD)));
    return impl_->MemGetHandleForAddressRange(ptr, size, handleType, flags, handle);
}

rtError_t ApiErrorDecorator::MemGetInfoByDeviceId(
    uint32_t deviceId, bool isHugeOnly, size_t* const freeSize, size_t* const totalSize)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        freeSize, RT_ERROR_INVALID_VALUE, "Obtaining memory information by device ID");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        totalSize, RT_ERROR_INVALID_VALUE, "Obtaining memory information by device ID");

    uint32_t realDeviceId;
    Runtime* const rt = Runtime::Instance();
    rtError_t error = rt->ChgUserDevIdToDeviceId(deviceId, &realDeviceId);
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Failed to convert the user device ID %u to driver device ID.", deviceId);

    int32_t cnt = 1;
    const auto npuDrv = rt->driverFactory_.GetDriver(NPU_DRIVER);
    NULL_PTR_RETURN_MSG(npuDrv, RT_ERROR_DRV_NULL);
    error = npuDrv->GetDeviceCount(&cnt);
    ERROR_RETURN(error, "Get device info failed, get device count failed, retCode=%#x", static_cast<uint32_t>(error));
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        realDeviceId >= static_cast<uint32_t>(cnt), RT_ERROR_INVALID_VALUE, "Obtaining memory information by device ID",
        realDeviceId, "[0, " + std::to_string(cnt) + ")");

    error = impl_->MemGetInfoByDeviceId(realDeviceId, isHugeOnly, freeSize, totalSize);
    ERROR_RETURN(
        error, "Get memory info failed, deviceId=%u, isHugeOnly=%d, err=%#x.", realDeviceId, isHugeOnly,
        static_cast<uint32_t>(error));
    return error;
}

rtError_t ApiErrorDecorator::GetDeviceInfoFromPlatformInfo(
    const uint32_t deviceId, const std::string& label, const std::string& key, int64_t* const value)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        value, RT_ERROR_INVALID_VALUE, "Querying the attribute value of a specified device from platform information");
    return impl_->GetDeviceInfoFromPlatformInfo(deviceId, label, key, value);
}

rtError_t ApiErrorDecorator::MemsetD32(
    void* const dst, const uint64_t destMax, const uint32_t value, const uint64_t count)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        dst, RT_ERROR_INVALID_VALUE,
        "Setting the memory content to a specified 32-bit unsigned integer value synchronously");
    ZERO_RETURN_AND_MSG_OUTER_WITH_FUNC_DESC(
        count, "Setting the memory content to a specified 32-bit unsigned integer value synchronously");

    const uint64_t requiredBytes = static_cast<uint64_t>(count) * sizeof(uint32_t);
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        requiredBytes > destMax, RT_ERROR_INVALID_VALUE,
        "Setting the memory content to a specified 32-bit unsigned integer value synchronously", requiredBytes,
        "required bytes exceed destMax=" + std::to_string(destMax));

    const rtError_t error = impl_->MemsetD32(dst, destMax, value, count);
    ERROR_RETURN(error, "MemsetD32 sync failed, destMax=%" PRIu64 ", value=0x%x, count=%zu", destMax, value, count);
    return error;
}

rtError_t ApiErrorDecorator::MemsetD32Async(
    void* const dst, const uint64_t destMax, const uint32_t value, const uint64_t count, Stream* const stm)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        dst, RT_ERROR_INVALID_VALUE,
        "Setting the memory content to a specified 32-bit unsigned integer value asynchronously");
    ZERO_RETURN_AND_MSG_OUTER_WITH_FUNC_DESC(
        count, "Setting the memory content to a specified 32-bit unsigned integer value asynchronously");

    const uint64_t requiredBytes = count * sizeof(uint32_t);
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        requiredBytes > destMax, RT_ERROR_INVALID_VALUE,
        "Setting the memory content to a specified 32-bit unsigned integer value asynchronously", requiredBytes,
        "required bytes exceed destMax=" + std::to_string(destMax));

    const rtError_t error = impl_->MemsetD32Async(dst, destMax, value, count, stm);
    ERROR_RETURN(
        error, "MemsetD32 async failed, destMax=%" PRIu64 ", value=0x%x, count=%zu, stream=%p", destMax, value, count,
        stm);
    return error;
}

rtError_t ApiErrorDecorator::EventWorkModeSet(uint8_t mode)
{
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        mode > static_cast<uint8_t>(CaptureEventModeType::HARDWARE_MODE), RT_ERROR_INVALID_VALUE,
        "Setting the event working mode", CaptureEventModeToString(mode), "mode",
        "[0, " + std::to_string(static_cast<uint8_t>(CaptureEventModeType::HARDWARE_MODE)) + "]");
    return impl_->EventWorkModeSet(mode);
}

rtError_t ApiErrorDecorator::EventWorkModeGet(uint8_t* mode)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(mode, RT_ERROR_INVALID_VALUE, "Obtaining the event working mode");
    return impl_->EventWorkModeGet(mode);
}

rtError_t ApiErrorDecorator::DeviceL2CacheFlush()
{
    const rtError_t error = impl_->DeviceL2CacheFlush();
    if (error == RT_ERROR_FEATURE_NOT_SUPPORT) {
        return error;
    }
    ERROR_RETURN(error, "Flush L2 cache failed.");
    return error;
}

rtError_t ApiErrorDecorator::ModelTaskUpdate(
    Stream* desStm, uint32_t desTaskId, Stream* sinkStm, rtMdlTaskUpdateInfo_t* para)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        desStm, RT_ERROR_INVALID_VALUE, "Updating PC and other information of the target SQE in the target stream");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        sinkStm, RT_ERROR_INVALID_VALUE, "Updating PC and other information of the target SQE in the target stream");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        para, RT_ERROR_INVALID_VALUE, "Updating PC and other information of the target SQE in the target stream");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        para->tilingKeyAddr, RT_ERROR_INVALID_VALUE,
        "Updating PC and other information of the target SQE in the target stream");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        para->blockDimAddr, RT_ERROR_INVALID_VALUE,
        "Updating PC and other information of the target SQE in the target stream");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        para->hdl, RT_ERROR_INVALID_VALUE, "Updating PC and other information of the target SQE in the target stream");

    const rtChipType_t chipType = Runtime::Instance()->GetChipType();

    if (!sinkStm->Device_()->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_MODEL_UPDATE_SQE_TILING_KEY)) {
        RT_LOG(RT_LOG_WARNING, "unsupported chip type (%d)", chipType);
        return RT_ERROR_FEATURE_NOT_SUPPORT;
    }

    const uint32_t tschVersion = sinkStm->Device_()->GetTschVersion();
    const bool isSupport = sinkStm->Device_()->CheckFeatureSupport(TS_FEATURE_TILING_KEY_SINK);
    if (!isSupport) {
        RT_LOG(
            RT_LOG_WARNING, "unsupported task type (ModelTaskUpdate) in current ts version, tschVersion=%u",
            tschVersion);
        return RT_ERROR_FEATURE_NOT_SUPPORT;
    }

    if ((desStm->GetBindFlag() != true) || (sinkStm->GetBindFlag() != true)) {
        RT_LOG(RT_LOG_ERROR, "model update task does not support non-model scenario.");
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1017, "Updating PC and other information of the target SQE in the target stream",
            "taskStream or execStream",
            RtFmtMsg(
                "This operation requires both taskStream (stream_id=%d) and execStream (stream_id=%d) "
                "to be bound to models",
                desStm->Id_(), sinkStm->Id_()));
        return RT_ERROR_STREAM_MODEL;
    }

    const rtError_t error = impl_->ModelTaskUpdate(desStm, desTaskId, sinkStm, para);
    ERROR_RETURN(
        error, "ModelTaskUpdate failed, desStm=%d.desTaskId=%u,sinkStm=%d", desStm->Id_(), desTaskId, sinkStm->Id_());
    return error;
}

rtError_t ApiErrorDecorator::StreamBatchMemOp(
    const rtStreamBatchMemOpParams_t* params, size_t count, uint32_t flags, Stream* stm)
{
    constexpr size_t MAX_STREAM_MEM_OP_COUNT = 255U;
    constexpr const char_t* FUNC_DESC = "Submitting batch memory operations";
    const uint8_t reserved[sizeof(rtStreamBatchMemOpParams_t) - sizeof(rtStreamMemOpParams_t)]{};
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(params, RT_ERROR_INVALID_VALUE, FUNC_DESC);
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        (count == 0U) || (count > MAX_STREAM_MEM_OP_COUNT), RT_ERROR_INVALID_VALUE, FUNC_DESC, count, "[1, 255]");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(flags != 0U, RT_ERROR_INVALID_VALUE, FUNC_DESC, flags, "0");
    for (size_t i = 0U; i < count; ++i) {
        uint32_t operation = 0U;
        const errno_t copyRet = memcpy_s(&operation, sizeof(operation), &params[i], sizeof(operation));
        COND_RETURN_ERROR_MSG_INNER(
            copyRet != EOK, RT_ERROR_SEC_HANDLE, "Failed to copy params[%zu].operation, retCode=%#x", i,
            static_cast<uint32_t>(copyRet));
        COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
            (operation != RT_STREAM_MEM_OP_VALUE_WAIT) && (operation != RT_STREAM_MEM_OP_VALUE_WRITE),
            RT_ERROR_INVALID_VALUE, FUNC_DESC,
            EnumValueDescription(
                operation, {{RT_STREAM_MEM_OP_VALUE_WAIT, "RT_STREAM_MEM_OP_VALUE_WAIT"},
                            {RT_STREAM_MEM_OP_VALUE_WRITE, "RT_STREAM_MEM_OP_VALUE_WRITE"}}),
            RtFmtMsg("params[%zu].operation", i), "RT_STREAM_MEM_OP_VALUE_WAIT(0) RT_STREAM_MEM_OP_VALUE_WRITE(1)");
        const rtStreamMemOpParams_t& op =
            (operation == RT_STREAM_MEM_OP_VALUE_WRITE) ? params[i].valueWrite : params[i].valueWait;
        const char_t* const memberName = op.operation == RT_STREAM_MEM_OP_VALUE_WRITE ? "valueWrite" : "valueWait";
        COND_RETURN_AND_MSG_OUTER(
            op.devAddr == nullptr, RT_ERROR_INVALID_VALUE, ErrorCode::EE1004, FUNC_DESC,
            RtFmtMsg("params[%zu].%s.devAddr", i, memberName));
        COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
            ((op.operation == RT_STREAM_MEM_OP_VALUE_WRITE) && (op.flag != 0U)) ||
                ((op.operation == RT_STREAM_MEM_OP_VALUE_WAIT) &&
                 (op.flag >= static_cast<uint32_t>(MEM_WAIT_VALUE_TYPE_MAX))),
            RT_ERROR_INVALID_VALUE, FUNC_DESC, op.flag, RtFmtMsg("params[%zu].%s.flag", i, memberName),
            "Write: 0; Wait: [0, 3]");
        const uintptr_t address = reinterpret_cast<uintptr_t>(op.devAddr);
        COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
            (op.operation == RT_STREAM_MEM_OP_VALUE_WRITE) && ((address % sizeof(uint64_t)) != 0U),
            RT_ERROR_INVALID_VALUE, FUNC_DESC, address, RtFmtMsg("params[%zu].%s.devAddr", i, memberName),
            "Write address aligned to 8 bytes");
        // reserved overlaps the active fields; only its unused tail must be 0.
        const auto* const tail = reinterpret_cast<const uint8_t*>(&params[i]) + sizeof(rtStreamMemOpParams_t);
        COND_RETURN_AND_MSG_OUTER(
            std::memcmp(tail, reserved, sizeof(reserved)) != 0, RT_ERROR_INVALID_VALUE, ErrorCode::EE1017, FUNC_DESC,
            RtFmtMsg("params[%zu].reserved (unused tail)", i),
            "Bytes after the active valueWait/valueWrite member must be 0");
        rtPtrAttributes_t attributes{};
        const rtError_t error = impl_->PtrGetAttributes(op.devAddr, &attributes);
        ERROR_RETURN(error, "Batch address attribute query failed at index=%zu.", i);
        COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
            attributes.location.type != RT_MEMORY_LOC_DEVICE, RT_ERROR_INVALID_VALUE, FUNC_DESC,
            MemLocationTypeToString(attributes.location.type), RtFmtMsg("params[%zu].%s.devAddr", i, memberName),
            MemLocationTypeToString(RT_MEMORY_LOC_DEVICE));
    }
    return impl_->StreamBatchMemOp(params, count, flags, stm);
}

rtError_t ApiErrorDecorator::MemCopy2DCheckParam(
    const void* const dst, const uint64_t dstPitch, const void* const src, const uint64_t srcPitch,
    const uint64_t width, const uint64_t height, const rtMemcpyKind_t kind) const
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        dst, RT_ERROR_INVALID_VALUE, "Checking the validity of 2D memory copy parameters");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        src, RT_ERROR_INVALID_VALUE, "Checking the validity of 2D memory copy parameters");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        height == 0U, RT_ERROR_INVALID_VALUE, "Checking the validity of 2D memory copy parameters", height,
        "greater than 0");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        dstPitch == 0U, RT_ERROR_INVALID_VALUE, "Checking the validity of 2D memory copy parameters", dstPitch,
        "greater than 0");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        srcPitch == 0U, RT_ERROR_INVALID_VALUE, "Checking the validity of 2D memory copy parameters", srcPitch,
        "greater than 0");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        width == 0U, RT_ERROR_INVALID_VALUE, "Checking the validity of 2D memory copy parameters", width,
        "greater than 0");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        (width > dstPitch), RT_ERROR_INVALID_VALUE, "Checking the validity of 2D memory copy parameters", width,
        "less than or equal to dstPitch");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        (width > srcPitch), RT_ERROR_INVALID_VALUE, "Checking the validity of 2D memory copy parameters", width,
        "less than or equal to srcPitch");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        height > RT_MAX_MEMCPY2D_HEIGHT, RT_ERROR_INVALID_VALUE, "Checking the validity of 2D memory copy parameters",
        height, "less than or equal to " + std::to_string(RT_MAX_MEMCPY2D_HEIGHT));
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        width > RT_MAX_MEMCPY2D_WIDTH, RT_ERROR_INVALID_VALUE, "Checking the validity of 2D memory copy parameters",
        width, "less than or equal to " + std::to_string(RT_MAX_MEMCPY2D_WIDTH));
    COND_RETURN_WARN(
        ((kind != RT_MEMCPY_DEFAULT) && (kind != RT_MEMCPY_HOST_TO_DEVICE) && (kind != RT_MEMCPY_DEVICE_TO_HOST) &&
         (kind != RT_MEMCPY_DEVICE_TO_DEVICE)),
        RT_ERROR_FEATURE_NOT_SUPPORT,
        "This memcpy2d feature supports only host2device, device2host, or device2device kinds.");

    return RT_ERROR_NONE;
}

rtError_t ApiErrorDecorator::MemGetInfoEx(
    const rtMemInfoType_t memInfoType, size_t* const freeSize, size_t* const totalSize)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        freeSize, RT_ERROR_INVALID_VALUE, "Obtaining the memory information of the current device");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        totalSize, RT_ERROR_INVALID_VALUE, "Obtaining the memory information of the current device");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        (memInfoType < RT_MEMORYINFO_DDR) || (memInfoType > RT_MEMORYINFO_P2P_HUGE1G), RT_ERROR_INVALID_MEMORY_TYPE,
        "Obtaining the memory information of the current device", MemInfoTypeToString(memInfoType), "memInfoType",
        "[" + std::to_string(RT_MEMORYINFO_DDR) + ", " + std::to_string(RT_MEMORYINFO_P2P_HUGE1G) + "]");
    const rtError_t error = impl_->MemGetInfoEx(memInfoType, freeSize, totalSize);
    ERROR_RETURN(
        error, "Failed to get extended memory info, memInfoType=%s.", MemInfoTypeToString(memInfoType).c_str());
    return error;
}

rtError_t ApiErrorDecorator::CheckMemType(
    void** addrs, uint32_t size, uint32_t memType, uint32_t* checkResult, uint32_t reserve)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(checkResult, RT_ERROR_INVALID_VALUE, "Device memory type check");
    *checkResult = 0U;
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(addrs, RT_ERROR_INVALID_VALUE, "Device memory type check");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        reserve != 0U, RT_ERROR_INVALID_VALUE, "Device memory type check", reserve, "0");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        size <= 0U, RT_ERROR_INVALID_VALUE, "Device memory type check", size, "greater than 0");
    constexpr uint32_t tmpMemType = RT_MEM_MASK_DEV_TYPE | RT_MEM_MASK_RSVD_TYPE | RT_MEM_MASK_DVPP_TYPE;
    COND_RETURN_AND_MSG_OUTER(
        (memType & ~tmpMemType) != 0U, RT_ERROR_INVALID_VALUE, ErrorCode::EE1006, "Device memory type check",
        RtFmtMsg("Parameter memType value %u", memType),
        "Parameter memType only supports OR combinations of one or more of "
        "RT_MEM_MASK_DEV_TYPE(0x2U), RT_MEM_MASK_RSVD_TYPE(0x20U), and RT_MEM_MASK_DVPP_TYPE(0x8U)");
    return impl_->CheckMemType(addrs, size, memType, checkResult, reserve);
}

rtError_t ApiErrorDecorator::GetMemUsageInfo(
    const uint32_t deviceId, rtMemUsageInfo_t* const memUsageInfo, const size_t inputNum, size_t* const outputNum)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        outputNum, RT_ERROR_INVALID_VALUE, "Querying the memory usage of a component");
    *outputNum = 0U;
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        memUsageInfo, RT_ERROR_INVALID_VALUE, "Querying the memory usage of a component");
    ZERO_RETURN_AND_MSG_OUTER_WITH_FUNC_DESC(inputNum, "Querying the memory usage of a component");
    rtError_t error;
    uint32_t realDeviceId = 0U;
    error = Runtime::Instance()->ChgUserDevIdToDeviceId(deviceId, &realDeviceId);
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Failed to convert the user device ID %u to driver device ID.", deviceId);
    error = CheckDeviceIdIsValid(realDeviceId);
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Device ID is invalid, drv devId=%u, retCode=%#x", realDeviceId,
        static_cast<uint32_t>(error));
    return impl_->GetMemUsageInfo(realDeviceId, memUsageInfo, inputNum, outputNum);
}

rtError_t ApiErrorDecorator::MemSetSync(
    const void* const devPtr, const uint64_t destMax, const uint32_t val, const uint64_t cnt)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(devPtr, RT_ERROR_INVALID_VALUE, "Memory setting synchronization");
    ZERO_RETURN_AND_MSG_OUTER_WITH_FUNC_DESC(cnt, "Memory setting synchronization");

    const rtError_t error = impl_->MemSetSync(devPtr, destMax, val, cnt);
    ERROR_RETURN(error, "Memset sync failed, destMax=%" PRIu64 ", value=%u, count=%" PRIu64, destMax, val, cnt);
    return error;
}

rtError_t ApiErrorDecorator::MemCopy2DSync(
    void* const dst, const uint64_t dstPitch, const void* const src, const uint64_t srcPitch, const uint64_t width,
    const uint64_t height, const rtMemcpyKind_t kind, const rtMemcpyKind newKind)
{
    const auto curKind = GetMemCpyKind(kind, newKind);
    rtError_t error = MemCopy2DCheckParam(dst, dstPitch, src, srcPitch, width, height, curKind);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, error);
    ERROR_RETURN(error, "check memcpy2d param failure, retCode=%#x.", static_cast<uint32_t>(error));
    COND_RETURN_WARN(
        ((curKind != RT_MEMCPY_DEFAULT) && (curKind != RT_MEMCPY_HOST_TO_DEVICE) &&
         (curKind != RT_MEMCPY_DEVICE_TO_HOST)),
        RT_ERROR_FEATURE_NOT_SUPPORT, "This memcpy2d feature supports only host2device or device2host kinds.");
    rtMemcpyKind_t copyKind = curKind;
    rtMemLocationType srcLocationType = RT_MEMORY_LOC_MAX;
    rtMemLocationType dstLocationType = RT_MEMORY_LOC_MAX;
    rtMemLocationType srcRealLocation = RT_MEMORY_LOC_MAX;
    rtMemLocationType dstRealLocation = RT_MEMORY_LOC_MAX;
    error = GetLocationType(src, dst, srcLocationType, srcRealLocation, dstLocationType, dstRealLocation);
    COND_RETURN_ERROR_MSG_CALL(
        ERR_MODULE_DRV, error != RT_ERROR_NONE, error, "GetLocationType Failed, retCode=%#x, src=%p, dst=%p",
        static_cast<uint32_t>(error), src, dst);

    error = MemcpyKindAutoCorrect(srcLocationType, dstLocationType, &copyKind);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    COND_PROC_RETURN_AND_MSG_OUTER(
        (copyKind != RT_MEMCPY_HOST_TO_DEVICE) && (copyKind != RT_MEMCPY_DEVICE_TO_HOST), RT_ERROR_INVALID_VALUE,
        ErrorCode::EE1017,
        RT_LOG(
            RT_LOG_ERROR, "srcLocType=%s, srcRealLocType=%s, dstLocType=%s, dstRealLocType=%s.",
            MemLocationTypeToString(srcLocationType).c_str(), MemLocationTypeToString(srcRealLocation).c_str(),
            MemLocationTypeToString(dstLocationType).c_str(), MemLocationTypeToString(dstRealLocation).c_str()),
        "Synchronous 2D memory copy task", "kind or newKind",
        RtFmtMsg(
            "Memcpy2dSync supports only H2D or D2H. Parameter kind is %s, and newKind is %s", MemcpyKindToStr(kind),
            MemcpyNewKindToString(newKind).c_str()));
    error = impl_->MemCopy2DSync(dst, dstPitch, src, srcPitch, width, height, copyKind);
    ERROR_RETURN(
        error,
        "Memcpy2d sync failed, dstPitch=%" PRIu64 ", srcPitch=%" PRIu64 ", width=%" PRIu64 ", height=%" PRIu64
        ", kind=%s",
        dstPitch, srcPitch, width, height, MemcpyKindToStr(copyKind));
    return error;
}

rtError_t ApiErrorDecorator::MemCopy2DAsync(
    void* const dst, const uint64_t dstPitch, const void* const src, const uint64_t srcPitch, const uint64_t width,
    const uint64_t height, Stream* const stm, const rtMemcpyKind_t kind, const rtMemcpyKind newKind)
{
    Stream* curStm = Runtime::Instance()->GetCurStream(stm);
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(curStm, RT_ERROR_INVALID_VALUE, "Asynchronous 2D memory copy");
    rtMemcpyKind_t copyKind = GetMemCpyKind(kind, newKind);
    rtError_t error = MemCopy2DCheckParam(dst, dstPitch, src, srcPitch, width, height, copyKind);
    COND_RETURN_WITH_NOLOG(error == RT_ERROR_FEATURE_NOT_SUPPORT, RT_ERROR_FEATURE_NOT_SUPPORT);
    ERROR_RETURN(error, "check memcpy2d param failure, retCode=%#x.", static_cast<uint32_t>(error));

    bool isD2HorH2DInvolvePageableMemory = false;
    error =
        MemcpyAsyncCheckLocation(true, copyKind, src, dst, false, isD2HorH2DInvolvePageableMemory); /* 会更新copykind */
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "MemcpyAsync check src or dst location failed, stream_id=%d.", curStm->Id_());
    COND_RETURN_AND_MSG_OUTER(
        (copyKind != RT_MEMCPY_HOST_TO_DEVICE) && (copyKind != RT_MEMCPY_DEVICE_TO_HOST) &&
            (copyKind != RT_MEMCPY_DEVICE_TO_DEVICE),
        RT_ERROR_INVALID_VALUE, ErrorCode::EE1017, "Asynchronous 2D memory copy", "kind or newKind",
        RtFmtMsg(
            "Memcpy2dAsync supports only H2D, D2H, or D2D. Parameter kind is %s, and reviseKind is %s",
            std::string(MemcpyKindToStr(kind)).c_str(), std::string(MemcpyKindToStr(copyKind)).c_str()));

    COND_RETURN_WARN(
        ((copyKind != RT_MEMCPY_HOST_TO_DEVICE) && (copyKind != RT_MEMCPY_DEVICE_TO_HOST) &&
         (copyKind != RT_MEMCPY_DEVICE_TO_DEVICE)),
        RT_ERROR_FEATURE_NOT_SUPPORT, "Only H2D, D2H, or D2D are supported");

    COND_RETURN_WARN(
        IsUbDmaWithSubModel(stm, kind, src, dst), RT_ERROR_FEATURE_NOT_SUPPORT,
        "stream belongs to sub ACL Graph, does not support asynchronous memory copy.");
    if (isD2HorH2DInvolvePageableMemory) {
        COND_RETURN_AND_MSG_OUTER(
            curStm->IsCapturing(), RT_ERROR_INVALID_VALUE, ErrorCode::EE1016, "Asynchronous 2D memory copy task",
            "The pageable memory copy task does not support graph capture");
        /* 把异步拷贝转化为隐式流同步 + 同步拷贝，以避免异步访问pageable内存引起的PA异常 */
        error = StreamSynchronize(curStm, -1);
        COND_RETURN_ERROR(error != RT_ERROR_NONE, error, "StreamSynchronize failed, stream_id=%d.", curStm->Id_());

        error = impl_->MemCopy2DSync(dst, dstPitch, src, srcPitch, width, height, copyKind, newKind);
        error = (error == RT_ERROR_STREAM_CAPTURE_MODE_NOT_SUPPORT) ? RT_ERROR_STREAM_CAPTURE_MODE_BLOCK_ASYNC : error;
        COND_RETURN_AND_MSG_OUTER(
            error == RT_ERROR_STREAM_CAPTURE_MODE_BLOCK_ASYNC, error, ErrorCode::EE1016, "Asynchronous 2D memory copy",
            "the operation has been converted to a synchronous operation. "
            "operation not permitted when a stream is capturing and the specified capture mode is not relaxed");
    } else {
        error = impl_->MemCopy2DAsync(dst, dstPitch, src, srcPitch, width, height, curStm, copyKind, newKind);
    }

    ERROR_RETURN(
        error,
        "Memcpy2d async failed, dstPitch=%" PRIu64 ", srcPitch=%" PRIu64 ", width=%" PRIu64 ", height=%" PRIu64
        ", kind=%s, isInvolvePageableMemory=%d",
        dstPitch, srcPitch, width, height, MemcpyKindToStr(copyKind), isD2HorH2DInvolvePageableMemory);
    return error;
}

rtError_t ApiErrorDecorator::GetFreeStreamNum(uint32_t* const streamCount)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        streamCount, RT_ERROR_INVALID_VALUE, "Obtaining the number of idle streams on the current device");
    const rtError_t error = impl_->GetFreeStreamNum(streamCount);
    ERROR_RETURN(error, "Get free stream failed.");
    return error;
}

rtError_t ApiErrorDecorator::GetAvailEventNum(uint32_t* const eventCount)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        eventCount, RT_ERROR_INVALID_VALUE, "Querying the number of available events on the current device");
    const rtError_t error = impl_->GetAvailEventNum(eventCount);
    ERROR_RETURN(error, "Query event num failed.");
    return error;
}

rtError_t ApiErrorDecorator::DeviceGetStreamPriorityRange(int32_t* const leastPriority, int32_t* const greatestPriority)
{
    if (leastPriority == nullptr && greatestPriority == nullptr) {
        RT_LOG(RT_LOG_INFO, "Both leastPriority and greatestPriority are null. No values returned");
    }
    return impl_->DeviceGetStreamPriorityRange(leastPriority, greatestPriority);
}

rtError_t ApiErrorDecorator::DeviceGetLimit(const rtLimitType_t type, uint32_t* val)
{
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        val == nullptr, RT_ERROR_INVALID_VALUE, "Querying device restriction parameters", val, "non-null");
    rtError_t error = impl_->DeviceGetLimit(type, val);
    COND_RETURN_ERROR(
        (error != RT_ERROR_NONE) && (error != RT_ERROR_FEATURE_NOT_SUPPORT), error, "Device get limit failed, type=%s.",
        LimitTypeToString(type).c_str());
    return error;
}

rtError_t ApiErrorDecorator::DeviceSetLimit(const int32_t devId, const rtLimitType_t type, const uint32_t val)
{
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        (devId < 0) || (devId >= static_cast<int32_t>(RT_MAX_DEV_NUM)), RT_ERROR_INVALID_VALUE,
        "Setting device restriction parameters", devId, "[0, " + std::to_string(RT_MAX_DEV_NUM) + ")");
    int32_t realDeviceId;
    rtError_t error =
        Runtime::Instance()->ChgUserDevIdToDeviceId(static_cast<uint32_t>(devId), RtPtrToPtr<uint32_t*>(&realDeviceId));
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Failed to convert the user device ID %d to driver device ID.", devId);
    error = impl_->DeviceSetLimit(realDeviceId, type, val);
    COND_RETURN_ERROR(
        (error != RT_ERROR_NONE) && (error != RT_ERROR_FEATURE_NOT_SUPPORT), error,
        "Device set limit failed, device_id=%d, type=%s, value=%u.", devId, LimitTypeToString(type).c_str(), val);
    return error;
}

rtError_t ApiErrorDecorator::EventCreateEx(Event** const evt, const uint64_t flag)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(evt, RT_ERROR_INVALID_VALUE, "Event creation");
    const rtChipType_t chipType = Runtime::Instance()->GetChipType();
    constexpr uint64_t solelyFlag[] = {RT_EVENT_MC2, RT_EVENT_EXTERNAL, RT_EVENT_IPC};
    for (const uint64_t itemFlag : solelyFlag) {
        COND_RETURN_AND_MSG_OUTER(
            (((flag & itemFlag) != 0UL) && ((flag & (~itemFlag)) != 0UL)), RT_ERROR_INVALID_VALUE, ErrorCode::EE1006,
            "Event creation", RtFmtMsg("Parameter flag value %" PRIu64, flag),
            "RT_EVENT_MC2(0x10U), RT_EVENT_EXTERNAL(0x20U), and RT_EVENT_IPC(0x40U) do not support OR combination "
            "with other flags");
    }
    if ((flag == RT_EVENT_IPC) && (!IS_SUPPORT_CHIP_FEATURE(chipType, RtOptionalFeatureType::RT_FEATURE_IPC_EVENT))) {
        RT_LOG(RT_LOG_WARNING, "chip type(%d) does not support ipc event.", static_cast<int32_t>(chipType));
        return RT_ERROR_FEATURE_NOT_SUPPORT;
    }
    constexpr uint32_t maxFlag =
        (RT_EVENT_DDSYNC_NS | RT_EVENT_STREAM_MARK | RT_EVENT_DDSYNC | RT_EVENT_TIME_LINE | RT_EVENT_IPC);
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        ((flag & maxFlag) == 0U) || (flag > maxFlag), RT_ERROR_INVALID_VALUE, "Event creation", flag,
        "an OR combination of RT_EVENT_DDSYNC_NS(0x1U), RT_EVENT_STREAM_MARK(0x2U),"
        " RT_EVENT_DDSYNC(0x4U), and RT_EVENT_TIME_LINE(0x8U); or RT_EVENT_IPC(0x40U) used alone");

    const rtError_t error = impl_->EventCreateEx(evt, flag);
    ERROR_RETURN(error, "Create event failed.");
    RT_LOG(RT_LOG_DEBUG, "event create success, flag = %" PRIu64 "", flag);
    return error;
}

rtError_t ApiErrorDecorator::EventCreate(Event** const evt, const uint64_t flag)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(evt, RT_ERROR_INVALID_VALUE, "Event creation");

    constexpr uint32_t maxFlag = RT_EVENT_FLAG_MAX;
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        ((flag & maxFlag) == 0U) || (flag > maxFlag), RT_ERROR_INVALID_VALUE, "Event creation", flag,
        "an OR combination of RT_EVENT_DDSYNC_NS(0x1U), RT_EVENT_STREAM_MARK(0x2U),"
        " RT_EVENT_DDSYNC(0x4U), and RT_EVENT_TIME_LINE(0x8U);"
        " or RT_EVENT_MC2(0x10U) or RT_EVENT_EXTERNAL(0x20U) used alone");

    constexpr uint64_t solelyFlag[] = {RT_EVENT_MC2, RT_EVENT_EXTERNAL};
    for (const uint64_t itemFlag : solelyFlag) {
        COND_RETURN_AND_MSG_OUTER(
            (((flag & (itemFlag)) != 0UL) && ((flag & (~itemFlag)) != 0UL)), RT_ERROR_INVALID_VALUE, ErrorCode::EE1006,
            "Event creation", RtFmtMsg("Parameter flag value %" PRIu64, flag),
            "RT_EVENT_MC2(0x10U) and RT_EVENT_EXTERNAL(0x20U) do not support OR combination with other flags");
    }

    const rtChipType_t chipType = Runtime::Instance()->GetChipType();
    COND_PROC_RETURN_AND_MSG_OUTER(
        (flag == RT_EVENT_EXTERNAL) &&
            (!IS_SUPPORT_CHIP_FEATURE(chipType, RtOptionalFeatureType::RT_FEATURE_MODEL_ACL_GRAPH)),
        RT_ERROR_FEATURE_NOT_SUPPORT, ErrorCode::EE1006,
        RT_LOG(RT_LOG_WARNING, "chip type(%d) does not support external event.", static_cast<int32_t>(chipType)),
        "Event creation", RtFmtMsg("Parameter flag value %" PRIu64, flag),
        RtFmtMsg(
            "The current chip type (%d) does not support ACL Graph, so external events cannot be created",
            static_cast<int32_t>(chipType)));

    const rtError_t error = impl_->EventCreate(evt, flag);
    ERROR_RETURN(error, "Create event failed.");
    RT_LOG(RT_LOG_DEBUG, "event create success, flag = %" PRIu64 "", flag);
    return error;
}

rtError_t ApiErrorDecorator::EventDestroy(Event* evt)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(evt, RT_ERROR_INVALID_VALUE, "Event destruction");
    return impl_->EventDestroy(evt);
}

rtError_t ApiErrorDecorator::MemcpyAsyncWithDesc(
    rtMemcpyDesc_t desc, Stream* stm, const rtMemcpyKind kind, rtMemcpyConfig_t* const config)
{
    COND_RETURN_WARN(
        (kind != RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE), RT_ERROR_FEATURE_NOT_SUPPORT,
        "Kind should be %s, but now is %s.", "MEMCPY_KIND_INNER_DEVICE_TO_DEVICE(6)",
        MemcpyNewKindToString(kind).c_str());
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        desc, RT_ERROR_INVALID_VALUE, "Performing asynchronous memory copy using the memory copy descriptor");
    COND_RETURN_AND_MSG_RESERVED_PARAM_WITH_FUNC_DESC(
        (config != nullptr), RT_ERROR_INVALID_VALUE, "config", "config is reserved parameter and must be null",
        "Performing asynchronous memory copy using the memory copy descriptor");

    rtPtrAttributes_t descAttributes;
    const rtError_t error = GetPtrAttributes(desc, &descAttributes);
    COND_RETURN_AND_MSG_OUTER(
        (error == RT_ERROR_INVALID_VALUE) || (error == RT_ERROR_DRV_INPUT), error, ErrorCode::EE1017,
        "Performing asynchronous memory copy using the memory copy descriptor", "desc",
        "Ensure that desc points to valid device memory");
    COND_RETURN_ERROR_MSG_INNER(
        error != RT_ERROR_NONE, error, "Get desc pointer attributes failed, retCode=%#x.",
        static_cast<uint32_t>(error));
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        descAttributes.location.type != RT_MEMORY_LOC_DEVICE, RT_ERROR_INVALID_VALUE,
        "Performing asynchronous memory copy using the memory copy descriptor",
        MemLocationTypeToString(descAttributes.location.type), "desc memory location",
        MemLocationTypeToString(RT_MEMORY_LOC_DEVICE));

    rtTaskCfgInfo_t cfgInfo = {};

    return MemcpyAsyncPtr(RtPtrToPtr<rtMemcpyAddrInfo*>(desc), UINT32_MAX, UINT32_MAX, stm, &cfgInfo, true);
}

rtError_t ApiErrorDecorator::DeviceGetBareTgid(uint32_t* const pid)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(pid, RT_ERROR_INVALID_VALUE, "Obtaining the ID of the current process");

    return impl_->DeviceGetBareTgid(pid);
}

static rtError_t GetMemcpyDescPointerAttributes(
    const void* const pointer, rtPtrAttributes_t& attributes, const char_t* const parameterName)
{
    const rtError_t error = GetPtrAttributes(pointer, &attributes);
    COND_RETURN_AND_MSG_OUTER(
        (error == RT_ERROR_INVALID_VALUE) || (error == RT_ERROR_DRV_INPUT), error, ErrorCode::EE1017,
        "Setting the memory copy descriptor", parameterName,
        "The memory location of this pointer could not be determined");
    ERROR_RETURN_MSG_INNER(
        error, "Failed to query the memory attributes of %s, retCode=%#x.", parameterName,
        static_cast<uint32_t>(error));
    return RT_ERROR_NONE;
}

rtError_t ApiErrorDecorator::SetMemcpyDesc(
    rtMemcpyDesc_t desc, const void* const srcAddr, const void* const dstAddr, const size_t count,
    const rtMemcpyKind kind, rtMemcpyConfig_t* const config)
{
    COND_RETURN_WARN(
        (kind != RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE), RT_ERROR_FEATURE_NOT_SUPPORT,
        "Kind should be %s, but now is %s.", "MEMCPY_KIND_INNER_DEVICE_TO_DEVICE(6)",
        MemcpyNewKindToString(kind).c_str());
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(srcAddr, RT_ERROR_INVALID_VALUE, "Setting the memory copy descriptor");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(dstAddr, RT_ERROR_INVALID_VALUE, "Setting the memory copy descriptor");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(desc, RT_ERROR_INVALID_VALUE, "Setting the memory copy descriptor");
    COND_RETURN_AND_MSG_RESERVED_PARAM_WITH_FUNC_DESC(
        (config != nullptr), RT_ERROR_INVALID_VALUE, "config", "config is reserved parameter and must be null",
        "Setting the memory copy descriptor");
    ZERO_RETURN_AND_MSG_OUTER_WITH_FUNC_DESC(count, "Setting the memory copy descriptor");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        (count > MAX_MEMCPY_SIZE_OF_D2D), RT_ERROR_INVALID_VALUE, "Setting the memory copy descriptor",
        RtFmtMsg("%zu B", count), "count", RtFmtMsg("(0, %" PRIu64 "] B", MAX_MEMCPY_SIZE_OF_D2D));
    COND_RETURN_AND_MSG_OUTER(
        (RtPtrToValue(desc) % 64ULL) != 0ULL, RT_ERROR_INVALID_VALUE, ErrorCode::EE1011,
        "Setting the memory copy descriptor", desc, "desc", "desc is not 64-byte aligned");
    rtPtrAttributes_t srcAttributes;
    rtPtrAttributes_t destAttributes;
    rtPtrAttributes_t descAttributes;
    rtError_t error = GetMemcpyDescPointerAttributes(desc, descAttributes, "desc");
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    error = GetMemcpyDescPointerAttributes(dstAddr, destAttributes, "dstAddr");
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    error = GetMemcpyDescPointerAttributes(srcAddr, srcAttributes, "srcAddr");
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);

    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        descAttributes.location.type != RT_MEMORY_LOC_DEVICE, RT_ERROR_INVALID_VALUE,
        "Setting the memory copy descriptor", MemLocationTypeToString(descAttributes.location.type),
        "desc memory location", MemLocationTypeToString(RT_MEMORY_LOC_DEVICE));

    COND_RETURN_AND_MSG_OUTER(
        ((destAttributes.location.id != srcAttributes.location.id) ||
         (destAttributes.location.type != RT_MEMORY_LOC_DEVICE) ||
         (srcAttributes.location.type != RT_MEMORY_LOC_DEVICE)),
        RT_ERROR_INVALID_VALUE, ErrorCode::EE1017, "Setting the memory copy descriptor", "dstAddr or srcAddr",
        RtFmtMsg(
            "DstAddr and srcAddr do not match with the kind RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE, "
            "dstAddr device_id=%" PRIu32 ", srcAddr device_id=%" PRIu32 ", dstAddr type=%s, srcAddr type=%s",
            destAttributes.location.id, srcAttributes.location.id,
            MemLocationTypeToString(destAttributes.location.type).c_str(),
            MemLocationTypeToString(srcAttributes.location.type).c_str()));

    error = impl_->SetMemcpyDesc(desc, srcAddr, dstAddr, count, kind, config);
    ERROR_RETURN(error, "Failed to set memcpy desc, retCode=%#x.", static_cast<uint32_t>(error));
    return error;
}

rtError_t ApiErrorDecorator::ReduceAsync(
    void* const dst, const void* const src, const uint64_t cnt, const rtRecudeKind_t kind, const rtDataType_t type,
    Stream* const stm, const rtTaskCfgInfo_t* const cfgInfo)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        dst, RT_ERROR_INVALID_VALUE, "Asynchronously performing the Reduce operation");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        src, RT_ERROR_INVALID_VALUE, "Asynchronously performing the Reduce operation");
    ZERO_RETURN_AND_MSG_OUTER_WITH_FUNC_DESC(cnt, "Asynchronously performing the Reduce operation");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        (kind >= RT_RECUDE_KIND_END) || (kind < RT_MEMCPY_SDMA_AUTOMATIC_ADD), RT_ERROR_INVALID_VALUE,
        "Asynchronously performing the Reduce operation", ReduceKindToString(kind), "kind",
        RtFmtMsg("[%d, %d)", RT_MEMCPY_SDMA_AUTOMATIC_ADD, RT_RECUDE_KIND_END));
    COND_RETURN_AND_MSG_OUTER(
        (kind == RT_MEMCPY_SDMA_AUTOMATIC_ADD) && (cnt > MAX_MEMCPY_SIZE_OF_D2D), RT_ERROR_INVALID_VALUE,
        ErrorCode::EE1011, "Asynchronously performing the Reduce operation", RtFmtMsg("%" PRIu64 " B", cnt), "cnt",
        RtFmtMsg(
            "If parameter kind equals RT_MEMCPY_SDMA_AUTOMATIC_ADD(10), the range of parameter cnt should be (0, "
            "%" PRIu64 "] B",
            MAX_MEMCPY_SIZE_OF_D2D));
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        (type >= RT_DATA_TYPE_END) || (type < RT_DATA_TYPE_FP32), RT_ERROR_INVALID_VALUE,
        "Asynchronously performing the Reduce operation", DataTypeToString(type), "type",
        "[" + std::to_string(RT_DATA_TYPE_FP32) + ", " + std::to_string(RT_DATA_TYPE_END) + ")");

    const rtError_t error = impl_->ReduceAsync(dst, src, cnt, kind, type, stm, cfgInfo);
    ERROR_RETURN(
        error, "Reduce async failed, count=%" PRIu64 " bytes, kind=%s, retCode=%#x.", cnt,
        ReduceKindToString(kind).c_str(), static_cast<uint32_t>(error));
    return error;
}

rtError_t ApiErrorDecorator::ReduceAsyncV2(
    void* const dst, const void* const src, const uint64_t cnt, const rtRecudeKind_t kind, const rtDataType_t type,
    Stream* const stm, void* const overflowAddr)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        dst, RT_ERROR_INVALID_VALUE, "Asynchronously performing the Reduce operation");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        src, RT_ERROR_INVALID_VALUE, "Asynchronously performing the Reduce operation");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        overflowAddr, RT_ERROR_INVALID_VALUE, "Asynchronously performing the Reduce operation");
    ZERO_RETURN_AND_MSG_OUTER_WITH_FUNC_DESC(cnt, "Asynchronously performing the Reduce operation");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        (kind != RT_MEMCPY_SDMA_AUTOMATIC_ADD), RT_ERROR_INVALID_VALUE,
        "Asynchronously performing the Reduce operation", ReduceKindToString(kind), "kind",
        ReduceKindToString(RT_MEMCPY_SDMA_AUTOMATIC_ADD));
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        (cnt > MAX_MEMCPY_SIZE_OF_D2D), RT_ERROR_INVALID_VALUE, "Asynchronously performing the Reduce operation",
        RtFmtMsg("%" PRIu64 " B", cnt), "cnt", RtFmtMsg("(0, %" PRIu64 "] B", MAX_MEMCPY_SIZE_OF_D2D));
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        (type >= RT_DATA_TYPE_END) || (type < RT_DATA_TYPE_FP32), RT_ERROR_INVALID_VALUE,
        "Asynchronously performing the Reduce operation", DataTypeToString(type), "type",
        "[" + std::to_string(RT_DATA_TYPE_FP32) + ", " + std::to_string(RT_DATA_TYPE_END) + ")");

    const rtError_t error = impl_->ReduceAsyncV2(dst, src, cnt, kind, type, stm, overflowAddr);
    ERROR_RETURN(
        error, "Reduce async v2 failed, count=%" PRIu64 " bytes, kind=%s, retCode=%#x.", cnt,
        ReduceKindToString(kind).c_str(), static_cast<uint32_t>(error));
    return error;
}

rtError_t ApiErrorDecorator::MemcpyBatch(
    void** dsts, void** srcs, size_t* sizes, size_t count, rtMemcpyBatchAttr* attrs, size_t* attrsIdxs, size_t numAttrs,
    size_t* failIdx)
{
    SetFailIndex(failIdx, SIZE_MAX);
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(dsts, RT_ERROR_INVALID_VALUE, "Batch synchronous memory copy");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(srcs, RT_ERROR_INVALID_VALUE, "Batch synchronous memory copy");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(sizes, RT_ERROR_INVALID_VALUE, "Batch synchronous memory copy");
    ZERO_RETURN_AND_MSG_OUTER_WITH_FUNC_DESC(count, "Batch synchronous memory copy");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(attrs, RT_ERROR_INVALID_VALUE, "Batch synchronous memory copy");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(attrsIdxs, RT_ERROR_INVALID_VALUE, "Batch synchronous memory copy");
    ZERO_RETURN_AND_MSG_OUTER_WITH_FUNC_DESC(numAttrs, "Batch synchronous memory copy");
    COND_RETURN_AND_MSG_OUTER(
        (numAttrs > count), RT_ERROR_INVALID_VALUE, ErrorCode::EE1017, "Batch synchronous memory copy",
        "numAttrs or count",
        RtFmtMsg("Parameter numAttrs %zu should be less than or equal to parameter count %zu", numAttrs, count));
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        (count > static_cast<size_t>(DEVMM_MEMCPY_BATCH_MAX_COUNT)), RT_ERROR_INVALID_VALUE,
        "Batch synchronous memory copy", count,
        "less than or equal to " + std::to_string(static_cast<size_t>(DEVMM_MEMCPY_BATCH_MAX_COUNT)));
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        (attrsIdxs[0] != 0U), RT_ERROR_INVALID_VALUE, "Batch synchronous memory copy", attrsIdxs[0], "0");
    for (size_t i = 1U; i < numAttrs; i++) {
        COND_RETURN_AND_MSG_OUTER(
            (attrsIdxs[i] <= attrsIdxs[i - 1U]), RT_ERROR_INVALID_VALUE, ErrorCode::EE1017,
            "Batch synchronous memory copy", RtFmtMsg("attrsIdxs[%zu] or attrsIdxs[%zu]", i, i - 1U),
            RtFmtMsg(
                "Each entry in attrsIdxs must be greater than the previous entry. Parameter attrsIdxs[%zu] is %zu, and "
                "attrsIdxs[%zu] is %zu",
                i, attrsIdxs[i], i - 1U, attrsIdxs[i - 1U]));
        COND_RETURN_AND_MSG_OUTER(
            (attrsIdxs[i] >= count), RT_ERROR_INVALID_VALUE, ErrorCode::EE1017, "Batch synchronous memory copy",
            RtFmtMsg("attrsIdxs[%zu] or count", i),
            RtFmtMsg(
                "Each entry in attrsIdxs must be less than the parameter count. Parameter attrsIdxs[%zu] is %zu, and "
                "count is %zu",
                i, attrsIdxs[i], count));
    }

    const rtError_t error = impl_->MemcpyBatch(dsts, srcs, sizes, count, attrs, attrsIdxs, numAttrs, failIdx);
    COND_RETURN_ERROR(
        (error != RT_ERROR_NONE) && (error != RT_ERROR_DRV_NOT_SUPPORT), error, "MemcpyBatch failed, retCode=%#x",
        static_cast<uint32_t>(error));
    return error;
}

rtError_t ApiErrorDecorator::MemcpyBatchAsync(
    void** const dsts, const size_t* const destMaxs, void** const srcs, const size_t* const sizes, const size_t count,
    const rtMemcpyBatchAttr* const attrs, const size_t* const attrsIdxs, const size_t numAttrs, size_t* const failIdx,
    Stream* const stm)
{
    SetFailIndex(failIdx, SIZE_MAX);
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(dsts, RT_ERROR_INVALID_VALUE, "Batch asynchronous memory copy");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(destMaxs, RT_ERROR_INVALID_VALUE, "Batch asynchronous memory copy");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(srcs, RT_ERROR_INVALID_VALUE, "Batch asynchronous memory copy");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(sizes, RT_ERROR_INVALID_VALUE, "Batch asynchronous memory copy");
    ZERO_RETURN_AND_MSG_OUTER_WITH_FUNC_DESC(count, "Batch asynchronous memory copy");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(attrs, RT_ERROR_INVALID_VALUE, "Batch asynchronous memory copy");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(attrsIdxs, RT_ERROR_INVALID_VALUE, "Batch asynchronous memory copy");
    ZERO_RETURN_AND_MSG_OUTER_WITH_FUNC_DESC(numAttrs, "Batch asynchronous memory copy");

    COND_RETURN_AND_MSG_OUTER(
        (numAttrs > count), RT_ERROR_INVALID_VALUE, ErrorCode::EE1017, "Batch asynchronous memory copy",
        "numAttrs or count",
        RtFmtMsg("Parameter numAttrs %zu should be less than or equal to parameter count %zu", numAttrs, count));

    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        (attrsIdxs[0] != 0U), RT_ERROR_INVALID_VALUE, "Batch asynchronous memory copy", attrsIdxs[0], "0");
    for (size_t i = 1U; i < numAttrs; i++) {
        COND_RETURN_AND_MSG_OUTER(
            (attrsIdxs[i] <= attrsIdxs[i - 1U]), RT_ERROR_INVALID_VALUE, ErrorCode::EE1017,
            "Batch asynchronous memory copy", RtFmtMsg("attrsIdxs[%zu] or attrsIdxs[%zu]", i, i - 1U),
            RtFmtMsg(
                "Each entry in attrsIdxs must be greater than the previous entry. Parameter attrsIdxs[%zu] is %zu,"
                " and attrsIdxs[%zu] is %zu",
                i, attrsIdxs[i], i - 1U, attrsIdxs[i - 1U]));
        COND_RETURN_AND_MSG_OUTER(
            (attrsIdxs[i] >= count), RT_ERROR_INVALID_VALUE, ErrorCode::EE1017, "Batch asynchronous memory copy",
            RtFmtMsg("attrsIdxs[%zu] or count", i),
            RtFmtMsg(
                "Each entry in attrsIdxs must be less than the parameter count. Parameter attrsIdxs[%zu] is %zu, and "
                "count is %zu",
                i, attrsIdxs[i], count));
    }
    COND_RETURN_WARN(
        (Runtime::Instance()->GetConnectUbFlag()) && IsStreamBindWithSubModel(stm), RT_ERROR_FEATURE_NOT_SUPPORT,
        "Asynchronous batch memory copy is not supported on a stream bound to a subgraph when UB is connected.");
    return impl_->MemcpyBatchAsync(dsts, destMaxs, srcs, sizes, count, attrs, attrsIdxs, numAttrs, failIdx, stm);
}

} // namespace runtime
} // namespace cce
