/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include <set>
#include <tuple>
#include "subscribe.hpp"
#include "error_message_manage.hpp"

namespace cce {
namespace runtime {
CbSubscribe::CbSubscribe(const uint32_t maxGrpNum) : NoCopy(), grpIdBitmap_(maxGrpNum), grpIdWaitBitmap_(maxGrpNum)
{
    maxGroupNum_ = maxGrpNum;
}

CbSubscribe::~CbSubscribe()
{
    Runtime* const rt = Runtime::Instance();
    if (Runtime::IsProcessExiting(rt)) {
        DeleteAllHostOnly();
        return;
    }
    DeleteAll();
}

rtError_t CbSubscribe::AssignGroupId(
    const uint64_t threadId, const Stream* const stm, ThreadIdMapIt& it, int32_t& groupId)
{
    if (it != subscribeMapByThreadId_.end()) {
        groupId = it->second.begin()->second.begin()->second.groupId;
        return RT_ERROR_NONE;
    }

    std::vector<int32_t> lockedGrpIds;
    const std::function<void()> func = [=, &lockedGrpIds]() {
        for (auto& gpId : lockedGrpIds) {
            grpIdBitmap_.FreeId(gpId);
        }
    };
    const ScopeGuard groupIdGuarder(func);
    (void)grpIdWaitBitmap_.AllocBitmap();
    while (true) {
        groupId = grpIdBitmap_.AllocId();
        if (groupId < 0) {
            if (!grpIdBitmap_.IsInitialized()) {
                RT_LOG(
                    RT_LOG_ERROR,
                    "Failed to allocate a callback subscription group ID because the group bitmap "
                    "is not initialized, max_group_num=%u, thread_id=%" PRIu64
                    ", device_id=%u, ts_id=%u, stream_id=%d.",
                    maxGroupNum_, threadId, stm->Device_()->Id_(), stm->Device_()->DevGetTsId(), stm->Id_());
            } else {
                RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
                    ErrorCode::EE1023, "Allocating a callback subscription group ID",
                    RtFmtMsg(
                        "No additional callback processing threads can currently be registered "
                        "for streams in this process "
                        "(thread_id=%" PRIu64 ", stream_id=%d, device_id=%u, ts_id=%u). "
                        "At most %u callback processing threads can be registered per process",
                        threadId, stm->Id_(), stm->Device_()->Id_(), stm->Device_()->DevGetTsId(), maxGroupNum_));
            }
            return RT_ERROR_SUBSCRIBE_GROUP;
        }
        if (grpIdWaitBitmap_.IsIdOccupied(groupId)) {
            lockedGrpIds.emplace_back(groupId);
            RT_LOG(RT_LOG_INFO, "groupId=%u is Busy", groupId);
            continue;
        }
        break;
    }
    RT_LOG(RT_LOG_INFO, "give groupId=%u", groupId);
    return RT_ERROR_NONE;
}

rtError_t CbSubscribe::CheckForInsert(
    const uint64_t threadId, Stream* const stm, ThreadIdMapIt& threadIdIter, DevIdTsIdMapIt& devIdTsIdIter,
    StreamMapIt& streamIter)
{
    if (CheckExistInStreamMap(stm)) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1017, "Subscribing the report callback", "stream",
            RtFmtMsg(
                "The stream (stream_id=%d, device_id=%u) has already been subscribed", stm->Id_(),
                stm->Device_()->Id_()));
        return RT_ERROR_SUBSCRIBE_STREAM;
    }
    if (CheckExistInThreadMap(threadId, stm, threadIdIter, devIdTsIdIter, streamIter)) {
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR, "Stream already exists in thread map, streamId=%d, threadId=%" PRIu64, stm->Id_(), threadId);
        return RT_ERROR_SUBSCRIBE_THREAD;
    }
    if ((threadIdIter != subscribeMapByThreadId_.end()) && (devIdTsIdIter == threadIdIter->second.end())) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1017, "Subscribing the report callback", "threadId or stream",
            RtFmtMsg(
                "The thread (thread_id=%" PRIu64 ") has already subscribed on device %u and TS %u. One thread can "
                "subscribe on only one device and TS. The current stream (stream_id=%d) belongs to device %u and TS %u",
                threadId, RT_CB_SUBSCRIBE_GET_DEV_ID(threadIdIter->second.begin()->first),
                RT_CB_SUBSCRIBE_GET_TS_ID(threadIdIter->second.begin()->first), stm->Id_(), stm->Device_()->Id_(),
                stm->Device_()->DevGetTsId()));
        return RT_ERROR_SUBSCRIBE_THREAD;
    }
    return RT_ERROR_NONE;
}
bool CbSubscribe::TryToGetCallbackSqCqId(
    const uint64_t threadId, const Stream* const stm, uint32_t* sqId, uint32_t* cqId)
{
    ThreadIdMapIt threadIdIter = subscribeMapByThreadId_.find(threadId);
    if (threadIdIter == subscribeMapByThreadId_.end()) {
        return false;
    }
    const uint32_t devId = stm->Device_()->Id_();
    const uint32_t tsId = stm->Device_()->DevGetTsId();
    const uint32_t key = RT_CB_SUBSCRIBE_MK_INFO_KEY(tsId, devId);
    DevIdTsIdMapIt devIdTsIdIter = threadIdIter->second.find(key);
    if (devIdTsIdIter == threadIdIter->second.end()) {
        return false;
    }
    if (devIdTsIdIter->second.empty()) {
        return false;
    }
    *sqId = devIdTsIdIter->second.begin()->second.sqId;
    *cqId = devIdTsIdIter->second.begin()->second.cqId;
    return true;
}
rtError_t CbSubscribe::Insert(const uint64_t threadId, Stream* const stm, void* evtNotify)
{
    const uint32_t devId = stm->Device_()->Id_();
    const uint32_t tsId = stm->Device_()->DevGetTsId();
    const int32_t streamId = stm->Id_();
    ThreadIdMapIt it;
    DevIdTsIdMapIt it2;
    StreamMapIt it3;
    subscribeLock_.lock();
    const std::function<void()> unlockSpinFunc = [&]() { subscribeLock_.unlock(); };
    const ScopeGuard groupIdSpinlockGuarder(unlockSpinFunc);
    rtError_t ret = CheckForInsert(threadId, stm, it, it2, it3);
    if (ret != RT_ERROR_NONE) {
        return ret;
    }

    int32_t groupId;
    ret = AssignGroupId(threadId, stm, it, groupId);
    if (ret != RT_ERROR_NONE) {
        return ret;
    }
    const auto devDrv = stm->Device_()->Driver_();
    uint32_t sqId;
    uint32_t cqId;
    const bool isReuseCqSq = TryToGetCallbackSqCqId(threadId, stm, &sqId, &cqId);
    if (!isReuseCqSq) {
        ret = devDrv->SqCqAllocate(devId, tsId, static_cast<uint32_t>(groupId), &sqId, &cqId);
        if (ret != RT_ERROR_NONE) {
            RT_LOG(
                RT_LOG_ERROR,
                "Failed to allocate SQ/CQ for callback subscription, thread_id=%" PRIu64 ", "
                "device_id=%u, ts_id=%u, retCode=%#x.",
                threadId, devId, tsId, static_cast<uint32_t>(ret));
            grpIdBitmap_.FreeId(groupId);
            return ret;
        }
    }
    cbSubscribeInfo info;
    info.threadId = threadId;
    info.stream = stm;
    info.sqId = sqId;
    info.cqId = cqId;
    info.groupId = groupId;
    if (stm->Device_()->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_NOTIFY_ONLY)) {
        info.u.notify = static_cast<Notify*>(evtNotify);
    } else {
        info.u.event = static_cast<Event*>(evtNotify);
    }
    if (it == subscribeMapByThreadId_.end()) {
        const uint32_t key = RT_CB_SUBSCRIBE_MK_INFO_KEY(tsId, devId);
        subscribeMapByThreadId_[threadId][key][streamId] = info;
    } else if (it3 == it2->second.end()) {
        it2->second[streamId] = info;
    } else {
        // no operation
    }
    const uint64_t streamDevKey = RT_CB_SUBSCRIBE_MK_STREAM_DEV_KEY(devId, streamId);
    subscribeMapByStreamId_[streamDevKey] = info;
    RT_LOG(
        RT_LOG_INFO,
        "callback subscribe: groupId=%d, threadId=%" PRIu64 ", devId=%u, tsId=%u, "
        "streamId=%d, sqId=%u, cqId=%u",
        groupId, threadId, devId, tsId, streamId, sqId, cqId);
    return RT_ERROR_NONE;
}

rtError_t CbSubscribe::Delete(const uint64_t threadId, Stream* const stm)
{
    const uint32_t devId = stm->Device_()->Id_();
    const uint32_t tsId = stm->Device_()->DevGetTsId();
    ThreadIdMapIt it;
    DevIdTsIdMapIt it2;
    StreamMapIt it3;
    uint32_t groupId;
    uint64_t streamDevKey;
    subscribeLock_.lock();
    if (!CheckExistInStreamMap(stm)) {
        subscribeLock_.unlock();
        const auto streamId = stm->Id_();
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1018, "Unsubscribing the report callback",
            RtFmtMsg(
                "The stream (stream_id=%d, device_id=%u) has not been subscribed", streamId, stm->Device_()->Id_()));
        RT_LOG(
            RT_LOG_ERROR, "Stream does not exist in stream map, streamId=%d, threadId=%" PRIu64 ".", streamId,
            threadId);
        return RT_ERROR_SUBSCRIBE_STREAM;
    }

    if (!CheckExistInThreadMap(threadId, stm, it, it2, it3)) {
        subscribeLock_.unlock();
        const auto streamId = stm->Id_();
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1017, "Unsubscribing the report callback", "threadId or stream",
            RtFmtMsg(
                "The stream (stream_id=%d, device_id=%u) was not subscribed using the supplied thread ID "
                "(thread_id=%" PRIu64 "). Unsubscribe with the thread ID used for subscribing",
                streamId, stm->Device_()->Id_(), threadId));
        return RT_ERROR_SUBSCRIBE_THREAD;
    }
    const uint32_t sqId = it3->second.sqId;
    const uint32_t cqId = it3->second.cqId;
    if (stm->Device_()->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_NOTIFY_ONLY)) {
        Notify* const notify = it3->second.u.notify;
        if (notify != nullptr) {
            delete notify;
        }
    } else {
        Event* const event = it3->second.u.event;
        if (event != nullptr) {
            const rtError_t error = event->WaitForBusy();
            COND_PROC_RETURN_ERROR_MSG_INNER(
                (error != RT_ERROR_NONE), error, subscribeLock_.unlock(),
                "Failed to wait for the event of the stream (stream_id=%d) to be idle.", stm->Id_());
            delete event;
        }
    }
    groupId = static_cast<uint32_t>(it3->second.groupId);
    bool needsFreeSqCq = (it2->second.size() == 1U);
    if (needsFreeSqCq) {
        grpIdBitmap_.FreeId(static_cast<int32_t>(groupId));
        (void)subscribeMapByThreadId_.erase(threadId);
    } else {
        (void)it2->second.erase(it3->first);
    }

    streamDevKey = RT_CB_SUBSCRIBE_MK_STREAM_DEV_KEY(devId, stm->Id_());
    (void)subscribeMapByStreamId_.erase(streamDevKey);

    subscribeLock_.unlock();
    const auto devDrv = stm->Device_()->Driver_();
    if (needsFreeSqCq) {
        const rtError_t ret = devDrv->SqCqFree(sqId, cqId, devId, tsId);
        ERROR_RETURN(
            ret,
            "Failed to free SQ/CQ, thread_id=%" PRIu64 ", "
            "stream_id=%d, device_id=%u, ts_id=%u, sq_id=%u, cq_id=%u, retCode=%#x.",
            threadId, stm->Id_(), devId, tsId, sqId, cqId, static_cast<uint32_t>(ret));
    }
    RT_LOG(
        RT_LOG_INFO,
        "delete callback subscribe: groupId=%u, threadId=%" PRIu64 ", devId=%u, tsId=%u, "
        "streamId=%d, sqId=%u, cqId=%u, needsFreeSqCq=%d",
        groupId, threadId, devId, tsId, stm->Id_(), sqId, cqId, needsFreeSqCq);
    return RT_ERROR_NONE;
}

rtError_t CbSubscribe::Delete(Stream* const stm)
{
    const uint32_t devId = stm->Device_()->Id_();
    const uint32_t tsId = stm->Device_()->DevGetTsId();
    ThreadIdMapIt it;
    DevIdTsIdMapIt it2;
    StreamMapIt it3;
    uint32_t groupId;
    uint64_t threadId;
    subscribeLock_.lock();
    StreamDevMap::const_iterator itStream;
    if (!CheckExistInStreamMap(stm, itStream)) {
        subscribeLock_.unlock();
        const auto streamId = stm->Id_();
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR, "The stream (stream_id=%d, device_id=%u) has not been subscribed.", streamId,
            stm->Device_()->Id_());
        return RT_ERROR_SUBSCRIBE_STREAM;
    }
    threadId = itStream->second.threadId;
    if (!CheckExistInThreadMap(threadId, stm, it, it2, it3)) {
        subscribeLock_.unlock();
        const auto streamId = stm->Id_();
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR,
            "The stream (stream_id=%d, device_id=%u) was not subscribed using the thread ID "
            "(thread_id=%" PRIu64 ").",
            streamId, stm->Device_()->Id_(), threadId);
        return RT_ERROR_SUBSCRIBE_THREAD;
    }

    const uint32_t sqId = it3->second.sqId;
    const uint32_t cqId = it3->second.cqId;
    if (stm->Device_()->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_NOTIFY_ONLY)) {
        Notify* const notify = it3->second.u.notify;
        if (notify != nullptr) {
            delete notify;
        }
    } else {
        Event* const event = it3->second.u.event;
        if (event != nullptr) {
            const rtError_t error = event->WaitForBusy();
            COND_PROC_RETURN_ERROR_MSG_INNER(
                (error != RT_ERROR_NONE), error, subscribeLock_.unlock(),
                "Failed to wait for the event of the stream (stream_id=%d) to be idle.", stm->Id_());
            delete event;
        }
    }

    groupId = static_cast<uint32_t>(it3->second.groupId);
    bool needsFreeSqCq = (it2->second.size() == 1U);
    if (needsFreeSqCq) {
        grpIdBitmap_.FreeId(static_cast<int32_t>(groupId));
        (void)subscribeMapByThreadId_.erase(threadId);
    } else {
        (void)it2->second.erase(it3->first);
    }
    (void)subscribeMapByStreamId_.erase(itStream->first);

    subscribeLock_.unlock();
    Driver* const devDrv = stm->Device_()->Driver_();
    if (needsFreeSqCq) {
        const rtError_t ret = devDrv->SqCqFree(sqId, cqId, devId, tsId);
        ERROR_RETURN(
            ret,
            "Failed to free SQ/CQ, thread_id=%" PRIu64 ", "
            "stream_id=%d, device_id=%u, ts_id=%u, sq_id=%u, cq_id=%u, retCode=%#x.",
            threadId, stm->Id_(), devId, tsId, sqId, cqId, static_cast<uint32_t>(ret));
    }
    RT_LOG(
        RT_LOG_INFO,
        "delete callback subscribe: groupId=%u, threadId=%" PRIu64 ", devId=%u, tsId=%u, "
        "streamId=%d, sqId=%u, cqId=%u, needsFreeSqCq=%d",
        groupId, threadId, devId, tsId, stm->Id_(), sqId, cqId, needsFreeSqCq);
    return RT_ERROR_NONE;
}

void CbSubscribe::DeleteStreamHostOnly(const Stream* const stm)
{
    if (stm == nullptr) {
        return;
    }

    uint64_t threadId = 0U;
    uint32_t groupId = 0U;
    {
        const std::lock_guard<std::mutex> subscribeLock(subscribeLock_);
        StreamDevMap::const_iterator itStream;
        if (!CheckExistInStreamMap(stm, itStream)) {
            return;
        }

        threadId = itStream->second.threadId;
        groupId = static_cast<uint32_t>(itStream->second.groupId);
        ThreadIdMapIt it;
        DevIdTsIdMapIt it2;
        StreamMapIt it3;
        if (CheckExistInThreadMap(threadId, stm, it, it2, it3)) {
            if (it2->second.size() == 1U) {
                grpIdBitmap_.FreeId(static_cast<int32_t>(groupId));
                (void)subscribeMapByThreadId_.erase(threadId);
            } else {
                (void)it2->second.erase(it3->first);
            }
        }
        (void)subscribeMapByStreamId_.erase(itStream->first);
    }
}

bool CbSubscribe::CheckExistInThreadMap(
    const uint64_t threadId, const Stream* const stm, ThreadIdMapIt& threadIdIter, DevIdTsIdMapIt& devIdTsIdIter,
    StreamMapIt& streamIter)
{
    threadIdIter = subscribeMapByThreadId_.find(threadId);
    if (threadIdIter == subscribeMapByThreadId_.end()) {
        return false;
    }

    const uint32_t devId = stm->Device_()->Id_();
    const uint32_t tsId = stm->Device_()->DevGetTsId();
    const uint32_t key = RT_CB_SUBSCRIBE_MK_INFO_KEY(tsId, devId);
    devIdTsIdIter = threadIdIter->second.find(key);
    if (devIdTsIdIter == threadIdIter->second.end()) {
        return false;
    }
    streamIter = devIdTsIdIter->second.find(stm->Id_());
    return (streamIter != devIdTsIdIter->second.end());
}

bool CbSubscribe::IsExistInStreamMap(const Stream* const stm)
{
    const uint64_t key = RT_CB_SUBSCRIBE_MK_STREAM_DEV_KEY(stm->Device_()->Id_(), stm->Id_());
    subscribeLock_.lock();
    const auto it = subscribeMapByStreamId_.find(key);
    if (it != subscribeMapByStreamId_.end()) {
        subscribeLock_.unlock();
        return true;
    }
    subscribeLock_.unlock();
    return false;
}

bool CbSubscribe::CheckExistInStreamMap(const Stream* const stm) const
{
    const uint64_t key = RT_CB_SUBSCRIBE_MK_STREAM_DEV_KEY(stm->Device_()->Id_(), stm->Id_());
    const auto it = subscribeMapByStreamId_.find(key);
    if (it != subscribeMapByStreamId_.end()) {
        return true;
    }
    return false;
}

bool CbSubscribe::CheckExistInStreamMap(const Stream* const stm, StreamDevMap::const_iterator& streamIt) const
{
    const uint64_t key = RT_CB_SUBSCRIBE_MK_STREAM_DEV_KEY(stm->Device_()->Id_(), stm->Id_());
    streamIt = subscribeMapByStreamId_.find(key);
    if (streamIt != subscribeMapByStreamId_.end()) {
        return true;
    }
    return false;
}

rtError_t CbSubscribe::GetDevAndGroupIdByThreadId(
    const uint64_t threadId, const Device** const dev, uint32_t* const groupId, const bool noLog)
{
    subscribeLock_.lock();
    const auto it = subscribeMapByThreadId_.find(threadId);
    if (it == subscribeMapByThreadId_.end()) {
        subscribeLock_.unlock();
        if (!noLog) {
            RT_LOG(RT_LOG_WARNING, "Cannot find subscribe info, threadId=%" PRIu64, threadId);
        }
        return RT_ERROR_SUBSCRIBE_THREAD;
    }
    const auto it2 = it->second.begin()->second.begin();
    const Device* const subscribedDev = it2->second.stream->Device_();
    if (subscribedDev == nullptr) {
        subscribeLock_.unlock();
        if (!noLog) {
            RT_LOG(RT_LOG_WARNING, "Subscribed device is null, threadId=%" PRIu64, threadId);
        }
        return RT_ERROR_DEVICE_NULL;
    }
    *groupId = static_cast<uint32_t>(it2->second.groupId);
    *dev = subscribedDev;
    subscribeLock_.unlock();
    return RT_ERROR_NONE;
}

rtError_t CbSubscribe::GetGroupIdByStreamId(const uint32_t devId, const int32_t streamId, uint32_t* const groupId)
{
    const uint64_t key = RT_CB_SUBSCRIBE_MK_STREAM_DEV_KEY(devId, streamId);
    subscribeLock_.lock();
    const auto it = subscribeMapByStreamId_.find(key);
    if (it == subscribeMapByStreamId_.end()) {
        subscribeLock_.unlock();
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR, "Cannot find subscription for stream (stream_id=%d, device_id=%u).", streamId, devId);
        return RT_ERROR_SUBSCRIBE_STREAM;
    }
    *groupId = static_cast<uint32_t>(it->second.groupId);
    subscribeLock_.unlock();
    return RT_ERROR_NONE;
}

rtError_t CbSubscribe::GetEventByStreamId(const uint32_t devId, const int32_t streamId, Event** const evt)
{
    const uint64_t key = RT_CB_SUBSCRIBE_MK_STREAM_DEV_KEY(devId, streamId);
    subscribeLock_.lock();
    const auto it = subscribeMapByStreamId_.find(key);
    if (it == subscribeMapByStreamId_.end()) {
        subscribeLock_.unlock();
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR, "Cannot find subscription for stream (stream_id=%d, device_id=%u).", streamId, devId);
        return RT_ERROR_SUBSCRIBE_STREAM;
    }
    *evt = it->second.u.event;
    subscribeLock_.unlock();
    return RT_ERROR_NONE;
}

rtError_t CbSubscribe::GetNotifyByStreamId(const uint32_t devId, const int32_t streamId, Notify** const notify)
{
    const uint64_t key = RT_CB_SUBSCRIBE_MK_STREAM_DEV_KEY(devId, streamId);
    subscribeLock_.lock();
    const auto it = subscribeMapByStreamId_.find(key);
    if (it == subscribeMapByStreamId_.end()) {
        subscribeLock_.unlock();
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR, "Cannot find subscription for stream (stream_id=%d, device_id=%u).", streamId, devId);
        return RT_ERROR_SUBSCRIBE_STREAM;
    }
    *notify = it->second.u.notify;
    subscribeLock_.unlock();
    return RT_ERROR_NONE;
}

rtError_t CbSubscribe::UpsertNotifyByStreamId(
    const uint32_t devId, const int32_t streamId, Notify* const newNotify, Notify** const currentNotify)
{
    NULL_PTR_RETURN_MSG(newNotify, RT_ERROR_INVALID_VALUE);
    const uint64_t key = RT_CB_SUBSCRIBE_MK_STREAM_DEV_KEY(devId, streamId);
    const std::lock_guard<std::mutex> lock(subscribeLock_);
    auto itStream = subscribeMapByStreamId_.find(key);
    COND_RETURN_ERROR_MSG_INNER(
        itStream == subscribeMapByStreamId_.end(), RT_ERROR_SUBSCRIBE_STREAM,
        "Cannot find subscription for stream (stream_id=%d, device_id=%u).", streamId, devId);
    cbSubscribeInfo& streamInfo = itStream->second;
    COND_RETURN_ERROR_MSG_INNER(
        !streamInfo.stream->Device_()->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_NOTIFY_ONLY),
        RT_ERROR_FEATURE_NOT_SUPPORT, "Cannot update notify on non-notify-only device (stream_id=%d, device_id=%u).",
        streamId, devId);
    const uint32_t tsId = streamInfo.stream->Device_()->DevGetTsId();
    const uint32_t infoKey = RT_CB_SUBSCRIBE_MK_INFO_KEY(tsId, devId);
    auto itThread = subscribeMapByThreadId_.find(streamInfo.threadId);
    COND_RETURN_ERROR_MSG_INNER(
        itThread == subscribeMapByThreadId_.end(), RT_ERROR_SUBSCRIBE_THREAD,
        "Cannot find thread subscription, thread_id=%" PRIu64 ", stream_id=%d, device_id=%u.", streamInfo.threadId,
        streamId, devId);
    auto itDev = itThread->second.find(infoKey);
    COND_RETURN_ERROR_MSG_INNER(
        itDev == itThread->second.end(), RT_ERROR_SUBSCRIBE_THREAD,
        "Cannot find device subscription, thread_id=%" PRIu64 ", stream_id=%d, device_id=%u.", streamInfo.threadId,
        streamId, devId);
    auto itStreamInThread = itDev->second.find(streamId);
    COND_RETURN_ERROR_MSG_INNER(
        itStreamInThread == itDev->second.end(), RT_ERROR_SUBSCRIBE_THREAD,
        "Cannot find stream subscription, thread_id=%" PRIu64 ", stream_id=%d, device_id=%u.", streamInfo.threadId,
        streamId, devId);
    cbSubscribeInfo& threadInfo = itStreamInThread->second;
    Notify* const existing = (streamInfo.u.notify != nullptr) ? streamInfo.u.notify : threadInfo.u.notify;
    if (existing != nullptr) {
        streamInfo.u.notify = existing;
        threadInfo.u.notify = existing;
        if (currentNotify != nullptr) {
            *currentNotify = existing;
        }
        return RT_ERROR_NONE;
    }
    streamInfo.u.notify = newNotify;
    threadInfo.u.notify = newNotify;
    if (currentNotify != nullptr) {
        *currentNotify = newNotify;
    }
    RT_LOG(
        RT_LOG_INFO, "update callback subscribe notify: thread_id=%" PRIu64 ", device_id=%u, ts_id=%u, stream_id=%d.",
        streamInfo.threadId, devId, tsId, streamId);
    return RT_ERROR_NONE;
}

rtError_t CbSubscribe::GetCqIdByStreamId(const uint32_t devId, const int32_t streamId, uint32_t* const cqId)
{
    const uint64_t key = RT_CB_SUBSCRIBE_MK_STREAM_DEV_KEY(devId, streamId);
    subscribeLock_.lock();
    const auto it = subscribeMapByStreamId_.find(key);
    if (it == subscribeMapByStreamId_.end()) {
        subscribeLock_.unlock();
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR, "Cannot find subscription for stream (stream_id=%d, device_id=%u).", streamId, devId);
        return RT_ERROR_SUBSCRIBE_STREAM;
    }
    *cqId = it->second.cqId;
    subscribeLock_.unlock();
    return RT_ERROR_NONE;
}

rtError_t CbSubscribe::GetSqIdByStreamId(const uint32_t devId, const int32_t streamId, uint32_t* const sqId)
{
    const uint64_t key = RT_CB_SUBSCRIBE_MK_STREAM_DEV_KEY(devId, streamId);
    subscribeLock_.lock();
    const auto it = subscribeMapByStreamId_.find(key);
    if (it == subscribeMapByStreamId_.end()) {
        subscribeLock_.unlock();
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR, "Cannot find subscription for stream (stream_id=%d, device_id=%u).", streamId, devId);
        return RT_ERROR_SUBSCRIBE_STREAM;
    }
    *sqId = it->second.sqId;
    subscribeLock_.unlock();
    return RT_ERROR_NONE;
}

rtError_t CbSubscribe::GetThreadIdByStreamId(const uint32_t devId, const int32_t streamId, uint64_t* const threadId)
{
    const uint64_t key = RT_CB_SUBSCRIBE_MK_STREAM_DEV_KEY(devId, streamId);
    subscribeLock_.lock();
    const auto it = subscribeMapByStreamId_.find(key);
    if (it == subscribeMapByStreamId_.end()) {
        subscribeLock_.unlock();
        RT_LOG_INNER_MSG(
            RT_LOG_ERROR, "Cannot find subscription for stream (stream_id=%d, device_id=%u).", streamId, devId);
        return RT_ERROR_SUBSCRIBE_STREAM;
    }
    *threadId = it->second.threadId;
    subscribeLock_.unlock();
    return RT_ERROR_NONE;
}

void CbSubscribe::DeleteAll()
{
    try {
        rtError_t ret;
        using SqCqResource = std::tuple<uint64_t, uint32_t, uint32_t>;
        std::set<SqCqResource> freedSqCqResources;
        std::unique_lock<std::mutex> lock(subscribeLock_);
        for (auto& it : subscribeMapByStreamId_) {
            const rtChipType_t chipType = Runtime::Instance()->GetChipType();
            if (IS_SUPPORT_CHIP_FEATURE(chipType, RtOptionalFeatureType::RT_FEATURE_DEVICE_NOTIFY_ONLY)) {
                Notify* const notify = it.second.u.notify;
                if (notify != nullptr) {
                    delete notify;
                }
            } else {
                Event* const event = it.second.u.event;
                if (event != nullptr) {
                    const rtError_t error = event->WaitForBusy();
                    if (error != RT_ERROR_NONE) {
                        const int32_t streamId = it.second.stream->Id_();
                        const uint64_t threadId = it.second.threadId;
                        lock.unlock();
                        RT_LOG(
                            RT_LOG_ERROR, "Stream is aborted, stream_id=%d, thread_id=%" PRIu64 ", retCode=%#x.",
                            streamId, threadId, static_cast<uint32_t>(error));
                        return;
                    }
                    delete event;
                }
            }
            const auto devDriver = it.second.stream->Device_()->Driver_();
            const uint32_t devId = it.second.stream->Device_()->Id_();
            const uint32_t tsId = it.second.stream->Device_()->DevGetTsId();
            const SqCqResource resource = std::make_tuple(it.second.threadId, devId, tsId);
            if (!freedSqCqResources.insert(resource).second) {
                continue;
            }
            ret = devDriver->SqCqFree(it.second.sqId, it.second.cqId, devId, tsId);
            if (ret != RT_ERROR_NONE) {
                RT_LOG(
                    RT_LOG_ERROR,
                    "Failed to free SQ/CQ, thread_id=%" PRIu64
                    ", device_id=%u, ts_id=%u, sq_id=%u, cq_id=%u, retCode=%#x.",
                    it.second.threadId, devId, tsId, it.second.sqId, it.second.cqId, static_cast<uint32_t>(ret));
            }
        }

        subscribeMapByThreadId_.clear();
        subscribeMapByStreamId_.clear();
    } catch (const std::exception& e) {
        RT_LOG(RT_LOG_ERROR, "Exception caught while deleting callback subscriptions, reason=%s.", e.what());
    } catch (...) {
        RT_LOG(RT_LOG_ERROR, "Unknown exception caught while deleting callback subscriptions.");
    }
}

void CbSubscribe::DeleteAllHostOnly()
{
    const std::lock_guard<std::mutex> lk(subscribeLock_);
    // Direct exit only drops host visibility. Do not free callback SQ/CQ, Event,
    // Notify or group ids here; device-side cleanup is covered by driver app-exit.
    subscribeMapByThreadId_.clear();
    subscribeMapByStreamId_.clear();
}

bool CbSubscribe::FindThreadIdByKey(const uint32_t deviceId, const int32_t streamId)
{
    const uint64_t key = RT_CB_SUBSCRIBE_MK_STREAM_DEV_KEY(deviceId, streamId);
    const auto it = subscribeMapByStreamId_.find(key);
    if (it == subscribeMapByStreamId_.end()) {
        return false;
    }
    return true;
}

bool CbSubscribe::JudgeNeedSubscribe(const uint64_t threadId, Stream* const stm, const uint32_t deviceId)
{
    const std::lock_guard<std::mutex> lock(subscribeLock_);
    if (FindThreadIdByKey(deviceId, stm->Id_())) {
        return false;
    }
    ThreadIdMapIt it;
    DevIdTsIdMapIt it2;
    StreamMapIt it3;
    if (CheckExistInThreadMap(threadId, stm, it, it2, it3)) {
        return false;
    }
    return true;
}

rtError_t CbSubscribe::SubscribeCallback(const uint64_t threadId, Stream* const stm, void* evtNotify)
{
    const rtError_t error = Insert(threadId, stm, evtNotify);
    ERROR_RETURN(
        error, "Failed to subscribe callback, stream_id=%d, thread_id=%" PRIu64 ", retCode=%#x.", stm->Id_(), threadId,
        static_cast<uint32_t>(error));
    return error;
}

} // namespace runtime
} // namespace cce
