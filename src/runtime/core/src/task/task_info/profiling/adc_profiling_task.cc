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
#include "device.hpp"
#include "profiler_c.hpp"
#include "stream.hpp"
#include "task.hpp"
#include "profiling_task.h"
#include "debug_task.h"

namespace cce {
namespace runtime {

#if F_DESC("MdcProfTask")
rtError_t AdcProfTaskInit(TaskInfo* const taskInfo, const uint64_t address, const uint32_t len)
{
    AdcProfTaskInfo* adcProfTaskInfo = &(taskInfo->u.adcProfTaskInfo);
    TaskCommonInfoInit(taskInfo);

    taskInfo->type = TS_TASK_TYPE_ADCPROF;
    taskInfo->typeName = "ADC_PROF";
    adcProfTaskInfo->addr = address;
    adcProfTaskInfo->length = len;

    return RT_ERROR_NONE;
}

void ToCommandBodyForAdcProfTask(TaskInfo* const taskInfo, rtCommand_t* const command)
{
    rtError_t error;
    uint64_t offset = 0UL;
    AdcProfTaskInfo* adcProfTaskInfo = &(taskInfo->u.adcProfTaskInfo);
    Stream* const stream = taskInfo->stream;
    Driver* const driver = taskInfo->stream->Device_()->Driver_();
    const uint64_t addr = adcProfTaskInfo->addr;

    error = driver->MemAddressTranslate(static_cast<int32_t>(stream->Device_()->Id_()), addr, &offset);
    COND_RETURN_VOID(error != RT_ERROR_NONE, "MdcProfTask address retCode=%#x, addr=%#" PRIx64 "", error, addr);

    RT_LOG(RT_LOG_INFO, "MdcProfTask offset=%#" PRIx64 ", virtual addr=%#" PRIx64 "", offset, addr);

    command->u.mdcProfTask.profAddr = offset;
    command->u.mdcProfTask.length = adcProfTaskInfo->length;
}

rtError_t AdcProfiler(Stream* const stm, const uint64_t addr, const uint32_t length)
{
    Device* const device = stm->Device_();
    TaskInfo submitTask = {};
    rtError_t errorReason;
    TaskInfo* rtMdcProfTask = stm->AllocTask(&submitTask, TS_TASK_TYPE_ADCPROF, errorReason);
    NULL_PTR_RETURN_MSG(rtMdcProfTask, errorReason);

    rtError_t error = AdcProfTaskInit(rtMdcProfTask, addr, length);
    if (error != RT_ERROR_NONE) {
        goto ERROR_RECYCLE;
    }

    error = device->SubmitTask(rtMdcProfTask);
    if (error != RT_ERROR_NONE) {
        RT_LOG_INNER_MSG(RT_LOG_ERROR, "Failed to submit mdc profiling task, retCode=%#x.", error);
        goto ERROR_RECYCLE;
    }

    error = stm->Synchronize();
    return error;

ERROR_RECYCLE:
    (void)device->GetTaskFactory()->Recycle(rtMdcProfTask);
    return error;
}
#endif

} // namespace runtime
} // namespace cce
