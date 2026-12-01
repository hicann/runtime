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
#include "profiling_task.h"
#include "debug_task.h"

namespace cce {
namespace runtime {

#if F_DESC("OnlineProfEnableTask")
rtError_t OnlineProfEnableTaskInit(TaskInfo* const taskInfo, const uint64_t onlineProfilingAddr)
{
    OnlineProfEnableTaskInfo* onlineProfEnableTaskInfo = &(taskInfo->u.onlineProfEnableTaskInfo);
    TaskCommonInfoInit(taskInfo);

    taskInfo->type = TS_TASK_TYPE_ONLINEPROF_START;
    taskInfo->typeName = "ONLINE_PROF_ENABLE";
    onlineProfEnableTaskInfo->onlineProfAddr = onlineProfilingAddr;
    return RT_ERROR_NONE;
}

void ToCommandBodyForOnlineProfEnableTask(TaskInfo* const taskInfo, rtCommand_t* const command)
{
    OnlineProfEnableTaskInfo* onlineProfEnableTaskInfo = &(taskInfo->u.onlineProfEnableTaskInfo);
    Stream* const stream = taskInfo->stream;
    Driver* const driver = taskInfo->stream->Device_()->Driver_();

    uint64_t onlineProfPhyAddr = 0UL;
    RT_LOG(RT_LOG_DEBUG, "Online profiling address=%#" PRIx64, onlineProfEnableTaskInfo->onlineProfAddr);
    const rtError_t error = driver->MemAddressTranslate(
        static_cast<int32_t>(stream->Device_()->Id_()), onlineProfEnableTaskInfo->onlineProfAddr, &onlineProfPhyAddr);
    COND_RETURN_VOID(
        error != RT_ERROR_NONE, "Failed to translate the virtual address to a physical address, retCode=%#x.", error);
    RT_LOG(
        RT_LOG_INFO, "Online profiling address=%#" PRIx64 ", physical address=%#" PRIx64,
        onlineProfEnableTaskInfo->onlineProfAddr, onlineProfPhyAddr);

    command->u.onlineProfStartTask.onlineProfAddr = onlineProfPhyAddr;
    command->u.onlineProfStartTask.virAddr = MAX_UINT32_NUM;
}
#endif

#if F_DESC("OnlineProfDisableTask")
rtError_t OnlineProfDisableTaskInit(TaskInfo* const taskInfo, const uint64_t onlineProfilingAddr)
{
    OnlineProfDisableTaskInfo* onlineProfDisableTaskInfo = &(taskInfo->u.onlineProfDisableTaskInfo);
    TaskCommonInfoInit(taskInfo);

    taskInfo->type = TS_TASK_TYPE_ONLINEPROF_STOP;
    taskInfo->typeName = "ONLINE_PROF_DISABLE";

    onlineProfDisableTaskInfo->onlineProfAddr = onlineProfilingAddr;
    return RT_ERROR_NONE;
}

void ToCommandBodyForOnlineProfDisableTask(TaskInfo* const taskInfo, rtCommand_t* const command)
{
    OnlineProfDisableTaskInfo* onlineProfDisableTaskInfo = &(taskInfo->u.onlineProfDisableTaskInfo);

    command->u.onlineProfStopTask.onlineProfAddr = onlineProfDisableTaskInfo->onlineProfAddr;
}
#endif

} // namespace runtime
} // namespace cce
