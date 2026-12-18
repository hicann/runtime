/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "capture_adapt.hpp"
#include "capture_model_utils.hpp"
#include "task_recycle.hpp"
#include "capture_model.hpp"
#include "context.hpp"
#include "event_c.hpp"
#include "event_david.hpp"
#include "stream_c.hpp"
#include "thread_local_container.hpp"
#include "stream_sqcq_manage.hpp"
#include "error_message_manage.hpp"
#include "task.hpp"
#include "stars_david.hpp"
#include "task_david.hpp"

namespace cce {
namespace runtime {

rtError_t SubmitCaptureControlTask(TaskInfo* const task)
{
    const rtError_t error = CheckTaskCanSend(task->stream);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    return DavidSendTask(task, task->stream);
}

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
    COND_RETURN_ERROR(
        (dev == nullptr), RT_ERROR_DEVICE_NULL,
        "Failed to get capture event from task, device is null, stream_id=%u, task_id=%u.", streamId, pos);
    TaskInfo* taskInfo = GetTaskInfo(dev, streamId, pos);
    COND_RETURN_ERROR(
        (taskInfo == nullptr), RT_ERROR_TASK_NULL, "Failed to get task, stream_id=%u, task_id=%u.", streamId, pos);
    COND_RETURN_AND_MSG_OUTER(
        !((taskInfo->type == TS_TASK_TYPE_DAVID_EVENT_RECORD) || (taskInfo->type == TS_TASK_TYPE_CAPTURE_RECORD)),
        RT_ERROR_STREAM_UNJOINED, ErrorCode::EE1017, "Capture model validity check", "capture model",
        RtFmtMsg(
            "In the cross-stream capture scenario, the last task (task_id=%u) on the sub stream (stream_id=%u) is not "
            "an event record task. Call aclrtRecordEvent on the sub stream to deliver an event record task",
            pos, streamId));
    if (taskInfo->type == TS_TASK_TYPE_DAVID_EVENT_RECORD) {
        eventPtr = taskInfo->u.davidEventRecordTaskInfo.event;
    } else {
        eventPtr = taskInfo->u.memWriteValueTask.event;
    }
    return RT_ERROR_NONE;
}

rtError_t ResetCaptureEventsProc(const CaptureModel* const captureModel, Stream* const stm)
{
    rtError_t error;
    for (Event* const evt : captureModel->GetCaptureEvent()) {
        COND_RETURN_ERROR(
            (!(evt->HasRecord())), RT_ERROR_CAPTURE_DEPENDENCY,
            "Failed to reset capture events, the capture event has not been recorded, stream_id=%d, event_id=%d.",
            stm->Id_(), evt->EventId_());

        if (evt->IsHardwareMode()) {
            error = EvtReset(evt, stm);
        } else {
            error = EvtResetSoftwareMode(evt, stm);
        }

        COND_RETURN_ERROR(
            (error != RT_ERROR_NONE), error, "Failed to reset capture event, stream_id=%d, retCode=%#x.", stm->Id_(),
            static_cast<uint32_t>(error));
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
    if ((task->type == TS_TASK_TYPE_KERNEL_AICORE) || (task->type == TS_TASK_TYPE_KERNEL_AIVEC)) {
        return true;
    }

    /* 如果Fusion子任务不包括aic/aiv任务，不支持 */
    if (task->type == TS_TASK_TYPE_FUSION_KERNEL) {
        const FusionTaskInfo* const fusionTaskInfo = &(task->u.fusionKernelTask);
        if ((fusionTaskInfo->sqeSubType & (1U << RT_FUSION_AIC_BIT_MOVE)) != 0U) {
            return true;
        }
        RT_LOG(
            RT_LOG_ERROR,
            "Failed to check task type for task group, fusion subtask does not include the aicore task, "
            "sqeSubType=0x%x.",
            fusionTaskInfo->sqeSubType);
        return false;
    }
    return false;
}

rtError_t CreateCaptureSyncEvent(Context* ctx, Event** event)
{
    Device* const dev = ctx->Device_();
    const bool hardware = IsUseHardwareEvent(dev);
    Event* created = new (std::nothrow) DavidEvent(dev, hardware ? RT_EVENT_WITH_FLAG : RT_EVENT_DEFAULT, ctx, false);
    COND_RETURN_AND_MSG_OUTER(
        created == nullptr, RT_ERROR_EVENT_NEW, ErrorCode::EE1013, std::to_string(sizeof(DavidEvent)), "new");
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
    Event* created = new (std::nothrow) DavidEvent(dev, RT_EVENT_DEFAULT, ctx, true);
    COND_RETURN_AND_MSG_OUTER(
        created == nullptr, RT_ERROR_EVENT_NEW, ErrorCode::EE1013, std::to_string(sizeof(DavidEvent)), "new");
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
    return event->IsHardwareMode() ? EvtRecord(event, stream) : EvtRecordSoftwareMode(event, stream);
}

rtError_t WaitStreamSyncEvent(Event* event, Stream* stream)
{
    return event->IsHardwareMode() ? EvtWait(event, stream, MAX_UINT32_NUM) : EvtWaitSoftwareMode(event, stream);
}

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
    error = RecordStreamSyncEvent(event, recordStream);
    ERROR_RETURN(error, "Record added capture stream event failed.");
    error = WaitStreamSyncEvent(event, waitStream);
    ERROR_RETURN(error, "Wait added capture stream event failed.");
    event->InsertWaitTaskStream(waitStream->GetCaptureStream());
    return RT_ERROR_NONE;
}

rtError_t CaptureModel::InitExecutionOrderEvent()
{
    Context* const ctx = Context_();
    Device* const dev = ctx->Device_();
    executionOrderEvent_ = new (std::nothrow) DavidEvent(dev, RT_EVENT_DEFAULT, ctx, true);
    COND_RETURN_AND_MSG_OUTER(
        executionOrderEvent_ == nullptr, RT_ERROR_EVENT_NEW, ErrorCode::EE1013, std::to_string(sizeof(DavidEvent)),
        "new");
    executionOrderEvent_->SetEventOwner(EventOwner::EVENT_INNER);
    dev->PushEvent(executionOrderEvent_);
    return RT_ERROR_NONE;
}

} // namespace runtime
} // namespace cce
