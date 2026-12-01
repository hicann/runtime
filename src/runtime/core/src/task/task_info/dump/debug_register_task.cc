/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include <cinttypes>
#include "stream.hpp"
#include "runtime_dump_task.h"
#include "error_message_manage.hpp"

namespace cce {
namespace runtime {

#if F_DESC("DebugRegisterTask")
rtError_t DebugRegisterTaskInit(
    TaskInfo* taskInfo, const uint32_t mdlId, const void* const address, const uint32_t curFlag)
{
    TaskCommonInfoInit(taskInfo);
    taskInfo->u.debugRegisterTask.addr = RtPtrToValue(address);
    auto dev = taskInfo->stream->Device_();
    rtError_t error = RT_ERROR_NONE;
    if (!dev->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_TASK_DEBUG_REGISTER_WITH_VA_ADDR)) {
        uint64_t pptr;
        error = dev->Driver_()->MemAddressTranslate(static_cast<int32_t>(dev->Id_()), RtPtrToValue(address), &pptr);
        COND_RETURN_ERROR((error != RT_ERROR_NONE), error, "Convert memory from virtual to dma physical failed.");
        RT_LOG(RT_LOG_DEBUG, "pptr offset=%#" PRIx64 ".", pptr);
        taskInfo->u.debugRegisterTask.addr = pptr;
    } else {
        rtPtrAttributes_t attributes;
        error = dev->Driver_()->PtrGetAttributes(address, &attributes);
        COND_RETURN_ERROR_MSG_INNER(
            (error != RT_ERROR_NONE) || (attributes.location.type != RT_MEMORY_LOC_DEVICE),
            RT_ERROR_DEBUG_REGISTER_FAILED, "address=0x%" PRIx64 " is unexpected, device_id=%u, error=%#x.",
            taskInfo->u.debugRegisterTask.addr, dev->Id_(), static_cast<uint32_t>(error));
    }

    taskInfo->type = TS_TASK_TYPE_DEBUG_REGISTER;
    taskInfo->typeName = "DEBUG_REGISTER";
    taskInfo->u.debugRegisterTask.modelId = mdlId;
    taskInfo->u.debugRegisterTask.flag = curFlag;

    return RT_ERROR_NONE;
}

void ToCommandBodyForDebugRegisterTask(TaskInfo* taskInfo, rtCommand_t* const command)
{
    command->u.debugRegisterTask.addr = taskInfo->u.debugRegisterTask.addr;
    RT_LOG(RT_LOG_DEBUG, "command->u.debugRegisterTask.addr=%#" PRIx64 ".", command->u.debugRegisterTask.addr);
    command->u.debugRegisterTask.modelId = taskInfo->u.debugRegisterTask.modelId;
    command->u.debugRegisterTask.flag = taskInfo->u.debugRegisterTask.flag;
}

#endif

#if F_DESC("DebugUnRegisterTask")
rtError_t DebugUnRegisterTaskInit(TaskInfo* taskInfo, const uint32_t mdlId)
{
    TaskCommonInfoInit(taskInfo);
    taskInfo->type = TS_TASK_TYPE_DEBUG_UNREGISTER;
    taskInfo->typeName = "DEBUG_UNREGISTER";
    taskInfo->u.debugUnRegisterTask.modelId = mdlId;
    return RT_ERROR_NONE;
}

void ToCommandBodyForDebugUnRegisterTask(TaskInfo* taskInfo, rtCommand_t* const command)
{
    command->u.debugUnRegisterTask.modelId = taskInfo->u.debugUnRegisterTask.modelId;
}

#endif

#if F_DESC("DebugRegisterForStreamTask")
rtError_t DebugRegisterForStreamTaskInit(
    TaskInfo* taskInfo, const uint32_t stmId, const void* const address, const uint32_t curFlag)
{
    TaskCommonInfoInit(taskInfo);
    taskInfo->u.debugRegisterForStreamTask.addr = RtPtrToValue(address);
    auto dev = taskInfo->stream->Device_();
    rtError_t error = RT_ERROR_NONE;
    if (!dev->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_TASK_DEBUG_REGISTER_WITH_VA_ADDR)) {
        uint64_t pptr = 0ULL;
        error = dev->Driver_()->MemAddressTranslate(static_cast<int32_t>(dev->Id_()), RtPtrToValue(address), &pptr);
        COND_RETURN_ERROR(
            (error != RT_ERROR_NONE), error, "Convert memory address from virtual to dma physical failed.");
        RT_LOG(RT_LOG_DEBUG, "pptr offset=%#" PRIx64, pptr);
        taskInfo->u.debugRegisterForStreamTask.addr = pptr;
    } else {
        rtPtrAttributes_t attributes;
        error = dev->Driver_()->PtrGetAttributes(address, &attributes);
        COND_RETURN_ERROR_MSG_INNER(
            (error != RT_ERROR_NONE) || (attributes.location.type != RT_MEMORY_LOC_DEVICE),
            RT_ERROR_DEBUG_REGISTER_FAILED, "address=0x%" PRIx64 " is unexpected, device_id=%u, error=%#x.",
            taskInfo->u.debugRegisterForStreamTask.addr, dev->Id_(), static_cast<uint32_t>(error));
    }

    taskInfo->type = TS_TASK_TYPE_DEBUG_REGISTER_FOR_STREAM;
    taskInfo->typeName = "DEBUG_REGISTER_FOR_STREAM";
    taskInfo->u.debugRegisterForStreamTask.streamId = stmId;
    taskInfo->u.debugRegisterForStreamTask.flag = curFlag;

    return RT_ERROR_NONE;
}

void ToCommandBodyForDebugRegisterForStreamTask(TaskInfo* taskInfo, rtCommand_t* const command)
{
    command->u.debugRegisterForStreamTask.addr = taskInfo->u.debugRegisterForStreamTask.addr;
    RT_LOG(RT_LOG_DEBUG, "command->u.debugRegisterTask.addr=%#" PRIx64, command->u.debugRegisterForStreamTask.addr);
    command->u.debugRegisterForStreamTask.streamId = taskInfo->u.debugRegisterForStreamTask.streamId;
    command->u.debugRegisterForStreamTask.flag = taskInfo->u.debugRegisterForStreamTask.flag;
}

#endif

#if F_DESC("DebugUnRegisterForStreamTask")

rtError_t DebugUnRegisterForStreamTaskInit(TaskInfo* taskInfo, const uint32_t stmId)
{
    TaskCommonInfoInit(taskInfo);
    taskInfo->typeName = "DEBUG_UNREGISTER_FOR_STREAM";
    taskInfo->type = TS_TASK_TYPE_DEBUG_UNREGISTER_FOR_STREAM;
    taskInfo->u.debugUnRegisterForStreamTask.streamId = stmId;
    return RT_ERROR_NONE;
}

void ToCmdBodyForDebugUnRegisterForStreamTask(TaskInfo* taskInfo, rtCommand_t* const command)
{
    command->u.debugUnRegisterForStreamTask.streamId = taskInfo->u.debugUnRegisterForStreamTask.streamId;
}
#endif

} // namespace runtime
} // namespace cce
