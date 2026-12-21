/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef CAPTURE_MODEL_UTILS_HPP
#define CAPTURE_MODEL_UTILS_HPP

#include "model.hpp"
#include "event.hpp"
#include "stream.hpp"
#include "notify.hpp"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#define RT_LOG_MODEL_DOT(format, ...)                    \
    do {                                                 \
        if (cce::runtime::IsJsonDebugPrintActive()) {    \
            RT_LOG(RT_LOG_DEBUG, format, ##__VA_ARGS__); \
        } else {                                         \
            RT_LOG(RT_LOG_EVENT, format, ##__VA_ARGS__); \
        }                                                \
    } while (false)

namespace cce {
namespace runtime {
inline bool& IsJsonDebugPrintActive()
{
    static thread_local bool active = false;
    return active;
}

class CaptureModel;
struct CaptureTaskRef;
struct StreamRange;
struct GraphUpdateInfo;
struct EventResource;
struct ExternalEventRefreshLayout;
struct ExternalEventRefreshInfo;
using ExternalPlaceholderSubmitter = rtError_t (*)(Device* dev, TaskInfo* task);
uint32_t GetStreamSqeNumForFlattening(Stream* const stream, const Stream* const childStream);
rtError_t AppendConditionBranchRanges(
    const Device* const dev, const Model* const model, const TaskInfo* const emptyBranchEntry,
    CaptureTaskRef& branchTaskRef, std::vector<StreamRange>& ranges);
void TaskClearForUpdate(TaskInfo* taskInfo);
rtError_t AppendTaskUpdateCopy(
    const TaskInfo* const taskInfo, void* const hostSqeAddr, std::vector<void*>& dsts, std::vector<void*>& srcs,
    std::vector<size_t>& sizes);
rtError_t EnqueueTaskUpdate(TaskInfo* const taskInfo, const TaskUpdateItem& updateItem);
void TaskUpdateItemPostProc(TaskInfo* const taskInfo, TaskUpdateItem& updateItem);
void PopCompletedUpdateItems(TaskInfo* const taskInfo, const uint32_t launchNo);
void PopCompletedTaskGroupUpdateItems(TaskInfo* const taskInfo, const uint32_t launchNo);
void PopTaskUpdateItemsOnCqe(TaskInfo* const taskInfo);
bool IsEventCapturing(const Event* const evt, const Stream* const stm);
void DetachCaptureEvent(Event* const evt);
void TerminateCapture(const Event* const evt, const Stream* const stm);
bool IsCrossCaptureModel(const Event* const evt, const Stream* const stm);
bool IsCapturedTask(const Stream* const launchStm, const TaskInfo* submitTask);
rtError_t GetCaptureStream(Context* const ctx, Stream* const stm, const Event* const evt, Stream** const captureStm);
rtError_t CheckCaptureStreamThreadIsMatch(const Stream* const stm);
rtError_t CheckCaptureModelSupportExternalEvent(const Device* const dev, const bool isRecord);
rtError_t CheckCaptureModelSupportSoftwareSq(const Device* const dev);
rtError_t CheckCaptureModelSupportCondOp(Device* const dev);
rtError_t CheckCaptureModelForUpdate(const Stream* stm);
std::string GetUserTaskTypeDescription(const TaskInfo* task);
bool IsSoftwareSqCaptureModel(const Model* const mdl);
bool CheckCaptureModeSupport(const Context* ctx, const char* funcName);
bool NeedReBuildSqe(const TaskInfo* const task);
// 捕获结束后需要按最终 LogicSq 位置重构的普通 wait Task，不包含 external wait。
bool NeedRefreshLogicSqWaitSqe(const TaskInfo* const task);
bool IsUseHardwareEvent(Device* const dev);
rtError_t AllocNotifyIdForSubModel(Model* const mdl, Notify* notify);
rtError_t ReleaseNotify(Model* const mdl, Notify* notify);
uint32_t FindStreamIdInSubModels(CaptureModel* const parentModel, const uint16_t sqId);
bool IsStreamBindWithSubModel(const Stream* const stream);
bool IsTaskBelongToSubCaptureMdl(const TaskInfo* const task);
bool IsUbDmaWithSubModel(
    const Stream* const stm, const uint32_t kind, const void* const srcAddr, const void* const desAddr);
rtError_t CalculateExternalEventRefreshLayout(size_t recordCount, size_t waitCount, ExternalEventRefreshLayout* layout);
size_t GetExternalRecordRefreshEntrySize(void);
rtError_t FillExternalRecordRefreshEntry(void* const entry, uint64_t eventAddr);
rtError_t UpdateHostSqeBufferByTask(TaskInfo* const task);
rtError_t AllocateTaskSqeBuffer(const TaskInfo* const task, std::shared_ptr<void>& hostCopyBuffer);
bool NeedReadNormalTaskSqeFromDevice(const TaskInfo* const task);
// Builds complete NOP SQEs for every original task slot.
rtError_t ConstructTaskDisabledSqes(TaskInfo* task, void* buffer);
void RollbackExternalEventRefreshInfo(ExternalEventRefreshInfo* refreshInfo);
void ReleaseRetainedEventResources(std::vector<EventResource>* resources);
rtError_t InitExternalEventHostRefresh(
    ExternalEventRefreshInfo* refreshInfo, const uint8_t* hostTemplate, uint64_t totalSize, uint32_t modelId);
rtError_t SubmitExternalEventRefreshInfo(
    Stream* launchStream, ExternalEventRefreshInfo* refreshInfo, void* deviceBase, uint64_t totalSize,
    uint32_t modelId);
void CommitExternalEventRecords(ExternalEventRefreshInfo* refreshInfo);
rtError_t SubmitExternalEventTaskCommon(
    Event* evt, Stream* stm, bool isRecord, ExternalPlaceholderSubmitter submitPlaceholder);
rtError_t BindSqPrepare(const uint32_t sqId, Device* const dev);
rtError_t UpdateSqeBufferAndInitCopyBuffer(TaskInfo* const task, std::shared_ptr<void>& hostCopyBuffer);
rtError_t GetActiveStreamSqId(TaskInfo* const task, uint32_t& activeStreamSqId);
rtError_t SetupEndGraphNotifyWithoutAllocNtyId(Notify* const notify);
} // namespace runtime
} // namespace cce

#endif
