/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "common/api_enum_log.hpp"
#include "stream.hpp"
#include "davinci_kernel_task.h"
#include "runtime.hpp"
#include "context.hpp"
#include "stub_task.hpp"
#include "error_code.h"
#include "runtime_task_manager.h"
#include "model_to_aicpu_task.h"
#include "task_info.hpp"
#include "task.hpp"

namespace cce {
namespace runtime {

#if F_DESC("ModelToAicpuTask")

static const char* AicpuModelCmdName(const uint32_t type)
{
    switch (type) {
        case TS_AICPU_MODEL_LOAD:
            return "TS_AICPU_MODEL_LOAD";
        case TS_AICPU_MODEL_EXECUTE:
            return "TS_AICPU_MODEL_EXECUTE";
        case TS_AICPU_MODEL_DESTROY:
            return "TS_AICPU_MODEL_DESTROY";
        case TS_AICPU_MODEL_ABORT:
            return "TS_AICPU_MODEL_ABORT";
        case TS_AICPU_MODEL_RESERVED:
            return "TS_AICPU_MODEL_RESERVED";
        default:
            return "UNKNOWN";
    }
}

rtError_t ModelToAicpuTaskInit(
    TaskInfo* taskInfo, const uint32_t modelIndex, const uint32_t controlType, const uint32_t exeFlag,
    const uint64_t modelPtr)
{
    TaskCommonInfoInit(taskInfo);
    taskInfo->typeName = "MODEL_TO_AICPU";
    taskInfo->type = TS_TASK_TYPE_MODEL_TO_AICPU;
    taskInfo->u.modelToAicpuTask.modelId = modelIndex;
    taskInfo->u.modelToAicpuTask.cmdType = controlType;
    taskInfo->u.modelToAicpuTask.executorFlag = exeFlag;
    taskInfo->u.modelToAicpuTask.modelArgPtr = modelPtr;
    RT_LOG(
        RT_LOG_DEBUG,
        "Create model to aicpu task,model_id=%u,executor flag=%u,"
        "cmd_type=" RT_ENUM_LOG_FORMAT("%u") ",stream_id=%d, task_id=%u, task_type=%d(%s).",
        taskInfo->u.modelToAicpuTask.modelId, taskInfo->u.modelToAicpuTask.executorFlag,
        RT_ENUM_LOG_VALUE(
            taskInfo->u.modelToAicpuTask.cmdType, TsAicpuModelCmdToString(taskInfo->u.modelToAicpuTask.cmdType)),
        taskInfo->stream->Id_(), static_cast<uint32_t>(taskInfo->id), static_cast<int32_t>(taskInfo->type),
        taskInfo->typeName);
    return RT_ERROR_NONE;
}

void ToCmdBodyForModelToAicpuTask(TaskInfo* taskInfo, rtCommand_t* const command)
{
    command->u.modelToAicpuTask.modelId = taskInfo->u.modelToAicpuTask.modelId;
    command->u.modelToAicpuTask.cmdType = taskInfo->u.modelToAicpuTask.cmdType;
    command->u.modelToAicpuTask.executorFlag = taskInfo->u.modelToAicpuTask.executorFlag;
    command->u.modelToAicpuTask.modelArgPtr = taskInfo->u.modelToAicpuTask.modelArgPtr;
}

void PrintErrorInfoForModelToAicpuTask(TaskInfo* taskInfo, const uint32_t devId)
{
    const uint32_t taskId = taskInfo->id;
    const int32_t streamId = taskInfo->stream->Id_();
    Stream* const reportStream = GetReportStream(taskInfo->stream);
    STREAM_REPORT_ERR_MSG(
        reportStream, ERR_MODULE_AICPU,
        "ModelToAicpu task execution failed, device_id=%u, stream_id=%d, %s=%u, flip_num=%hu, "
        "model_id=%u, cmd_type=%s(%u), executor_flag=%u.",
        devId, streamId, TaskIdDesc(), taskId, taskInfo->flipNum, taskInfo->u.modelToAicpuTask.modelId,
        AicpuModelCmdName(taskInfo->u.modelToAicpuTask.cmdType), taskInfo->u.modelToAicpuTask.cmdType,
        taskInfo->u.modelToAicpuTask.executorFlag);
}

void DoCompleteSuccForModelToAicpuTask(TaskInfo* taskInfo, const uint32_t devId)
{
    if (unlikely(taskInfo->errorCode != static_cast<uint32_t>(RT_ERROR_NONE))) {
        RT_LOG(
            RT_LOG_ERROR, "Model to aicpu task process error,retCode=%#x, [%s].", taskInfo->errorCode,
            GetTsErrCodeDesc(taskInfo->errorCode));
        taskInfo->stream->SetErrCode(taskInfo->errorCode);
        PrintErrorInfoForModelToAicpuTask(taskInfo, devId);

        Stream* const stream = taskInfo->stream;
        TaskFailCallBack(
            static_cast<uint32_t>(stream->Id_()), static_cast<uint32_t>(taskInfo->id), taskInfo->tid,
            taskInfo->errorCode, stream->Device_());
    }
}

void SetStarsResultForModelToAicpuTask(TaskInfo* taskInfo, const rtCqReport_t& logicCq)
{
    if ((logicCq.errorType & RT_STARS_EXIST_ERROR) != 0U) {
        uint32_t aicpuErrMap[] = {TS_ERROR_AICPU_MODEL_RSP_ERR, TS_ERROR_AICPU_MODEL_RSP_ERR, TS_ERROR_AICPU_TIMEOUT,
                                  TS_ERROR_AICPU_MODEL_RSP_ERR, TS_ERROR_AICPU_MODEL_RSP_ERR, logicCq.errorCode};
        const uint32_t errorIndex = static_cast<uint32_t>(BitScan(static_cast<uint64_t>(logicCq.errorType)));
        const uint32_t cmdType = taskInfo->u.modelToAicpuTask.cmdType;
        if ((cmdType == TS_AICPU_MODEL_LOAD) || (cmdType == TS_AICPU_MODEL_EXECUTE) ||
            (cmdType == TS_AICPU_MODEL_DESTROY)) {
            taskInfo->errorCode = aicpuErrMap[errorIndex];
            RT_LOG(
                RT_LOG_ERROR,
                "aicpu model cmdType=%s(%u),errorCode=%u,logicCq:err=%u,errCode=%u,model_id=%u,"
                " stream_id=%hu,task_id=%hu",
                AicpuModelCmdName(cmdType), cmdType, taskInfo->errorCode, logicCq.errorType, logicCq.errorCode,
                taskInfo->u.modelToAicpuTask.modelId, taskInfo->stream->Id_(), taskInfo->id);
        }
    }
}

#endif

} // namespace runtime
} // namespace cce
