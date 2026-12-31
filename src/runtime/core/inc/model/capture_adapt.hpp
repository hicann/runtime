/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef __CCE_RUNTIME_CAPTURE_ADAPT_HPP__
#define __CCE_RUNTIME_CAPTURE_ADAPT_HPP__
#include "device.hpp"
#include "event.hpp"
#include "stream.hpp"
namespace cce {
namespace runtime {
class CaptureModel;
struct CaptureCntNotify {
    int32_t eventId;
    uint32_t cntValue;
};

const char_t* GetUnsupportedCaptureStreamFlag(const uint32_t flags);
rtError_t GetCaptureEventFromTask(
    const Device* const dev, uint32_t streamId, uint32_t pos, Event*& eventPtr, CaptureCntNotify& cntInfo);
rtError_t ResetCaptureEventsProc(const CaptureModel* const captureModel, Stream* const stm);
rtError_t CreateCaptureSyncEvent(Context* ctx, Event** event);
rtError_t CreateExecutionSyncEvent(Context* ctx, Event** event);
rtError_t RecordStreamSyncEvent(Event* event, Stream* stream);
rtError_t WaitStreamSyncEvent(Event* event, Stream* stream);
rtError_t CaptureStreamRecordWait(Context* ctx, Stream* recordStream, Stream* waitStream);
TaskInfo* GetStreamTaskInfo(const Device* const dev, uint16_t streamId, uint16_t pos);
rtError_t SendNopTask(const Context* const curCtx, Stream* const stm);
// 共用条件控制任务组的创建流程，任务发送仍使用各平台自己的 SQE 提交接口。
rtError_t SubmitCaptureControlTask(TaskInfo* const task);
bool TaskTypeIsSupportTaskGroup(const TaskInfo* const task);
void ConstructStarsSqeForNotifyRecordTask(TaskInfo* taskInfo, uint8_t* const command);
void ConstructStarsSqeForConditionNotifyWait(TaskInfo* taskInfo, uint8_t* const command);
bool NeedCascadeExpandStream(Stream* stream, uint32_t sqeNum);
rtError_t AllocCaptureTaskByTaskRes(Stream* captureStm, uint32_t sqeNum, TaskInfo** task);
rtError_t AllocAutoSplitTaskInfo(TaskInfo** taskInfo, Stream* const stm, uint32_t sqeNum);
TaskInfo* AllocNonCaptureTask(
    Stream* stm, TaskInfo* pTask, tsTaskType_t taskType, rtError_t& errorReason, uint32_t sqeNum);

} // namespace runtime
} // namespace cce
#endif
