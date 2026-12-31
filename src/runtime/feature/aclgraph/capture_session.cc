/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "capture_session.hpp"

#include <new>
#include "aclgraph_cond_task.h"
#include "buffer_allocator.hpp"
#include "capture_adapt.hpp"
#include "capture_model.hpp"
#include "capture_model_enum_desc.hpp"
#include "capture_model_utils.hpp"
#include "capture_func.hpp"
#include "cond_enum_desc.hpp"
#include "cond_handle.hpp"
#include "context.hpp"
#include "error_message_manage.hpp"
#include "event.hpp"
#include "inner_thread_local.hpp"
#include "memcpy_c.hpp"
#include "notify.hpp"
#include "npu_driver.hpp"
#include "runtime.hpp"
#include "runtime_task_manager.h"
#include "runtime_dump_task.h"
#include "stream.hpp"
#include "stream_capture.hpp"
#include "stream_jetty_handler.h"
#include "stub_task.hpp"
#include "task.hpp"
#include "task_info.hpp"

namespace cce {
namespace runtime {
namespace {

const char* StreamTaskGroupStatusName(const StreamTaskGroupStatus status)
{
    switch (status) {
        case StreamTaskGroupStatus::NONE:
            return "NONE";
        case StreamTaskGroupStatus::SAMPLE:
            return "SAMPLE";
        case StreamTaskGroupStatus::UPDATE:
            return "UPDATE";
        case StreamTaskGroupStatus::BUTT:
            return "BUTT";
        default:
            return "UNKNOWN";
    }
}
} // namespace

bool CaptureSession::IsCaptureModeSupport(void) const
{
    const rtStreamCaptureMode contextCaptureMode = GetContextCaptureMode();
    /* no capture scene, support */
    if (contextCaptureMode == RT_STREAM_CAPTURE_MODE_MAX) {
        return true;
    }

    const rtStreamCaptureMode threadCaptureMode = InnerThreadLocalContainer::GetThreadCaptureMode();
    const rtStreamCaptureMode exchangeCaptureMode = InnerThreadLocalContainer::GetThreadExchangeCaptureMode();
    if (exchangeCaptureMode == RT_STREAM_CAPTURE_MODE_RELAXED) {
        return true;
    }

    if (exchangeCaptureMode == RT_STREAM_CAPTURE_MODE_GLOBAL) {
        if ((contextCaptureMode == RT_STREAM_CAPTURE_MODE_GLOBAL) ||
            (threadCaptureMode == RT_STREAM_CAPTURE_MODE_THREAD_LOCAL)) {
            return false;
        }
    }

    if (exchangeCaptureMode == RT_STREAM_CAPTURE_MODE_THREAD_LOCAL) {
        if ((threadCaptureMode == RT_STREAM_CAPTURE_MODE_GLOBAL) ||
            (threadCaptureMode == RT_STREAM_CAPTURE_MODE_THREAD_LOCAL)) {
            return false;
        }
    }

    return true;
}

rtError_t CaptureSession::CaptureModeEnter(Stream* const stm, rtStreamCaptureMode mode)
{
    StreamCapture* const capture = StreamCapture::GetOrCreate(stm);
    if (capture == nullptr) {
        RT_LOG(
            RT_LOG_ERROR, "Failed to allocate stream capture state, device_id=%u, stream_id=%d.",
            ctx_->Device_()->Id_(), stm->Id_());
        return RT_ERROR_MEMORY_ALLOCATION;
    }
    capture->SetCaptureMode(mode);
    capture->SetBeginCaptureThreadId(runtime::GetCurrentTid());
    captureModeRefNum_[mode]++;
    InnerThreadLocalContainer::ThreadCaptureModeEnter(mode);

    if (mode < captureMode_) {
        captureMode_ = mode;
    }
    return RT_ERROR_NONE;
}

void CaptureSession::CaptureModeExit(Stream* const stm)
{
    StreamCapture* const capture = StreamCapture::Get(stm);
    const rtStreamCaptureMode streamCaptureMode =
        (capture == nullptr) ? RT_STREAM_CAPTURE_MODE_MAX : capture->GetCaptureMode();
    if (capture != nullptr) {
        capture->SetCaptureMode(RT_STREAM_CAPTURE_MODE_MAX);
        capture->SetBeginCaptureThreadId(UINT32_MAX);
    }

    if (static_cast<uint32_t>(streamCaptureMode) >= RT_STREAM_CAPTURE_MODE_MAX) {
        return;
    }

    if (captureModeRefNum_[streamCaptureMode] > 0U) {
        captureModeRefNum_[streamCaptureMode]--;
    }

    InnerThreadLocalContainer::ThreadCaptureModeExit(streamCaptureMode);

    if (captureModeRefNum_[RT_STREAM_CAPTURE_MODE_GLOBAL] != 0U) {
        return;
    }
    if (captureModeRefNum_[RT_STREAM_CAPTURE_MODE_THREAD_LOCAL] != 0U) {
        captureMode_ = RT_STREAM_CAPTURE_MODE_THREAD_LOCAL;
        return;
    }
    if (captureModeRefNum_[RT_STREAM_CAPTURE_MODE_RELAXED] != 0U) {
        captureMode_ = RT_STREAM_CAPTURE_MODE_RELAXED;
        return;
    }
    captureMode_ = RT_STREAM_CAPTURE_MODE_MAX;
}

rtError_t CaptureSession::ThreadExchangeCaptureMode(rtStreamCaptureMode* const mode) const
{
    const rtStreamCaptureMode exchangeCaptureModeOld = InnerThreadLocalContainer::GetThreadExchangeCaptureMode();
    InnerThreadLocalContainer::SetThreadExchangeCaptureMode(*mode);
    *mode = exchangeCaptureModeOld;
    return RT_ERROR_NONE;
}

rtError_t CaptureSession::UpdateEndGraphTask(
    Stream* const origCaptureStream, Stream* const exeStream, Notify* ntf) const
{
    const uint16_t taskId = origCaptureStream->GetLastTaskId();
    TaskInfo* rtNotifyRecord =
        origCaptureStream->Device_()->GetTaskFactory()->GetTask(origCaptureStream->Id_(), taskId);
    COND_RETURN_ERROR(rtNotifyRecord == nullptr, RT_ERROR_STREAM_CAPTURED, "EndGraph task is NULL");

    COND_RETURN_ERROR(
        rtNotifyRecord->type != TS_TASK_TYPE_NOTIFY_RECORD, RT_ERROR_STREAM_INVALID,
        "EndGraph stream_id=%d, task_id=%u, task type=%s(%u)", rtNotifyRecord->stream->Id_(), rtNotifyRecord->id,
        GetTaskDescByType(rtNotifyRecord->type), rtNotifyRecord->type);
    rtNotifyRecord->u.notifyrecordTask.notifyId = ntf->GetNotifyId();
    uint8_t sqeMem[RT_STARS_SQE_LEN] = {0};
    ConstructStarsSqeForNotifyRecordTask(rtNotifyRecord, sqeMem);

    void* targetAddrOfUpdatedSqe = origCaptureStream->GetDeviceSqeAddrByPos(rtNotifyRecord->pos);
    COND_RETURN_ERROR(
        targetAddrOfUpdatedSqe == nullptr, RT_ERROR_INVALID_VALUE,
        "Get device sqe addr failed, device_id=%u, stream_id=%d, task_pos=%u.", origCaptureStream->Device_()->Id_(),
        origCaptureStream->Id_(), rtNotifyRecord->pos);
    uint64_t realSize = 0U;
    const rtError_t error = MemcopyAsync(
        targetAddrOfUpdatedSqe, GetTaskSqeBytes(1U), sqeMem, sizeof(sqeMem), RT_MEMCPY_HOST_TO_DEVICE_EX, exeStream,
        &realSize);
    COND_RETURN_ERROR(error != RT_ERROR_NONE, error, "update task fail error=0x%x", error);
    RT_LOG(
        RT_LOG_WARNING, "exec stream_id=%d, target stream_id=%d, pos=%u, device_id=%u.", exeStream->Id_(),
        origCaptureStream->Id_(), rtNotifyRecord->pos, origCaptureStream->Device_()->Id_());
    return error;
}

rtError_t CaptureSession::UpdateSuModelExeStreamNotifyWaitSqe(TaskInfo* taskInfo, Stream* const exeStream) const
{
    Notify* ntf = taskInfo->u.captureConditionTask.condHandle->GetSubModelNotify();
    rtStarsSqe_t sqeMem = {};

    ConstructStarsSqeForConditionNotifyWait(taskInfo, RtPtrToPtr<uint8_t*>(&sqeMem));
    void* condTaskAddr = taskInfo->stream->GetDeviceSqeAddrByPos(taskInfo->pos);
    COND_RETURN_ERROR(
        condTaskAddr == nullptr, RT_ERROR_INVALID_VALUE,
        "Get device sqe addr failed, device_id=%u, stream_id=%d, task_pos=%u.", taskInfo->stream->Device_()->Id_(),
        taskInfo->stream->Id_(), taskInfo->pos);
    void* targetAddrOfUpdatedSqe = GetSqeAddr(RtPtrToPtr<uint8_t*>(condTaskAddr), 1U);

    uint64_t realSize = 0U;
    const auto error = MemcopyAsync(
        targetAddrOfUpdatedSqe, GetTaskSqeBytes(1U), &sqeMem, sizeof(sqeMem), RT_MEMCPY_HOST_TO_DEVICE_EX, exeStream,
        &realSize);
    COND_RETURN_ERROR(error != RT_ERROR_NONE, error, "update sqe fail error=0x%x", error);
    RT_LOG(
        RT_LOG_DEBUG, "exec stream_id=%d target stream_id=%u, ntyId=%u", exeStream->Id_(), taskInfo->stream->Id_(),
        ntf->GetNotifyId());
    return error;
}

void CaptureSession::UpdateEndGraphTaskSqeType(Stream* const captureStream) const
{
    COND_PROC(!captureStream->IsSoftwareSqEnable(), return);
    const uint16_t taskId = captureStream->GetLastTaskId();
    TaskInfo* rtNotifyRecord = captureStream->Device_()->GetTaskFactory()->GetTask(captureStream->Id_(), taskId);
    COND_RETURN_NORMAL(rtNotifyRecord == nullptr, "EndGraph task is NULL");

    COND_RETURN_NORMAL(
        rtNotifyRecord->type != TS_TASK_TYPE_NOTIFY_RECORD, "EndGraph stream_id=%d, task_id=%u, task type=%s(%u)",
        rtNotifyRecord->stream->Id_(), rtNotifyRecord->id, GetTaskDescByType(rtNotifyRecord->type),
        rtNotifyRecord->type);
    COND_PROC(rtNotifyRecord->u.notifyrecordTask.notifyId != UINT32_MAX, return);

    void* targetAddrOfUpdatedSqe = captureStream->GetHostSqeAddrByPos(rtNotifyRecord->pos);
    COND_RETURN_NORMAL(
        targetAddrOfUpdatedSqe == nullptr, "Get host sqe addr null, device_id=%u, stream_id=%d, task_pos=%u.",
        captureStream->Device_()->Id_(), captureStream->Id_(), rtNotifyRecord->pos);

    rtStarsSqe_t* sqeAddr = RtPtrToPtr<rtStarsSqe_t*, void*>(targetAddrOfUpdatedSqe);
    sqeAddr->notifySqe.header.type = RT_STARS_SQE_TYPE_PLACE_HOLDER;

    RT_LOG(RT_LOG_DEBUG, "capture stream_id=%u, task_id=%u, pos=%u", captureStream->Id_(), taskId, rtNotifyRecord->pos);
    return;
}

rtError_t CaptureSession::AllocCascadeCaptureStream(
    const Stream* const stm, Model* const captureModel, Stream** newCaptureStream)
{
    Stream* newCaptureStreamTmp = nullptr;

    if (captureModel == nullptr) {
        RT_LOG(
            RT_LOG_ERROR, "Capture model is null, device_id=%u, original stream_id=%d.", ctx_->Device_()->Id_(),
            stm->Id_());
        return RT_ERROR_MODEL_NULL;
    }

    CaptureModel* captureModelTmp = dynamic_cast<CaptureModel*>(captureModel);
    /* create capture stream */
    rtError_t error = ctx_->StreamCreate(
        0U, RT_STREAM_PERSISTENT, &newCaptureStreamTmp, nullptr, captureModelTmp->IsSoftwareSqEnable());
    if (error != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR, "Capture stream create failed, device_id=%u, original stream_id=%d, retCode=%#x.",
            ctx_->Device_()->Id_(), stm->Id_(), error);
        return error;
    }

    if (StreamCapture::Create(newCaptureStreamTmp) == nullptr) {
        RT_LOG(
            RT_LOG_ERROR, "Failed to allocate stream capture state, device_id=%u, stream_id=%d.",
            ctx_->Device_()->Id_(), newCaptureStreamTmp->Id_());
        (void)ctx_->StreamDestroy(newCaptureStreamTmp);
        return RT_ERROR_MEMORY_ALLOCATION;
    }

    if (captureModelTmp->IsSoftwareSqEnable()) {
        /* add stream to model */
        error = ctx_->ModelAddStream(captureModel, newCaptureStreamTmp, static_cast<uint32_t>(RT_INVALID_FLAG));
    } else {
        /* bind stream to model */
        error = ctx_->ModelBindStream(captureModel, newCaptureStreamTmp, static_cast<uint32_t>(RT_INVALID_FLAG));
    }

    if (error != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR,
            "Bind capture stream failed, device_id=%u, model_id=%u, stream_id=%d, "
            "original stream_id=%d, retCode=%#x.",
            ctx_->Device_()->Id_(), captureModel->Id_(), newCaptureStreamTmp->Id_(), stm->Id_(), error);
        (void)ctx_->StreamDestroy(newCaptureStreamTmp);
        return error;
    }

    *newCaptureStream = newCaptureStreamTmp;

    return RT_ERROR_NONE;
}

void CaptureSession::FreeCascadeCaptureStream(Stream* const cascadeCaptureStm)
{
    if (cascadeCaptureStm == nullptr) {
        RT_LOG(RT_LOG_ERROR, "cascade capture stream is null.");
        return;
    }

    if (cascadeCaptureStm->Model_() != nullptr) {
        CaptureModel* captureModelTmp = dynamic_cast<CaptureModel*>(cascadeCaptureStm->Model_());
        if (captureModelTmp->IsSoftwareSqEnable()) {
            /* steam is add to model, only need del from model */
            (void)ctx_->ModelDelStream(cascadeCaptureStm->Model_(), cascadeCaptureStm);
        } else {
            /* steam is bind to model, only need unbind from model */
            (void)ctx_->ModelUnbindStream(cascadeCaptureStm->Model_(), cascadeCaptureStm);
        }
    }

    (void)ctx_->StreamDestroy(cascadeCaptureStm, true);

    return;
}

rtError_t CaptureSession::StreamBeginTaskGrp(Stream* const stm)
{
    StreamCapture* const streamCapture = StreamCapture::GetOrCreate(stm);
    COND_RETURN_ERROR_MSG_INNER(
        streamCapture == nullptr, RT_ERROR_MEMORY_ALLOCATION, "Failed to allocate stream capture state, stream_id=%d.",
        stm->Id_());
    const std::lock_guard<std::mutex> tskGrpLock(streamCapture->GetTaskGroupMutex());
    const StreamTaskGroupStatus status = stm->GetTaskGroupStatus();
    COND_RETURN_AND_MSG_OUTER(
        status != StreamTaskGroupStatus::NONE, RT_ERROR_STREAM_TASKGRP_STATUS, ErrorCode::EE1018,
        "Marking the start of a task group",
        RtFmtMsg(
            "The stream (stream_id=%d) has already started a task group or is being updated. "
            "Call aclmdlRICaptureTaskGrpEnd or aclmdlRICaptureTaskUpdateEnd to finish the current task group",
            stm->Id_()));

    Stream* captureStream = stm->GetCaptureStream();
    NULL_PTR_RETURN_MSG(captureStream, RT_ERROR_STREAM_NOT_CAPTURED);

    CaptureModel* mdl = dynamic_cast<CaptureModel*>(captureStream->Model_());
    NULL_PTR_RETURN(mdl, RT_ERROR_MODEL_NULL);

    std::unique_ptr<TaskGroup> taskGrp(new (std::nothrow) TaskGroup);
    COND_RETURN_AND_MSG_OUTER(
        taskGrp == nullptr, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013, sizeof(TaskGroup), "new");

    const uint8_t prefetchCnt = stm->Device_()->GetDevProperties().taskPrefetchCount;
    for (uint8_t idx = 0; idx < prefetchCnt; idx++) {
        const rtError_t ret = SendNopTask(ctx_, stm);
        ERROR_RETURN_MSG_INNER(ret, "Launch Nop task %u error %#x.", idx, static_cast<uint32_t>(ret));
    }

    captureStream = stm->GetCaptureStream();
    NULL_PTR_RETURN_MSG(captureStream, RT_ERROR_STREAM_NOT_CAPTURED);
    COND_RETURN_ERROR(
        (mdl != dynamic_cast<CaptureModel*>(captureStream->Model_())), RT_ERROR_STREAM_CAPTURE_CONFLICT,
        "Capture model conflict.");
    StreamCapture* const capture = StreamCapture::GetOrCreate(captureStream);
    COND_RETURN_ERROR_MSG_INNER(
        capture == nullptr, RT_ERROR_MEMORY_ALLOCATION, "Failed to allocate capture stream state, stream_id=%d.",
        captureStream->Id_());
    (void)stm->UpdateTaskGroupStatus(StreamTaskGroupStatus::SAMPLE);
    capture->UpdateCurrentTaskGroup(taskGrp);
    mdl->InsertTaskGroupStreamId(static_cast<uint16_t>(captureStream->Id_()));
    return RT_ERROR_NONE;
}

rtError_t CaptureSession::StreamEndTaskGrp(Stream* const stm, TaskGroup** const handle) const
{
    *handle = nullptr;
    StreamCapture* const streamCapture = StreamCapture::Get(stm);
    COND_RETURN_AND_MSG_OUTER(
        streamCapture == nullptr, RT_ERROR_STREAM_TASKGRP_STATUS, ErrorCode::EE1018, "Marking the end of a task group",
        RtFmtMsg(
            "The stream (stream_id=%d) has not started a task group or is being updated. "
            "Call aclmdlRICaptureTaskGrpBegin first, or call aclmdlRICaptureTaskUpdateEnd to finish the current update",
            stm->Id_()));
    const std::lock_guard<std::mutex> tskGrpLock(streamCapture->GetTaskGroupMutex());

    const StreamTaskGroupStatus status = stm->GetTaskGroupStatus();
    COND_RETURN_AND_MSG_OUTER(
        status != StreamTaskGroupStatus::SAMPLE, RT_ERROR_STREAM_TASKGRP_STATUS, ErrorCode::EE1018,
        "Marking the end of a task group",
        RtFmtMsg(
            "The stream (stream_id=%d) has not started a task group or is being updated. "
            "Call aclmdlRICaptureTaskGrpBegin first, or call aclmdlRICaptureTaskUpdateEnd to finish the current update",
            stm->Id_()));

    Stream* const captureStream = stm->GetCaptureStream();
    NULL_PTR_RETURN(captureStream, RT_ERROR_STREAM_NOT_CAPTURED);

    CaptureModel* mdl = dynamic_cast<CaptureModel*>(captureStream->Model_());
    NULL_PTR_RETURN(mdl, RT_ERROR_MODEL_NULL);

    StreamCapture* const capture = StreamCapture::Get(captureStream);
    NULL_PTR_RETURN(capture, RT_ERROR_STREAM_TASKGRP_NULL);
    std::unique_ptr<TaskGroup>& taskGrp = capture->GetCurrentTaskGroup();
    NULL_PTR_RETURN(taskGrp, RT_ERROR_STREAM_TASKGRP_NULL);

    rtError_t errorCode = mdl->GetTaskGroupErrCode();
    if ((errorCode != RT_ERROR_NONE) || (mdl->IsCaptureInvalid()) ||
        (stm->GetCaptureStatus() == RT_STREAM_CAPTURE_STATUS_INVALIDATED)) {
        taskGrp.reset();
        *handle = nullptr;
        if (errorCode != RT_ERROR_NONE) {
            RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
                ErrorCode::EE1017, "Marks the end of the task group", RtFmtMsg("stream (stream_id=%d)", stm->Id_()),
                "The ACL Graph associated with the stream has errors. The previous API may report an error. "
                "Handle the error reported by the previous API first");
        } else {
            RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
                ErrorCode::EE1017, "Marks the end of the task group", RtFmtMsg("stream (stream_id=%d)", stm->Id_()),
                "The ACL Graph capture associated with the stream has been invalidated");
            errorCode = RT_ERROR_STREAM_CAPTURE_INVALIDATED;
        }
    } else {
        *handle = taskGrp.get();
        mdl->AddTaskGroupList(taskGrp);
    }
    capture->ResetTaskGroup();
    mdl->DeleteTaskGroupStreamId(static_cast<uint16_t>(captureStream->Id_()));
    (void)stm->UpdateTaskGroupStatus(StreamTaskGroupStatus::NONE);
    return errorCode;
}

rtError_t CaptureSession::StreamBeginTaskUpdate(Stream* const stm, TaskGroup* handle) const
{
    StreamCapture* const stmCapture = StreamCapture::GetOrCreate(stm);
    COND_RETURN_ERROR_MSG_INNER(
        stmCapture == nullptr, RT_ERROR_MEMORY_ALLOCATION, "Failed to allocate stream capture state, stream_id=%d.",
        stm->Id_());
    const std::lock_guard<std::mutex> tskGrpLock(stmCapture->GetTaskGroupMutex());
    const StreamTaskGroupStatus status = stm->GetTaskGroupStatus();
    COND_RETURN_AND_MSG_OUTER(
        status != StreamTaskGroupStatus::NONE, RT_ERROR_STREAM_TASKGRP_STATUS, ErrorCode::EE1018,
        "Marking the start of the task to be updated",
        RtFmtMsg(
            "The stream (stream_id=%d) has already started a task group or is being updated. "
            "Call aclmdlRICaptureTaskGrpEnd or aclmdlRICaptureTaskUpdateEnd to finish the current task group",
            stm->Id_()));
    COND_RETURN_AND_MSG_OUTER(
        handle->isUpdate, RT_ERROR_STREAM_TASKGRP_STATUS, ErrorCode::EE1018,
        "Marking the start of the task to be updated",
        "The task group handle is already being updated. "
        "Call aclmdlRICaptureTaskUpdateEnd to finish the current update before updating the task group again");

    for (const auto& streamTaskId : handle->taskIds) {
        TaskInfo* const taskInfo = GetStreamTaskInfo(stm->Device_(), streamTaskId.first, streamTaskId.second);
        COND_RETURN_AND_MSG_RESERVED_PARAM_WITH_FUNC_DESC(
            (taskInfo == nullptr) || (taskInfo->updateFlag == static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_DISABLE)),
            RT_ERROR_INVALID_VALUE, "handle",
            RtFmtMsg(
                "The task group handle contains disabled or recycled tasks (stream_id=%u, task_id=%d). "
                "Such tasks do not support update",
                static_cast<uint32_t>(streamTaskId.first), static_cast<int32_t>(streamTaskId.second)),
            "Marking the start of the task to be updated");
    }

    const rtError_t ret = stm->UpdateTaskGroupStatus(StreamTaskGroupStatus::UPDATE);
    const StreamTaskGroupStatus currentStatus = stm->GetTaskGroupStatus();
    ERROR_RETURN(
        ret, "update stream task group status failed, ret:%#x, status:%s(%u).", static_cast<uint32_t>(ret),
        StreamTaskGroupStatusName(currentStatus), static_cast<uint32_t>(currentStatus));

    stmCapture->SetUpdateTaskGroup(handle);
    RT_LOG(RT_LOG_INFO, "Successfully began updating tasks, stream_id=%d.", stm->Id_());
    return RT_ERROR_NONE;
}

rtError_t CaptureSession::StreamEndTaskUpdate(Stream* const stm) const
{
    StreamCapture* const streamCapture = StreamCapture::Get(stm);
    COND_RETURN_AND_MSG_OUTER(
        streamCapture == nullptr, RT_ERROR_STREAM_TASKGRP_STATUS, ErrorCode::EE1016,
        "Marking the end of the task to be updated", "The stream is not in task update mode");
    const std::lock_guard<std::mutex> tskGrpLock(streamCapture->GetTaskGroupMutex());
    const StreamTaskGroupStatus status = stm->GetTaskGroupStatus();
    COND_RETURN_AND_MSG_OUTER(
        status != StreamTaskGroupStatus::UPDATE, RT_ERROR_STREAM_TASKGRP_STATUS, ErrorCode::EE1016,
        "Marking the end of the task to be updated", "The stream is not in task update mode");

    TaskGroup* updateTaskGroup = streamCapture->GetUpdateTaskGroup();
    COND_RETURN_AND_MSG_OUTER(
        updateTaskGroup == nullptr, RT_ERROR_INVALID_VALUE, ErrorCode::EE1017,
        "Marking the end of the task to be updated", "stream",
        RtFmtMsg("The stream (stream_id=%d) has no task group being updated", stm->Id_()));
    (void)stm->UpdateTaskGroupStatus(StreamTaskGroupStatus::NONE);

    const size_t taskIndex = updateTaskGroup->updateTaskIndex;
    COND_PROC_RETURN_AND_MSG_OUTER(taskIndex != updateTaskGroup->taskIds.size(), RT_ERROR_STREAM_TASKGRP_UPDATE,
                                   ErrorCode::EE1017, streamCapture->ResetUpdateTaskGroup();
                                   , "Marking the end of the task to be updated",
                                   RtFmtMsg("stream (stream_id=%d)", stm->Id_()),
                                   RtFmtMsg(
                                       "The task group under this stream contains unupdated tasks. "
                                       "total_num=%zu, matched_num=%zu",
                                       updateTaskGroup->taskIds.size(), taskIndex));

    streamCapture->ResetUpdateTaskGroup();
    RT_LOG(
        RT_LOG_INFO, "stream_id=%d update tasks result: total=%zu, success=%zu, remain=%zu", stm->Id_(),
        updateTaskGroup->taskIds.size(), taskIndex, (updateTaskGroup->taskIds.size() - taskIndex));
    return RT_ERROR_NONE;
}

rtError_t CaptureSession::CreateSubCaptureModels(CondHandle* condHandle, rtCondTaskParams params, Stream* const stm)
{
    for (uint32_t loop = 0; loop < params.size; loop++) {
        Model* subModel = nullptr;
        const rtError_t ret = ctx_->ModelCreate(&subModel, RT_MODEL_CAPTURE_MODEL);
        if (ret != RT_ERROR_NONE) {
            RT_LOG(
                RT_LOG_ERROR, "Capture model create failed, device_id=%u, original stream_id=%d, size=%u, retCode=%#x.",
                stm->Device_()->Id_(), stm->Id_(), params.size, ret);
            condHandle->SubModelDestroy();
            (void)memset_s(params.modelRIArray, params.size * sizeof(rtModel_t), 0x0U, params.size * sizeof(rtModel_t));
            return ret;
        }

        ctx_->DetachModel(subModel);
        CaptureModel* subCaptureModel = dynamic_cast<CaptureModel*>(subModel);
        subCaptureModel->SetSubCaptureModelEnable();
        subCaptureModel->SetCondHandle(params.handle);
        condHandle->PushBackSubModel(subModel);
        params.modelRIArray[loop] = static_cast<rtModel_t>(subModel);

        RT_LOG(
            RT_LOG_DEBUG,
            "Sub capture model create success, device_id=%u, parent model_id=%u, sub model_id=%u original "
            "stream_id=%d, capture stream_id=%d, isSubmodel=%d, condition type=" RT_ENUM_LOG_FORMAT(
                "%d") ", condition size=%u.",
            ctx_->Device_()->Id_(), condHandle->GetParentModel()->Id_(), subModel->Id_(), stm->Id_(),
            stm->GetCaptureStream()->Id_(),
            (dynamic_cast<CaptureModel*>(condHandle->GetParentModel()))->IsSubCaptureModel(),
            RT_ENUM_LOG_VALUE(
                static_cast<int32_t>(condHandle->GetCondType()), RtCondTaskTypeToString(condHandle->GetCondType())),
            condHandle->GetCondSize());
    }

    return RT_ERROR_NONE;
}

// 主流、非主流共用：单分支 IF 为 [Condition, PH]，IF-ELSE/SWITCH 为 [Condition, GOTO..., PH]，
// WHILE 为 [Condition, JumpBack, PH]。引用不含 Condition，EndCapture 再插入子模型主流。
rtError_t CaptureSession::SubmitMainCaptureConditionTasks(CondHandle* condHandle, Stream* const stm)
{
    Device* const dev = stm->Device_();
    TaskInfo* conditionTask = nullptr;
    TaskInfo* jumpBackTask = nullptr;
    TaskInfo* phTask = nullptr;
    std::vector<TaskInfo*> gotoTasks;
    // 整组提交期间禁止任务穿插；容量不足时仍可跨 CaptureStream 级联段。
    std::unique_lock<std::mutex> captureLock(stm->GetCaptureLock());

    // 已持锁，使用无锁入口申请单 SQE 任务；失败只回收当前未提交任务。
    auto allocSubmit = [stm, dev](const tsTaskType_t type, TaskInfo*& task, const auto& initFunc) -> rtError_t {
        rtError_t error = StreamCapture::AllocTaskWithoutLock(stm, type, 1U, &task);
        COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
        std::function<void()> const errRecycle = [dev, &task]() { (void)dev->GetTaskFactory()->Recycle(task); };
        ScopeGuard taskErrRecycle(errRecycle);
        error = initFunc(task);
        COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
        error = SubmitCaptureControlTask(task);
        COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
        taskErrRecycle.ReleaseGuard();
        return RT_ERROR_NONE;
    };

    rtError_t error = allocSubmit(TS_TASK_TYPE_CAPTURE_CONDITION, conditionTask, [condHandle](TaskInfo* task) {
        return CaptureConditionTaskInit(task, condHandle);
    });
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "submit main capture condition task failed, stream_id=%d, retCode=%#x.",
        stm->Id_(), error);
    CaptureConditionTaskInfo* const conditionInfo = &(conditionTask->u.captureConditionTask);

    // IF-ELSE/SWITCH 每分支创建 GOTO，WHILE 创建 JumpBack，单分支 IF 无独立出口任务。
    const rtCondTaskType_t condType = condHandle->GetCondType();
    const uint32_t branchCount = static_cast<uint32_t>(condHandle->GetSubCaptureModels().size());
    if (((condType == RT_COND_TASK_TYPE_IF) && (branchCount > 1U)) || (condType == RT_COND_TASK_TYPE_SWITCH)) {
        gotoTasks.reserve(branchCount);
        for (uint32_t branchIndex = 0U; branchIndex < branchCount; ++branchIndex) {
            TaskInfo* gotoTask = nullptr;
            error =
                allocSubmit(TS_TASK_TYPE_CAPTURE_CONDITION_GOTO, gotoTask, [condHandle, branchIndex](TaskInfo* task) {
                    return CaptureConditionGotoTaskInit(task, condHandle, branchIndex);
                });
            COND_RETURN_ERROR(
                error != RT_ERROR_NONE, error,
                "submit capture condition goto task failed, stream_id=%d, branch=%u, retCode=%#x.", stm->Id_(),
                branchIndex, error);
            conditionInfo->controlTaskRefs[branchIndex] = {
                static_cast<uint32_t>(gotoTask->stream->Id_()), static_cast<uint32_t>(gotoTask->id)};
            gotoTasks.push_back(gotoTask);
        }
    } else if (condType == RT_COND_TASK_TYPE_WHILE) {
        error = allocSubmit(TS_TASK_TYPE_CAPTURE_CONDITION_JUMP_BACK, jumpBackTask, [condHandle](TaskInfo* task) {
            return CaptureConditionJumpBackTaskInit(task, condHandle);
        });
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error, "submit capture condition jump back task failed, stream_id=%d, retCode=%#x.",
            stm->Id_(), error);
        conditionInfo->controlTaskRefs[0] = {
            static_cast<uint32_t>(jumpBackTask->stream->Id_()), static_cast<uint32_t>(jumpBackTask->id)};
    }

    error = allocSubmit(TS_TASK_TYPE_NOP, phTask, [](TaskInfo* task) {
        task->taskOwner = static_cast<uint8_t>(TaskOwner::RT_TASK_INNER);
        return NopTaskInit(task);
    });
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "submit capture condition PH task failed, stream_id=%d, retCode=%#x.",
        stm->Id_(), error);
    // PH 固定为末项；引用使用任务实际所属流，支持控制组跨级联段。
    conditionInfo->controlTaskRefs[conditionInfo->controlTaskCount - 1U] = {
        static_cast<uint32_t>(phTask->stream->Id_()), static_cast<uint32_t>(phTask->id)};

    // 捕获时只记录 (streamId, taskId)，物理 SQ 绑定后再解析跳转参数。
    const CaptureTaskRef phTaskRef = {static_cast<uint32_t>(phTask->stream->Id_()), static_cast<uint32_t>(phTask->id)};
    // 各分支 GOTO 共用一个 PH。
    for (TaskInfo* gotoTask : gotoTasks) {
        gotoTask->u.captureConditionControlTask.trueTarget = phTaskRef;
    }
    if (jumpBackTask != nullptr) {
        // WHILE：true 回到 Condition，false 进入 PH。
        jumpBackTask->u.captureConditionControlTask.trueTarget = {
            static_cast<uint32_t>(conditionTask->stream->Id_()), static_cast<uint32_t>(conditionTask->id)};
        jumpBackTask->u.captureConditionControlTask.falseTarget = phTaskRef;
    }

    // 登记 Condition 的实际所属流，避免 PH 创建时级联改变当前捕获流。
    error = PostProcCaptureConditionTask(condHandle, stm, conditionTask->id, conditionTask->stream->Id_());
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    conditionTask->stream->AddConditionTaskId(static_cast<uint16_t>(conditionTask->id));
    if (dev->IsDavidPlatform()) {
        SET_THREAD_TASKID_AND_STREAMID(conditionTask->stream->GetExposedStreamId(), conditionTask->taskSn);
    } else {
        GET_THREAD_TASKID_AND_STREAMID(conditionTask, conditionTask->stream->Id_());
    }
    condHandle->SetSubModelExeStream(conditionTask->stream);
    return RT_ERROR_NONE;
}

rtError_t CaptureSession::SubmitOneToOneCaptureConditionTask(CondHandle* condHandle, Stream* const stm)
{
    rtError_t error = RT_ERROR_NONE;
    Device* const dev = stm->Device_();
    TaskInfo* tsk = nullptr;
    TaskInfo submitTask = {};
    const uint32_t sqeNum =
        (condHandle->GetCondType() == RT_COND_TASK_TYPE_WHILE) ? COND_TASK_WHILE_SQE_NUM : COND_TASK_IF_SWITCH_SQE_NUM;
    tsk = stm->AllocTask(&submitTask, TS_TASK_TYPE_CAPTURE_CONDITION, error, sqeNum);
    NULL_PTR_RETURN_MSG(tsk, error);

    std::function<void()> const errRecycle = [&dev, &tsk]() { (void)dev->GetTaskFactory()->Recycle(tsk); };
    ScopeGuard tskErrRecycle(errRecycle);

    error = cce::runtime::CaptureOneToOneConditionTaskInit(tsk, condHandle);
    ERROR_RETURN(
        error,
        "Capture condition task init failed, model_id=%u, stream_id=%d, task_id=%u, condtype=%s, condsize=%u, "
        "retCode=%#x.",
        condHandle->GetParentModel()->Id_(), stm->Id_(), tsk->id,
        CondTaskTypeToString(condHandle->GetCondType()).c_str(), condHandle->GetCondSize(), error);
    error = SubmitCaptureControlTask(tsk);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to submit capture model condition task, retCode=%#x.", static_cast<uint32_t>(error));
    tskErrRecycle.ReleaseGuard();

    Notify* notify = condHandle->GetSubModelNotify();
    for (Model* mdl : condHandle->GetSubCaptureModels()) {
        CaptureModel* subModel = dynamic_cast<CaptureModel*>(mdl);
        if (subModel == nullptr) {
            continue;
        }
        subModel->SetEndGraphNotify(notify);
    }

    error = PostProcCaptureConditionTask(condHandle, stm, tsk->id, tsk->stream->Id_());
    ERROR_RETURN_MSG_INNER(
        error, "Failed to post proc capture condition task, stream_id=%d, task_id=%u, retCode=%#x.", stm->Id_(),
        tsk->id, static_cast<uint32_t>(error));

    if (dev->IsDavidPlatform()) {
        SET_THREAD_TASKID_AND_STREAMID(tsk->stream->GetExposedStreamId(), tsk->taskSn);
    } else {
        GET_THREAD_TASKID_AND_STREAMID(tsk, stm->AllocTaskStreamId());
    }
    condHandle->SetSubModelExeStream(tsk->stream);
    return RT_ERROR_NONE;
}

rtError_t CaptureSession::StreamAddCondTask(
    CondHandle* condHandle, rtCondTaskParams params, Stream* const stm, uint32_t flags)
{
    UNUSED(flags);
    std::function<void()> const errSubModelRecycle = [&condHandle, &params]() {
        condHandle->SubModelDestroy();
        (void)memset_s(params.modelRIArray, params.size * sizeof(rtModel_t), 0x0U, params.size * sizeof(rtModel_t));
    };
    ScopeGuard subModelErrRecycle(errSubModelRecycle);

    const rtError_t error = condHandle->GetParentModel()->IsSupportDecoupling() ?
                                SubmitMainCaptureConditionTasks(condHandle, stm) :
                                StreamAddOneToOneCondTask(condHandle, stm, flags);
    ERROR_RETURN_MSG_INNER(
        error, "Failed to submit capture condition tasks, retCode=%#x.", static_cast<uint32_t>(error));

    subModelErrRecycle.ReleaseGuard();
    return RT_ERROR_NONE;
}

rtError_t CaptureSession::StreamAddOneToOneCondTask(CondHandle* condHandle, Stream* const stm, uint32_t flags)
{
    UNUSED(flags);
    rtError_t error;
    Notify* notify = condHandle->GetSubModelNotify();
    if (notify == nullptr) {
        notify = new (std::nothrow) Notify(ctx_->Device_()->Id_(), ctx_->Device_()->DevGetTsId());
        COND_RETURN_AND_MSG_OUTER(notify == nullptr, RT_ERROR_NOTIFY_NEW, ErrorCode::EE1013, sizeof(Notify), "new");
        error = notify->SetupWithoutAllocNtyId();
        COND_PROC_RETURN_WARN(error != RT_ERROR_NONE, error, DELETE_O(notify), "Notify setup, retCode=%#x", error);
    }
    condHandle->SetSubModelNotify(notify);

    auto& subModels = condHandle->GetSubCaptureModels();
    Model* firstSubModel = subModels.empty() ? nullptr : subModels[0];
    notify->SetEndGraphModel(firstSubModel);

    return SubmitOneToOneCaptureConditionTask(condHandle, stm);
}

rtError_t CaptureSession::StreamAddToCaptureModelProc(Stream* const stm, Model* const captureMdl, const bool isOriginal)
{
    Stream* captureStream = nullptr;
    const int32_t streamId = stm->Id_();
    if (captureMdl == nullptr) {
        RT_LOG(
            RT_LOG_ERROR, "Capture model is null, device_id=%u, original stream_id=%d.", ctx_->Device_()->Id_(),
            streamId);
        return RT_ERROR_MODEL_NULL;
    }

    if (captureMdl->GetModelType() != RT_MODEL_CAPTURE_MODEL) {
        RT_LOG(
            RT_LOG_ERROR, "model type does not match, device_id=%u, original stream_id=%d, model_id=%u.",
            ctx_->Device_()->Id_(), streamId, captureMdl->Id_());
        return RT_ERROR_INVALID_VALUE;
    }

    CaptureModel* captureModelTmp = dynamic_cast<CaptureModel*>(captureMdl);
    COND_RETURN_AND_MSG_OUTER(
        captureModelTmp->IsCaptureFinish(), RT_ERROR_MODEL_CAPTURE_STATUS, ErrorCode::EE1016,
        "Binding a model running instance to a stream",
        RtFmtMsg(
            "The model (model_id=%u) has finished capturing. Cannot bind the model running instance to the stream "
            "(stream_id=%d)",
            captureMdl->Id_(), streamId));
    COND_RETURN_AND_MSG_OUTER(
        captureModelTmp->IsCaptureInvalid(), RT_ERROR_MODEL_CAPTURE_STATUS, ErrorCode::EE1016,
        "Binding a model running instance to a stream",
        RtFmtMsg(
            "The model (model_id=%u) is invalid because an error occurred during model capture. "
            "Cannot bind the model running instance to the stream (stream_id=%d)",
            captureMdl->Id_(), streamId));

    /* create capture stream */
    rtError_t error =
        ctx_->StreamCreate(0U, RT_STREAM_PERSISTENT, &captureStream, nullptr, captureModelTmp->IsSoftwareSqEnable());
    if (error != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR, "Capture stream create failed, device_id=%u, original stream_id=%d, retCode=%#x.",
            ctx_->Device_()->Id_(), streamId, error);
        return error;
    }

    StreamCapture* const capture = StreamCapture::Create(captureStream);
    if (capture == nullptr) {
        RT_LOG(
            RT_LOG_ERROR, "Failed to allocate stream capture state, device_id=%u, stream_id=%d.",
            ctx_->Device_()->Id_(), captureStream->Id_());
        (void)ctx_->StreamDestroy(captureStream);
        return RT_ERROR_MEMORY_ALLOCATION;
    }

    if (captureModelTmp->IsSoftwareSqEnable()) {
        /* add stream to model */
        error = ctx_->ModelAddStream(captureMdl, captureStream, RT_HEAD_STREAM);
    } else {
        /* bind stream to model */
        error = ctx_->ModelBindStream(captureMdl, captureStream, RT_HEAD_STREAM);
    }

    if (error != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR,
            "Bind capture stream failed, device_id=%u, model_id=%u, stream_id=%d, "
            "original stream_id=%d, retCode=%#x.",
            ctx_->Device_()->Id_(), captureMdl->Id_(), captureStream->Id_(), streamId, error);
        (void)ctx_->StreamDestroy(captureStream);
        return error;
    }

    /* stm begin capture */
    const rtStreamCaptureStatus status = stm->GetCaptureStatus();
    /* check capture status again */
    if (status != RT_STREAM_CAPTURE_STATUS_NONE) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1016, "Binding a model running instance to a stream",
            RtFmtMsg(
                "The stream (stream_id=%d) is already in capture status. "
                "Cannot bind the model running instance to the stream",
                streamId));
        RT_LOG(
            RT_LOG_ERROR, "stream is already in capture status, device_id=%u, stream_id=%d, status=%s.",
            ctx_->Device_()->Id_(), streamId, ((status == RT_STREAM_CAPTURE_STATUS_ACTIVE) ? "active" : "invalidated"));

        if (captureModelTmp->IsSoftwareSqEnable()) {
            /* steam is add to model, only need destroy model */
            (void)ctx_->ModelDelStream(captureMdl, captureStream);
        } else {
            /* steam is bind to model, only need destroy model */
            (void)ctx_->ModelUnbindStream(captureMdl, captureStream);
        }
        (void)ctx_->StreamDestroy(captureStream);
        return RT_ERROR_STREAM_CAPTURED;
    }

    capture->MarkOrigCaptureStream(isOriginal);
    StreamCapture::EnterCapture(stm, captureStream);
    return RT_ERROR_NONE;
}

rtError_t CaptureSession::CheckCaptureModelIsCaptured(Model* const mdl) const
{
    COND_PROC((mdl == nullptr), return RT_ERROR_NONE);
    CaptureModel* captureModelTmp = dynamic_cast<CaptureModel*>(mdl);
    if (captureModelTmp->GetCaptureModelStatus() != RtCaptureModelStatus::NONE) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1017, "Stream begin capture", "modelRI",
            RtFmtMsg("The model (model_id=%u) is already captured", mdl->Id_()));
        return RT_ERROR_MODEL_CAPTURED;
    }

    return RT_ERROR_NONE;
}

rtError_t CaptureSession::StreamBeginCapture(Stream* const stm, const rtStreamCaptureMode mode, Model* const mdl)
{
    Model* captureModel = mdl;

    BufferAllocator::OpenHugeBuff();
    std::unique_lock<std::mutex> taskLock(ctx_->GetCaptureLock());
    rtError_t error = CheckCaptureModelIsCaptured(mdl);
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "stream begin capture failed, stream_id=%d, model_id=%u.", stm->Id_(),
        mdl->Id_());

    const rtStreamCaptureStatus status = stm->GetCaptureStatus();
    const int32_t streamId = stm->Id_();

    RT_LOG(RT_LOG_INFO, "capture begin, device_id=%u, original stream_id=%d.", ctx_->Device_()->Id_(), streamId);

    /* check capture status */
    COND_RETURN_AND_MSG_OUTER(
        status != RT_STREAM_CAPTURE_STATUS_NONE, RT_ERROR_STREAM_CAPTURED, ErrorCode::EE1016, "Stream begin capture",
        RtFmtMsg(
            "Stream is already in capture status, device_id=%u, stream_id=%d, status=%s", ctx_->Device_()->Id_(),
            streamId, ((status == RT_STREAM_CAPTURE_STATUS_ACTIVE) ? "active" : "invalidated")));

    /* create capture model */
    if (captureModel == nullptr) {
        error = ctx_->ModelCreate(&captureModel, RT_MODEL_CAPTURE_MODEL);
        if (error != RT_ERROR_NONE) {
            RT_LOG(
                RT_LOG_ERROR, "Capture model create failed, device_id=%u, original stream_id=%d, retCode=%#x.",
                ctx_->Device_()->Id_(), streamId, error);
            return error;
        }
    }

    if ((stm->Device_()->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_MODEL_ACL_GRAPH_SOFTWARE_ENABLE)) &&
        (stm->Device_()->CheckFeatureSupport(TS_FEATURE_SOFTWARE_SQ_ENABLE)) &&
        (NpuDriver::CheckIsSupportFeature(ctx_->Device_()->Id_(), FEATURE_TRSDRV_SQ_SUPPORT_DYNAMIC_BIND))) {
        CaptureModel* captureModelTmp = dynamic_cast<CaptureModel*>(captureModel);
        captureModelTmp->SetSoftwareSqEnable();
        if (Runtime::Instance()->GetConnectUbFlag()) {
            captureModelTmp->SetUseDwqe(true);
        }
        RT_LOG(
            RT_LOG_DEBUG, "Capture model set software sq enable, device_id=%u, model_id=%u", ctx_->Device_()->Id_(),
            captureModel->Id_());
        uint32_t val = RT_CAPABILITY_NOT_SUPPORT;
        (void)stm->Device_()->Driver_()->CheckSupportPcieBarCopy(ctx_->Device_()->Id_(), val, false);
        bool isPcieBarSupport = (val == RT_CAPABILITY_SUPPORT);
        if (stm->Device_()->CheckFeatureSupport(TS_FEATURE_SUPPORT_ACLGRAPH_DECOUPLING) && isPcieBarSupport) {
            captureModelTmp->SetSupportDecouplingEnable();
        }
    }

    error = StreamAddToCaptureModelProc(stm, captureModel, true);
    if (error != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR,
            "add stream to capture model failed, device_id=%u, model_id=%u, "
            "original stream_id=%d, retCode=%#x.",
            ctx_->Device_()->Id_(), captureModel->Id_(), streamId, error);
        (void)ctx_->ModelDestroy(captureModel);
        return error;
    }

    error = CaptureModeEnter(stm, mode);
    if (error != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR, "Failed to enter capture mode, device_id=%u, original stream_id=%d, retCode=%#x.",
            ctx_->Device_()->Id_(), streamId, error);
        ClearCaptureModel(stm, captureModel);
        return error;
    }

    CondHandle* condHandle = nullptr;
    /* 父model取到的condHandle是nullptr，接口不返错 */
    CaptureModel* captureMdl = dynamic_cast<CaptureModel*>(captureModel);
    (void)GetValidatedObject<CondHandle>(captureMdl->GetCondHandle(), condHandle);

    RT_LOG(
        RT_LOG_EVENT,
        "capture begin success, device_id=%u, model_id=%u"
        " original stream_id=%d, capture stream_id=%d, stream_status=%s, isSubmodel=%u, parent model_id=%u.",
        ctx_->Device_()->Id_(), captureMdl->Id_(), streamId, stm->GetCaptureStream()->Id_(),
        StreamCaptureStatusToString(stm->GetCaptureStatus()).c_str(), captureMdl->IsSubCaptureModel(),
        (condHandle != nullptr) ? condHandle->GetParentModel()->Id_() : MAX_UINT32_NUM);

    return RT_ERROR_NONE;
}

rtError_t CaptureSession::CheckCaptureModelValidity(Model* const captureMdl) const
{
    NULL_PTR_RETURN(captureMdl, RT_ERROR_MODEL_NULL);
    std::list<Stream*> streams = captureMdl->StreamList_();
    COND_RETURN_ERROR(
        (streams.empty() == true), RT_ERROR_STREAM_UNJOINED, "No streams are bound to the capture model, model_id=%u.",
        captureMdl->Id_());

    CaptureModel* const mdl = dynamic_cast<CaptureModel* const>(captureMdl);
    std::set<uint16_t>& streamIds = mdl->GetTaskGroupStreamIds();
    COND_RETURN_AND_MSG_OUTER(
        (!streamIds.empty()), RT_ERROR_STREAM_TASKGRP_STATUS, ErrorCode::EE1018, "Stream end capture",
        RtFmtMsg(
            "A task group in the model (model_id=%u) has been started but not ended. "
            "Call aclmdlRICaptureTaskGrpEnd to finish it before ending the capture",
            captureMdl->Id_()));

    bool isOnlyOrigStream = true;
    bool hasRecordOrigStream = false;
    int32_t origStreamId = -1;
    for (auto it = streams.begin(); it != streams.end(); it++) {
        const StreamCapture* const capture = StreamCapture::Get(*it);
        const bool isOriginal = (capture != nullptr) && capture->IsOrigCaptureStream();
        if (isOriginal) {
            origStreamId = (*it)->Id_();
        }
        const bool isLastLevel = (capture == nullptr) ? true : capture->IsLastLevelCaptureStream();
        if (isOriginal || (!isLastLevel) || mdl->IsAddStream(*it)) {
            continue;
        }

        isOnlyOrigStream = false;
        const int32_t streamId = (*it)->Id_();
        const uint32_t taskId = (*it)->GetLastTaskId();
        Event* event = nullptr;
        CaptureCntNotify cntInfo = {0, 0U};
        const rtError_t ret =
            GetCaptureEventFromTask(ctx_->Device_(), static_cast<uint32_t>(streamId), taskId, event, cntInfo);
        COND_RETURN_WITH_NOLOG((ret != RT_ERROR_NONE), ret);
        COND_RETURN_ERROR(
            (event == nullptr), RT_ERROR_EVENT_NULL, "No event object, stream_id=%d, task_id=%u.", streamId, taskId);
        COND_RETURN_AND_MSG_OUTER(
            (event->GetEventFlag() == RT_EVENT_EXTERNAL), RT_ERROR_STREAM_UNJOINED, ErrorCode::EE1017,
            "Capture model validity check", "capture model",
            RtFmtMsg(
                "In the cross-stream capture scenario, the last task (task_id=%u) on the sub stream (stream_id=%d) is "
                "not an event record task. Call aclrtRecordEvent on the sub stream to deliver an event record task",
                taskId, streamId));
        COND_RETURN_AND_MSG_OUTER(
            (event->IsCaptureStreamWaited() == false), RT_ERROR_STREAM_UNJOINED, ErrorCode::EE1017,
            "Capture model validity check", "capture model",
            RtFmtMsg(
                "In the cross-stream capture scenario, the last task (task_id=%u, event_id=%d) on the sub stream "
                "(stream_id=%d) lacks the corresponding event wait task",
                taskId, event->EventId_(), streamId));
        if (event->IsRecordOrigCaptureStream(*it)) {
            hasRecordOrigStream = true;
        }
    }
    COND_RETURN_AND_MSG_OUTER(
        ((isOnlyOrigStream == false) && (hasRecordOrigStream == false)), RT_ERROR_STREAM_UNJOINED, ErrorCode::EE1017,
        "Capture model validity check", "capture model",
        RtFmtMsg(
            "In the cross-stream capture scenario, the origin stream (stream_id=%u) has no event wait task, "
            "indicating that the sub stream is not joined back to the origin stream",
            static_cast<uint32_t>(origStreamId)));
    return RT_ERROR_NONE;
}

rtError_t CaptureSession::AddEventToAddedCaptureStream(Stream* const oriSingleStm, CaptureModel* const captureMdl)
{
    rtError_t error = RT_ERROR_NONE;
    auto& streams = captureMdl->GetAddStreamMap();
    for (auto& streamObj : streams) {
        error = CaptureStreamRecordWait(ctx_, streamObj.first, oriSingleStm);
        ERROR_RETURN(
            error,
            "Join added capture stream failed, device_id=%u, original stream_id=%d, model_id=%u, "
            "added stream_id=%d, retCode=%#x.",
            ctx_->Device_()->Id_(), oriSingleStm->Id_(), captureMdl->Id_(), streamObj.first->Id_(), error);
    }
    return error;
}

void CaptureSession::ClearCaptureModel(Stream* const stm, Model* mdl)
{
    StreamCapture::ExitCapture(stm);
    /* steam is bound to model, only need destroy model */

    if (mdl != nullptr) {
        CaptureModel* captureModel = dynamic_cast<CaptureModel* const>(mdl);
        COND_PROC(captureModel == nullptr, return;);

        /* 子model不在这里单独销毁，随父model销毁 */
        COND_PROC(captureModel->IsSubCaptureModel(), return;);
        (void)ctx_->ModelDestroy(mdl);
    }
}

bool CaptureSession::CheckSubModelsIsEndCapture(const Stream* const captureStream) const
{
    CaptureModel* captureModel = dynamic_cast<CaptureModel*>(captureStream->Model_());
    COND_RETURN_ERROR(
        captureModel == nullptr, false, "capture model is null, capture stream_id=%d.", captureStream->Id_());

    captureModel->ClearCachedAllSubModels();
    bool isEndCapture = captureModel->CheckSubModelsIsEndCapture();
    COND_RETURN_ERROR(
        !isEndCapture, false, "sub capture model has not ended capture, capture model_id=%d.", captureModel->Id_());

    return true;
}

rtError_t CaptureSession::StreamEndCapture(Stream* const stm, Model** const captureMdl)
{
    RT_LOG(RT_LOG_INFO, "capture end, device_id=%u, original stream_id=%d.", ctx_->Device_()->Id_(), stm->Id_());
    *captureMdl = nullptr;
    std::unique_lock<std::mutex> taskLock(ctx_->GetCaptureLock());
    const rtStreamCaptureStatus status = stm->GetCaptureStatus();
    /* check capture status */
    COND_RETURN_AND_MSG_OUTER(
        status == RT_STREAM_CAPTURE_STATUS_NONE, RT_ERROR_STREAM_NOT_CAPTURED, ErrorCode::EE1018, "Stream end capture",
        RtFmtMsg(
            "The stream (stream_id=%d) is not in capture status, call rtStreamBeginCapture API to capture stream first",
            stm->Id_()));

    Stream* captureStream = stm->GetCaptureStream();
    NULL_STREAM_PTR_RETURN_MSG(captureStream);
    const StreamCapture* const capture = StreamCapture::Get(captureStream);
    COND_RETURN_AND_MSG_OUTER(
        (capture == nullptr) || (!capture->IsOrigCaptureStream()), RT_ERROR_STREAM_CAPTURE_UNMATCHED, ErrorCode::EE1016,
        "Stream end capture",
        RtFmtMsg(
            "The capture was not initiated in this stream (stream_id=%d). "
            "Call aclmdlRICaptureEnd with the stream used by aclmdlRICaptureBegin",
            stm->Id_()));

    rtError_t error = CheckCaptureStreamThreadIsMatch(stm);
    COND_PROC_RETURN_ERROR(error != RT_ERROR_NONE, error, CaptureModeExit(stm); ClearCaptureModel(stm);
                           , "end capture in the wrong thread.");
    CaptureModeExit(stm);

    Model* captureModel = captureStream->Model_();
    if (captureModel == nullptr) {
        RT_LOG(
            RT_LOG_ERROR, "captureModel is null, device_id=%u, origin stream_id=%d, status=%s.", ctx_->Device_()->Id_(),
            stm->Id_(), ((status == RT_STREAM_CAPTURE_STATUS_ACTIVE) ? "active" : "invalidated"));
        ClearCaptureModel(stm);
        return RT_ERROR_MODEL_NULL;
    }

    CaptureModel* captureModelTmp = RtPtrToPtr<CaptureModel*, Model*>(captureModel);
    if (status == RT_STREAM_CAPTURE_STATUS_INVALIDATED) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1016, "Stream end capture",
            RtFmtMsg(
                "The current stream (stream_id=%d, model_id=%u) is invalid because an error occurred during model "
                "capture",
                stm->Id_(), captureModel->Id_()));
        ClearCaptureModel(stm, captureModel);
        return RT_ERROR_STREAM_CAPTURE_INVALIDATED;
    }
    if (captureModelTmp->IsCaptureInvalid()) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1016, "Stream end capture",
            RtFmtMsg(
                "The current model (model_id=%u) is invalid because an error occurred during model capture",
                captureModel->Id_()));
        ClearCaptureModel(stm, captureModel);
        return RT_ERROR_STREAM_CAPTURE_INVALIDATED;
    }

    const bool isCaptureFinished = CheckSubModelsIsEndCapture(captureStream);

    COND_PROC_RETURN_AND_MSG_OUTER(
        !isCaptureFinished, RT_ERROR_STREAM_SUB_ACLGRAPH_IS_CAPTURING, ErrorCode::EE1016,
        ClearCaptureModel(stm, captureModel), "Stream end capture",
        RtFmtMsg("Sub ACL Graph is capturing, stream_id=%d, capture stream_id=%d", stm->Id_(), captureStream->Id_()));

    error = CheckCaptureModelValidity(captureModel);
    COND_PROC_RETURN_ERROR(
        error != RT_ERROR_NONE, error, ClearCaptureModel(stm, captureModel),
        "Failed to verify the validity of the capture model, retCode=%#x.", static_cast<uint32_t>(error));

    captureStream = stm->GetCaptureStream();
    NULL_PTR_PROC_RETURN_ERROR(captureStream, RT_ERROR_STREAM_NULL, ClearCaptureModel(stm, captureModel));
    error = AddEventToAddedCaptureStream(stm, static_cast<CaptureModel*>(captureModelTmp));
    if (error != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR,
            "set event for add capture stream failed, device_id=%u, origin stream_id=%d, "
            "capture model_id=%u, stream_id=%d, retCode=%#x.",
            ctx_->Device_()->Id_(), stm->Id_(), captureModel->Id_(), captureStream->Id_(), error);
        ClearCaptureModel(stm, captureModel);
        return error;
    }

    error = captureModelTmp->ResetCaptureEvents(stm);
    COND_PROC_RETURN_ERROR(
        error != RT_ERROR_NONE, error, ClearCaptureModel(stm, captureModel),
        "Failed to reset capture events, retCode=%#x.", static_cast<uint32_t>(error));

    Api* const apiObj = Runtime::Instance()->ApiImpl_();
    // 重新取一下capture 流，前面可能会在capture 流上下任务，导致级联
    captureStream = stm->GetCaptureStream();
    NULL_PTR_PROC_RETURN_ERROR(captureStream, RT_ERROR_STREAM_NULL, ClearCaptureModel(stm, captureModel));
    // 子模型主流拼入父条件流，由 GOTO/JumpBack/PH 返回，无需独立 EndGraph。
    const bool skipFlattenedSubModelEndGraph =
        captureModelTmp->IsSupportDecoupling() && captureModelTmp->IsSubCaptureModel();
    if (!skipFlattenedSubModelEndGraph) {
        error = apiObj->ModelEndGraph(captureModel, captureStream, 0U);
        if ((error == RT_ERROR_DRV_NO_NOTIFY_RESOURCES) || (error == RT_ERROR_DRV_NO_RESOURCES)) {
            RT_LOG_OUTER_MSG_IMPL(
                ErrorCode::EE1023, "Alloc Notify resource",
                RtFmtMsg(
                    "Insufficient Notify resources for ACL Graph (model_id=%u, device_id=%u). Reduce concurrent graph "
                    "executions, wait for running graphs to complete, or release unused graphs before retrying",
                    captureModel->Id_(), ctx_->Device_()->Id_()));
        }
        COND_PROC_RETURN_ERROR(
            error != RT_ERROR_NONE, error, ClearCaptureModel(stm, captureModel),
            "capture model end graph failed, device_id=%u, origin stream_id=%d, "
            "capture model_id=%u, stream_id=%d, retCode=%#x.",
            ctx_->Device_()->Id_(), stm->Id_(), captureModel->Id_(), captureStream->Id_(), error);
        UpdateEndGraphTaskSqeType(captureStream);
    }

    error = captureModelTmp->EndCaptureAdapterProc();
    COND_PROC_RETURN_ERROR(
        error != RT_ERROR_NONE, error, ClearCaptureModel(stm, captureModel),
        "Failed to run end capture proc, retCode=%#x.", static_cast<uint32_t>(error));

    if (!captureModelTmp->IsSoftwareSqEnable()) {
        error = captureModel->LoadComplete();
        COND_PROC_RETURN_ERROR(
            error != RT_ERROR_NONE, error, ClearCaptureModel(stm, captureModel),
            "capture model load complete failed, device_id=%u, origin stream_id=%d, "
            "capture model_id=%u, stream_id=%d, retCode=%#x.",
            ctx_->Device_()->Id_(), stm->Id_(), captureModel->Id_(), captureStream->Id_(), error);
    } else if (Runtime::Instance()->GetConnectUbFlag() && !captureModelTmp->IsUseDwqe()) {
        // ub + software sq enable
        for (Stream* innerStm : captureModelTmp->StreamList_()) {
            if (innerStm != nullptr) {
                error = StreamJettyHandler::PrepareJettyOnModelEnd(innerStm, JettyType::JETTY_TYPE_H2D);
                COND_PROC_RETURN_ERROR(
                    error != RT_ERROR_NONE, error, ClearCaptureModel(stm, captureModel),
                    "Failed to prepare jetty on capture end, stream_id=%d, type=%s(%d), retCode=%#x.", innerStm->Id_(),
                    JettyTypeName(JettyType::JETTY_TYPE_H2D), static_cast<int32_t>(JettyType::JETTY_TYPE_H2D), error);

                error = StreamJettyHandler::PrepareJettyOnModelEnd(innerStm, JettyType::JETTY_TYPE_D2D_IN_BOARD);
                COND_PROC_RETURN_ERROR(
                    error != RT_ERROR_NONE, error, ClearCaptureModel(stm, captureModel),
                    "Failed to prepare jetty on capture end, stream_id=%d, type=%s(%d), retCode=%#x.", innerStm->Id_(),
                    JettyTypeName(JettyType::JETTY_TYPE_D2D_IN_BOARD),
                    static_cast<int32_t>(JettyType::JETTY_TYPE_D2D_IN_BOARD), error);

                error = StreamJettyHandler::PrepareJettyOnModelEnd(innerStm, JettyType::JETTY_TYPE_D2D_CROSS_BOARD);
                COND_PROC_RETURN_ERROR(
                    error != RT_ERROR_NONE, error, ClearCaptureModel(stm, captureModel),
                    "Failed to prepare jetty on capture end, stream_id=%d, type=%s(%d), retCode=%#x.", innerStm->Id_(),
                    JettyTypeName(JettyType::JETTY_TYPE_D2D_CROSS_BOARD),
                    static_cast<int32_t>(JettyType::JETTY_TYPE_D2D_CROSS_BOARD), error);
            }
        }

        // 检查图粒度所需jetty，当前jetty pool是否能够满足
        JettyManager* const jettyMgr = ctx_->Device_()->GetJettyManager();
        NULL_PTR_PROC_RETURN_ERROR(jettyMgr, RT_ERROR_INVALID_VALUE, ClearCaptureModel(stm, captureModel));
        error = jettyMgr->CheckJettyResourcesForCaptureModel(captureModelTmp);
        COND_PROC_RETURN_ERROR(
            error != RT_ERROR_NONE, error, ClearCaptureModel(stm, captureModel),
            "Insufficient jetty resources for capture model, model_id=%u, retCode=%#x.", captureModelTmp->Id_(),
            static_cast<uint32_t>(error));
    } else {
        // no operation
    }

    (void)captureModel->ModelExecuteType();
    /* stm end capture */
    StreamCapture::ExitCapture(stm);

    error = captureModelTmp->RefreshLogicSqTaskSqesAll();
    if (error != RT_ERROR_NONE) {
        captureModelTmp->SetCaptureModelStatus(RtCaptureModelStatus::FAULT);
        RT_LOG(
            RT_LOG_ERROR, "Refresh logic sq tasks failed after capture, device_id=%u, model_id=%u, retCode=%#x.",
            ctx_->Device_()->Id_(), captureModelTmp->Id_(), static_cast<uint32_t>(error));
        // capture信息已由上面的ExitCapture清理，不能再调用ClearCaptureModel触发重复的ExitCaptureNotify。
        // 子模型随父模型统一销毁，根模型在此直接释放。
        if (!captureModelTmp->IsSubCaptureModel()) {
            (void)ctx_->ModelDestroy(captureModel);
        }
        return error;
    }
    *captureMdl = captureModel;

    RT_LOG(
        RT_LOG_EVENT,
        "capture end success, device_id=%u, original stream_id=%d, capture stream_id=%d, capture model_id=%u.",
        ctx_->Device_()->Id_(), stm->Id_(), captureStream->Id_(), captureModel->Id_());

    return RT_ERROR_NONE;
}

rtError_t CaptureSession::StreamAddToModel(Stream* const stm, Model* const captureMdl)
{
    std::unique_lock<std::mutex> taskLock(ctx_->GetCaptureLock());
    return static_cast<CaptureModel*>(captureMdl)->AddStreamToCaptureModel(stm);
}

namespace {

ContextExtension* CreateCaptureSession(Context* const ctx)
{
    if (ctx == nullptr) {
        return nullptr;
    }
    return new (std::nothrow) CaptureSession(ctx);
}

StreamExtension* CreateStreamCapture(Stream* const stm)
{
    UNUSED(stm);
    return new (std::nothrow) StreamCapture;
}

rtError_t CreateSubCaptureModels(
    Context* const ctx, CondHandle* const condHandle, rtCondTaskParams params, Stream* const stm)
{
    CaptureSession* const captureSession = GetCaptureSession(ctx);
    NULL_PTR_RETURN_MSG(captureSession, RT_ERROR_CONTEXT_BASE);
    return captureSession->CreateSubCaptureModels(condHandle, params, stm);
}

static rtError_t AddCaptureConditionTasks(
    Context* const ctx, CondHandle* const condHandle, rtCondTaskParams params, Stream* const stm, const uint32_t flags)
{
    CaptureSession* const captureSession = GetCaptureSession(ctx);
    NULL_PTR_RETURN_MSG(captureSession, RT_ERROR_CONTEXT_BASE);
    return captureSession->StreamAddCondTask(condHandle, params, stm, flags);
}

void SetTaskGroupErrCode(const Stream* const stm, const rtError_t errorCode)
{
    Stream* const captureStream = stm->GetCaptureStream();
    const Stream* const modelStream = (captureStream == nullptr) ? stm : captureStream;
    CaptureModel* const captureModel = dynamic_cast<CaptureModel*>(modelStream->Model_());
    if (captureModel == nullptr) {
        RT_LOG(RT_LOG_ERROR, "capture model is NULL, stream_id=%d.", stm->Id_());
        return;
    }
    captureModel->TerminateCapture();
    captureModel->SetTaskGroupErrCode(errorCode);
}

uint32_t GenerateSeqId(Model* const model) { return dynamic_cast<CaptureModel*>(model)->GenerateSeqId(); }

Model* GetModelIfCapture(Model* const model) { return dynamic_cast<CaptureModel*>(model); }

void ReleaseCaptureArgHandle(Model* const model, const uint16_t streamId, const uint16_t taskId)
{
    dynamic_cast<CaptureModel*>(model)->ReleaseTaskArgHandle(streamId, taskId);
}

bool IsCaptureFinish(const Model* const model)
{
    const CaptureModel* const captureModel = dynamic_cast<const CaptureModel*>(model);
    return (captureModel != nullptr) && captureModel->IsCaptureFinish();
}

static bool CaptureFuncRegister()
{
    const CaptureFunc funcs = {
        .createContextExtension = &CreateCaptureSession,
        .createStreamExtension = &CreateStreamCapture,
        .createSubCaptureModels = &CreateSubCaptureModels,
        .streamAddCondTask = &AddCaptureConditionTasks,
        .detachCaptureEvent = &DetachCaptureEvent,
        .setTaskGroupErrCode = &SetTaskGroupErrCode,
        .allocCaptureTask = &StreamCapture::AllocTask,
        .generateSeqId = &GenerateSeqId,
        .getModelIfCapture = &GetModelIfCapture,
        .releaseArgHandle = &ReleaseCaptureArgHandle,
        .isCaptureFinish = &IsCaptureFinish,
        .cacheCaptureTaskId = &CacheCaptureTaskId,
        .getCacheOpInfoSwitch = &GetStreamCacheOpInfoSwitch,
        .setCacheOpInfoOriginSwitch = &SetStreamCacheOpInfoOriginSwitch,
        .isOrigCaptureStream = &IsOriginalCaptureStream,
        .resetTaskGroup = &ResetStreamTaskGroup,
        .updateTask = &UpdateStreamTask,
        .packingTaskGroup = &PackStreamTaskGroup,
    };
    RegCaptureFunc(funcs);
    return true;
}

static bool g_captureFuncRegister = CaptureFuncRegister();

} // namespace

bool IsCaptureSessionExist(const Context* const ctx)
{
    if (ctx == nullptr) {
        return false;
    }
    return (dynamic_cast<CaptureSession*>(ctx->GetExtension()) != nullptr);
}

CaptureSession* GetCaptureSession(const Context* const ctx)
{
    if (ctx == nullptr) {
        return nullptr;
    }
    ContextExtension* const extension = ctx->EnsureExtension();
    return dynamic_cast<CaptureSession*>(extension);
}

} // namespace runtime
} // namespace cce
