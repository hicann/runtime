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
#include "error_message_manage.hpp"
#include "securec.h"

namespace cce {
namespace runtime {

#if F_DESC("DynamicProfilingEnableTask")
rtError_t DynamicProfilingEnableTaskInit(
    TaskInfo* const taskInfo, const uint64_t processId, const rtProfCfg_t* const profCfg)
{
    ProfilingEnableTaskInfo* profilingEnableTaskInfo = &(taskInfo->u.profilingEnableTaskInfo);
    TaskCommonInfoInit(taskInfo);

    taskInfo->type = TS_TASK_TYPE_PROFILER_DYNAMIC_ENABLE;
    taskInfo->typeName = "PROF_ENABLE"; // PROF_ENABLE: Enable dynamic or normal profiling capabilities

    for (uint8_t& item : profilingEnableTaskInfo->eventMuxConfig) {
        item = 0U;
    }

    profilingEnableTaskInfo->pid = processId;
    const errno_t ret = memcpy_s(
        profilingEnableTaskInfo->eventMuxConfig, static_cast<size_t>(M_PROF_EVEID_NUM), profCfg->eventId,
        static_cast<size_t>(M_PROF_EVEID_NUM));
    COND_RETURN_ERROR_MSG_CALL(
        ERR_MODULE_SYSTEM, ret != EOK, RT_ERROR_SEC_HANDLE,
        "Failed to call memcpy_s to copy profCfg->eventId, src=%p, dest=%p, dest_max=%u, count=%u, retCode=%#x.",
        profCfg->eventId, profilingEnableTaskInfo->eventMuxConfig, M_PROF_EVEID_NUM, M_PROF_EVEID_NUM, ret);
    profilingEnableTaskInfo->startCycle = profCfg->profStartCyc;
    profilingEnableTaskInfo->stopCycle = profCfg->profStopCyc;
    profilingEnableTaskInfo->userDefinedEnable = profCfg->isUsrDefProfEn;
    profilingEnableTaskInfo->isRtsProfEn = profCfg->isRtsProfEn;
    profilingEnableTaskInfo->isTaskBasedProfEn = profCfg->isTaskBasedProfEn;
    profilingEnableTaskInfo->isProfLogEn = profCfg->isProfLogEn;
    profilingEnableTaskInfo->isHwtsLogEn = profCfg->isHwtsLogEn;
    profilingEnableTaskInfo->reserved = 0U;
    return RT_ERROR_NONE;
}

void ToCommandBodyForDynamicProfilingEnableTask(TaskInfo* const taskInfo, rtCommand_t* const command)
{
    ProfilingEnableTaskInfo* profilingEnableTaskInfo = &(taskInfo->u.profilingEnableTaskInfo);

    command->u.profilingEnable.pid = profilingEnableTaskInfo->pid;
    const errno_t ret = memcpy_s(
        command->u.profilingEnable.eventMuxConfig, static_cast<size_t>(M_PROF_EVEID_NUM),
        profilingEnableTaskInfo->eventMuxConfig, static_cast<size_t>(M_PROF_EVEID_NUM));
    COND_AND_MSG_INNER(
        ret != EOK,
        "Failed to call memcpy_s to copy profilingEnableTaskInfo->eventMuxConfig, src=%p, dest=%p,"
        " dest_max=%u, count=%u, retCode=%#x.",
        profilingEnableTaskInfo->eventMuxConfig, command->u.profilingEnable.eventMuxConfig, M_PROF_EVEID_NUM,
        M_PROF_EVEID_NUM, ret);
    command->u.profilingEnable.startCycle = profilingEnableTaskInfo->startCycle;
    command->u.profilingEnable.stopCycle = profilingEnableTaskInfo->stopCycle;
    command->u.profilingEnable.userDefinedEnable = profilingEnableTaskInfo->userDefinedEnable;
    command->u.profilingEnable.isTimelineProfEn = profilingEnableTaskInfo->isRtsProfEn;
    command->u.profilingEnable.isTaskBasedProfEn = profilingEnableTaskInfo->isTaskBasedProfEn;
    command->u.profilingEnable.isProfLogEn = profilingEnableTaskInfo->isProfLogEn;
    command->u.profilingEnable.isHwtsLogEn = profilingEnableTaskInfo->isHwtsLogEn;
}
#endif

#if F_DESC("DynamicProfilingDisableTask")
rtError_t DynamicProfilingDisableTaskInit(
    TaskInfo* const taskInfo, const uint64_t processId, const rtProfCfg_t* const profCfg)
{
    ProfilingDisableTaskInfo* profilingDisableTaskInfo = &(taskInfo->u.profilingDisableTaskInfo);
    TaskCommonInfoInit(taskInfo);

    taskInfo->type = TS_TASK_TYPE_PROFILER_DYNAMIC_DISABLE;
    taskInfo->typeName = "PROF_DISABLE"; // PROF_DISABLE: Disable dynamic or normal profiling capabilities

    profilingDisableTaskInfo->pid = processId;
    profilingDisableTaskInfo->isRtsProfEn = profCfg->isRtsProfEn;
    profilingDisableTaskInfo->isTaskBasedProfEn = profCfg->isTaskBasedProfEn;
    profilingDisableTaskInfo->isProfLogEn = profCfg->isProfLogEn;
    profilingDisableTaskInfo->isHwtsLogEn = profCfg->isHwtsLogEn;
    return RT_ERROR_NONE;
}

void ToCommandBodyForDynamicProfilingDisableTask(TaskInfo* const taskInfo, rtCommand_t* const command)
{
    ProfilingDisableTaskInfo* profilingDisableTaskInfo = &(taskInfo->u.profilingDisableTaskInfo);

    command->u.profilingDisable.pid = profilingDisableTaskInfo->pid;
    command->u.profilingDisable.isTimelineProfDis = profilingDisableTaskInfo->isRtsProfEn;
    command->u.profilingDisable.isTaskBasedProfDis = profilingDisableTaskInfo->isTaskBasedProfEn;
    command->u.profilingDisable.isProfLogDis = profilingDisableTaskInfo->isProfLogEn;
    command->u.profilingDisable.isHwtsLogDis = profilingDisableTaskInfo->isHwtsLogEn;
}
#endif

#if F_DESC("ProfilingEnableTask")
rtError_t ProfilingEnableTaskInit(TaskInfo* const taskInfo, const uint64_t processId, const rtProfCfg_t* const profCfg)
{
    ProfilingEnableTaskInfo* profilingEnableTaskInfo = &(taskInfo->u.profilingEnableTaskInfo);
    TaskCommonInfoInit(taskInfo);

    taskInfo->type = TS_TASK_TYPE_PROFILING_ENABLE;
    taskInfo->typeName = "PROFILING_ENABLE";

    for (uint8_t& item : profilingEnableTaskInfo->eventMuxConfig) {
        item = 0U;
    }

    profilingEnableTaskInfo->pid = processId;
    const errno_t ret = memcpy_s(
        profilingEnableTaskInfo->eventMuxConfig, static_cast<size_t>(M_PROF_EVEID_NUM), profCfg->eventId,
        static_cast<size_t>(M_PROF_EVEID_NUM));
    COND_RETURN_ERROR_MSG_CALL(
        ERR_MODULE_SYSTEM, ret != EOK, RT_ERROR_SEC_HANDLE,
        "Failed to call memcpy_s to copy profCfg->eventId, src=%p, dest=%p, dest_max=%u, count=%u, retCode=%#x.",
        profCfg->eventId, profilingEnableTaskInfo->eventMuxConfig, M_PROF_EVEID_NUM, M_PROF_EVEID_NUM, ret);
    profilingEnableTaskInfo->startCycle = profCfg->profStartCyc;
    profilingEnableTaskInfo->stopCycle = profCfg->profStopCyc;
    profilingEnableTaskInfo->userDefinedEnable = profCfg->isUsrDefProfEn;
    profilingEnableTaskInfo->isRtsProfEn = profCfg->isRtsProfEn;
    profilingEnableTaskInfo->isTaskBasedProfEn = profCfg->isTaskBasedProfEn;
    profilingEnableTaskInfo->isProfLogEn = profCfg->isProfLogEn;
    profilingEnableTaskInfo->isHwtsLogEn = profCfg->isHwtsLogEn;
    profilingEnableTaskInfo->reserved = 0U;
    return RT_ERROR_NONE;
}

void ToCommandBodyForProfilingEnableTask(TaskInfo* const taskInfo, rtCommand_t* const command)
{
    ProfilingEnableTaskInfo* profilingEnableTaskInfo = &(taskInfo->u.profilingEnableTaskInfo);

    command->u.profilingEnable.pid = profilingEnableTaskInfo->pid;
    const errno_t ret = memcpy_s(
        command->u.profilingEnable.eventMuxConfig, static_cast<size_t>(M_PROF_EVEID_NUM),
        profilingEnableTaskInfo->eventMuxConfig, static_cast<size_t>(M_PROF_EVEID_NUM));
    COND_AND_MSG_INNER(
        ret != EOK,
        "Failed to call memcpy_s to copy profilingEnableTaskInfo->eventMuxConfig, src=%p, dest=%p,"
        " dest_max=%u, count=%u, retCode=%#x.",
        profilingEnableTaskInfo->eventMuxConfig, command->u.profilingEnable.eventMuxConfig, M_PROF_EVEID_NUM,
        M_PROF_EVEID_NUM, ret);
    command->u.profilingEnable.startCycle = profilingEnableTaskInfo->startCycle;
    command->u.profilingEnable.stopCycle = profilingEnableTaskInfo->stopCycle;
    command->u.profilingEnable.userDefinedEnable = profilingEnableTaskInfo->userDefinedEnable;
    command->u.profilingEnable.isTimelineProfEn = profilingEnableTaskInfo->isRtsProfEn;
    command->u.profilingEnable.isTaskBasedProfEn = profilingEnableTaskInfo->isTaskBasedProfEn;
    command->u.profilingEnable.isProfLogEn = profilingEnableTaskInfo->isProfLogEn;
    command->u.profilingEnable.isHwtsLogEn = profilingEnableTaskInfo->isHwtsLogEn;
}
#endif

#if F_DESC("ProfilingDisableTask")
rtError_t ProfilingDisableTaskInit(TaskInfo* const taskInfo, const uint64_t processId, const rtProfCfg_t* const profCfg)
{
    ProfilingDisableTaskInfo* profilingDisableTaskInfo = &(taskInfo->u.profilingDisableTaskInfo);
    TaskCommonInfoInit(taskInfo);

    taskInfo->type = TS_TASK_TYPE_PROFILING_DISABLE;
    taskInfo->typeName = "PROFILING_DISABLE";

    profilingDisableTaskInfo->pid = processId;
    profilingDisableTaskInfo->isRtsProfEn = profCfg->isRtsProfEn;
    profilingDisableTaskInfo->isTaskBasedProfEn = profCfg->isTaskBasedProfEn;
    profilingDisableTaskInfo->isProfLogEn = profCfg->isProfLogEn;
    profilingDisableTaskInfo->isHwtsLogEn = profCfg->isHwtsLogEn;
    return RT_ERROR_NONE;
}

void ToCommandBodyForProfilingDisableTask(TaskInfo* const taskInfo, rtCommand_t* const command)
{
    ProfilingDisableTaskInfo* profilingDisableTaskInfo = &(taskInfo->u.profilingDisableTaskInfo);

    command->u.profilingDisable.pid = profilingDisableTaskInfo->pid;
    command->u.profilingDisable.isTimelineProfDis = profilingDisableTaskInfo->isRtsProfEn;
    command->u.profilingDisable.isTaskBasedProfDis = profilingDisableTaskInfo->isTaskBasedProfEn;
    command->u.profilingDisable.isProfLogDis = profilingDisableTaskInfo->isProfLogEn;
    command->u.profilingDisable.isHwtsLogDis = profilingDisableTaskInfo->isHwtsLogEn;
}
#endif

#if F_DESC("ProfilerTraceExTask")
rtError_t ProfilerTraceExTaskInit(TaskInfo* taskInfo, const uint64_t id, const uint64_t mdlId, const uint16_t tag)
{
    TaskCommonInfoInit(taskInfo);
    taskInfo->type = TS_TASK_TYPE_PROFILER_TRACE_EX;
    taskInfo->typeName = "PROFILER_TRACE_EX";
    taskInfo->u.profilerTraceExTask.profilerTraceId = id;
    taskInfo->u.profilerTraceExTask.modelId = mdlId;
    taskInfo->u.profilerTraceExTask.tagId = tag;

    return RT_ERROR_NONE;
}

void ToCommandBodyForProfilerTraceExTask(TaskInfo* taskInfo, rtCommand_t* const command)
{
    command->u.profilerTraceExTask.profilerTraceId = taskInfo->u.profilerTraceExTask.profilerTraceId;
    command->u.profilerTraceExTask.modelId = taskInfo->u.profilerTraceExTask.modelId;
    command->u.profilerTraceExTask.tagId = taskInfo->u.profilerTraceExTask.tagId;
}
#endif

} // namespace runtime
} // namespace cce
