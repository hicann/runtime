/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "capture_model_utils.hpp"
#include "task_info_v100.h"

namespace cce {
namespace runtime {

void TaskClearForUpdate(TaskInfo* taskInfo) { UNUSED(taskInfo); }

void TaskUpdateItemPostProc(TaskInfo* const taskInfo, TaskUpdateItem& updateItem)
{
    UNUSED(taskInfo);
    UNUSED(updateItem);
}

void PopCompletedUpdateItems(TaskInfo* const taskInfo, const uint32_t launchNo)
{
    UNUSED(taskInfo);
    UNUSED(launchNo);
}

void PopCompletedTaskGroupUpdateItems(TaskInfo* const taskInfo, const uint32_t launchNo)
{
    UNUSED(taskInfo);
    UNUSED(launchNo);
}

void PopTaskUpdateItemsOnCqe(TaskInfo* const taskInfo) { UNUSED(taskInfo); }

bool IsEventCapturing(const Event* const evt, const Stream* const stm)
{
    UNUSED(evt);
    UNUSED(stm);
    return false;
}

void TerminateCapture(const Event* const evt, const Stream* const stm)
{
    UNUSED(evt);
    UNUSED(stm);
}

bool IsCrossCaptureModel(const Event* const evt, const Stream* const stm)
{
    UNUSED(evt);
    UNUSED(stm);
    return false;
}

bool IsCapturedTask(const Stream* const launchStm, const TaskInfo* submitTask)
{
    UNUSED(launchStm);
    UNUSED(submitTask);
    return false;
}

rtError_t GetCaptureStream(Context* const ctx, Stream* const stm, const Event* const evt, Stream** const captureStm)
{
    UNUSED(ctx);
    UNUSED(stm);
    UNUSED(evt);
    UNUSED(captureStm);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t CheckCaptureStreamThreadIsMatch(const Stream* const stm)
{
    UNUSED(stm);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t CheckCaptureModelSupportExternalEvent(const Device* const dev, const bool isRecord)
{
    UNUSED(dev);
    UNUSED(isRecord);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t CheckCaptureModelSupportSoftwareSq(const Device* const dev)
{
    UNUSED(dev);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t CheckCaptureModelForUpdate(const Stream* stm)
{
    UNUSED(stm);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

bool IsSoftwareSqCaptureModel(const Model* const mdl)
{
    UNUSED(mdl);
    return false;
}

bool CheckCaptureModeSupport(const Context* ctx, const char* funcName)
{
    UNUSED(ctx);
    UNUSED(funcName);
    return true;
}

bool NeedReBuildSqe(const TaskInfo* const task)
{
    UNUSED(task);
    return false;
}

bool NeedRefreshLogicSqWaitSqe(const TaskInfo* const task)
{
    UNUSED(task);
    return false;
}

bool IsUseHardwareEvent(Device* const dev)
{
    UNUSED(dev);
    return false;
}
rtError_t AllocNotifyIdForSubModel(Model* const mdl, Notify* notify)
{
    UNUSED(mdl);
    UNUSED(notify);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}
rtError_t ReleaseNotify(Model* const mdl, Notify* notify)
{
    UNUSED(mdl);
    UNUSED(notify);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}
rtError_t SetupEndGraphNotifyWithoutAllocNtyId(Notify* const notify)
{
    UNUSED(notify);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}
uint32_t FindStreamIdInSubModels(CaptureModel* const parentModel, const uint16_t sqId)
{
    UNUSED(parentModel);
    UNUSED(sqId);
    return UINT32_MAX;
}
bool IsStreamBindWithSubModel(const Stream* const stream)
{
    UNUSED(stream);
    return false;
}
bool IsTaskBelongToSubCaptureMdl(const TaskInfo* const task)
{
    UNUSED(task);
    return false;
}
void ConstructSqeForCaptureConditionTask(TaskInfo* taskInfo, void* const sqeBuffer, const TaskSqeInfo& sqeInfo)
{
    UNUSED(taskInfo);
    UNUSED(sqeBuffer);
    UNUSED(sqeInfo);
}
void CaptureConditionTaskUnInit(TaskInfo* const taskInfo) { UNUSED(taskInfo); }
bool IsUbDma(Stream* const stm, const uint32_t kind, const void* const srcAddr, const void* const desAddr)
{
    UNUSED(stm);
    UNUSED(kind);
    UNUSED(srcAddr);
    UNUSED(desAddr);
    return false;
}
bool IsUbDmaWithSubModel(
    const Stream* const stm, const uint32_t kind, const void* const srcAddr, const void* const desAddr)
{
    UNUSED(stm);
    UNUSED(kind);
    UNUSED(srcAddr);
    UNUSED(desAddr);
    return false;
}
rtError_t PostProcCaptureConditionTask(
    CondHandle* condHandle, Stream* const stm, const uint16_t taskId, const int32_t conditionStreamId)
{
    UNUSED(condHandle);
    UNUSED(stm);
    UNUSED(taskId);
    UNUSED(conditionStreamId);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}
rtError_t CheckCondTaskParamsSize(rtCondTaskParams params)
{
    UNUSED(params);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

} // namespace runtime
} // namespace cce
