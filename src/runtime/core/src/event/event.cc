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
#include "event.hpp"
#include "runtime_handle_guard.h"
#include "device.hpp"
#include "osal.hpp"
#include "runtime.hpp"
#include "api.hpp"
#include "npu_driver.hpp"
#include "task.hpp"
#include "error_message_manage.hpp"
#include "thread_local_container.hpp"
#include "inner_thread_local.hpp"
#include "task_info.hpp"
#include "task_submit.hpp"
#include "stream_sqcq_manage.hpp"
#include "stub_task.hpp"
#include "memory_task.h"
#include "event_task.h"
#include "event_state_callback_manager.hpp"
#include "stars_cond_isa_define.hpp"
#include "context.hpp"
#include "stream.hpp"

#include <chrono>
#include <cmath>
#include <thread>

namespace cce {
namespace runtime {
namespace {
const char_t* EventStateName(const rtEventState_t state)
{
    switch (state) {
        case INIT:
            return "INIT";
        case RECORDING:
            return "RECORDING";
        case RECORDED:
            return "RECORDED";
        default:
            return "UNKNOWN";
    }
}

constexpr uint8_t EVENT_EXTERNAL_STATUS_INIT = 0U;
constexpr uint8_t EVENT_EXTERNAL_STATUS_RECORDED = 1U;
constexpr uint16_t EXTERNAL_EVENT_SYNC_QUERY_TIMES_PER_YIELD = 1000U;
constexpr uint16_t EXTERNAL_EVENT_SYNC_YIELD_TIMES_PER_SLEEP = 5U;
constexpr uint32_t EXTERNAL_EVENT_SYNC_SLEEP_US = 50U;
} // namespace

Event::Event()
    : NoCopy(),
      device_(nullptr),
      isNeedDestroy_(false),
      eventId_(INVALID_EVENT_ID),
      recordPos_(UINT16_MAX),
      timestamp_(UINT64_MAX),
      isNewMode_(false),
      context_(nullptr),
      freeEventId_(INVALID_EVENT_ID),
      timeline_(UINT64_MAX),
      isNotify_(false),
      isEventSyncTimeout_(false),
      isIdAllocFromDrv_(false),
      isSync_(false),
      hasRecord_(false),
      hasReset_(false),
      isDestroySync_(false)
{
    latestRecord_.streamId = -1;
    latestRecord_.taskId = UINT32_MAX;
    latestRecord_.state = INIT;
    latestRecord_.expectCqeNo = 0ULL;
    eventFlag_ = Runtime::Instance()->GetDisableThread() ? UINT64_MAX : RT_EVENT_DEFAULT;
}

Event::Event(Device* device, uint64_t eventFlag, Context* ctx, bool isSync, bool isNewMode, bool isExtendId)
    : NoCopy(),
      device_(device),
      isNeedDestroy_(false),
      eventId_(INVALID_EVENT_ID),
      recordPos_(UINT16_MAX),
      eventFlag_(eventFlag),
      timestamp_(UINT64_MAX),
      isNewMode_(isNewMode),
      context_(ctx),
      freeEventId_(INVALID_EVENT_ID),
      timeline_(UINT64_MAX),
      isNotify_(false),
      isEventSyncTimeout_(false),
      isIdAllocFromDrv_(false),
      isSync_(isSync),
      hasRecord_(false),
      hasReset_(false),
      isDestroySync_(false),
      isExtendId_(isExtendId)
{
    latestRecord_.streamId = -1;
    latestRecord_.taskId = UINT32_MAX;
    latestRecord_.state = INIT;
    latestRecord_.expectCqeNo = 0U;
}

Event::~Event() noexcept
{
    ResetEmbeddedInnerHandle<Event>(this);
    if (eventId_ != INVALID_EVENT_ID && isIdAllocFromDrv_) {
        device_->FreeEventIdFromDrv(eventId_, eventFlag_, GetDestroySync());
    }
    if (eventAddr_ != nullptr) { // capture with software mode
        device_->FreeExpandingPoolEvent(eventId_);
        eventAddr_ = nullptr;
    }
    if (!IsEventTaskEmpty()) {
#ifndef CFG_DEV_PLATFORM_PC
        RT_LOG(
            RT_LOG_ERROR, "device_id=%u, Event task not empty, recordSize=%zu, waitSize=%zu, idSize=%zu",
            device_->Id_(), recordResetMap_.size(), waitTaskMap_.size(), idMap_.size());
#endif
    }
    if (device_ != nullptr) {
        RT_LOG(
            RT_LOG_INFO, "event destructor, device_id=%u, recordSize=%zu, waitSize=%zu, idSize=%zu", device_->Id_(),
            recordResetMap_.size(), waitTaskMap_.size(), idMap_.size());
        device_ = nullptr;
    }
}

void Event::TryFreeLastEventId()
{
    const std::lock_guard<std::mutex> lock(idMapMutex_);
    if (((IsHardwareMode()) && isNewMode_) || freeEventId_ == INVALID_EVENT_ID) {
        RT_LOG(RT_LOG_INFO, "HardWare NewMode free in DoComplete, oldMode only free at second record.");
        return;
    }
    if (!IsHardwareMode()) {
        device_->FreeExpandingPoolEvent(freeEventId_);
    } else if (device_->IsSupportEventPool() && !isExtendId_) {
        device_->PushNextPoolFreeEventId(freeEventId_);
        device_->WakeUpRecycleThread();
        RT_LOG(RT_LOG_INFO, "pool push recycle event_id=%d.", freeEventId_);
    } else {
        device_->FreeEventIdFromDrv(freeEventId_);
    }
    freeEventId_ = INVALID_EVENT_ID;
}

void Event::EventIdCountSub(const int32_t id, bool isFreeId)
{
    bool needFreeSoftwareEvent = false;
    {
        const std::lock_guard<std::mutex> lock(idMapMutex_);
        if (idMap_.find(id) == idMap_.end()) {
            RT_LOG(RT_LOG_ERROR, "event_id=%d not in idMap", id);
            return;
        }
        if (idMap_[id] > 0U) {
            idMap_[id]--;
        } else {
            RT_LOG(RT_LOG_ERROR, "event_id=%d, count already is 0", id);
        }
        if (idMap_[id] == 0U) {
            if (!IsHardwareMode()) {
                needFreeSoftwareEvent = (eventId_ != id);
            } else if (isFreeId && isIdAllocFromDrv_) {
                device_->FreeEventIdFromDrv(id);
                RT_LOG(RT_LOG_ERROR, "event_id=%d, error free", id);
                eventId_ = (eventId_ == id) ? INVALID_EVENT_ID : eventId_;
            } else {
                // No driver event id needs freeing in this branch.
            }
            idMap_.erase(id);
        }
    }
    if (needFreeSoftwareEvent && (device_ != nullptr)) {
        device_->FreeExpandingPoolEvent(id);
    }
}

void Event::PublishSoftwareRecordResource(
    void* const eventAddr, int32_t eventId, int32_t streamId, uint32_t taskId, uint64_t cqeNo)
{
    RecordTaskInfo latestRecord = {streamId, taskId, RECORDING, cqeNo};
    UpdateLatestRecord(latestRecord, eventId, UINT64_MAX, UINT64_MAX, eventAddr);
    TryFreeLastEventId();
}

rtError_t Event::TrySwitchToSoftwareMode()
{
    if (!IsHardwareMode()) {
        return RT_ERROR_NONE;
    }
    const std::lock_guard<std::mutex> recordLock(recordStateMutex_);
    if (HasRecord() || (latestRecord_.state != INIT)) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1018, "Switching an Event from hardware mode to software mode",
            RtFmtMsg(
                "Event (event_id=%d) must be switched to software mode before initiating its first Record operation",
                eventId_));
        return RT_ERROR_INVALID_VALUE;
    }
    SoftwareModeEnable();
    return RT_ERROR_NONE;
}

bool Event::TryFreeEventIdAndCheckCanBeDelete(const int32_t id, bool isNeedDestroy)
{
    const std::lock_guard<std::mutex> lock(idMapMutex_);
#ifndef CFG_DEV_PLATFORM_PC
    if (device_ == nullptr) {
        return false;
    }
#endif
    if (isNeedDestroy) { // call from EventDestroy
        SetIsNeedDestroy(isNeedDestroy_.Value() || isNeedDestroy);
        return idMap_.empty();
    }
    if (idMap_.find(id) == idMap_.end()) { // invalid id return.
        RT_LOG(RT_LOG_ERROR, "device_id=%u, invalid event_id=%d not in map.", device_->Id_(), id);
        return false;
    }

    if (idMap_[id] > 0U) { // do complete success call
        idMap_[id]--;
    } else {
        RT_LOG(RT_LOG_ERROR, "device_id=%u, event_id=%d, count already is 0", device_->Id_(), id);
    }
    RT_LOG(
        RT_LOG_INFO, "device_id=%u, event_id=%d, map_count=%d, isNewMode=%d, isIdFromDrv=%d, newestId=%d",
        device_->Id_(), id, idMap_[id], isNewMode_, isIdAllocFromDrv_, eventId_);
    if (idMap_[id] == 0) { // delete
        if ((!IsHardwareMode()) && eventId_ != id) {
            device_->FreeExpandingPoolEvent(id);
        } else if (isIdAllocFromDrv_ && (isNewMode_ || eventId_ != id)) {
            if (device_->IsSupportEventPool() && !isExtendId_) {
                device_->PushNextPoolFreeEventId(id);
                RT_LOG(RT_LOG_INFO, "pool push recycle event_id=%d.", id);
            } else {
                device_->FreeEventIdFromDrv(id);
            }
            eventId_ = (eventId_ == id) ? INVALID_EVENT_ID : eventId_;
        }
        idMap_.erase(id);
    }
    return isNeedDestroy_.Value() && idMap_.empty();
}

bool Event::AreTaskMapsEmptyLocked() { return waitTaskMap_.empty() && recordResetMap_.empty(); }

bool Event::IsEventTaskEmpty()
{
    const std::lock_guard<std::mutex> isEmptyLock(taskMapMutex_);
    return AreTaskMapsEmptyLocked();
}

bool Event::HasPendingBusyWork()
{
    if (!IsEventTaskEmpty()) {
        return true;
    }
    // Task maps and id map use independent locks. EventDestroy waits in a loop after the public handle is reset, so
    // a transient cross-map snapshot is acceptable and will be rechecked in the next iteration.
    const std::lock_guard<std::mutex> lock(idMapMutex_);
    return !idMap_.empty();
}

rtError_t Event::ProcessBusyWaitIteration(const Runtime* const rtInstance)
{
    if (rtInstance->GetDisableThread()) {
        return ReclaimTask(true);
    }
    return GetFailureStatus();
}

void Event::InsertWaitToMap(TaskInfo* tsk)
{
    const std::lock_guard<std::mutex> insertLock(taskMapMutex_);
    std::pair<Stream*, uint32_t> value;
    value.first = tsk->stream;
    value.second = tsk->id;
    waitTaskMap_[tsk] = value;
}

void Event::DeleteWaitFromMap(TaskInfo* tsk)
{
    const std::lock_guard<std::mutex> deleteLock(taskMapMutex_);
    const auto it = waitTaskMap_.find(tsk);
    if (it == waitTaskMap_.end()) {
        return;
    }
    waitTaskMap_.erase(tsk);
}

void Event::InsertRecordResetToMap(TaskInfo* tsk)
{
    const std::lock_guard<std::mutex> insertLock(taskMapMutex_);
    std::pair<Stream*, uint32_t> value;
    value.first = tsk->stream;
    value.second = tsk->id;
    recordResetMap_[tsk] = value;
}

void Event::DeleteRecordResetFromMap(TaskInfo* tsk)
{
    const std::lock_guard<std::mutex> deleteLock(taskMapMutex_);
    const auto it = recordResetMap_.find(tsk);
    if (it == recordResetMap_.end()) {
        return;
    }
    recordResetMap_.erase(tsk);
}

Notifier* Event::FindFromNotifierMap(uint32_t streamId, uint16_t taskId)
{
    COND_RETURN_WITH_NOLOG(Runtime::Instance()->GetDisableThread(), nullptr);
    uint32_t key = (streamId << 16U) | static_cast<uint32_t>(taskId);
    const auto it = notifierMap_.find(key);
    if (it == notifierMap_.end()) {
        RT_LOG(RT_LOG_DEBUG, "nullptr device_id=%u stream_id=%u, task_id=%hu.", device_->Id_(), streamId, taskId);
        return nullptr;
    } else {
        RT_LOG(RT_LOG_INFO, "trigger device_id=%u, stream_id=%u, task_id=%hu.", device_->Id_(), streamId, taskId);
        return notifierMap_[key];
    }
}

void Event::InsertToNotifierMap(uint32_t streamId, uint16_t taskId, Notifier* value)
{
    if (Runtime::Instance()->GetDisableThread()) {
        return;
    }
    uint32_t key = (streamId << 16U) | static_cast<uint32_t>(taskId);
    const auto it = notifierMap_.find(key);
    if (it != notifierMap_.end()) {
        RT_LOG(
            RT_LOG_ERROR, "device_id=%u, stream_id=%u, task_id=%hu notifier already exists.", device_->Id_(), streamId,
            taskId);
        return;
    } else {
        notifierMap_[key] = value;
        RT_LOG(RT_LOG_INFO, "wait device_id=%u, stream_id=%u, task_id=%hu.", device_->Id_(), streamId, taskId);
    }
}

void Event::DeleteFromNotifierMap(uint32_t streamId, uint16_t taskId)
{
    if (Runtime::Instance()->GetDisableThread()) {
        return;
    }
    uint32_t key = (streamId << 16U) | static_cast<uint32_t>(taskId);
    const auto it = notifierMap_.find(key);
    if (it == notifierMap_.end()) {
        return;
    }
    DELETE_O(notifierMap_[key]);
    notifierMap_.erase(key);
    RT_LOG(RT_LOG_INFO, "device_id=%u, stream_id=%u, task_id=%hu.", device_->Id_(), streamId, taskId);
}

void Event::UpdateLatestRecord(
    RecordTaskInfo& latestRecord, const int32_t newEventId, const uint64_t timeLine, const uint64_t timeStamp,
    void* const newEventAddr)
{
    const std::lock_guard<std::mutex> updateLock(recordStateMutex_);
    if (latestRecord.state == RECORDING) {
        latestRecord_ = latestRecord;
        RefreshEventId(newEventId, newEventAddr);
        SetRecord(true);
        SetHasReset(false);
        timeline_ = UINT64_MAX;
        timestamp_ = UINT64_MAX;
    } else if (latestRecord.state == RECORDED) {
        if ((latestRecord.streamId == latestRecord_.streamId) && (latestRecord.taskId == latestRecord_.taskId) &&
            (latestRecord.expectCqeNo == latestRecord_.expectCqeNo)) {
            timeline_ = timeLine;
            timestamp_ = timeStamp;
            latestRecord_.state = RECORDED;
        }
    } else {
        // no op
    }

    if (latestRecord_.state > RECORDED) {
        RT_LOG(
            RT_LOG_INFO, "invalid status=%s(%u)", EventStateName(latestRecord_.state),
            static_cast<uint32_t>(latestRecord_.state));
        return;
    }

    RT_LOG(
        RT_LOG_INFO,
        "device_id=%u, event_id=%d, cur stream_id=%d, cur task_id=%u, cur cqe_no=%" PRIu64 ", "
        "latest stream_id=%d, latest task_id=%u, latest cqe_no=%" PRIu64 ", status=%d(%s)",
        device_->Id_(), eventId_, latestRecord_.streamId, latestRecord_.taskId, latestRecord_.expectCqeNo,
        latestRecord.streamId, latestRecord.taskId, latestRecord.expectCqeNo, latestRecord_.state,
        EventStateName(latestRecord_.state));
}

void Event::RefreshEventId(int32_t eventid, void* const eventAddr)
{
    // refresh new id, must be lock, may be conflict with TryFreeEventIdAndCheckCanBeDelete.
    const std::lock_guard<std::mutex> lock(idMapMutex_);
    if (isNewMode_ || eventFlag_ == RT_EVENT_DEFAULT) {
        if ((eventId_ != eventid) && (idMap_.find(eventId_) == idMap_.end())) {
            freeEventId_ = eventId_;
        }
        RT_LOG(RT_LOG_INFO, "old event_id=%d, fresh event_id=%d", eventId_, eventid);
        eventId_ = eventid;
        eventAddr_ = eventAddr;
    }
}

rtError_t Event::CreateEventNotifier(Notifier*& notifier)
{
    const std::lock_guard<std::mutex> initLock(initMutex_);
    notifier = OsalFactory::CreateNotifier();
    COND_RETURN_AND_MSG_OUTER(notifier == nullptr, RT_ERROR_NOTIFY_NEW, ErrorCode::EE1013, sizeof(Notifier), "new");
    return RT_ERROR_NONE;
}

rtError_t Event::AllocEventIdResource(Stream* const stm, int32_t& newEventId)
{
    rtError_t error = RT_ERROR_NONE;
    rtError_t errorAbort = RT_ERROR_NONE;
    uint32_t taskId = 0U;
    uint16_t tryCount = 0U;
    bool sawNoEventResources = false;
    const bool isDisableThreadFlag = Runtime::Instance()->GetDisableThread();
    // isExtendId_ capture events bypass the event pool: pool ids are shared and reused by
    // all events, an extend id (SW pool) allocated into it would poison the pool.
    do {
        error = (device_->IsSupportEventPool() && !isExtendId_) ?
                    device_->AllocPoolEvent(&newEventId) :
                    device_->Driver_()->EventIdAlloc(
                        &newEventId, device_->Id_(), device_->DevGetTsId(),
                        (isExtendId_ ? RT_EVENT_FLAG_EXTEND_ID_INTERNAL : 0U), false);
        if (unlikely(error == RT_ERROR_DRV_NO_EVENT_RESOURCES)) {
            if (!sawNoEventResources) {
                sawNoEventResources = true;
                RT_LOG(
                    RT_LOG_DEBUG, "Event IDs unavailable, reclaiming tasks, device_id=%u, stream_id=%d.",
                    device_->Id_(), stm->Id_());
            }
            tryCount++;
            (void)device_->TaskReclaimAllForNoRes(false, taskId);
            errorAbort = stm->CheckContextStatus();
            ERROR_RETURN(
                errorAbort, "Failed to check the context status for the stream. Reason: context is abort, status=%#x.",
                static_cast<uint32_t>(errorAbort));
        }
    } while ((error == RT_ERROR_DRV_NO_EVENT_RESOURCES) && (device_->GetDevStatus() == RT_ERROR_NONE) &&
             ((!isDisableThreadFlag || (tryCount < 1000U))));
    if (error == RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_INFO, "Allocated event ID, alloc_id=%d, event_id=%d, resource_shortage=%s.", newEventId, eventId_,
            sawNoEventResources ? "true" : "false");
    }
    if ((error == RT_ERROR_DRV_NO_EVENT_RESOURCES) && (device_->GetDevStatus() == RT_ERROR_NONE)) {
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1023, "Alloc Event resource", "Too many events are created");
    }
    return error;
}

void Event::InitEventAllocFlag(int32_t streamId)
{
    UNUSED(streamId);
    if (HasRecord()) { // create or first record will Set isIdAllocFromDrv_
        return;
    }
    Runtime* const rt = Runtime::Instance();
    // isSync is true only when stream sync
    if (eventFlag_ == RT_EVENT_MC2) {
        isIdAllocFromDrv_ = true;
        return;
    }
    if (IsEventWithoutWaitTask()) {       // stream mark or timeline.
        if (device_->IsStarsPlatform()) { // stars not alloc id
            RT_LOG(RT_LOG_INFO, "Stars not need to alloc id in this flag=%" PRIu64 "", eventFlag_);
            return;
        }
        if (rt->GetDisableThread()) {
            eventId_ = device_->GetDevProperties().timelineEventId;
        } else {
            // In 1980+virtual, 1910,  use fixEventId TIMELINE_EVENT_ID when flag is RT_EVENT_TIME_LINE
            // stream mark should alloc id.
            eventId_ = (eventFlag_ == RT_EVENT_TIME_LINE) ? TIMELINE_EVENT_ID : INVALID_EVENT_ID;
        }
    }
    isIdAllocFromDrv_ = (eventId_ == INVALID_EVENT_ID);
}

rtError_t Event::GenEventId()
{
    Driver* devDrv = nullptr;
    Runtime* const rt = Runtime::Instance();
    rtError_t error = RT_ERROR_NONE;
    const uint32_t deviceId = device_->Id_();
    const uint32_t tsId = device_->DevGetTsId();
    InitEventAllocFlag();
    if (!isIdAllocFromDrv_) {
        return RT_ERROR_NONE;
    }
    devDrv = rt->driverFactory_.GetDriver(NPU_DRIVER);
    NULL_PTR_RETURN(devDrv, RT_ERROR_DRV_NULL);
    uint32_t eventFlag = ((eventFlag_ == RT_EVENT_MC2) &&
                          (device_->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DRIVER_EVENT_MC2))) ?
                             static_cast<uint32_t>(eventFlag_) :
                             0U;
    if (isExtendId_) {
        eventFlag |= RT_EVENT_FLAG_EXTEND_ID_INTERNAL;
    }
    error = devDrv->EventIdAlloc(&eventId_, deviceId, tsId, eventFlag, true);
    ERROR_RETURN(error, "Failed to allocate event id, device_id=%u, tsId=%u, retCode=%#x.", deviceId, tsId, error);

    RT_LOG(
        RT_LOG_INFO, "Event id alloc success, device_id=%u, tsId=%u, eventFlag=%" PRIu64 ", event_id=%d", deviceId,
        tsId, eventFlag_, eventId_);
    return error;
}

rtError_t Event::ReAllocId()
{
    InitEventAllocFlag();
    if (!isIdAllocFromDrv_ || eventId_ == INVALID_EVENT_ID) {
        return RT_ERROR_NONE;
    }

    Runtime* const rt = Runtime::Instance();
    Driver* devDrv = rt->driverFactory_.GetDriver(NPU_DRIVER);
    NULL_PTR_RETURN(devDrv, RT_ERROR_DRV_NULL);
    const rtError_t error = devDrv->ReAllocResourceId(
        device_->Id_(), device_->DevGetTsId(), 0U, static_cast<uint32_t>(eventId_), DRV_EVENT_ID);
    ERROR_RETURN(
        error, "Failed to realloc event id, eventId=%d, deviceId=%u, retCode=%#x.", eventId_, device_->Id_(),
        static_cast<uint32_t>(error));

    RT_LOG(
        RT_LOG_INFO, "Event id re alloc success, device_id=%u, tsId=%u, event_id=%d", device_->Id_(),
        device_->DevGetTsId(), eventId_);
    return error;
}

rtError_t Event::GetEventID(uint32_t* const evtId) const
{
    if (eventId_ == INVALID_EVENT_ID) { // stream mark / timeline no use
        const bool noIdByDesign = IsHardwareMode() && (eventFlag_ != RT_EVENT_DEFAULT) && IsEventWithoutWaitTask() &&
                                  (!isIdAllocFromDrv_) && (device_ != nullptr) && device_->IsStarsPlatform();
        const bool idAllocatedByRecord = isNewMode_ || (eventFlag_ == RT_EVENT_DEFAULT) || !IsHardwareMode();
        if (noIdByDesign) {
            RT_LOG_OUTER_MSG_IMPL(
                ErrorCode::EE1006, "Obtaining the Event ID", RtFmtMsg("The Event flag %" PRIu64, eventFlag_),
                "The current Event type does not allocate an ID. "
                "Create the Event with RT_EVENT_DDSYNC_NS(0x1U) when an Event ID is required");
        } else if (!HasRecord() && idAllocatedByRecord) {
            RT_LOG_OUTER_MSG_IMPL(
                ErrorCode::EE1018, "Obtaining the Event ID",
                "The Event ID has not been allocated. Record the Event on a stream before obtaining its ID");
        } else {
            RT_LOG_INNER_MSG(
                RT_LOG_ERROR,
                "Failed to obtain Event ID because event_id is invalid, eventFlag=%" PRIu64
                ", hasRecord=%u, isNewMode=%u, hardwareMode=%u, isIdAllocFromDrv=%u.",
                eventFlag_, static_cast<uint32_t>(HasRecord()), static_cast<uint32_t>(isNewMode_),
                static_cast<uint32_t>(IsHardwareMode()), static_cast<uint32_t>(isIdAllocFromDrv_));
        }
        return RT_ERROR_EVENT_RECORDER_NULL;
    }
    *evtId = static_cast<uint32_t>(eventId_);
    return RT_ERROR_NONE;
}

rtError_t Event::Record(Stream* const stm, const bool isApiCall)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(stm, RT_ERROR_STREAM_NULL, "Event recording");
    const std::lock_guard<std::mutex> lockRecord(eventLockForRecord_);
    // 支持record external特性后，software event的record不再仅限于capture场景
    // 普通record + graph wait external场景中，外部会有software event record
    if (!IsHardwareMode()) {
        return RecordSoftwareEvent(stm);
    }
    rtError_t error = RT_ERROR_NONE;
    Device* const dev = stm->Device_();
    TaskInfo submitTask = {};
    rtError_t errorReason;
    TaskInfo* tsk = nullptr;
    TaskFactory* const tskFactory = dev->GetTaskFactory();
    const bool oldHasReset = HasReset(); // for task send fail rollback.
    const bool oldHasRecord = HasRecord();
    int32_t newEventId = INVALID_EVENT_ID;
    tsk = stm->AllocTask(&submitTask, TS_TASK_TYPE_EVENT_RECORD, errorReason);
    COND_RETURN_ERROR_MSG_INNER(
        (tsk == nullptr), errorReason, "Failed to allocate task when event record, stream_id=%d.", stm->Id_());
    if (isNewMode_ || eventFlag_ == RT_EVENT_DEFAULT) {
        InitEventAllocFlag(stm->Id_());
        if (isIdAllocFromDrv_) {
            error = AllocEventIdResource(stm, newEventId);
            ERROR_GOTO_MSG_INNER(
                error, TASK_RECYCLE, "Failed to allocate event id, deviceId=%u, tsId=%u, retCode=%#x.", device_->Id_(),
                device_->DevGetTsId(), static_cast<uint32_t>(error));
        } else {
            const std::lock_guard<std::mutex> lock(idMapMutex_);
            newEventId = eventId_;
        }
    } else {
        const std::lock_guard<std::mutex> lock(idMapMutex_);
        newEventId = eventId_;
    }
    {
        const std::lock_guard<std::mutex> lock(eventLock_);
        error = EventRecordTaskInit(tsk, this, false, newEventId);
        ERROR_GOTO_MSG_INNER(
            error, ERROR_RECYCLE, "Failed to initialize record task, retCode=%#x.", static_cast<uint32_t>(error));
    }
    error = UpdateEventTimeLine(tsk, this); // can not in task init because maybe deadlock
    ERROR_GOTO_MSG_INNER(
        error, ERROR_RECYCLE, "Failed to get timeline buffer, retCode=%#x.", static_cast<uint32_t>(error));
    error = dev->SubmitTask(tsk);
    TryFreeLastEventId();
    if (error == RT_ERROR_NONE) {
        stm->InsertEventTask(tsk);
    }
    ERROR_GOTO_MSG_INNER(
        error, ERROR_RECYCLE, "Failed to submit record task, retCode=%#x.", static_cast<uint32_t>(error));
    if (isApiCall) {
        GET_THREAD_TASKID_AND_STREAMID(tsk, stm->AllocTaskStreamId());
        EventStateCallbackManager::Instance().Notify(stm, this, EventStatePeriod::EVENT_STATE_PERIOD_RECORD);
    }
    isNotify_ = false;
    return RT_ERROR_NONE;

ERROR_RECYCLE:
    DeleteRecordResetFromMap(tsk);
    EventIdCountSub(newEventId, (newEventId != INVALID_EVENT_ID && !IsAbortError(error)));
    SetRecord(oldHasRecord);
    SetHasReset(oldHasReset);
TASK_RECYCLE:
    if (tsk != nullptr) {
        tskFactory->Recycle(tsk);
    }
    return error;
}

bool Event::WaitSendCheck(const Stream* const stm, int32_t& eventId)
{
    // lock id and state
    const std::lock_guard<std::mutex> latestStateLock(recordStateMutex_);
    eventId = eventId_;
    if (stm->GetBindFlag()) {
        EventIdCountAdd(eventId);
        return true;
    }
    // new mode
    if (isNewMode_) {
        if (!HasRecord()) {
            RT_LOG(RT_LOG_INFO, "wait first, return success. device_id=%u, event_id=%d", device_->Id_(), eventId_);
            return false;
        }
        if ((latestRecord_.streamId == stm->Id_()) && (HasRecord())) {
            RT_LOG(
                RT_LOG_INFO,
                "if record first and wait in same stm, return suc, "
                "device_id=%u, event_id=%d, stream_id=%d",
                device_->Id_(), eventId_, stm->Id_());
            return false;
        }
        if (latestRecord_.state == RECORDED) {
            RT_LOG(
                RT_LOG_INFO,
                "record has been executed, wait returned success, device_id=%u, event_id=%d, stream_id=%d,"
                " task_id=%hu",
                device_->Id_(), eventId_, stm->Id_(), latestRecord_.taskId);
            return false;
        }
        if (eventId == INVALID_EVENT_ID) {
            RT_LOG(
                RT_LOG_ERROR, "error status, event_id=-1, device_id=%u, stream_id=%d, task_id=%hu", device_->Id_(),
                stm->Id_(), latestRecord_.taskId);
            return false;
        }
    }
    // record not complete  or (record complete, and reset)
    const bool isWaitSend = (latestRecord_.state != RECORDED) || (latestRecord_.state == RECORDED && HasReset()) ||
                            ((eventFlag_ & (RT_EVENT_DDSYNC_NS | RT_EVENT_EXTERNAL)) != 0U);
    if (isWaitSend) {
        EventIdCountAdd(eventId);
        return true;
    }
    return false;
}

static rtError_t CrossDeviceEventWait(
    Stream* const stm, Event* const evt, const int32_t eventId, const uint32_t recDevId)
{
    if (!IS_SUPPORT_CHIP_FEATURE(
            Runtime::Instance()->GetChipType(), RtOptionalFeatureType::RT_FEATURE_TASK_VALUE_WAIT)) {
        RT_LOG(
            RT_LOG_WARNING, "chip type(%d) does not support mem wait task.",
            static_cast<int32_t>(Runtime::Instance()->GetChipType()));
        return RT_ERROR_NONE;
    }
    rtError_t error = RT_ERROR_NONE;
    Device* const dev = stm->Device_();

    Device* srcDevice = Runtime::Instance()->GetDevice(recDevId, 0);
    if (srcDevice == nullptr) {
        RT_LOG(RT_LOG_ERROR, "Source device not found, device_id=%u.", recDevId);
        evt->EventIdCountSub(eventId);
        return RT_ERROR_DEVICE_NULL;
    }
    const uint64_t addr = CalculateCrossDeviceEventAddr(srcDevice, eventId);
    TaskInfo submitTask = {};
    // Use the MemWait task for cross-device event wait.
    TaskInfo* tsk = stm->AllocTask(&submitTask, TS_TASK_TYPE_MEM_WAIT_VALUE, error, MEM_WAIT_SQE_NUM);
    COND_PROC_RETURN_ERROR_MSG_INNER(
        (tsk == nullptr), error, evt->EventIdCountSub(eventId), "Failed to allocate MemWait task, retCode=%#x.",
        static_cast<uint32_t>(error));
    std::function<void()> const errRecycle = [&dev, &tsk, &evt, eventId]() {
        evt->EventIdCountSub(eventId);
        (void)dev->GetTaskFactory()->Recycle(tsk);
    };
    ScopeGuard tskErrRecycle(errRecycle);
    tsk->typeName = "MEM_WAIT_VALUE";
    tsk->type = TS_TASK_TYPE_MEM_WAIT_VALUE;
    error = MemWaitValueTaskInit(tsk, RtPtrToPtr<void*>(addr), 1UL, MEM_WAIT_VALUE_TYPE_GEQ);
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Failed to init MemWait task, retCode=%#x.", static_cast<uint32_t>(error));
    MemWaitValueTaskInfo* memWaitTask = &tsk->u.memWaitValueTask;
    memWaitTask->event = evt;
    memWaitTask->awSize = RT_STARS_WRITE_VALUE_SIZE_TYPE_8BIT;
    error = dev->SubmitTask(tsk);
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, error, "Failed to submit MemWait task, retCode=%#x.", static_cast<uint32_t>(error));
    tskErrRecycle.ReleaseGuard();
    GET_THREAD_TASKID_AND_STREAMID(tsk, stm->AllocTaskStreamId());
    EventStateCallbackManager::Instance().Notify(stm, evt, EventStatePeriod::EVENT_STATE_PERIOD_WAIT);

    RT_LOG(
        RT_LOG_INFO,
        "Cross device event wait success: device_id=%u, stream_id=%d, "
        "src_dev=%u, event_id=%d.",
        dev->Id_(), stm->Id_(), recDevId, eventId);
    return RT_ERROR_NONE;
}

rtError_t Event::WaitSoftwareEvent(Stream* const stm)
{
    if (captureStream_ != nullptr) {
        return CaptureWaitProcess(stm);
    }
    // 支持record external特性后，普通wait需要也能等software event的record，等待方式为mem-wait
    if (HasRecord() && (eventAddr_ != nullptr) && (eventId_ != INVALID_EVENT_ID)) {
        return ExternalEventWaitProcess(stm);
    }
    if (isNewMode_ && !HasRecord()) {
        RT_LOG(
            RT_LOG_INFO, "software event wait first, return success, device_id=%u, event_id=%d", device_->Id_(),
            eventId_);
        return RT_ERROR_NONE;
    }
    RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
        ErrorCode::EE1018, "Waiting for an event",
        "The software event has not been recorded. Call rtRecordEvent first to record the event on a stream");
    return RT_ERROR_INVALID_VALUE;
}

rtError_t Event::Wait(Stream* const stm, const uint32_t timeout, TaskInfo** capturedTask)
{
    if (capturedTask != nullptr) {
        *capturedTask = nullptr;
    }
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(stm, RT_ERROR_STREAM_NULL, "Waiting for an event");
    if (!IsHardwareMode()) {
        return WaitSoftwareEvent(stm);
    }
    int32_t eventId = INVALID_EVENT_ID;
    if (!WaitSendCheck(stm, eventId)) {
        RT_LOG(RT_LOG_INFO, "no need to wait; return success. device_id=%u, event_id=%d", device_->Id_(), eventId);
        return RT_ERROR_NONE;
    }
    const uint32_t recDevId = device_->Id_();
    if ((!isNotify_) && ((eventFlag_ & (RT_EVENT_DDSYNC_NS | RT_EVENT_EXTERNAL)) == 0U) &&
        (!HasRecord() || (eventId == INVALID_EVENT_ID))) {
        RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
            ErrorCode::EE1018, "Waiting for an event",
            "The event has not been recorded. "
            "Call rtRecordEvent first to record the event on a stream");
        EventIdCountSub(eventId);
        return RT_ERROR_INVALID_VALUE;
    }
    rtError_t error = RT_ERROR_NONE;
    Device* const dev = stm->Device_();
    RT_LOG(RT_LOG_INFO, "record device_id=%u, wait device_id=%u, event_id=%d.", recDevId, dev->Id_(), eventId);
    TaskInfo* tsk = nullptr;
    TaskInfo submitTask = {};
    const bool isRemoteEventWait = (recDevId != dev->Id_());

    if (isRemoteEventWait) {
        return CrossDeviceEventWait(stm, this, eventId, recDevId);
    } else {
        rtError_t errorReason;
        tsk = stm->AllocTask(&submitTask, TS_TASK_TYPE_STREAM_WAIT_EVENT, errorReason);
        COND_PROC_RETURN_ERROR_MSG_INNER(
            (tsk == nullptr), errorReason, EventIdCountSub(eventId), "Failed to allocate task, retCode=%#x.",
            static_cast<uint32_t>(errorReason));

        (void)EventWaitTaskInit(tsk, this, eventId, timeout);
        error = dev->SubmitTask(tsk);

        ERROR_GOTO_MSG_INNER(
            error, ERROR_RECYCLE, "Failed to submit wait task, retCode=%#x.", static_cast<uint32_t>(error));
        GET_THREAD_TASKID_AND_STREAMID(tsk, stm->AllocTaskStreamId());
        if (capturedTask != nullptr && stm->IsCapturing()) {
            *capturedTask = tsk;
        }
        EventStateCallbackManager::Instance().Notify(stm, this, EventStatePeriod::EVENT_STATE_PERIOD_WAIT);
        return RT_ERROR_NONE;
    }

ERROR_RECYCLE:
    DeleteWaitFromMap(tsk);
    EventIdCountSub(eventId);
    (void)dev->GetTaskFactory()->Recycle(tsk);
    return error;
}

// new mode not call
rtError_t Event::Reset(Stream* const stm, TaskInfo** capturedTask)
{
    if (capturedTask != nullptr) {
        *capturedTask = nullptr;
    }
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(stm, RT_ERROR_STREAM_NULL, "Event reset");
    // 支持record external特性后，software event的reset不再仅限capture场景
    // 普通record + graph wait external场景中，可能存在主动reset sof
    if (!IsHardwareMode()) {
        return ResetSoftwareEvent(stm);
    }
    rtError_t error;
    TaskInfo submitTask = {};
    rtError_t errorReason;
    TaskInfo* tsk = nullptr;
    Device* const dev = stm->Device_();
    const bool oldHasReset = HasReset();
    const int32_t eventId = eventId_;
    EventIdCountAdd(eventId);

    tsk = stm->AllocTask(&submitTask, TS_TASK_TYPE_EVENT_RESET, errorReason);
    COND_PROC_RETURN_ERROR_MSG_INNER(
        (tsk == nullptr), errorReason, EventIdCountSub(eventId), "Failed to allocate task, retCode=%#x.",
        static_cast<uint32_t>(errorReason));

    SetHasReset(true);
    (void)EventResetTaskInit(tsk, this, isNotify_, eventId);
    error = dev->SubmitTask(tsk);

    ERROR_GOTO_MSG_INNER(
        error, ERROR_RECYCLE, "Failed to submit reset task, retCode=%#x.", static_cast<uint32_t>(error));
    if (capturedTask != nullptr && stm->IsCapturing()) {
        *capturedTask = tsk;
    }
    return RT_ERROR_NONE;

ERROR_RECYCLE:
    DeleteRecordResetFromMap(tsk);
    EventIdCountSub(eventId);
    SetHasReset(oldHasReset);
    (void)dev->GetTaskFactory()->Recycle(tsk);
    return error;
}

rtError_t Event::NotifierSync(Notifier* notifier, int32_t timeout)
{
    rtError_t error = GetFailureStatus();
    COND_PROC(error != RT_ERROR_NONE, return error);
    if (notifier != nullptr) {
        error = notifier->Wait(timeout);
        COND_PROC(error != RT_ERROR_NONE, return error);
    }

    error = GetFailureStatus();
    COND_PROC(error != RT_ERROR_NONE, return error);

    return RT_ERROR_NONE;
}

rtError_t Event::GetFailureStatus()
{
    const std::lock_guard<std::mutex> queryRecordLock(taskMapMutex_);
    for (const auto& item : recordResetMap_) {
        Stream* const stm = item.second.first;
        if (item.first->type == TS_TASK_TYPE_EVENT_RECORD) {
            COND_RETURN_ERROR(
                (stm->GetFailureMode() == ABORT_ON_FAILURE), stm->GetError(), "device_id=%u, the stream_id=%d is ABORT",
                device_->Id_(), stm->Id_());
        }
    }
    return RT_ERROR_NONE;
}

void Event::RecordComplete(
    TaskInfo* const tsk, const uint64_t recTimestamp, const uint64_t recTimeline, const uint64_t cqeNo)
{
    const std::lock_guard<std::mutex> lock(eventLock_);
    RecordTaskInfo latestRecord = {tsk->stream->Id_(), tsk->id, RECORDED, cqeNo};
    UpdateLatestRecord(latestRecord, INVALID_EVENT_ID, recTimeline, recTimestamp);
    MEMORY_FENCE();
    Notifier* notifier = FindFromNotifierMap(static_cast<uint32_t>(tsk->stream->Id_()), tsk->id);
    if (notifier != nullptr) {
        notifier->Triger();
        RT_LOG(
            RT_LOG_INFO, "notifier trigger, device_id=%u, stream_id=%d, task_id=%hu.", device_->Id_(),
            tsk->stream->Id_(), tsk->id);
    }
    DeleteRecordResetFromMap(tsk);
}

rtError_t Event::ReclaimTask(const bool evtWaitTask)
{
    // Reclaim may modify , so make a copy first.
    std::unordered_map<TaskInfo*, std::pair<Stream*, uint32_t>> eventTaskMaps;
    {
        const std::lock_guard<std::mutex> reclaimLock(taskMapMutex_);
        eventTaskMaps = waitTaskMap_;
        eventTaskMaps.insert(recordResetMap_.begin(), recordResetMap_.end());
    }

    for (auto& item : eventTaskMaps) {
        Stream* const stm = item.second.first;
        Device* const dev = stm->Device_();
        const rtError_t error = stm->CheckContextStatus();
        ERROR_RETURN(
            error, "Failed to check the context status for the stream. Reason: context is abort, status=%#x.",
            static_cast<int32_t>(error));

        if (evtWaitTask) {
            if (stm->GetAbortStatus() == RT_ERROR_STREAM_ABORT) {
                return RT_ERROR_STREAM_ABORT;
            }
            (void)stm->WaitTask(true, item.second.second);
        } else {
            uint32_t taskId = MAX_UINT16_NUM;
            stm->StreamSyncLock();
            (void)dev->TaskReclaim(static_cast<uint32_t>(stm->Id_()), true, taskId);
            stm->StreamSyncUnLock();
        }
    }
    return RT_ERROR_NONE;
}

rtError_t Event::QueryEventTask(rtEventStatus_t* const status)
{
    rtError_t error = RT_ERROR_NONE;
    Stream* stm = nullptr;
    RecordTaskInfo latestState = GetLatestRecord();
    uint32_t streamId = latestState.streamId;
    uint32_t taskId = latestState.taskId;
    error = device_->GetStreamSqCqManage()->GetStreamById(static_cast<uint32_t>(streamId), &stm);
    COND_RETURN_ERROR_MSG_INNER(
        ((error != RT_ERROR_NONE) || (stm == nullptr)), error,
        "Failed to query stream, device_id=%u, stream_id=%u, retCode=%#x.", device_->Id_(), streamId,
        static_cast<uint32_t>(error));
    error = stm->CheckContextStatus();
    ERROR_RETURN(
        error, "Failed to check the context status for the stream. Reason: context is abort, status=%#x.",
        static_cast<int32_t>(error));
    if (device_->IsStarsPlatform()) {
        if (IsExternalRecordOrWait()) {
            error = QueryExternalEventStatus(status);
        } else {
            error = stm->JudgeHeadTailPos(status, this->recordPos_);
        }
        if (error != RT_ERROR_NONE) {
            return RT_ERROR_NONE;
        }
        if (*status == RT_EVENT_RECORDED && (eventFlag_ & RT_EVENT_TIME_LINE) != 0) {
            const uint64_t curUs =
                (Runtime::Instance()->GetDisableThread() && (!Runtime::Instance()->ChipIsHaveStars())) ? Timeline_() :
                                                                                                         TimeStamp();
            if (curUs == UINT64_MAX) {
                *status = RT_EVENT_INIT;
                if (IsExternalRecordOrWait()) {
                    device_->WakeUpRecycleThread();
                } else {
                    stm->TaskReclaim();
                }
            }
        }
        RT_LOG(
            RT_LOG_INFO,
            "device_id=%u, event_id=%d, status=" RT_ENUM_LOG_FORMAT("%d") ", stream_id=%u, record task_id=%hu",
            device_->Id_(), eventId_, RT_ENUM_LOG_VALUE(static_cast<int32_t>(*status), RtEventStatusToString(*status)),
            streamId, taskId);
    } else {
        uint32_t lastTaskId = 0U;
        error = stm->GetLastTaskIdFromCqShm(lastTaskId);
        ERROR_RETURN(error, "Failed to query wait status.");
        if ((taskId != UINT32_MAX) && (TASK_ID_LEQ(taskId, lastTaskId))) {
            *status = RT_EVENT_RECORDED;
        } else {
            *status = RT_EVENT_INIT;
        }
        RT_LOG(
            RT_LOG_INFO,
            "device_id=%u, event_id=%d, status=" RT_ENUM_LOG_FORMAT("%d") ", stream_id=%u, record task_id=%hu, "
                                                                          "last task_id=%hu",
            device_->Id_(), eventId_, RT_ENUM_LOG_VALUE(static_cast<int32_t>(*status), RtEventStatusToString(*status)),
            streamId, taskId, lastTaskId);
    }
    return RT_ERROR_NONE;
}

rtError_t Event::WaitTask(const int32_t timeout)
{
    rtError_t error = RT_ERROR_NONE;
    RecordTaskInfo latestState = GetLatestRecord();
    int32_t streamId = latestState.streamId;
    uint32_t taskId = latestState.taskId;
    if (latestState.state == RECORDED) {
        return RT_ERROR_NONE;
    }
    std::shared_ptr<Stream> stm = nullptr;
    error = device_->GetStreamSqCqManage()->GetStreamSharedPtrById(static_cast<uint32_t>(streamId), stm);
    COND_RETURN_ERROR_MSG_INNER(
        ((error != RT_ERROR_NONE) || (stm == nullptr)), error, "Failed to query stream, stream_id=%d, retCode=%#x.",
        streamId, static_cast<uint32_t>(error));
    if (stm->IsSeparateSendAndRecycle()) {
        // no timeline，MAX_UINT16_NUM is used to indicate that task reclamation does not need to be waited for.
        const bool noTimeLineEvent = ((eventFlag_ & RT_EVENT_TIME_LINE) == 0);
        const bool stmNotConcerned = (stm->latestConcernedTaskId.Value() == MAX_UINT16_NUM);
        uint32_t concernedTaskId = (noTimeLineEvent && stmNotConcerned) ? MAX_UINT16_NUM : taskId;
        error = stm->SynchronizeImpl(taskId, static_cast<uint16_t>(concernedTaskId), timeout);
    } else {
        // if set stream fail mode, need to reclaim task to update error info
        bool isReclaim = (stm->Context_()->GetCtxMode() == STOP_ON_FAILURE);
        error = stm->WaitTask(isReclaim, taskId, timeout);
    }
    stm.reset();
    return error;
}

void Event::UpdateTimeline()
{
    if ((!Runtime::Instance()->GetDisableThread()) || Runtime::Instance()->ChipIsHaveStars() ||
        ((eventFlag_ & RT_EVENT_TIME_LINE) == 0U) || (GetLatestRecord().state != RECORDED)) {
        return;
    }
    rtError_t error = RT_ERROR_NONE;
    RecordTaskInfo latestRecordInfo = GetLatestRecord();
    const std::lock_guard<std::mutex> isEmptyLock(taskMapMutex_);
    std::shared_ptr<Stream> stm = nullptr;
    error =
        device_->GetStreamSqCqManage()->GetStreamSharedPtrById(static_cast<uint32_t>(latestRecordInfo.streamId), stm);
    COND_RETURN_NORMAL(
        ((error != RT_ERROR_NONE) || (stm == nullptr)), "Stream query unsuccessful, stream_id=%d, retCode=%#x.",
        latestRecordInfo.streamId, static_cast<uint32_t>(error));
    bool updateFlag = false;
    for (auto& item : recordResetMap_) {
        Stream* stmTmp = stm.get();
        if (item.first->id == latestRecordInfo.taskId && item.second.first == stmTmp) {
            updateFlag = true;
            break;
        }
    }
    if (!updateFlag) {
        stm.reset();
        return;
    }
    TaskInfo* const tsk =
        device_->GetTaskFactory()->GetTask(stm->Id_(), static_cast<uint16_t>(latestRecordInfo.taskId));
    if (tsk == nullptr) {
        RT_LOG(RT_LOG_WARNING, "Find task error, stream_id=%d, task_id=%hu.", stm->Id_(), latestRecordInfo.taskId);
        stm.reset();
        return;
    }

    if (tsk->type == TS_TASK_TYPE_EVENT_RECORD) {
        EventRecordTaskInfo* const recTask = &(tsk->u.eventRecordTaskInfo);
        if (recTask == nullptr) {
            stm.reset();
            RT_LOG(RT_LOG_INFO, "Cannot dynamic_cast recordTask.");
            return;
        }
        const uint64_t timelineBase = recTask->timelineBase;
        const uint32_t timelineOffset = recTask->timelineOffset;
        timeline_ = stm->GetTimelineValue(timelineBase, timelineOffset);
    }
    stm.reset();
}

rtError_t Event::Setup()
{
    rtError_t error;
    Driver* devDrv = nullptr;
    const uint32_t deviceId = device_->Id_();
    const uint32_t tsId = device_->DevGetTsId();
    Runtime* const rt = Runtime::Instance();
    devDrv = rt->driverFactory_.GetDriver(NPU_DRIVER);

    NULL_PTR_RETURN(devDrv, RT_ERROR_DRV_NULL);
    error = devDrv->EventIdAlloc(&eventId_, deviceId, tsId, 0, true);
    if (error != RT_ERROR_NONE) {
        RT_LOG(RT_LOG_ERROR, "Failed to allocate event id, device_id=%u, tsId=%u, retCode=%#x.", deviceId, tsId, error);
        eventId_ = INVALID_EVENT_ID;
        return error;
    }
    isIdAllocFromDrv_ = true;
    isNotify_ = true;
    RT_LOG(RT_LOG_DEBUG, "event setup succeeded. device_id=%u, event_id=%d", deviceId, eventId_);
    return RT_ERROR_NONE;
}

rtError_t Event::RecordForNotify(Stream* const stm)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(stm, RT_ERROR_STREAM_NULL, "Event recording");

    Device* const dev = stm->Device_();
    TaskInfo submitTask = {};
    rtError_t errorReason;
    TaskInfo* tsk = nullptr;

    rtError_t error;
    const bool oldHasReset = HasReset(); // for task send fail rollback.
    const bool oldHasRecord = HasRecord();

    if (!isNotify_) {
        RT_LOG(RT_LOG_DEBUG, "record notify, there is no event need record.");
        return RT_ERROR_EVENT_RECORDER_NULL;
    }
    if (oldHasRecord && oldHasReset) {
        RT_LOG(RT_LOG_ERROR, "event for notify can only be used once in one stream, stream_id=%d", stm->Id_());
        return RT_ERROR_INVALID_VALUE;
    }
    const auto tskFactory = dev->GetTaskFactory();

    tsk = stm->AllocTask(&submitTask, TS_TASK_TYPE_EVENT_RECORD, errorReason);
    COND_RETURN_ERROR_MSG_INNER(
        (tsk == nullptr), errorReason, "Failed to allocate task, retCode=%#x.", static_cast<uint32_t>(errorReason));

    error = EventRecordTaskInit(tsk, this, true, EventId_());
    ERROR_GOTO_MSG_INNER(
        error, ERROR_RECYCLE, "Failed to initialize record task, retCode=%#x.", static_cast<uint32_t>(error));

    error = dev->SubmitTask(tsk);

    ERROR_GOTO_MSG_INNER(
        error, ERROR_RECYCLE, "Failed to submit record task, retCode=%#x.", static_cast<uint32_t>(error));
    GET_THREAD_TASKID_AND_STREAMID(tsk, stm->AllocTaskStreamId());

    return RT_ERROR_NONE;

ERROR_RECYCLE:
    DeleteRecordResetFromMap(tsk);
    EventIdCountSub(eventId_);
    SetRecord(oldHasRecord);
    SetHasReset(oldHasReset);
    if (tsk != nullptr) {
        (void)tskFactory->Recycle(tsk);
    }
    return error;
}

rtError_t Event::Synchronize(int32_t timeout)
{
    rtError_t error = RT_ERROR_NONE;
    if (!HasRecord()) {
        const int32_t device_id = (device_ == nullptr) ? -1 : static_cast<int32_t>(device_->Id_());
        RT_LOG(
            RT_LOG_INFO, "No record to synchronize, return success, device_id=%d, event_id=%d.", device_id, eventId_);
        return RT_ERROR_NONE;
    }

    if (Runtime::Instance()->GetDisableThread()) {
        if (IsExternalRecordOrWait()) {
            return SynchronizeExternalEventStatus(timeout);
        }
        error = WaitTask(timeout);
        if (error == RT_ERROR_STREAM_SYNC_TIMEOUT) {
            SetEventSyncTimeoutFlag(true);
            error = RT_ERROR_EVENT_SYNC_TIMEOUT;
        } else {
            SetEventSyncTimeoutFlag(false);
        }
        return error;
    }

    int32_t remainTime = timeout;
    bool isNotified = false;
    rtError_t devStatus = RT_ERROR_NONE;
    SetEventSyncTimeoutFlag(false);
    mmTimespec beginTimeSpec = mmGetTickCount();
    const uint64_t beginCnt =
        ((static_cast<uint64_t>(beginTimeSpec.tv_sec) * RT_MS_PER_S) +
         (static_cast<uint64_t>(beginTimeSpec.tv_nsec) / RT_MS_TO_NS));

    if (device_ == nullptr) {
        isNotified = true;
    }
    Notifier* newNotifer = nullptr;
    int32_t streamId;
    uint32_t taskId;
    {
        const std::lock_guard<std::mutex> lock(eventLock_);
        RecordTaskInfo latestState = GetLatestRecord();
        streamId = latestState.streamId;
        taskId = latestState.taskId;
        if (latestState.state == RECORDED) {
            return RT_ERROR_NONE;
        }
        error = CreateEventNotifier(newNotifer);
        COND_RETURN_ERROR(
            (error != RT_ERROR_NONE), error, "Notifier create failed, stream_id=%d, task_id=%u, retCode=%#x", streamId,
            taskId, static_cast<uint32_t>(error));
        InsertToNotifierMap(static_cast<uint32_t>(streamId), static_cast<uint16_t>(taskId), newNotifer);
    }

    while (!isNotified) {
        int32_t irqWait = RT_REPORT_TIMEOUT_TIME; // default
        // default = 5000ms
        COND_PROC(
            remainTime > 0, (irqWait = (remainTime >= RT_REPORT_TIMEOUT_TIME) ? RT_REPORT_TIMEOUT_TIME : remainTime));
        error = NotifierSync(newNotifer, irqWait);
        if (error != RT_ERROR_REPORT_TIMEOUT) {
            break;
        }

        devStatus = device_->GetDevStatus();
        if (devStatus != RT_ERROR_NONE) {
            RT_LOG(
                RT_LOG_ERROR, "Task Wait: device status wrong, devStatus=%d, device_id=%u", devStatus, device_->Id_());
            error = devStatus;
            break;
        }

        if (timeout > 0) {
            mmTimespec endTimeSpec = mmGetTickCount();
            uint64_t endCnt =
                static_cast<uint64_t>((endTimeSpec.tv_sec * 1000UL) + (endTimeSpec.tv_nsec / RT_MS_TO_NS));
            uint64_t count = endCnt > beginCnt ? (endCnt - beginCnt) : 0ULL;
            int32_t spendTime = static_cast<int32_t>(count);
            remainTime = timeout > spendTime ? (timeout - spendTime) : 0;
            if (count >= static_cast<uint64_t>(timeout)) {
#ifndef CFG_DEV_PLATFORM_PC
                RT_LOG(RT_LOG_ERROR, "event sync timeout, time=%lums, timeout=%dms", count, timeout);
#endif
                SetEventSyncTimeoutFlag(true);
                error = RT_ERROR_EVENT_SYNC_TIMEOUT;
                break;
            }
        }
    }
    {
        const std::lock_guard<std::mutex> lock(eventLock_);
        DeleteFromNotifierMap(static_cast<uint32_t>(streamId), static_cast<uint16_t>(taskId));
    }
    return error;
}

rtError_t Event::Query(void) // not support query after reset
{
    rtError_t queryResult;
    if (Runtime::Instance()->GetDisableThread()) {
        const rtError_t error = ReclaimTask(false);
        ERROR_RETURN(error, "context is abort, status=%#x.", static_cast<int32_t>(error));
    }
    RecordTaskInfo latestRecord = GetLatestRecord();
    // record(recording) , return RT_ERROR_NONE. record(recorded) return Not complete
    queryResult = (latestRecord.state == RECORDING) ? RT_ERROR_EVENT_NOT_COMPLETE : RT_ERROR_NONE;
    RT_LOG(
        RT_LOG_INFO, "device_id=%u, event_id=%d, latest state=%s(%u), result=%d", device_->Id_(), eventId_,
        EventStateName(latestRecord.state), static_cast<uint32_t>(latestRecord.state), queryResult);
    return queryResult;
}

rtError_t Event::QueryEventStatus(rtEventStatus_t* const status)
{
    RecordTaskInfo latestRecord = GetLatestRecord();
    rtError_t error = RT_ERROR_NONE;
    // No record , newMode return RT_EVENT_RECORDED oldMode return RT_EVENT_INIT
    if (!HasRecord()) {
        RT_LOG(RT_LOG_INFO, "device_id=%u, event_id=%d has no record; returning status.", device_->Id_(), eventId_);
        *status = (isNewMode_) ? RT_EVENT_RECORDED : RT_EVENT_INIT;
        return error;
    }
    const bool isDisableThreadFlag = Runtime::Instance()->GetDisableThread();
    if (isDisableThreadFlag) {
        if (latestRecord.state != RECORDED) {
            error = QueryEventTask(status);
        } else {
            *status = RT_EVENT_RECORDED;
        }
    } else {
        *status = (latestRecord.state == RECORDING) ? RT_EVENT_INIT : RT_EVENT_RECORDED;
    }
    RT_LOG(
        RT_LOG_INFO, "device_id=%u, event_id=%d, latest state=%s(%u), status=" RT_ENUM_LOG_FORMAT("%d"), device_->Id_(),
        eventId_, EventStateName(latestRecord.state), static_cast<uint32_t>(latestRecord.state),
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(*status), RtEventStatusToString(*status)));
    return error;
}

bool Event::IsExternalRecordOrWait() const
{
    return ((GetRecordFlag() == RT_EVENT_RECORD_EXTERNAL) || (GetWaitFlag() == RT_EVENT_WAIT_EXTERNAL));
}

bool Event::IsRecordCompleted() const { return GetLatestRecord().state == RECORDED; }

rtError_t Event::QueryExternalEventStatus(rtEventStatus_t* const status)
{
    COND_RETURN_ERROR(
        eventAddr_ == nullptr, RT_ERROR_EVENT_RECORDER_NULL, "Event address is null, event_id=%d.", EventId_());
    uint8_t recordValue = EVENT_EXTERNAL_STATUS_INIT;
    if (device_->IsEventExpandingPoolSupportBar()) {
        recordValue = *RtPtrToPtr<volatile uint8_t*>(eventAddr_);
    } else {
        const rtError_t error = device_->Driver_()->MemCopySync(
            &recordValue, sizeof(recordValue), eventAddr_, sizeof(recordValue), RT_MEMCPY_DEVICE_TO_HOST);
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error, "Failed to copy external event status, event_id=%d, retCode=%#x.",
            EventId_(), static_cast<uint32_t>(error));
    }
    COND_RETURN_ERROR(
        (recordValue != EVENT_EXTERNAL_STATUS_INIT) && (recordValue != EVENT_EXTERNAL_STATUS_RECORDED),
        RT_ERROR_INVALID_VALUE, "Invalid external event status=%u, event_id=%d.", recordValue, EventId_());

    if (recordValue == EVENT_EXTERNAL_STATUS_INIT) {
        *status = RT_EVENT_INIT;
    } else {
        *status = RT_EVENT_RECORDED;
    }
    return RT_ERROR_NONE;
}

rtError_t Event::SynchronizeExternalEventStatus(int32_t timeout)
{
    SetEventSyncTimeoutFlag(false);
    uint16_t queryTimes = 0U;
    uint16_t yieldTimes = 0U;
    const mmTimespec beginTimeSpec = mmGetTickCount();
    rtError_t error = RT_ERROR_NONE;
    while (true) {
        if (IsRecordCompleted()) {
            return RT_ERROR_NONE;
        }
        rtEventStatus_t status = RT_EVENT_INIT;
        if (Context_() != nullptr) {
            error = Context_()->CheckStatus();
            ERROR_RETURN(error, "context is aborted, status=%#x.", static_cast<uint32_t>(error));
        }
        error = QueryExternalEventStatus(&status);
        COND_RETURN_ERROR(
            error != RT_ERROR_NONE, error, "Failed to synchronize external event, event_id=%d.", EventId_());
        if (status == RT_EVENT_RECORDED) {
            if (!IsEventWithTimeline()) {
                return RT_ERROR_NONE;
            }
            if (TimeStamp() != UINT64_MAX) {
                return RT_ERROR_NONE;
            }
            device_->WakeUpRecycleThread();
        }

        if (IsProcessTimeout(beginTimeSpec, timeout)) {
            SetEventSyncTimeoutFlag(true);
            RT_LOG(
                RT_LOG_ERROR, "external event synchronize timeout, device_id=%u, event_id=%d, timeout=%dms.",
                device_->Id_(), eventId_, timeout);
            return RT_ERROR_EVENT_SYNC_TIMEOUT;
        }

        queryTimes++;
        if (queryTimes == EXTERNAL_EVENT_SYNC_QUERY_TIMES_PER_YIELD) {
            std::this_thread::yield();
            yieldTimes++;
            if (yieldTimes == EXTERNAL_EVENT_SYNC_YIELD_TIMES_PER_SLEEP) {
                std::this_thread::sleep_for(std::chrono::microseconds(EXTERNAL_EVENT_SYNC_SLEEP_US));
                yieldTimes = 0U;
            }
            queryTimes = 0U;
        }
    }
}

rtError_t Event::QueryEventWaitStatus(const bool disableThread, bool& waitFlag)
{
    const std::lock_guard<std::mutex> queryLock(taskMapMutex_);
    waitFlag = true;
    if (IsEventWithoutWaitTask() || waitTaskMap_.empty()) {
        RT_LOG(RT_LOG_INFO, "waitTaskNum=%zu, flag=%" PRIu64 "", waitTaskMap_.size(), eventFlag_);
        return RT_ERROR_NONE;
    }
    if (!disableThread) { // !disableThread not support QueryCqShm
        waitFlag = false;
    } else {
        for (auto& waitMapItem : waitTaskMap_) {
            Stream* const stm = waitMapItem.second.first;
            waitFlag = false;
            const rtError_t error = stm->QueryWaitTask(waitFlag, waitMapItem.second.second);
            COND_RETURN_ERROR_MSG_INNER(
                error != RT_ERROR_NONE, error,
                "Failed to query wait status, "
                "device_id=%u, retCode=%#x.",
                device_->Id_(), static_cast<uint32_t>(error));
            if (!waitFlag) {
                RT_LOG(
                    RT_LOG_INFO, "device_id=%u, event_id=%d, not complete wait stream_id=%d, task_id=%hu",
                    device_->Id_(), eventId_, stm->Id_(), waitMapItem.second.second);
                break;
            }
        }
    }
    return RT_ERROR_NONE;
}

rtError_t Event::ElapsedTime(float32_t* const timeInterval, Event* const base)
{
    const bool startRecorded = base->HasRecord();
    const bool endRecorded = HasRecord();
    COND_RETURN_AND_MSG_OUTER(
        (!startRecorded) || (!endRecorded), RT_ERROR_EVENT_RECORDER_NULL, ErrorCode::EE1018,
        "Computing the elapsed time between two events",
        RtFmtMsg(
            "At least one Event has not been recorded, start_event_id=%d, start_event_recorded=%u, end_event_id=%d, "
            "end_event_recorded=%u. Record and synchronize both Events before computing their elapsed time",
            base->EventId_(), static_cast<uint32_t>(startRecorded), EventId_(), static_cast<uint32_t>(endRecorded)));

    uint64_t curNs;
    uint64_t baseNs;
    if (Runtime::Instance()->GetDisableThread() && (!Runtime::Instance()->ChipIsHaveStars())) {
        UpdateTimeline();
        curNs = Timeline_();
        base->UpdateTimeline();
        baseNs = base->Timeline_();
    } else {
        curNs = TimeStamp();
        baseNs = base->TimeStamp();
    }

    const bool startTimestampInvalid = (baseNs == UINT64_MAX);
    const bool endTimestampInvalid = (curNs == UINT64_MAX);
    if (startTimestampInvalid || endTimestampInvalid) {
        const RecordTaskInfo startRecord = base->GetLatestRecord();
        const RecordTaskInfo endRecord = GetLatestRecord();
        RT_LOG(
            RT_LOG_ERROR,
            "curNs=%#" PRIx64 ", baseNs=%#" PRIx64
            ", curEventId=%d, baseEventId=%d, curState=%s(%u), baseState=%s(%u).",
            curNs, baseNs, eventId_, base->EventId_(), EventStateName(endRecord.state),
            static_cast<uint32_t>(endRecord.state), EventStateName(startRecord.state),
            static_cast<uint32_t>(startRecord.state));
        RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
            ErrorCode::EE1017, "Computing the elapsed time between two events",
            startTimestampInvalid ? (endTimestampInvalid ? "startEvent and endEvent" : "startEvent") : "endEvent",
            RtFmtMsg(
                "Invalid timestamp in the specified Event (start_event_id=%d, end_event_id=%d)", base->EventId_(),
                EventId_()));
        return RT_ERROR_EVENT_TIMESTAMP_INVALID;
    }

    const float32_t freq = device_->GetDevProperties().eventTimestampFreq;
    COND_RETURN_ERROR(
        !std::isfinite(freq) || (freq <= 0.0F), RT_ERROR_EVENT_BASE,
        "Invalid Event timestamp frequency, device_id=%u, frequency=%f.", device_->Id_(), static_cast<double>(freq));
    RT_LOG(
        RT_LOG_INFO, "curNs=%#" PRIx64 ", baseNs=%#" PRIx64 ", curEventId=%d, baseEventId=%d.", curNs, baseNs, eventId_,
        base->EventId_());
    *timeInterval = static_cast<float32_t>((static_cast<float64_t>(curNs) - static_cast<float64_t>(baseNs)) / freq);

    return RT_ERROR_NONE;
}

rtError_t Event::WaitForBusy()
{
    const Runtime* const rtInstance = Runtime::Instance();
    while (HasPendingBusyWork()) {
        const rtError_t error = ProcessBusyWaitIteration(rtInstance);
        if (error != RT_ERROR_NONE) {
            return error;
        }
    }
    RT_LOG(RT_LOG_INFO, "device_id=%u, event_id=%d finished map already empty.", device_->Id_(), eventId_);
    return RT_ERROR_NONE;
}

rtError_t Event::GetTimeStamp(uint64_t* const recTimestamp)
{
    COND_RETURN_AND_MSG_OUTER(
        !HasRecord(), RT_ERROR_EVENT_RECORDER_NULL, ErrorCode::EE1018, "Obtaining an Event timestamp",
        RtFmtMsg(
            "Event (event_id=%d) has not been recorded. Record and synchronize the Event before querying its timestamp",
            EventId_()));
    UpdateTimeline();
    const uint64_t curUs = (Runtime::Instance()->GetDisableThread() && (!Runtime::Instance()->ChipIsHaveStars())) ?
                               Timeline_() :
                               TimeStamp();
    if (curUs == UINT64_MAX) {
        const RecordTaskInfo latestRecord = GetLatestRecord();
        RT_LOG(
            RT_LOG_ERROR, "Event timestamp is invalid, event_id=%d, record_state=%s(%u).", EventId_(),
            EventStateName(latestRecord.state), static_cast<uint32_t>(latestRecord.state));
        COND_RETURN_AND_MSG_OUTER(
            latestRecord.state == RECORDING, RT_ERROR_EVENT_TIMESTAMP_INVALID, ErrorCode::EE1018,
            "Obtaining an Event timestamp",
            RtFmtMsg(
                "The timestamp for Event (event_id=%d) is not ready. "
                "Call rtEventSynchronize or rtStreamSynchronize to wait for the latest "
                "Event record to complete before querying its timestamp",
                EventId_()));
        return RT_ERROR_EVENT_TIMESTAMP_INVALID;
    }
    const float32_t freq = device_->GetDevProperties().eventTimestampFreq;
    COND_RETURN_ERROR(
        !std::isfinite(freq) || (freq < 1000.0F), RT_ERROR_EVENT_BASE,
        "Invalid Event timestamp frequency, device_id=%u, frequency=%f.", device_->Id_(), static_cast<double>(freq));
    *recTimestamp = curUs / (static_cast<uint64_t>(freq) / 1000U);
    RT_LOG(RT_LOG_DEBUG, "event_id=%d, timeline=%" PRIu64 ".", eventId_, *recTimestamp);
    return RT_ERROR_NONE;
}

rtError_t Event::ClearRecordStatus()
{
    const std::lock_guard<std::mutex> latestStateLock(recordStateMutex_);
    latestRecord_.streamId = -1;
    latestRecord_.taskId = UINT32_MAX;
    latestRecord_.state = INIT;
    latestRecord_.expectCqeNo = 0U;
    freeEventId_ = INVALID_EVENT_ID;
    timestamp_ = UINT64_MAX;
    timeline_ = UINT64_MAX;
    SetRecord(false);
    SetIsNeedDestroy(false);
    SetHasReset(false);
    return RT_ERROR_NONE;
}

bool Event::IsEventInModel()
{
    if (device_ == nullptr) {
        return false;
    }
    const std::lock_guard<std::mutex> latestStateLock(recordStateMutex_);
    std::shared_ptr<Stream> stm = nullptr;
    rtError_t error = device_->GetStreamSqCqManage()->GetStreamSharedPtrById(latestRecord_.streamId, stm);
    if ((error == RT_ERROR_NONE) && (stm != nullptr) && (stm->GetBindFlag())) {
        return true;
    }
    return false;
}

} // namespace runtime
} // namespace cce
