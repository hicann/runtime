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
#include "runtime/event.h"
#include "runtime/base.h"
#include "event_david.hpp"
#include "event_c.hpp"
#include "stream_david.hpp"
#include "cnt_notify_res.hpp"
#include "device.hpp"
#include "osal.hpp"
#include "runtime.hpp"
#include "api.hpp"
#include "npu_driver.hpp"
#include "task.hpp"
#include "error_message_manage.hpp"
#include "profiler.hpp"
#include "thread_local_container.hpp"
#include "task_info.hpp"
#include "task_submit.hpp"
#include "task_recycle.hpp"
#include "stream_sqcq_manage.hpp"
#include "context.hpp"
namespace cce {
namespace runtime {
DavidEvent::DavidEvent(Device* device, uint64_t eventFlag, Context* ctx, bool isNewMode)
    : Event(device, eventFlag, ctx, false, isNewMode)
{
    if (isNewMode || eventFlag == RT_EVENT_DEFAULT) {
        isCntNotify_ = true;
    }
    SetRecordStatus(DavidEventState_t::EVT_NOT_RECORDED);
    if (isNewMode) {
        SetRecordStatus(DavidEventState_t::EVT_RECORDED);
    }
}

DavidEvent::~DavidEvent() noexcept
{
    (void)DestroyCrossEventSharedInfo(device_, notifySharedInfo_);
    if ((eventId_ != INVALID_EVENT_ID) && !isCntNotify_) {
        RT_LOG(RT_LOG_DEBUG, "DavidEvent FreeEventIdFromDrv");
        (void)device_->FreeEventIdFromDrv(eventId_, static_cast<uint32_t>(eventFlag_));
        eventId_ = INVALID_EVENT_ID;
    }
    // 事件析构时所有任务已结束（任务 map 空保证），归还当前绑定资源的引用。
    CntNotifyRes* res = nullptr;
    {
        const std::unique_lock<std::shared_mutex> bindLock(cntResMutex_);
        res = cntRes_.exchange(nullptr, std::memory_order_acq_rel);
    }
    if (res != nullptr) {
        res->Release(); // 归还事件引用；末位则 NotifyIdFree + delete
    }
    RT_LOG(
        RT_LOG_INFO, "event destructor, device_id=%u, recordSize=%llu, waitSize=%llu", device_->Id_(),
        recordResetMap_.size(), waitTaskMap_.size());
}

bool DavidEvent::TryFreeEventIdAndCheckCanBeDelete(const int32_t id, bool isNeedDestroy)
{
    if (!IsHardwareMode()) {
        return Event::TryFreeEventIdAndCheckCanBeDelete(id, isNeedDestroy);
    }

    const std::lock_guard<std::mutex> lock(taskMapMutex_);
    if (isNeedDestroy) { // call from EventDestroy
        SetIsNeedDestroy(isNeedDestroy_.Value() || isNeedDestroy);
        return AreTaskMapsEmptyLocked();
    }
    return isNeedDestroy_.Value() && AreTaskMapsEmptyLocked();
}

bool DavidEvent::DavidUpdateRecordMapAndDestroyEvent(TaskInfo* taskInfo)
{
    const std::lock_guard<std::mutex> lock(taskMapMutex_);
    const auto it = recordResetMap_.find(taskInfo);
    if (it == recordResetMap_.end()) {
        return false;
    }
    recordResetMap_.erase(taskInfo);
    return isNeedDestroy_.Value() && AreTaskMapsEmptyLocked();
}

bool DavidEvent::DavidUpdateWaitMapAndDestroyEvent(TaskInfo* taskInfo)
{
    const std::lock_guard<std::mutex> lock(taskMapMutex_);
    const auto it = waitTaskMap_.find(taskInfo);
    if (it == waitTaskMap_.end()) {
        return false;
    }
    waitTaskMap_.erase(taskInfo);
    return isNeedDestroy_.Value() && AreTaskMapsEmptyLocked();
}

rtError_t DavidEvent::GetCrossDeviceIpcName(char* name, uint32_t len)
{
    std::shared_ptr<Stream> sourceStream;
    const std::lock_guard<std::mutex> lock(recordStateMutex_);
    if (!IsCntNotify()) {
        return GetOrCreateCrossEventSharedInfo(
            device_, static_cast<uint32_t>(eventId_), false, notifySharedInfo_, name, len);
    }

    const int32_t sourceStreamId = latestRecordTask_.streamId;
    const rtError_t error =
        device_->GetStreamSqCqManage()->GetStreamSharedPtrById(static_cast<uint32_t>(sourceStreamId), sourceStream);
    ERROR_RETURN(error, "Failed to get source stream for count notify sharing, stream_id=%d.", sourceStreamId);
    auto* const davidStream = dynamic_cast<DavidStream*>(sourceStream.get());
    NULL_PTR_RETURN_MSG(davidStream, RT_ERROR_STREAM_NULL);
    return davidStream->GetCountNotifyIpcName(eventId_, name, len);
}

rtError_t DavidEvent::GenEventId()
{
    if (IsEventWithoutWaitTask()) { // stream mark or timeline.
        RT_LOG(RT_LOG_INFO, "Stars does not need to allocate an id with flag=%u", eventFlag_);
        return RT_ERROR_NONE;
    }

    Runtime* const rt = Runtime::Instance();
    Driver* devDrv = rt->driverFactory_.GetDriver(NPU_DRIVER);
    NULL_PTR_RETURN(devDrv, RT_ERROR_DRV_NULL);

    const uint32_t eventFlag = (eventFlag_ == RT_EVENT_MC2) ? RT_NOTIFY_MC2 : 0U;
    const rtError_t error = devDrv->NotifyIdAlloc(
        device_->Id_(), RtPtrToPtr<uint32_t*>(&eventId_), device_->DevGetTsId(), eventFlag, false, true);

    if ((error == RT_ERROR_DRV_NO_EVENT_RESOURCES) || (error == RT_ERROR_DRV_NO_RESOURCES)) {
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1023, "Alloc Event resource", "Too many events are created");
    }
    ERROR_RETURN_MSG_INNER(
        error, "Failed to allocate event id, device_id=%u, tsId=%u, retCode=%#x.", device_->Id_(),
        device_->DevGetTsId(), static_cast<uint32_t>(error));
    RT_LOG(
        RT_LOG_INFO, "Event id alloc success, device_id=%u, tsId=%u, eventFlag=%u, event_id=%d", device_->Id_(),
        device_->DevGetTsId(), eventFlag_, eventId_);

    isCntNotify_ = false;
    return error;
}

CntNotifyRes* DavidEvent::AcquireTaskRef()
{
    const std::shared_lock<std::shared_mutex> bindLock(cntResMutex_); // wait/reset 共享读，互不互斥
    CntNotifyRes* const res = cntRes_.load(std::memory_order_acquire);
    if (res != nullptr) {
        res->Acquire();
    }
    return res;
}

rtError_t DavidEvent::AllocEventIdResource(Stream* const stm, int32_t& newEventId)
{
    rtError_t error = RT_ERROR_NONE;
    if (IsEventWithoutWaitTask()) { // stream mark or timeline
        RT_LOG(RT_LOG_INFO, "Stars does not need to allocate an id with flag=%u", eventFlag_);
        return error;
    }

    DavidStream* const davidStm = static_cast<DavidStream*>(stm);
    CntNotifyRes* newRes = davidStm->GetCntNotifyRes();
    if (newRes == nullptr) {
        // ApplyCntNotifyId 成功后 cntNotifyRes_ 必非空，下面对 newRes 的解引用依赖该不变量
        error = davidStm->ApplyCntNotifyId(newEventId);
        if (error != RT_ERROR_NONE) {
            return error;
        }
        newRes = davidStm->GetCntNotifyRes();
    }
    newEventId = static_cast<int32_t>(newRes->GetNotifyId());
    // 事件持有当前绑定资源的一份引用；换绑时先 Acquire 新资源再发布，旧资源引用在发布后、锁外归还。
    // 在途 wait/reset 任务各自持有一份引用，因此换绑/流销毁都不会提前释放旧 id。
    CntNotifyRes* oldRes = nullptr;
    if (cntRes_.load(std::memory_order_acquire) != newRes) {
        const std::unique_lock<std::shared_mutex> bindLock(cntResMutex_);
        CntNotifyRes* const cur = cntRes_.load(std::memory_order_relaxed);
        if (cur != newRes) {
            newRes->Acquire();
            cntRes_.store(newRes, std::memory_order_release);
            oldRes = cur; // 首次绑定时 cur 为 nullptr
        }
    }
    if (oldRes != nullptr) {
        oldRes->Release(); // 锁外归还，避免锁内驱动调用阻塞 wait/reset 读者
    }

    if (unlikely(stm->IsCntNotifyReachThreshold() == true)) {
        bool waitStatus = false;
        while ((error == RT_ERROR_NONE) && (!waitStatus)) {
            error = stm->CheckContextStatus();
            COND_RETURN_ERROR(
                error != RT_ERROR_NONE, error,
                "Failed to check the context status for the stream. Reason: context is abort, status=%#x.",
                static_cast<uint32_t>(error));
            error = QueryEventWaitStatus(true, waitStatus);
        }
        if (unlikely(error != RT_ERROR_NONE)) {
            RT_LOG(
                RT_LOG_ERROR, "Event wait status, device_id=%u, tsId=%u, stream_id=%d, waitStatus=%u, retCode=%#x.",
                device_->Id_(), device_->DevGetTsId(), stm->Id_(), waitStatus, error);
            return error;
        }
    }
    return RT_ERROR_NONE;
}

bool DavidEvent::WaitSendCheck(const Stream* const stm, int32_t& eventId)
{
    // lock id and state
    const std::lock_guard<std::mutex> latestStateLock(recordStateMutex_);

    eventId = eventId_;
    if (stm->GetBindFlag()) {
        return true;
    }
    // new mode
    if (isNewMode_) {
        if (status_ == DavidEventState_t::EVT_RECORDED) {
            RT_LOG(RT_LOG_INFO, "wait first, return success. device_id=%u, event_id=%d", device_->Id_(), eventId_);
            return false;
        }
        if (eventId == INVALID_EVENT_ID) {
            RT_LOG(
                RT_LOG_ERROR, "error status, event_id=-1, device_id=%u, stream_id=%d, task_id=%hu", device_->Id_(),
                stm->Id_(), latestRecordTask_.taskId);
            return false;
        }
    }

    const bool isWaitSend = (status_ == DavidEventState_t::EVT_NOT_RECORDED) ||
                            (status_ == DavidEventState_t::EVT_RECORDED && HasReset()) ||
                            ((eventFlag_ & (RT_EVENT_DDSYNC_NS | RT_EVENT_EXTERNAL)) != 0U);
    if (isWaitSend) {
        return true;
    }
    return false;
}

bool DavidEvent::IsRecordCompleted() const
{
    const std::lock_guard<std::mutex> lock(recordStateMutex_);
    return status_ == DavidEventState_t::EVT_RECORDED;
}

void DavidEvent::UpdateLatestRecord(
    const DavidRecordTaskInfo& recordInfo, const DavidEventState_t latestStatus, const uint64_t timeStamp,
    const int32_t newEventId, void* const newEventAddr)
{
    const std::lock_guard<std::mutex> lock(recordStateMutex_);
    if (latestStatus == DavidEventState_t::EVT_NOT_RECORDED) {
        status_ = latestStatus;
        SetRecord(true);
        SetHasReset(false);
        SetTimeStamp(UINT64_MAX);
        SetLatestRecordInfo(recordInfo.taskId, recordInfo.streamId, recordInfo.expectCqeNo);
        if (!IsHardwareMode()) {
            RefreshEventId(newEventId, newEventAddr);
        }
    } else if (latestStatus == DavidEventState_t::EVT_RECORDED) {
        if ((recordInfo.streamId == latestRecordTask_.streamId) && (recordInfo.taskId == latestRecordTask_.taskId) &&
            (recordInfo.expectCqeNo == latestRecordTask_.expectCqeNo)) {
            SetTimeStamp(timeStamp);
            status_ = DavidEventState_t::EVT_RECORDED;
        }
    }
}

uint64_t DavidEvent::ExpectCqeNo_() const
{
    const std::lock_guard<std::mutex> lock(recordStateMutex_);
    return latestRecordTask_.expectCqeNo;
}

void DavidEvent::RecordComplete(
    TaskInfo* const tsk, const uint64_t recTimestamp, const uint64_t recTimeline, const uint64_t cqeNo)
{
    UNUSED(recTimeline);
    const DavidRecordTaskInfo latestRecord = {tsk->stream->Id_(), tsk->id, cqeNo};
    UpdateLatestRecord(latestRecord, DavidEventState_t::EVT_RECORDED, recTimestamp);
}

void DavidEvent::PublishSoftwareRecordResource(
    void* const eventAddr, int32_t eventId, int32_t streamId, uint32_t taskId, uint64_t cqeNo)
{
    const DavidRecordTaskInfo latestRecord = {streamId, taskId, cqeNo};
    UpdateLatestRecord(latestRecord, DavidEventState_t::EVT_NOT_RECORDED, UINT64_MAX, eventId, eventAddr);
    TryFreeLastEventId();
}

rtError_t DavidEvent::ReclaimTask(const bool evtWaitTask)
{
    // Reclaim may modify , so make a copy first.
    UNUSED(evtWaitTask);
    std::unordered_map<TaskInfo*, std::pair<Stream*, uint32_t>> eventTaskMaps;
    {
        const std::lock_guard<std::mutex> reclaimLock(taskMapMutex_);
        eventTaskMaps = waitTaskMap_;
        eventTaskMaps.insert(recordResetMap_.begin(), recordResetMap_.end());
    }

    for (auto& item : eventTaskMaps) {
        Stream* const stm = item.second.first;
        rtError_t error = stm->CheckContextStatus();
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error,
            "Failed to check the context status for the stream. Reason: context is abort, status=%#x.",
            static_cast<int32_t>(error));
        stm->StreamSyncLock();
        (void)TaskReclaimByStream(stm, true);
        stm->StreamSyncUnLock();
    }
    return RT_ERROR_NONE;
}

rtError_t DavidEvent::QueryEventTask(rtEventStatus_t* const status)
{
    std::shared_ptr<Stream> stm = nullptr;
    DavidRecordTaskInfo latestState = GetLatestRecordInfo();
    const uint32_t streamId = static_cast<uint32_t>(latestState.streamId);
    const uint32_t taskId = latestState.taskId;
    rtError_t error = device_->GetStreamSqCqManage()->GetStreamSharedPtrById(static_cast<uint32_t>(streamId), stm);

    COND_RETURN_ERROR_MSG_INNER(
        ((error != RT_ERROR_NONE) || (stm == nullptr)), error,
        "Failed to get stream by id, device_id=%u, stream_id=%u, retCode=%#x.", device_->Id_(), streamId,
        static_cast<uint32_t>(error));
    error = stm->CheckContextStatus();
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error,
        "Failed to check the context status for the stream. Reason: context is abort, status=%#x.",
        static_cast<int32_t>(error));
    if (IsExternalRecordOrWait()) {
        error = QueryExternalEventStatus(status);
    } else {
        error = stm->JudgeHeadTailPos(status, this->recordPos_);
    }

    if (error != RT_ERROR_NONE) {
        return RT_ERROR_NONE;
    }

    if (*status == RT_EVENT_RECORDED && (eventFlag_ & RT_EVENT_TIME_LINE) != 0) {
        const uint64_t curUs = TimeStamp();
        if (curUs == UINT64_MAX) {
            *status = RT_EVENT_INIT;
            stm->StreamSyncLock();
            if (IsExternalRecordOrWait()) {
                device_->WakeUpRecycleThread();
            } else {
                (void)TaskReclaimByStream(stm.get(), false);
            }
            stm->StreamSyncUnLock();
        }
    }
    RT_LOG(
        RT_LOG_INFO, "device_id=%u, event_id=%d, status=" RT_ENUM_LOG_FORMAT("%d") ", stream_id=%u, record task_id=%hu",
        device_->Id_(), eventId_, RT_ENUM_LOG_VALUE(static_cast<int32_t>(*status), RtEventStatusToString(*status)),
        streamId, taskId);
    return RT_ERROR_NONE;
}

rtError_t DavidEvent::WaitTask(const int32_t timeout)
{
    DavidRecordTaskInfo latestState = GetLatestRecordInfo();
    const int32_t streamId = latestState.streamId;
    const uint32_t taskId = latestState.taskId;
    if (IsRecordCompleted()) {
        return RT_ERROR_NONE;
    }
    std::shared_ptr<Stream> stm = nullptr;
    rtError_t error = device_->GetStreamSqCqManage()->GetStreamSharedPtrById(static_cast<uint32_t>(streamId), stm);
    COND_RETURN_ERROR_MSG_INNER(
        ((error != RT_ERROR_NONE) || (stm == nullptr)), error, "Failed to get stream by id, stream_id=%d, retCode=%#x.",
        streamId, static_cast<uint32_t>(error));
    if (stm->IsSeparateSendAndRecycle()) {
        // Events without timeline need no recycle wait when the stream has no concerned task.
        const bool noTimeLineEvent = ((eventFlag_ & RT_EVENT_TIME_LINE) == 0U);
        const bool stmNotConcerned = (stm->latestConcernedTaskId.Value() == MAX_UINT16_NUM);
        const uint16_t concernedTaskId =
            (noTimeLineEvent && stmNotConcerned) ? MAX_UINT16_NUM : static_cast<uint16_t>(taskId);
        error = stm->SynchronizeImpl(taskId, concernedTaskId, timeout);
    } else {
        // if set stream fail mode, need to reclaim task to update error info
        const bool isReclaim = (stm->Context_()->GetCtxMode() == STOP_ON_FAILURE);
        error = stm->WaitTask(isReclaim, taskId, timeout);
    }
    stm.reset();
    return error;
}

rtError_t DavidEvent::Synchronize(int32_t timeout)
{
    if (!HasRecord()) {
        const int32_t deviceId = (device_ == nullptr) ? -1 : static_cast<int32_t>(device_->Id_());
        RT_LOG(RT_LOG_INFO, "No record to synchronize, return success, device_id=%d, event_id=%d.", deviceId, eventId_);
        return RT_ERROR_NONE;
    }

    if (IsExternalRecordOrWait()) {
        return SynchronizeExternalEventStatus(timeout);
    }

    rtError_t error = WaitTask(timeout);
    if (error == RT_ERROR_STREAM_SYNC_TIMEOUT) {
        SetEventSyncTimeoutFlag(true);
        error = RT_ERROR_EVENT_SYNC_TIMEOUT;
    } else {
        SetEventSyncTimeoutFlag(false);
    }

    return error;
}

rtError_t DavidEvent::Query(void) // not support query after reset
{
    rtError_t error = ReclaimTask(false);
    COND_RETURN_ERROR(error != RT_ERROR_NONE, error, "context is abort, status=%#x.", static_cast<int32_t>(error));
    // record(recording) , return RT_ERROR_NONE. record(recorded) return Not complete
    const rtError_t queryResult = (!IsRecordCompleted() && HasRecord()) ? RT_ERROR_EVENT_NOT_COMPLETE : RT_ERROR_NONE;
    RT_LOG(
        RT_LOG_INFO, "device_id=%u, event_id=%d, lateststate=" RT_ENUM_LOG_FORMAT("%d") ", result=%d", device_->Id_(),
        eventId_, RT_ENUM_LOG_VALUE(static_cast<int32_t>(status_), DavidEventStateToString(status_)), queryResult);
    return queryResult;
}

rtError_t DavidEvent::QueryEventStatus(rtEventStatus_t* const status)
{
    rtError_t error = RT_ERROR_NONE;
    // No record , newMode return RT_EVENT_RECORDED oldMode return RT_EVENT_INIT
    if (!HasRecord()) {
        RT_LOG(
            RT_LOG_INFO, "device_id=%u, event_id=%d no record to be queried, return recorded.", device_->Id_(),
            eventId_);
        *status = (isNewMode_) ? RT_EVENT_RECORDED : RT_EVENT_INIT;
        return error;
    }

    if (!IsRecordCompleted()) {
        error = QueryEventTask(status);
    } else {
        *status = RT_EVENT_RECORDED;
    }
    RT_LOG(
        RT_LOG_INFO,
        "device_id=%u, event_id=%d, lateststate=" RT_ENUM_LOG_FORMAT("%d") ", status=" RT_ENUM_LOG_FORMAT("%d"),
        device_->Id_(), eventId_, RT_ENUM_LOG_VALUE(static_cast<int32_t>(status_), DavidEventStateToString(status_)),
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(*status), RtEventStatusToString(*status)));
    return error;
}

rtError_t DavidEvent::QueryEventWaitStatus(const bool disableThread, bool& waitFlag)
{
    UNUSED(disableThread);
    const std::lock_guard<std::mutex> queryLock(taskMapMutex_);
    waitFlag = true;
    if (IsEventWithoutWaitTask() || waitTaskMap_.empty()) {
        RT_LOG(RT_LOG_INFO, "waitTaskNum=%u, flag=%u", waitTaskMap_.size(), eventFlag_);
        return RT_ERROR_NONE;
    }

    for (auto& waitMapItem : waitTaskMap_) {
        Stream* const stm = waitMapItem.second.first;
        waitFlag = false;
        const rtError_t error = stm->QueryWaitTask(waitFlag, waitMapItem.second.second);
        COND_RETURN_ERROR_MSG_INNER(
            error != RT_ERROR_NONE, error, "Failed to query wait status, device_id=%u, retCode=%#x.", device_->Id_(),
            static_cast<uint32_t>(error));
        if (!waitFlag) {
            RT_LOG(
                RT_LOG_INFO, "device_id=%u, event_id=%d, not complete wait stream_id=%d, task_id=%hu", device_->Id_(),
                eventId_, stm->Id_(), waitMapItem.second.second);
            break;
        }
    }
    return RT_ERROR_NONE;
}

rtError_t DavidEvent::ElapsedTime(float32_t* const timeInterval, Event* const base)
{
    DavidEvent* baseEvt = dynamic_cast<DavidEvent*>(base);
    COND_RETURN_ERROR(
        baseEvt == nullptr, RT_ERROR_EVENT_BASE,
        "The start Event backend does not match the David end Event, end_event_id=%d.", EventId_());
    const bool startRecorded = base->HasRecord();
    const bool endRecorded = HasRecord();
    COND_RETURN_AND_MSG_OUTER(
        (!startRecorded) || (!endRecorded), RT_ERROR_EVENT_RECORDER_NULL, ErrorCode::EE1018,
        "Computing the elapsed time between two events",
        RtFmtMsg(
            "At least one Event has not been recorded, start_event_id=%d, start_event_recorded=%u, end_event_id=%d, "
            "end_event_recorded=%u. Record and synchronize both Events before computing their elapsed time",
            base->EventId_(), static_cast<uint32_t>(startRecorded), EventId_(), static_cast<uint32_t>(endRecorded)));
    const uint64_t curNs = TimeStamp();
    const uint64_t baseNs = baseEvt->TimeStamp();
    const bool startTimestampInvalid = (baseNs == UINT64_MAX);
    const bool endTimestampInvalid = (curNs == UINT64_MAX);
    if (startTimestampInvalid || endTimestampInvalid) {
        RT_LOG(
            RT_LOG_ERROR, "curNs=%#" PRIx64 ", baseNs=%#" PRIx64 ", curEventId=%d, baseEventId=%d.", curNs, baseNs,
            eventId_, baseEvt->EventId_());
        RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
            ErrorCode::EE1017, "Computing the elapsed time between two events",
            startTimestampInvalid ? (endTimestampInvalid ? "startEvent and endEvent" : "startEvent") : "endEvent",
            RtFmtMsg(
                "Invalid timestamp in the specified Event (start_event_id=%d, end_event_id=%d)", baseEvt->EventId_(),
                EventId_()));
        return RT_ERROR_EVENT_TIMESTAMP_INVALID;
    }

    RT_LOG(
        RT_LOG_DEBUG, "curNs=%#" PRIx64 ", baseNs=%#" PRIx64 ", curEventId=%d, baseEventId=%d.", curNs, baseNs,
        eventId_, baseEvt->EventId_());
    const uint64_t deltaNs = curNs - baseNs;
    *timeInterval = static_cast<float32_t>(static_cast<float64_t>(deltaNs) / RT_DEFAULT_TIMESTAMP_FREQ);

    return RT_ERROR_NONE;
}

rtError_t DavidEvent::GetTimeStamp(uint64_t* const recTimestamp)
{
    COND_RETURN_AND_MSG_OUTER(
        !HasRecord(), RT_ERROR_EVENT_RECORDER_NULL, ErrorCode::EE1018, "Obtaining an Event timestamp",
        RtFmtMsg(
            "Event (event_id=%d) has not been recorded. Record and synchronize the Event before querying its timestamp",
            EventId_()));
    uint64_t curUs = UINT64_MAX;
    DavidEventState_t recordState = DavidEventState_t::EVT_NOT_RECORDED;
    {
        const std::lock_guard<std::mutex> lock(recordStateMutex_);
        recordState = GetRecordStatus();
        curUs = TimeStamp();
    }
    RT_LOG(RT_LOG_DEBUG, "event_id=%d, timeline=%#" PRIx64 ".", eventId_, curUs);
    if (curUs == UINT64_MAX) {
        RT_LOG(
            RT_LOG_ERROR, "Event timestamp is invalid, event_id=%d, record_state=%u.", EventId_(),
            static_cast<uint32_t>(recordState));
        COND_RETURN_AND_MSG_OUTER(
            recordState == DavidEventState_t::EVT_NOT_RECORDED, RT_ERROR_EVENT_TIMESTAMP_INVALID, ErrorCode::EE1018,
            "Obtaining an Event timestamp",
            RtFmtMsg(
                "The timestamp for Event (event_id=%d) is not ready. "
                "Call rtEventSynchronize or rtStreamSynchronize to wait for the latest "
                "Event record to complete before querying its timestamp",
                EventId_()));
        return RT_ERROR_EVENT_TIMESTAMP_INVALID;
    }
    *recTimestamp = curUs / (static_cast<uint64_t>(RT_DEFAULT_TIMESTAMP_FREQ) / 1000U);
    return RT_ERROR_NONE;
}

rtError_t DavidEvent::ClearRecordStatus()
{
    const std::lock_guard<std::mutex> latestStateLock(recordStateMutex_);
    latestRecordTask_.streamId = -1;
    latestRecordTask_.taskId = UINT32_MAX;
    latestRecordTask_.expectCqeNo = 0U;
    SetRecordStatus(DavidEventState_t::EVT_NOT_RECORDED);
    if (isNewMode_) {
        SetRecordStatus(DavidEventState_t::EVT_RECORDED);
    }
    timestamp_ = UINT64_MAX;
    SetRecord(false);
    SetIsNeedDestroy(false);
    SetHasReset(false);
    return RT_ERROR_NONE;
}

bool DavidEvent::IsEventInModel()
{
    if (device_ == nullptr) {
        return false;
    }
    std::shared_ptr<Stream> stm = nullptr;
    rtError_t error = device_->GetStreamSqCqManage()->GetStreamSharedPtrById(latestRecordTask_.streamId, stm);
    if ((error == RT_ERROR_NONE) && (stm != nullptr) && (stm->GetBindFlag())) {
        return true;
    }
    return false;
}

rtError_t DavidEvent::ReAllocId()
{
    if (IsEventWithoutWaitTask() || isNewMode_ || eventFlag_ == RT_EVENT_DEFAULT || eventFlag_ == RT_EVENT_IPC) {
        RT_LOG(RT_LOG_INFO, "Event_id does not need to be reallocated with flag=%u", eventFlag_);
        return RT_ERROR_NONE;
    }

    Runtime* const rt = Runtime::Instance();
    Driver* devDrv = rt->driverFactory_.GetDriver(NPU_DRIVER);
    NULL_PTR_RETURN(devDrv, RT_ERROR_DRV_NULL);
    const rtError_t error = devDrv->ReAllocResourceId(
        device_->Id_(), device_->DevGetTsId(), 0U, static_cast<uint32_t>(eventId_), DRV_NOTIFY_ID);
    ERROR_RETURN(
        error, "Failed to realloc event id, event_id=%d, device_id=%u, retCode=%#x.", eventId_, device_->Id_(),
        static_cast<uint32_t>(error));

    RT_LOG(
        RT_LOG_INFO, "Realloc event_id success, device_id=%u, ts_id=%u, event_id=%d", device_->Id_(),
        device_->DevGetTsId(), eventId_);
    return error;
}

} // namespace runtime
} // namespace cce
