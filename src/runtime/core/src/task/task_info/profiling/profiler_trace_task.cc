/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "profiling_task.h"
#include "debug_task.h"

namespace cce {
namespace runtime {

#if F_DESC("ProfilerTraceTask")
rtError_t ProfilerTraceTaskInit(TaskInfo* taskInfo, const uint64_t id, const bool notifyFlag, const uint32_t flags)
{
    UNUSED(flags);
    TaskCommonInfoInit(taskInfo);
    taskInfo->type = TS_TASK_TYPE_PROFILER_TRACE;
    taskInfo->typeName = "PROFILER_TRACE";
    taskInfo->u.profilertraceTask.profilerTraceId = id;
    taskInfo->u.profilertraceTask.notify = (notifyFlag) ? 1U : 0U;

    return RT_ERROR_NONE;
}

void ToCommandBodyForProfilerTraceTask(TaskInfo* taskInfo, rtCommand_t* const command)
{
    command->u.profilertraceTask.profilerTraceId = static_cast<uint64_t>(taskInfo->u.profilertraceTask.profilerTraceId);
    command->u.profilertraceTask.notify = static_cast<uint8_t>(taskInfo->u.profilertraceTask.notify);
}
#endif

} // namespace runtime
} // namespace cce
