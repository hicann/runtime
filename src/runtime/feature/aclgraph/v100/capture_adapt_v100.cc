/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "capture_adapt.hpp"
#include "capture_model_utils.hpp"
#include "event_c.hpp"
#include "task_info.hpp"
#include "task.hpp"
#include "capture_model.hpp"
#include "runtime.hpp"
#include "thread_local_container.hpp"
#include "error_message_manage.hpp"
#include "context.hpp"
#include "stream_task_c.hpp"
#include "task.hpp"

namespace cce {
namespace runtime {

rtError_t SubmitCaptureControlTask(TaskInfo* const task) { return task->stream->Device_()->SubmitTask(task); }

const char_t* GetUnsupportedCaptureStreamFlag(const uint32_t flags)
{
    struct FlagDesc {
        uint32_t value;
        const char_t* desc;
    };

    static constexpr FlagDesc unsupportedFlags[] = {
        {RT_STREAM_AICPU, "RT_STREAM_AICPU(0x08U)"},
        {RT_STREAM_FORBIDDEN_DEFAULT, "RT_STREAM_FORBIDDEN_DEFAULT(0x10U)"},
        {RT_STREAM_CP_PROCESS_USE, "RT_STREAM_CP_PROCESS_USE(0x800U)"},
        {RT_STREAM_VECTOR_CORE_USE, "RT_STREAM_VECTOR_CORE_USE(0x1000U)"},
        {RT_STREAM_PERSISTENT, "RT_STREAM_PERSISTENT(0x01U)"},
        {RT_STREAM_ACSQ_LOCK, "RT_STREAM_ACSQ_LOCK(0x2000U)"}};

    for (const auto& item : unsupportedFlags) {
        if ((flags & item.value) == item.value) {
            return item.desc;
        }
    }

    return nullptr;
}

rtError_t GetCaptureEventFromTask(
    const Device* const dev, uint32_t streamId, uint32_t pos, Event*& eventPtr, CaptureCntNotify& cntInfo)
{
    UNUSED(cntInfo);
    if (dev != nullptr) {
        const TaskInfo* const task =
            dev->GetTaskFactory()->GetTask(static_cast<int32_t>(streamId), static_cast<uint16_t>(pos));
        COND_RETURN_ERROR(
            (task == nullptr), RT_ERROR_TASK_NULL, "Get task failed, stream_id=%u, task_id=%u.", streamId, pos);
        COND_RETURN_AND_MSG_OUTER(
            !((task->type == TS_TASK_TYPE_EVENT_RECORD) || (task->type == TS_TASK_TYPE_CAPTURE_RECORD)),
            RT_ERROR_STREAM_UNJOINED, ErrorCode::EE1017, "Capture model validity check", "capture model",
            RtFmtMsg(
                "In the cross-stream capture scenario, the last task (task_id=%u) on the sub stream (stream_id=%u) is "
                "not an event record task. Call aclrtRecordEvent on the sub stream to deliver an event record task",
                pos, streamId));
        if (task->type == TS_TASK_TYPE_EVENT_RECORD) {
            eventPtr = task->u.eventRecordTaskInfo.event;
        } else {
            eventPtr = task->u.memWriteValueTask.event;
        }
        return RT_ERROR_NONE;
    }
    return RT_ERROR_DEVICE_NULL;
}

rtError_t ResetCaptureEventsProc(const CaptureModel* const captureModel, Stream* const stm)
{
    for (Event* const evt : captureModel->GetCaptureEvent()) {
        COND_RETURN_ERROR_MSG_INNER(
            (!(evt->HasRecord())), RT_ERROR_CAPTURE_DEPENDENCY,
            "The capture event has not been recorded, stream_id=%d, event_id=%d.", stm->Id_(), evt->EventId_());
        const rtError_t error = evt->Reset(stm);
        COND_RETURN_ERROR(
            (error != RT_ERROR_NONE), error, "Capture stream reset event failed, stream_id=%d, error=%d.", stm->Id_(),
            error);
    }
    return RT_ERROR_NONE;
}

rtError_t SendNopTask(const Context* const curCtx, Stream* const stm)
{
    UNUSED(curCtx);
    return StreamNopTask(stm);
}

bool TaskTypeIsSupportTaskGroup(const TaskInfo* const task)
{
    return ((task->type == TS_TASK_TYPE_KERNEL_AICORE) || (task->type == TS_TASK_TYPE_KERNEL_AIVEC));
}

bool NeedCascadeExpandStream(Stream* captureStm, uint32_t sqeNum)
{
    return (captureStm->GetCaptureSqeNum() + sqeNum + MODEL_STREAM_RESERVED_SQE_NUM +
            captureStm->Device_()->GetDevProperties().expandStreamRsvTaskNum) >= captureStm->GetSqDepth();
}

rtError_t AllocCaptureTaskByTaskRes(Stream* captureStm, uint32_t sqeNum, TaskInfo** task)
{
    if ((task == nullptr) || (*task == nullptr)) {
        return RT_ERROR_TASK_NULL;
    }
    captureStm->AddCaptureSqeNum(sqeNum);
    (*task)->stream = captureStm;
    return RT_ERROR_NONE;
}

rtError_t AllocAutoSplitTaskInfo(TaskInfo** taskInfo, Stream* const stm, uint32_t sqeNum)
{
    UNUSED(taskInfo);
    UNUSED(stm);
    UNUSED(sqeNum);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

TaskInfo* AllocNonCaptureTask(
    Stream* stm, TaskInfo* pTask, tsTaskType_t taskType, rtError_t& errorReason, uint32_t sqeNum)
{
    UNUSED(sqeNum);
    if (stm->taskResMang_ == nullptr) {
        return stm->Device_()->GetTaskFactory()->Alloc(stm, taskType, errorReason);
    } else {
        NULL_PTR_RETURN_MSG(pTask, nullptr);
        pTask->stream = stm;
        return pTask;
    }
}

rtError_t CreateCaptureSyncEvent(Context* ctx, Event** event)
{
    Device* const dev = ctx->Device_();
    const bool hardware = IsUseHardwareEvent(dev);
    Event* created = new (std::nothrow) Event(dev, RT_EVENT_WITH_FLAG, ctx, false, !hardware);
    COND_RETURN_AND_MSG_OUTER(created == nullptr, RT_ERROR_EVENT_NEW, ErrorCode::EE1013, sizeof(Event), "new");
    if (hardware) {
        const rtError_t error = created->GenEventId();
        COND_PROC_RETURN_ERROR(error != RT_ERROR_NONE, error, DELETE_O(created);, "Allocate capture event failed.");
    } else {
        created->SoftwareModeEnable();
    }
    created->SetEventOwner(EventOwner::EVENT_INNER);
    dev->PushEvent(created);
    *event = created;
    return RT_ERROR_NONE;
}

rtError_t CreateExecutionSyncEvent(Context* ctx, Event** event)
{
    Device* const dev = ctx->Device_();
    Event* created = new (std::nothrow) Event(dev, RT_EVENT_DEFAULT, ctx, false, true);
    COND_RETURN_AND_MSG_OUTER(created == nullptr, RT_ERROR_EVENT_NEW, ErrorCode::EE1013, sizeof(Event), "new");
    if (!IsUseHardwareEvent(dev)) {
        created->SoftwareModeEnable();
    }
    created->SetEventOwner(EventOwner::EVENT_INNER);
    dev->PushEvent(created);
    *event = created;
    return RT_ERROR_NONE;
}

rtError_t RecordStreamSyncEvent(Event* event, Stream* stream)
{
    // The v100 entry dispatches to Event::Record, which handles both modes.
    return EvtRecord(event, stream);
}

rtError_t WaitStreamSyncEvent(Event* event, Stream* stream) { return EvtWait(event, stream, MAX_UINT32_NUM); }

rtError_t CaptureStreamRecordWait(Context* ctx, Stream* recordStream, Stream* waitStream)
{
    Stream* const captureStream = recordStream->GetCaptureStream();
    NULL_PTR_RETURN_MSG(captureStream, RT_ERROR_STREAM_NULL);
    auto* const model = dynamic_cast<CaptureModel*>(captureStream->Model_());
    NULL_PTR_RETURN_MSG(model, RT_ERROR_MODEL_NULL);
    Event* event = nullptr;
    rtError_t error = CreateCaptureSyncEvent(ctx, &event);
    ERROR_RETURN(error, "Create added capture stream event failed.");
    event->SetCaptureStream(captureStream);
    model->InsertCaptureEvent(event);
    error = event->Record(recordStream, true);
    ERROR_RETURN(error, "Record added capture stream event failed.");
    error = waitStream->WaitEvent(event, MAX_UINT32_NUM);
    ERROR_RETURN(error, "Wait added capture stream event failed.");
    event->InsertWaitTaskStream(waitStream->GetCaptureStream());
    return RT_ERROR_NONE;
}

rtError_t CaptureModel::InitExecutionOrderEvent()
{
    Context* const ctx = Context_();
    Device* const dev = ctx->Device_();
    executionOrderEvent_ = new (std::nothrow) Event(dev, RT_EVENT_DEFAULT, ctx, false, true);
    COND_RETURN_AND_MSG_OUTER(
        executionOrderEvent_ == nullptr, RT_ERROR_EVENT_NEW, ErrorCode::EE1013, sizeof(Event), "new");
    executionOrderEvent_->SetEventOwner(EventOwner::EVENT_INNER);
    dev->PushEvent(executionOrderEvent_);
    return RT_ERROR_NONE;
}

} // namespace runtime
} // namespace cce
