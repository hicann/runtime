/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "stream.hpp"
#include "runtime_task_manager.h"
#include "runtime_dump_task.h"

namespace cce {
namespace runtime {
#if F_DESC("DataDumpLoadInfoTask")
rtError_t DataDumpLoadInfoTaskInit(
    TaskInfo* taskInfo, const void* const dumpInfoPtr, const uint32_t len, const uint16_t kernelType)
{
    TaskCommonInfoInit(taskInfo);
    taskInfo->type = TS_TASK_TYPE_DATADUMP_LOADINFO;
    taskInfo->typeName = "DATADUMP_LOADINFO";
    taskInfo->u.dataDumpLoadInfoTask.dumpInfo = RtPtrToValue(dumpInfoPtr);
    taskInfo->u.dataDumpLoadInfoTask.length = len;
    taskInfo->u.dataDumpLoadInfoTask.kernelType = kernelType;
    RT_LOG(
        RT_LOG_DEBUG, "data dump loadinfo, stream_id=%d, task_id=%hu, length=%u bytes, flag=%u, task_type=%d(%s)",
        taskInfo->stream->Id_(), taskInfo->id, len, kernelType, static_cast<int32_t>(taskInfo->type),
        taskInfo->typeName);

    return RT_ERROR_NONE;
}

void ToCommandBodyForDataDumpLoadInfoTask(TaskInfo* taskInfo, rtCommand_t* const command)
{
    command->u.dataDumpLoadInfoTask.dumpInfoPtr = taskInfo->u.dataDumpLoadInfoTask.dumpInfo;
    command->u.dataDumpLoadInfoTask.length = taskInfo->u.dataDumpLoadInfoTask.length;
}

void SetStarsResultForDataDumpLoadInfoTask(TaskInfo* taskInfo, const rtCqReport_t& logicCq)
{
    if ((logicCq.errorType & RT_STARS_EXIST_ERROR) != 0U) {
        Stream* const reportStream = GetReportStream(taskInfo->stream);
        taskInfo->errorCode = logicCq.errorCode;
        STREAM_REPORT_ERR_MSG(
            reportStream, ERR_MODULE_AICPU, "An error occurred in the AI CPU task, retCode=%#x.", taskInfo->errorCode);
    }
}

#endif

#if F_DESC("NopTask")
rtError_t NopTaskInit(TaskInfo* taskInfo)
{
    TaskCommonInfoInit(taskInfo);
    taskInfo->type = TS_TASK_TYPE_NOP;
    taskInfo->typeName = "NOP";
    return RT_ERROR_NONE;
}

void ToCommandForNopTask(TaskInfo* const taskInfo, rtCommand_t* const command)
{
    UNUSED(taskInfo);
    UNUSED(command);

    return;
}
#endif

#if F_DESC("AicpuInfoLoadTask")
rtError_t AicpuInfoLoadTaskInit(TaskInfo* taskInfo, const void* const aicpuInfo, const uint32_t len)
{
    TaskCommonInfoInit(taskInfo);
    taskInfo->type = TS_TASK_TYPE_AICPU_INFO_LOAD;
    taskInfo->typeName = "AICPU_LOADINFO";
    taskInfo->u.aicpuInfoLoadTask.aicpuInfo = RtPtrToValue(aicpuInfo);
    taskInfo->u.aicpuInfoLoadTask.length = len;
    RT_LOG(
        RT_LOG_DEBUG, "aicpu task load info, stream_id=%d, task_id=%hu, length=%u bytes, task_type=%d(%s)",
        taskInfo->stream->Id_(), taskInfo->id, len, static_cast<int32_t>(taskInfo->type), taskInfo->typeName);

    return RT_ERROR_NONE;
}

void ToCommandBodyForAicpuInfoLoadTask(TaskInfo* taskInfo, rtCommand_t* const command)
{
    command->u.aicpuInfoLoadTask.aicpuInfoPtr = taskInfo->u.aicpuInfoLoadTask.aicpuInfo;
    command->u.aicpuInfoLoadTask.length = taskInfo->u.aicpuInfoLoadTask.length;
}

void SetStarsResultForAicpuInfoLoadTask(TaskInfo* taskInfo, const rtCqReport_t& logicCq)
{
    if ((logicCq.errorType & RT_STARS_EXIST_ERROR) != 0U) {
        Stream* const reportStream = GetReportStream(taskInfo->stream);
        taskInfo->errorCode = logicCq.errorCode;
        STREAM_REPORT_ERR_MSG(
            reportStream, ERR_MODULE_AICPU, "An error occurred in the AI CPU task, retCode=%#x.", taskInfo->errorCode);
    }
}
#endif

} // namespace runtime
} // namespace cce
